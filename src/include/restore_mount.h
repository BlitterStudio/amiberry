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

// A full path record contains the path type, the absolute name and a second
// name, which is portable ("./...") or, for other paths and in old states,
// absolute again. Borrow the portable name, else the absolute one, from a
// complete record.
inline const char* restore_record_key(std::string_view record)
{
	if (record.size() < 4)
		return nullptr;
	record.remove_prefix(4);
	const auto absolute_end = record.find('\0');
	if (absolute_end == std::string_view::npos)
		return nullptr;
	const auto second = record.substr(absolute_end + 1);
	if (second.find('\0') == std::string_view::npos)
		return nullptr;
	return second.substr(0, 2) == "./" ? second.data() : record.data();
}

// The portable name of a path under home is "./..."; any other path names itself.
template<size_t N>
inline const char* restore_home_key(const char* path, std::string_view home, char (&key)[N])
{
	while (!home.empty() && home.back() == '/')
		home.remove_suffix(1);
	if (home.empty() || strncmp(path, home.data(), home.size()) || path[home.size()] != '/')
		return path;
	const size_t length = strlen(path + home.size());
	if (length + 2 > N)
		return path;
	key[0] = '.';
	memcpy(key + 1, path + home.size(), length + 1);
	return key;
}

// Whether a state's name for a medium means the configured one. The record key
// only matches a whole path: there is no guessing by file name or suffix.
// portable_key derives a name from the configured path, never from a saved one.
template<typename PortableKey>
inline bool restore_media_matches(const char* configured, const char* saved, const char* record_key,
	PortableKey portable_key)
{
	if (restore_mount_same_path(configured, saved))
		return true;
	if (!configured[0] || !saved[0] || !record_key)
		return false;
	if (restore_mount_same_path(configured, record_key))
		return true;
	return !strncmp(record_key, "./", 2) && restore_mount_same_path(portable_key(configured), record_key);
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
