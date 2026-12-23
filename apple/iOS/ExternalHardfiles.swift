/*
 * Copyright (C) 2026 BlitterStudio
 */

#if AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
import CoreFoundation
import Darwin
import Foundation
import UIKit

nonisolated enum ExternalHardfiles {
	private static let prefix = "/amiberry-ios-hdf/"
	private static let io = DispatchQueue(label: "com.blitterstudio.amiberry.external-hardfiles", qos: .userInitiated)
	private static let lifecycle = Lifecycle()
	@MainActor private static var started = false
	@MainActor fileprivate static var pumpingUIKit = false

	fileprivate static func pumpUIKit(for seconds: CFTimeInterval) {
		MainActor.assumeIsolated {
			let wasPumping = pumpingUIKit
			pumpingUIKit = true
			defer { pumpingUIKit = wasPumping }
			CFRunLoopRunInMode(.defaultMode, seconds, true)
		}
	}

	@MainActor static func start() {
		guard !started else { return }
		started = true
		let center = NotificationCenter.default
		center.addObserver(lifecycle, selector: #selector(Lifecycle.enterBackground(_:)),
			name: UIApplication.didEnterBackgroundNotification, object: nil)
		center.addObserver(lifecycle, selector: #selector(Lifecycle.enterForeground(_:)),
			name: UIApplication.willEnterForegroundNotification, object: nil)
		lifecycle.setForeground(UIApplication.shared.applicationState != .background)
	}

	static func isReference(_ path: String) -> Bool {
		path.hasPrefix(prefix)
	}

	static func displayName(_ path: String) -> String {
		guard isReference(path) else { return (path as NSString).lastPathComponent }
		return parse(path).map { String($0.leaf) } ?? "External HDF"
	}

	static func checkGrantRecord(_ path: String) throws {
		guard let reference = parse(path) else { throw Failure(EINVAL) }
		_ = try onIO { try load(reference.id) }
	}

	static func remember(folder: URL, file: URL, replacing original: (path: String, writable: Bool)?) throws -> String {
		let writable = original?.writable ?? true
		guard folder.isFileURL, file.isFileURL, validHDFLeaf(file.lastPathComponent),
			file.deletingLastPathComponent().standardizedFileURL.path == folder.standardizedFileURL.path else {
			throw Failure(EINVAL, "Choose an .hdf file directly inside the folder you granted access to.")
		}
		return try onIO {
			let id: UUID
			let old: Record?
			if let original {
				guard let reference = parse(original.path) else { throw Failure(EINVAL) }
				id = reference.id
				old = try load(id)
			} else {
				id = UUID()
				old = nil
			}
			guard folder.startAccessingSecurityScopedResource() else { throw scopeFailure() }
			defer { folder.stopAccessingSecurityScopedResource() }

			let leaf = file.lastPathComponent
			let url = folder.appendingPathComponent(leaf, isDirectory: false)
			let before = try namedSnapshot(url)
			guard old == nil || before.identity == old?.identity else {
				throw Failure(ESTALE, "Amiberry cannot verify that this is the original hardfile. Use Choose a Different Hardfile, then Copy and Attach to use a separate copy.")
			}
			guard !lifecycle.isMounted(before.identity) else {
				throw Failure(EBUSY, "Stop emulation before granting access to a mounted hardfile.")
			}
			return try coordinate(url, writing: writable) { target, epoch in
				let checked = try inspectImage(target, folder: folder, leaf: leaf,
					writable: writable, expected: before, epoch: epoch)
				let bookmark = try folder.bookmarkData(options: .minimalBookmark,
					includingResourceValuesForKeys: nil, relativeTo: nil)
				let displayLeaf = old?.displayLeaf ?? makeDisplayLeaf(file.deletingPathExtension().lastPathComponent)
				let record = Record(bookmark: bookmark, leaf: leaf, displayLeaf: displayLeaf, identity: checked.identity)
				let location = try recordURL(id)
				try FileManager.default.createDirectory(at: location.deletingLastPathComponent(),
					withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
				let data = try PropertyListEncoder().encode(record)
				try lifecycle.check(epoch)
				try data.write(to: location, options: .atomic)
				return "\(prefix)\(id.uuidString.lowercased())/\(displayLeaf)"
			}
		}
	}

	fileprivate static func open(_ path: String, writable: Bool) throws -> Handle {
		guard let reference = parse(path) else { throw Failure(EINVAL) }
		return try onIO {
			let record = try load(reference.id)
			var stale = false
			guard let folder = try? URL(resolvingBookmarkData: record.bookmark, options: .withoutUI,
				relativeTo: nil, bookmarkDataIsStale: &stale),
				!stale, folder.isFileURL, folder.startAccessingSecurityScopedResource() else {
				throw scopeFailure()
			}
			var mounted = false
			defer { if !mounted { folder.stopAccessingSecurityScopedResource() } }
			let url = folder.appendingPathComponent(record.leaf, isDirectory: false)
			let before = try namedSnapshot(url)
			guard before.identity == record.identity else { throw Failure(ESTALE) }
			guard !lifecycle.isMounted(record.identity) else { throw Failure(EBUSY) }
			let (checked, epoch) = try coordinate(url, writing: writable) { target, epoch in
				(try inspectImage(target, folder: folder, leaf: record.leaf,
					writable: writable, expected: before, epoch: epoch), epoch)
			}
			let handle = Handle(folder: folder, url: url, leaf: record.leaf, writable: writable, snapshot: checked)
			try lifecycle.register(handle.presenter, epoch: epoch)
			mounted = true
			return handle
		}
	}

	fileprivate static func transfer(_ raw: UnsafeMutableRawPointer, offset: Int64, length: Int32,
		writing: Bool, bufferIO: @escaping (Int32, Int) throws -> Void) throws -> Int32 {
		return try onIO {
			let handle = Unmanaged<Handle>.fromOpaque(raw).takeUnretainedValue()
			guard offset >= 0, length >= 0, offset <= handle.size, Int64(length) <= handle.size - offset else {
				throw Failure(EINVAL)
			}
			guard !writing || handle.writable else { throw Failure(EROFS) }
			try handle.presenter.check()
			guard length > 0 else { return 0 }
			do {
				guard try namedSnapshot(handle.url) == handle.snapshot else { throw Failure(ESTALE) }
				try coordinate(handle.url, writing: writing, presenter: handle.presenter) { target, epoch in
					let checked = try withFile(target, folder: handle.folder, leaf: handle.leaf,
						writable: writing, writing: writing, expected: handle.snapshot) { fd in
						try handle.presenter.check()
						try lifecycle.check(epoch)
						try bufferIO(fd, Int(length))
					}
					if !writing {
						try handle.presenter.check()
						try lifecycle.check(epoch)
					}
					// A synced, closed and verified write is complete. Any invalidation
					// during it still applies to the next transfer.
					handle.snapshot = checked
				}
				return length
			} catch {
				if !(error is Suspended) { handle.presenter.invalidate() }
				throw error
			}
		}
	}

	fileprivate static func close(_ raw: UnsafeMutableRawPointer) {
		// No descriptor survives a coordinated accessor; only the folder grant does.
		_ = try? onIO {
			let handle = Unmanaged<Handle>.fromOpaque(raw).takeRetainedValue()
			lifecycle.unregister(handle.presenter)
			handle.folder.stopAccessingSecurityScopedResource()
		}
	}

	private struct Record: Codable {
		let bookmark: Data
		let leaf: String
		let displayLeaf: String
		let identity: Identity
	}

	fileprivate struct Identity: Codable, Equatable, Hashable {
		let device: Int32
		let inode: UInt64
		let birthSeconds: Int
		let birthNanoseconds: Int
		let size: Int64

		init(_ info: stat) {
			device = info.st_dev
			inode = info.st_ino
			birthSeconds = info.st_birthtimespec.tv_sec
			birthNanoseconds = info.st_birthtimespec.tv_nsec
			size = info.st_size
		}
	}

	fileprivate struct Snapshot: Equatable {
		fileprivate let identity: Identity
		private let writeSeconds: Int
		private let writeNanoseconds: Int
		private let changeSeconds: Int
		private let changeNanoseconds: Int

		init(_ info: stat) throws {
			guard info.st_mode & mode_t(S_IFMT) == mode_t(S_IFREG) else {
				throw Failure(EFTYPE, "The hardfile must be a regular file, not a link or folder.")
			}
			guard info.st_flags & UInt32(SF_DATALESS) == 0 else {
				throw Failure(ESTALE, "The hardfile is not available on this device. Download it in Files first.")
			}
			identity = Identity(info)
			writeSeconds = info.st_mtimespec.tv_sec
			writeNanoseconds = info.st_mtimespec.tv_nsec
			changeSeconds = info.st_ctimespec.tv_sec
			changeNanoseconds = info.st_ctimespec.tv_nsec
		}
	}

	fileprivate final class Handle {
		let folder: URL
		let url: URL
		let leaf: String
		let writable: Bool
		let size: Int64
		let presenter: Presenter
		var snapshot: Snapshot // I/O queue only

		init(folder: URL, url: URL, leaf: String, writable: Bool, snapshot: Snapshot) {
			self.folder = folder
			self.url = url
			self.leaf = leaf
			self.writable = writable
			size = snapshot.identity.size
			presenter = Presenter(url: url, identity: snapshot.identity)
			self.snapshot = snapshot
		}
	}

	fileprivate final class Presenter: NSObject, NSFilePresenter, @unchecked Sendable {
		let presentedItemURL: URL?
		let presentedItemOperationQueue: OperationQueue
		fileprivate let identity: Identity
		private let lock = NSLock()
		private var invalid = false

		init(url: URL, identity: Identity) {
			presentedItemURL = url
			presentedItemOperationQueue = OperationQueue()
			presentedItemOperationQueue.maxConcurrentOperationCount = 1
			self.identity = identity
			super.init()
		}

		func check() throws {
			guard !lock.withLock({ invalid }) else { throw Failure(ESTALE) }
		}

		func invalidate() {
			lock.withLock { invalid = true }
		}

		func relinquishPresentedItem(toWriter writer: @escaping @Sendable ((@Sendable () -> Void)?) -> Void) {
			invalidate()
			writer(nil)
		}

		func presentedItemDidMove(to newURL: URL) { invalidate() }
		// No presentedItemDidChange: iOS also sends it when nothing changed.
		// Each transfer compares the file with the last snapshot instead.

		func accommodatePresentedItemDeletion(completionHandler: @escaping @Sendable (Error?) -> Void) {
			invalidate()
			completionHandler(nil)
		}
		// No eviction callback: Foundation refuses coordinated eviction while registered.
	}

	private final class Lifecycle: NSObject, @unchecked Sendable {
		private let lock = NSLock()
		private let presentationLock = NSLock()
		private var foreground = true
		private var epoch: UInt64 = 0
		private var pending: NSFileCoordinator?
		private var presenters: [Identity: Presenter] = [:]

		@objc func enterBackground(_ notification: Notification) { setForeground(false) }
		@objc func enterForeground(_ notification: Notification) { setForeground(true) }

		func setForeground(_ active: Bool) {
			presentationLock.withLock {
				guard active != lock.withLock({ foreground }) else { return }
				if active {
					for presenter in presenters.values { NSFileCoordinator.addFilePresenter(presenter) }
					lock.withLock { foreground = true }
				} else {
					let coordinator = lock.withLock {
						foreground = false
						epoch &+= 1
						return pending
					}
					// An accessor already writing can finish its sync and close.
					// Never hold the I/O state lock while calling Foundation.
					coordinator?.cancel()
					for presenter in presenters.values { NSFileCoordinator.removeFilePresenter(presenter) }
				}
			}
		}

		func begin(_ coordinator: NSFileCoordinator) throws -> UInt64 {
			try lock.withLock {
				guard foreground else { throw Suspended() }
				pending = coordinator
				return epoch
			}
		}

		func finish() { lock.withLock { pending = nil } }

		func check(_ ticket: UInt64) throws {
			try lock.withLock {
				guard foreground, ticket == epoch else { throw Suspended() }
			}
		}

		func isMounted(_ identity: Identity) -> Bool {
			presentationLock.withLock { presenters[identity] != nil }
		}

		func register(_ presenter: Presenter, epoch ticket: UInt64) throws {
			try presentationLock.withLock {
				try check(ticket)
				NSFileCoordinator.addFilePresenter(presenter)
				presenters[presenter.identity] = presenter
			}
		}

		func unregister(_ presenter: Presenter) {
			presentationLock.withLock {
				if lock.withLock({ foreground }) { NSFileCoordinator.removeFilePresenter(presenter) }
				presenters.removeValue(forKey: presenter.identity)
			}
		}
	}

	private final class IORequest<Value>: @unchecked Sendable {
		private let done = DispatchSemaphore(value: 0)
		private let body: () throws -> Value
		private let completionSource: CFRunLoopSource?
		private var result: Result<Value, Error>?

		init(_ body: @escaping () throws -> Value) {
			self.body = body
			if Thread.isMainThread {
				var context = CFRunLoopSourceContext()
				context.perform = { _ in }
				completionSource = CFRunLoopSourceCreate(kCFAllocatorDefault, 0, &context)!
			} else {
				completionSource = nil
			}
		}

		func run() {
			result = Result { try body() }
			done.signal()
			if let completionSource {
				CFRunLoopSourceSignal(completionSource)
				CFRunLoopWakeUp(CFRunLoopGetMain())
			}
		}

		func wait() throws -> Value {
			if let completionSource {
				let loop = CFRunLoopGetMain()
				CFRunLoopAddSource(loop, completionSource, .defaultMode)
				defer { CFRunLoopRemoveSource(loop, completionSource, .defaultMode) }
				// UIKit must deliver backgrounding so it can cancel coordination.
				// Do not run ModalWait's autosave hook: the core may be mid-reset.
				while done.wait(timeout: .now()) == .timedOut {
					ExternalHardfiles.pumpUIKit(for: 60)
				}
			} else {
				done.wait()
			}
			return try result!.get()
		}
	}

	private static func onIO<Value>(_ body: @escaping () throws -> Value) throws -> Value {
		// DispatchQueue.sync may execute on the caller's thread. Dispatch
		// separately but wait for completion to keep native buffers alive.
		let request = IORequest(body)
		io.async { request.run() }
		return try request.wait()
	}

	private static func coordinate<Value>(_ url: URL, writing: Bool, presenter: Presenter? = nil,
		_ body: @escaping (URL, UInt64) throws -> Value) throws -> Value {
		let coordinator = NSFileCoordinator(filePresenter: presenter)
		let epoch = try lifecycle.begin(coordinator)
		defer { lifecycle.finish() }
		var coordinationError: NSError?
		var result: Result<Value, Error>?
		let accessor = { (target: URL) in
			result = Result {
				try lifecycle.check(epoch)
				return try body(target, epoch)
			}
		}
		// The synchronous Foundation methods invoke their accessor before returning.
		if writing {
			coordinator.coordinate(writingItemAt: url, options: [], error: &coordinationError, byAccessor: accessor)
		} else {
			coordinator.coordinate(readingItemAt: url, options: [], error: &coordinationError, byAccessor: accessor)
		}
		if let result { return try result.get() }
		try lifecycle.check(epoch)
		if let coordinationError { throw coordinationError }
		throw Failure(EIO)
	}

	private static func namedSnapshot(_ url: URL) throws -> Snapshot {
		try url.withUnsafeFileSystemRepresentation { path in
			guard let path else { throw Failure(EINVAL) }
			var info = stat()
			guard lstat(path, &info) == 0 else { throw Failure(errno) }
			return try Snapshot(info)
		}
	}

	private static func withFile(_ target: URL, folder: URL, leaf: String, writable: Bool, writing: Bool,
		expected: Snapshot, _ body: (Int32) throws -> Void) throws -> Snapshot {
		guard target.isFileURL, target.lastPathComponent == leaf,
			target.deletingLastPathComponent().standardizedFileURL.path == folder.standardizedFileURL.path else {
			throw Failure(ESTALE)
		}
		let directory = try folder.withUnsafeFileSystemRepresentation { path -> Int32 in
			guard let path else { throw Failure(EINVAL) }
			let fd = Darwin.open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)
			guard fd >= 0 else { throw Failure(errno) }
			return fd
		}
		defer { _ = Darwin.close(directory) }
		return try leaf.withCString { name in
			func snapshotAtPath() throws -> Snapshot {
				var info = stat()
				guard fstatat(directory, name, &info, AT_SYMLINK_NOFOLLOW) == 0 else { throw Failure(errno) }
				return try Snapshot(info)
			}
			guard try snapshotAtPath() == expected else { throw Failure(ESTALE) }
			let fd = openat(directory, name, (writable ? O_RDWR : O_RDONLY) | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)
			guard fd >= 0 else { throw Failure(errno) }
			var opened = true
			defer { if opened { _ = Darwin.close(fd) } }
			var info = stat()
			guard fstat(fd, &info) == 0 else { throw Failure(errno) }
			guard try Snapshot(info) == expected else { throw Failure(ESTALE) }
			try body(fd)
			guard fstat(fd, &info) == 0 else { throw Failure(errno) }
			let after = try Snapshot(info)
			guard after.identity == expected.identity, writing || after == expected else { throw Failure(ESTALE) }
			let closed = Darwin.close(fd)
			opened = false
			guard closed == 0 else { throw Failure(errno) }
			guard try namedSnapshot(target) == after else { throw Failure(ESTALE) }
			return after
		}
	}

	private static func inspectImage(_ target: URL, folder: URL, leaf: String, writable: Bool,
		expected: Snapshot, epoch: UInt64) throws -> Snapshot {
		try withFile(target, folder: folder, leaf: leaf, writable: writable, writing: false, expected: expected) { fd in
			try lifecycle.check(epoch)
			try verifyImage(fd, size: expected.identity.size)
		}
	}

	private static func verifyImage(_ fd: Int32, size: Int64) throws {
		guard size >= 512, size % 512 == 0 else {
			throw Failure(EFTYPE, "A raw hardfile must contain whole 512-byte sectors.")
		}
		guard lseek(fd, 0, SEEK_CUR) >= 0 else { throw Failure(errno) }
		func header(at offset: Int64) throws -> UInt64 {
			var bytes: UInt64 = 0
			try withUnsafeMutableBytes(of: &bytes) { buffer in
				try readExactly(fd, buffer.baseAddress!, offset: offset, length: buffer.count)
			}
			return UInt64(littleEndian: bytes)
		}
		let head = try header(at: 0)
		let vhd: UInt64 = 0x78697463656e6f63 // conectix
		let head4 = head & 0xffff_ffff
		guard head != vhd,
			head != 0x444872706d6f434d, // MComprHD
			head & 0xffff_ffff_ffff != 0x1c27_afbc_7a37, // 7z archive magic
			head & 0xffff != 0x8b1f, head4 != 0x04034b50, head4 != 0x06054b50, head4 != 0x08074b50,
			head4 != 0x2172_6152, // Rar!
			head & 0xff_ffff != 0x58_5a4c, // LZX
			head & 0x00ff_00ff_ffff_0000 != 0x002d_0068_6c2d_0000, // -lh?- at byte 2
			try header(at: size - 512) != vhd else {
			throw Failure(EFTYPE, "Choose a raw hardfile, not a VHD, CHD or compressed archive.")
		}
	}

	fileprivate static func readExactly(_ fd: Int32, _ buffer: UnsafeMutableRawPointer,
		offset: Int64, length: Int) throws {
		try transferExactly(length: length) { done, remaining in
			pread(fd, buffer.advanced(by: done), remaining, offset + Int64(done))
		}
	}

	fileprivate static func writeExactly(_ fd: Int32, _ buffer: UnsafeRawPointer,
		offset: Int64, length: Int) throws {
		// A failed request may have written some bytes; flush them before yielding the file.
		let write = Result {
			try transferExactly(length: length) { done, remaining in
				pwrite(fd, buffer.advanced(by: done), remaining, offset + Int64(done))
			}
		}
		var synced: Int32
		repeat { synced = fsync(fd) } while synced == -1 && errno == EINTR
		let syncError = errno
		try write.get()
		guard synced == 0 else { throw Failure(syncError) }
	}

	private static func transferExactly(length: Int, _ step: (Int, Int) -> Int) throws {
		var done = 0
		while done < length {
			let count = step(done, length - done)
			if count < 0 && errno == EINTR { continue }
			guard count > 0 else { throw Failure(count == 0 ? EIO : errno) }
			done += count
		}
	}

	private static func validHDFLeaf(_ leaf: String) -> Bool {
		!leaf.contains("/") && !leaf.utf8.contains(0) && (leaf as NSString).pathExtension.lowercased() == "hdf"
	}

	private static func safeDisplayByte(_ byte: UInt8) -> Bool {
		(48...57).contains(byte) || (65...90).contains(byte) || (97...122).contains(byte)
			|| byte == 32 || byte == 45 || byte == 46 || byte == 95
	}

	private static func makeDisplayLeaf(_ stem: String) -> String {
		String(decoding: stem.utf8.prefix(80).map { safeDisplayByte($0) ? $0 : 95 }, as: UTF8.self) + ".hdf"
	}

	private static func parse(_ path: String) -> (id: UUID, leaf: Substring)? {
		guard isReference(path) else { return nil }
		let rest = path.dropFirst(prefix.count)
		guard let slash = rest.firstIndex(of: "/"), let id = UUID(uuidString: String(rest[..<slash])) else { return nil }
		let leaf = rest[rest.index(after: slash)...]
		guard leaf.utf8.count <= 84, leaf.hasSuffix(".hdf"), leaf.utf8.allSatisfy(safeDisplayByte) else { return nil }
		return (id, leaf)
	}

	private static func recordURL(_ id: UUID) throws -> URL {
		let directory = try FileManager.default.url(for: .applicationSupportDirectory, in: .userDomainMask,
			appropriateFor: nil, create: false)
		return directory.appendingPathComponent("ExternalHardfiles", isDirectory: true)
			.appendingPathComponent(id.uuidString.lowercased() + ".plist", isDirectory: false)
	}

	private static func load(_ id: UUID) throws -> Record {
		guard let record = try? PropertyListDecoder().decode(Record.self, from: Data(contentsOf: recordURL(id))),
			validHDFLeaf(record.leaf) else {
			throw Failure(ENODATA, "Amiberry could not read the saved access for this hardfile. Remove this mount and attach the disk again.")
		}
		return record
	}

	private struct Failure: LocalizedError {
		let code: Int32
		let message: String?

		init(_ code: Int32, _ message: String? = nil) {
			self.code = code
			self.message = message
		}

		var errorDescription: String? {
			message ?? NSError(domain: NSPOSIXErrorDomain, code: Int(code)).localizedDescription
		}
	}

	private struct Suspended: LocalizedError {
		var errorDescription: String? { "Hardfiles are unavailable while the app is in the background." }
	}

	private static func scopeFailure() -> Failure {
		Failure(EACCES, "Access to the hardfile folder is no longer available. Grant access to the folder again.")
	}

	fileprivate static func errorCode(_ error: Error) -> Int32 {
		if error is Suspended { return ECANCELED }
		if let failure = error as? Failure { return failure.code }
		let error = error as NSError
		if error.domain == NSPOSIXErrorDomain { return Int32(clamping: error.code) }
		if let underlying = error.userInfo[NSUnderlyingErrorKey] as? NSError, underlying.domain == NSPOSIXErrorDomain {
			return Int32(clamping: underlying.code)
		}
		if error.domain == NSCocoaErrorDomain {
			switch CocoaError.Code(rawValue: error.code) {
			case .fileNoSuchFile, .fileReadNoSuchFile: return ENOENT
			case .fileReadNoPermission, .fileWriteNoPermission: return EACCES
			case .fileWriteVolumeReadOnly: return EROFS
			case .userCancelled: return ECANCELED
			default: break
			}
		}
		return EIO
	}
}

@_cdecl("amiberry_ios_external_hdf_wait_active")
public func amiberryIOSExternalHDFWaitActive() -> Int32 {
	guard Thread.isMainThread else { return 0 }
	return MainActor.assumeIsolated { ExternalHardfiles.pumpingUIKit ? 1 : 0 }
}

@_cdecl("amiberry_ios_pump_external_hdf_wait")
public func amiberryIOSPumpExternalHDFWait() {
	guard Thread.isMainThread else { return }
	ExternalHardfiles.pumpUIKit(for: 0)
}

@_cdecl("amiberry_ios_hdf_open")
public func amiberryIOSHDFOpen(_ path: UnsafePointer<CChar>?, _ writable: Int32,
	_ size: UnsafeMutablePointer<Int64>?) -> UnsafeMutableRawPointer? {
	guard let path, let size, let reference = String(validatingCString: path) else {
		errno = EINVAL
		return nil
	}
	do {
		let handle = try ExternalHardfiles.open(reference, writable: writable != 0)
		size.pointee = handle.size
		return Unmanaged.passRetained(handle).toOpaque()
	} catch {
		errno = ExternalHardfiles.errorCode(error)
		return nil
	}
}

@_cdecl("amiberry_ios_hdf_read")
public func amiberryIOSHDFRead(_ handle: UnsafeMutableRawPointer?, _ buffer: UnsafeMutableRawPointer?,
	_ offset: Int64, _ len: Int32) -> Int32 {
	guard let handle, let buffer else {
		errno = EINVAL
		return -1
	}
	do {
		return try ExternalHardfiles.transfer(handle, offset: offset, length: len, writing: false) { fd, count in
			try ExternalHardfiles.readExactly(fd, buffer, offset: offset, length: count)
		}
	} catch {
		errno = ExternalHardfiles.errorCode(error)
		return -1
	}
}

@_cdecl("amiberry_ios_hdf_write")
public func amiberryIOSHDFWrite(_ handle: UnsafeMutableRawPointer?, _ buffer: UnsafeRawPointer?,
	_ offset: Int64, _ len: Int32) -> Int32 {
	guard let handle, let buffer else {
		errno = EINVAL
		return -1
	}
	do {
		return try ExternalHardfiles.transfer(handle, offset: offset, length: len, writing: true) { fd, count in
			try ExternalHardfiles.writeExactly(fd, buffer, offset: offset, length: count)
		}
	} catch {
		errno = ExternalHardfiles.errorCode(error)
		return -1
	}
}

@_cdecl("amiberry_ios_hdf_close")
public func amiberryIOSHDFClose(_ handle: UnsafeMutableRawPointer?) {
	if let handle { ExternalHardfiles.close(handle) }
}
#endif
