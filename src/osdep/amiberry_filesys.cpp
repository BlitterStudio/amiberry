/*
 * UAE - The Un*x Amiga Emulator
 *
 * Amiberry: Amiga Emulator
 * Filesystem functions
 *
 * Copyright 2025 Dimitris Panokostas
 *
 */

#include "sysconfig.h"
#include "sysdeps.h"

#include "fsdb.h"
#include "options.h"
#include "filesys.h"
#include "zfile.h"
#ifndef _WIN32
#include <unistd.h>
#endif
#include <algorithm>
#include <list>
#include <memory>
#include <dirent.h>
#include <iostream>
#include <mutex>

#include <filesystem>
namespace fs = std::filesystem;

#include <set>
#include <unordered_set>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <io.h>
#else
#include <sys/mman.h>
#endif

#ifdef _WIN32
// Windows compatibility: POSIX functions not available on Windows
#include <sys/utime.h>

// localtime_r / gmtime_r: Windows equivalents have swapped args
static inline struct tm* localtime_r(const time_t* timep, struct tm* result) {
	return localtime_s(result, timep) == 0 ? result : nullptr;
}
static inline struct tm* gmtime_r(const time_t* timep, struct tm* result) {
	return gmtime_s(result, timep) == 0 ? result : nullptr;
}

// lstat: Windows has no symlinks in the traditional sense, use stat
#define lstat stat

// S_ISLNK: not meaningful on Windows
#ifndef S_ISLNK
#define S_ISLNK(m) 0
#endif

#ifndef LIBRETRO
// mkdir: Windows _mkdir takes only 1 argument (standalone only;
// LIBRETRO builds use posixemu_mkdir via sysdeps.h macros)
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#endif

// sync: no-op on Windows
#define sync()

// strcasestr: not available on Windows, provide a replacement
static inline const char* strcasestr(const char* haystack, const char* needle)
{
	if (!needle[0]) return haystack;
	for (; *haystack; ++haystack) {
		const char* h = haystack;
		const char* n = needle;
		while (*h && *n && tolower((unsigned char)*h) == tolower((unsigned char)*n)) {
			++h; ++n;
		}
		if (!*n) return haystack;
	}
	return nullptr;
}

// utimes: use _utime on Windows
#include <sys/types.h>
#ifndef _TIMEVAL_DEFINED
#define _TIMEVAL_DEFINED
struct timeval {
	long tv_sec;
	long tv_usec;
};
#endif
static inline int utimes(const char* path, const struct timeval tv[2])
{
	struct _utimbuf ut;
	if (tv) {
		ut.actime = tv[0].tv_sec;
		ut.modtime = tv[1].tv_sec;
	} else {
		ut.actime = time(nullptr);
		ut.modtime = time(nullptr);
	}
	return _utime(path, &ut);
}
#endif /* _WIN32 */

#include "android_shared_media.h"
#include "crc32.h"
#include "fsdb_host.h"
#include "host_fs.h"
#include "uae.h"

#ifdef __MACH__
#include <CoreFoundation/CoreFoundation.h>
#endif

#if defined(__ANDROID__) && !defined(LIBRETRO)
#include <jni.h>
#include <utility>

namespace {

class shared_media_fd {
public:
	explicit shared_media_fd(int fd) : fd_(fd) {}
	shared_media_fd(const shared_media_fd&) = delete;
	shared_media_fd& operator=(const shared_media_fd&) = delete;
	~shared_media_fd()
	{
		if (fd_ >= 0) {
			const int error = errno;
			close(fd_);
			errno = error;
		}
	}
	int get() const { return fd_; }
	int release() { return std::exchange(fd_, -1); }

private:
	int fd_;
};

int shared_media_java_open(const char* path, const char* mode)
{
	auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
	if (!env)
		return -1;
	if (env->PushLocalFrame(4) < 0) {
		env->ExceptionClear();
		return -1;
	}
	const auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
	const auto clazz = activity ? env->GetObjectClass(activity) : nullptr;
	const auto method = clazz ? env->GetMethodID(clazz, "openSharedMedia",
		"(Ljava/lang/String;Ljava/lang/String;)I") : nullptr;
	const auto java_path = method ? env->NewStringUTF(path) : nullptr;
	const auto java_mode = java_path ? env->NewStringUTF(mode) : nullptr;
	int fd = -1;
	if (java_mode) {
		const auto result = env->CallIntMethod(activity, method, java_path, java_mode);
		if (!env->ExceptionCheck())
			fd = result;
	}
	if (env->ExceptionCheck())
		env->ExceptionClear();
	env->PopLocalFrame(nullptr);
	return fd;
}

} // namespace

int android_shared_media::open(const char* path, int flags)
{
	if (!is_document(path)) {
		errno = ENOENT;
		return -1;
	}
	if (flags != O_RDONLY && flags != O_RDWR) {
		errno = EINVAL;
		return -1;
	}
	// References use ASCII base64url and a sanitized ASCII filename. Do
	// not pass malformed config bytes to JNI's modified UTF-8 decoder.
	for (const unsigned char* p = reinterpret_cast<const unsigned char*>(path); *p; ++p) {
		if (*p < ' ' || *p > '~') {
			errno = EINVAL;
			return -1;
		}
	}
	shared_media_fd fd(shared_media_java_open(path, flags == O_RDWR ? "rw" : "r"));
	if (fd.get() < 0) {
		errno = EACCES;
		return -1;
	}
	const int access = fcntl(fd.get(), F_GETFL);
	if (access < 0)
		return -1;
	if ((access & (O_APPEND | O_ACCMODE)) != flags) {
		errno = EACCES;
		return -1;
	}
	if (lseek(fd.get(), 0, SEEK_SET) < 0)
		return -1;
	return fd.release();
}
#endif

struct my_opendir_s {
	host_dir dir;
	std::unordered_set<std::string> uaem_basenames;
};

struct my_openfile_s {
	int fd{};
	char* path{};
	bool touched{};
	bool explicit_time_set{};
};

#ifdef AMIBERRY

// NFD → NFC for Latin-1: recompose ASCII + combining mark into precomposed UTF-8
static std::string normalize_nfd_for_latin1(const std::string_view input)
{
	std::string result;
	result.reserve(input.size());

	for (size_t i = 0; i < input.size(); ++i) {
		if (i + 1 < input.size() && !result.empty() &&
			static_cast<unsigned char>(input[i]) == 0xCC) {

			const unsigned char combining = static_cast<unsigned char>(input[i + 1]);
			const unsigned char base = static_cast<unsigned char>(result.back());
			uint8_t precomposed = 0;

			switch (combining) {
				case 0x80: // U+0300 COMBINING GRAVE ACCENT
					switch (base) {
						case 'A': precomposed = 0xC0; break; case 'E': precomposed = 0xC8; break;
						case 'I': precomposed = 0xCC; break; case 'O': precomposed = 0xD2; break;
						case 'U': precomposed = 0xD9; break;
						case 'a': precomposed = 0xE0; break; case 'e': precomposed = 0xE8; break;
						case 'i': precomposed = 0xEC; break; case 'o': precomposed = 0xF2; break;
						case 'u': precomposed = 0xF9; break;
					}
					break;
				case 0x81: // U+0301 COMBINING ACUTE ACCENT
					switch (base) {
						case 'A': precomposed = 0xC1; break; case 'E': precomposed = 0xC9; break;
						case 'I': precomposed = 0xCD; break; case 'O': precomposed = 0xD3; break;
						case 'U': precomposed = 0xDA; break; case 'Y': precomposed = 0xDD; break;
						case 'a': precomposed = 0xE1; break; case 'e': precomposed = 0xE9; break;
						case 'i': precomposed = 0xED; break; case 'o': precomposed = 0xF3; break;
						case 'u': precomposed = 0xFA; break; case 'y': precomposed = 0xFD; break;
					}
					break;
				case 0x82: // U+0302 COMBINING CIRCUMFLEX ACCENT
					switch (base) {
						case 'A': precomposed = 0xC2; break; case 'E': precomposed = 0xCA; break;
						case 'I': precomposed = 0xCE; break; case 'O': precomposed = 0xD4; break;
						case 'U': precomposed = 0xDB; break;
						case 'a': precomposed = 0xE2; break; case 'e': precomposed = 0xEA; break;
						case 'i': precomposed = 0xEE; break; case 'o': precomposed = 0xF4; break;
						case 'u': precomposed = 0xFB; break;
					}
					break;
				case 0x83: // U+0303 COMBINING TILDE
					switch (base) {
						case 'A': precomposed = 0xC3; break; case 'N': precomposed = 0xD1; break;
						case 'O': precomposed = 0xD5; break;
						case 'a': precomposed = 0xE3; break; case 'n': precomposed = 0xF1; break;
						case 'o': precomposed = 0xF5; break;
					}
					break;
				case 0x88: // U+0308 COMBINING DIAERESIS
					switch (base) {
						case 'A': precomposed = 0xC4; break; case 'E': precomposed = 0xCB; break;
						case 'I': precomposed = 0xCF; break; case 'O': precomposed = 0xD6; break;
						case 'U': precomposed = 0xDC; break;
						case 'a': precomposed = 0xE4; break; case 'e': precomposed = 0xEB; break;
						case 'i': precomposed = 0xEF; break; case 'o': precomposed = 0xF6; break;
						case 'u': precomposed = 0xFC; break; case 'y': precomposed = 0xFF; break;
					}
					break;
				case 0x8A: // U+030A COMBINING RING ABOVE
					switch (base) {
						case 'A': precomposed = 0xC5; break;
						case 'a': precomposed = 0xE5; break;
					}
					break;
				case 0xA7: // U+0327 COMBINING CEDILLA
					switch (base) {
						case 'C': precomposed = 0xC7; break;
						case 'c': precomposed = 0xE7; break;
					}
					break;
			}

			if (precomposed) {
				result.back() = static_cast<char>(0xC0 | (precomposed >> 6));
				result += static_cast<char>(0x80 | (precomposed & 0x3F));
				++i;
				continue;
			}
		}

		result += input[i];
	}

	return result;
}

[[nodiscard]] bool utf8_to_latin1_string(const std::string_view input, std::string& output)
{
    // Fast path for ASCII-only content (bytes < 128)
    bool ascii_only = true;
    for (unsigned char c : input) {
        if (c >= 128) {
            ascii_only = false;
            break;
        }
    }

    if (ascii_only) {
        output.assign(input);
        return true;
    }

#ifdef __APPLE__
    const std::string normalized = normalize_nfd_for_latin1(input);
#else
    const std::string_view normalized = input;
#endif

    const size_t invalid_chars = amiberry_utf8_to_latin1(normalized, output);

    // Log if significant number of characters were invalid (rate-limited)
    if (invalid_chars > 0 && invalid_chars > normalized.size() / 10) {
        static int log_count = 0;
        if (log_count < 5) {
            write_log(_T("utf8_to_latin1_string: %zu invalid characters found in string of length %zu\n"),
                     invalid_chars, normalized.size());
            log_count++;
            if (log_count == 5)
                write_log(_T("utf8_to_latin1_string: further conversion warnings suppressed\n"));
        }
    }

    return invalid_chars == 0;
}

#endif

// Helper function to copy UTF 8 string to C string
#ifdef __MACH__
std::string CFStringCopyUTF8String(CFStringRef aString) {
	if (aString == NULL) {
		return NULL;
	}

	CFIndex length = CFStringGetLength(aString);
	CFIndex maxSize =
	CFStringGetMaximumSizeForEncoding(length,
									  kCFStringEncodingUTF8);
	char *temp = (char *)malloc(maxSize);
	std::string buffer; 
	if (CFStringGetCString(aString, temp, maxSize,
						   kCFStringEncodingUTF8)) {
	buffer = std::string(temp);
		return buffer;
	}
	return NULL;
}
#endif

[[nodiscard]] std::string prefix_with_application_directory_path(std::string currentpath)
{
	if (currentpath.empty()) {
		write_log("prefix_with_application_directory_path: Empty path provided\n");
		return {};
	}

#ifdef __MACH__
	try {
		// Get the main bundle
		CFBundleRef mainBundle = CFBundleGetMainBundle();
		if (!mainBundle) {
			write_log("prefix_with_application_directory_path: Cannot fetch main bundle\n");
			return std::string(currentpath);
		}

		// Create URL for resource
		CFStringRef cfPath = CFStringCreateWithCString(nullptr,
			currentpath.data(),
			kCFStringEncodingUTF8);
		if (!cfPath) {
			write_log("prefix_with_application_directory_path: Failed to create CFString\n");
			return std::string(currentpath);
		}

		// Use RAII for CFString cleanup
		struct CFStringReleaser {
			CFStringRef ref;
			~CFStringReleaser() { if (ref) CFRelease(ref); }
		} pathGuard{ cfPath };

		CFURLRef appUrlRef = CFBundleCopyResourceURL(mainBundle, cfPath, nullptr, nullptr);
		if (!appUrlRef) {
			write_log("prefix_with_application_directory_path: Failed to get resource URL\n");
			return std::string(currentpath);
		}

		// Use RAII for CFURL cleanup
		struct CFURLReleaser {
			CFURLRef ref;
			~CFURLReleaser() { if (ref) CFRelease(ref); }
		} urlGuard{ appUrlRef };

		CFStringRef pathRef = nullptr;
		if (!CFURLCopyResourcePropertyForKey(appUrlRef, kCFURLPathKey, &pathRef, nullptr) || !pathRef) {
			write_log("prefix_with_application_directory_path: Unable to fetch App bundle file path\n");
			return std::string(currentpath);
		}

		// Use RAII for path cleanup
		struct CFPathReleaser {
			CFStringRef ref;
			~CFPathReleaser() { if (ref) CFRelease(ref); }
		} resultGuard{ pathRef };

		return CFStringCopyUTF8String(pathRef);
	}
	catch (const std::exception& e) {
		write_log("prefix_with_application_directory_path: Exception: %s\n", e.what());
		return std::string(currentpath);
		return std::string(currentpath);
	}
#elif defined(__ANDROID__)
    const char *path = SDL_GetAndroidExternalStoragePath();
    if (path) {
        std::string result(path);
        result += "/";
        result += currentpath;
        return result;
    }
    return std::string(currentpath);
#else
	try {
		if (const auto env_dir = std::getenv("EXTERNAL_FILES_DIR")) {
			std::string result;
			result.reserve(std::strlen(env_dir) + currentpath.length() + 1);
			result = env_dir;
			result += '/';
			result += currentpath;
			return result;
		}
		return std::string(currentpath);
	}
	catch (const std::exception& e) {
		write_log("prefix_with_application_directory_path: Exception: %s\n", e.what());
		return std::string(currentpath);
	}
#endif
}

std::string prefix_with_data_path(const std::string& filename)
{
#ifdef __MACH__
	CFBundleRef mainBundle = CFBundleGetMainBundle();
	if (mainBundle == NULL)
	{
		printf("Can't fetch main bundle\n");
		return filename;
	}
	std::string filePath = "data/" + filename;
	CFURLRef dataFileURL = CFBundleCopyResourceURL(mainBundle, CFStringCreateWithCString(NULL, filePath.c_str(), kCFStringEncodingASCII), NULL, NULL);
	if (dataFileURL == NULL)
	{
		printf("Can't fetch dataFileUrl\n");
		return filename;
	}
	CFStringRef path;
	if (!CFURLCopyResourcePropertyForKey(dataFileURL, kCFURLPathKey, &path, NULL))
	{
		printf("Can't find file path\n");
		return filename;
	}
	filePath = CFStringCopyUTF8String(path);
	return filePath;
#elif defined(__ANDROID__)
    const char *path = SDL_GetAndroidExternalStoragePath();
    if (path) {
        std::string result(path);
        result += "/data/";
        result += filename;
        return result;
    }
    return filename;
#else
	auto result = get_data_path();
	return result.append(filename);
#endif
}

[[nodiscard]] int my_setcurrentdir(const TCHAR* curdir, TCHAR* oldcur)
{
	try {
		// Store current directory if requested
		if (oldcur != nullptr) {
			if (!getcwd(oldcur, MAX_DPATH)) {
				write_log("my_setcurrentdir: Failed to get current directory: %s\n", strerror(errno));
				return -1;
			}
		}

		// Change directory if requested
		if (curdir != nullptr) {
			if (chdir(curdir) != 0) {
				write_log("my_setcurrentdir: Failed to change directory to '%s': %s\n",
					curdir, strerror(errno));
				return -1;
			}
		}

		return 0;
	}
	catch (const std::exception& e) {
		write_log("my_setcurrentdir: Exception occurred: %s\n", e.what());
		return -1;
	}
}

[[nodiscard]] bool my_chmod(const TCHAR* name, uae_u32 mode) noexcept
{
	// Input validation
	if (!name) {
		write_log("my_chmod: null filename provided\n");
		return false;
	}

	try {
		// Use std::filesystem for path handling
		const auto output = nname_to_host(name);
		const fs::path filepath = host_path(output);

		// Get current file status
		std::error_code ec;
		auto perms = fs::status(filepath, ec).permissions();
		if (ec) {
			write_log("my_chmod: stat on file %s failed: %s\n",
				output.c_str(), ec.message().c_str());
			return false;
		}

		// Calculate new permissions
		// Clear write permission bits first
		perms &= ~(fs::perms::owner_write |
			fs::perms::group_write |
			fs::perms::others_write);

		// Set new write permissions if requested
		if (mode & FILEFLAG_WRITE) {
			perms |= fs::perms::owner_write;
		}

		// Apply new permissions
		fs::permissions(filepath, perms, ec);
		if (ec) {
			write_log("my_chmod: chmod on file %s failed: %s\n",
				output.c_str(), ec.message().c_str());
			return false;
		}

		return true;
	}
	catch (const std::exception& e) {
		write_log("my_chmod: Exception while processing %s: %s\n",
			name, e.what());
		return false;
	}
}


[[nodiscard]] static long get_mtime_usec(const STAT& st) noexcept
{
#ifdef _WIN32
	return 0;
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__)
	return static_cast<long>(st.st_mtimespec.tv_nsec / 1000);
#else
	return static_cast<long>(st.st_mtim.tv_nsec / 1000);
#endif
}

[[nodiscard]] bool my_stat(const TCHAR* name, struct mystat* statbuf) noexcept
{
	try {
		// Input validation
		if (!name || !statbuf) {
			write_log("my_stat: null argument(s) provided\n");
			return false;
		}

		STAT st{};
		if (android_shared_media::is_path(name)) {
			if (host_stat(name, &st) != 0)
				return false;
			// POSIX owner permissions do not describe the URI grant.
			statbuf->mode = FILEFLAG_READ;
		} else {
			const auto output = nname_to_host(name);
			std::error_code ec;
			const auto file_status = fs::status(host_path(output), ec);
			if (ec) {
				write_log("my_stat: status check failed for %s: %s\n",
					output.c_str(), ec.message().c_str());
				return false;
			}
			if (host_stat(output.c_str(), &st) != 0) {
				write_log("my_stat: stat failed for %s: %s\n", output.c_str(), strerror(errno));
				return false;
			}
			statbuf->mode = ((file_status.permissions() & fs::perms::owner_read) != fs::perms::none ? FILEFLAG_READ : 0) |
				((file_status.permissions() & fs::perms::owner_write) != fs::perms::none ? FILEFLAG_WRITE : 0);
		}
		statbuf->size = st.st_size;
		statbuf->mtime.tv_sec = st.st_mtime + get_local_time_offset(st.st_mtime);
		statbuf->mtime.tv_usec = static_cast<uae_s32>(get_mtime_usec(st));

		return true;
	}
	catch (const std::exception& e) {
		write_log("my_stat: Exception while processing %s: %s\n",
			name, e.what());
		return false;
	}
}

bool compare_nocase(const std::string& first, const std::string& second)
{
	return std::lexicographical_compare(
		first.begin(), first.end(),
		second.begin(), second.end(),
		[](const unsigned char a, const unsigned char b) {
			return std::tolower(a) < std::tolower(b);
		}
	);
}

#if defined(_WIN32) && !defined(LIBRETRO)
// Host file names are UTF-8 (the native UI, the folder dialog) or, in
// configurations and caches older builds wrote, in the ANSI code page. Well
// formed UTF-8 is UTF-8 and anything else is ANSI, the rule
// my_register_mount_root() applies to mount roots; nname_to_host() output is
// always UTF-8. The process code page is not touched.
static std::wstring to_wide(const char* text)
{
	if (!text || !*text)
		return {};
	const UINT code_page = amiberry_valid_utf8(text) ? CP_UTF8 : CP_ACP;
	const int length = MultiByteToWideChar(code_page, 0, text, -1, nullptr, 0);
	if (length <= 0)
		return {};
	std::wstring wide(static_cast<size_t>(length), L'\0');
	MultiByteToWideChar(code_page, 0, text, -1, wide.data(), length);
	wide.resize(static_cast<size_t>(length) - 1);
	return wide;
}
#endif

std::filesystem::path host_path(const std::string& utf8)
{
#if defined(_WIN32) && !defined(LIBRETRO)
	if (!amiberry_valid_utf8(utf8))
		return std::filesystem::path(to_wide(utf8.c_str()));
#endif
#ifdef __cpp_char8_t
	return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
#else
	return std::filesystem::u8path(utf8);
#endif
}

std::string host_path_utf8(const std::filesystem::path& path)
{
	const auto text = path.u8string();
	return std::string(text.begin(), text.end());
}

static std::mutex mount_roots_mutex;
static std::vector<amiberry_mount_root> mount_roots;

// Entries are never removed: a stale root is still a real host path, so
// keeping it as it is stays correct for the nnames that start with it (see
// amiberry_find_mount_root() for nested mounts).
void my_register_mount_root(const TCHAR* root)
{
	if (!root || !root[0])
		return;
	amiberry_mount_root entry{ root, root, {} };
#ifdef _WIN32
	// Paths from the GUI's file dialogs are UTF-8, paths typed into older
	// builds' configurations may be in the ANSI code page.
	if (!amiberry_valid_utf8(entry.native)) {
		const int wide_length = MultiByteToWideChar(CP_ACP, 0, root, -1, nullptr, 0);
		std::wstring wide(wide_length > 0 ? static_cast<size_t>(wide_length) : 1, L'\0');
		MultiByteToWideChar(CP_ACP, 0, root, -1, wide.data(), wide_length);
		const int length = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
		entry.utf8.assign(length > 0 ? static_cast<size_t>(length) : 1, '\0');
		WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, entry.utf8.data(), length, nullptr, nullptr);
		entry.utf8.resize(entry.utf8.size() - 1);
	}
#endif
#ifdef __APPLE__
	entry.key = normalize_nfd_for_latin1(entry.utf8);
#else
	entry.key = entry.utf8;
#endif
	const std::lock_guard<std::mutex> lock(mount_roots_mutex);
	for (const auto& known : mount_roots) {
		if (known.native == entry.native)
			return;
	}
	mount_roots.push_back(std::move(entry));
}

#ifdef _WIN32
bool my_nname_backslash_is_separator(const TCHAR* nname, size_t len)
{
	// A backslash byte at the end of an ANSI mount root can be part of a character.
	const std::string_view path(nname, len);
	const std::lock_guard<std::mutex> lock(mount_roots_mutex);
	for (const auto& root : mount_roots) {
		if (root.native == path)
			return !root.utf8.empty() && root.utf8.back() == '\\';
	}
	return true;
}
#endif

std::string nname_to_host(const std::string_view nname)
{
	const std::lock_guard<std::mutex> lock(mount_roots_mutex);
	return amiberry_nname_to_host(nname, mount_roots);
}

bool host_to_nname(const std::string_view host, std::string& nname)
{
#ifdef __APPLE__
	const std::string composed = normalize_nfd_for_latin1(host);
	const std::string_view text = composed;
#else
	const std::string_view text = host;
#endif
	const std::lock_guard<std::mutex> lock(mount_roots_mutex);
	return amiberry_host_to_nname(text, mount_roots, nname);
}

FILE* my_fopen(const TCHAR* nname, const TCHAR* mode)
{
	return host_fopen(nname_to_host(nname).c_str(), mode);
}

int my_remove(const TCHAR* nname)
{
	return host_remove(nname_to_host(nname).c_str());
}

#if defined(_WIN32) && !defined(LIBRETRO)
int host_stat(const char* path, STAT* st)
{
	struct _stat64 wide_st {};
	if (_wstat64(to_wide(path).c_str(), &wide_st) != 0)
		return -1;
	*st = STAT{};
	st->st_dev = wide_st.st_dev;
	st->st_ino = wide_st.st_ino;
	st->st_mode = wide_st.st_mode;
	st->st_nlink = wide_st.st_nlink;
	st->st_uid = wide_st.st_uid;
	st->st_gid = wide_st.st_gid;
	st->st_rdev = wide_st.st_rdev;
	st->st_size = static_cast<decltype(st->st_size)>(wide_st.st_size);
	st->st_atime = static_cast<decltype(st->st_atime)>(wide_st.st_atime);
	st->st_mtime = static_cast<decltype(st->st_mtime)>(wide_st.st_mtime);
	st->st_ctime = static_cast<decltype(st->st_ctime)>(wide_st.st_ctime);
	return 0;
}

int host_open(const char* path, int flags, int mode)
{
	return _wopen(to_wide(path).c_str(), flags, mode);
}

FILE* host_fopen(const char* path, const char* mode)
{
	return _wfopen(to_wide(path).c_str(), to_wide(mode).c_str());
}

int host_rename(const char* from, const char* to)
{
	return _wrename(to_wide(from).c_str(), to_wide(to).c_str());
}

int host_remove(const char* path)
{
	return _wremove(to_wide(path).c_str());
}

int host_mkdir(const char* path)
{
	return _wmkdir(to_wide(path).c_str());
}

int host_rmdir(const char* path)
{
	return _wrmdir(to_wide(path).c_str());
}

int host_chmod(const char* path, int mode)
{
	return _wchmod(to_wide(path).c_str(), mode);
}

int host_utime(const char* path, struct _utimbuf* times)
{
	return _wutime(to_wide(path).c_str(), times);
}

bool host_dir::open(const char* path)
{
	close();
	dir_ = _wopendir(to_wide(path).c_str());
	return dir_ != nullptr;
}

int host_dir::close()
{
	if (!dir_)
		return 0;
	const int result = _wclosedir(dir_);
	dir_ = nullptr;
	return result;
}

const char* host_dir::next()
{
	if (!dir_)
		return nullptr;
	while (const _wdirent* entry = _wreaddir(dir_)) {
		const int length = WideCharToMultiByte(CP_UTF8, 0, entry->d_name, -1, nullptr, 0, nullptr, nullptr);
		if (length <= 0)
			continue;
		name_.resize(static_cast<size_t>(length));
		WideCharToMultiByte(CP_UTF8, 0, entry->d_name, -1, name_.data(), length, nullptr, nullptr);
		name_.resize(static_cast<size_t>(length) - 1);
		return name_.c_str();
	}
	return nullptr;
}
#else
int host_stat(const char* path, STAT* st)
{
#if defined(__ANDROID__) && !defined(LIBRETRO)
	if (android_shared_media::is_path(path)) {
		const shared_media_fd fd(android_shared_media::open(path, O_RDONLY));
		return fd.get() < 0 ? -1 : fstat(fd.get(), st);
	}
#endif
	return stat(path, st);
}

int host_open(const char* path, int flags, int mode)
{
#if defined(__ANDROID__) && !defined(LIBRETRO)
	if (android_shared_media::is_path(path))
		return android_shared_media::open(path, flags);
#endif
	return open(path, flags, mode);
}

FILE* host_fopen(const char* path, const char* mode)
{
#if defined(__ANDROID__) && !defined(LIBRETRO)
	if (android_shared_media::is_path(path)) {
		int flags;
		if (!strcmp(mode, "r") || !strcmp(mode, "rb")) {
			flags = O_RDONLY;
		} else if (!strcmp(mode, "r+") || !strcmp(mode, "r+b") || !strcmp(mode, "rb+")) {
			flags = O_RDWR;
		} else {
			errno = EINVAL;
			return nullptr;
		}
		shared_media_fd fd(android_shared_media::open(path, flags));
		if (fd.get() < 0)
			return nullptr;
		FILE* stream = fdopen(fd.get(), mode);
		if (stream)
			fd.release();
		return stream;
	}
#endif
	return fopen(path, mode);
}

int host_rename(const char* from, const char* to)
{
	return rename(from, to);
}

int host_remove(const char* path)
{
	// unlink(), not remove(): the libretro core maps unlink() to its VFS.
	return unlink(path);
}

int host_mkdir(const char* path)
{
	return mkdir(path, 0755);
}

int host_rmdir(const char* path)
{
	return rmdir(path);
}

int host_chmod(const char* path, int mode)
{
	return chmod(path, mode);
}

#ifdef _WIN32
int host_utime(const char* path, struct _utimbuf* times)
{
	return _utime(path, times);
}
#endif

bool host_dir::open(const char* path)
{
	close();
	dir_ = opendir(path);
	return dir_ != nullptr;
}

int host_dir::close()
{
	if (!dir_)
		return 0;
	const int result = closedir(dir_);
	dir_ = nullptr;
	return result;
}

const char* host_dir::next()
{
	if (!dir_)
		return nullptr;
	const dirent* entry = readdir(dir_);
	return entry ? entry->d_name : nullptr;
}
#endif

struct my_opendir_s* my_opendir(const TCHAR* name, const TCHAR* mask)
{
	if (!name) {
		write_log("my_opendir: null directory name provided\n");
		return nullptr;
	}

	auto mod = std::make_unique<my_opendir_s>();
	if (!mod) {
		write_log("my_opendir: memory allocation failed\n");
		return nullptr;
	}

	const auto output = nname_to_host(name);
	if (!mod->dir.open(output.c_str())) {
		write_log("my_opendir: opendir on directory %s failed\n", name);
		return nullptr;
	}

	return mod.release();
}

struct my_opendir_s* my_opendir(const TCHAR* name) {
	return my_opendir(name, _T("*.*"));
}

void my_closedir(struct my_opendir_s* mod)
{
	if (!mod) {
		return;
	}

	if (mod->dir.close() != 0) {
		write_log("my_closedir: closedir on directory failed: %s\n", strerror(errno));
	}

	delete mod;
}

int my_readdir(struct my_opendir_s* mod, TCHAR* name)
{
	if (!mod || !name) {
		write_log("my_readdir: null argument(s) provided\n");
		return 0;
	}

	static const std::set<std::string> ignoreList = { ".", "..", "_UAEFSDB.___", "Thumbs.db", ".DS_Store", "UAEFS.ini" };

	while (true) {
		const char* entry = mod->dir.next();
		if (!entry) {
			return 0;
		}

		const std::string result(entry);
		const int len = result.length();

		if (ignoreList.find(result) != ignoreList.end()) {
			continue;
		}

		if (len > 5 && result.compare(len - 5, 5, ".uaem") == 0) {
			mod->uaem_basenames.insert(result.substr(0, len - 5));
			continue;
		}

		std::string string_output;
		if (!utf8_to_latin1_string(result, string_output)) {
			static std::set<std::string> logged_names;
			if (logged_names.size() < 20 && logged_names.find(result) == logged_names.end()) {
				write_log("my_readdir: skipping non-Latin-1 filename: %s\n", result.c_str());
				logged_names.insert(result);
			}
			continue;
		}

		_tcscpy(name, string_output.c_str());
		return 1;
	}
}

bool my_existslink(const char* name)
{
	if (!name) {
		write_log("my_existslink: null file name provided\n");
		return false;
	}

	STAT st{};
	if (lstat(name, &st) != 0) {
		write_log("my_existslink: lstat on file %s failed: %s\n", name, strerror(errno));
		return false;
	}

	return S_ISLNK(st.st_mode);
}

bool my_existsfile2(const char* name)
{
	if (!name) return false;
	if (android_shared_media::is_path(name)) {
		STAT st{};
		return host_stat(name, &st) == 0 && S_ISREG(st.st_mode);
	}
	std::error_code ec;
	const fs::path path = host_path(name);
	return fs::exists(path, ec) && fs::is_regular_file(path, ec);
}

bool my_existsfiledir(const char *name)
{
	if (!name) return false;
	if (android_shared_media::is_path(name))
		return my_existsfile2(name);
	const auto output = nname_to_host(name);
	STAT st;
	if (host_stat(output.c_str(), &st) == 0)
		return true;

	if (errno == ENOENT || errno == ENOTDIR)
		return false;

	return true;
}

bool my_existsfile(const char* name)
{
	if (!name) return false;
	if (android_shared_media::is_path(name))
		return my_existsfile2(name);
	const auto output = nname_to_host(name);
	const fs::path path = host_path(output);
	return fs::exists(path) && fs::is_regular_file(path);
}

bool my_existsdir(const char* name)
{
	if (!name || android_shared_media::is_path(name)) return false;
	const auto output = nname_to_host(name);
	const fs::path path = host_path(output);
	return fs::exists(path) && fs::is_directory(path);
}

uae_s64 my_fsize(struct my_openfile_s* mos)
{
	if (!mos) {
		write_log("my_fsize: null pointer provided\n");
		return -1;
	}

	STAT st{};
	if (fstat(mos->fd, &st) != 0) {
		write_log("my_fsize: fstat on file %s failed: %s\n", mos->path, strerror(errno));
		return -1;
	}

	return static_cast<uae_s64>(st.st_size);
}

int my_getvolumeinfo(const char* root)
{
	if (!root) {
		write_log("my_getvolumeinfo: null pointer provided\n");
		return -1;
	}

	STAT st{};
	// lstat() on POSIX so a symlinked root is not followed, as before; the
	// Windows narrow call would read a UTF-8 root in the ANSI code page.
#if defined(_WIN32)
	if (host_stat(nname_to_host(root).c_str(), &st) != 0) {
#else
	if (lstat(root, &st) != 0) {
#endif
		write_log("my_getvolumeinfo: lstat on file %s failed: %s\n", root, strerror(errno));
		return -1;
	}

	if (!S_ISDIR(st.st_mode)) {
		write_log("my_getvolumeinfo: %s is not a directory\n", root);
		return -2;
	}

	return MYVOLUMEINFO_STREAMS;
}

bool fs_path_exists(const std::string& s)
{
	if (s.empty()) {
		write_log("fs_path_exists: empty string provided\n");
		return false;
	}

	const auto output = nname_to_host(s);
	STAT buffer{};
	return host_stat(output.c_str(), &buffer) == 0;
}

struct my_openfile_s* my_open(const TCHAR* name, int flags)
{
	if (!name) {
		write_log("my_open: null pointer provided\n");
		return nullptr;
	}

	auto mos = std::make_unique<my_openfile_s>();
	if (!mos) {
		write_log("my_open: memory allocation failed\n");
		return nullptr;
	}

	const auto output = nname_to_host(name);
	mos->fd = host_open(output.c_str(), flags, 0660);

	if (mos->fd == -1) {
		write_log("my_open: open on file %s failed: %s\n", name, strerror(errno));
		return nullptr;
	}

	mos->path = strdup(name);
	mos->touched = false;
	mos->explicit_time_set = false;
	if (flags & O_TRUNC) {
		mos->touched = true;
		mos->explicit_time_set = false;
		fsdb_sync_file_time_from_host(mos->path);
	}
	return mos.release();
}

void my_close(struct my_openfile_s* mos)
{
	if (!mos) {
		return;
	}

	if (close(mos->fd) != 0) {
		write_log("my_close: close on file %s failed: %s\n", mos->path, strerror(errno));
	} else if (mos->touched) {
		if (!mos->explicit_time_set && !my_utime(mos->path, nullptr)) {
			write_log("my_close: failed to update timestamp on file %s\n", mos->path);
		}
		fsdb_sync_file_time_from_host(mos->path);
	}

	free(mos->path);
	delete mos;
}

unsigned int my_read(struct my_openfile_s* mos, void* b, unsigned int size)
{
	if (!mos) {
		write_log("my_read: null file pointer provided\n");
		return 0;
	}

	if (!b) {
		write_log("my_read: null buffer pointer provided\n");
		return 0;
	}

	ssize_t bytes_read = read(mos->fd, b, size);
	if (bytes_read == -1) {
		write_log("my_read: read on file %s failed with error %s\n", mos->path, strerror(errno));
		return 0;
	}

	if (bytes_read < size) {
		write_log("my_read: read on file %s returned less bytes than requested\n", mos->path);
	}

	return static_cast<unsigned int>(bytes_read);
}

void my_set_time_explicit(struct my_openfile_s* mos) noexcept
{
	if (mos) {
		mos->explicit_time_set = true;
	}
}

[[nodiscard]] unsigned int my_write(struct my_openfile_s* mos, void* b, unsigned int size)
{
	// Early validation with combined null check message
	if (mos == nullptr || b == nullptr) {
		write_log("my_write: %s\n",
			mos == nullptr ? "null file pointer provided" : "null buffer pointer provided");
		return 0;
	}

	const char* buffer = static_cast<const char*>(b);
	unsigned int total_written = 0;

	// Handle partial writes with retry logic
	while (total_written < size) {
		const ssize_t bytes_written = write(mos->fd,
			buffer + total_written,
			size - total_written);

		if (bytes_written == -1) {
			// Check for interruption and retry
			if (errno == EINTR) {
				continue;
			}

			if (total_written > 0) {
				mos->touched = true;
				mos->explicit_time_set = false;
				fsdb_sync_file_time_from_host(mos->path);
			}
			write_log("my_write: write on file %s failed with error %s after %u bytes\n",
				mos->path, strerror(errno), total_written);
			return total_written; // Return partial progress on error
		}

		if (bytes_written == 0) {
			// No more data can be written
			write_log("my_write: write on file %s stopped after %u of %u bytes\n",
				mos->path, total_written, size);
			break;
		}

		total_written += static_cast<unsigned int>(bytes_written);
		mos->touched = true;
		mos->explicit_time_set = false;
	}

	if (total_written > 0) {
		mos->touched = true;
		fsdb_sync_file_time_from_host(mos->path);
	}

	// Only log if we didn't write everything but didn't hit an error
	if (total_written < size) {
		write_log("my_write: write on file %s wrote %u of %u bytes requested\n",
			mos->path, total_written, size);
	}

	return total_written;
}

[[nodiscard]] int my_mkdir(const TCHAR* path)
{
	if (path == nullptr) {
		write_log("my_mkdir: null path provided\n");
		errno = EINVAL;
		return -1;
	}

	try {
		// Convert input path to UTF-8 for filesystem operations
		const auto utf8_path = nname_to_host(path);

		// Check if directory already exists to provide better error reporting
		std::error_code ec;
		const fs::path dirpath = host_path(utf8_path);
		if (fs::exists(dirpath, ec)) {
			if (fs::is_directory(dirpath, ec)) {
				write_log("my_mkdir: directory %s already exists\n", path);
				errno = EEXIST;
				return -1;
			}
			write_log("my_mkdir: path %s exists but is not a directory\n", path);
			errno = EEXIST;
			return -1;
		}

		// Create all parent directories if they don't exist
		fs::path parent = dirpath.parent_path();
		if (!parent.empty() && !fs::exists(parent, ec)) {
			if (!fs::create_directories(parent, ec)) {
				write_log("my_mkdir: failed to create parent directories for %s: %s\n",
					path, ec.message().c_str());
				if (errno == 0) errno = EIO;
				return -1;
			}
		}

		// Create the actual directory with proper permissions
		if (host_mkdir(utf8_path.c_str()) != 0) {
			write_log("my_mkdir: mkdir on path %s failed: %s\n",
				path, strerror(errno));
			return -1;
		}

		return 0;
	}
	catch (const std::exception& e) {
		write_log("my_mkdir: exception while creating directory %s: %s\n",
			path, e.what());
		errno = EIO;
		return -1;
	}
}

[[nodiscard]] int my_truncate(const TCHAR* name, uae_u64 len)
{
	if (name == nullptr) {
		write_log("my_truncate: null path provided\n");
		return -1;
	}

	try {
		// Convert path to UTF-8 for filesystem operations
		const auto utf8_path = nname_to_host(name);

		// Check if file exists and is writable
		std::error_code ec;
		const fs::path filepath = host_path(utf8_path);
		if (!fs::exists(filepath, ec)) {
			write_log("my_truncate: file %s does not exist\n", name);
			return -1;
		}

		if (!fs::is_regular_file(filepath, ec)) {
			write_log("my_truncate: %s is not a regular file\n", name);
			return -1;
		}

		// Use RAII to ensure file handle is properly closed
		std::unique_ptr<my_openfile_s, decltype(&my_close)> mos(
			my_open(name, O_WRONLY),
			my_close
		);

		if (!mos) {
			write_log("my_truncate: failed to open file %s for truncation\n", name);
			return -1;
		}

#ifdef _WIN32
		if (len > static_cast<uae_u64>(INT_MAX)) {
			write_log("my_truncate: length %llu exceeds maximum file size on Windows\n", len);
			return -1;
		}
		const int result = _chsize(mos->fd, static_cast<int>(len));
#else
		const int result = ftruncate(mos->fd, static_cast<off_t>(len));
#endif

		if (result == -1) {
			write_log("my_truncate: truncating file %s to size %llu failed: %s\n",
				name, len, strerror(errno));
			return -1;
		}

		mos->touched = true;
		mos->explicit_time_set = false;
		fsdb_sync_file_time_from_host(mos->path);
		return 0;
	}
	catch (const std::exception& e) {
		write_log("my_truncate: exception while truncating %s: %s\n",
			name, e.what());
		return -1;
	}
}

[[nodiscard]] static bool remove_extra_file(const char* path, const char* name) noexcept
{
	if (!path || !name) {
		write_log("remove_extra_file: null argument(s) provided\n");
		return false;
	}

	try {
		// Create filesystem path and handle path concatenation properly
		fs::path filepath = host_path(nname_to_host(path));
		if (filepath.empty()) {
			write_log("remove_extra_file: empty path provided\n");
			return false;
		}

		// Make sure path ends with exactly one separator
		if (!filepath.string().empty() && filepath.string().back() != '/') {
			filepath /= "";  // This adds a proper path separator
		}

		// Append filename using proper path concatenation
		filepath /= name;

		// Check if file exists before attempting removal
		std::error_code ec;
		if (!fs::exists(filepath, ec)) {
			// Not considering it an error if file doesn't exist
			return true;
		}

		if (!fs::is_regular_file(filepath, ec)) {
			write_log("remove_extra_file: %s is not a regular file\n", filepath.c_str());
			return false;
		}

		// Attempt to remove the file
		if (!fs::remove(filepath, ec)) {
			write_log("remove_extra_file: failed to remove %s: %s\n",
				filepath.c_str(), ec.message().c_str());
			return false;
		}

		return true;
	}
	catch (const std::exception& e) {
		write_log("remove_extra_file: exception while removing %s/%s: %s\n",
			path, name, e.what());
		return false;
	}
}

[[nodiscard]] bool my_isfilehidden(const char* path) noexcept
{
	if (!path) {
		write_log("my_isfilehidden: null path provided\n");
		return false;
	}

	try {
		const fs::path filepath = host_path(path);

		if (filepath.empty()) {
			write_log("my_isfilehidden: empty path provided\n");
			return false;
		}

#ifdef _WIN32
		// On Windows, check the file attributes using Win32 API
		const DWORD attrs = GetFileAttributesW(filepath.c_str());
		if (attrs == INVALID_FILE_ATTRIBUTES) {
			write_log("my_isfilehidden: failed to get attributes for %s\n", path);
			return false;
		}
		return (attrs & FILE_ATTRIBUTE_HIDDEN) != 0;
#else
		// On Unix-like systems, check if filename starts with '.'
		const std::string filename = filepath.filename().string();
		return !filename.empty() && filename[0] == '.';
#endif
	}
	catch (const std::exception& e) {
		write_log("my_isfilehidden: exception while checking %s: %s\n",
			path, e.what());
		return false;
	}
}

[[nodiscard]] bool my_setfilehidden(const TCHAR* path, bool hidden) noexcept
{
	if (!path) {
		write_log("my_setfilehidden: null path provided\n");
		return false;
	}

	try {
		// Convert to filesystem path and validate
		const fs::path filepath = host_path(path);

		if (filepath.empty()) {
			write_log("my_setfilehidden: empty path provided\n");
			return false;
		}

		std::error_code ec;
		if (!fs::exists(filepath, ec)) {
			write_log("my_setfilehidden: file %s does not exist\n", path);
			return false;
		}

#ifdef _WIN32
		// Windows implementation using file attributes
		const DWORD attrs = GetFileAttributesW(filepath.c_str());
		if (attrs == INVALID_FILE_ATTRIBUTES) {
			write_log("my_setfilehidden: GetFileAttributes failed for %s\n", path);
			return false;
		}

		const DWORD new_attrs = hidden ?
			(attrs | FILE_ATTRIBUTE_HIDDEN) :
			(attrs & ~FILE_ATTRIBUTE_HIDDEN);

		if (!SetFileAttributesW(filepath.c_str(), new_attrs)) {
			write_log("my_setfilehidden: SetFileAttributes failed for %s\n", path);
			return false;
		}
#else
		// Unix implementation using dot prefix
		const fs::path filename = filepath.filename();
		const std::string name = filename.string();

		if (name.empty() || name == "." || name == "..") {
			write_log("my_setfilehidden: invalid filename %s\n", path);
			return false;
		}

		const bool is_currently_hidden = !name.empty() && name[0] == '.';
		if (is_currently_hidden == hidden) {
			// Already in desired state
			return true;
		}

		fs::path new_path = filepath.parent_path();
		if (hidden && !is_currently_hidden) {
			new_path /= "." + name;
		}
		else if (!hidden && is_currently_hidden) {
			new_path /= name.substr(1);
		}

		fs::rename(filepath, new_path, ec);
		if (ec) {
			write_log("my_setfilehidden: rename failed for %s: %s\n",
				path, ec.message().c_str());
			return false;
		}
#endif
		return true;
	}
	catch (const std::exception& e) {
		write_log("my_setfilehidden: exception while processing %s: %s\n",
			path, e.what());
		return false;
	}
}

[[nodiscard]] int my_rmdir(const TCHAR* path) noexcept
{
	if (!path) {
		write_log("my_rmdir: null directory path provided\n");
		errno = ENOENT;
		return -1;
	}

	try {
		// Convert path to UTF-8 and create filesystem path
		const auto utf8_path = nname_to_host(path);
		const fs::path dirpath = host_path(utf8_path);

		// Validate path
		std::error_code ec;
		if (!fs::exists(dirpath, ec)) {
			write_log("my_rmdir: directory %s does not exist\n", path);
			errno = ENOENT;
			return -1;
		}

		if (!fs::is_directory(dirpath, ec)) {
			write_log("my_rmdir: path %s is not a directory\n", path);
			errno = ENOTDIR;
			return -1;
		}

		// First try to remove common system files that might prevent directory deletion
		const std::array<const char*, 2> extra_files = { "Thumbs.db", ".DS_Store" };
		for (const auto& file : extra_files) {
			(void)remove_extra_file(path, file);
		}

		// Check if directory has any real files (skip .uaem sidecars and _UAEFSDB.___)
		bool has_real_files = false;
		for (const auto& entry : fs::directory_iterator(dirpath, ec)) {
			const auto name = host_path_utf8(entry.path().filename());
			if (name == "_UAEFSDB.___") continue;
			if (name.size() > 5 && name.compare(name.size() - 5, 5, ".uaem") == 0) continue;
			has_real_files = true;
			break;
		}

		if (has_real_files) {
			write_log("my_rmdir: directory %s is not empty\n", path);
			errno = ENOTEMPTY;
			return -1;
		}

		// Directory has only metadata files — safe to clean up and remove
		for (const auto& entry : fs::directory_iterator(dirpath, ec)) {
			fs::remove(entry.path(), ec);
		}

		// Remove the directory
		errno = 0;
		int result = host_rmdir(utf8_path.c_str());

		if (result != 0) {
			write_log("my_rmdir: rmdir on directory %s failed: %s\n",
				path, strerror(errno));
			return -1;
		}

		return 0;
	}
	catch (const std::exception& e) {
		write_log("my_rmdir: exception while removing directory %s: %s\n",
			path, e.what());
		errno = EIO;
		return -1;
	}
}

[[nodiscard]] int my_unlink(const TCHAR* path) noexcept
{
	if (!path) {
		write_log("my_unlink: null file path provided\n");
		errno = ENOENT;
		return -1;
	}

	try {
		// Convert to filesystem path and validate
		const auto utf8_path = nname_to_host(path);
		const fs::path filepath = host_path(utf8_path);

		if (filepath.empty()) {
			write_log("my_unlink: empty path provided\n");
			errno = ENOENT;
			return -1;
		}

		// Check file existence and type
		std::error_code ec;
		if (!fs::exists(filepath, ec)) {
			write_log("my_unlink: file %s does not exist\n", path);
			errno = ENOENT;
			return -1;
		}

		if (!fs::is_regular_file(filepath, ec)) {
			write_log("my_unlink: %s is not a regular file\n", path);
			errno = EPERM;
			return -1;
		}

		// Ensure we have write permission to delete
		if (!fs::is_regular_file(filepath) || (fs::status(filepath, ec).permissions() & fs::perms::owner_all) == fs::perms::none) {
			write_log("my_unlink: insufficient permissions to remove %s\n", path);
			errno = EACCES;
			return -1;
		}

		// Attempt to remove the file
		errno = 0;
		if (!fs::remove(filepath, ec)) {
			write_log("my_unlink: remove failed for %s: %s\n",
				path, ec.message().c_str());
			errno = EIO;
			return -1;
		}

		const fs::path uaem_path = host_path(utf8_path + ".uaem");
		if (fs::exists(uaem_path, ec)) {
			fs::remove(uaem_path, ec);
		}

		return 0;
	}
	catch (const std::exception& e) {
		write_log("my_unlink: exception while removing %s: %s\n",
			path, e.what());
		errno = EIO;
		return -1;
	}
}

[[nodiscard]] int my_rename(const TCHAR* oldname, const TCHAR* newname) noexcept
{
	// Input validation with descriptive error message
	if (oldname == nullptr || newname == nullptr) {
		write_log("my_rename: invalid arguments - %s\n",
			oldname == nullptr ? "old filename is null" : "new filename is null");
		errno = EINVAL;
		return -1;
	}

	if (*oldname == '\0' || *newname == '\0') {
		write_log("my_rename: empty filename provided\n");
		errno = EINVAL;
		return -1;
	}

	try {
		// Convert paths to UTF-8 format
		const auto old_output = nname_to_host(oldname);
		const auto new_output = nname_to_host(newname);

		// Check if paths are valid after conversion
		if (old_output.empty() || new_output.empty()) {
			write_log("my_rename: path conversion failed\n");
			errno = EINVAL;
			return -1;
		}

		// Reset errno before operation
		errno = 0;

		// Perform rename operation
		const int result = host_rename(old_output.c_str(), new_output.c_str());

		// Enhanced error reporting with specific error codes
		if (result != 0) {
			const char* error_msg;
			switch (errno) {
			case EACCES:
				error_msg = "Permission denied";
				break;
			case ENOENT:
				error_msg = "Source file doesn't exist";
				break;
			case EEXIST:
				error_msg = "Destination file already exists";
				break;
			case EINVAL:
				error_msg = "Invalid argument";
				break;
			default:
				error_msg = strerror(errno);
			}
			write_log("my_rename: rename from '%s' to '%s' failed: %s (errno=%d)\n",
				oldname, newname, error_msg, errno);
		} else {
			const std::string old_uaem = old_output + ".uaem";
			const std::string new_uaem = new_output + ".uaem";
			if (fs::exists(host_path(old_uaem))) {
				host_rename(old_uaem.c_str(), new_uaem.c_str());
			}
		}

		return result;
	}
	catch (const std::exception& e) {
		write_log("my_rename: unexpected error while renaming '%s' to '%s': %s\n",
			oldname, newname, e.what());
		errno = EIO;
		return -1;
	}
}

/*
 * Atomically replace `filename` with `len` bytes from `data`.
 *
 * The save either fully succeeds (filename holds the new content) or the
 * previous file is left untouched -- there is never a 0-byte or partially
 * written file on disk (issue #1345). On success the data is durable.
 *
 * The raw `filename` is used (no iso_8859_1_to_utf8 conversion): the config
 * loader reads via uae_tfopen() == fopen(path), so the file must be written at
 * the same OS path it will later be read from.
 *
 * Failures of the durability flush (fsync/_commit) that mean "this filesystem
 * cannot flush" (EINVAL/EOPNOTSUPP/ENOTSUP) are tolerated -- the bytes are
 * already written; only crash-durability is waived. Real I/O errors fail the
 * save and leave the original file intact.
 */
#if defined(_WIN32) && !defined(LIBRETRO)
[[nodiscard]] bool my_save_file_atomic(const TCHAR* filename, const void* data, size_t len) noexcept
{
	if (!filename || !data) {
		write_log("my_save_file_atomic: null argument\n");
		return false;
	}

	/* The name is a host path, UTF-8 from the native UI or the ANSI code page
	   from older configurations: host_path() reads either, and the wide calls
	   below never go through the process code page. */
	std::wstring wtarget = host_path(filename).native();
	/* Follow symlinks/reparse points like fopen("w"): resolve to the real file
	   so the replace updates the target rather than clobbering the link. */
	{
		const DWORD attr = GetFileAttributesW(wtarget.c_str());
		if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT)) {
			const HANDLE h = CreateFileW(wtarget.c_str(), 0,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
			if (h != INVALID_HANDLE_VALUE) {
				wchar_t resolved[MAX_PATH];
				const DWORD n = GetFinalPathNameByHandleW(h, resolved, MAX_PATH,
					FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
				CloseHandle(h);
				if (n > 0 && n < MAX_PATH) {
					const wchar_t* rp = resolved;
					if (wcsncmp(rp, L"\\\\?\\", 4) == 0)	/* strip the \\?\ prefix */
						rp += 4;
					wtarget.assign(rp);
				}
			}
		}
	}
	/* Temp name unique per process, thread and call, so two concurrent saves to
	   the same target never share a temp file. */
	static volatile LONG s_tmpseq = 0;
	const LONG seq = InterlockedIncrement(&s_tmpseq);
	const std::wstring wtmp = wtarget + L".tmp."
		+ std::to_wstring((unsigned long)GetCurrentProcessId()) + L"."
		+ std::to_wstring((unsigned long)GetCurrentThreadId()) + L"."
		+ std::to_wstring((unsigned long)seq);
	const std::string target = host_path_utf8(std::filesystem::path(wtarget));
	const std::string tmp = host_path_utf8(std::filesystem::path(wtmp));

	/* Text mode ("w") matches the legacy fopen("w") path so CRLF line endings
	   are preserved byte-for-byte on Windows. */
	FILE* fp = _wfopen(wtmp.c_str(), L"w");
	if (!fp) {
		write_log("my_save_file_atomic: fopen('%s') failed: %s\n", tmp.c_str(), strerror(errno));
		return false;
	}

	const char* p = static_cast<const char*>(data);
	size_t written = 0;
	while (written < len) {
		const size_t n = fwrite(p + written, 1, len - written, fp);
		if (n == 0) {
			write_log("my_save_file_atomic: fwrite to '%s' failed at %zu/%zu bytes: %s\n",
				tmp.c_str(), written, len, strerror(errno));
			fclose(fp);
			_wremove(wtmp.c_str());
			return false;
		}
		written += n;
	}

	if (fflush(fp) != 0) {
		write_log("my_save_file_atomic: fflush '%s' failed: %s\n", tmp.c_str(), strerror(errno));
		fclose(fp);
		_wremove(wtmp.c_str());
		return false;
	}
	if (_commit(_fileno(fp)) != 0) {
		const int e = errno;
		if (e == EINVAL) {
			write_log("my_save_file_atomic: _commit '%s' unsupported (errno=%d), continuing\n", tmp.c_str(), e);
		} else {
			write_log("my_save_file_atomic: _commit '%s' failed: %s\n", tmp.c_str(), strerror(e));
			fclose(fp);
			_wremove(wtmp.c_str());
			return false;
		}
	}
	if (fclose(fp) != 0) {
		write_log("my_save_file_atomic: fclose '%s' failed: %s\n", tmp.c_str(), strerror(errno));
		_wremove(wtmp.c_str());
		return false;
	}

	/* Atomic replace. ReplaceFile preserves the original's attributes/ACLs;
	   it requires the target to exist, so fall back to MoveFileEx for a new
	   file. Both write through to disk for rename durability. */
	bool ok;
	if (GetFileAttributesW(wtarget.c_str()) != INVALID_FILE_ATTRIBUTES) {
		ok = ReplaceFileW(wtarget.c_str(), wtmp.c_str(), nullptr,
			REPLACEFILE_WRITE_THROUGH | REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr) != 0;
		if (!ok) {
			/* Target may have been deleted between the check and here, or its
			   filesystem may not support ReplaceFile. Fall back to a plain
			   atomic replace (loses attribute preservation, but completes). */
			write_log("my_save_file_atomic: ReplaceFileW '%s' failed: %lu, falling back to MoveFileEx\n",
				target.c_str(), GetLastError());
			ok = MoveFileExW(wtmp.c_str(), wtarget.c_str(),
				MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
			if (!ok)
				write_log("my_save_file_atomic: MoveFileEx fallback -> '%s' failed: %lu\n",
					target.c_str(), GetLastError());
		}
	} else {
		ok = MoveFileExW(wtmp.c_str(), wtarget.c_str(),
			MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
		if (!ok)
			write_log("my_save_file_atomic: MoveFileExW -> '%s' failed: %lu\n", target.c_str(), GetLastError());
	}
	if (!ok) {
		_wremove(wtmp.c_str());
		return false;
	}
	return true;
}
#elif defined(_WIN32)
/* libretro on Windows: narrow calls, so the core's VFS layer sees them. */
[[nodiscard]] bool my_save_file_atomic(const TCHAR* filename, const void* data, size_t len) noexcept
{
	if (!filename || !data) {
		write_log("my_save_file_atomic: null argument\n");
		return false;
	}

	std::string target(filename);
	/* Follow symlinks/reparse points like fopen("w"): resolve to the real file
	   so the replace updates the target rather than clobbering the link. */
	{
		const DWORD attr = GetFileAttributesA(target.c_str());
		if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT)) {
			const HANDLE h = CreateFileA(target.c_str(), 0,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
			if (h != INVALID_HANDLE_VALUE) {
				char resolved[MAX_PATH];
				const DWORD n = GetFinalPathNameByHandleA(h, resolved, sizeof(resolved),
					FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
				CloseHandle(h);
				if (n > 0 && n < sizeof(resolved)) {
					const char* rp = resolved;
					if (strncmp(rp, "\\\\?\\", 4) == 0)	/* strip the \\?\ prefix */
						rp += 4;
					target.assign(rp);
				}
			}
		}
	}
	static volatile LONG s_tmpseq = 0;
	const LONG seq = InterlockedIncrement(&s_tmpseq);
	const std::string tmp = target + ".tmp."
		+ std::to_string((unsigned long)GetCurrentProcessId()) + "."
		+ std::to_string((unsigned long)GetCurrentThreadId()) + "."
		+ std::to_string((unsigned long)seq);

	FILE* fp = fopen(tmp.c_str(), "w");
	if (!fp) {
		write_log("my_save_file_atomic: fopen('%s') failed: %s\n", tmp.c_str(), strerror(errno));
		return false;
	}

	const char* p = static_cast<const char*>(data);
	size_t written = 0;
	while (written < len) {
		const size_t n = fwrite(p + written, 1, len - written, fp);
		if (n == 0) {
			write_log("my_save_file_atomic: fwrite to '%s' failed at %zu/%zu bytes: %s\n",
				tmp.c_str(), written, len, strerror(errno));
			fclose(fp);
			remove(tmp.c_str());
			return false;
		}
		written += n;
	}

	if (fflush(fp) != 0) {
		write_log("my_save_file_atomic: fflush '%s' failed: %s\n", tmp.c_str(), strerror(errno));
		fclose(fp);
		remove(tmp.c_str());
		return false;
	}
	if (_commit(_fileno(fp)) != 0) {
		const int e = errno;
		if (e == EINVAL) {
			write_log("my_save_file_atomic: _commit '%s' unsupported (errno=%d), continuing\n", tmp.c_str(), e);
		} else {
			write_log("my_save_file_atomic: _commit '%s' failed: %s\n", tmp.c_str(), strerror(e));
			fclose(fp);
			remove(tmp.c_str());
			return false;
		}
	}
	if (fclose(fp) != 0) {
		write_log("my_save_file_atomic: fclose '%s' failed: %s\n", tmp.c_str(), strerror(errno));
		remove(tmp.c_str());
		return false;
	}

	bool ok;
	if (GetFileAttributesA(target.c_str()) != INVALID_FILE_ATTRIBUTES) {
		ok = ReplaceFileA(target.c_str(), tmp.c_str(), nullptr,
			REPLACEFILE_WRITE_THROUGH | REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr) != 0;
		if (!ok) {
			write_log("my_save_file_atomic: ReplaceFileA '%s' failed: %lu, falling back to MoveFileEx\n",
				target.c_str(), GetLastError());
			ok = MoveFileExA(tmp.c_str(), target.c_str(),
				MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
			if (!ok)
				write_log("my_save_file_atomic: MoveFileEx fallback -> '%s' failed: %lu\n",
					target.c_str(), GetLastError());
		}
	} else {
		ok = MoveFileExA(tmp.c_str(), target.c_str(),
			MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
		if (!ok)
			write_log("my_save_file_atomic: MoveFileExA -> '%s' failed: %lu\n", target.c_str(), GetLastError());
	}
	if (!ok) {
		remove(tmp.c_str());
		return false;
	}
	return true;
}
#else
[[nodiscard]] bool my_save_file_atomic(const TCHAR* filename, const void* data, size_t len) noexcept
{
	if (!filename || !data) {
		write_log("my_save_file_atomic: null argument\n");
		return false;
	}

	/* Follow symlinks like the previous fopen("w") path: if `filename` is a
	   symlink, write through to its real target and leave the link itself
	   intact. Resolving here makes the temp file land in the real target's
	   directory, so the atomic rename replaces the real file (same filesystem)
	   rather than clobbering the symlink. */
	std::string target(filename);
	struct stat lst{};
	if (lstat(target.c_str(), &lst) == 0 && S_ISLNK(lst.st_mode)) {
		char* resolved = realpath(target.c_str(), nullptr);
		if (resolved) {
			target.assign(resolved);
			free(resolved);
		}
		/* If realpath fails (e.g. dangling link) fall back to the link path. */
	}

	/* Preserve the existing file's mode so a private (e.g. 0600) config does
	   not become world-readable after a save. */
	struct stat old_st{};
	const bool have_old_mode = (stat(target.c_str(), &old_st) == 0);

	/* Unique temp in the SAME directory as the target (so rename(2) is atomic
	   and on the same filesystem). mkstemp creates it 0600 and unique, which
	   avoids both a world-readable window and any PID-reuse collision. */
	std::string tmpl = target + ".tmp.XXXXXX";
	const int fd = mkstemp(&tmpl[0]);
	if (fd < 0) {
		write_log("my_save_file_atomic: mkstemp('%s') failed: %s\n", tmpl.c_str(), strerror(errno));
		return false;
	}
	const char* tmpname = tmpl.c_str();

	const char* p = static_cast<const char*>(data);
	size_t written = 0;
	while (written < len) {
		const ssize_t n = write(fd, p + written, len - written);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			write_log("my_save_file_atomic: write '%s' failed at %zu/%zu bytes: %s\n",
				tmpname, written, len, strerror(errno));
			close(fd);
			unlink(tmpname);
			return false;
		}
		if (n == 0) {
			/* write(2) does not return 0 for a regular file with a non-zero
			   count; treat it as an error rather than spinning. */
			write_log("my_save_file_atomic: write '%s' returned 0 at %zu/%zu bytes\n",
				tmpname, written, len);
			close(fd);
			unlink(tmpname);
			return false;
		}
		written += (size_t)n;
	}

	/* Widen to the final mode only now that the full content is on the temp. */
	const mode_t final_mode = have_old_mode ? (old_st.st_mode & 07777) : (mode_t)0644;
	if (fchmod(fd, final_mode) != 0) {
		write_log("my_save_file_atomic: fchmod '%s' to 0%o failed: %s (continuing)\n",
			tmpname, (unsigned)final_mode, strerror(errno));
	}

	if (fsync(fd) != 0) {
		const int e = errno;
		if (e == EINVAL || e == EOPNOTSUPP
#if defined(ENOTSUP) && (ENOTSUP != EOPNOTSUPP)
			|| e == ENOTSUP
#endif
			) {
			write_log("my_save_file_atomic: fsync '%s' unsupported (errno=%d), continuing\n", tmpname, e);
		} else {
			write_log("my_save_file_atomic: fsync '%s' failed: %s\n", tmpname, strerror(e));
			close(fd);
			unlink(tmpname);
			return false;
		}
	}
	if (close(fd) != 0) {
		write_log("my_save_file_atomic: close '%s' failed: %s\n", tmpname, strerror(errno));
		unlink(tmpname);
		return false;
	}

	if (rename(tmpname, target.c_str()) != 0) {
		write_log("my_save_file_atomic: rename '%s' -> '%s' failed: %s\n",
			tmpname, target.c_str(), strerror(errno));
		unlink(tmpname);
		return false;
	}

	/* fsync the parent directory so the rename itself is durable. The save has
	   already succeeded (rename is atomic and the file is visible), so a failure
	   here is a durability warning, not a save failure. */
	std::string dir = target;
	const size_t slash = dir.find_last_of('/');
	if (slash == std::string::npos)
		dir = ".";
	else if (slash == 0)
		dir = "/";
	else
		dir.erase(slash);
#ifndef O_DIRECTORY
#define O_DIRECTORY 0	/* not POSIX-mandated; opening a dir O_RDONLY still works */
#endif
	const int dfd = open(dir.c_str(), O_RDONLY | O_DIRECTORY);
	if (dfd < 0) {
		write_log("my_save_file_atomic: open dir '%s' for fsync failed: %s (save ok, durability not guaranteed)\n",
			dir.c_str(), strerror(errno));
	} else {
		if (fsync(dfd) != 0)
			write_log("my_save_file_atomic: fsync dir '%s' failed: %s (save ok)\n", dir.c_str(), strerror(errno));
		close(dfd);
	}
	return true;
}
#endif

[[nodiscard]] uae_s64 my_lseek(struct my_openfile_s* mos, uae_s64 offset, int whence) noexcept
{
	// Input validation with detailed error reporting
	if (mos == nullptr) {
		write_log("my_lseek: null file descriptor provided\n");
		errno = EBADF;
		return -1;
	}

	if (mos->fd < 0 || mos->path == nullptr) {
		write_log("my_lseek: invalid file descriptor state (fd=%d, path=%s)\n",
			mos->fd, mos->path ? mos->path : "null");
		errno = EBADF;
		return -1;
	}

	// Validate whence parameter
	if (whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END) {
		write_log("my_lseek: invalid whence parameter %d for file %s\n",
			whence, mos->path);
		errno = EINVAL;
		return -1;
	}

	// Reset errno before operation
	errno = 0;

	// Perform seek operation with proper type casting
	const auto result = static_cast<uae_s64>(
		lseek(mos->fd, static_cast<off_t>(offset), whence)
		);

	// Enhanced error reporting with specific error conditions
	if (result == -1) {
		const char* whence_str = whence == SEEK_SET ? "SEEK_SET" :
			whence == SEEK_CUR ? "SEEK_CUR" :
			whence == SEEK_END ? "SEEK_END" : "unknown";

		const char* error_msg;
		switch (errno) {
		case EINVAL:
			error_msg = "Invalid offset or whence parameter";
			break;
		case EBADF:
			error_msg = "Bad file descriptor";
			break;
		case ESPIPE:
			error_msg = "Resource is a pipe or FIFO";
			break;
		case ENXIO:
			error_msg = "Device does not support seek";
			break;
		default:
			error_msg = strerror(errno);
		}

		write_log("my_lseek: seek failed on file %s (offset=%lld, whence=%s): %s\n",
			mos->path, static_cast<long long>(offset), whence_str, error_msg);
	}

	return result;
}

[[nodiscard]] FILE* my_opentext(const TCHAR* name) noexcept
{
	// Input validation with descriptive error message
	if (name == nullptr || *name == '\0') {
		write_log("my_opentext: %s\n",
			name == nullptr ? "null filename provided" : "empty filename provided");
		return nullptr;
	}

	if (android_shared_media::is_path(name))
		return host_fopen(name, "rb");

	try {
		// zfile's text opener receives a UTF-8 host path, not a guest
		// filesystem nname. Converting it as Latin-1 double-encodes it.

		// Check if file exists and is readable before attempting to open
		std::error_code ec;
		const fs::path filepath = host_path(name);
		if (!fs::exists(filepath, ec)) {
			write_log("my_opentext: file '%s' does not exist\n", name);
			return nullptr;
		}

		if (!fs::is_regular_file(filepath, ec)) {
			write_log("my_opentext: '%s' is not a regular file\n", name);
			return nullptr;
		}

		// Reset errno before operation
		errno = 0;

		// Open file with binary mode and read-only access
		FILE* file = host_fopen(name, "rb");

		// Enhanced error reporting
		if (file == nullptr) {
			const char* error_msg;
			switch (errno) {
			case EACCES:
				error_msg = "Permission denied";
				break;
			case EMFILE:
				error_msg = "Too many open files";
				break;
			case ENOMEM:
				error_msg = "Out of memory";
				break;
			default:
				error_msg = strerror(errno);
			}
			write_log("my_opentext: failed to open '%s': %s (errno=%d)\n",
				name, error_msg, errno);
		}

		return file;
	}
	catch (const std::exception& e) {
		write_log("my_opentext: exception while opening '%s': %s\n",
			name, e.what());
		return nullptr;
	}
}

bool my_createshortcut(const char* source, const char* target, const char* description)
{
	return false;
}

[[nodiscard]] bool my_resolvesoftlink(TCHAR* linkfile, int size, bool linkonly) noexcept
{
	// Input validation
	if (linkfile == nullptr || size <= 0) {
		write_log("my_resolvesoftlink: invalid arguments (linkfile=%p, size=%d)\n",
			static_cast<void*>(linkfile), size);
		return false;
	}

	try {
		// Convert path to UTF-8 using string_view for efficiency
		const auto utf8_path = nname_to_host(linkfile);
		if (utf8_path.empty()) {
			write_log("my_resolvesoftlink: path conversion failed for '%s'\n", linkfile);
			return false;
		}

		// Create filesystem path
		const fs::path link_path = host_path(utf8_path);

		// Check if path exists and is a symlink
		std::error_code ec;
		if (!fs::exists(link_path, ec)) {
			write_log("my_resolvesoftlink: '%s' does not exist\n", linkfile);
			return false;
		}

		if (!fs::is_symlink(link_path, ec)) {
			if (linkonly) {
				write_log("my_resolvesoftlink: '%s' is not a symbolic link\n", linkfile);
				return false;
			}
			// Not a symlink but linkonly=false, so return success without modification
			return true;
		}

		// Read the symlink target
		fs::path target_path = fs::read_symlink(link_path, ec);
		if (ec) {
			write_log("my_resolvesoftlink: failed to read symlink '%s': %s\n",
				linkfile, ec.message().c_str());
			return false;
		}

		// Convert target path to absolute if it's relative
		if (target_path.is_relative()) {
			target_path = fs::absolute(link_path.parent_path() / target_path, ec);
			if (ec) {
				write_log("my_resolvesoftlink: failed to resolve absolute path for '%s': %s\n",
					linkfile, ec.message().c_str());
				return false;
			}
		}

		// Convert target path back to Latin1
		std::string target_latin1;
		if (!host_to_nname(host_path_utf8(target_path), target_latin1)) {
			write_log("my_resolvesoftlink: character conversion failed for target path\n");
			return false;
		}

		// Check buffer size
		if (static_cast<int>(target_latin1.length()) >= size) {
			write_log("my_resolvesoftlink: target path too long for buffer (need %zu, have %d)\n",
				target_latin1.length() + 1, size);
			return false;
		}

		// Copy resolved path to output buffer
		_tcsncpy(linkfile, target_latin1.c_str(), size - 1);
		linkfile[size - 1] = '\0';

		return true;
	}
	catch (const std::exception& e) {
		write_log("my_resolvesoftlink: exception while resolving '%s': %s\n",
			linkfile, e.what());
		return false;
	}
}

[[nodiscard]] const TCHAR* my_getfilepart(const TCHAR* filename) noexcept
{
	if (!filename) {
		return nullptr;
	}

	const TCHAR* last_separator = nullptr;
	const TCHAR* p = filename;

	// Single pass through the string to find the last separator
	while (*p) {
		if (*p == '/' || *p == '\\') {
			last_separator = p;
		}
		++p;
	}

	return last_separator ? last_separator + 1 : filename;
}

int host_errno_to_dos_errno(int err)
{
	static int warned = 0;

	switch (err) {
	case ENOMEM:
		return ERROR_NO_FREE_STORE;
	case EEXIST:
		return ERROR_OBJECT_EXISTS;
	case EACCES:
	case EROFS:
		return ERROR_WRITE_PROTECTED;
		//case ENOMEDIUM:
	case EINVAL:
	case ENOENT:
	case EBADF:
		return ERROR_OBJECT_NOT_AROUND;
	case ENOSPC:
		return ERROR_DISK_IS_FULL;
	case EBUSY:
		return ERROR_OBJECT_IN_USE;
	case EISDIR:	
		return ERROR_OBJECT_WRONG_TYPE;
#if defined(ETXTBSY)
	case ETXTBSY:	return ERROR_OBJECT_IN_USE;
#endif	
#if defined(ENOTEMPTY)
#if ENOTEMPTY != EEXIST
	case ENOTEMPTY:	return ERROR_DIRECTORY_NOT_EMPTY;
#endif
#endif
	case ESPIPE:
		return ERROR_SEEK_ERROR;
	default:
		if (!warned) {
			gui_message(_T("Unimplemented error %d - Contact author!"), err);
			warned = 1;
		}
		return ERROR_NOT_IMPLEMENTED;
	}
}

void my_canonicalize_path(const char* path, char* out, int size)
{
	if (!path || !out) {
		write_log("my_canonicalize_path: null arguments provided\n");
		return;
	}

	if (size <= 0) {
		write_log("my_canonicalize_path: invalid size provided\n");
		return;
	}

	// Ensure the path is not longer than the destination buffer
	_tcsncpy(out, path, size - 1);

	// Always ensure the output is null-terminated
	out[size - 1] = '\0';
}

bool my_issamepath(const TCHAR* path1, const TCHAR* path2)
{
	if (path1 == nullptr || path2 == nullptr) {
		write_log("my_issamepath: null path provided\n");
		return false;
	}

	return samepath(path1, path2);
}

int my_issamevolume(const TCHAR* path1, const TCHAR* path2, TCHAR* path)
{
	if (path1 == nullptr || path2 == nullptr || path == nullptr) {
		write_log("my_issamevolume: null arguments provided\n");
		return 0;
	}

	std::string p1(path1);
	std::string p2(path2);

	my_canonicalize_path(p1.c_str(), p1.data(), p1.size());
	my_canonicalize_path(p2.c_str(), p2.data(), p2.size());

	const auto len = std::min(p1.size(), p2.size());

	if (!std::equal(p1.begin(), p1.begin() + len, p2.begin(), p2.begin() + len,
		[](const char a, const char b) { return std::tolower(a) == std::tolower(b); })) {
		return 0;
	}

	_tcscpy(path, (p2.c_str() + len));

	unsigned int cnt = 0;
	for (unsigned int i = 0; i < std::strlen(path); i++) {
		if (path[i] == '\\' || path[i] == '/') {
			path[i] = '/';
			cnt++;
		}
	}

	write_log("'%s' (%s) matched with '%s' (%s), extra = '%s'\n", path1, p1.c_str(), path2, p2.c_str(), path);
	return cnt;
}

int dos_errno(void)
{
	const auto e = errno;

	switch (e) {
	case ENOMEM:	return ERROR_NO_FREE_STORE;
	case EEXIST:	return ERROR_OBJECT_EXISTS;
	case EACCES:	return ERROR_WRITE_PROTECTED;
	case ENOENT:	return ERROR_OBJECT_NOT_AROUND;
	case ENOTDIR:	return ERROR_OBJECT_WRONG_TYPE;
	case ENOSPC:	return ERROR_DISK_IS_FULL;
	case EBUSY:       	return ERROR_OBJECT_IN_USE;
	case EISDIR:	return ERROR_OBJECT_WRONG_TYPE;
#if defined(ETXTBSY)
	case ETXTBSY:	return ERROR_OBJECT_IN_USE;
#endif
#if defined(EROFS)
	case EROFS:       	return ERROR_DISK_WRITE_PROTECTED;
#endif
#if defined(ENOTEMPTY)
#if ENOTEMPTY != EEXIST
	case ENOTEMPTY:	return ERROR_DIRECTORY_NOT_EMPTY;
#endif
#endif

	default:
		write_log(_T("Unimplemented error %s\n"), strerror(e));
		return ERROR_NOT_IMPLEMENTED;
	}
}

void filesys_host_init()
{
}

/* Returns 1 if an actual volume-name was found, 2 if no volume-name (so uses some defaults) */
int target_get_volume_name(struct uaedev_mount_info* mtinf, struct uaedev_config_info* ci, bool inserted,
						   bool fullcheck, int cnt)
{
	_sntprintf(ci->volname, sizeof ci->volname, "DH_%c", ci->rootdir[0]);
	return 2;
}

// If replace is false, copyfile will fail if file already exists
bool copyfile(const char* target, const char* source, const bool replace)
{
    // Input validation
    if (!target || !source) {
        write_log("copyfile: null path provided\n");
        return false;
    }

    try {
        // The names are host file names (the configuration and its backup),
        // not Amiga filesystem names, so they are not nname_to_host() input.
        const fs::path src_fs = host_path(source);
        const fs::path dst_fs = host_path(target);

        // Check if source file exists
        std::error_code ec;
        if (!fs::exists(src_fs, ec)) {
            write_log("copyfile: source file '%s' does not exist\n", source);
            return false;
        }

        // Check if source is a regular file
        if (!fs::is_regular_file(src_fs, ec)) {
            write_log("copyfile: source '%s' is not a regular file\n", source);
            return false;
        }

        // Avoid unnecessary copy if source and destination are the same file
        if (fs::equivalent(src_fs, dst_fs, ec)) {
            return true;
        }

        // Ensure target directory exists
        fs::path parent = dst_fs.parent_path();
        if (!parent.empty() && !fs::exists(parent, ec)) {
            if (!fs::create_directories(parent, ec)) {
                write_log("copyfile: failed to create parent directory for '%s': %s\n",
                         target, ec.message().c_str());
                return false;
            }
        }

        // Set copy options
        const fs::copy_options options = replace
            ? fs::copy_options::overwrite_existing
            : fs::copy_options::none;

        // Copy file with proper error reporting
        if (!fs::copy_file(src_fs, dst_fs, options, ec)) {
            write_log("copyfile: failed to copy from '%s' to '%s': %s\n",
                     source, target, ec.message().c_str());
            return false;
        }

        return true;
    }
    catch (const std::exception& e) {
        write_log("copyfile: exception while copying from '%s' to '%s': %s\n",
                 source, target, e.what());
        return false;
    }
}

void filesys_addexternals(void)
{
	if (!currprefs.automount_cddrives)
		return;

	const auto cd_drives = get_cd_drives();
	if (!cd_drives.empty())
	{
		int drvnum = 0;
		for (auto& drive : cd_drives)
		{
			struct uaedev_config_info ci = {};
			_tcscpy(ci.rootdir, drive.c_str());
			ci.readonly = true;
			ci.bootpri = -20 - drvnum;
			add_filesys_unit(&ci, true);
			drvnum++;
		}
	}
}

std::string my_get_sha1_of_file(const char* filepath)
{
    // Input validation
    if (!filepath) {
        write_log("my_get_sha1_of_file: null file path provided\n");
        return "";
    }

    try {
        // Convert path to UTF-8 for filesystem operations
        const auto utf8_path = nname_to_host(filepath);

        // Check file existence before attempting operations
        std::error_code ec;
        const fs::path file_path = host_path(utf8_path);
        if (!fs::exists(file_path, ec) || !fs::is_regular_file(file_path, ec)) {
            write_log("my_get_sha1_of_file: '%s' does not exist or is not a regular file\n", filepath);
            return "";
        }

        // Use RAII for file descriptor
        struct FileDescriptor {
            int fd = -1;
            FileDescriptor(const char* path) : fd(host_open(path, O_RDONLY, 0)) {}
            ~FileDescriptor() { if (fd >= 0) close(fd); }
            bool valid() const { return fd >= 0; }
        } file(utf8_path.c_str());

        if (!file.valid()) {
            write_log("my_get_sha1_of_file: open on file '%s' failed: %s\n",
                     filepath, strerror(errno));
            return "";
        }

        // Get file size
        STAT sb;
        if (fstat(file.fd, &sb) < 0) {
            write_log("my_get_sha1_of_file: fstat on file '%s' failed: %s\n",
                     filepath, strerror(errno));
            return "";
        }

        // Handle empty files specially
        if (sb.st_size == 0) {
            write_log("my_get_sha1_of_file: '%s' is an empty file\n", filepath);
            return get_sha1_txt(nullptr, 0);
        }

        // Use RAII for memory mapping
#ifdef _WIN32
        struct MappedMemory {
            void* mem = nullptr;
            size_t size = 0;
            HANDLE hMapping = INVALID_HANDLE_VALUE;

            MappedMemory(int fd, size_t sz) : size(sz) {
                HANDLE hFile = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
                if (hFile == INVALID_HANDLE_VALUE) return;
                hMapping = CreateFileMapping(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
                if (!hMapping) return;
                mem = MapViewOfFile(hMapping, FILE_MAP_READ, 0, 0, 0);
            }

            ~MappedMemory() {
                if (mem) UnmapViewOfFile(mem);
                if (hMapping && hMapping != INVALID_HANDLE_VALUE) CloseHandle(hMapping);
            }

            bool valid() const { return mem != nullptr; }
        } mapping(file.fd, static_cast<size_t>(sb.st_size));
#else
        struct MappedMemory {
            void* mem = MAP_FAILED;
            size_t size = 0;

            MappedMemory(int fd, size_t sz) : size(sz) {
                mem = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
            }

            ~MappedMemory() {
                if (mem != MAP_FAILED) munmap(mem, size);
            }

            bool valid() const { return mem != MAP_FAILED; }
        } mapping(file.fd, static_cast<size_t>(sb.st_size));
#endif

        if (!mapping.valid()) {
            write_log("my_get_sha1_of_file: mmap on file '%s' failed: %s\n",
                     filepath, strerror(errno));
            return "";
        }

        // Calculate SHA1
        const TCHAR* sha1 = get_sha1_txt(mapping.mem, sb.st_size);
        if (!sha1) {
            write_log("my_get_sha1_of_file: SHA1 calculation failed for '%s'\n", filepath);
            return "";
        }

        return std::string(sha1);
    }
    catch (const std::exception& e) {
        write_log("my_get_sha1_of_file: exception processing '%s': %s\n",
                 filepath, e.what());
        return "";
    }
}
