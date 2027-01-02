#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <zlib.h>

#include "library/detect.h"

namespace fs = std::filesystem;
using amiberry::library::Detection;
using amiberry::library::detect;

static int failures;
static fs::path root;

static void expect(const bool condition, const std::string& message)
{
	if (!condition) {
		std::cerr << message << '\n';
		failures++;
	}
}

static fs::path write_file(const std::string& name, const std::string& data)
{
	const auto path = root / fs::u8path(name);
	fs::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << data;
	return path;
}

static Detection detect_file(const std::string& name, const std::string& data = "x",
	const bool ipf_available = true)
{
	return detect(write_file(name, data), ipf_available);
}

static void expect_item(const Detection& detection, const std::string& kind, const bool has_issue,
	const std::string& message)
{
	expect(detection.kind == kind && detection.issue.empty() != has_issue,
		message + " (kind '" + detection.kind + "', issue '" + detection.issue + "')");
}

static void append(std::string& out, const std::uint64_t value, const int bytes)
{
	for (int index = 0; index < bytes; ++index)
		out += static_cast<char>(value >> (8 * index));
}

static void append_be(std::string& out, const std::uint64_t value, const int bytes)
{
	for (int index = bytes - 1; index >= 0; --index)
		out += static_cast<char>(value >> (8 * index));
}

static std::uint32_t checksum(const std::string& data)
{
	return static_cast<std::uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(data.data()),
		static_cast<uInt>(data.size())));
}

struct Member
{
	std::string name;
	std::string data = "x";
	bool deflated = false;
};

static std::string make_zip(const std::vector<Member>& members)
{
	std::string out;
	std::string directory;
	for (const auto& member : members) {
		std::string stored = member.data;
		if (member.deflated) {
			z_stream stream {};
			deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
			stored.assign(deflateBound(&stream, static_cast<uLong>(member.data.size())), '\0');
			stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(member.data.data()));
			stream.avail_in = static_cast<uInt>(member.data.size());
			stream.next_out = reinterpret_cast<Bytef*>(stored.data());
			stream.avail_out = static_cast<uInt>(stored.size());
			deflate(&stream, Z_FINISH);
			stored.resize(stream.total_out);
			deflateEnd(&stream);
		}

		std::string common;
		append(common, 20, 2);
		append(common, 0, 2);
		append(common, member.deflated ? Z_DEFLATED : 0, 2);
		append(common, 0, 4);
		append(common, checksum(member.data), 4);
		append(common, stored.size(), 4);
		append(common, member.data.size(), 4);
		append(common, member.name.size(), 2);
		append(common, 0, 2);

		append(directory, 0x02014b50, 4);
		append(directory, 20, 2);
		directory += common;
		append(directory, 0, 10);
		append(directory, out.size(), 4);
		directory += member.name;

		append(out, 0x04034b50, 4);
		out += common + member.name + stored;
	}

	const auto directory_offset = out.size();
	out += directory;
	append(out, 0x06054b50, 4);
	append(out, 0, 4);
	append(out, members.size(), 2);
	append(out, members.size(), 2);
	append(out, directory.size(), 4);
	append(out, directory_offset, 4);
	append(out, 0, 2);
	return out;
}

// A 7z archive of empty files: enough for listing without needing an encoder.
static std::string make_7z(const std::vector<std::string>& names)
{
	std::string name_data(1, '\0');
	for (const auto& name : names) {
		for (const char ch : name)
			append(name_data, static_cast<unsigned char>(ch), 2);
		append(name_data, 0, 2);
	}
	const std::string all_set(1, static_cast<char>(0xff << (8 - names.size())));

	std::string header("\x01\x05", 2);
	append(header, names.size(), 1);
	for (const char property : { '\x0e', '\x0f' }) {
		header += property;
		append(header, all_set.size(), 1);
		header += all_set;
	}
	header += '\x11';
	append(header, name_data.size(), 1);
	header += name_data;
	header.append(2, '\0');

	std::string start;
	append(start, 0, 8);
	append(start, header.size(), 8);
	append(start, checksum(header), 4);
	std::string out("7z\xbc\xaf\x27\x1c\x00\x04", 8);
	append(out, checksum(start), 4);
	return out + start + header;
}

static std::string make_chd(const std::string& tag)
{
	std::string out = "MComprHD";
	append_be(out, 124, 4);
	append_be(out, 5, 4);
	out.resize(48, '\0');
	append_be(out, 124, 8);
	out.resize(124, '\0');
	out += tag;
	append_be(out, 0, 12);
	return out;
}

static std::string make_rp9(const std::string& media)
{
	return "<?xml version=\"1.0\"?><rp9><requirements><host>Amiga Forever</host>"
		"<playerversion>1.0.0.0</playerversion></requirements><application>"
		"<description><title>Packaged Game</title></description>"
		"<configuration><system>a-500</system></configuration><media>" + media
		+ "</media></application></rp9>";
}

static void test_non_games_are_ignored()
{
	fs::create_directories(root / "ordinary");
	expect_item(detect(root / "ordinary", true), "", false, "a directory yields no title");
	expect_item(detect_file("notes.txt"), "", false, "unrelated files are ignored");
	expect_item(detect_file("game.uss"), "", false, "savestates never become games");
	expect_item(detect_file("._game.adf"), "", false, "macOS metadata files are ignored");
	expect_item(detect_file("backup.tar.gz"), "", false, "a tarball is not a floppy");
}

static void test_plain_media()
{
	const auto adf = detect_file("Lotus.ADF");
	expect_item(adf, "floppy", false, "ADF is a floppy");
	expect(adf.title == "Lotus", "the title is the file name");
	const auto compressed = detect_file("Lotus.adf.gz");
	expect_item(compressed, "floppy", false, "a compressed ADF is a floppy");
	expect(compressed.title == "Lotus", "both extensions are removed from the title");
	expect_item(detect_file("disk.adz"), "floppy", false, "ADZ is a floppy");
	expect_item(detect_file("disk.dms"), "floppy", false, "DMS is a floppy");
	expect_item(detect_file("disk.ipf"), "floppy", false, "IPF works when supported");
	expect_item(detect_file("disk.ipf", "x", false), "floppy", true, "missing IPF support is reported");
	expect_item(detect_file("disc.iso"), "cd", false, "ISO is a CD");
	expect_item(detect_file("setup.uae"), "configuration", false, "UAE is a configuration");
	expect_item(detect_file("disk.img"), "ambiguous", true, "IMG is ambiguous");
	expect_item(detect_file("loose.bin"), "ambiguous", true, "a lone BIN is ambiguous");
	expect_item(detect_file("system.hdf"), "hardfile", true, "hardfiles need explicit attachment");
	expect_item(detect(root / "gone.adf", true), "floppy", true, "a vanished file is reported");
}

static void test_extracted_install()
{
	const auto slave = write_file("Installs/Turrican-\xc3\xbc/Turrican.Slave", "x");
	const auto detection = detect(slave, true);
	expect_item(detection, "whdload", false, "a slave file is a WHDLoad install");
	expect(detection.title == "Turrican-\xc3\xbc", "the install folder names the game");
	expect(detection.slaves == std::vector<std::string> { slave.u8string() }, "the slave is reported");
}

static void test_chd()
{
	expect_item(detect_file("cd.chd", make_chd("CHT2")), "cd", false, "a CD CHD is a CD");
	expect_item(detect_file("hd.chd", make_chd("GDDD")), "hardfile", true, "a disk CHD is a hardfile");
	expect_item(detect_file("bad.chd", "nonsense"), "ambiguous", true, "an invalid CHD stays unresolved");
}

static void test_cue()
{
	const auto bin = write_file("cd/Game Track 1.bin", "x");
	const std::string track = "  TRACK 01 MODE1/2352\r\n    INDEX 01 00:00:00\r\n";
	const auto complete = detect_file("cd/game.cue", "FILE \"Game Track 1.bin\" BINARY\r\n" + track);
	expect_item(complete, "cd", false, "a complete CUE is a CD");
	expect(complete.companions == std::vector<std::string> { bin.lexically_normal().u8string() },
		"CUE tracks are companions");

	const auto foreign = detect_file("cd/foreign.cue",
		"FILE \"C:\\rips\\Game Track 1.bin\" BINARY\n" + track);
	expect_item(foreign, "cd", false, "an absolute reference falls back to the sibling file");
	expect(foreign.companions == complete.companions, "only the sibling is a companion");

	write_file("outside.bin", "x");
	const auto escaping = detect_file("cd/escape.cue", "FILE \"../outside.bin\" BINARY\n" + track);
	expect_item(escaping, "cd", true, "a track outside the CUE folder is not followed");
	expect(escaping.companions.empty(), "outside files are never companions");

	expect_item(detect_file("cd/broken.cue", "FILE \"missing.bin\" BINARY\n" + track), "cd", true,
		"a missing track is reported");
	expect_item(detect_file("cd/empty.cue", "REM nothing\n"), "cd", true, "an incomplete CUE is reported");

	std::error_code error;
	fs::create_symlink(root / "outside.bin", root / "cd" / "link.bin", error);
	if (!error) {
		const auto linked = detect_file("cd/linked.cue", "FILE link.bin BINARY\n" + track);
		expect_item(linked, "cd", true, "symlinked tracks are not followed");
	}
}

static void test_zip()
{
	const auto whd = detect_file("whd.zip",
		make_zip({ { "Game/" }, { "Game/Game.Slave" }, { "Game/Aga.slave" }, { "Game/data.bin" },
			{ "__MACOSX/Game/._Game.slave" } }));
	expect_item(whd, "whdload", false, "a ZIP with slaves is WHDLoad");
	expect(whd.slaves == std::vector<std::string> { "Game/Aga.slave", "Game/Game.Slave" },
		"every slave is a choice");
	expect_item(detect_file("disks.zip", make_zip({ { "d1.adf" }, { "d2.adf" }, { "readme.txt" } })),
		"floppy", false, "a ZIP of ADFs is a floppy");
	expect_item(detect_file("ipf.zip", make_zip({ { "d1.ipf" } }), false), "floppy", true,
		"IPF support also matters inside archives");
	expect_item(detect_file("mixed.zip", make_zip({ { "d1.adf" }, { "system.hdf" } })), "ambiguous", true,
		"mixed media is ambiguous");
	expect_item(detect_file("docs.zip", make_zip({ { "readme.txt" } })), "", false,
		"an archive without Amiga media is ignored");
	expect_item(detect_file("broken.zip", "PK not really"), "ambiguous", true,
		"an unreadable archive is kept with a reason");
	auto truncated = make_zip({ { "d1.adf" } });
	truncated.erase(0, 20);
	expect_item(detect_file("truncated.zip", truncated), "ambiguous", true, "a truncated ZIP is rejected");
}

static void test_7z()
{
	const auto whd = detect_file("whd.7z", make_7z({ "Game/Game.slave", "Game/data" }));
	expect_item(whd, "whdload", false, "a 7z with a slave is WHDLoad");
	expect(whd.slaves == std::vector<std::string> { "Game/Game.slave" }, "7z slaves are listed");
	expect_item(detect_file("disks.7z", make_7z({ "d1.adf" })), "floppy", false, "a 7z of ADFs is a floppy");
	expect_item(detect_file("broken.7z", "7z but not really an archive, just text"), "ambiguous", true,
		"an unreadable 7z is kept with a reason");
}

static void test_rp9()
{
	const auto valid = detect_file("game.rp9", make_zip({
		{ "rp9-manifest.xml", make_rp9("<floppy>disk.adf</floppy>"), true }, { "disk.adf" } }));
	expect_item(valid, "rp9", false, "a valid RP9 is recognised");
	expect(valid.title == "Packaged Game", "the manifest title is used");
	expect(valid.companions.empty(), "packaged media are not separate files");

	expect_item(detect_file("missing.rp9", make_zip({
		{ "rp9-manifest.xml", make_rp9("<floppy>disk.adf</floppy>") } })), "rp9", true,
		"missing packaged media is reported");
	expect_item(detect_file("invalid.rp9", make_zip({ { "rp9-manifest.xml", "<rp9>" } })), "rp9", true,
		"an invalid manifest is reported");
	expect_item(detect_file("garbage.rp9", "garbage"), "rp9", true, "an unreadable package is reported");
}

int main()
{
	root = fs::temp_directory_path() / ("library_detect_test-"
		+ std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	fs::create_directories(root);

	test_non_games_are_ignored();
	test_plain_media();
	test_extracted_install();
	test_chd();
	test_cue();
	test_zip();
	test_7z();
	test_rp9();

	std::error_code error;
	fs::remove_all(root, error);
	return failures == 0 ? 0 : 1;
}
