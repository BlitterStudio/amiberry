#include "library/whd_match.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace amiberry::library {

// FNV-1a: tells one database from another, nothing more.
static std::string content_revision(const std::string& content)
{
	std::uint64_t hash = 14695981039346656037ULL;
	for (const unsigned char c : content)
	{
		hash ^= c;
		hash *= 1099511628211ULL;
	}
	char text[17];
	std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(hash));
	return text;
}

WhdIndex::WhdIndex(const std::string& db_path)
{
	if (db_path.empty())
		return;

	const auto path = std::filesystem::u8path(db_path);
	std::string content(static_cast<std::size_t>(std::filesystem::file_size(path)), '\0');
	std::ifstream file(path, std::ios::binary);
	if (!file.read(content.data(), static_cast<std::streamsize>(content.size())))
		throw std::runtime_error("Cannot read WHDLoad database: " + db_path);
	revision_ = content_revision(content);

	const auto doc = nlohmann::json::parse(content);
	const auto games = doc.find("games");
	if (games == doc.end() || !games->is_array())
		throw std::runtime_error("WHDLoad database has no 'games' array: " + db_path);

	releases_.reserve(games->size());
	for (const auto& game : *games)
	{
		const auto index = releases_.size();
		auto& release = releases_.emplace_back();
		release.title = game.value("name", std::string());
		release.variant_uuid = game.value("variant_uuid", std::string());
		if (const auto slaves = game.find("slaves"); slaves != game.end() && slaves->is_array())
		{
			release.slaves.reserve(slaves->size());
			for (const auto& slave : *slaves)
				release.slaves.push_back(slave.value("filename", std::string()));
		}
		if (const auto sha1 = lower_sha1(game.value("sha1", std::string())); !sha1.empty())
			by_sha1_[sha1].push_back(index);
		if (const auto filename = game.value("filename", std::string()); !filename.empty())
			by_filename_[filename].push_back(index);
	}
}

std::vector<Release> WhdIndex::match(const std::string& sha1, const std::string& filename) const
{
	std::vector<Release> matches;
	const auto add = [&](const std::size_t index, const char* source)
	{
		matches.push_back(releases_[index]);
		matches.back().source = source;
	};

	if (const auto found = by_sha1_.find(lower_sha1(sha1)); found != by_sha1_.end())
	{
		for (const auto index : found->second)
			add(index, "sha1");
	}
	else if (const auto named = by_filename_.find(filename); named != by_filename_.end())
	{
		// The last entry of a name is the booter's choice.
		for (auto index = named->second.rbegin(); index != named->second.rend(); ++index)
			add(*index, "filename");
	}
	return matches;
}

} // namespace amiberry::library
