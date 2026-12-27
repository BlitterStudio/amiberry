/*
 * What the WHDBooter update reports about the game database.
 */
#pragma once

#include <string>

// The time the database was built, readable. "generated" is when
// amiberry-game-db built the JSON and changes with every update of it;
// "upstream_timestamp" only says when the XML it starts from was built, so it
// is used when "generated" is missing.
inline std::string whdboot_db_time(const std::string& generated, const std::string& upstream_timestamp)
{
	const std::string& stamp = generated.empty() ? upstream_timestamp : generated;
	// 2026-12-26T23:53:05Z
	if (stamp.size() == 20 && stamp[10] == 'T' && stamp[19] == 'Z')
		return stamp.substr(0, 10) + " " + stamp.substr(11, 8) + " UTC";
	return stamp;
}

// The message shown once the WHDBooter files are updated.
inline std::string whdboot_updated_message(const std::string& previous_db_time, const std::string& current_db_time)
{
	std::string message = "WHDBooter files updated.";
	if (current_db_time.empty())
		return message;
	if (previous_db_time.empty())
		return message + "\n\nGame database built: " + current_db_time;
	if (previous_db_time == current_db_time)
		return message + "\n\nThe game database is unchanged.\nBuilt: " + current_db_time;
	return message + "\n\nGame database updated.\nPrevious: " + previous_db_time + "\nNew: " + current_db_time;
}
