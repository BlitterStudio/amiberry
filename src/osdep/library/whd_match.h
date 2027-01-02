#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

// Matching of WHDLoad archives against whdload_db.json, shared by the booter
// and the library scanner. Needs neither emulator state nor, for this header,
// a JSON library.
namespace amiberry::library {

inline std::string lower_sha1(std::string sha1)
{
	std::transform(sha1.begin(), sha1.end(), sha1.begin(),
		[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return sha1;
}

// The release of the database's "games" array that belongs to an archive: the
// first entry with its SHA1 (any letter case), otherwise the last one with its
// filename (bare stem, exact). nullptr when neither matches. [Games] is a
// nlohmann::json array; a malformed entry throws its exception.
template<typename Games>
const typename Games::value_type* find_release(const Games& games, const std::string& sha1,
	const std::string& filename, bool& matched_by_sha1)
{
	const auto wanted_sha1 = lower_sha1(sha1);
	const typename Games::value_type* selected = nullptr;
	matched_by_sha1 = false;
	for (const auto& game : games)
	{
		if (!wanted_sha1.empty() && lower_sha1(game.value("sha1", std::string())) == wanted_sha1)
		{
			matched_by_sha1 = true;
			return &game;
		}
		if (!filename.empty() && game.value("filename", std::string()) == filename)
			selected = &game;
	}
	return selected;
}

struct Release
{
	std::string title;
	std::string variant_uuid;
	std::string source; // "sha1" or "filename"
	std::vector<std::string> slaves;
};

// An immutable snapshot of the release database: construct a new one to see a
// replaced file.
class WhdIndex
{
public:
	// [db_path] is the UTF-8 path of whdload_db.json; empty means there is no
	// database and nothing matches. Throws std::exception when the file cannot
	// be read or is malformed.
	explicit WhdIndex(const std::string& db_path);

	// Identifies the database's content; empty without a database.
	const std::string& revision() const { return revision_; }

	// Every release sharing the SHA1, or else the filename, under the rules of
	// find_release(). front() is the one the booter would launch.
	std::vector<Release> match(const std::string& sha1, const std::string& filename) const;

private:
	using Lookup = std::unordered_map<std::string, std::vector<std::size_t>>;

	std::vector<Release> releases_;
	Lookup by_sha1_;
	Lookup by_filename_;
	std::string revision_;
};

} // namespace amiberry::library
