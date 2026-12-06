#pragma once

#include <cstring>

namespace android_shared_media {

#if defined(__ANDROID__) && !defined(LIBRETRO)
inline constexpr char prefix[] = "/amiberry-document/";

inline bool is_path(const char* path)
{
	return std::strncmp(path, prefix, sizeof(prefix) - 1) == 0;
}

// A document can be the root of a zfile archive path, but only the root
// itself can be opened as a descriptor.
inline bool is_document(const char* path)
{
	if (!is_path(path))
		return false;
	const char* token = path + sizeof(prefix) - 1;
	const char* sep = std::strchr(token, '/');
	return sep && sep != token && sep[1] && !std::strpbrk(sep + 1, "/\\");
}

// Returns an owned seekable descriptor or -1 with errno set. Only O_RDONLY
// and O_RDWR are supported; a document reference cannot create or truncate.
int open(const char* path, int flags);
#else
inline constexpr bool is_path(const char*) { return false; }
inline constexpr bool is_document(const char*) { return false; }
#endif

} // namespace android_shared_media
