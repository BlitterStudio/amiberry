#include <iostream>

#include "restore_mount.h"

static int failures;

static void expect(const bool actual, const bool expected, const char* message)
{
	if (actual != expected) {
		std::cerr << message << ": expected " << (expected ? "allowed" : "denied") << '\n';
		failures++;
	}
}

static bool directory_matches(const char* path, const char* host_path)
{
	return restore_mount_matches(restore_mount_kind::directory, path, "DH0",
		restore_mount_kind::directory, host_path, "DH0");
}

static void test_configured_mounts_are_restored()
{
	expect(directory_matches("/amiga/work", "/amiga/work"), true, "configured directory");
	expect(directory_matches("/amiga/work/", "/amiga/work"), true, "trailing separator");
	expect(directory_matches("/", "/"), true, "configured filesystem root");
	expect(restore_mount_matches(restore_mount_kind::hardfile, "/amiga/system.hdf", "DH0",
		restore_mount_kind::hardfile, "/amiga/system.hdf", "DH1"), true,
		"configured hardfile under another device name");
	expect(directory_matches("", ""), true, "configured empty drive");
}

static void test_unconfigured_paths_are_refused()
{
	expect(directory_matches("/", "/amiga/work"), false, "filesystem root");
	expect(directory_matches("/amiga", "/amiga/work"), false, "parent of a mount");
	expect(directory_matches("/amiga/work/sub", "/amiga/work"), false, "directory inside a mount");
	expect(directory_matches("/amiga/work2", "/amiga/work"), false, "sibling sharing a prefix");
	expect(directory_matches("/amiga/work/../../etc", "/amiga/work"), false, "traversal out of a mount");
	expect(directory_matches("/etc", ""), false, "path for an empty drive");
	expect(directory_matches("", "/amiga/work"), false, "empty path for a loaded drive");
	expect(restore_mount_matches(restore_mount_kind::directory, "", "DH1",
		restore_mount_kind::directory, "", "DH0"), false, "another empty drive");
}

static void test_device_kind_must_match()
{
	expect(restore_mount_matches(restore_mount_kind::directory, "/amiga/system.hdf", "DH0",
		restore_mount_kind::hardfile, "/amiga/system.hdf", "DH0"), false,
		"hardfile restored as a directory");
	expect(restore_mount_matches(restore_mount_kind::hardfile, "/amiga/work", "DH0",
		restore_mount_kind::directory, "/amiga/work", "DH0"), false,
		"directory restored as a hardfile");
}

static void test_host_path_spelling_rules()
{
#ifdef _WIN32
	expect(directory_matches("c:/amiga/work", "C:\\Amiga\\Work\\"), true, "Windows spelling");
#else
	expect(directory_matches("/amiga/Work", "/amiga/work"), false, "case on a POSIX host");
#endif
}

static void test_guest_paths_stay_inside_the_volume()
{
	const char* const allowed[] = { "S", "C/SetPatch", ".info", "a..b/...c" };
	const char* const denied[] = {
		"", "/etc/passwd", "..", "../secret", "S/../../secret", "S/./file", ".",
		"S//file", "S/", "C:/Windows", "S/file:stream",
#ifdef _WIN32
		"..\\secret", "S\\..\\..\\secret", ".. /secret", "S/.. .",
#endif
	};
	for (const char* path : allowed)
		expect(restore_mount_safe_guest_path(path), true, path);
	for (const char* path : denied)
		expect(restore_mount_safe_guest_path(path), false, path);
}

static void test_record_key()
{
	constexpr char record[] = "\0\0\0\3/old/work.hdf\0./disks/work.hdf\0\0\0\0\0";
	const std::string_view data(record, sizeof record - 1);
	const char* key = restore_record_key(data);
	expect(key && !strcmp(key, "./disks/work.hdf"), true, "portable name before driver record");
	expect(restore_record_key(data.substr(0, data.size() - 5)) != nullptr, false, "unterminated portable name");
	constexpr char absolute[] = "\0\0\0\3/old/work.hdf\0/old/work.hdf";
	key = restore_record_key({absolute, sizeof absolute});
	expect(key && !strcmp(key, "/old/work.hdf"), true, "old record with full paths only");
}

static void test_home_key()
{
	char key[64];
	const auto named = [&key](const char* path, const char* home, const char* name) {
		return !strcmp(restore_home_key(path, home, key), name);
	};
	expect(named("/home/amiga/disks/a.adf", "/home/amiga", "./disks/a.adf"), true, "file under home");
	expect(named("/home/amiga/disks/a.adf", "/home/amiga/", "./disks/a.adf"), true, "home with a slash");
	expect(named("/home/amiga2/a.adf", "/home/amiga", "/home/amiga2/a.adf"), true, "sibling of home");
	expect(named("/home/amiga", "/home/amiga", "/home/amiga"), true, "home itself");
	expect(named("/disks/a.adf", "", "/disks/a.adf"), true, "no home");
}

static bool media_matches(const char* configured, const char* saved, const char* record_key)
{
	char key[64];
	return restore_media_matches(configured, saved, record_key,
		[&key](const char* path) { return restore_home_key(path, "/new/home", key); });
}

static void test_media_matching()
{
	expect(media_matches("/disks/a.adf", "/disks/a.adf", nullptr), true, "configured path without a record");
	expect(media_matches("/new/home/a.adf", "/old/home/a.adf", "./a.adf"), true, "moved portable home");
	expect(media_matches("/new/home/b.adf", "/old/home/a.adf", "./a.adf"), false, "wrong portable key");
	expect(media_matches("/new/home2/a.adf", "/old/home/a.adf", "./a.adf"), false, "key outside home");
	expect(media_matches("/disks/a.adf", "a.adf", "/disks/a.adf"), true, "full path of a relative name");
	expect(media_matches("/new/disks/a.adf", "/old/disks/a.adf", "/old/disks/a.adf"), false,
		"moved file in a state with full paths only");
	expect(media_matches("", "/disks/a.adf", "/disks/a.adf"), false, "empty drive");
}

static void test_host_objects(const std::filesystem::path& work)
{
	namespace fs = std::filesystem;
	const auto root = work / "mount";
	fs::create_directories(root / "sub");
	fs::create_directories(work / "mount2" / "outside");
	expect(restore_mount_contains(root, root / "sub"), true, "existing directory");
	expect(restore_mount_contains(root, root / "missing"), false, "missing object");
	expect(restore_mount_contains(root, work / "mount2"), false, "sibling sharing a prefix");
	std::error_code ec;
	fs::create_directory_symlink(work / "mount2", root / "link", ec);
#ifdef _WIN32
	if (ec == std::errc::permission_denied || ec.value() == 1314)
		return; // Creating links requires a privilege on older Windows installs.
#endif
	expect(!ec, true, "create test symlink");
	expect(restore_mount_contains(root, root / "link" / "outside"), false, "symlinked parent");
}

int main(int argc, char** argv)
{
	if (argc != 2)
		return 1;
	test_host_objects(std::filesystem::absolute(argv[1]));
	test_configured_mounts_are_restored();
	test_unconfigured_paths_are_refused();
	test_device_kind_must_match();
	test_host_path_spelling_rules();
	test_record_key();
	test_home_key();
	test_media_matching();
	test_guest_paths_stay_inside_the_volume();
	return failures == 0 ? 0 : 1;
}
