/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_library_rules.h"

#include "base/basic_types.h"
#include "mzgram/mzgram_player_rules.h"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

#include <algorithm>
#include <map>

namespace MZGram::Player {
namespace {

constexpr auto kIndexVersion = 1;
constexpr auto kPlaylistsVersion = 1;

[[nodiscard]] bool IsUnknownMeta(const QString &value) {
	const auto t = value.trimmed();
	return t.isEmpty()
		|| t.compare(u"<unknown>"_q, Qt::CaseInsensitive) == 0
		|| t.compare(u"unknown"_q, Qt::CaseInsensitive) == 0
		|| t.compare(u"unknown artist"_q, Qt::CaseInsensitive) == 0
		|| t.compare(u"unknown album"_q, Qt::CaseInsensitive) == 0;
}

[[nodiscard]] int CompareCi(const QString &a, const QString &b) {
	return a.compare(b, Qt::CaseInsensitive);
}

[[nodiscard]] QJsonObject TrackToJson(const QueueTrack &t) {
	QJsonObject o;
	o[u"src"_q] = int(t.source);
	o[u"id"_q] = t.id;
	if (!t.localPath.isEmpty()) o[u"path"_q] = t.localPath;
	if (!t.videoId.isEmpty()) o[u"vid"_q] = t.videoId;
	if (!t.browseId.isEmpty()) o[u"bid"_q] = t.browseId;
	if (t.peerId != 0) o[u"peer"_q] = t.peerId;
	if (t.msgId != 0) o[u"msg"_q] = t.msgId;
	if (t.docId != 0) o[u"doc"_q] = t.docId;
	if (t.accountUserId != 0) o[u"uid"_q] = t.accountUserId;
	if (!t.title.isEmpty()) o[u"t"_q] = t.title;
	if (!t.artist.isEmpty()) o[u"a"_q] = t.artist;
	if (!t.album.isEmpty()) o[u"al"_q] = t.album;
	if (!t.genre.isEmpty()) o[u"g"_q] = t.genre;
	if (!t.folderPath.isEmpty()) o[u"dir"_q] = t.folderPath;
	if (!t.sourceLabel.isEmpty()) o[u"lbl"_q] = t.sourceLabel;
	if (!t.coverUrl.isEmpty()) o[u"cov"_q] = t.coverUrl;
	if (!t.format.isEmpty()) o[u"fmt"_q] = t.format;
	if (t.durationMs > 0) o[u"dur"_q] = t.durationMs;
	if (t.fileSize > 0) o[u"sz"_q] = t.fileSize;
	return o;
}

[[nodiscard]] std::optional<QueueTrack> TrackFromJson(const QJsonObject &o) {
	const auto id = o.value(u"id"_q).toString();
	if (id.isEmpty()) {
		return std::nullopt;
	}
	const auto rawSrc = o.value(u"src"_q).toInt(int(TrackSource::Local));
	if (rawSrc < int(TrackSource::Telegram) || rawSrc > int(TrackSource::YouTube)) {
		return std::nullopt;
	}
	QueueTrack t;
	t.source = TrackSource(rawSrc);
	t.id = id;
	t.localPath = o.value(u"path"_q).toString();
	t.videoId = o.value(u"vid"_q).toString();
	t.browseId = o.value(u"bid"_q).toString();
	t.peerId = o.value(u"peer"_q).toVariant().toLongLong();
	t.msgId = o.value(u"msg"_q).toVariant().toLongLong();
	t.docId = o.value(u"doc"_q).toVariant().toLongLong();
	t.accountUserId = o.value(u"uid"_q).toVariant().toLongLong();
	t.title = o.value(u"t"_q).toString();
	t.artist = o.value(u"a"_q).toString();
	t.album = o.value(u"al"_q).toString();
	t.genre = o.value(u"g"_q).toString();
	t.folderPath = o.value(u"dir"_q).toString();
	t.sourceLabel = o.value(u"lbl"_q).toString();
	t.coverUrl = o.value(u"cov"_q).toString();
	t.format = o.value(u"fmt"_q).toString();
	t.durationMs = o.value(u"dur"_q).toVariant().toLongLong();
	t.fileSize = o.value(u"sz"_q).toVariant().toLongLong();
	return t;
}

} // namespace

QString LocalTrack::displayTitle() const {
	if (!title.trimmed().isEmpty()) {
		return title.trimmed();
	}
	const auto parsed = ParseArtistTitleFromFileName(
		QFileInfo(path).completeBaseName());
	return parsed.title.isEmpty()
		? QFileInfo(path).completeBaseName()
		: parsed.title;
}

QString LocalTrack::displayArtist() const {
	if (!IsUnknownMeta(artist)) {
		return artist.trimmed();
	}
	const auto parsed = ParseArtistTitleFromFileName(
		QFileInfo(path).completeBaseName());
	return parsed.artist;
}

QueueTrack LocalTrack::toQueueTrack() const {
	QueueTrack t;
	t.source = TrackSource::Local;
	t.id = id.isEmpty() ? MakeLocalTrackId(path) : id;
	t.localPath = path;
	t.title = displayTitle();
	t.artist = displayArtist();
	t.album = IsUnknownMeta(album) ? QString() : album.trimmed();
	t.genre = genre.trimmed();
	t.folderPath = folderPath;
	t.sourceLabel = folderName.isEmpty()
		? QFileInfo(folderPath).fileName()
		: folderName;
	t.format = format;
	t.durationMs = durationMs;
	t.fileSize = fileSize;
	return t;
}

std::vector<LocalTrack> SelectLibraryTracks(
		const std::vector<LocalTrack> &all,
		LibrarySort sort,
		const QString &query) {
	std::vector<LocalTrack> result;
	result.reserve(all.size());
	const auto q = query.trimmed();
	for (const auto &t : all) {
		if (!q.isEmpty()) {
			const QStringList fields = {
				t.displayTitle(),
				t.displayArtist(),
				t.album,
				t.folderName,
				QFileInfo(t.path).fileName(),
			};
			if (!MatchesQuery(fields, q)) {
				continue;
			}
		}
		result.push_back(t);
	}
	std::sort(result.begin(), result.end(), [&](
			const LocalTrack &a,
			const LocalTrack &b) {
		switch (sort) {
		case LibrarySort::Title: {
			if (const auto c = CompareCi(a.displayTitle(), b.displayTitle())) {
				return c < 0;
			}
			return CompareCi(a.displayArtist(), b.displayArtist()) < 0;
		}
		case LibrarySort::Artist: {
			if (const auto c = CompareCi(a.displayArtist(), b.displayArtist())) {
				return c < 0;
			}
			if (const auto c = CompareCi(a.album, b.album)) {
				return c < 0;
			}
			if (a.trackNumber != b.trackNumber) {
				return a.trackNumber < b.trackNumber;
			}
			return CompareCi(a.displayTitle(), b.displayTitle()) < 0;
		}
		case LibrarySort::Album: {
			if (const auto c = CompareCi(a.album, b.album)) {
				return c < 0;
			}
			if (a.trackNumber != b.trackNumber) {
				return a.trackNumber < b.trackNumber;
			}
			return CompareCi(a.displayTitle(), b.displayTitle()) < 0;
		}
		case LibrarySort::Newest: {
			if (a.addedSec != b.addedSec) {
				return a.addedSec > b.addedSec;
			}
			return CompareCi(a.displayTitle(), b.displayTitle()) < 0;
		}
		case LibrarySort::Duration: {
			if (a.durationMs != b.durationMs) {
				return a.durationMs > b.durationMs;
			}
			return CompareCi(a.displayTitle(), b.displayTitle()) < 0;
		}
		}
		return false;
	});
	return result;
}

std::vector<MusicGroup> GroupAlbums(
		const std::vector<LocalTrack> &all,
		const QString &query) {
	std::map<QString, MusicGroup> byKey;
	for (const auto &t : all) {
		const auto albumName = IsUnknownMeta(t.album)
			? QString()
			: t.album.trimmed();
		if (albumName.isEmpty()) {
			continue;
		}
		const auto artist = t.displayArtist();
		const auto key = albumName.toLower();
		auto &g = byKey[key];
		if (g.key.isEmpty()) {
			g.key = key;
			g.title = albumName;
			g.subtitle = artist;
			g.coverTrackId = t.id;
		} else if (g.subtitle.isEmpty() && !artist.isEmpty()) {
			g.subtitle = artist;
		}
		g.tracks.push_back(t);
		g.totalDurationMs += std::max<qint64>(0, t.durationMs);
	}
	std::vector<MusicGroup> result;
	const auto q = query.trimmed();
	for (auto &[k, g] : byKey) {
		if (!q.isEmpty() && !MatchesQuery({ g.title, g.subtitle }, q)) {
			continue;
		}
		std::sort(g.tracks.begin(), g.tracks.end(), [](
				const LocalTrack &a,
				const LocalTrack &b) {
			if (a.trackNumber != b.trackNumber) {
				if (a.trackNumber == 0) return false;
				if (b.trackNumber == 0) return true;
				return a.trackNumber < b.trackNumber;
			}
			return CompareCi(a.displayTitle(), b.displayTitle()) < 0;
		});
		result.push_back(std::move(g));
	}
	std::sort(result.begin(), result.end(), [](
			const MusicGroup &a,
			const MusicGroup &b) {
		return CompareCi(a.title, b.title) < 0;
	});
	return result;
}

std::vector<MusicGroup> GroupArtists(
		const std::vector<LocalTrack> &all,
		const QString &query) {
	std::map<QString, MusicGroup> byKey;
	for (const auto &t : all) {
		const auto artist = t.displayArtist();
		if (artist.isEmpty()) {
			continue;
		}
		const auto key = artist.toLower();
		auto &g = byKey[key];
		if (g.key.isEmpty()) {
			g.key = key;
			g.title = artist;
			g.coverTrackId = t.id;
		}
		g.tracks.push_back(t);
		g.totalDurationMs += std::max<qint64>(0, t.durationMs);
	}
	std::vector<MusicGroup> result;
	const auto q = query.trimmed();
	for (auto &[k, g] : byKey) {
		if (!q.isEmpty() && !MatchesQuery({ g.title }, q)) {
			continue;
		}
		std::sort(g.tracks.begin(), g.tracks.end(), [](
				const LocalTrack &a,
				const LocalTrack &b) {
			if (const auto c = CompareCi(a.album, b.album)) {
				return c < 0;
			}
			if (a.trackNumber != b.trackNumber) {
				return a.trackNumber < b.trackNumber;
			}
			return CompareCi(a.displayTitle(), b.displayTitle()) < 0;
		});
		result.push_back(std::move(g));
	}
	std::sort(result.begin(), result.end(), [](
			const MusicGroup &a,
			const MusicGroup &b) {
		return CompareCi(a.title, b.title) < 0;
	});
	return result;
}

std::vector<MusicGroup> GroupFolders(
		const std::vector<LocalTrack> &all,
		const QString &homeDir,
		const QString &musicDir,
		const QString &query) {
	std::map<QString, MusicGroup> byKey;
	for (const auto &t : all) {
		const auto dir = QDir::cleanPath(
			QDir::fromNativeSeparators(t.folderPath));
		if (dir.isEmpty()) {
			continue;
		}
#ifdef Q_OS_WIN
		const auto key = dir.toLower();
#else
		const auto key = dir;
#endif
		auto &g = byKey[key];
		if (g.key.isEmpty()) {
			g.key = dir;
			g.title = t.folderName.isEmpty()
				? QFileInfo(dir).fileName()
				: t.folderName;
			g.subtitle = ShortenFolderPath(dir, homeDir, musicDir);
			g.coverTrackId = t.id;
		}
		g.tracks.push_back(t);
		g.totalDurationMs += std::max<qint64>(0, t.durationMs);
	}
	std::vector<MusicGroup> result;
	const auto q = query.trimmed();
	for (auto &[k, g] : byKey) {
		if (!q.isEmpty() && !MatchesQuery({ g.title, g.subtitle }, q)) {
			continue;
		}
		std::sort(g.tracks.begin(), g.tracks.end(), [](
				const LocalTrack &a,
				const LocalTrack &b) {
			return CompareCi(a.displayTitle(), b.displayTitle()) < 0;
		});
		result.push_back(std::move(g));
	}
	std::sort(result.begin(), result.end(), [](
			const MusicGroup &a,
			const MusicGroup &b) {
		return CompareCi(a.title, b.title) < 0;
	});
	return result;
}

QString ShortenFolderPath(
		const QString &folderPath,
		const QString &homeDir,
		const QString &musicDir) {
	auto p = QDir::cleanPath(QDir::fromNativeSeparators(folderPath));
	const auto normMusic = musicDir.isEmpty()
		? QString()
		: QDir::cleanPath(QDir::fromNativeSeparators(musicDir));
	const auto normHome = homeDir.isEmpty()
		? QString()
		: QDir::cleanPath(QDir::fromNativeSeparators(homeDir));
#ifdef Q_OS_WIN
	const auto cs = Qt::CaseInsensitive;
#else
	const auto cs = Qt::CaseSensitive;
#endif
	if (!normMusic.isEmpty() && p.startsWith(normMusic, cs)) {
		const auto rest = p.mid(normMusic.size());
		if (rest.isEmpty() || rest.startsWith('/')) {
			return u"Music"_q + rest;
		}
	}
	if (!normHome.isEmpty() && p.startsWith(normHome, cs)) {
		const auto rest = p.mid(normHome.size());
		if (rest.isEmpty() || rest.startsWith('/')) {
			return u"~"_q + rest;
		}
	}
	return p;
}

QString FormatTrackTime(qint64 seconds) {
	if (seconds < 0) {
		seconds = 0;
	}
	const auto h = seconds / 3600;
	const auto m = (seconds % 3600) / 60;
	const auto s = seconds % 60;
	if (h > 0) {
		return u"%1:%2:%3"_q
			.arg(h)
			.arg(m, 2, 10, QChar('0'))
			.arg(s, 2, 10, QChar('0'));
	}
	return u"%1:%2"_q.arg(m).arg(s, 2, 10, QChar('0'));
}

QByteArray SerializeLibraryIndex(const LibraryIndexSnapshot &snapshot) {
	QJsonObject root;
	root[u"v"_q] = kIndexVersion;
	root[u"sort"_q] = int(snapshot.sort);
	if (!snapshot.downloadsFolder.isEmpty()) {
		root[u"downloadsFolder"_q] = snapshot.downloadsFolder;
	}
	QJsonArray folders;
	for (const auto &f : snapshot.userFolders) {
		folders.append(f);
	}
	root[u"folders"_q] = folders;

	QJsonArray items;
	for (const auto &t : snapshot.tracks) {
		QJsonObject o;
		o[u"p"_q] = t.path;
		if (!t.title.isEmpty()) o[u"t"_q] = t.title;
		if (!t.artist.isEmpty()) o[u"a"_q] = t.artist;
		if (!t.album.isEmpty()) o[u"al"_q] = t.album;
		if (!t.genre.isEmpty()) o[u"g"_q] = t.genre;
		if (!t.format.isEmpty()) o[u"f"_q] = t.format;
		if (!t.coverPath.isEmpty()) o[u"c"_q] = t.coverPath;
		if (t.durationMs > 0) o[u"d"_q] = t.durationMs;
		if (t.fileSize > 0) o[u"s"_q] = t.fileSize;
		if (t.mtimeSec > 0) o[u"m"_q] = t.mtimeSec;
		if (t.addedSec > 0) o[u"ad"_q] = t.addedSec;
		if (t.trackNumber > 0) o[u"n"_q] = t.trackNumber;
		if (t.hasEmbeddedCover) o[u"ec"_q] = true;
		items.append(o);
	}
	root[u"tracks"_q] = items;
	return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

std::optional<LibraryIndexSnapshot> DeserializeLibraryIndex(
		const QByteArray &json) {
	if (json.isEmpty()) {
		return std::nullopt;
	}
	QJsonParseError err;
	const auto doc = QJsonDocument::fromJson(json, &err);
	if (err.error != QJsonParseError::NoError || !doc.isObject()) {
		return std::nullopt;
	}
	const auto root = doc.object();
	if (root.value(u"v"_q).toInt() != kIndexVersion) {
		return std::nullopt;
	}
	LibraryIndexSnapshot snap;
	snap.downloadsFolder = root.value(u"downloadsFolder"_q).toString().trimmed();
	const auto rawSort = root.value(u"sort"_q).toInt(0);
	snap.sort = (rawSort >= 0 && rawSort <= int(LibrarySort::Duration))
		? LibrarySort(rawSort)
		: LibrarySort::Title;
	for (const auto &v : root.value(u"folders"_q).toArray()) {
		const auto f = v.toString().trimmed();
		if (!f.isEmpty()) {
			snap.userFolders.push_back(f);
		}
	}
	const auto arr = root.value(u"tracks"_q).toArray();
	snap.tracks.reserve(arr.size());
	for (const auto &v : arr) {
		if (!v.isObject()) {
			continue;
		}
		const auto o = v.toObject();
		const auto path = o.value(u"p"_q).toString();
		if (path.isEmpty()) {
			continue;
		}
		LocalTrack t;
		t.path = path;
		t.id = MakeLocalTrackId(path);
		const auto fi = QFileInfo(path);
		t.folderPath = fi.absolutePath();
		t.folderName = QFileInfo(t.folderPath).fileName();
		t.title = o.value(u"t"_q).toString();
		t.artist = o.value(u"a"_q).toString();
		t.album = o.value(u"al"_q).toString();
		t.genre = o.value(u"g"_q).toString();
		t.format = o.value(u"f"_q).toString();
		t.coverPath = o.value(u"c"_q).toString();
		t.durationMs = o.value(u"d"_q).toVariant().toLongLong();
		t.fileSize = o.value(u"s"_q).toVariant().toLongLong();
		t.mtimeSec = o.value(u"m"_q).toVariant().toLongLong();
		t.addedSec = o.value(u"ad"_q).toVariant().toLongLong();
		t.trackNumber = o.value(u"n"_q).toInt();
		t.hasEmbeddedCover = o.value(u"ec"_q).toBool();
		snap.tracks.push_back(std::move(t));
	}
	return snap;
}

bool PlaylistsStore::isFavorite(const QString &trackId) const {
	return std::find(_favorites.begin(), _favorites.end(), trackId)
		!= _favorites.end();
}

bool PlaylistsStore::toggleFavorite(const QueueTrack &track) {
	if (!track.valid()) {
		return false;
	}
	rememberTrack(track);
	const auto it = std::find(_favorites.begin(), _favorites.end(), track.id);
	if (it != _favorites.end()) {
		_favorites.erase(it);
		return false;
	}
	_favorites.insert(_favorites.begin(), track.id);
	return true;
}

const Playlist *PlaylistsStore::find(const QString &playlistId) const {
	for (const auto &p : _playlists) {
		if (p.id == playlistId) {
			return &p;
		}
	}
	return nullptr;
}

Playlist *PlaylistsStore::findMutable(const QString &playlistId) {
	for (auto &p : _playlists) {
		if (p.id == playlistId) {
			return &p;
		}
	}
	return nullptr;
}

bool PlaylistsStore::nameUsed(
		const QString &name,
		const QString &excludeId) const {
	const auto trimmed = name.trimmed();
	for (const auto &p : _playlists) {
		if (!excludeId.isEmpty() && p.id == excludeId) {
			continue;
		}
		if (p.name.compare(trimmed, Qt::CaseInsensitive) == 0) {
			return true;
		}
	}
	return false;
}

QString PlaylistsStore::create(const QString &name) {
	const auto trimmed = name.trimmed().left(kMaxNameLength);
	if (trimmed.isEmpty() || nameUsed(trimmed)) {
		return QString();
	}
	Playlist p;
	p.id = u"pl_%1"_q.arg(_nextId++);
	p.name = trimmed;
	_playlists.push_back(std::move(p));
	return _playlists.back().id;
}

bool PlaylistsStore::rename(const QString &playlistId, const QString &newName) {
	const auto trimmed = newName.trimmed().left(kMaxNameLength);
	if (trimmed.isEmpty() || nameUsed(trimmed, playlistId)) {
		return false;
	}
	auto *p = findMutable(playlistId);
	if (!p) {
		return false;
	}
	p->name = trimmed;
	return true;
}

bool PlaylistsStore::remove(const QString &playlistId) {
	const auto it = std::find_if(
		_playlists.begin(),
		_playlists.end(),
		[&](const Playlist &p) { return p.id == playlistId; });
	if (it == _playlists.end()) {
		return false;
	}
	_playlists.erase(it);
	return true;
}

bool PlaylistsStore::addTrack(
		const QString &playlistId,
		const QueueTrack &track) {
	auto *p = findMutable(playlistId);
	if (!p || !track.valid()) {
		return false;
	}
	rememberTrack(track);
	if (std::find(p->trackIds.begin(), p->trackIds.end(), track.id)
		!= p->trackIds.end()) {
		return false;
	}
	p->trackIds.push_back(track.id);
	return true;
}

bool PlaylistsStore::removeTrack(
		const QString &playlistId,
		const QString &trackId) {
	auto *p = findMutable(playlistId);
	if (!p) {
		return false;
	}
	const auto it = std::find(p->trackIds.begin(), p->trackIds.end(), trackId);
	if (it == p->trackIds.end()) {
		return false;
	}
	p->trackIds.erase(it);
	return true;
}

bool PlaylistsStore::moveTrack(
		const QString &playlistId,
		int fromIndex,
		int toIndex) {
	auto *p = findMutable(playlistId);
	if (!p) {
		return false;
	}
	const auto count = int(p->trackIds.size());
	if (fromIndex < 0
		|| fromIndex >= count
		|| toIndex < 0
		|| toIndex >= count
		|| fromIndex == toIndex) {
		return false;
	}
	auto item = std::move(p->trackIds[fromIndex]);
	p->trackIds.erase(p->trackIds.begin() + fromIndex);
	p->trackIds.insert(p->trackIds.begin() + toIndex, std::move(item));
	return true;
}

void PlaylistsStore::rememberTrack(const QueueTrack &track) {
	if (!track.valid()) {
		return;
	}
	for (auto &existing : _rememberedTracks) {
		if (existing.id == track.id) {
			existing = track;
			return;
		}
	}
	_rememberedTracks.push_back(track);
}

std::vector<QueueTrack> PlaylistsStore::resolve(
		const std::vector<QString> &trackIds,
		const std::vector<LocalTrack> &localTracks,
		const QString &query) const {
	std::map<QString, const LocalTrack*> localById;
	for (const auto &lt : localTracks) {
		localById[lt.id] = &lt;
	}
	std::map<QString, const QueueTrack*> rememberedById;
	for (const auto &rt : _rememberedTracks) {
		rememberedById[rt.id] = &rt;
	}
	const auto q = query.trimmed();
	std::vector<QueueTrack> out;
	out.reserve(trackIds.size());
	for (const auto &id : trackIds) {
		std::optional<QueueTrack> resolved;
		if (const auto it = localById.find(id); it != localById.end()) {
			resolved = it->second->toQueueTrack();
		} else if (const auto it = rememberedById.find(id);
			it != rememberedById.end()) {
			// Only keep local tracks if they still exist in localTracks
			// OR online/Telegram tracks directly.
			if (!it->second->isLocal()) {
				resolved = *it->second;
			}
		}
		if (!resolved) {
			continue;
		}
		if (!q.isEmpty()) {
			if (!MatchesQuery({
				resolved->displayTitle(),
				resolved->displayArtist(),
				resolved->album,
				resolved->sourceLabel,
			}, q)) {
				continue;
			}
		}
		out.push_back(std::move(*resolved));
	}
	return out;
}

QByteArray PlaylistsStore::serialize() const {
	QJsonObject root;
	root[u"v"_q] = kPlaylistsVersion;
	root[u"nextId"_q] = _nextId;
	QJsonArray favs;
	for (const auto &id : _favorites) {
		favs.append(id);
	}
	root[u"favorites"_q] = favs;
	QJsonArray pls;
	for (const auto &p : _playlists) {
		QJsonObject o;
		o[u"id"_q] = p.id;
		o[u"name"_q] = p.name;
		QJsonArray ids;
		for (const auto &tid : p.trackIds) {
			ids.append(tid);
		}
		o[u"tracks"_q] = ids;
		pls.append(o);
	}
	root[u"playlists"_q] = pls;
	QJsonArray rem;
	for (const auto &t : _rememberedTracks) {
		if (!t.isLocal()) {
			rem.append(TrackToJson(t));
		}
	}
	root[u"remembered"_q] = rem;
	return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool PlaylistsStore::deserialize(const QByteArray &json) {
	if (json.isEmpty()) {
		return false;
	}
	QJsonParseError err;
	const auto doc = QJsonDocument::fromJson(json, &err);
	if (err.error != QJsonParseError::NoError || !doc.isObject()) {
		return false;
	}
	const auto root = doc.object();
	if (root.value(u"v"_q).toInt() != kPlaylistsVersion) {
		return false;
	}
	_favorites.clear();
	_playlists.clear();
	_rememberedTracks.clear();
	_nextId = std::max(1, root.value(u"nextId"_q).toInt(1));
	for (const auto &v : root.value(u"favorites"_q).toArray()) {
		const auto id = v.toString();
		if (!id.isEmpty() && !isFavorite(id)) {
			_favorites.push_back(id);
		}
	}
	for (const auto &v : root.value(u"playlists"_q).toArray()) {
		if (!v.isObject()) {
			continue;
		}
		const auto o = v.toObject();
		Playlist p;
		p.id = o.value(u"id"_q).toString();
		p.name = o.value(u"name"_q).toString().trimmed();
		if (p.id.isEmpty() || p.name.isEmpty()) {
			continue;
		}
		for (const auto &tv : o.value(u"tracks"_q).toArray()) {
			const auto tid = tv.toString();
			if (!tid.isEmpty()) {
				p.trackIds.push_back(tid);
			}
		}
		_playlists.push_back(std::move(p));
	}
	for (const auto &v : root.value(u"remembered"_q).toArray()) {
		if (v.isObject()) {
			if (auto t = TrackFromJson(v.toObject())) {
				_rememberedTracks.push_back(std::move(*t));
			}
		}
	}
	return true;
}

} // namespace MZGram::Player
