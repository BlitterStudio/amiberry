#include "library/detect.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <new>
#include <string_view>
#include <system_error>
#include <unordered_set>

#include <zlib.h>

#include "7z/7z.h"
#include "7z/7zInit.h"
#include "imgui/play_content_detection.h"
#include "rp9_manifest.h"

// Deliberately independent of zfile: its archive and handle tables are global and
// belong to the emulator thread.

namespace amiberry::library
{
namespace
{
namespace fs = std::filesystem;

constexpr std::uint64_t maximum_archive_entries = 100000;
constexpr std::size_t maximum_archive_names = 8 * 1024 * 1024;
constexpr std::size_t maximum_manifest_size = 4 * 1024 * 1024;
constexpr std::size_t maximum_cue_size = 256 * 1024;
constexpr std::size_t maximum_7z_allocation = 64 * 1024 * 1024;

constexpr const char* ipf_issue = "IPF support is not available";
constexpr const char* hardfile_issue = "Hardfiles must be attached explicitly";

void set_issue(Detection& detection, std::string issue)
{
	// The first problem found is the one worth showing.
	if (detection.issue.empty())
		detection.issue = std::move(issue);
}

std::string lowercase(std::string value)
{
	std::transform(value.begin(), value.end(), value.begin(), [](const unsigned char ch) {
		return static_cast<char>(std::tolower(ch));
	});
	return value;
}

std::string_view base_name(const std::string_view name)
{
	const auto separator = name.find_last_of("/\\");
	return separator == std::string_view::npos ? name : name.substr(separator + 1);
}

std::string extension_of(const std::string_view name)
{
	const auto base = base_name(name);
	const auto dot = base.find_last_of('.');
	return dot == std::string_view::npos ? std::string {} : lowercase(std::string(base.substr(dot)));
}

bool is_one_of(const std::string_view value, const std::initializer_list<std::string_view> options)
{
	return std::find(options.begin(), options.end(), value) != options.end();
}

void append_utf8(std::string& text, const std::uint32_t code)
{
	if (code < 0x80) {
		text += static_cast<char>(code);
		return;
	}
	const int extra = code < 0x800 ? 1 : code < 0x10000 ? 2 : 3;
	text += static_cast<char>((0xff << (7 - extra)) | (code >> (6 * extra)));
	for (int shift = 6 * (extra - 1); shift >= 0; shift -= 6)
		text += static_cast<char>(0x80 | ((code >> shift) & 0x3f));
}

// Names stored by Amiga-era tools are usually Latin-1, not UTF-8.
std::string as_utf8(std::string text)
{
	bool valid = true;
	for (std::size_t index = 0; valid && index < text.size();) {
		const auto lead = static_cast<unsigned char>(text[index++]);
		int extra = lead < 0x80 ? 0 : lead >= 0xc2 && lead <= 0xdf ? 1
			: (lead & 0xf0) == 0xe0 ? 2 : lead >= 0xf0 && lead <= 0xf4 ? 3 : -1;
		valid = extra >= 0 && index + extra <= text.size();
		for (; valid && extra > 0; --extra)
			valid = (static_cast<unsigned char>(text[index++]) & 0xc0) == 0x80;
	}
	if (valid)
		return text;

	std::string converted;
	for (const unsigned char ch : text)
		append_utf8(converted, ch);
	return converted;
}

std::uint16_t le16(const unsigned char* data)
{
	return static_cast<std::uint16_t>(data[0] | data[1] << 8);
}

std::uint32_t le32(const unsigned char* data)
{
	return le16(data) | static_cast<std::uint32_t>(le16(data + 2)) << 16;
}

std::uint64_t le64(const unsigned char* data)
{
	return le32(data) | static_cast<std::uint64_t>(le32(data + 4)) << 32;
}

std::uint32_t be32(const unsigned char* data)
{
	return static_cast<std::uint32_t>(data[0]) << 24 | static_cast<std::uint32_t>(data[1]) << 16
		| static_cast<std::uint32_t>(data[2]) << 8 | data[3];
}

std::uint64_t be64(const unsigned char* data)
{
	return static_cast<std::uint64_t>(be32(data)) << 32 | be32(data + 4);
}

bool read_at(std::ifstream& file, const std::uint64_t offset, void* data, const std::size_t size)
{
	file.clear();
	file.seekg(static_cast<std::streamoff>(offset));
	file.read(static_cast<char*>(data), static_cast<std::streamsize>(size));
	return file.good() && static_cast<std::size_t>(file.gcount()) == size;
}

struct ZipEntry
{
	std::string name;
	std::uint16_t flags = 0;
	std::uint16_t method = 0;
	std::uint32_t crc = 0;
	std::uint64_t compressed_size = 0;
	std::uint64_t size = 0;
	std::uint64_t offset = 0;
};

// Walks the ZIP central directory without reading any member data.
template<typename Visit>
bool visit_zip(std::ifstream& file, Visit&& visit)
{
	file.seekg(0, std::ios::end);
	const auto end = static_cast<std::int64_t>(file.tellg());
	if (!file || end < 22)
		return false;
	const auto file_size = static_cast<std::uint64_t>(end);

	std::vector<unsigned char> tail(static_cast<std::size_t>(std::min<std::uint64_t>(file_size, 22 + 0xffff)));
	if (!read_at(file, file_size - tail.size(), tail.data(), tail.size()))
		return false;
	std::size_t index = tail.size() - 22;
	while (le32(&tail[index]) != 0x06054b50 || index + 22 + le16(&tail[index + 20]) > tail.size()) {
		if (index == 0)
			return false;
		--index;
	}

	const auto end_record = file_size - tail.size() + index;
	std::uint64_t count = le16(&tail[index + 10]);
	std::uint64_t directory_size = le32(&tail[index + 12]);
	std::uint64_t directory_offset = le32(&tail[index + 16]);
	std::uint64_t directory_end = end_record;

	unsigned char locator[20];
	if ((count == 0xffff || directory_size == 0xffffffff || directory_offset == 0xffffffff)
		&& end_record >= sizeof locator && read_at(file, end_record - sizeof locator, locator, sizeof locator)
		&& le32(locator) == 0x07064b50) {
		unsigned char record[56];
		// The ZIP64 record normally precedes its locator, also when data was prepended to the archive.
		std::uint64_t position = end_record >= 76 ? end_record - 76 : 0;
		if (!read_at(file, position, record, sizeof record) || le32(record) != 0x06064b50) {
			position = le64(locator + 8);
			if (!read_at(file, position, record, sizeof record) || le32(record) != 0x06064b50)
				return false;
		}
		count = le64(record + 32);
		directory_size = le64(record + 40);
		directory_offset = le64(record + 48);
		directory_end = position;
	}

	if (count > maximum_archive_entries || directory_size > directory_end
		|| directory_offset > directory_end - directory_size)
		return false;
	auto position = directory_end - directory_size;
	const auto prefix = position - directory_offset;

	ZipEntry entry;
	std::vector<unsigned char> extra;
	std::size_t names_size = 0;
	for (std::uint64_t number = 0; number < count; ++number) {
		unsigned char header[46];
		if (!read_at(file, position, header, sizeof header) || le32(header) != 0x02014b50)
			return false;
		const auto name_size = le16(header + 28);
		const auto extra_size = le16(header + 30);
		const auto next = position + sizeof header + name_size + extra_size + le16(header + 32);
		names_size += name_size;
		if (next > directory_end || names_size > maximum_archive_names)
			return false;

		entry.flags = le16(header + 8);
		entry.method = le16(header + 10);
		entry.crc = le32(header + 16);
		entry.compressed_size = le32(header + 20);
		entry.size = le32(header + 24);
		entry.offset = le32(header + 42);
		entry.name.resize(name_size);
		if (name_size && !read_at(file, position + sizeof header, entry.name.data(), name_size))
			return false;

		if (entry.size == 0xffffffff || entry.compressed_size == 0xffffffff || entry.offset == 0xffffffff) {
			extra.resize(extra_size);
			if (extra_size && !read_at(file, position + sizeof header + name_size, extra.data(), extra_size))
				return false;
			for (std::size_t field = 0; field + 4 <= extra.size(); field += 4 + le16(&extra[field + 2])) {
				if (le16(&extra[field]) != 1)
					continue;
				auto value = field + 4;
				for (auto* target : { &entry.size, &entry.compressed_size, &entry.offset }) {
					if (*target == 0xffffffff && value + 8 <= extra.size()) {
						*target = le64(&extra[value]);
						value += 8;
					}
				}
				break;
			}
		}
		entry.offset += prefix;
		visit(entry);
		position = next;
	}
	return true;
}

// For small descriptors only: both sizes are limited before anything is allocated.
bool read_zip_entry(std::ifstream& file, const ZipEntry& entry, std::vector<char>& data,
	const std::size_t limit)
{
	if ((entry.flags & 1) || entry.size == 0 || entry.size > limit || entry.compressed_size > limit)
		return false;
	unsigned char header[30];
	if (!read_at(file, entry.offset, header, sizeof header) || le32(header) != 0x04034b50)
		return false;

	std::vector<char> compressed(static_cast<std::size_t>(entry.compressed_size));
	if (!read_at(file, entry.offset + sizeof header + le16(header + 26) + le16(header + 28),
		compressed.data(), compressed.size()))
		return false;

	if (entry.method == 0) {
		if (entry.compressed_size != entry.size)
			return false;
		data = std::move(compressed);
	} else if (entry.method == Z_DEFLATED) {
		data.resize(static_cast<std::size_t>(entry.size));
		z_stream stream {};
		if (inflateInit2(&stream, -MAX_WBITS) != Z_OK)
			return false;
		stream.next_in = reinterpret_cast<Bytef*>(compressed.data());
		stream.avail_in = static_cast<uInt>(compressed.size());
		stream.next_out = reinterpret_cast<Bytef*>(data.data());
		stream.avail_out = static_cast<uInt>(data.size());
		const bool complete = inflate(&stream, Z_FINISH) == Z_STREAM_END && stream.total_out == data.size();
		inflateEnd(&stream);
		if (!complete)
			return false;
	} else {
		return false;
	}
	return crc32(0, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())) == entry.crc;
}

struct ArchiveContent
{
	std::vector<std::string> slaves;
	std::size_t floppies = 0;
	std::size_t ipf_floppies = 0;
	bool other_media = false;
	bool nested_archive = false;
	bool encrypted = false;

	void add(std::string name)
	{
		std::replace(name.begin(), name.end(), '\\', '/');
		if (name.empty() || name.back() == '/' || name.rfind("__MACOSX/", 0) == 0
			|| base_name(name).rfind("._", 0) == 0)
			return;

		const auto extension = extension_of(name);
		if (extension == ".slave") {
			slaves.emplace_back(std::move(name));
			return;
		}
		if (is_one_of(extension, { ".zip", ".7z", ".lha", ".lzh", ".lzx", ".rp9" })) {
			nested_archive = true;
			return;
		}
		// Data files inside an archive often use these; they are not evidence of media.
		if (is_one_of(extension, { ".bin", ".gz", ".xz" }))
			return;
		switch (play_detect_content(name, false).type) {
			case PlayContentType::Floppy:
				++floppies;
				if (extension == ".ipf")
					++ipf_floppies;
				break;
			case PlayContentType::Cd:
			case PlayContentType::Hardfile:
			case PlayContentType::Ambiguous:
				other_media = true;
				break;
			default:
				break;
		}
	}
};

bool list_zip(const fs::path& path, ArchiveContent& content)
{
	std::ifstream file(path, std::ios::binary);
	return file && visit_zip(file, [&content](const ZipEntry& entry) {
		if (entry.flags & 1)
			content.encrypted = true;
		content.add(as_utf8(entry.name));
	});
}

struct SevenZipInput
{
	ISeekInStream stream; // Must stay first: the SDK passes its address back.
	std::ifstream file;
};

SRes seven_zip_read(void* context, void* buffer, std::size_t* size)
{
	auto& file = static_cast<SevenZipInput*>(context)->file;
	file.clear();
	file.read(static_cast<char*>(buffer), static_cast<std::streamsize>(*size));
	*size = static_cast<std::size_t>(file.gcount());
	return file.bad() ? SZ_ERROR_READ : SZ_OK;
}

SRes seven_zip_seek(void* context, Int64* position, const ESzSeek origin)
{
	auto& file = static_cast<SevenZipInput*>(context)->file;
	file.clear();
	file.seekg(static_cast<std::streamoff>(*position),
		origin == SZ_SEEK_SET ? std::ios::beg : origin == SZ_SEEK_CUR ? std::ios::cur : std::ios::end);
	*position = static_cast<Int64>(file.tellg());
	return file ? SZ_OK : SZ_ERROR_READ;
}

void* seven_zip_alloc(void*, const std::size_t size)
{
	return size == 0 || size > maximum_7z_allocation ? nullptr : std::malloc(size);
}

void seven_zip_free(void*, void* address)
{
	std::free(address);
}

// Reads the 7z header only; file payloads are never decompressed.
bool list_7z(const fs::path& path, ArchiveContent& content)
{
	ensure_7z_crc_initialized();

	SevenZipInput input { { seven_zip_read, seven_zip_seek }, std::ifstream(path, std::ios::binary) };
	if (!input.file)
		return false;
	CLookToRead look;
	LookToRead_CreateVTable(&look, False);
	look.realStream = &input.stream;
	LookToRead_Init(&look);

	ISzAlloc allocator { seven_zip_alloc, seven_zip_free };
	struct Database
	{
		ISzAlloc& allocator;
		CSzArEx value {};
		explicit Database(ISzAlloc& alloc) : allocator(alloc) { SzArEx_Init(&value); }
		~Database() { SzArEx_Free(&value, &allocator); }
	} database(allocator);

	auto& db = database.value;
	if (SzArEx_Open(&db, &look.s, &allocator, &allocator) != SZ_OK || db.NumFiles > maximum_archive_entries
		|| (db.NumFiles && !db.FileNameOffsets))
		return false;

	std::vector<UInt16> wide;
	std::string name;
	std::size_t names_size = 0;
	for (UInt32 index = 0; index < db.NumFiles; ++index) {
		if (SzArEx_IsDir(&db, index))
			continue;
		const auto length = SzArEx_GetFileNameUtf16(&db, index, nullptr);
		names_size += length * sizeof(UInt16);
		if (names_size > maximum_archive_names)
			return false;
		wide.resize(length);
		if (wide.empty())
			continue;
		SzArEx_GetFileNameUtf16(&db, index, wide.data());
		name.clear();
		for (std::size_t unit = 0; unit + 1 < wide.size(); ++unit) {
			std::uint32_t code = wide[unit];
			if (code >= 0xd800 && code < 0xe000) {
				if (code < 0xdc00 && (wide[unit + 1] & 0xfc00) == 0xdc00)
					code = 0x10000 + ((code - 0xd800) << 10) + (wide[++unit] - 0xdc00);
				else
					code = 0xfffd;
			}
			append_utf8(name, code);
		}
		content.add(name);
	}
	return true;
}

void inspect_archive(const fs::path& path, const std::string& extension, const bool ipf_available,
	Detection& detection)
{
	ArchiveContent content;
	if (!(extension == ".zip" ? list_zip(path, content) : list_7z(path, content))) {
		set_issue(detection, "Cannot read the archive");
		return;
	}

	if (!content.slaves.empty()) {
		detection.kind = "whdload";
		std::sort(content.slaves.begin(), content.slaves.end());
		detection.slaves = std::move(content.slaves);
	} else if (content.floppies && !content.other_media) {
		detection.kind = "floppy";
		if (!ipf_available && content.ipf_floppies == content.floppies)
			set_issue(detection, ipf_issue);
	} else if (content.floppies || content.other_media) {
		set_issue(detection, content.floppies ? "The archive contains several kinds of media"
			: "Extract the CD or hardfile images from the archive before use");
	} else if (content.nested_archive) {
		set_issue(detection, "The archive contains further archives");
	} else {
		detection.kind.clear();
		return;
	}
	if (content.encrypted)
		set_issue(detection, "The archive is password protected");
}

void inspect_rp9(const fs::path& path, const bool ipf_available, Detection& detection)
{
	std::ifstream file(path, std::ios::binary);
	std::unordered_set<std::string> members;
	ZipEntry manifest_entry;
	const bool readable = file && visit_zip(file, [&](const ZipEntry& entry) {
		auto name = lowercase(entry.name);
		std::replace(name.begin(), name.end(), '\\', '/');
		if (name == "rp9-manifest.xml")
			manifest_entry = entry;
		members.emplace(std::move(name));
	});
	if (!readable) {
		set_issue(detection, "Cannot read the RP9 package");
		return;
	}

	std::vector<char> xml;
	if (!read_zip_entry(file, manifest_entry, xml, maximum_manifest_size)) {
		set_issue(detection, "The RP9 manifest is missing or unreadable");
		return;
	}
	rp9::Manifest manifest;
	std::string error;
	if (!rp9::parse_manifest(xml.data(), xml.size(), manifest, error)) {
		set_issue(detection, error);
		return;
	}
	if (!manifest.title.empty())
		detection.title = manifest.title;

	for (const auto& media : manifest.media) {
		if (!ipf_available && extension_of(media.path) == ".ipf")
			set_issue(detection, ipf_issue);
		// Other roots refer to the player's shared or external folders.
		if (!media.deploy && !media.root.empty() && media.root != "embedded" && media.root != "deploy")
			continue;
		std::string normalized;
		if (!rp9::normalize_package_path(media.path, normalized)
			|| !members.count(lowercase(normalized)))
			set_issue(detection, "The RP9 package is missing media: " + media.path);
	}
}

// The name as spelled on disk, so that it matches what a directory scan reports
// on case-insensitive filesystems.
fs::path name_on_disk(const fs::path& directory, const fs::path& name)
{
	const auto wanted = lowercase(name.u8string());
	fs::path match = name;
	std::error_code error;
	for (fs::directory_iterator it(directory.empty() ? fs::path(".") : directory, error), last;
		!error && it != last; it.increment(error)) {
		const auto candidate = it->path().filename();
		if (candidate == name)
			return name;
		if (lowercase(candidate.u8string()) == wanted)
			match = candidate;
	}
	return match;
}

// Looks for a regular file below `directory` without following symlinks or junctions.
// Returns an empty path when there is none. `relative` must not leave the directory.
fs::path find_companion(const fs::path& directory, const fs::path& relative)
{
	std::error_code error;
	auto parent = directory;
	for (const auto& part : relative.parent_path()) {
		parent /= part;
		if (fs::symlink_status(parent, error).type() != fs::file_type::directory)
			return {};
	}
	const auto name = relative.filename();
	if (name.empty() || fs::symlink_status(parent / name, error).type() != fs::file_type::regular)
		return {};
	return (parent / name_on_disk(parent, name)).lexically_normal();
}

void add_cue_track(const fs::path& directory, std::string reference, Detection& detection)
{
	reference = as_utf8(std::move(reference));
	std::replace(reference.begin(), reference.end(), '\\', '/');
	const auto relative = fs::u8path(reference).lexically_normal();
	const bool inside = !reference.empty() && reference.front() != '/' && !relative.has_root_path()
		&& !(reference.size() > 1 && reference[1] == ':')
		&& !relative.empty() && *relative.begin() != "..";

	auto track = inside ? find_companion(directory, relative) : fs::path {};
	// Like the CD loader, fall back to a file of the same name next to the CUE sheet.
	if (track.empty())
		track = find_companion(directory, fs::u8path(std::string(base_name(reference))));

	if (!track.empty())
		detection.companions.emplace_back(track.u8string());
	else
		set_issue(detection, (inside ? "Missing CUE track file: " : "CUE track is outside its folder: ")
			+ reference);
}

void inspect_cue(const fs::path& path, Detection& detection)
{
	std::ifstream file(path, std::ios::binary);
	std::string text(maximum_cue_size + 1, '\0');
	file.read(text.data(), static_cast<std::streamsize>(text.size()));
	if (!file.is_open() || file.bad()) {
		set_issue(detection, "Cannot read the CUE sheet");
		return;
	}
	text.resize(static_cast<std::size_t>(file.gcount()));
	if (text.size() > maximum_cue_size) {
		set_issue(detection, "The CUE sheet is too large");
		return;
	}

	const auto directory = path.parent_path();
	bool has_file = false;
	bool has_track = false;
	std::size_t start = text.rfind("\xef\xbb\xbf", 0) == 0 ? 3 : 0;
	while (start < text.size()) {
		auto end = text.find_first_of("\r\n", start);
		if (end == std::string::npos)
			end = text.size();
		std::string_view line(text.data() + start, end - start);
		start = end + 1;

		const auto skip_space = [&line] {
			line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
		};
		skip_space();
		const auto keyword = lowercase(std::string(line.substr(0, line.find_first_of(" \t"))));
		if (keyword == "track") {
			has_track = true;
		} else if (keyword == "file") {
			line.remove_prefix(keyword.size());
			skip_space();
			const bool quoted = !line.empty() && line.front() == '"';
			if (quoted)
				line.remove_prefix(1);
			const auto name = line.substr(0, quoted ? line.find('"') : line.find_first_of(" \t"));
			if (!name.empty()) {
				has_file = true;
				add_cue_track(directory, std::string(name), detection);
			}
		}
	}
	if (!has_file || !has_track)
		set_issue(detection, "The CUE sheet is incomplete");
}

// CCD and MDS descriptors use image files with the same base name.
void add_image_companions(const fs::path& path, const std::string& extension, Detection& detection)
{
	const bool clone_cd = extension == ".ccd";
	auto name = path.filename();
	const auto image = find_companion(path.parent_path(), name.replace_extension(clone_cd ? ".img" : ".mdf"));
	if (image.empty())
		set_issue(detection, "The CD image data file is missing");
	else
		detection.companions.emplace_back(image.u8string());
	if (clone_cd) {
		const auto subchannels = find_companion(path.parent_path(), name.replace_extension(".sub"));
		if (!subchannels.empty())
			detection.companions.emplace_back(subchannels.u8string());
	}
}

// CHD stores what kind of drive it images in its metadata list.
void inspect_chd(const fs::path& path, Detection& detection)
{
	std::ifstream file(path, std::ios::binary);
	unsigned char header[56];
	if (!file || !read_at(file, 0, header, sizeof header) || std::memcmp(header, "MComprHD", 8) != 0) {
		set_issue(detection, "Not a readable CHD image");
		return;
	}
	const auto version = be32(header + 12);
	auto offset = version == 5 ? be64(header + 48) : version == 3 || version == 4 ? be64(header + 36) : 0;

	for (int entry = 0; offset && entry < 256; ++entry) {
		unsigned char metadata[16];
		if (!read_at(file, offset, metadata, sizeof metadata))
			break;
		const std::string_view tag(reinterpret_cast<const char*>(metadata), 4);
		if (is_one_of(tag, { "CHCD", "CHTR", "CHT2", "CHGT", "CHGD" })) {
			detection.kind = "cd";
			return;
		}
		if (tag == "GDDD") {
			detection.kind = "hardfile";
			set_issue(detection, hardfile_issue);
			return;
		}
		offset = be64(metadata + 8);
	}
	set_issue(detection, "Choose whether this CHD is a CD or a hardfile");
}

const char* library_kind(const PlayContentType type)
{
	switch (type) {
		case PlayContentType::Configuration:
			return "configuration";
		case PlayContentType::Rp9:
			return "rp9";
		case PlayContentType::WhdLoad:
			return "whdload";
		case PlayContentType::Floppy:
			return "floppy";
		case PlayContentType::Cd:
			return "cd";
		case PlayContentType::Hardfile:
			return "hardfile";
		case PlayContentType::Ambiguous:
			return "ambiguous";
		case PlayContentType::Savestate:
		case PlayContentType::Unknown:
			break;
	}
	return "";
}

void classify(const fs::path& path, const bool ipf_available, Detection& detection)
{
	const auto name = path.filename().u8string();
	std::error_code error;
	const auto status = fs::status(path, error);
	// Directories are the scanner's business; ._ files are macOS metadata.
	if (status.type() == fs::file_type::directory || name.rfind("._", 0) == 0)
		return;

	auto extension = extension_of(name);
	auto stem = path.stem();
	if (extension == ".slave") {
		detection.kind = "whdload";
		detection.slaves.emplace_back(path.u8string());
		const auto folder = path.parent_path().filename();
		if (!folder.empty())
			stem = folder;
	} else if (extension == ".gz" || extension == ".xz") {
		// Only a compressed disk or hardfile image is of interest, not e.g. a .tar.gz.
		const auto inner = extension_of(stem.u8string());
		const auto type = inner.empty() ? PlayContentType::Floppy
			: play_detect_content(stem.u8string(), false).type;
		if (type != PlayContentType::Floppy && type != PlayContentType::Hardfile)
			return;
		detection.kind = library_kind(type);
		extension = inner;
		stem = stem.stem();
	} else {
		detection.kind = library_kind(play_detect_content(name, false).type);
	}
	if (detection.kind.empty())
		return;
	detection.title = stem.u8string();

	// Opening anything but a regular file could block the scanner.
	if (status.type() != fs::file_type::regular) {
		set_issue(detection, "The file is not accessible");
		return;
	}

	if (extension == ".rp9") {
		inspect_rp9(path, ipf_available, detection);
	} else if (extension == ".zip" || extension == ".7z") {
		inspect_archive(path, extension, ipf_available, detection);
	} else if (extension == ".cue") {
		inspect_cue(path, detection);
	} else if (extension == ".ccd" || extension == ".mds") {
		add_image_companions(path, extension, detection);
	} else if (extension == ".chd") {
		inspect_chd(path, detection);
	} else if (extension == ".bin") {
		detection.kind = "ambiguous";
		set_issue(detection, "BIN file without a CUE sheet");
	} else if (extension == ".img") {
		set_issue(detection, "Choose whether this image is a floppy or a hardfile");
	} else if (extension == ".ipf" && !ipf_available) {
		set_issue(detection, ipf_issue);
	} else if (detection.kind == "hardfile") {
		set_issue(detection, hardfile_issue);
	}
}
}

Detection detect(const std::filesystem::path& path, const bool ipf_available)
{
	Detection detection;
	// Keep what is known about the item; one bad file must not stop a scan.
	try {
		classify(path, ipf_available, detection);
	} catch (const std::system_error&) {
		// Includes filesystem errors and names that cannot be converted to UTF-8.
		set_issue(detection, "The file could not be inspected");
	} catch (const std::bad_alloc&) {
		set_issue(detection, "Not enough memory to inspect the file");
	}
	if (detection.kind.empty())
		return {};
	return detection;
}
}
