/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>

#include <map>
#include <optional>
#include <vector>

namespace MZGram::Player {

struct AudioTagData {
	QString title;
	QString artist;
	QString album;
	QByteArray coverBytes;
};

struct DownloadedRecord {
	QString videoId;
	QString filePath;
	QString title;
	QString artist;
	QString album;
	int durationSec = 0;
	qint64 addedAtMs = 0;
};

// Pure byte-level MP4/M4A (ISO-BMFF ilst + stco/co64 shift) and MP3 (ID3v2.3)
// metadata & cover-art injectors. Audio payload is preserved verbatim without
// re-encoding.
[[nodiscard]] QByteArray InjectMp4Tags(
	const QByteArray &data,
	const AudioTagData &tags);
[[nodiscard]] QByteArray InjectMp3Tags(
	const QByteArray &data,
	const AudioTagData &tags);

// Atomically writes tags/cover into an existing .m4a/.mp4 or .mp3 file on disk
// using a temp file + exact size verification + atomic replace.
[[nodiscard]] bool WriteAudioTagsToFile(
	const QString &filePath,
	const AudioTagData &tags);

// Safe Windows/cross-platform filename construction ("Artist - Title").
// Strips forbidden characters (<>:"/\|?* and control chars), trims trailing
// dots/spaces, and avoids Windows reserved device names (CON, PRN, AUX, NUL,
// COM1..9, LPT1..9).
[[nodiscard]] QString SanitizeDownloadBaseName(
	const QString &artist,
	const QString &title);

// Computes a collision-free target file path inside `folder` for `videoId`
// with extension `ext` ("m4a" or "webm"). Two different videoIds with the same
// artist/title never overwrite each other ("Artist - Title (2).m4a", ...).
[[nodiscard]] QString BuildUniqueDownloadPath(
	const QString &folder,
	const QString &artist,
	const QString &title,
	const QString &ext,
	const QString &videoId,
	const std::map<QString, DownloadedRecord> &knownByVideoId);

// Verifies the downloaded .part file (non-empty, matches expectedBytes when >0),
// injects metadata/cover if format supports it, and atomically moves it into
// finalPath. Always deletes partPath on any failure so no corrupt files remain.
[[nodiscard]] bool FinalizeAtomicDownload(
	const QString &partPath,
	const QString &finalPath,
	qint64 expectedBytes,
	const AudioTagData &tags,
	QString *errorOut = nullptr);

// Persistent videoId -> local file registry so tracks are recognized by videoId
// rather than filename and same-named tracks never collide.
class DownloadsRegistry final {
public:
	void registerRecord(const DownloadedRecord &record);
	bool unregisterVideoId(const QString &videoId);
	bool unregisterFilePath(const QString &filePath);

	// Returns non-empty file path only if registered and (when checkDisk is
	// true) the file still exists and has size > 0.
	[[nodiscard]] QString findPath(
		const QString &videoId,
		bool checkDisk = true) const;
	[[nodiscard]] QString findVideoIdByPath(const QString &filePath) const;
	[[nodiscard]] std::optional<DownloadedRecord> findRecord(
		const QString &videoId) const;
	[[nodiscard]] const std::map<QString, DownloadedRecord> &records() const {
		return _byVideoId;
	}

	[[nodiscard]] QByteArray serialize() const;
	void parse(const QByteArray &json);
	void clear();

private:
	std::map<QString, DownloadedRecord> _byVideoId;

};

} // namespace MZGram::Player
