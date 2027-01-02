#include "library/scan.h"
#include "library/store.h"
#include "library/whd_match.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cassert>
#include <fstream>
#include <future>
#include <iostream>

namespace fs = std::filesystem;
using namespace amiberry::library;
using nlohmann::json;

static void write_file(const fs::path& path, const std::string& data)
{
	std::ofstream file(path, std::ios::binary);
	file << data;
	assert(file.good());
}

static void inventory(const fs::path& temp)
{
	const auto root = temp / "collection";
	const auto nested = root / fs::u8path(u8"Jeux été");
	fs::create_directories(nested);
	const auto archive = nested / "Renamed.lha";
	const auto db = temp / "whdload_db.json";
	write_file(archive, "abc");
	write_file(db, R"({"games":[
		{"filename":"Renamed","name":"Filename only","variant_uuid":"weak"},
		{"filename":"Other","name":"Known release","sha1":"a9993e364706816aba3e25717850c26c9cd0d89d",
		 "variant_uuid":"exact","slaves":[{"filename":"Game.slave"}]}
	]})");
	Store store((temp / "catalogue.sqlite").u8string());
	const WhdIndex original(db.u8string());
	auto result = scan_root(store, root, original);
	assert(result.status == ScanStatus::Complete && result.hashed == 1 && result.published == 1);
	const auto first = store.entries().at(0);
	assert(first.title == "Known release" && first.available);
	const auto details = json::parse(first.record.details);
	assert(details["releases"][0]["source"] == "sha1");
	assert(details["releases"][0]["variant_uuid"] == "exact");
	assert(details["releases"][0]["slaves"][0] == "Game.slave");
	store.edit(first.edition, "My label", true);

	assert(scan_root(store, root, original).hashed == 0);
	assert(scan_root(store, nested, original).hashed == 0);
	assert(store.entries().size() == 1);
	store.remove_root(nested.u8string());
	assert(store.entries().at(0).available);

	write_file(db, R"({"games":[{"filename":"Renamed","name":"Revised","variant_uuid":"new"}]})");
	const WhdIndex revised(db.u8string());
	assert(scan_root(store, root, revised).hashed == 0);
	const auto updated = store.entries().at(0);
	assert(updated.edition == first.edition && updated.title == "My label" && updated.favourite);
	assert(updated.record.title == "Revised");
	assert(json::parse(updated.record.details)["releases"][0]["source"] == "filename");

	fs::rename(archive, nested / "Unknown.lha");
	assert(scan_root(store, root, revised).status == ScanStatus::Complete);
	assert(store.entries().size() == 1 && store.entries().front().edition == first.edition);
	fs::rename(root, temp / "detached");
	assert(scan_root(store, root, revised).status == ScanStatus::Unavailable);
	assert(!store.entries().at(0).available && store.entries().at(0).favourite);
	fs::rename(temp / "detached", root);
	assert(scan_root(store, root, revised).status == ScanStatus::Complete);
	assert(store.entries().at(0).available && store.entries().at(0).title == "My label");

	const auto file = nested / "Unknown.lha";
	const auto timestamp = fs::last_write_time(file);
	write_file(file, "xyz");
	fs::last_write_time(file, timestamp);
	ScanOptions full;
	full.full_recheck = true;
	assert(scan_root(store, root, revised, full).hashed == 1);
	const auto changed = store.lookup(file.u8string());
	assert(changed && changed->sha1 == "66b27417d37e024c46526c2f6d358a754fc552f3");
	assert(json::parse(changed->details)["releases"].empty());
	for (const auto& entry : store.entries()) {
		if (entry.available)
			assert(entry.edition != first.edition && !entry.favourite && entry.title != "My label");
	}
}

static void media_sets(const fs::path& temp)
{
	const auto root = temp / "sets";
	const auto install = root / "Installed";
	fs::create_directories(install / "data");
	write_file(install / "One.SLAVE", "1");
	write_file(install / "Two.slave", "2");
	write_file(install / "data" / "payload.adf", "payload");
	fs::create_directory(root / "tracks");
	write_file(root / "Soundtrack.cue", "FILE \"tracks/Track.bin\" BINARY\n TRACK 01 MODE1/2352\n INDEX 01 00:00:00\n");
	write_file(root / "tracks" / "Track.bin", "data");
	write_file(root / "Save.uss", "state");
	write_file(root / "Manual.hdf", "disk");
	write_file(root / "Unknown.adf", std::string(200000, 'a'));
	write_file(temp / "outside.adf", "private");
#ifndef _WIN32
	fs::create_directory_symlink(root, root / "loop");
	fs::create_symlink(temp / "outside.adf", root / "link.adf");
#endif
	Store store((temp / "sets.sqlite").u8string());
	const WhdIndex empty("");
	const auto result = scan_root(store, root, empty);
	assert(result.status == ScanStatus::Complete && result.published == 3);
	const auto installed = store.lookup(install.u8string());
	assert(installed && installed->kind == "whdload");
	assert(json::parse(installed->details)["slaves"] == json::array({"One.SLAVE", "Two.slave"}));
	assert(store.lookup((root / "Soundtrack.cue").u8string()));
	assert(!store.lookup((root / "tracks" / "Track.bin").u8string()));
	assert(!store.lookup((root / "link.adf").u8string()));
	const auto disk = store.lookup((root / "Unknown.adf").u8string());
	assert(disk && disk->sha1 == "ec99adda39f462070e2c7ecbc8433e70dc9fb54c");
	assert(scan_root(store, root, empty).hashed == 0);
	fs::remove(root / "tracks" / "Track.bin");
	assert(scan_root(store, root, empty).status == ScanStatus::Complete);
	const auto cd = store.lookup((root / "Soundtrack.cue").u8string());
	assert(cd && json::parse(cd->details)["issue"] != "");
#ifndef _WIN32
	fs::create_directory_symlink(root, temp / "redirect");
	assert(scan_root(store, temp / "redirect", empty).status == ScanStatus::Unavailable);
#endif
}

static void partial_scans(const fs::path& temp)
{
	const auto root = temp / "many";
	fs::create_directories(root);
	const auto old = root / "original.adf";
	write_file(old, "original");
	Store store((temp / "partial.sqlite").u8string());
	const WhdIndex empty("");
	assert(scan_root(store, root, empty).status == ScanStatus::Complete);
	fs::remove(old);
	for (int i = 0; i < 140; ++i)
		write_file(root / (std::to_string(i) + ".adf"), std::to_string(i));

	std::atomic_bool cancel{false};
	ScanOptions options;
	options.cancel = &cancel;
	options.progress = [&](const ScanProgress& progress) {
		if (progress.published != 0) {
			assert(progress.published < 140);
			assert(store.entries().size() == progress.published + 1);
			cancel = true;
		}
	};
	const auto interrupted = scan_root(store, root, empty, options);
	assert(interrupted.status == ScanStatus::Cancelled && interrupted.published > 0);
	const auto kept = store.entries();
	assert(std::all_of(kept.begin(), kept.end(), [](const auto& e) { return e.available; }));

	cancel = false;
	options.progress = [&](const ScanProgress&) { fs::rename(root, temp / "offline"); };
	const auto detached = scan_root(store, root, empty, options);
	assert(detached.status == ScanStatus::Unavailable && detached.published < 140);
	for (const auto& entry : store.entries())
		assert(!entry.available);
	fs::rename(temp / "offline", root);

	options.progress = [&](const ScanProgress& progress) {
		if (progress.published != 0) {
			const auto newer = store.begin_scan(root.u8string());
			assert(store.finish(newer));
		}
	};
	assert(scan_root(store, root, empty, options).status == ScanStatus::Superseded);
	for (const auto& e : store.entries())
		assert(!e.available);

	options.progress = [&](const ScanProgress& progress) {
		if (progress.published != 0)
			store.remove_root(root.u8string());
	};
	assert(scan_root(store, root, empty, options).status == ScanStatus::Superseded);
	assert(store.entries().empty());
}

int main(int argc, char** argv)
{
	assert(argc == 2);
	const fs::path temp = fs::u8path(argv[1]);
	std::async(std::launch::async, [&] {
		inventory(temp);
		media_sets(temp);
		partial_scans(temp);
	}).get();
	std::cout << "Game library scan tests passed\n";
}
