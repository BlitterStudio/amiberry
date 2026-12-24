package com.blitterstudio.amiberry.data

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.system.Os
import android.system.OsConstants
import com.blitterstudio.amiberry.data.model.FileCategory
import com.blitterstudio.amiberry.data.model.MountDefaults
import java.io.File
import java.util.Base64

internal enum class StorageMediaKind {
	Floppy, Cd, Hardfile, Directory, DirectoryOrArchive, Archive, Tape, Playable;

	val allowsFolder get() = this == Directory || this == DirectoryOrArchive || this == Tape
	val extensions: Set<String> by lazy {
		when (this) {
			Floppy -> FileCategory.FLOPPIES.extensions
			Cd -> FileCategory.CD_IMAGES.extensions + "ccd"
			Hardfile -> FileCategory.HARD_DRIVES.extensions
			Directory -> emptySet()
			DirectoryOrArchive, Archive -> archiveExtensions
			Tape -> archiveExtensions + setOf("tar", "tape")
			Playable -> Floppy.extensions + Cd.extensions + FileCategory.WHDLOAD_GAMES.extensions
		}
	}

	fun acceptsFile(name: String): Boolean {
		val extension = name.substringAfterLast('.', "").lowercase()
		return extension in extensions && (extension != "tape" || name.equals("index.tape", true))
	}

	fun category(name: String): FileCategory? = when (this) {
		Floppy -> FileCategory.FLOPPIES
		Cd -> FileCategory.CD_IMAGES
		Hardfile -> FileCategory.HARD_DRIVES
		Playable -> when (name.substringAfterLast('.', "").lowercase()) {
			in Cd.extensions -> FileCategory.CD_IMAGES
			in Floppy.extensions -> FileCategory.FLOPPIES
			in FileCategory.WHDLOAD_GAMES.extensions -> FileCategory.WHDLOAD_GAMES
			else -> null
		}
		Directory, DirectoryOrArchive, Archive, Tape -> null
	}

	companion object {
		private val archiveExtensions = setOf("zip", "7z", "rar", "lha", "lzh", "lzx")
	}
}

internal data class MediaSelection(
	val path: String,
	val readOnly: Boolean,
	val category: FileCategory?,
	val hardfileGeometry: MountDefaults.Geometry? = null
)

/** An Android document reference in a .uae path field. The suffix stays visible to native format detection. */
internal object SharedMedia {
	private const val prefix = "/amiberry-document/"
	private val trackLine = Regex("""^\s*FILE\s+(?:"([^"]+)"|(\S+))\s+\S+""", RegexOption.IGNORE_CASE)

	sealed interface Pick {
		data class Original(val media: MediaSelection, val uri: Uri? = null, val needsReadOnlyChoice: Boolean = false) : Pick
		data class Copy(val uri: Uri) : Pick
		data object NeedsDeviceFolder : Pick
		data class MissingCompanion(val name: String) : Pick
		/** The copy the file needs does not fit on the device. */
		data class NoSpace(val feedback: ImportFeedback.Message) : Pick
		data object Unavailable : Pick
		data object Unsupported : Pick
	}

	fun isDocument(path: String): Boolean = path.startsWith(prefix)

	fun displayName(path: String): String = File(path).name.let { if (isDocument(path)) Uri.decode(it) else it }

	private fun documentPath(uri: Uri, name: String): String? {
		val key = Base64.getUrlEncoder().withoutPadding().encodeToString(uri.toString().encodeToByteArray())
		val safe = FileManager.safeImportFileName(name)
		val leaf = Uri.encode(safe, " -_.()+")
		// Allow room for an archive member path in the core's MAX_DPATH buffer.
		return "$prefix$key/$leaf".takeIf { it.length < 2048 }
	}

	private fun documentUri(path: String): Uri? {
		if (!isDocument(path)) return null
		val local = path.removePrefix(prefix)
		val slash = local.indexOf('/')
		if (slash < 1 || slash == local.lastIndex || local.indexOf('/', slash + 1) != -1) return null
		return runCatching { Uri.parse(Base64.getUrlDecoder().decode(local.substring(0, slash)).decodeToString()) }
			.getOrNull()?.takeIf { it.scheme == "content" }
	}

	private fun openDocument(context: Context, uri: Uri, writable: Boolean): ParcelFileDescriptor? = runCatching {
		context.contentResolver.openFileDescriptor(uri, if (writable) "rw" else "r")?.let { descriptor ->
			try {
				// A provider may expose a pipe: a readable stream is not a mountable disk.
				Os.lseek(descriptor.fileDescriptor, 0, OsConstants.SEEK_END)
				Os.lseek(descriptor.fileDescriptor, 0, OsConstants.SEEK_SET)
				descriptor
			} catch (_: android.system.ErrnoException) {
				descriptor.close()
				null
			}
		}
	}.getOrNull()

	/** Called in the SDL process. Open each time; never store an ephemeral descriptor in a configuration. */
	@JvmStatic
	fun openForNative(context: Context, path: String, mode: String): Int {
		val writable = when (mode) {
			"r" -> false
			"rw" -> true
			else -> return -1
		}
		val uri = documentUri(path) ?: return -1
		if (!context.contentResolver.persistedUriPermissions.any { grant ->
				grant.uri == uri && grant.isReadPermission && (!writable || grant.isWritePermission)
			}) return -1
		return openDocument(context, uri, writable)?.use { it.detachFd() } ?: -1
	}

	fun isAvailable(context: Context, path: String): Boolean = if (isDocument(path)) {
		documentUri(path)?.let { openDocument(context, it, false)?.use { true } } ?: false
	} else {
		val file = File(path)
		file.canRead() && (!needsCompanions(FileCategory.CD_IMAGES, file.name) || file.isDirectory || missingCompanion(file) == null)
	}

	fun canWrite(context: Context, path: String): Boolean {
		if (isDocument(path)) {
			val uri = documentUri(path) ?: return false
			return openDocument(context, uri, true)?.use { true } ?: false
		}
		val file = File(path)
		return file.canWrite() && (file.isDirectory || file.name.equals("index.tape", true) ||
			file.extension.lowercase() in StorageMediaKind.Hardfile.extensions || file.extension.equals("adf", true))
	}

	fun rememberAccess(context: Context, original: Pick.Original): Boolean {
		val uri = original.uri ?: return true
		val flags = Intent.FLAG_GRANT_READ_URI_PERMISSION or
			if (original.media.readOnly) 0 else Intent.FLAG_GRANT_WRITE_URI_PERMISSION
		return runCatching { context.contentResolver.takePersistableUriPermission(uri, flags) }.isSuccess
	}

	fun pick(context: Context, kind: StorageMediaKind, uri: Uri): Pick {
		if (uri.scheme == "file") {
			val file = uri.path?.let(::File) ?: return Pick.Unavailable
			return if (kind.category(file.name) == FileCategory.WHDLOAD_GAMES) Pick.Copy(uri) else localPick(kind, file)
		}
		val name = FileManager.getDisplayName(context, uri) ?: return Pick.Unavailable
		if (!kind.acceptsFile(name)) return Pick.Unsupported
		val category = kind.category(name)
		if (category == FileCategory.WHDLOAD_GAMES) return Pick.Copy(uri)
		if (needsCompanions(category, name)) return Pick.NeedsDeviceFolder
		val path = documentPath(uri, name) ?: return Pick.Copy(uri)
		val wantsWrite = wantsWrite(category, name)
		val rw = if (wantsWrite) openDocument(context, uri, true) else null
		val descriptor = rw ?: openDocument(context, uri, false) ?: return Pick.Copy(uri)
		val geometry = if (kind == StorageMediaKind.Hardfile) {
			ParcelFileDescriptor.AutoCloseInputStream(descriptor).use(MountDefaults::rdbGeometry)
		} else {
			descriptor.close()
			null
		}
		val media = MediaSelection(path, rw == null, category, geometry)
		return Pick.Original(media, uri, wantsWrite && media.readOnly)
	}

	fun localPick(kind: StorageMediaKind, file: File): Pick {
		if (!file.canRead()) return Pick.Unavailable
		if (file.isDirectory) {
			if (!kind.allowsFolder) return Pick.Unsupported
			val readOnly = !file.canWrite()
			return Pick.Original(MediaSelection(file.path, readOnly, null), needsReadOnlyChoice = readOnly)
		}
		if (!kind.acceptsFile(file.name)) return Pick.Unsupported
		val category = kind.category(file.name)
		if (needsCompanions(category, file.name)) {
			missingCompanion(file)?.let { return Pick.MissingCompanion(it) }
		}
		val wantsWrite = wantsWrite(category, file.name)
		val readOnly = !wantsWrite || !file.canWrite()
		val geometry = if (kind == StorageMediaKind.Hardfile) MountDefaults.rdbGeometry(file.path) else null
		return Pick.Original(MediaSelection(file.path, readOnly, category, geometry), needsReadOnlyChoice = wantsWrite && readOnly)
	}

	private fun needsCompanions(category: FileCategory?, name: String): Boolean =
		(category == FileCategory.CD_IMAGES && name.substringAfterLast('.').lowercase() in setOf("cue", "mds", "ccd")) ||
		name.equals("index.tape", ignoreCase = true)

	private fun readableFile(file: File): Boolean = file.isFile && file.canRead()

	private fun wantsWrite(category: FileCategory?, name: String): Boolean =
		category == FileCategory.HARD_DRIVES || (category == FileCategory.FLOPPIES && name.endsWith(".adf", true)) ||
		name.equals("index.tape", true)

	internal fun missingCompanion(file: File): String? {
		val parent = file.absoluteFile.parentFile ?: return file.name
		return when (file.extension.lowercase()) {
			"cue" -> runCatching {
				file.useLines { lines ->
					lines.mapNotNull { trackLine.find(it)?.let { match -> match.groupValues[1].ifEmpty { match.groupValues[2] } } }
						.firstOrNull { track ->
							val name = track.replace('\\', '/')
							val trackPath = File(name)
							val resolved = if (trackPath.isAbsolute) trackPath else parent.resolve(name)
							!readableFile(resolved) && !readableFile(parent.resolve(trackPath.name))
						}
				}
			}.getOrElse { file.name }
			"ccd" -> (file.nameWithoutExtension + ".img").takeUnless { parent.resolve(it).canRead() }
			else -> null
		}
	}
}
