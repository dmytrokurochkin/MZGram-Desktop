/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/flat_map.h"
#include "base/timer.h"
#include "base/weak_ptr.h"
#include "mzgram/mzgram_player_library_rules.h"

#include <QtCore/QFileSystemWatcher>
#include <QtCore/QStringList>
#include <QtGui/QImage>

#include <memory>
#include <vector>

namespace MZGram::Player {

// Background local music scanner, persistent index cache, filesystem watcher,
// hybrid playlists/favorites manager, and async local cover cache.
class Library final : public base::has_weak_ptr {
public:
	[[nodiscard]] static Library &Instance();
	static void Shutdown();

	Library();
	~Library();

	// Downloads folder (always included in the library; customizable).
	[[nodiscard]] static QString DefaultDownloadsFolder();
	[[nodiscard]] QString downloadsFolder() const;
	void setDownloadsFolder(const QString &path);

	// User-added folders (excluding the always-present downloads folder).
	[[nodiscard]] const QStringList &userFolders() const {
		return _userFolders;
	}
	[[nodiscard]] QStringList allFolders() const;
	bool addFolder(const QString &path);
	bool removeFolder(const QString &path);

	// Scanning & cached tracks.
	void ensureLoaded();
	void rescan();
	[[nodiscard]] bool scanning() const {
		return _scanning;
	}
	[[nodiscard]] const std::vector<LocalTrack> &tracks() const {
		return _tracks;
	}
	[[nodiscard]] const LocalTrack *findById(const QString &id) const;
	[[nodiscard]] const LocalTrack *findByPath(const QString &path) const;

	// Sort preference.
	[[nodiscard]] LibrarySort sort() const {
		return _sort;
	}
	void setSort(LibrarySort sort);

	// Demo data injection for automated UI scenes (never writes to disk).
	void setDemoData(
		std::vector<LocalTrack> tracks,
		PlaylistsStore playlists);
	void setDemoCover(const QString &trackId, QImage image);
	void clearDemoData();

	// Hybrid playlists & favorites.
	[[nodiscard]] const PlaylistsStore &playlists() const {
		return _playlists;
	}
	[[nodiscard]] bool isFavorite(const QString &trackId) const {
		return _playlists.isFavorite(trackId);
	}
	bool toggleFavorite(const QueueTrack &track);
	QString createPlaylist(const QString &name);
	bool renamePlaylist(const QString &playlistId, const QString &newName);
	bool removePlaylist(const QString &playlistId);
	bool addTrackToPlaylist(
		const QString &playlistId,
		const QueueTrack &track);
	bool removeTrackFromPlaylist(
		const QString &playlistId,
		const QString &trackId);
	bool moveTrackInPlaylist(
		const QString &playlistId,
		int fromIndex,
		int toIndex);

	// Async cover thumbnail cache for local tracks (embedded tag or folder).
	[[nodiscard]] QImage coverFor(const QString &trackId);

	[[nodiscard]] rpl::producer<> libraryChanges() const {
		return _libraryChanges.events();
	}
	[[nodiscard]] rpl::producer<> playlistsChanges() const {
		return _playlistsChanges.events();
	}
	[[nodiscard]] rpl::producer<QString> coverLoaded() const {
		return _coverLoaded.events();
	}

private:
	void ensureConfigLoaded() const;
	void loadFromDisk();
	void saveIndexNow();
	void savePlaylistsNow();
	void refreshWatcher();
	void requestCoverAsync(const LocalTrack &track);

	[[nodiscard]] QString indexFilePath() const;
	[[nodiscard]] QString playlistsFilePath() const;

	mutable bool _configLoaded = false;
	bool _loaded = false;
	bool _scanning = false;
	bool _demoMode = false;
	int _scanToken = 0;

	QString _downloadsFolder;
	QStringList _userFolders;
	LibrarySort _sort = LibrarySort::Title;
	std::vector<LocalTrack> _tracks;
	PlaylistsStore _playlists;

	std::unique_ptr<QFileSystemWatcher> _watcher;
	base::Timer _rescanTimer;

	base::flat_map<QString, QImage> _coverCache;
	base::flat_set<QString> _coverPending;
	base::flat_set<QString> _coverMissing;

	rpl::event_stream<> _libraryChanges;
	rpl::event_stream<> _playlistsChanges;
	rpl::event_stream<QString> _coverLoaded;

};

} // namespace MZGram::Player
