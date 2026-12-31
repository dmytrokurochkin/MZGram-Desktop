/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_ffmpeg.h"

#include "base/basic_types.h"
#include "mzgram/mzgram_player_rules.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
} // extern "C"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace MZGram::Player {
namespace {

constexpr auto kIoBufferSize = 32 * 1024;
constexpr auto kMaxEmbeddedCoverBytes = 10 * 1024 * 1024;

struct AvioFileContext {
	QFile file;
};

int ReadFilePacket(void *opaque, uint8_t *buf, int bufSize) {
	auto *ctx = static_cast<AvioFileContext*>(opaque);
	const auto read = ctx->file.read(
		reinterpret_cast<char*>(buf),
		qint64(bufSize));
	return (read > 0) ? int(read) : AVERROR_EOF;
}

int64_t SeekFilePacket(void *opaque, int64_t offset, int whence) {
	auto *ctx = static_cast<AvioFileContext*>(opaque);
	if (whence & AVSEEK_SIZE) {
		return ctx->file.size();
	}
	const auto base = [&]() -> int64_t {
		switch (whence & ~AVSEEK_FORCE) {
		case SEEK_SET: return offset;
		case SEEK_CUR: return ctx->file.pos() + offset;
		case SEEK_END: return ctx->file.size() + offset;
		}
		return -1;
	}();
	if (base < 0 || base > ctx->file.size()) {
		return -1;
	}
	return ctx->file.seek(base) ? base : -1;
}

struct FormatCloser {
	AVFormatContext *fmt = nullptr;
	AVIOContext *avio = nullptr;
	std::unique_ptr<AvioFileContext> io;

	~FormatCloser() {
		if (fmt) {
			avformat_close_input(&fmt);
		}
		if (avio) {
			av_freep(&avio->buffer);
			avio_context_free(&avio);
		}
	}
};

[[nodiscard]] bool OpenWithCustomAvio(
		const QString &path,
		FormatCloser &out) {
	out.io = std::make_unique<AvioFileContext>();
	out.io->file.setFileName(path);
	if (!out.io->file.open(QIODevice::ReadOnly) || out.io->file.size() <= 0) {
		return false;
	}
	auto *buffer = static_cast<uint8_t*>(av_malloc(kIoBufferSize));
	if (!buffer) {
		return false;
	}
	out.avio = avio_alloc_context(
		buffer,
		kIoBufferSize,
		0,
		out.io.get(),
		&ReadFilePacket,
		nullptr,
		&SeekFilePacket);
	if (!out.avio) {
		av_free(buffer);
		return false;
	}
	out.fmt = avformat_alloc_context();
	if (!out.fmt) {
		return false;
	}
	out.fmt->pb = out.avio;
	out.fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
	const auto utf8Name = QFileInfo(path).fileName().toUtf8();
	if (avformat_open_input(&out.fmt, utf8Name.constData(), nullptr, nullptr) < 0) {
		out.fmt = nullptr; // avformat_open_input frees fmt on failure.
		return false;
	}
	if (avformat_find_stream_info(out.fmt, nullptr) < 0) {
		return false;
	}
	return true;
}

[[nodiscard]] QString LookupTag(
		const AVDictionary *dict,
		const std::initializer_list<const char*> &keys) {
	if (!dict) {
		return QString();
	}
	for (const auto *key : keys) {
		if (const auto *e = av_dict_get(dict, key, nullptr, 0)) {
			const auto value = QString::fromUtf8(e->value).trimmed();
			if (!value.isEmpty()) {
				return value;
			}
		}
	}
	return QString();
}

[[nodiscard]] QString LookupLyrics(const AVDictionary *dict) {
	if (!dict) {
		return QString();
	}
	QString best;
	const AVDictionaryEntry *entry = nullptr;
	while ((entry = av_dict_get(dict, "", entry, AV_DICT_IGNORE_SUFFIX))) {
		const auto key = QString::fromUtf8(entry->key).toLower();
		if (!key.startsWith(u"lyrics"_q)
			&& !key.startsWith(u"unsyncedlyrics"_q)
			&& !key.startsWith(u"syncedlyrics"_q)) {
			continue;
		}
		const auto text = QString::fromUtf8(entry->value);
		if (!text.trimmed().isEmpty()) {
			if (best.isEmpty() || text.contains(u"["_q)) {
				best = text;
			}
		}
	}
	return best;
}

[[nodiscard]] int ParseTrackNumber(const QString &raw) {
	if (raw.isEmpty()) {
		return 0;
	}
	const auto slash = raw.indexOf('/');
	const auto part = (slash > 0) ? raw.left(slash) : raw;
	auto ok = false;
	const auto n = part.trimmed().toInt(&ok);
	return (ok && n > 0) ? n : 0;
}

} // namespace

const QStringList &SupportedAudioExtensions() {
	static const QStringList kList = {
		u"mp3"_q,
		u"m4a"_q,
		u"aac"_q,
		u"flac"_q,
		u"ogg"_q,
		u"opus"_q,
		u"wav"_q,
		u"webm"_q,
	};
	return kList;
}

bool IsSupportedAudioFile(const QString &path) {
	const auto ext = QFileInfo(path).suffix().toLower();
	return SupportedAudioExtensions().contains(ext);
}

AudioProbeResult ProbeAudioFile(
		const QString &path,
		bool readCoverAndLyrics) {
	AudioProbeResult result;
	FormatCloser handle;
	if (!OpenWithCustomAvio(path, handle)) {
		return result;
	}
	auto *fmt = handle.fmt;
	const auto streamIndex = av_find_best_stream(
		fmt,
		AVMEDIA_TYPE_AUDIO,
		-1,
		-1,
		nullptr,
		0);
	if (streamIndex < 0) {
		return result;
	}
	auto *stream = fmt->streams[streamIndex];
	result.ok = true;
	result.sampleRate = stream->codecpar->sample_rate;
	result.channels = stream->codecpar->ch_layout.nb_channels;
	if (stream->duration != AV_NOPTS_VALUE && stream->duration > 0) {
		result.durationMs = av_rescale_q(
			stream->duration,
			stream->time_base,
			AVRational{ 1, 1000 });
	} else if (fmt->duration != AV_NOPTS_VALUE && fmt->duration > 0) {
		result.durationMs = fmt->duration / (AV_TIME_BASE / 1000);
	}
	result.format = AudioFormat(QFileInfo(path).fileName(), QString());

	const auto readMeta = [&](const AVDictionary *dict) {
		if (!dict) {
			return;
		}
		if (result.title.isEmpty()) {
			result.title = LookupTag(dict, { "title", "TITLE" });
		}
		if (result.artist.isEmpty()) {
			result.artist = LookupTag(
				dict,
				{ "artist", "ARTIST", "album_artist", "ALBUMARTIST", "performer" });
		}
		if (result.album.isEmpty()) {
			result.album = LookupTag(dict, { "album", "ALBUM" });
		}
		if (result.genre.isEmpty()) {
			result.genre = LookupTag(dict, { "genre", "GENRE" });
		}
		if (result.trackNumber == 0) {
			result.trackNumber = ParseTrackNumber(
				LookupTag(dict, { "track", "TRACK", "tracknumber" }));
		}
		if (readCoverAndLyrics && result.lyrics.isEmpty()) {
			result.lyrics = LookupLyrics(dict);
		}
	};
	readMeta(fmt->metadata);
	readMeta(stream->metadata);

	if (readCoverAndLyrics) {
		for (unsigned i = 0; i < fmt->nb_streams; ++i) {
			const auto *s = fmt->streams[i];
			if ((s->disposition & AV_DISPOSITION_ATTACHED_PIC)
				&& s->attached_pic.data
				&& s->attached_pic.size > 0
				&& s->attached_pic.size <= kMaxEmbeddedCoverBytes) {
				result.coverBytes = QByteArray(
					reinterpret_cast<const char*>(s->attached_pic.data),
					s->attached_pic.size);
				break;
			}
		}
	}
	return result;
}

QString FindFolderCoverPath(const QString &audioFilePath) {
	const auto dir = QFileInfo(audioFilePath).dir();
	if (!dir.exists()) {
		return QString();
	}
	static const QStringList kNames = {
		u"cover.jpg"_q,
		u"cover.jpeg"_q,
		u"cover.png"_q,
		u"folder.jpg"_q,
		u"folder.jpeg"_q,
		u"folder.png"_q,
		u"front.jpg"_q,
		u"front.png"_q,
		u"album.jpg"_q,
		u"album.png"_q,
	};
	for (const auto &name : kNames) {
		const auto candidate = dir.filePath(name);
		if (QFileInfo::exists(candidate)) {
			return candidate;
		}
	}
	return QString();
}

AudioDecodeCheck VerifyAudioDecodeAndSeek(
		const QString &path,
		qint64 seekMs) {
	AudioDecodeCheck check;
	FormatCloser handle;
	if (!OpenWithCustomAvio(path, handle)) {
		return check;
	}
	auto *fmt = handle.fmt;
	const AVCodec *decoder = nullptr;
	const auto streamIndex = av_find_best_stream(
		fmt,
		AVMEDIA_TYPE_AUDIO,
		-1,
		-1,
		&decoder,
		0);
	if (streamIndex < 0 || !decoder) {
		return check;
	}
	auto *stream = fmt->streams[streamIndex];
	auto *codec = avcodec_alloc_context3(decoder);
	if (!codec) {
		return check;
	}
	struct CodecGuard {
		AVCodecContext *c = nullptr;
		AVPacket *pkt = nullptr;
		AVFrame *frame = nullptr;
		~CodecGuard() {
			if (frame) {
				av_frame_free(&frame);
			}
			if (pkt) {
				av_packet_free(&pkt);
			}
			if (c) {
				avcodec_free_context(&c);
			}
		}
	} g{ codec, av_packet_alloc(), av_frame_alloc() };

	if (avcodec_parameters_to_context(codec, stream->codecpar) < 0
		|| avcodec_open2(codec, decoder, nullptr) < 0
		|| !g.pkt
		|| !g.frame) {
		return check;
	}
	check.opened = true;
	if (stream->duration != AV_NOPTS_VALUE && stream->duration > 0) {
		check.durationMs = av_rescale_q(
			stream->duration,
			stream->time_base,
			AVRational{ 1, 1000 });
	} else if (fmt->duration != AV_NOPTS_VALUE && fmt->duration > 0) {
		check.durationMs = fmt->duration / (AV_TIME_BASE / 1000);
	}

	auto drainFrames = [&](int &frameCounter, qint64 &sampleCounter) {
		while (avcodec_receive_frame(codec, g.frame) == 0) {
			++frameCounter;
			sampleCounter += g.frame->nb_samples;
			av_frame_unref(g.frame);
		}
	};

	// Phase 1: Decode from beginning (at least a few frames).
	auto packetsRead = 0;
	while (packetsRead < 32) {
		const auto ret = av_read_frame(fmt, g.pkt);
		if (ret < 0) {
			break;
		}
		if (g.pkt->stream_index == streamIndex) {
			++packetsRead;
			if (avcodec_send_packet(codec, g.pkt) >= 0) {
				drainFrames(check.decodedFrames, check.decodedSamples);
			}
		}
		av_packet_unref(g.pkt);
	}

	// Phase 2: Seek to seekMs and decode to EOF.
	const auto targetTs = av_rescale_q(
		std::max<qint64>(0, seekMs),
		AVRational{ 1, 1000 },
		stream->time_base);
	if (av_seek_frame(fmt, streamIndex, targetTs, AVSEEK_FLAG_BACKWARD) >= 0) {
		check.seekSucceeded = true;
		avcodec_flush_buffers(codec);
		qint64 afterSamples = 0;
		while (true) {
			const auto ret = av_read_frame(fmt, g.pkt);
			if (ret == AVERROR_EOF) {
				check.reachedEof = true;
				break;
			} else if (ret < 0) {
				break;
			}
			if (g.pkt->stream_index == streamIndex) {
				if (avcodec_send_packet(codec, g.pkt) >= 0) {
					drainFrames(check.framesAfterSeek, afterSamples);
				}
			}
			av_packet_unref(g.pkt);
		}
		// Flush decoder at EOF.
		avcodec_send_packet(codec, nullptr);
		drainFrames(check.framesAfterSeek, afterSamples);
	}
	return check;
}

bool HasDecoderForFormat(const QString &extension) {
	const auto ext = extension.toLower();
	AVCodecID id = AV_CODEC_ID_NONE;
	if (ext == u"mp3"_q) {
		id = AV_CODEC_ID_MP3;
	} else if (ext == u"m4a"_q || ext == u"aac"_q) {
		id = AV_CODEC_ID_AAC;
	} else if (ext == u"flac"_q) {
		id = AV_CODEC_ID_FLAC;
	} else if (ext == u"ogg"_q) {
		id = AV_CODEC_ID_VORBIS;
	} else if (ext == u"opus"_q) {
		id = AV_CODEC_ID_OPUS;
	} else if (ext == u"wav"_q) {
		id = AV_CODEC_ID_PCM_S16LE;
	} else if (ext == u"webm"_q) {
		id = AV_CODEC_ID_OPUS;
	}
	return (id != AV_CODEC_ID_NONE) && (avcodec_find_decoder(id) != nullptr);
}

bool GenerateToneFile(
		const QString &path,
		const QString &extension,
		int durationMs) {
	const auto ext = extension.toLower();
	AVCodecID codecId = AV_CODEC_ID_NONE;
	const char *formatName = nullptr;
	int sampleRate = 48000;
	if (ext == u"wav"_q) {
		codecId = AV_CODEC_ID_PCM_S16LE;
		formatName = "wav";
		sampleRate = 44100;
	} else if (ext == u"flac"_q) {
		codecId = AV_CODEC_ID_FLAC;
		formatName = "flac";
		sampleRate = 44100;
	} else if (ext == u"mp3"_q) {
		codecId = AV_CODEC_ID_MP3;
		formatName = "mp3";
		sampleRate = 44100;
	} else if (ext == u"m4a"_q) {
		codecId = AV_CODEC_ID_AAC;
		formatName = "mp4";
		sampleRate = 44100;
	} else if (ext == u"aac"_q) {
		codecId = AV_CODEC_ID_AAC;
		formatName = "adts";
		sampleRate = 44100;
	} else if (ext == u"ogg"_q) {
		codecId = AV_CODEC_ID_OPUS;
		formatName = "ogg";
		sampleRate = 48000;
	} else if (ext == u"opus"_q) {
		codecId = AV_CODEC_ID_OPUS;
		formatName = "opus";
		sampleRate = 48000;
	} else if (ext == u"webm"_q) {
		codecId = AV_CODEC_ID_OPUS;
		formatName = "webm";
		sampleRate = 48000;
	} else {
		return false;
	}

	const auto *encoder = avcodec_find_encoder(codecId);
	if (!encoder) {
		return false;
	}
	AVFormatContext *fmt = nullptr;
	const auto utf8Path = path.toUtf8();
	if (avformat_alloc_output_context2(&fmt, nullptr, formatName, utf8Path.constData()) < 0
		|| !fmt) {
		return false;
	}
	struct MuxGuard {
		AVFormatContext *fmt = nullptr;
		AVCodecContext *codec = nullptr;
		SwrContext *swr = nullptr;
		AVFrame *srcFrame = nullptr;
		AVFrame *encFrame = nullptr;
		AVPacket *pkt = nullptr;
		bool opened = false;
		~MuxGuard() {
			if (pkt) av_packet_free(&pkt);
			if (encFrame) av_frame_free(&encFrame);
			if (srcFrame) av_frame_free(&srcFrame);
			if (swr) swr_free(&swr);
			if (codec) avcodec_free_context(&codec);
			if (fmt) {
				if (opened && !(fmt->oformat->flags & AVFMT_NOFILE)) {
					avio_closep(&fmt->pb);
				}
				avformat_free_context(fmt);
			}
		}
	} g{ fmt };

	auto *stream = avformat_new_stream(fmt, nullptr);
	if (!stream) {
		return false;
	}
	g.codec = avcodec_alloc_context3(encoder);
	if (!g.codec) {
		return false;
	}
	g.codec->sample_rate = sampleRate;
	av_channel_layout_default(&g.codec->ch_layout, 2);
	// Pick first supported sample format from encoder.
	g.codec->sample_fmt = encoder->sample_fmts
		? encoder->sample_fmts[0]
		: AV_SAMPLE_FMT_FLTP;
	g.codec->bit_rate = 128000;
	g.codec->time_base = AVRational{ 1, sampleRate };
	if (fmt->oformat->flags & AVFMT_GLOBALHEADER) {
		g.codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
	}
	if (avcodec_open2(g.codec, encoder, nullptr) < 0) {
		return false;
	}
	if (avcodec_parameters_from_context(stream->codecpar, g.codec) < 0) {
		return false;
	}
	stream->time_base = g.codec->time_base;

	if (!(fmt->oformat->flags & AVFMT_NOFILE)) {
		if (avio_open(&fmt->pb, utf8Path.constData(), AVIO_FLAG_WRITE) < 0) {
			return false;
		}
		g.opened = true;
	}
	av_dict_set(&fmt->metadata, "title", "Tone Test", 0);
	av_dict_set(&fmt->metadata, "artist", "MZGram QA", 0);
	av_dict_set(&fmt->metadata, "album", "Test Album", 0);

	if (avformat_write_header(fmt, nullptr) < 0) {
		return false;
	}

	const auto frameSize = (g.codec->frame_size > 0)
		? g.codec->frame_size
		: 960;
	const auto totalSamples = std::max(
		frameSize * 4,
		(sampleRate * std::max(durationMs, 200)) / 1000);

	AVChannelLayout srcLayout = {};
	av_channel_layout_default(&srcLayout, 2);
	if (swr_alloc_set_opts2(
		&g.swr,
		&g.codec->ch_layout,
		g.codec->sample_fmt,
		g.codec->sample_rate,
		&srcLayout,
		AV_SAMPLE_FMT_S16,
		sampleRate,
		0,
		nullptr) < 0 || swr_init(g.swr) < 0) {
		return false;
	}

	g.srcFrame = av_frame_alloc();
	g.encFrame = av_frame_alloc();
	g.pkt = av_packet_alloc();
	if (!g.srcFrame || !g.encFrame || !g.pkt) {
		return false;
	}

	g.srcFrame->nb_samples = frameSize;
	g.srcFrame->format = AV_SAMPLE_FMT_S16;
	g.srcFrame->sample_rate = sampleRate;
	av_channel_layout_default(&g.srcFrame->ch_layout, 2);
	if (av_frame_get_buffer(g.srcFrame, 0) < 0) {
		return false;
	}

	g.encFrame->nb_samples = frameSize;
	g.encFrame->format = g.codec->sample_fmt;
	g.encFrame->sample_rate = g.codec->sample_rate;
	av_channel_layout_copy(&g.encFrame->ch_layout, &g.codec->ch_layout);
	if (av_frame_get_buffer(g.encFrame, 0) < 0) {
		return false;
	}

	const auto writeEncoded = [&]() -> bool {
		while (true) {
			const auto ret = avcodec_receive_packet(g.codec, g.pkt);
			if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
				return true;
			} else if (ret < 0) {
				return false;
			}
			av_packet_rescale_ts(g.pkt, g.codec->time_base, stream->time_base);
			g.pkt->stream_index = stream->index;
			const auto wr = av_interleaved_write_frame(fmt, g.pkt);
			av_packet_unref(g.pkt);
			if (wr < 0) {
				return false;
			}
		}
	};

	qint64 pts = 0;
	constexpr auto kTwoPi = 2.0 * 3.14159265358979323846;
	while (pts < totalSamples) {
		if (av_frame_make_writable(g.srcFrame) < 0
			|| av_frame_make_writable(g.encFrame) < 0) {
			return false;
		}
		auto *pcm = reinterpret_cast<int16_t*>(g.srcFrame->data[0]);
		for (auto i = 0; i < frameSize; ++i) {
			const auto t = double(pts + i) / double(sampleRate);
			const auto val = int16_t(std::sin(kTwoPi * 440.0 * t) * 12000.0);
			pcm[i * 2] = val;
			pcm[i * 2 + 1] = val;
		}
		const auto outSamples = swr_convert(
			g.swr,
			g.encFrame->data,
			frameSize,
			const_cast<const uint8_t**>(g.srcFrame->data),
			frameSize);
		if (outSamples < 0) {
			return false;
		}
		g.encFrame->nb_samples = outSamples;
		g.encFrame->pts = pts;
		pts += outSamples;
		if (avcodec_send_frame(g.codec, g.encFrame) < 0 || !writeEncoded()) {
			return false;
		}
	}
	avcodec_send_frame(g.codec, nullptr);
	if (!writeEncoded()) {
		return false;
	}
	return av_write_trailer(fmt) >= 0;
}

} // namespace MZGram::Player
