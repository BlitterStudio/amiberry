#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "library/whd_match.h"

using amiberry::library::Release;
using amiberry::library::WhdIndex;
using amiberry::library::find_release;

static int failures;

static void expect(const bool condition, const char* message)
{
	if (!condition) {
		std::cerr << message << '\n';
		failures++;
	}
}

static std::vector<std::string> titles(const std::vector<Release>& releases)
{
	std::vector<std::string> result;
	for (const auto& release : releases)
		result.push_back(release.title);
	return result;
}

static void write_file(const std::string& path, const std::string& content)
{
	std::ofstream file(std::filesystem::u8path(path), std::ios::binary | std::ios::trunc);
	file << content;
}

static const char* const database = R"({"games":[
	{"filename":"Game_v1","sha1":"AAAA","name":"Name first","variant_uuid":"u1",
		"slaves":[{"filename":"Game.slave"},{"filename":"GameCD32.slave"}]},
	{"filename":"Other","sha1":"bbbb","name":"SHA first"},
	{"filename":"Game_v1","sha1":"cccc","name":"Name last"},
	{"filename":"Copy","sha1":"BBBB","name":"SHA second"}
]})";

// The index must choose what the booter chooses from the same database.
static void expect_booter_agrees(const WhdIndex& index, const std::string& sha1,
	const std::string& filename, const char* message)
{
	const auto doc = nlohmann::json::parse(database);
	bool by_sha1 = false;
	const auto* booter = find_release(doc["games"], sha1, filename, by_sha1);
	const auto matches = index.match(sha1, filename);
	if (booter == nullptr) {
		expect(matches.empty(), message);
		return;
	}
	expect(!matches.empty() && matches.front().title == booter->value("name", std::string())
		&& matches.front().source == (by_sha1 ? "sha1" : "filename"), message);
}

static void test_matching(const std::string& path)
{
	write_file(path, database);
	const WhdIndex index(path);

	const auto by_sha1 = index.match("BbBb", "Game_v1");
	expect(titles(by_sha1) == std::vector<std::string>{ "SHA first", "SHA second" },
		"SHA1 collisions in database order, ahead of any filename match");
	expect(!by_sha1.empty() && by_sha1.front().source == "sha1", "SHA1 matches say so");

	const auto by_name = index.match("ffff", "Game_v1");
	expect(titles(by_name) == std::vector<std::string>{ "Name last", "Name first" },
		"an unknown SHA1 falls back to the filename, last entry first");
	expect(by_name.size() == 2 && by_name[1].source == "filename" && by_name[1].variant_uuid == "u1"
		&& by_name[1].slaves == std::vector<std::string>{ "Game.slave", "GameCD32.slave" },
		"a release keeps its variant and slaves");

	expect(titles(index.match("aaaa", "")) == std::vector<std::string>{ "Name first" },
		"an upper-case database SHA1 matches a lower-case one");
	expect(index.match("", "game_v1").empty(), "filenames are case-sensitive, as in the booter");
	expect(index.match("", "").empty(), "nothing to match by");

	expect_booter_agrees(index, "BBBB", "Game_v1", "booter agrees on a SHA1 collision");
	expect_booter_agrees(index, "cccc", "Game_v1", "booter agrees on a later SHA1 entry");
	expect_booter_agrees(index, "", "Game_v1", "booter agrees on a filename collision");
	expect_booter_agrees(index, "ffff", "Missing", "booter agrees on no match");
}

static void test_bundled_database()
{
	const std::string path = "whdboot/game-data/whdload_db.json";
	std::ifstream file(path);
	const auto doc = nlohmann::json::parse(file);
	const auto& games = doc.at("games");
	const WhdIndex index(path);
	for (const auto& game : games) {
		const auto sha1 = game.value("sha1", "");
		if (sha1.empty())
			continue;
		const auto matches = index.match(sha1, "");
		expect(!matches.empty() && matches.front().source == "sha1"
			&& matches.front().title == game.at("name"), "the first real release matches by digest");
		return;
	}
	expect(false, "the bundled WHDLoad database contains no checksums");
}

static void test_replacement(const std::string& path, const std::string& copy)
{
	write_file(path, database);
	write_file(copy, database);
	const WhdIndex before(path);
	expect(!before.revision().empty() && before.revision() == WhdIndex(copy).revision(),
		"the same content has the same revision");

	write_file(path, R"({"games":[{"filename":"Game_v1","sha1":"aaaa","name":"Replaced"}]})");
	const WhdIndex after(path);
	expect(after.revision() != before.revision(), "replacing the database changes the revision");
	expect(titles(after.match("aaaa", "")) == std::vector<std::string>{ "Replaced" },
		"a new index reads the new database");
	expect(titles(before.match("aaaa", "")) == std::vector<std::string>{ "Name first" },
		"an existing index keeps its snapshot");
}

static void expect_rejected(const std::string& path, const char* message)
{
	try {
		const WhdIndex index(path);
		expect(false, message);
	}
	catch (const std::exception&) {
	}
}

static void test_missing_and_malformed(const std::string& path)
{
	const WhdIndex none("");
	expect(none.revision().empty() && none.match("aaaa", "Game_v1").empty(),
		"without a database nothing matches");

	expect_rejected(path + ".missing", "a missing database is reported");
	for (const auto* content : { "", "{\"games\":[", "[]", "{\"games\":{}}",
		"{\"games\":[1]}", "{\"games\":[{\"sha1\":5}]}" }) {
		write_file(path, content);
		expect_rejected(path, "a malformed database is reported");
	}
}

int main()
{
	const auto directory = std::filesystem::temp_directory_path()
		/ ("amiberry-library-match-" + std::to_string(
			std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(directory);
	// A non-ASCII name: paths are UTF-8.
	const auto path = (directory / std::filesystem::u8path("whdload_\xc3\xa9.json")).u8string();
	const auto copy = (directory / "copy.json").u8string();

	try {
		test_matching(path);
		test_bundled_database();
		test_replacement(path, copy);
		test_missing_and_malformed(path);
	}
	catch (const std::exception& e) {
		expect(false, e.what());
	}

	std::error_code ec;
	std::filesystem::remove_all(directory, ec);
	return failures == 0 ? 0 : 1;
}
