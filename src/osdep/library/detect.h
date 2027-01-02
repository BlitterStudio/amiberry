#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace amiberry::library
{
struct Detection
{
	// Empty (not a library item), whdload, floppy, cd, hardfile, rp9, configuration or ambiguous.
	std::string kind;
	std::string title;
	// Why the item may not start as it is. Empty when nothing was found wrong.
	std::string issue;
	// A .slave file's own path, or the slave member names inside a ZIP/7z archive.
	std::vector<std::string> slaves;
	// Host files belonging to this item (CD tracks and images), not titles of their own.
	std::vector<std::string> companions;
};

// Classifies one file for a recursive scan. Reads only headers, directories and small
// descriptors; never writes, extracts to disk or touches emulator state, so it is safe
// to call from a worker thread while a machine is running. All strings are UTF-8.
Detection detect(const std::filesystem::path& path, bool ipf_available);
}
