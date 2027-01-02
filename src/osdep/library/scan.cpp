#include "library/scan.h"

#include "library/detect.h"
#include "library/store.h"
#include "library/whd_match.h"
#include "imgui/play_content_detection.h"
#include "sha1.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <unordered_set>

namespace amiberry::library {
namespace {
namespace fs = std::filesystem;
using nlohmann::json;

std::string extension(const fs::path& path)
{
	auto ext = path.extension().u8string();
	std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return std::tolower(ch); });
	return ext;
}

bool is_descriptor(const std::string& ext)
{
	return ext == ".cue" || ext == ".ccd" || ext == ".mds";
}

// A pass owns its traversal and hash buffers. Nothing below opens zfile handles,
// evaluates a configuration, or touches the running machine's preferences.
class Scan {
public:
	Scan(Store& store, Generation generation, const WhdIndex& index, const ScanOptions& options)
		: store(store), generation(generation), index(index), options(options) {}

	ScanProgress run(const fs::path& root)
	{
		std::vector<fs::path> pending{root};
		while (!pending.empty() && active()) {
			auto dir = std::move(pending.back());
			pending.pop_back();
			try {
				// A queued directory (or a reconnected root) may now be a link.
				if (!fs::is_directory(fs::symlink_status(dir))) {
					progress.errors.push_back(dir.u8string() + ": folder unavailable");
					if (dir == root)
						progress.status = ScanStatus::Unavailable;
					continue;
				}
				visit(dir, pending);
			} catch (const std::system_error& e) {
				progress.errors.emplace_back(e.what());
				if (dir == root && progress.visited == 0)
					progress.status = ScanStatus::Unavailable;
			}
		}
		if (active())
			flush();
		if (active()) {
			// An interrupted traversal must never reconcile absences. A removable
			// root can disappear even after the last directory entry was read.
			std::error_code ec;
			if (!fs::is_directory(fs::symlink_status(root, ec))) {
				progress.status = ScanStatus::Unavailable;
				progress.errors.push_back(root.u8string() + ": folder unavailable");
			} else if (!progress.errors.empty()) {
				progress.status = ScanStatus::Incomplete;
			} else {
				progress.status = ScanStatus::Complete;
			}
		}
		if (progress.status != ScanStatus::Superseded) {
			const bool current = progress.status == ScanStatus::Complete ? store.finish(generation)
				: progress.status == ScanStatus::Unavailable ? store.unavailable(generation)
				: store.cancel(generation);
			if (!current)
				progress.status = ScanStatus::Superseded;
		}
		return std::move(progress);
	}

private:
	Store& store;
	Generation generation;
	const WhdIndex& index;
	const ScanOptions& options;
	ScanProgress progress;
	std::vector<Record> batch;
	std::unordered_set<fs::path> companions;
	std::array<unsigned char, 65536> buffer;

	bool active()
	{
		if (progress.status == ScanStatus::Running && options.cancel && options.cancel->load())
			progress.status = ScanStatus::Cancelled;
		return progress.status == ScanStatus::Running;
	}

	void flush()
	{
		if (batch.empty() || !active())
			return;
		if (!store.publish(generation, batch)) {
			progress.status = ScanStatus::Superseded;
			return;
		}
		progress.published += batch.size();
		batch.clear();
		if (options.progress)
			options.progress(progress);
	}

	void queue(Record record)
	{
		batch.push_back(std::move(record));
		if (batch.size() == 64)
			flush();
	}

	bool hash(const fs::path& path, Record& record)
	{
		std::ifstream input(path, std::ios::binary);
		sha1_context ctx;
		sha1_starts(&ctx);
		std::int64_t bytes = 0;
		while (input && active()) {
			input.read(reinterpret_cast<char*>(buffer.data()), buffer.size());
			bytes += input.gcount();
			sha1_update(&ctx, buffer.data(), static_cast<int>(input.gcount()));
		}
		if (!active())
			return false;
		if (input.bad() || !input.eof() || bytes != record.size ||
			fs::last_write_time(path).time_since_epoch().count() != record.mtime) {
			progress.errors.push_back(record.path + ": unreadable or changed during scan");
			return false;
		}
		unsigned char digest[20];
		sha1_finish(&ctx, digest);
		constexpr char digits[] = "0123456789abcdef";
		record.sha1.reserve(40);
		for (auto byte : digest) {
			record.sha1 += digits[byte >> 4];
			record.sha1 += digits[byte & 15];
		}
		++progress.hashed;
		return true;
	}

	void identify(Record record, const std::string& stem, const Detection& detected)
	{
		record.kind = detected.kind;
		record.title = detected.title.empty() ? stem : detected.title;
		json details = {{"issue", detected.issue}, {"slaves", detected.slaves},
			{"companions", detected.companions}, {"ipf_available", options.ipf_available}};
		if (record.kind == "whdload") {
			details["revision"] = index.revision();
			details["detected_title"] = record.title;
			auto& releases = details["releases"] = json::array();
			const auto matches = index.match(record.sha1, stem);
			for (const auto& match : matches) {
				releases.push_back({{"title", match.title}, {"variant_uuid", match.variant_uuid},
					{"source", match.source}, {"slaves", match.slaves}});
			}
			if (matches.size() == 1 && !matches.front().title.empty())
				record.title = matches.front().title;
		}
		record.details = details.dump(-1, ' ', false, json::error_handler_t::replace);
		queue(std::move(record));
	}

	bool reuse(Record& record, const fs::path& path)
	{
		auto previous = store.lookup(record.path);
		if (!previous || previous->size != record.size || previous->mtime != record.mtime)
			return false;
		const auto details = json::parse(previous->details, nullptr, false);
		if (!details.is_object() || details.value("ipf_available", false) != options.ipf_available) {
			record.sha1 = std::move(previous->sha1);
			return false;
		}
		if (previous->kind == "whdload" && details.value("revision", "") != index.revision()) {
			Detection detected;
			detected.kind = previous->kind;
			detected.title = details.value("detected_title", "");
			detected.issue = details.value("issue", "");
			detected.slaves = details.value("slaves", std::vector<std::string>{});
			identify(std::move(*previous), path.stem().u8string(), detected);
		} else {
			queue(std::move(*previous));
		}
		return true;
	}

	void file(const fs::path& path)
	{
		if (companions.count(path))
			return;
		const auto ext = extension(path);
		Record record;
		record.path = path.u8string();
		record.size = static_cast<std::int64_t>(fs::file_size(path));
		record.mtime = fs::last_write_time(path).time_since_epoch().count();
		// A referenced track can disappear without changing its descriptor.
		if (!options.full_recheck && !is_descriptor(ext) && reuse(record, path))
			return;
		const auto detected = detect(path, options.ipf_available);
		if (detected.kind.empty() || detected.kind == "hardfile")
			return;
		for (const auto& companion : detected.companions)
			companions.insert(fs::u8path(companion).lexically_normal());
		// Equal descriptor bytes do not imply equal relative media targets.
		if (record.sha1.empty() && !is_descriptor(ext) && ext != ".uae" && !hash(path, record))
			return;
		identify(std::move(record), path.stem().u8string(), detected);
	}

	void visit(const fs::path& dir, std::vector<fs::path>& pending)
	{
		std::vector<fs::path> files;
		std::vector<std::string> slaves;
		const auto previous = pending.size();
		for (const auto& entry : fs::directory_iterator(dir)) {
			if (!active())
				return;
			++progress.visited;
			try {
				const auto type = entry.symlink_status().type();
				if (type == fs::file_type::directory)
					pending.push_back(entry.path());
				if (type != fs::file_type::regular)
					continue;
				auto name = entry.path().filename().u8string();
				if (name.rfind("._", 0) == 0)
					continue;
				if (extension(entry.path()) == ".slave") {
					slaves.push_back(std::move(name));
					continue;
				}
				const auto hint = play_detect_content(name, false).type;
				if (hint != PlayContentType::Unknown && hint != PlayContentType::Savestate
					&& hint != PlayContentType::Hardfile)
					files.push_back(entry.path());
			} catch (const std::system_error& e) {
				progress.errors.emplace_back(e.what());
			}
		}
		if (!slaves.empty()) {
			// The directory is the boot target, including any data subtrees.
			pending.resize(previous);
			std::sort(slaves.begin(), slaves.end());
			Detection install;
			install.kind = "whdload";
			install.slaves = std::move(slaves);
			Record record;
			record.path = dir.u8string();
			for (const auto& name : install.slaves) {
				const auto path = dir / fs::u8path(name);
				record.size += static_cast<std::int64_t>(fs::file_size(path));
				const auto stamp = fs::last_write_time(path).time_since_epoch().count();
				if (name == install.slaves.front() || stamp > record.mtime)
					record.mtime = stamp;
			}
			identify(std::move(record), dir.filename().u8string(), install);
			return;
		}
		// Descriptors can reference tracks in this folder or its descendants.
		std::partition(files.begin(), files.end(), [](const fs::path& path) { return is_descriptor(extension(path)); });
		for (const auto& path : files) {
			if (!active())
				return;
			try {
				file(path);
			} catch (const std::system_error& e) {
				progress.errors.emplace_back(e.what());
			}
		}
	}
};

} // namespace

ScanProgress scan_root(Store& store, const fs::path& root, const WhdIndex& index, const ScanOptions& options)
{
	auto path = fs::absolute(root).lexically_normal();
	if (!path.has_filename() && path.has_relative_path())
		path = path.parent_path();
	const auto generation = store.begin_scan(path.u8string());
	return Scan(store, generation, index, options).run(path);
}

} // namespace amiberry::library
