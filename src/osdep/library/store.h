#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace amiberry::library {

struct Generation {
	std::int64_t root = 0;
	std::int64_t number = 0;
};

// Facts the scanner observed about one location. All strings are UTF-8.
struct Record {
	std::string path;
	std::int64_t size = 0;
	std::int64_t mtime = 0;
	// Empty when the content was not hashed. Size and mtime then decide whether
	// the location still holds the same content, and it is never deduplicated.
	std::string sha1;
	std::string kind;
	std::string title;
	std::string details; // JSON text
};

// One edition. The record is its first available location, else its first known one.
struct Entry {
	std::int64_t edition = 0;
	std::string title; // user title, else record.title
	bool favourite = false;
	bool available = false;
	Record record;
};

// The local catalogue of one profile. Not thread safe: the caller serializes all
// access on one worker. Every failure throws std::runtime_error, including a busy,
// unreadable or newer database, which is never reset.
// Paths are compared after lexical normalisation and returned in that form.
class Store {
public:
	explicit Store(const std::string& database_path);
	~Store();
	Store(const Store&) = delete;
	Store& operator=(const Store&) = delete;

	// Starts a scan of a root, adding it if needed. Supersedes earlier scans of it.
	Generation begin_scan(const std::string& root_path);
	// The facts last published for a path, whether or not it is reachable now.
	std::optional<Record> lookup(const std::string& path);

	// The four calls below return false and change nothing when the generation
	// is stale: superseded, already ended, or its root was removed.
	bool publish(Generation generation, const std::vector<Record>& batch);
	// Ends a complete scan: locations of this root it did not publish become missing.
	bool finish(Generation generation);
	// Ends a scan that lost access: all locations of this root become missing.
	bool unavailable(Generation generation);
	// Ends an abandoned scan: what it published stays and nothing becomes missing.
	bool cancel(Generation generation);

	// Hides what only this root provided. Choices are kept and return with the files.
	void remove_root(const std::string& root_path);

	std::vector<Entry> entries();
	// An empty title, or the detected one, clears the user title.
	void edit(std::int64_t edition, const std::string& title, bool favourite);

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

}
