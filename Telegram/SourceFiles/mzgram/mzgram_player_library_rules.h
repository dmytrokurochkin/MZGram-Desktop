/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "mzgram/mzgram_player_queue_rules.h"

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <optional>
#include <vector>

namespace MZGram::Player {

// Pure local music library sorting, grouping, filtering, path formatting,
// index persistence, and hybrid playlists (Local + Telegram + YouTube).
// Zero app/UI dependencies so mzgram_tests verifies all rules directly.

enum class LibrarySort {
	Title = 0,
	Artist = 1,
	Album = 2,
	Newest = 3,
	Duration = 4,
};

struct LocalTrack {
	QString id; // MakeLocalTrackId(path)
	QString path;
	QString title;
	QString artist;
	QString album;
	QString genre;
	QString folderPath;
	QString folderName;
	QString format;
	QString coverPath; // Sidecar folder cover if present.
	qint64 durationMs = 0;
	qint64 fileSize = 0;
	qint64 mtimeSec = 0;
	qint64 addedSec = 0;
	int trackNumber = 0;
	bool hasEmbeddedCover = false;

	[[nodiscard]] QString displayTitle() const;
	[[nodiscard]] QString displayArtist() const;
	[[nodiscard]] QueueTrack toQueueTrack() const;
};

struct MusicGroup {
	QString key;
	QString title;
	QString subtitle;
	QString coverTrackId;
	QString coverUrl;
	std::vector<LocalTrack> tracks;
	qint64 totalDurationMs = 0;
};

struct Playlist {
	QString id;
	QString name;
	std::vector<QString> trackIds; // QueueTrack::id (local:, yt:, tg:).
};

[[nodiscard]] std::vector<LocalTrack> SelectLibraryTracks(
	const std::vector<LocalTrack> &all,
	LibrarySort sort,
	const QString &query = QString());

[[nodiscard]] std::vector<MusicGroup> GroupAlbums(
	const std::vector<LocalTrack> &all,
	const QString &query = QString());

[[nodiscard]] std::vector<MusicGroup> GroupArtists(
	const std::vector<LocalTrack> &all,
	const QString &query = QString());

[[nodiscard]] std::vector<MusicGroup> GroupFolders(
	const std::vector<LocalTrack> &all,
	const QString &homeDir,
	const QString &musicDir,
	const QString &query = QString());

[[nodiscard]] QString ShortenFolderPath(
	const QString &folderPath,
	const QString &homeDir,
	const QString &musicDir);

[[nodiscard]] QString FormatTrackTime(qint64 seconds);

// Index serialization (folders + cached tracks keyed by path/size/mtime).
struct LibraryIndexSnapshot {
	QString downloadsFolder;
	QStringList userFolders;
	LibrarySort sort = LibrarySort::Title;
	std::vector<LocalTrack> tracks;
};

[[nodiscard]] QByteArray SerializeLibraryIndex(
	const LibraryIndexSnapshot &snapshot);
[[nodiscard]] std::optional<LibraryIndexSnapshot> DeserializeLibraryIndex(
	const QByteArray &json);

// Hybrid playlists + Favorites store (pure, testable).
class PlaylistsStore final {
public:
	static constexpr auto kMaxNameLength = 64;

	[[nodiscard]] const std::vector<QString> &favorites() const {
		return _favorites;
	}
	[[nodiscard]] bool isFavorite(const QString &trackId) const;
	bool toggleFavorite(const QueueTrack &track);

	[[nodiscard]] const std::vector<Playlist> &playlists() const {
		return _playlists;
	}
	[[nodiscard]] const Playlist *find(const QString &playlistId) const;
	[[nodiscard]] bool nameUsed(
		const QString &name,
		const QString &excludeId = QString()) const;

	// Returns new playlist id or empty if invalid/duplicate.
	QString create(const QString &name);
	bool rename(const QString &playlistId, const QString &newName);
	bool remove(const QString &playlistId);

	bool addTrack(const QString &playlistId, const QueueTrack &track);
	bool removeTrack(const QString &playlistId, const QString &trackId);
	bool moveTrack(const QString &playlistId, int fromIndex, int toIndex);

	void rememberTrack(const QueueTrack &track);
	[[nodiscard]] std::vector<QueueTrack> resolve(
		const std::vector<QString> &trackIds,
		const std::vector<LocalTrack> &localTracks,
		const QString &query = QString()) const;

	[[nodiscard]] QByteArray serialize() const;
	bool deserialize(const QByteArray &json);

private:
	[[nodiscard]] Playlist *findMutable(const QString &playlistId);

	std::vector<QString> _favorites;
	std::vector<Playlist> _playlists;
	std::vector<QueueTrack> _rememberedTracks;
	int _nextId = 1;

};

} // namespace MZGram::Player
