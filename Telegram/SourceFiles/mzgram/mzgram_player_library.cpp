/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_library.h"

#include "mzgram/mzgram_player_ffmpeg.h"
#include "ui/image/image_prepare.h"

#include <crl/crl_async.h>
#include <crl/crl_on_main.h>

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>

#include <map>

namespace MZGram::Player {
namespace {

constexpr auto kWatcherDebounceMs = crl::time(800);
constexpr auto kSmallCoverSize = 144;
constexpr auto kMaxCachedCovers = 300;
constexpr auto kMaxWatchDirs = 64;

std::unique_ptr<Library> SingleLibrary;

[[nodiscard]] QString NormalizeFolder(const QString &path) {
	return QDir::cleanPath(QDir::fromNativeSeparators(path.trimmed()));
}

[[nodiscard]] bool SameFolder(const QString &a, const QString &b) {
#ifdef Q_OS_WIN
	return NormalizeFolder(a).compare(
		NormalizeFolder(b),
		Qt::CaseInsensitive) == 0;
#else
	return NormalizeFolder(a) == NormalizeFolder(b);
#endif
}

[[nodiscard]] QImage ScaleSquareThumb(const QByteArray &bytes) {
	if (bytes.isEmpty()) {
		return QImage();
	}
	auto img = Images::Read({ .content = bytes }).image;
	const auto side = std::min(img.width(), img.height());
	if (side <= 0) {
		return QImage();
	}
	if (img.width() != img.height()) {
		img = img.copy(
			(img.width() - side) / 2,
			(img.height() - side) / 2,
			side,
			side);
	}
	img = img.scaled(
		kSmallCoverSize,
		kSmallCoverSize,
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation);
	img.setDevicePixelRatio(1.);
	return std::move(img).convertToFormat(
		QImage::Format_ARGB32_Premultiplied);
}

} // namespace

Library &Library::Instance() {
	if (!SingleLibrary) {
		SingleLibrary = std::make_unique<Library>();
	}
	return *SingleLibrary;
}

void Library::Shutdown() {
	SingleLibrary.reset();
}

Library::Library()
: _downloadsFolder(DefaultDownloadsFolder())
, _rescanTimer([=] { rescan(); }) {
}

Library::~Library() = default;

QString Library::DefaultDownloadsFolder() {
	const auto music = QStandardPaths::writableLocation(
		QStandardPaths::MusicLocation);
	const auto base = music.isEmpty() ? QDir::homePath() : music;
	return NormalizeFolder(base + u"/MZGram"_q);
}

QString Library::downloadsFolder() const {
	ensureConfigLoaded();
	return _downloadsFolder.isEmpty()
		? DefaultDownloadsFolder()
		: _downloadsFolder;
}

void Library::setDownloadsFolder(const QString &path) {
	ensureConfigLoaded();
	const auto norm = NormalizeFolder(path);
	if (norm.isEmpty() || SameFolder(norm, _downloadsFolder)) {
		return;
	}
	_downloadsFolder = norm;
	saveIndexNow();
	refreshWatcher();
	rescan();
}

QStringList Library::allFolders() const {
	QStringList result;
	const auto dl = downloadsFolder();
	if (!dl.isEmpty()) {
		result.push_back(dl);
	}
	for (const auto &f : _userFolders) {
		if (!SameFolder(f, dl)) {
			result.push_back(f);
		}
	}
	return result;
}

bool Library::addFolder(const QString &path) {
	ensureLoaded();
	const auto norm = NormalizeFolder(path);
	if (norm.isEmpty() || !QFileInfo(norm).isDir()) {
		return false;
	}
	if (SameFolder(norm, downloadsFolder())) {
		rescan();
		return true;
	}
	for (const auto &existing : _userFolders) {
		if (SameFolder(existing, norm)) {
			return false;
		}
	}
	_userFolders.push_back(norm);
	saveIndexNow();
	refreshWatcher();
	rescan();
	return true;
}

bool Library::removeFolder(const QString &path) {
	ensureLoaded();
	const auto norm = NormalizeFolder(path);
	if (SameFolder(norm, downloadsFolder())) {
		return false; // Downloads folder stays in the library.
	}
	auto removed = false;
	for (auto i = 0; i < _userFolders.size();) {
		if (SameFolder(_userFolders[i], norm)) {
			_userFolders.removeAt(i);
			removed = true;
		} else {
			++i;
		}
	}
	if (!removed) {
		return false;
	}
	saveIndexNow();
	refreshWatcher();
	rescan();
	return true;
}

void Library::ensureConfigLoaded() const {
	if (_configLoaded || _demoMode) {
		return;
	}
	_configLoaded = true;
	const_cast<Library*>(this)->loadFromDisk();
}

void Library::ensureLoaded() {
	if (_loaded || _demoMode) {
		return;
	}
	_loaded = true;
	ensureConfigLoaded();
	refreshWatcher();
	rescan();
}

void Library::loadFromDisk() {
	if (!qEnvironmentVariableIsEmpty("MZGRAM_SCENES")) {
		return;
	}
	{
		QFile f(indexFilePath());
		if (f.open(QIODevice::ReadOnly)) {
			if (auto snap = DeserializeLibraryIndex(f.readAll())) {
				if (!snap->downloadsFolder.isEmpty()) {
					_downloadsFolder = NormalizeFolder(snap->downloadsFolder);
				}
				_userFolders = std::move(snap->userFolders);
				_sort = snap->sort;
				_tracks = std::move(snap->tracks);
			}
		}
	}
	{
		QFile f(playlistsFilePath());
		if (f.open(QIODevice::ReadOnly)) {
			_playlists.deserialize(f.readAll());
		}
	}
}

void Library::saveIndexNow() {
	if (_demoMode || !qEnvironmentVariableIsEmpty("MZGRAM_SCENES")) {
		return;
	}
	LibraryIndexSnapshot snap;
	snap.downloadsFolder = _downloadsFolder;
	snap.userFolders = _userFolders;
	snap.sort = _sort;
	snap.tracks = _tracks;
	const auto bytes = SerializeLibraryIndex(snap);
	const auto path = indexFilePath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile f(path);
	if (f.open(QIODevice::WriteOnly)) {
		f.write(bytes);
		f.commit();
	}
}

void Library::savePlaylistsNow() {
	if (_demoMode || !qEnvironmentVariableIsEmpty("MZGRAM_SCENES")) {
		return;
	}
	const auto bytes = _playlists.serialize();
	const auto path = playlistsFilePath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile f(path);
	if (f.open(QIODevice::WriteOnly)) {
		f.write(bytes);
		f.commit();
	}
}

void Library::refreshWatcher() {
	if (_demoMode || !qEnvironmentVariableIsEmpty("MZGRAM_SCENES")) {
		return;
	}
	if (!_watcher) {
		_watcher = std::make_unique<QFileSystemWatcher>();
		QObject::connect(
			_watcher.get(),
			&QFileSystemWatcher::directoryChanged,
			[=](const QString &) {
				_rescanTimer.callOnce(kWatcherDebounceMs);
			});
	}
	const auto existing = _watcher->directories();
	if (!existing.isEmpty()) {
		_watcher->removePaths(existing);
	}
	QStringList watchDirs;
	for (const auto &root : allFolders()) {
		if (!QFileInfo(root).isDir()) {
			continue;
		}
		watchDirs.push_back(root);
		QDirIterator it(
			root,
			QDir::Dirs | QDir::NoDotAndDotDot,
			QDirIterator::Subdirectories);
		while (it.hasNext() && watchDirs.size() < kMaxWatchDirs) {
			watchDirs.push_back(it.next());
		}
	}
	if (!watchDirs.isEmpty()) {
		_watcher->addPaths(watchDirs);
	}
}

void Library::rescan() {
	if (_demoMode || !qEnvironmentVariableIsEmpty("MZGRAM_SCENES")) {
		return;
	}
	const auto folders = allFolders();
	const auto previous = _tracks;
	const auto token = ++_scanToken;
	_scanning = true;
	_libraryChanges.fire({});

	const auto guard = base::make_weak(this);
	crl::async([=] {
		std::map<QString, LocalTrack> cachedById;
		for (const auto &t : previous) {
			cachedById[t.id] = t;
		}
		std::map<QString, LocalTrack> foundById;
		for (const auto &root : folders) {
			if (!QFileInfo(root).isDir()) {
				continue;
			}
			QDirIterator it(
				root,
				QDir::Files | QDir::Readable,
				QDirIterator::Subdirectories);
			while (it.hasNext()) {
				const auto filePath = NormalizeFolder(it.next());
				if (!IsSupportedAudioFile(filePath)) {
					continue;
				}
				const auto id = MakeLocalTrackId(filePath);
				if (foundById.contains(id)) {
					continue;
				}
				const auto fi = QFileInfo(filePath);
				const auto sz = fi.size();
				if (sz <= 0) {
					continue;
				}
				const auto mtime = fi.lastModified().toSecsSinceEpoch();
				if (const auto cit = cachedById.find(id);
					cit != cachedById.end()
					&& cit->second.fileSize == sz
					&& cit->second.mtimeSec == mtime) {
					foundById.emplace(id, cit->second);
					continue;
				}
				const auto probe = ProbeAudioFile(filePath, true);
				if (!probe.ok) {
					continue;
				}
				LocalTrack t;
				t.id = id;
				t.path = filePath;
				t.folderPath = fi.absolutePath();
				t.folderName = QFileInfo(t.folderPath).fileName();
				t.title = probe.title;
				t.artist = probe.artist;
				t.album = probe.album;
				t.genre = probe.genre;
				t.format = probe.format;
				t.durationMs = probe.durationMs;
				t.fileSize = sz;
				t.mtimeSec = mtime;
				t.addedSec = mtime;
				t.trackNumber = probe.trackNumber;
				t.hasEmbeddedCover = !probe.coverBytes.isEmpty();
				if (!t.hasEmbeddedCover) {
					t.coverPath = FindFolderCoverPath(filePath);
				}
				foundById.emplace(id, std::move(t));
			}
		}
		std::vector<LocalTrack> scanned;
		scanned.reserve(foundById.size());
		for (auto &[k, t] : foundById) {
			scanned.push_back(std::move(t));
		}
		crl::on_main(guard, [=, scanned = std::move(scanned)]() mutable {
			if (token != _scanToken || _demoMode) {
				return;
			}
			_scanning = false;
			_tracks = std::move(scanned);
			_coverMissing.clear();
			saveIndexNow();
			refreshWatcher();
			_libraryChanges.fire({});
		});
	});
}

const LocalTrack *Library::findById(const QString &id) const {
	for (const auto &t : _tracks) {
		if (t.id == id) {
			return &t;
		}
	}
	return nullptr;
}

const LocalTrack *Library::findByPath(const QString &path) const {
	return findById(MakeLocalTrackId(path));
}

void Library::setSort(LibrarySort sort) {
	if (_sort != sort) {
		_sort = sort;
		saveIndexNow();
		_libraryChanges.fire({});
	}
}

void Library::setDemoData(
		std::vector<LocalTrack> tracks,
		PlaylistsStore playlists) {
	_demoMode = true;
	_loaded = true;
	_scanning = false;
	++_scanToken;
	_tracks = std::move(tracks);
	_playlists = std::move(playlists);
	_coverCache.clear();
	_coverPending.clear();
	_coverMissing.clear();
	_libraryChanges.fire({});
	_playlistsChanges.fire({});
}

void Library::setDemoCover(const QString &trackId, QImage image) {
	if (!_demoMode || trackId.isEmpty() || image.isNull()) {
		return;
	}
	_coverMissing.remove(trackId);
	_coverPending.remove(trackId);
	_coverCache[trackId] = std::move(image);
	_coverLoaded.fire_copy(trackId);
}

void Library::clearDemoData() {
	if (!_demoMode) {
		return;
	}
	_demoMode = false;
	_loaded = false;
	_configLoaded = false;
	_tracks.clear();
	_playlists = PlaylistsStore();
	_coverCache.clear();
	_coverPending.clear();
	_coverMissing.clear();
}

bool Library::toggleFavorite(const QueueTrack &track) {
	ensureLoaded();
	const auto nowFav = _playlists.toggleFavorite(track);
	savePlaylistsNow();
	_playlistsChanges.fire({});
	return nowFav;
}

QString Library::createPlaylist(const QString &name) {
	ensureLoaded();
	const auto id = _playlists.create(name);
	if (!id.isEmpty()) {
		savePlaylistsNow();
		_playlistsChanges.fire({});
	}
	return id;
}

bool Library::renamePlaylist(
		const QString &playlistId,
		const QString &newName) {
	ensureLoaded();
	if (!_playlists.rename(playlistId, newName)) {
		return false;
	}
	savePlaylistsNow();
	_playlistsChanges.fire({});
	return true;
}

bool Library::removePlaylist(const QString &playlistId) {
	ensureLoaded();
	if (!_playlists.remove(playlistId)) {
		return false;
	}
	savePlaylistsNow();
	_playlistsChanges.fire({});
	return true;
}

bool Library::addTrackToPlaylist(
		const QString &playlistId,
		const QueueTrack &track) {
	ensureLoaded();
	if (!_playlists.addTrack(playlistId, track)) {
		return false;
	}
	savePlaylistsNow();
	_playlistsChanges.fire({});
	return true;
}

bool Library::removeTrackFromPlaylist(
		const QString &playlistId,
		const QString &trackId) {
	ensureLoaded();
	if (!_playlists.removeTrack(playlistId, trackId)) {
		return false;
	}
	savePlaylistsNow();
	_playlistsChanges.fire({});
	return true;
}

bool Library::moveTrackInPlaylist(
		const QString &playlistId,
		int fromIndex,
		int toIndex) {
	ensureLoaded();
	if (!_playlists.moveTrack(playlistId, fromIndex, toIndex)) {
		return false;
	}
	savePlaylistsNow();
	_playlistsChanges.fire({});
	return true;
}

QImage Library::coverFor(const QString &trackId) {
	if (const auto it = _coverCache.find(trackId); it != _coverCache.end()) {
		return it->second;
	}
	if (_coverPending.contains(trackId) || _coverMissing.contains(trackId)) {
		return QImage();
	}
	if (const auto *track = findById(trackId)) {
		if (track->hasEmbeddedCover || !track->coverPath.isEmpty()) {
			requestCoverAsync(*track);
		} else {
			_coverMissing.emplace(trackId);
		}
	}
	return QImage();
}

void Library::requestCoverAsync(const LocalTrack &track) {
	const auto id = track.id;
	const auto path = track.path;
	const auto coverPath = track.coverPath;
	const auto hasEmbedded = track.hasEmbeddedCover;
	_coverPending.emplace(id);
	const auto guard = base::make_weak(this);
	crl::async([=] {
		QByteArray bytes;
		if (hasEmbedded) {
			bytes = ProbeAudioFile(path, true).coverBytes;
		}
		if (bytes.isEmpty() && !coverPath.isEmpty()) {
			QFile f(coverPath);
			if (f.open(QIODevice::ReadOnly)) {
				bytes = f.readAll();
			}
		}
		auto img = ScaleSquareThumb(bytes);
		crl::on_main(guard, [=, img = std::move(img)]() mutable {
			_coverPending.remove(id);
			if (img.isNull()) {
				_coverMissing.emplace(id);
				return;
			}
			if (int(_coverCache.size()) >= kMaxCachedCovers) {
				_coverCache.clear();
			}
			_coverCache[id] = std::move(img);
			_coverLoaded.fire_copy(id);
		});
	});
}

QString Library::indexFilePath() const {
	return cWorkingDir() + u"tdata/mzgram_music_index.json"_q;
}

QString Library::playlistsFilePath() const {
	return cWorkingDir() + u"tdata/mzgram_music_playlists.json"_q;
}

} // namespace MZGram::Player
