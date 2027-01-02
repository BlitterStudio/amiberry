#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include <sqlite3.h>

#include "library/store.h"

using amiberry::library::Entry;
using amiberry::library::Record;
using amiberry::library::Store;
namespace fs = std::filesystem;

static int failures;

#define CHECK(condition) check((condition), #condition, __LINE__)

static void check(bool ok, const char* expression, int line)
{
	if (!ok) {
		std::cerr << "line " << line << ": " << expression << '\n';
		failures++;
	}
}

template<typename Action>
static bool throws(Action action)
{
	try {
		action();
	} catch (const std::runtime_error&) {
		return true;
	}
	return false;
}

// A fresh directory per test, removed afterwards. Declare it before any Store.
struct TempDir {
	fs::path path;
	TempDir()
	{
		std::random_device random;
		do {
			path = fs::temp_directory_path() / ("amiberry-library-store-" + std::to_string(random()));
		} while (!fs::create_directory(path));
	}
	~TempDir()
	{
		std::error_code ignored;
		fs::remove_all(path, ignored);
	}
	std::string file(const char* name = "library.db") const { return (path / fs::u8path(name)).u8string(); }
};

static std::string native(const char* path)
{
	return fs::u8path(path).lexically_normal().u8string();
}

static Record record(const char* path, const char* sha1, const char* title,
	std::int64_t size = 901120, std::int64_t mtime = 100)
{
	return { path, size, mtime, sha1, "floppy", title, "{}" };
}

static void scan(Store& store, const char* root, const std::vector<Record>& records)
{
	const auto generation = store.begin_scan(root);
	CHECK(store.publish(generation, records));
	CHECK(store.finish(generation));
}

static Entry at(const std::vector<Entry>& entries, const char* path)
{
	for (const auto& entry : entries) {
		if (entry.record.path == native(path))
			return entry;
	}
	std::cerr << "no entry for " << path << '\n';
	failures++;
	return {};
}

static void raw(const std::string& database, const char* sql)
{
	sqlite3* db = nullptr;
	CHECK(sqlite3_open(database.c_str(), &db) == SQLITE_OK);
	CHECK(sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK);
	sqlite3_close(db);
}

static std::int64_t raw_number(const std::string& database, const char* sql)
{
	sqlite3* db = nullptr;
	sqlite3_stmt* statement = nullptr;
	std::int64_t value = -1;
	if (sqlite3_open_v2(database.c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK
		&& sqlite3_prepare_v2(db, sql, -1, &statement, nullptr) == SQLITE_OK
		&& sqlite3_step(statement) == SQLITE_ROW)
		value = sqlite3_column_int64(statement, 0);
	sqlite3_finalize(statement);
	sqlite3_close(db);
	return value;
}

static std::string bytes(const std::string& path)
{
	std::ifstream in(fs::u8path(path), std::ios::binary);
	return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
}

static void test_choices_survive_reopen_and_rescan()
{
	TempDir dir;
	const auto database = dir.file("biblioth\xc3\xa8que.db");
	const char* first = "sd/Jeux \xc3\xa9t\xc3\xa9/game.adf";
	{
		Store store(database);
		scan(store, "sd", { record(first, "aaa", "game") });
		scan(store, "usb", { record("usb/copy.adf", "aaa", "copy") });
		const auto entries = store.entries();
		CHECK(entries.size() == 1);
		store.edit(entries.at(0).edition, "My Game", true);
	}
	Store store(database);
	const auto generation = store.begin_scan("sd/");
	CHECK(store.publish(generation, { record(first, "aaa", "Detected Again") }));
	CHECK(store.finish(generation));
	const auto entries = store.entries();
	CHECK(entries.size() == 1);
	CHECK(entries.at(0).title == "My Game");
	CHECK(entries.at(0).favourite);
	CHECK(entries.at(0).available);
	CHECK(entries.at(0).record.path == native(first));
	CHECK(entries.at(0).record.title == "Detected Again");
	const auto known = store.lookup(first);
	CHECK(known && known->sha1 == "aaa" && known->mtime == 100 && known->details == "{}");
	CHECK(!store.lookup("sd/never-seen.adf"));
}

static void test_unavailable_root_keeps_choices()
{
	TempDir dir;
	Store store(dir.file());
	const std::vector<Record> games{ record("sd/a.adf", "aaa", "a") };
	scan(store, "sd", games);
	store.edit(store.entries().at(0).edition, "Renamed", true);

	CHECK(store.unavailable(store.begin_scan("sd")));
	auto entries = store.entries();
	CHECK(entries.size() == 1 && !entries.at(0).available && entries.at(0).favourite);
	CHECK(entries.at(0).title == "Renamed");

	scan(store, "sd", games);
	scan(store, "sd", games);
	entries = store.entries();
	CHECK(entries.size() == 1 && entries.at(0).available && entries.at(0).title == "Renamed");
}

static void test_only_a_complete_scan_marks_missing()
{
	TempDir dir;
	Store store(dir.file());
	scan(store, "sd", { record("sd/a.adf", "aaa", "a"), record("sd/b.adf", "bbb", "b") });
	scan(store, "usb", { record("usb/c.adf", "ccc", "c") });

	const auto cancelled = store.begin_scan("sd");
	CHECK(store.publish(cancelled, { record("sd/a.adf", "aaa", "a"), record("sd/new.adf", "ddd", "new") }));
	CHECK(store.cancel(cancelled));
	CHECK(!store.publish(cancelled, { record("sd/late.adf", "eee", "late") }));
	CHECK(!store.finish(cancelled));
	CHECK(!store.cancel(cancelled));
	CHECK(store.entries().size() == 4);
	CHECK(at(store.entries(), "sd/b.adf").available);
	CHECK(at(store.entries(), "sd/new.adf").available);

	scan(store, "sd", { record("sd/a.adf", "aaa", "a") });
	const auto entries = store.entries();
	CHECK(at(entries, "sd/a.adf").available);
	CHECK(!at(entries, "sd/b.adf").available);
	CHECK(at(entries, "usb/c.adf").available);
}

static void test_overlapping_roots()
{
	TempDir dir;
	Store store(dir.file());
	const std::vector<Record> shared{ record("sd/sub/a.adf", "", "a") };
	scan(store, "sd/sub", shared);
	const auto edition = store.entries().at(0).edition;
	store.edit(edition, "", true);
	scan(store, "sd", shared);
	auto entries = store.entries();
	CHECK(entries.size() == 1 && entries.at(0).edition == edition && entries.at(0).favourite);

	// Missing for one root only.
	scan(store, "sd", {});
	CHECK(store.entries().at(0).available);

	store.remove_root("sd/sub");
	entries = store.entries();
	CHECK(entries.size() == 1 && !entries.at(0).available);

	// Replaced content is covered by every root that covered the path.
	scan(store, "sd", shared);
	scan(store, "sd/sub", shared);
	scan(store, "sd/sub", { record("sd/sub/a.adf", "", "a", 901120, 200) });
	store.remove_root("sd/sub");
	entries = store.entries();
	CHECK(entries.size() == 2);
	int available = 0;
	for (const auto& entry : entries) {
		available += entry.available;
		CHECK(entry.available != entry.favourite);
	}
	CHECK(available == 1);
}

static void test_stale_generations_change_nothing()
{
	TempDir dir;
	Store store(dir.file());
	const auto older = store.begin_scan("sd");
	const auto newer = store.begin_scan("sd");
	CHECK(store.publish(newer, { record("sd/a.adf", "new", "new") }));

	CHECK(!store.publish(older, { record("sd/a.adf", "old", "old"), record("sd/late.adf", "l", "late") }));
	CHECK(!store.finish(older));
	CHECK(!store.unavailable(older));
	CHECK(store.entries().size() == 1);
	CHECK(store.lookup("sd/a.adf")->sha1 == "new");
	CHECK(at(store.entries(), "sd/a.adf").available);

	CHECK(store.finish(newer));
	CHECK(!store.publish(newer, { record("sd/late.adf", "l", "late") }));

	const auto removed = store.begin_scan("sd");
	store.remove_root("sd");
	CHECK(!store.publish(removed, { record("sd/a.adf", "new", "new") }));
	CHECK(!store.finish(removed));
	CHECK(store.entries().empty());
	store.begin_scan("sd");
	CHECK(!store.publish(removed, { record("sd/a.adf", "new", "new") }));
	CHECK(store.entries().empty());
}

static void test_removed_root_keeps_choices_for_its_return()
{
	TempDir dir;
	Store store(dir.file());
	const std::vector<Record> games{ record("sd/a.adf", "aaa", "a") };
	scan(store, "sd", games);
	store.edit(store.entries().at(0).edition, "Kept", true);
	store.remove_root("sd");
	CHECK(store.entries().empty());
	scan(store, "sd", games);
	const auto entries = store.entries();
	CHECK(entries.size() == 1 && entries.at(0).title == "Kept" && entries.at(0).favourite);
}

static void test_replaced_content_does_not_inherit_choices()
{
	TempDir dir;
	Store store(dir.file());
	const auto original = record("sd/a.adf", "aaa", "a");
	const auto replacement = record("sd/a.adf", "bbb", "a", 901120, 200);
	scan(store, "sd", { original });
	const auto edition = store.entries().at(0).edition;
	store.edit(edition, "Original", true);

	scan(store, "sd", { replacement });
	auto entries = store.entries();
	CHECK(entries.size() == 2);
	for (const auto& entry : entries) {
		const bool old = entry.edition == edition;
		CHECK(entry.favourite == old);
		CHECK(entry.available == !old);
		CHECK(entry.title == (old ? "Original" : "a"));
		CHECK(entry.record.sha1 == (old ? "aaa" : "bbb"));
	}
	CHECK(store.lookup("sd/a.adf")->sha1 == "bbb");

	// The original coming back restores it; the untouched replacement leaves no trace.
	scan(store, "sd", { original });
	entries = store.entries();
	CHECK(entries.size() == 1);
	CHECK(entries.at(0).edition == edition && entries.at(0).available && entries.at(0).title == "Original");
}

static void test_only_exact_evidence_is_one_edition()
{
	TempDir dir;
	Store store(dir.file());
	auto other_kind = record("sd/kind.adf", "aaa", "kind");
	other_kind.kind = "whdload";
	const std::vector<Record> games{
		record("sd/one.adf", "aaa", "one"),
		record("sd/two.adf", "aaa", "two", 901120, 300),
		record("sd/size.adf", "aaa", "size", 5),
		other_kind,
		record("sd/unhashed-1.adf", "", "u1"),
		record("sd/unhashed-2.adf", "", "u2"),
	};
	scan(store, "sd", games);
	CHECK(store.entries().size() == 5);
	const auto unhashed = at(store.entries(), "sd/unhashed-1.adf").edition;
	store.edit(unhashed, "", true);

	// Gaining a hash, or a new timestamp on identical bytes, is the same content.
	scan(store, "sd", { record("sd/unhashed-1.adf", "ccc", "u1"), record("sd/one.adf", "aaa", "one", 901120, 999) });
	CHECK(at(store.entries(), "sd/unhashed-1.adf").edition == unhashed);
	CHECK(at(store.entries(), "sd/unhashed-1.adf").favourite);
	CHECK(store.lookup("sd/unhashed-1.adf")->sha1 == "ccc");
	CHECK(store.lookup("sd/one.adf")->mtime == 999);
	CHECK(store.entries().size() == 5);
}

static void test_renamed_media_keeps_choices()
{
	TempDir dir;
	Store store(dir.file());
	scan(store, "sd", { record("sd/a.adf", "aaa", "a") });
	const auto edition = store.entries().at(0).edition;
	store.edit(edition, "Mine", true);
	scan(store, "sd", { record("sd/moved/b.adf", "aaa", "b") });
	const auto entries = store.entries();
	CHECK(entries.size() == 1);
	CHECK(entries.at(0).edition == edition && entries.at(0).favourite && entries.at(0).title == "Mine");
	CHECK(entries.at(0).available && entries.at(0).record.path == native("sd/moved/b.adf"));
}

static void test_clearing_a_title_reveals_the_detected_one()
{
	TempDir dir;
	Store store(dir.file());
	scan(store, "sd", { record("sd/a.adf", "aaa", "detected") });
	const auto edition = store.entries().at(0).edition;

	// Favouriting with the shown title must not pin it.
	store.edit(edition, "detected", true);
	scan(store, "sd", { record("sd/a.adf", "aaa", "better") });
	CHECK(store.entries().at(0).title == "better");

	store.edit(edition, "Mine", true);
	store.edit(edition, "", false);
	CHECK(store.entries().at(0).title == "better" && !store.entries().at(0).favourite);
	CHECK(throws([&] { store.edit(edition + 100, "x", true); }));
}

static void test_failed_migration_leaves_original_and_backup()
{
	TempDir dir;
	const auto database = dir.file();
	// user_overrides is created last, so the migration fails after most of it ran.
	raw(database, "CREATE TABLE user_overrides(note TEXT); INSERT INTO user_overrides VALUES('keep me')");
	CHECK(throws([&] { Store store(database); }));
	for (const auto& file : { database, database + ".v0.bak" }) {
		CHECK(raw_number(file, "PRAGMA user_version") == 0);
		CHECK(raw_number(file, "SELECT count(*) FROM sqlite_master") == 1);
		CHECK(raw_number(file, "SELECT count(*) FROM user_overrides WHERE note='keep me'") == 1);
	}
}

static void test_newer_and_unreadable_databases_are_left_alone()
{
	TempDir dir;
	const auto newer = dir.file("newer.db");
	{
		Store store(newer);
		scan(store, "sd", { record("sd/a.adf", "aaa", "a") });
	}
	raw(newer, "PRAGMA user_version=99");
	const auto newer_bytes = bytes(newer);
	CHECK(throws([&] { Store store(newer); }));
	CHECK(bytes(newer) == newer_bytes);

	const auto garbage = dir.file("garbage.db");
	const std::string content(4096, 'x');
	std::ofstream(fs::u8path(garbage), std::ios::binary) << content;
	CHECK(throws([&] { Store store(garbage); }));
	CHECK(bytes(garbage) == content);
}

static void test_competing_writer_is_reported()
{
	TempDir dir;
	const auto database = dir.file();
	Store store(database);
	scan(store, "sd", { record("sd/a.adf", "aaa", "a") });
	const auto edition = store.entries().at(0).edition;
	const auto generation = store.begin_scan("sd");

	sqlite3* other = nullptr;
	CHECK(sqlite3_open(database.c_str(), &other) == SQLITE_OK);
	CHECK(sqlite3_exec(other, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) == SQLITE_OK);
	CHECK(throws([&] { store.publish(generation, { record("sd/b.adf", "bbb", "b") }); }));
	CHECK(throws([&] { store.edit(edition, "x", true); }));
	CHECK(throws([&] { store.remove_root("sd"); }));
	CHECK(store.entries().size() == 1);
	sqlite3_close(other);

	CHECK(store.publish(generation, { record("sd/b.adf", "bbb", "b") }));
	CHECK(store.entries().size() == 2);
}

int main()
{
	try {
		test_choices_survive_reopen_and_rescan();
		test_unavailable_root_keeps_choices();
		test_only_a_complete_scan_marks_missing();
		test_overlapping_roots();
		test_stale_generations_change_nothing();
		test_removed_root_keeps_choices_for_its_return();
		test_replaced_content_does_not_inherit_choices();
		test_renamed_media_keeps_choices();
		test_only_exact_evidence_is_one_edition();
		test_clearing_a_title_reveals_the_detected_one();
		test_failed_migration_leaves_original_and_backup();
		test_newer_and_unreadable_databases_are_left_alone();
		test_competing_writer_is_reported();
	} catch (const std::exception& error) {
		std::cerr << "unexpected exception: " << error.what() << '\n';
		return 1;
	}
	return failures ? 1 : 0;
}
