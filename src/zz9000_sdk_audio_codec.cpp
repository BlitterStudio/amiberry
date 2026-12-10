/*
 * Host MP3, FLAC and Vorbis decoders for the ZZ9000 SDK stream service.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "sysconfig.h"
#include "zz9000_sdk_audio_codec.h"
#include "zz9000_sdk_internal.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <new>
#include <vector>
#if defined(AHI) && !defined(LIBRETRO) && defined(HAVE_MPG123) && defined(AMIBERRY_WITH_FFMPEG)
#define ZZ9000_CODEC_MPG123
#include <mpg123.h>
#endif
#ifdef AMIBERRY_WITH_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libswresample/swresample.h>
}
#endif

namespace zz9000_sdk {

struct AudioCodecDecoder::Impl {
	uint32_t codec;
	uint32_t output_format;
	uint32_t output_limit;
	uint32_t input_limit;
	uint32_t sample_rate = 0;
	uint32_t channels = 0;
	uint16_t status = ok;
	bool eof = false;
	bool flushed = false;
	bool blocked = false;
	bool draining = false;
	std::vector<uint8_t> input;
	std::vector<uint8_t> output;
	size_t output_pos = 0;
	size_t output_size() const { return output.size() - output_pos; }
	void compact_output()
	{
		// Small high-water passes can publish one frame at a time.
		if (output_pos && output_pos >= output_size()) {
			output.erase(output.begin(), output.begin() + output_pos);
			output_pos = 0;
		}
	}
	std::vector<uint8_t> packet;
	std::vector<uint8_t> parse_buffer;
	uint32_t metadata_remaining = 0;
	uint8_t metadata_type = 0;
	bool metadata_last = false;
	bool flac_marker_seen = false;
	bool flac_metadata_complete = false;
	uint32_t vorbis_serial = 0;
	bool vorbis_serial_set = false;
	uint32_t vorbis_sequence = 0;
	uint32_t vorbis_headers = 0;
	bool vorbis_eos = false;
	std::vector<std::vector<uint8_t>> vorbis_header_packets;
	uint64_t decoded_frames = 0;
	uint64_t bytes_consumed = 0; // PCM bytes handed to the guest ring
	uint64_t flac_total_samples = 0;
	uint64_t vorbis_granule = 0;
#ifdef AMIBERRY_WITH_FFMPEG
	AVCodecParserContext *parser = nullptr;
	AVCodecContext *context = nullptr;
	SwrContext *resampler = nullptr;
	AVFrame *frame = nullptr;
#endif
#ifdef ZZ9000_CODEC_MPG123
	mpg123_handle *mp3 = nullptr;
	size_t mp3_buffered = 0;
	size_t mp3_tag_remaining = 0;
	std::array<uint8_t, 10> mp3_prefix{};
	size_t mp3_prefix_size = 0;
#endif
};

AudioCodecDecoder::AudioCodecDecoder(uint32_t codec, uint32_t output_format,
	uint32_t output_limit, uint32_t input_limit) : impl_(std::make_unique<Impl>())
{
	impl_->codec = codec;
	impl_->output_format = output_format;
	impl_->output_limit = output_limit;
	impl_->input_limit = input_limit;
}

AudioCodecDecoder::~AudioCodecDecoder()
{
#ifdef ZZ9000_CODEC_MPG123
	if (impl_->mp3)
		mpg123_delete(impl_->mp3);
#endif
#ifdef AMIBERRY_WITH_FFMPEG
	if (impl_) {
		av_parser_close(impl_->parser);
		avcodec_free_context(&impl_->context);
		swr_free(&impl_->resampler);
		av_frame_free(&impl_->frame);
	}
#endif
}

#ifdef ZZ9000_CODEC_MPG123
namespace {

// The MinGW DLL does not export the legacy _64 aliases selected by
// _FILE_OFFSET_BITS=64. mpg123 1.32 added a fixed-width API.
#if MPG123_API_VERSION >= 48
constexpr auto mp3_decode_frame = mpg123_decode_frame64;
constexpr auto mp3_set_filesize = mpg123_set_filesize64;
constexpr auto mp3_framelength = mpg123_framelength64;
constexpr auto mp3_tellframe = mpg123_tellframe64;
#else
constexpr auto mp3_decode_frame = mpg123_decode_frame;
constexpr auto mp3_set_filesize = mpg123_set_filesize;
constexpr auto mp3_framelength = mpg123_framelength;
constexpr auto mp3_tellframe = mpg123_tellframe;
#endif

uint16_t mp3_error(mpg123_handle *decoder, int result)
{
	const int error = result == MPG123_ERR ? mpg123_errcode(decoder) : result;
	if (error == MPG123_BAD_OUTFORMAT)
		return unsupported;
	return error == MPG123_OUT_OF_MEM ? no_memory : io_error;
}

uint16_t open_mp3(AudioCodecDecoder::Impl &state)
{
	if (state.output_format != pcm_s16le)
		return unsupported;
	HostNearestRounding host_rounding;
	static const bool mpg123_ready = mpg123_init() == MPG123_OK;
	if (!mpg123_ready)
		return io_error;
	int error = MPG123_OK;
	state.mp3 = mpg123_new(nullptr, &error);
	if (!state.mp3)
		return mp3_error(nullptr, error);
	// Preserve the native rate, channel count and mpg123's default gapless
	// handling of Xing/Info data. ID3 metadata isn't needed for playback.
	bool configured = mpg123_format_none(state.mp3) == MPG123_OK &&
		mpg123_param(state.mp3, MPG123_RESYNC_LIMIT, -1, 0) == MPG123_OK &&
		mpg123_param(state.mp3, MPG123_ADD_FLAGS, MPG123_QUIET | MPG123_SKIP_ID3V2, 0) ==
			MPG123_OK;
	for (const long rate : {8000L, 11025L, 12000L, 16000L, 22050L, 24000L,
	                       32000L, 44100L, 48000L})
		configured = configured && mpg123_format(state.mp3, rate, MPG123_MONO | MPG123_STEREO,
			MPG123_ENC_SIGNED_16) == MPG123_OK;
	const int result = configured ? mpg123_open_feed(state.mp3) : MPG123_ERR;
	return result == MPG123_OK ? ok : mp3_error(state.mp3, result);
}

uint16_t feed_mp3(AudioCodecDecoder::Impl &state, const uint8_t *data, size_t length)
{
	// With a valid feeder, a nonempty bounded span can fail only when
	// mpg123 cannot allocate its next input block (no specific error code).
	if (mpg123_feed(state.mp3, data, length) != MPG123_OK)
		return no_memory;
	state.mp3_buffered += length;
	return ok;
}

uint16_t append_mp3(AudioCodecDecoder::Impl &state, const uint8_t *data, size_t length)
{
	while (!state.mp3 && length) {
		if (state.mp3_tag_remaining) {
			const size_t skip = std::min(state.mp3_tag_remaining, length);
			state.mp3_tag_remaining -= skip;
			data += skip;
			length -= skip;
			continue;
		}

		// In feed mode even MPG123_SKIP_ID3V2 waits for an entire tag.
		// Drop leading tags incrementally so cover art cannot fill the ring.
		auto &prefix = state.mp3_prefix;
		auto &used = state.mp3_prefix_size;
		const size_t target = used < 3 ? 3 : prefix.size();
		const size_t take = std::min(target - used, length);
		std::memcpy(prefix.data() + used, data, take);
		used += take;
		data += take;
		length -= take;
		if (used < target)
			return ok;
		if (used == 3) {
			if (std::memcmp(prefix.data(), "ID3", 3) == 0)
				continue;
			const uint16_t status = open_mp3(state);
			if (status != ok)
				return status;
			const uint16_t fed = feed_mp3(state, prefix.data(), used);
			used = 0;
			if (fed != ok)
				return fed;
			break;
		}
		if (prefix[3] == 0xff || prefix[4] == 0xff ||
		    ((prefix[6] | prefix[7] | prefix[8] | prefix[9]) & 0x80))
			return io_error;
		state.mp3_tag_remaining = (static_cast<size_t>(prefix[6]) << 21) |
			(static_cast<size_t>(prefix[7]) << 14) |
			(static_cast<size_t>(prefix[8]) << 7) | prefix[9];
		if (prefix[5] & 0x10)
			state.mp3_tag_remaining += 10;
		used = 0;
	}
	return length ? feed_mp3(state, data, length) : ok;
}

uint16_t process_mp3(AudioCodecDecoder::Impl &state)
{
	if (state.flushed)
		return ok;
	if (!state.mp3) {
		if (state.eof && (state.mp3_prefix_size || state.mp3_tag_remaining))
			return io_error;
		state.flushed = state.eof;
		return ok;
	}

	int result = MPG123_OK;
	bool retry_final_frame = state.eof;
	while (state.output_size() < state.output_limit) {
		unsigned char *pcm = nullptr;
		size_t bytes = 0;
		result = mp3_decode_frame(state.mp3, nullptr, &pcm, &bytes);
		if (result == MPG123_NEW_FORMAT) {
			long rate = 0;
			int channels = 0, encoding = 0;
			const int format = mpg123_getformat(state.mp3, &rate, &channels, &encoding);
			if (format != MPG123_OK)
				return mp3_error(state.mp3, format);
			if (rate < 8000 || rate > 48000 || (channels != 1 && channels != 2) ||
			    encoding != MPG123_ENC_SIGNED_16 ||
			    (state.sample_rate && (state.sample_rate != static_cast<uint32_t>(rate) ||
			     state.channels != static_cast<uint32_t>(channels))))
				return unsupported;
			state.sample_rate = static_cast<uint32_t>(rate);
			state.channels = static_cast<uint32_t>(channels);
			continue;
		}
		if (result == MPG123_NEED_MORE) {
			// A single complete frame can end before the parser has the
			// next header it wants for initial sync. Retry only after EOF,
			// so normal sync and free-format inference stay enabled.
			if (retry_final_frame && !state.sample_rate) {
				retry_final_frame = false;
				if (mpg123_param(state.mp3, MPG123_ADD_FLAGS, MPG123_NO_READAHEAD, 0) != MPG123_OK)
					return io_error;
				continue;
			}
			break;
		}
		if (result != MPG123_OK)
			return mp3_error(state.mp3, result);
		if (!bytes)
			continue; // A frame entirely trimmed by gapless playback.
		const uint16_t endian = 1;
		if (*reinterpret_cast<const unsigned char *>(&endian) == 0)
			for (size_t i = 0; i < bytes; i += 2)
				std::swap(pcm[i], pcm[i + 1]);
		// One MPEG audio frame at most above the staging limit.
		state.compact_output();
		state.output.insert(state.output.end(), pcm, pcm + bytes);
	}

	long buffered = 0;
	if (mpg123_getstate(state.mp3, MPG123_BUFFERFILL, &buffered, nullptr) != MPG123_OK)
		return io_error;
	state.mp3_buffered = static_cast<size_t>(buffered);
	if (result != MPG123_NEED_MORE)
		return ok; // Output backpressure, not the end of the bitstream.
	if (!state.eof)
		return state.mp3_buffered == state.input_limit ? io_error : ok;
	// Like RC1, discard undecodable padding and tags after complete audio.
	// With the file size unset, framelength is the Xing/Info frame count
	// when present. A shortfall is missing audio, not trailing metadata.
	if (!state.sample_rate)
		return io_error;
	mp3_set_filesize(state.mp3, 0);
	if (mp3_framelength(state.mp3) != mp3_tellframe(state.mp3))
		return io_error;
	state.flushed = true;
	return ok;
}

} // namespace
#endif

void AudioCodecDecoder::append(const uint8_t *data, size_t length)
{
	if (!length || impl_->status != ok)
		return;
#ifdef ZZ9000_CODEC_MPG123
	if (impl_->codec == 1) {
		if (length > impl_->input_limit - input_size()) {
			impl_->status = io_error;
			return;
		}
		impl_->status = append_mp3(*impl_, data, length);
		return;
	}
#endif
	// FLAC and Vorbis may retain a partial packet past the input ring.
	if (length > static_cast<size_t>(impl_->input_limit) + 65536 - impl_->input.size()) {
		impl_->status = io_error;
		return;
	}
	try {
		impl_->input.insert(impl_->input.end(), data, data + length);
	} catch (const std::bad_alloc &) {
		impl_->status = no_memory;
	}
}

#ifdef AMIBERRY_WITH_FFMPEG
namespace {

uint32_t le32(const uint8_t *data)
{
	return static_cast<uint32_t>(data[0]) | (static_cast<uint32_t>(data[1]) << 8) |
		(static_cast<uint32_t>(data[2]) << 16) | (static_cast<uint32_t>(data[3]) << 24);
}

// Ogg page CRC: CRC-32 polynomial 0x04c11db7, MSB first, initial value 0,
// computed with the page's own CRC field (bytes 22..25) taken as zero.
uint32_t ogg_page_crc(const uint8_t *page, size_t length)
{
	static const auto table = [] {
		std::array<uint32_t, 256> values{};
		for (uint32_t i = 0; i < 256; ++i) {
			uint32_t crc = i << 24;
			for (int bit = 0; bit < 8; ++bit)
				crc = (crc & 0x80000000u) ? (crc << 1) ^ 0x04c11db7u : crc << 1;
			values[i] = crc;
		}
		return values;
	}();
	uint32_t crc = 0;
	for (size_t i = 0; i < length; ++i) {
		const uint8_t byte = i >= 22 && i < 26 ? 0 : page[i];
		crc = (crc << 8) ^ table[((crc >> 24) ^ byte) & 0xff];
	}
	return crc;
}

uint16_t open_codec(AudioCodecDecoder::Impl &state, const uint8_t *extradata,
	size_t extradata_size)
{
	const AVCodecID id = state.codec == 2 ? AV_CODEC_ID_FLAC : AV_CODEC_ID_VORBIS;
	const AVCodec *codec = avcodec_find_decoder(id);
	if (!codec)
		return unsupported;
	state.context = avcodec_alloc_context3(codec);
	state.frame = av_frame_alloc();
	if (!state.context || !state.frame)
		return no_memory;
	state.context->sample_rate = static_cast<int>(state.sample_rate);
	av_channel_layout_default(&state.context->ch_layout, static_cast<int>(state.channels));
	state.context->extradata = static_cast<uint8_t *>(av_mallocz(extradata_size + AV_INPUT_BUFFER_PADDING_SIZE));
	if (!state.context->extradata)
		return no_memory;
	std::memcpy(state.context->extradata, extradata, extradata_size);
	state.context->extradata_size = static_cast<int>(extradata_size);
	if (avcodec_open2(state.context, codec, nullptr) < 0)
		return io_error;
	if (state.codec == 2) {
		state.parser = av_parser_init(id);
		if (!state.parser)
			return no_memory;
	}
	return ok;
}

uint16_t append_frame(AudioCodecDecoder::Impl &state)
{
	if (!state.frame->nb_samples)
		return ok;
	if (state.frame->sample_rate != static_cast<int>(state.sample_rate) ||
	    state.frame->ch_layout.nb_channels != static_cast<int>(state.channels))
		return unsupported;
	if (!state.resampler) {
		const AVSampleFormat destination_format = state.output_format == pcm_s32be ?
			AV_SAMPLE_FMT_S32 : AV_SAMPLE_FMT_S16;
		AVChannelLayout destination_layout{};
		av_channel_layout_default(&destination_layout, static_cast<int>(state.channels));
		if (swr_alloc_set_opts2(&state.resampler, &destination_layout, destination_format,
			state.sample_rate, &state.frame->ch_layout, state.context->sample_fmt,
			state.context->sample_rate, 0, nullptr) < 0) {
			av_channel_layout_uninit(&destination_layout);
			return io_error;
		}
		av_channel_layout_uninit(&destination_layout);
		if (swr_init(state.resampler) < 0)
			return io_error;
	}
	const int samples = swr_get_out_samples(state.resampler, state.frame->nb_samples);
	const int width = state.output_format == pcm_s32be ? 4 : 2;
	if (samples < 0 || static_cast<uint64_t>(samples) * state.channels * width >
		std::numeric_limits<size_t>::max())
		return io_error;
	std::vector<uint8_t> converted(static_cast<size_t>(samples) * state.channels * width);
	uint8_t *destination[] = {converted.data()};
	const int written = swr_convert(state.resampler, destination, samples,
		const_cast<const uint8_t **>(state.frame->extended_data), state.frame->nb_samples);
	if (written < 0)
		return io_error;
	converted.resize(static_cast<size_t>(written) * state.channels * width);
	if (state.output_format == pcm_s16be || state.output_format == pcm_s32be)
		for (size_t offset = 0; offset < converted.size(); offset += width)
			std::reverse(converted.begin() + static_cast<std::ptrdiff_t>(offset),
				converted.begin() + static_cast<std::ptrdiff_t>(offset + width));
	state.compact_output();
	state.output.insert(state.output.end(), converted.begin(), converted.end());
	state.decoded_frames += written;
	return ok;
}

uint16_t receive_frames(AudioCodecDecoder::Impl &state)
{
	for (;;) {
		const int result = avcodec_receive_frame(state.context, state.frame);
		if (result == AVERROR(EAGAIN) || result == AVERROR_EOF)
			return ok;
		if (result < 0)
			return io_error;
		const uint16_t status = append_frame(state);
		av_frame_unref(state.frame);
		if (status != ok)
			return status;
	}
}

// FFmpeg readers may overread a packet by AV_INPUT_BUFFER_PADDING_SIZE, so
// every packet is copied into padded, refcounted storage.
uint16_t send_packet(AudioCodecDecoder::Impl &state, const uint8_t *data, int size)
{
	if (!data)
		return avcodec_send_packet(state.context, nullptr) < 0 ? io_error :
			receive_frames(state);
	AVPacket *packet = av_packet_alloc();
	if (!packet || av_new_packet(packet, size) < 0) {
		av_packet_free(&packet);
		return no_memory;
	}
	std::memcpy(packet->data, data, static_cast<size_t>(size));
	const int result = avcodec_send_packet(state.context, packet);
	av_packet_free(&packet);
	if (result < 0)
		return io_error;
	return receive_frames(state);
}

uint16_t flac_header(AudioCodecDecoder::Impl &state, const uint8_t *data)
{
	const uint32_t rate = (static_cast<uint32_t>(data[10]) << 12) |
		(static_cast<uint32_t>(data[11]) << 4) | (data[12] >> 4);
	const uint32_t channels = ((data[12] >> 1) & 7) + 1;
	const uint32_t bits = ((static_cast<uint32_t>(data[12] & 1) << 4) |
		(data[13] >> 4)) + 1;
	if (rate < 8000 || rate > 192000 || channels < 1 || channels > 2 || bits > 24)
		return unsupported;
	if (state.output_format == pcm_s16be && bits > 16)
		return unsupported;
	state.sample_rate = rate;
	state.channels = channels;
	// 36-bit total sample count; 0 means unknown.
	state.flac_total_samples = (static_cast<uint64_t>(data[13] & 0x0f) << 32) |
		(static_cast<uint64_t>(data[14]) << 24) | (static_cast<uint32_t>(data[15]) << 16) |
		(static_cast<uint32_t>(data[16]) << 8) | data[17];
	return open_codec(state, data, 34);
}

uint16_t process_flac(AudioCodecDecoder::Impl &state)
{
	while (state.status == ok && state.output_size() < state.output_limit) {
		if (!state.flac_marker_seen) {
			if (state.input.size() < 4) {
				if (!state.input.empty() &&
				    std::memcmp(state.input.data(), "fLaC", state.input.size()) != 0)
					return io_error;
				break;
			}
			if (std::memcmp(state.input.data(), "fLaC", 4))
				return io_error;
			state.input.erase(state.input.begin(), state.input.begin() + 4);
			state.flac_marker_seen = true;
		}
		if (!state.flac_metadata_complete) {
			if (!state.metadata_remaining) {
				if (state.input.size() < 4)
					break;
				state.metadata_last = (state.input[0] & 0x80) != 0;
				state.metadata_type = state.input[0] & 0x7f;
				state.metadata_remaining = (static_cast<uint32_t>(state.input[1]) << 16) |
					(static_cast<uint32_t>(state.input[2]) << 8) | state.input[3];
				state.input.erase(state.input.begin(), state.input.begin() + 4);
			}
			if (state.metadata_type != 0) {
				const uint32_t skipped = std::min<uint32_t>(state.metadata_remaining,
					static_cast<uint32_t>(state.input.size()));
				state.input.erase(state.input.begin(), state.input.begin() + skipped);
				state.metadata_remaining -= skipped;
				if (state.metadata_remaining)
					break;
			} else {
				if (state.input.size() < state.metadata_remaining)
					break;
				if (state.metadata_remaining != 34 || state.context)
					return io_error;
				const uint16_t status = flac_header(state, state.input.data());
				if (status != ok)
					return status;
				state.input.erase(state.input.begin(),
					state.input.begin() + state.metadata_remaining);
			}
			const bool last = state.metadata_last;
			state.metadata_remaining = 0;
			if (!last)
				continue;
			if (!state.context)
				return io_error;
			state.flac_metadata_complete = true;
		}
		if (state.input.empty())
			break;
		// Parse 4 KiB at a time however much is queued. The parser may return
		// a packet that points into its input, and it also overreads: parse
		// from a padded copy that stays valid until the packet has been sent.
		const size_t chunk = std::min<size_t>(state.input.size(), 4096);
		state.parse_buffer.assign(state.input.begin(),
			state.input.begin() + static_cast<std::ptrdiff_t>(chunk));
		state.parse_buffer.resize(chunk + AV_INPUT_BUFFER_PADDING_SIZE, 0);
		uint8_t *packet = nullptr;
		int packet_size = 0;
		const int consumed = av_parser_parse2(state.parser, state.context, &packet, &packet_size,
			state.parse_buffer.data(), static_cast<int>(chunk), AV_NOPTS_VALUE,
			AV_NOPTS_VALUE, 0);
		if (consumed < 0)
			return io_error;
		if (consumed)
			state.input.erase(state.input.begin(), state.input.begin() + consumed);
		if (packet_size) {
			const uint16_t status = send_packet(state, packet, packet_size);
			if (status != ok)
				return status;
		}
		if (!consumed && !packet_size)
			break;
	}
	if (state.eof && !state.flushed && state.output_size() < state.output_limit) {
		if (!state.input.empty() || !state.context)
			return io_error;
		for (;;) {
			uint8_t *packet = nullptr;
			int packet_size = 0;
			if (av_parser_parse2(state.parser, state.context, &packet, &packet_size,
				nullptr, 0, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0) < 0)
				return io_error;
			if (!packet_size)
				break;
			const uint16_t status = send_packet(state, packet, packet_size);
			if (status != ok)
				return status;
		}
		const uint16_t status = send_packet(state, nullptr, 0);
		if (status != ok)
			return status;
		// Like the card, a stream ending short of the STREAMINFO sample
		// count is truncated, even when it stops on a frame boundary.
		if (state.flac_total_samples && state.decoded_frames != state.flac_total_samples)
			return io_error;
		state.flushed = true;
	}
	return ok;
}

bool xiph_length(std::vector<uint8_t> &destination, size_t length)
{
	while (length >= 255) { destination.push_back(255); length -= 255; }
	destination.push_back(static_cast<uint8_t>(length));
	return true;
}

uint16_t vorbis_header(AudioCodecDecoder::Impl &state, const std::vector<uint8_t> &packet)
{
	if (packet.size() < 30 || std::memcmp(packet.data(), "\x01vorbis", 7) ||
		le32(packet.data() + 7) != 0)
		return unsupported;
	const uint32_t channels = packet[11];
	const uint32_t rate = le32(packet.data() + 12);
	if (channels < 1 || channels > 2 || rate < 8000 || rate > 96000)
		return unsupported;
	state.channels = channels;
	state.sample_rate = rate;
	return ok;
}

uint16_t open_vorbis(AudioCodecDecoder::Impl &state)
{
	if (state.vorbis_header_packets.size() != 3)
		return io_error;
	std::vector<uint8_t> extradata;
	extradata.push_back(2);
	xiph_length(extradata, state.vorbis_header_packets[0].size());
	xiph_length(extradata, state.vorbis_header_packets[1].size());
	for (const auto &header : state.vorbis_header_packets)
		extradata.insert(extradata.end(), header.begin(), header.end());
	return open_codec(state, extradata.data(), extradata.size());
}

uint16_t process_vorbis_packet(AudioCodecDecoder::Impl &state, std::vector<uint8_t> &&packet)
{
	if (state.vorbis_headers < 3) {
		if (state.vorbis_headers == 0) {
			const uint16_t status = vorbis_header(state, packet);
			if (status != ok)
				return status;
		} else if (packet.size() < 7 ||
			packet[0] != (state.vorbis_headers == 1 ? 3 : 5) ||
			std::memcmp(packet.data() + 1, "vorbis", 6)) {
			return io_error;
		}
		state.vorbis_header_packets.emplace_back(std::move(packet));
		if (++state.vorbis_headers == 3)
			return open_vorbis(state);
		return ok;
	}
	return send_packet(state, packet.data(), static_cast<int>(packet.size()));
}

uint16_t process_vorbis(AudioCodecDecoder::Impl &state)
{
	const size_t frame_bytes = state.channels * (state.output_format == pcm_s32be ? 4 : 2);
	const size_t trim_tail = 4096 * (frame_bytes ? frame_bytes : 4);
	const size_t max_output = state.output_limit + trim_tail;
	while (state.status == ok && state.output_size() < max_output) {
		if (state.vorbis_eos) {
			// After EOS the firmware refuses another complete page and
			// discards anything else as trailing data.
			const size_t prefix = std::min<size_t>(state.input.size(), 4);
			if (!prefix)
				break;
			if (!std::memcmp(state.input.data(), "OggS", prefix)) {
				size_t page = 0;
				if (state.input.size() >= 27 && state.input.size() >= 27u + state.input[26]) {
					page = 27u + state.input[26];
					for (uint32_t i = 0; i < state.input[26]; ++i)
						page += state.input[27 + i];
				}
				if (page && state.input.size() >= page &&
				    ogg_page_crc(state.input.data(), page) == le32(state.input.data() + 22))
					return io_error;
				if (!state.eof)
					break;
			}
			state.input.clear();
			break;
		}
		if (state.input.size() < 4) {
			if (!state.input.empty() &&
			    std::memcmp(state.input.data(), "OggS", state.input.size()) != 0)
				return io_error;
			break;
		}
		if (std::memcmp(state.input.data(), "OggS", 4) != 0)
			return io_error;
		if (state.input.size() < 27)
			break;
		const uint8_t segments = state.input[26];
		if (state.input.size() < 27u + segments) {
			if (state.input.size() > 65307)
				return io_error;
			break;
		}
		uint32_t body = 0;
		for (uint32_t i = 0; i < segments; ++i)
			body += state.input[27 + i];
		if (state.input.size() < 27u + segments + body) {
			if (state.input.size() > 65307)
				return io_error;
			break;
		}
		// The checks the card's libogg page layer and next_page() apply: a
		// CRC mismatch is lost sync, and a lost, repeated or reordered page,
		// a second BOS, or a continuation flag that disagrees with the
		// packet in progress is a damaged stream.
		const size_t page_size = 27u + segments + body;
		if (ogg_page_crc(state.input.data(), page_size) != le32(state.input.data() + 22))
			return io_error;
		if (state.input[4] != 0)
			return io_error;
		const uint32_t serial = le32(state.input.data() + 14);
		const uint32_t sequence = le32(state.input.data() + 18);
		const uint8_t header_type = state.input[5];
		const bool bos = (header_type & 2) != 0;
		if (header_type & 4)
			state.vorbis_granule = static_cast<uint64_t>(le32(state.input.data() + 6)) |
				(static_cast<uint64_t>(le32(state.input.data() + 10)) << 32);
		if (!state.vorbis_serial_set) {
			if (!bos)
				return io_error;
			state.vorbis_serial = serial;
			state.vorbis_serial_set = true;
		} else if (serial != state.vorbis_serial) {
			// A chained or multiplexed stream is unsupported, as on the card.
			return bos ? unsupported : io_error;
		} else if (bos || sequence != state.vorbis_sequence + 1) {
			return io_error;
		}
		state.vorbis_sequence = sequence;
		if (((header_type & 1) != 0) != !state.packet.empty())
			return io_error;
		uint32_t body_offset = 27 + segments;
		for (uint32_t i = 0; i < segments; ++i) {
			const uint8_t length = state.input[27 + i];
			if (state.packet.size() + length > 64 * 1024)
				return unsupported;
			state.packet.insert(state.packet.end(), state.input.begin() + body_offset,
				state.input.begin() + body_offset + length);
			body_offset += length;
			if (length < 255) {
				const uint16_t status = process_vorbis_packet(state, std::move(state.packet));
				state.packet.clear();
				if (status != ok)
					return status;
			}
		}
		state.input.erase(state.input.begin(), state.input.begin() + 27 + segments + body);
		if (header_type & 4) {
			// A packet cut by EOS, or EOS before the audio, is truncation.
			if (!state.packet.empty() || state.vorbis_headers != 3)
				return io_error;
			state.vorbis_eos = true;
		}
	}
	// While PCM backpressure stops the loop, unparsed pages may still hold
	// the rest of the stream; judge EOF only once parsing could continue.
	if (state.eof && !state.flushed && state.output_size() < max_output) {
		// Like the card, the stream must end on its EOS page; EOF anywhere
		// else means the track was cut short.
		if (!state.vorbis_eos || !state.packet.empty() || state.vorbis_headers != 3)
			return io_error;
		const uint16_t status = send_packet(state, nullptr, 0);
		if (status != ok)
			return status;
		const size_t channels = state.channels ? state.channels : 2;
		const size_t final_frame_bytes = channels * (state.output_format == pcm_s32be ? 4 : 2);
		if (state.vorbis_granule && state.decoded_frames > state.vorbis_granule) {
			// Count published PCM in bytes: ring capacities and reads need
			// not be frame multiples, so a frame count would drift.
			const uint64_t granule_bytes = state.vorbis_granule * final_frame_bytes;
			const size_t keep_bytes = static_cast<size_t>(granule_bytes > state.bytes_consumed ?
				granule_bytes - state.bytes_consumed : 0);
			if (keep_bytes < state.output_size())
				state.output.resize(state.output_pos + keep_bytes);
		}
		state.flushed = true;
	}
	return ok;
}

// The decoder stops once its output reaches this size: the guest ring for
// FLAC, plus Vorbis's held-back tail for final granule trimming.
size_t output_cap(const AudioCodecDecoder::Impl &state)
{
	if (state.codec != 3)
		return state.output_limit;
	const size_t frame_bytes = state.channels * (state.output_format == pcm_s32be ? 4 : 2);
	return state.output_limit + 4096 * (frame_bytes ? frame_bytes : 4);
}
} // namespace
#endif

uint16_t AudioCodecDecoder::decode(bool eof)
{
	impl_->eof = impl_->eof || eof;
	if (impl_->status != ok)
		return impl_->status;
	try {
#ifdef ZZ9000_CODEC_MPG123
		if (impl_->codec == 1) {
			HostNearestRounding host_rounding;
			impl_->status = process_mp3(*impl_);
			impl_->blocked = impl_->output_size() >= impl_->output_limit;
			return impl_->status;
		}
#endif
#ifdef AMIBERRY_WITH_FFMPEG
		if (impl_->codec == 2 || impl_->codec == 3) {
			HostNearestRounding host_rounding;
			impl_->status = impl_->codec == 2 ? process_flac(*impl_) : process_vorbis(*impl_);
			// A partial frame or Ogg page needs the next feed; only
			// output backpressure leaves work that can proceed without it.
			impl_->blocked = impl_->output_size() >= output_cap(*impl_);
			return impl_->status;
		}
#endif
		impl_->status = unsupported;
	} catch (const std::bad_alloc &) {
		impl_->status = no_memory;
	}
	return impl_->status;
}

uint32_t AudioCodecDecoder::sample_rate() const { return impl_->sample_rate; }
uint32_t AudioCodecDecoder::channels() const { return impl_->channels; }
const uint8_t *AudioCodecDecoder::pcm_data() const
{
	return impl_->output.data() + impl_->output_pos;
}
size_t AudioCodecDecoder::pcm_size() const
{
	// Vorbis keeps its newest 4096 frames back until EOF so they can be cut
	// at the final granule. The card holds no decoded PCM back, so a
	// resumable drain publishes them: all of them before the EOS page (none
	// can belong to the last page), and up to the EOS granule after it.
	if (impl_->codec == 3 && !impl_->flushed) {
		const size_t frame_bytes = impl_->channels * (impl_->output_format == pcm_s32be ? 4 : 2);
		if (!impl_->draining) {
			const size_t trim_tail = 4096 * (frame_bytes ? frame_bytes : 4);
			return impl_->output_size() > trim_tail ? (impl_->output_size() - trim_tail) : 0;
		}
		if (impl_->vorbis_eos && impl_->vorbis_granule &&
		    impl_->decoded_frames > impl_->vorbis_granule) {
			const uint64_t granule_bytes = impl_->vorbis_granule * frame_bytes;
			return granule_bytes > impl_->bytes_consumed ?
				static_cast<size_t>(std::min<uint64_t>(impl_->output_size(),
					granule_bytes - impl_->bytes_consumed)) : 0;
		}
	}
	return impl_->output_size();
}
void AudioCodecDecoder::set_draining(bool draining) { impl_->draining = draining; }
bool AudioCodecDecoder::has_pending() const
{
	return pcm_size() != 0 || (impl_->blocked && !impl_->flushed);
}
bool AudioCodecDecoder::finished() const
{
	return impl_->flushed || impl_->status != ok;
}
size_t AudioCodecDecoder::input_size() const
{
#ifdef ZZ9000_CODEC_MPG123
	if (impl_->codec == 1)
		return impl_->mp3_buffered + impl_->mp3_prefix_size;
#endif
	return impl_->input.size();
}
void AudioCodecDecoder::consume_pcm(size_t length)
{
	impl_->output_pos += length;
	if (impl_->output_pos == impl_->output.size()) {
		impl_->output.clear();
		impl_->output_pos = 0;
	}
	impl_->bytes_consumed += length;
}

} // namespace zz9000_sdk
