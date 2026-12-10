#!/bin/sh
set -eu

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
src_root=${FILESYS_TEST_SRC_ROOT:-src}

# Compile the production path functions without linking the emulator.
{
	cat <<'EOF'
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include "amiberry_filesys_charset.h"

using TCHAR = char;
struct UnitInfo { const TCHAR *rootdir; };

#if WINDOWS_PATHS
#define FSDB_DIR_SEPARATOR '\\'
#define _WIN32 1
#define AMIBERRY 1
static std::mutex mount_roots_mutex;
static std::vector<amiberry_mount_root> mount_roots;
bool my_nname_backslash_is_separator(const TCHAR*, size_t);
#else
#define FSDB_DIR_SEPARATOR '/'
#endif
#define uaetcslen std::strlen
#define _tcscpy std::strcpy
#define _tcscat std::strcat
#define _tcsrchr std::strrchr
#define _sntprintf std::snprintf
#define _T(s) s
#define xmalloc(type, n) static_cast<type *>(std::malloc((n) * sizeof(type)))
#define xcalloc(type, n) static_cast<type *>(std::calloc(n, sizeof(type)))
EOF
	awk '{ sub(/\r$/, "") }
	     /^(static inline bool nname_is_separator|TCHAR \*nname_begin|TCHAR \*build_nname|static TCHAR \*makenativepath) \(/ { body = 1 }
	     body { print }
	     /^}$/ { body = 0 }' "$src_root/include/fsdb.h" "$src_root/fsdb.cpp" "$src_root/filesys.cpp"
	# The host-side check is only used on Windows.
	printf '%s\n' '#if WINDOWS_PATHS'
	awk '{ sub(/\r$/, "") }
	     /^bool my_nname_backslash_is_separator\(/ { body = 1 }
	     body { print }
	     /^}$/ { body = 0 }' "$src_root/osdep/amiberry_filesys.cpp"
	printf '%s\n' '#endif'
	cat <<'EOF'
using path_ptr = std::unique_ptr<TCHAR, decltype(&std::free)>;
static int failures;

static void expect(const char *actual, const char *expected)
{
	if (std::strcmp(actual, expected) != 0) {
		std::fprintf(stderr, "expected [%s], got [%s]\n", expected, actual);
		++failures;
	}
}

static void expect_join(const char *parent, const char *child, const char *expected)
{
	path_ptr joined(build_nname(parent, child), std::free);
	expect(joined.get(), expected);
}

static void expect_restored(const char *root, char *guest_path, const char *expected)
{
	UnitInfo unit{root};
	path_ptr restored(makenativepath(&unit, guest_path), std::free);
	expect(restored.get(), expected);
}

int main()
{
	char saved[] = "home/lombi/Downloads";
#if WINDOWS_PATHS
	expect_join("C:\\", "home", "C:\\home");
	expect_join("C:/", "home", "C:/home");
	expect_join("\\\\srv\\share\\", "home", "\\\\srv\\share\\home");
	expect_join("C:\\data", "home", "C:\\data\\home");
	mount_roots = { { "C:\\\x83\x5c", "C:\\\xe3\x82\xbd", {} },
		{ "C:\\\x83\x5c\\", "C:\\\xe3\x82\xbd\\", {} } };
	expect_join("C:\\\x83\x5c", "home", "C:\\\x83\x5c\\home");
	expect_join("C:\\\x83\x5c\\", "home", "C:\\\x83\x5c\\home");
	path_ptr ansi_child(build_nname("C:\\\x83\x5c", "home"), std::free);
	expect(amiberry_nname_to_host(ansi_child.get(), mount_roots).c_str(), "C:\\\xe3\x82\xbd\\home");
	expect_restored("C:/mount/", saved, "C:/mount/home\\lombi\\Downloads");
	char child[] = "C:/mount/home";
	expect(nname_begin(child), "home");
#else
	expect_join("/", "home", "/home");
	expect_join("/mount/", "home", "/mount/home");
	expect_join("/mount", "home", "/mount/home");
	expect_join("//", "home", "//home");
	expect_join("/mount\\", "home", "/mount\\/home");
	path_ptr home(build_nname("/", "home"), std::free);
	path_ptr user(build_nname(home.get(), "lombi"), std::free);
	expect_join(user.get(), "Downloads", "/home/lombi/Downloads");
	expect_restored("/", saved, "/home/lombi/Downloads");
	char child[] = "/mount/file\\name";
	expect(nname_begin(child), "file\\name");
#endif
	return failures != 0;
}
EOF
} > "$work/paths.cpp"

for windows_paths in 0 1; do
	"${CXX:-c++}" -std=c++17 -Wall -Wextra -I"$src_root/osdep" -DWINDOWS_PATHS=$windows_paths \
		"$work/paths.cpp" -o "$work/paths"
	"$work/paths"
done
printf '%s\n' 'Native filesystem paths: POSIX and Windows separator cases passed'
