#pragma once

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <string_view>

enum class restore_mount_kind { directory, hardfile };

inline char restore_mount_path_char(const char c)
{
#ifdef _WIN32
	if (c == '\\')
		return '/';
	if (c >= 'A' && c <= 'Z')
		return static_cast<char>(c - 'A' + 'a');
#endif
	return c;
}

// Equal apart from trailing separators; "." and ".." are not interpreted.
inline bool restore_mount_same_path(const char* a, const char* b)
{
	size_t a_len = strlen(a);
	size_t b_len = strlen(b);
	while (a_len > 1 && restore_mount_path_char(a[a_len - 1]) == '/')
		a_len--;
	while (b_len > 1 && restore_mount_path_char(b[b_len - 1]) == '/')
		b_len--;
	if (a_len != b_len)
		return false;
	for (size_t i = 0; i < a_len; i++) {
		if (restore_mount_path_char(a[i]) != restore_mount_path_char(b[i]))
			return false;
	}
	return true;
}

// A full path record contains the path type, absolute name and portable name.
// Borrow only a complete, NUL-terminated portable key from the chunk.
inline const char* restore_relative_key(std::string_view record)
{
	if (record.size() < 4)
		return nullptr;
	record.remove_prefix(4);
	const auto absolute_end = record.find('\0');
	if (absolute_end == std::string_view::npos)
		return nullptr;
	record.remove_prefix(absolute_end + 1);
	if (record.substr(0, 2) != "./" || record.find('\0') == std::string_view::npos)
		return nullptr;
	return record.data();
}

// Whether a saved mount is the given host mount. Empty paths are unloaded
// drives, which are told apart by device name.
template<typename Match = decltype(&restore_mount_same_path)>
inline bool restore_mount_matches(const restore_mount_kind kind, const char* path, const char* devname,
	const restore_mount_kind host_kind, const char* host_path, const char* host_devname,
	Match matches = restore_mount_same_path)
{
	if (kind != host_kind)
		return false;
	if (!path[0] || !host_path[0])
		return !path[0] && !host_path[0] && strcmp(devname, host_devname) == 0;
	return matches(host_path, path);
}

// Check the actual object as well as the guest name. A link in a parent
// directory can lead outside the mount even when every component is valid.
inline bool restore_mount_contains(const std::filesystem::path& root, const std::filesystem::path& file)
{
	std::error_code ec;
	const auto base = std::filesystem::canonical(root, ec);
	if (ec)
		return false;
	const auto target = std::filesystem::canonical(file, ec);
	if (ec)
		return false;
	const auto prefix = std::mismatch(base.begin(), base.end(), target.begin(), target.end());
	return prefix.first == base.end() && prefix.second != target.end();
}

// A saved lock or open file is named relative to its volume and appended to the
// host root as it stands, so it must not climb out of it or name a drive.
inline bool restore_mount_safe_guest_path(const char* path)
{
	for (;;) {
		size_t len = 0;
		size_t dots = 0;
#ifdef _WIN32
		size_t spaces = 0;
#endif
		for (; path[len] && path[len] != '/'; len++) {
			if (path[len] == ':')
				return false;
			if (path[len] == '.')
				dots++;
#ifdef _WIN32
			if (path[len] == '\\')
				return false;
			if (path[len] == ' ')
				spaces++;
#endif
		}
		if (len == 0 || (dots == len && len <= 2))
			return false;
#ifdef _WIN32
		// Windows drops trailing dots and spaces, so ".. " is still "..".
		if (dots + spaces == len)
			return false;
#endif
		if (!path[len])
			return true;
		path += len + 1;
	}
}
