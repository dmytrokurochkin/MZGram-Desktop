/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <cstdint>

namespace MZGram::Player {

// FFmpeg-backed audio probing, cover extraction, and format decode/seek
// verification. Links only against external_ffmpeg + QtCore so mzgram_tests
// can run real decode/seek/EOF tests across all supported audio formats.

[[nodiscard]] const QStringList &SupportedAudioExtensions();
[[nodiscard]] bool IsSupportedAudioFile(const QString &path);

struct AudioProbeResult {
	bool ok = false;
	qint64 durationMs = 0;
	int sampleRate = 0;
	int channels = 0;
	QString title;
	QString artist;
	QString album;
	QString genre;
	int trackNumber = 0;
	QString lyrics;
	QByteArray coverBytes;
	QString format;
};

[[nodiscard]] AudioProbeResult ProbeAudioFile(
	const QString &path,
	bool readCoverAndLyrics = true);

// Looks for cover.jpg/png, folder.jpg/png, front.jpg/png in the file's
// directory when the file itself has no embedded cover art.
[[nodiscard]] QString FindFolderCoverPath(const QString &audioFilePath);

struct AudioDecodeCheck {
	bool opened = false;
	qint64 durationMs = 0;
	int decodedFrames = 0;
	qint64 decodedSamples = 0;
	bool seekSucceeded = false;
	int framesAfterSeek = 0;
	bool reachedEof = false;
};

// Opens an audio file via custom AVIO (same path as Streaming::File),
// decodes frames, seeks to seekMs, decodes more frames, and reads to EOF.
[[nodiscard]] AudioDecodeCheck VerifyAudioDecodeAndSeek(
	const QString &path,
	qint64 seekMs);

// Checks whether our linked FFmpeg has a decoder for the given extension.
[[nodiscard]] bool HasDecoderForFormat(const QString &extension);

// Generates a real short sine-tone audio file in the given format using our
// linked FFmpeg muxer/encoder (for wav, flac, ogg, opus, webm, m4a, aac, mp3
// whenever the corresponding encoder is compiled into FFmpeg; returns false
// only if that encoder is absent).
[[nodiscard]] bool GenerateToneFile(
	const QString &path,
	const QString &extension,
	int durationMs = 600);

} // namespace MZGram::Player
