#include "library/store.h"

#include <filesystem>
#include <stdexcept>
#include <system_error>
#include <unordered_map>
#include <utility>

#include <sqlite3.h>

namespace amiberry::library {
namespace {

constexpr int schema_version = 1;

// A path can keep several location rows, one per content it has held; `current`
// marks the latest. root_locations says which roots cover a row and whether they
// can still see it.
constexpr const char* schema = R"sql(
CREATE TABLE roots(
	id INTEGER PRIMARY KEY AUTOINCREMENT,
	path TEXT NOT NULL UNIQUE,
	generation INTEGER NOT NULL,
	scanning INTEGER NOT NULL);
CREATE TABLE titles(id INTEGER PRIMARY KEY AUTOINCREMENT);
CREATE TABLE editions(
	id INTEGER PRIMARY KEY AUTOINCREMENT,
	title_id INTEGER NOT NULL REFERENCES titles(id));
CREATE TABLE media(
	id INTEGER PRIMARY KEY,
	sha1 TEXT NOT NULL,
	size INTEGER NOT NULL,
	kind TEXT NOT NULL);
CREATE INDEX media_evidence ON media(sha1, size, kind);
CREATE TABLE members(
	edition_id INTEGER NOT NULL REFERENCES editions(id),
	position INTEGER NOT NULL,
	media_id INTEGER NOT NULL REFERENCES media(id),
	PRIMARY KEY(edition_id, position));
CREATE INDEX members_media ON members(media_id);
CREATE TABLE locations(
	id INTEGER PRIMARY KEY,
	media_id INTEGER NOT NULL REFERENCES media(id),
	path TEXT NOT NULL,
	current INTEGER NOT NULL,
	mtime INTEGER NOT NULL,
	title TEXT NOT NULL,
	details TEXT NOT NULL);
CREATE INDEX locations_path ON locations(path);
CREATE UNIQUE INDEX locations_current ON locations(path) WHERE current;
CREATE INDEX locations_media ON locations(media_id);
CREATE TABLE root_locations(
	root_id INTEGER NOT NULL REFERENCES roots(id) ON DELETE CASCADE,
	location_id INTEGER NOT NULL REFERENCES locations(id) ON DELETE CASCADE,
	seen INTEGER NOT NULL,
	available INTEGER NOT NULL,
	PRIMARY KEY(root_id, location_id));
CREATE INDEX root_locations_location ON root_locations(location_id);
CREATE TABLE user_overrides(
	edition_id INTEGER PRIMARY KEY REFERENCES editions(id),
	title TEXT,
	favourite INTEGER NOT NULL);
)sql";

std::string normalized(const std::string& path)
{
	auto result = std::filesystem::u8path(path).lexically_normal();
	if (!result.has_filename() && result.has_relative_path())
		result = result.parent_path();
	return result.u8string();
}

[[noreturn]] void fail(sqlite3* db)
{
	throw std::runtime_error(std::string("Game library database: ") + sqlite3_errmsg(db));
}

// A bound, cached statement; resetting it releases its read lock.
class Query {
public:
	explicit Query(sqlite3_stmt* statement) : statement_(statement) {}
	~Query()
	{
		if (!statement_)
			return;
		// Bindings point at caller strings, which the cached statement outlives.
		sqlite3_reset(statement_);
		sqlite3_clear_bindings(statement_);
	}
	Query(Query&& other) noexcept : statement_(std::exchange(other.statement_, nullptr)) {}
	Query(const Query&) = delete;
	Query& operator=(const Query&) = delete;

	void bind(int index, std::int64_t value)
	{
		check(sqlite3_bind_int64(statement_, index, value));
	}
	// Bound without copying, so temporaries are rejected.
	void bind(int index, const std::string& value)
	{
		check(sqlite3_bind_text(statement_, index, value.data(), static_cast<int>(value.size()), SQLITE_STATIC));
	}
	void bind(int index, std::string&& value) = delete;

	bool step()
	{
		const int result = sqlite3_step(statement_);
		if (result != SQLITE_ROW && result != SQLITE_DONE)
			fail(sqlite3_db_handle(statement_));
		return result == SQLITE_ROW;
	}
	std::int64_t number(int column) { return sqlite3_column_int64(statement_, column); }
	std::string text(int column)
	{
		const auto* value = reinterpret_cast<const char*>(sqlite3_column_text(statement_, column));
		return value ? std::string(value, sqlite3_column_bytes(statement_, column)) : std::string();
	}

private:
	void check(int result)
	{
		if (result != SQLITE_OK)
			fail(sqlite3_db_handle(statement_));
	}
	sqlite3_stmt* statement_;
};

}

struct Store::Impl {
	sqlite3* db = nullptr;
	// Keyed by the address of the SQL literal.
	std::unordered_map<const char*, sqlite3_stmt*> statements;

	~Impl()
	{
		for (const auto& statement : statements)
			sqlite3_finalize(statement.second);
		sqlite3_close(db);
	}

	void exec(const char* sql)
	{
		if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
			fail(db);
	}

	template<typename... Args>
	Query query(const char* sql, Args&&... args)
	{
		auto& statement = statements[sql];
		if (!statement && sqlite3_prepare_v2(db, sql, -1, &statement, nullptr) != SQLITE_OK)
			fail(db);
		Query result(statement);
		[[maybe_unused]] int index = 0;
		(result.bind(++index, std::forward<Args>(args)), ...);
		return result;
	}

	template<typename... Args>
	void run(const char* sql, Args&&... args)
	{
		query(sql, std::forward<Args>(args)...).step();
	}

	// Rolls back unless committed.
	struct Transaction {
		Impl& store;
		bool committed = false;
		explicit Transaction(Impl& owner, const char* begin = "BEGIN IMMEDIATE") : store(owner) { store.exec(begin); }
		~Transaction()
		{
			if (!committed)
				sqlite3_exec(store.db, "ROLLBACK", nullptr, nullptr, nullptr);
		}
		void commit()
		{
			store.exec("COMMIT");
			committed = true;
		}
	};

	std::int64_t version()
	{
		auto result = query("PRAGMA user_version");
		result.step();
		const auto value = result.number(0);
		if (value > schema_version)
			throw std::runtime_error("Game library database was written by a newer Amiberry; it was left unchanged");
		return value;
	}

	void backup(const std::string& destination)
	{
		// Copy beside the destination so an earlier backup survives until this one is complete.
		const auto partial = destination + ".tmp";
		std::error_code ignored;
		std::filesystem::remove(std::filesystem::u8path(partial), ignored);
		sqlite3* copy = nullptr;
		int result = sqlite3_open_v2(partial.c_str(), &copy, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
		if (result == SQLITE_OK) {
			if (auto* job = sqlite3_backup_init(copy, "main", db, "main")) {
				// finish() reports success for a busy step, so check both.
				const int stepped = sqlite3_backup_step(job, -1);
				result = sqlite3_backup_finish(job);
				if (stepped != SQLITE_DONE)
					result = stepped;
			} else {
				result = sqlite3_errcode(copy);
			}
		}
		sqlite3_close(copy);
		std::error_code error;
		if (result == SQLITE_OK)
			std::filesystem::rename(std::filesystem::u8path(partial), std::filesystem::u8path(destination), error);
		if (result != SQLITE_OK || error) {
			std::filesystem::remove(std::filesystem::u8path(partial), ignored);
			throw std::runtime_error("Game library database could not be backed up to " + destination
				+ ": " + (error ? error.message() : std::string(sqlite3_errstr(result))));
		}
	}

	void open(const std::string& path)
	{
		if (sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK)
			fail(db);
		sqlite3_busy_timeout(db, 500);
		exec("PRAGMA foreign_keys=ON");

		const auto found = version();
		if (found == schema_version)
			return;
		std::string saved;
		if (query("SELECT 1 FROM sqlite_master").step()) {
			saved = path + ".v" + std::to_string(found) + ".bak";
			backup(saved);
		}
		try {
			Transaction transaction(*this, "BEGIN EXCLUSIVE");
			if (version() < schema_version) {
				exec(schema);
				exec("PRAGMA user_version=1");
			}
			transaction.commit();
		} catch (const std::runtime_error& error) {
			if (saved.empty())
				throw;
			throw std::runtime_error(std::string(error.what())
				+ "; the database was left unchanged and a backup is at " + saved);
		}
	}

	bool scanning(Generation generation)
	{
		return query("SELECT 1 FROM roots WHERE id=?1 AND generation=?2 AND scanning",
			generation.root, generation.number).step();
	}

	void end_scan(Generation generation)
	{
		run("UPDATE roots SET scanning=0 WHERE id=?1", generation.root);
	}

	bool has_choices(std::int64_t media)
	{
		return query("SELECT 1 FROM members mb JOIN user_overrides o ON o.edition_id=mb.edition_id"
			" WHERE mb.media_id=?1", media).step();
	}

	// The media with exactly this evidence, else a new one in its own title and edition.
	std::int64_t media_for(const Record& record)
	{
		if (!record.sha1.empty()) {
			auto same = query("SELECT id FROM media WHERE sha1=?1 AND size=?2 AND kind=?3 ORDER BY id",
				record.sha1, record.size, record.kind);
			if (same.step())
				return same.number(0);
		}
		run("INSERT INTO titles DEFAULT VALUES");
		run("INSERT INTO editions(title_id) VALUES(?1)", sqlite3_last_insert_rowid(db));
		const std::int64_t edition = sqlite3_last_insert_rowid(db);
		run("INSERT INTO media(sha1,size,kind) VALUES(?1,?2,?3)", record.sha1, record.size, record.kind);
		const std::int64_t media = sqlite3_last_insert_rowid(db);
		run("INSERT INTO members(edition_id,position,media_id) VALUES(?1,0,?2)", edition, media);
		return media;
	}

	void publish(Generation generation, const Record& record)
	{
		const auto path = normalized(record.path);
		std::int64_t location = 0, media = 0, replaced = 0, replaced_media = 0;
		{
			auto known = query("SELECT l.id, l.media_id, l.current, m.sha1, m.size, l.mtime"
				" FROM locations l JOIN media m ON m.id=l.media_id"
				" WHERE l.path=?1 ORDER BY l.current DESC, l.id", path);
			while (!location && known.step()) {
				const auto sha1 = known.text(3);
				// Hashes decide when both sides have one, otherwise the timestamp does.
				const bool same = known.number(4) == record.size
					&& (sha1.empty() || record.sha1.empty()
						? known.number(5) == record.mtime : sha1 == record.sha1);
				if (same) {
					location = known.number(0);
					media = known.number(1);
				}
				if (known.number(2)) {
					replaced = known.number(0);
					replaced_media = known.number(1);
				}
			}
		}
		if (!location) {
			media = media_for(record);
			run("INSERT INTO locations(media_id,path,current,mtime,title,details) VALUES(?1,?2,0,0,'','')",
				media, path);
			location = sqlite3_last_insert_rowid(db);
		}
		if (replaced && replaced != location) {
			// Every root that covered the path now covers the new content. The old
			// content stays listed as missing only if the user made choices for it.
			run("INSERT OR REPLACE INTO root_locations(root_id,location_id,seen,available)"
				" SELECT root_id, ?1, seen, available FROM root_locations WHERE location_id=?2",
				location, replaced);
			if (has_choices(replaced_media))
				run("UPDATE root_locations SET available=0 WHERE location_id=?1", replaced);
			else
				run("DELETE FROM root_locations WHERE location_id=?1", replaced);
			run("UPDATE locations SET current=0 WHERE id=?1", replaced);
		}
		run("UPDATE locations SET current=1, mtime=?2, title=?3, details=?4 WHERE id=?1"
			" AND (NOT current OR mtime<>?2 OR title<>?3 OR details<>?4)",
			location, record.mtime, record.title, record.details);
		run("UPDATE media SET kind=?2, sha1=CASE ?3 WHEN '' THEN sha1 ELSE ?3 END WHERE id=?1"
			" AND (kind<>?2 OR (?3<>'' AND sha1<>?3))",
			media, record.kind, record.sha1);
		run("INSERT OR REPLACE INTO root_locations(root_id,location_id,seen,available) VALUES(?1,?2,?3,1)",
			generation.root, location, generation.number);
	}
};

Store::Store(const std::string& database_path) : impl_(std::make_unique<Impl>())
{
	impl_->open(database_path);
}

Store::~Store() = default;

Generation Store::begin_scan(const std::string& root_path)
{
	const auto path = normalized(root_path);
	Impl::Transaction transaction(*impl_);
	impl_->run("INSERT OR IGNORE INTO roots(path,generation,scanning) VALUES(?1,0,0)", path);
	impl_->run("UPDATE roots SET generation=generation+1, scanning=1 WHERE path=?1", path);
	Generation generation;
	{
		auto root = impl_->query("SELECT id, generation FROM roots WHERE path=?1", path);
		root.step();
		generation = { root.number(0), root.number(1) };
	}
	transaction.commit();
	return generation;
}

std::optional<Record> Store::lookup(const std::string& path)
{
	const auto key = normalized(path);
	auto row = impl_->query("SELECT l.path, m.size, l.mtime, m.sha1, m.kind, l.title, l.details"
		" FROM locations l JOIN media m ON m.id=l.media_id WHERE l.path=?1 AND l.current", key);
	if (!row.step())
		return std::nullopt;
	return Record{ row.text(0), row.number(1), row.number(2), row.text(3), row.text(4), row.text(5), row.text(6) };
}

bool Store::publish(Generation generation, const std::vector<Record>& batch)
{
	Impl::Transaction transaction(*impl_);
	if (!impl_->scanning(generation))
		return false;
	for (const auto& record : batch)
		impl_->publish(generation, record);
	transaction.commit();
	return true;
}

bool Store::finish(Generation generation)
{
	Impl::Transaction transaction(*impl_);
	if (!impl_->scanning(generation))
		return false;
	impl_->run("UPDATE root_locations SET available=0 WHERE root_id=?1 AND seen<>?2",
		generation.root, generation.number);
	impl_->end_scan(generation);
	transaction.commit();
	return true;
}

bool Store::unavailable(Generation generation)
{
	Impl::Transaction transaction(*impl_);
	if (!impl_->scanning(generation))
		return false;
	impl_->run("UPDATE root_locations SET available=0 WHERE root_id=?1", generation.root);
	impl_->end_scan(generation);
	transaction.commit();
	return true;
}

bool Store::cancel(Generation generation)
{
	Impl::Transaction transaction(*impl_);
	if (!impl_->scanning(generation))
		return false;
	impl_->end_scan(generation);
	transaction.commit();
	return true;
}

void Store::remove_root(const std::string& root_path)
{
	const auto path = normalized(root_path);
	impl_->run("DELETE FROM roots WHERE path=?1", path);
}

std::vector<Entry> Store::entries()
{
	// The first row of each edition is the location that represents it.
	auto row = impl_->query("SELECT mb.edition_id, o.title, o.favourite, max(r.available) AS available,"
		" l.path, m.size, l.mtime, m.sha1, m.kind, l.title, l.details"
		" FROM locations l"
		" JOIN root_locations r ON r.location_id=l.id"
		" JOIN media m ON m.id=l.media_id"
		" JOIN members mb ON mb.media_id=m.id"
		" LEFT JOIN user_overrides o ON o.edition_id=mb.edition_id"
		" GROUP BY mb.edition_id, l.id"
		" ORDER BY mb.edition_id, available DESC, l.current DESC, l.path");
	std::vector<Entry> result;
	while (row.step()) {
		const auto edition = row.number(0);
		if (!result.empty() && result.back().edition == edition)
			continue;
		auto& entry = result.emplace_back();
		entry.edition = edition;
		entry.title = row.text(1);
		entry.favourite = row.number(2) != 0;
		entry.available = row.number(3) != 0;
		entry.record = { row.text(4), row.number(5), row.number(6), row.text(7), row.text(8), row.text(9), row.text(10) };
		if (entry.title.empty())
			entry.title = entry.record.title;
	}
	return result;
}

void Store::edit(std::int64_t edition, const std::string& title, bool favourite)
{
	Impl::Transaction transaction(*impl_);
	if (!impl_->query("SELECT 1 FROM editions WHERE id=?1", edition).step())
		throw std::runtime_error("Game library edition does not exist");
	std::string detected;
	{
		// Same location order as entries().
		auto row = impl_->query("SELECT l.title, max(r.available) AS available"
			" FROM members mb"
			" JOIN locations l ON l.media_id=mb.media_id"
			" JOIN root_locations r ON r.location_id=l.id"
			" WHERE mb.edition_id=?1 GROUP BY l.id"
			" ORDER BY available DESC, l.current DESC, l.path", edition);
		if (row.step())
			detected = row.text(0);
	}
	const std::string none;
	const std::string& chosen = title == detected ? none : title;
	if (chosen.empty() && !favourite)
		impl_->run("DELETE FROM user_overrides WHERE edition_id=?1", edition);
	else
		impl_->run("INSERT OR REPLACE INTO user_overrides(edition_id,title,favourite) VALUES(?1,nullif(?2,''),?3)",
			edition, chosen, favourite);
	transaction.commit();
}

}
