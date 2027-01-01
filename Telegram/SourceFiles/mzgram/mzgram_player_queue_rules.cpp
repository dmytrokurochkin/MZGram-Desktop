/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_queue_rules.h"

#include "base/basic_types.h"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>

#include <algorithm>
#include <numeric>
#include <random>

namespace MZGram::Player {
namespace {

constexpr auto kMaxConsecutiveErrors = 5;
constexpr auto kQueueFormatVersion = 1;
constexpr auto kMaxSerializedTracks = 5000;

[[nodiscard]] QString SourceToString(TrackSource source) {
	switch (source) {
	case TrackSource::Telegram: return u"telegram"_q;
	case TrackSource::Local: return u"local"_q;
	case TrackSource::YouTube: return u"youtube"_q;
	}
	return u"local"_q;
}

[[nodiscard]] std::optional<TrackSource> SourceFromString(const QString &s) {
	if (s == u"telegram"_q) {
		return TrackSource::Telegram;
	} else if (s == u"local"_q) {
		return TrackSource::Local;
	} else if (s == u"youtube"_q) {
		return TrackSource::YouTube;
	}
	return std::nullopt;
}

[[nodiscard]] bool IsUnknownArtist(const QString &artist) {
	const auto trimmed = artist.trimmed();
	return trimmed.isEmpty()
		|| trimmed.compare(u"<unknown>"_q, Qt::CaseInsensitive) == 0
		|| trimmed.compare(u"unknown"_q, Qt::CaseInsensitive) == 0
		|| trimmed.compare(u"unknown artist"_q, Qt::CaseInsensitive) == 0;
}

} // namespace

QString QueueTrack::displayTitle() const {
	if (!title.trimmed().isEmpty()) {
		return title.trimmed();
	}
	if (!localPath.isEmpty()) {
		const auto parsed = ParseArtistTitleFromFileName(
			QFileInfo(localPath).completeBaseName());
		if (!parsed.title.isEmpty()) {
			return parsed.title;
		}
		return QFileInfo(localPath).completeBaseName();
	}
	return id;
}

QString QueueTrack::displayArtist() const {
	if (!IsUnknownArtist(artist)) {
		return artist.trimmed();
	}
	if (!localPath.isEmpty()) {
		const auto parsed = ParseArtistTitleFromFileName(
			QFileInfo(localPath).completeBaseName());
		if (!parsed.artist.isEmpty()) {
			return parsed.artist;
		}
	}
	return QString();
}

QString MakeLocalTrackId(const QString &path) {
	auto normalized = QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
	normalized = normalized.toLower();
#endif // Q_OS_WIN
	return u"local:"_q + normalized;
}

QString MakeYouTubeTrackId(const QString &videoId) {
	return u"yt:"_q + videoId.trimmed();
}

QString MakeTelegramTrackId(qint64 peerId, qint64 msgId, qint64 docId) {
	return u"tg:%1:%2:%3"_q.arg(peerId).arg(msgId).arg(docId);
}

ParsedFileName ParseArtistTitleFromFileName(const QString &fileName) {
	auto clean = fileName.trimmed();
	// Strip extension if present.
	static const auto kExt = QRegularExpression(
		u"\\.(mp3|m4a|aac|flac|ogg|opus|wav|webm)$"_q,
		QRegularExpression::CaseInsensitiveOption);
	clean.remove(kExt);
	clean = clean.trimmed();
	// Strip leading track numbers like "03. ", "03 - ", "3) ".
	static const auto kPrefix = QRegularExpression(
		u"^\\d{1,3}\\s*(?:[.)]|-)\\s+"_q);
	clean.remove(kPrefix);
	clean = clean.trimmed();

	static const QStringList kSeparators = {
		QString::fromUtf8(" - "),
		QString::fromUtf8(" \xe2\x80\x93 "), // en-dash
		QString::fromUtf8(" \xe2\x80\x94 "), // em-dash
	};
	for (const auto &sep : kSeparators) {
		const auto pos = clean.indexOf(sep);
		if (pos > 0) {
			const auto left = clean.left(pos).trimmed();
			const auto right = clean.mid(pos + sep.size()).trimmed();
			if (!left.isEmpty() && !right.isEmpty()) {
				return { .title = right, .artist = left };
			}
		}
	}
	return { .title = clean, .artist = QString() };
}

void QueueModel::setQueue(
		std::vector<QueueTrack> tracks,
		int startIndex,
		const QString &sourceName,
		uint32_t shuffleSeed) {
	_tracks = std::move(tracks);
	_sourceName = sourceName;
	if (_tracks.empty()) {
		_currentIndex = -1;
		_shuffleOrder.clear();
		_shuffleCursor = -1;
		return;
	}
	_currentIndex = std::clamp(startIndex, 0, int(_tracks.size()) - 1);
	if (shuffleSeed != 0) {
		_seed = shuffleSeed;
	} else {
		++_seed;
		if (_seed == 0) {
			_seed = 1;
		}
	}
	rebuildShuffle(_seed);
}

void QueueModel::clear() {
	_tracks.clear();
	_currentIndex = -1;
	_sourceName.clear();
	_shuffleOrder.clear();
	_shuffleCursor = -1;
}

void QueueModel::clearUpNext() {
	if (_tracks.empty() || _currentIndex < 0) {
		clear();
		return;
	}
	const auto keep = _tracks[_currentIndex];
	_tracks.clear();
	_tracks.push_back(keep);
	_currentIndex = 0;
	_shuffleOrder = { 0 };
	_shuffleCursor = 0;
}

int QueueModel::playNext(QueueTrack track) {
	if (!track.valid()) {
		return -1;
	}
	if (_tracks.empty()) {
		_tracks.push_back(std::move(track));
		_currentIndex = 0;
		_shuffleOrder = { 0 };
		_shuffleCursor = 0;
		return 0;
	}
	const auto insertPos = (_currentIndex >= 0
		&& _currentIndex < int(_tracks.size()))
		? (_currentIndex + 1)
		: int(_tracks.size());
	_tracks.insert(_tracks.begin() + insertPos, std::move(track));

	// Shift indices >= insertPos in shuffle order and insert right after cursor.
	for (auto &idx : _shuffleOrder) {
		if (idx >= insertPos) {
			++idx;
		}
	}
	const auto shuffleInsert = (_shuffleCursor >= 0
		&& _shuffleCursor < int(_shuffleOrder.size()))
		? (_shuffleCursor + 1)
		: int(_shuffleOrder.size());
	_shuffleOrder.insert(_shuffleOrder.begin() + shuffleInsert, insertPos);
	return insertPos;
}

int QueueModel::addToQueue(QueueTrack track) {
	if (!track.valid()) {
		return -1;
	}
	const auto newIndex = int(_tracks.size());
	_tracks.push_back(std::move(track));
	if (_currentIndex < 0) {
		_currentIndex = 0;
		_shuffleOrder = { 0 };
		_shuffleCursor = 0;
	} else {
		_shuffleOrder.push_back(newIndex);
	}
	return newIndex;
}

QueueModel::RemoveResult QueueModel::removeAt(int index) {
	if (index < 0 || index >= int(_tracks.size())) {
		return {};
	}
	_tracks.erase(_tracks.begin() + index);

	// Update shuffle order: drop removed index and decrement higher indices.
	auto removedShufflePos = -1;
	for (auto i = 0; i < int(_shuffleOrder.size()); ++i) {
		if (_shuffleOrder[i] == index) {
			removedShufflePos = i;
			break;
		}
	}
	if (removedShufflePos >= 0) {
		_shuffleOrder.erase(_shuffleOrder.begin() + removedShufflePos);
		if (removedShufflePos < _shuffleCursor) {
			--_shuffleCursor;
		}
	}
	for (auto &idx : _shuffleOrder) {
		if (idx > index) {
			--idx;
		}
	}

	if (_tracks.empty()) {
		_currentIndex = -1;
		_shuffleOrder.clear();
		_shuffleCursor = -1;
		return { true, true, -1 };
	}

	auto currentChanged = false;
	if (index < _currentIndex) {
		--_currentIndex;
	} else if (index == _currentIndex) {
		currentChanged = true;
		if (_currentIndex >= int(_tracks.size())) {
			_currentIndex = int(_tracks.size()) - 1;
		}
	}
	syncShuffleCursor();
	return { true, currentChanged, _currentIndex };
}

bool QueueModel::move(int fromIndex, int toIndex) {
	const auto count = int(_tracks.size());
	if (fromIndex < 0
		|| fromIndex >= count
		|| toIndex < 0
		|| toIndex >= count
		|| fromIndex == toIndex) {
		return false;
	}
	auto moved = std::move(_tracks[fromIndex]);
	_tracks.erase(_tracks.begin() + fromIndex);
	_tracks.insert(_tracks.begin() + toIndex, std::move(moved));

	const auto remap = [&](int idx) {
		if (idx == fromIndex) {
			return toIndex;
		} else if (fromIndex < toIndex) {
			return (idx > fromIndex && idx <= toIndex) ? (idx - 1) : idx;
		} else {
			return (idx >= toIndex && idx < fromIndex) ? (idx + 1) : idx;
		}
	};
	if (_currentIndex >= 0) {
		_currentIndex = remap(_currentIndex);
	}
	for (auto &idx : _shuffleOrder) {
		idx = remap(idx);
	}
	syncShuffleCursor();
	return true;
}

bool QueueModel::setCurrentIndex(int index) {
	if (index < 0 || index >= int(_tracks.size())) {
		return false;
	}
	_currentIndex = index;
	syncShuffleCursor();
	return true;
}

void QueueModel::reshuffle(uint32_t seed) {
	_seed = seed ? seed : (_seed + 1);
	if (_seed == 0) {
		_seed = 1;
	}
	rebuildShuffle(_seed);
}

const QueueTrack *QueueModel::current() const {
	return at(_currentIndex);
}

const QueueTrack *QueueModel::at(int index) const {
	return (index >= 0 && index < int(_tracks.size()))
		? &_tracks[index]
		: nullptr;
}

int QueueModel::indexOfId(const QString &id) const {
	if (id.isEmpty()) {
		return -1;
	}
	for (auto i = 0; i < int(_tracks.size()); ++i) {
		if (_tracks[i].id == id) {
			return i;
		}
	}
	return -1;
}

bool QueueModel::updateTrack(const QueueTrack &updated) {
	auto changed = false;
	for (auto &track : _tracks) {
		if (track.id == updated.id && track.source == updated.source) {
			if (!updated.localPath.isEmpty()) {
				track.localPath = updated.localPath;
			}
			if (!updated.title.isEmpty()) {
				track.title = updated.title;
			}
			if (!updated.artist.isEmpty()) {
				track.artist = updated.artist;
			}
			if (!updated.album.isEmpty()) {
				track.album = updated.album;
			}
			if (!updated.genre.isEmpty()) {
				track.genre = updated.genre;
			}
			if (!updated.coverUrl.isEmpty()) {
				track.coverUrl = updated.coverUrl;
			}
			if (!updated.format.isEmpty()) {
				track.format = updated.format;
			}
			if (updated.durationMs > 0) {
				track.durationMs = updated.durationMs;
			}
			if (updated.fileSize > 0) {
				track.fileSize = updated.fileSize;
			}
			changed = true;
		}
	}
	return changed;
}

bool QueueModel::hasNext(QueueRepeat repeat, QueueOrder order) const {
	return nextIndex(repeat, order, true).has_value();
}

bool QueueModel::hasPrevious(QueueRepeat repeat, QueueOrder order) const {
	return previousIndex(repeat, order).has_value();
}

std::optional<int> QueueModel::nextIndex(
		QueueRepeat repeat,
		QueueOrder order,
		bool manual) const {
	const auto count = int(_tracks.size());
	if (count == 0 || _currentIndex < 0) {
		return std::nullopt;
	}
	if (!manual && repeat == QueueRepeat::One) {
		return _currentIndex;
	}
	if (order == QueueOrder::Shuffle) {
		if (_shuffleOrder.empty()) {
			return std::nullopt;
		}
		if (_shuffleCursor + 1 < int(_shuffleOrder.size())) {
			return _shuffleOrder[_shuffleCursor + 1];
		}
		if (repeat == QueueRepeat::All) {
			return _shuffleOrder[0];
		}
		return std::nullopt;
	}
	const auto delta = (order == QueueOrder::Reverse) ? -1 : 1;
	const auto candidate = _currentIndex + delta;
	if (candidate >= 0 && candidate < count) {
		return candidate;
	}
	if (repeat == QueueRepeat::All) {
		return (candidate + count) % count;
	}
	return std::nullopt;
}

std::optional<int> QueueModel::previousIndex(
		QueueRepeat repeat,
		QueueOrder order) const {
	const auto count = int(_tracks.size());
	if (count == 0 || _currentIndex < 0) {
		return std::nullopt;
	}
	if (order == QueueOrder::Shuffle) {
		if (_shuffleOrder.empty()) {
			return std::nullopt;
		}
		if (_shuffleCursor > 0) {
			return _shuffleOrder[_shuffleCursor - 1];
		}
		if (repeat == QueueRepeat::All) {
			return _shuffleOrder.back();
		}
		return std::nullopt;
	}
	const auto delta = (order == QueueOrder::Reverse) ? 1 : -1;
	const auto candidate = _currentIndex + delta;
	if (candidate >= 0 && candidate < count) {
		return candidate;
	}
	if (repeat == QueueRepeat::All) {
		return (candidate + count) % count;
	}
	return std::nullopt;
}

bool QueueModel::advanceTo(int index) {
	return setCurrentIndex(index);
}

void QueueModel::rebuildShuffle(uint32_t seed) {
	const auto count = int(_tracks.size());
	_shuffleOrder.clear();
	if (count == 0) {
		_shuffleCursor = -1;
		return;
	}
	_shuffleOrder.reserve(count);
	const auto current = std::clamp(_currentIndex, 0, count - 1);
	_shuffleOrder.push_back(current);
	std::vector<int> rest;
	rest.reserve(count - 1);
	for (auto i = 0; i < count; ++i) {
		if (i != current) {
			rest.push_back(i);
		}
	}
	std::mt19937 rng(seed);
	std::shuffle(rest.begin(), rest.end(), rng);
	_shuffleOrder.insert(_shuffleOrder.end(), rest.begin(), rest.end());
	_shuffleCursor = 0;
}

void QueueModel::syncShuffleCursor() {
	if (_currentIndex < 0 || _shuffleOrder.empty()) {
		_shuffleCursor = -1;
		return;
	}
	const auto it = std::find(
		_shuffleOrder.begin(),
		_shuffleOrder.end(),
		_currentIndex);
	if (it != _shuffleOrder.end()) {
		_shuffleCursor = int(it - _shuffleOrder.begin());
	} else {
		rebuildShuffle(_seed);
	}
}

QByteArray QueueModel::serialize(qint64 positionMs) const {
	QJsonObject root;
	root[u"v"_q] = kQueueFormatVersion;
	root[u"current"_q] = _currentIndex;
	root[u"positionMs"_q] = std::max<qint64>(0, positionMs);
	if (!_sourceName.isEmpty()) {
		root[u"sourceName"_q] = _sourceName;
	}
	QJsonArray items;
	const auto limit = std::min(int(_tracks.size()), kMaxSerializedTracks);
	for (auto i = 0; i < limit; ++i) {
		const auto &t = _tracks[i];
		QJsonObject o;
		o[u"src"_q] = SourceToString(t.source);
		o[u"id"_q] = t.id;
		if (!t.localPath.isEmpty()) {
			o[u"path"_q] = t.localPath;
		}
		if (!t.videoId.isEmpty()) {
			o[u"vid"_q] = t.videoId;
		}
		if (!t.browseId.isEmpty()) {
			o[u"bid"_q] = t.browseId;
		}
		if (t.peerId != 0) {
			o[u"peer"_q] = t.peerId;
		}
		if (t.msgId != 0) {
			o[u"msg"_q] = t.msgId;
		}
		if (t.docId != 0) {
			o[u"doc"_q] = t.docId;
		}
		if (t.accountUserId != 0) {
			o[u"uid"_q] = t.accountUserId;
		}
		if (!t.title.isEmpty()) {
			o[u"t"_q] = t.title;
		}
		if (!t.artist.isEmpty()) {
			o[u"a"_q] = t.artist;
		}
		if (!t.album.isEmpty()) {
			o[u"al"_q] = t.album;
		}
		if (!t.genre.isEmpty()) {
			o[u"g"_q] = t.genre;
		}
		if (!t.folderPath.isEmpty()) {
			o[u"dir"_q] = t.folderPath;
		}
		if (!t.sourceLabel.isEmpty()) {
			o[u"lbl"_q] = t.sourceLabel;
		}
		if (!t.coverUrl.isEmpty()) {
			o[u"cov"_q] = t.coverUrl;
		}
		if (!t.format.isEmpty()) {
			o[u"fmt"_q] = t.format;
		}
		if (t.durationMs > 0) {
			o[u"dur"_q] = t.durationMs;
		}
		if (t.fileSize > 0) {
			o[u"sz"_q] = t.fileSize;
		}
		items.append(o);
	}
	root[u"tracks"_q] = items;
	return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

std::optional<QueueModel::Restored> QueueModel::Deserialize(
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
	if (root.value(u"v"_q).toInt() != kQueueFormatVersion) {
		return std::nullopt;
	}
	const auto arr = root.value(u"tracks"_q).toArray();
	if (arr.isEmpty()) {
		return std::nullopt;
	}
	Restored result;
	result.sourceName = root.value(u"sourceName"_q).toString();
	result.positionMs = std::max<qint64>(
		0,
		root.value(u"positionMs"_q).toVariant().toLongLong());
	result.tracks.reserve(std::min(int(arr.size()), kMaxSerializedTracks));
	for (const auto &val : arr) {
		if (int(result.tracks.size()) >= kMaxSerializedTracks) {
			break;
		}
		if (!val.isObject()) {
			continue;
		}
		const auto o = val.toObject();
		const auto src = SourceFromString(o.value(u"src"_q).toString());
		const auto id = o.value(u"id"_q).toString();
		if (!src || id.isEmpty()) {
			continue;
		}
		QueueTrack t;
		t.source = *src;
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
		t.durationMs = std::max<qint64>(
			0,
			o.value(u"dur"_q).toVariant().toLongLong());
		t.fileSize = std::max<qint64>(
			0,
			o.value(u"sz"_q).toVariant().toLongLong());
		result.tracks.push_back(std::move(t));
	}
	if (result.tracks.empty()) {
		return std::nullopt;
	}
	const auto rawIdx = root.value(u"current"_q).toInt(0);
	result.currentIndex = std::clamp(
		rawIdx,
		0,
		int(result.tracks.size()) - 1);
	return result;
}

ByteRange ComputeHttpRange(
		qint64 offset,
		qint64 chunkSize,
		qint64 totalSize) {
	if (totalSize <= 0 || chunkSize <= 0) {
		return {};
	}
	const auto start = std::clamp<qint64>(offset, 0, totalSize - 1);
	const auto end = std::min<qint64>(start + chunkSize - 1, totalSize - 1);
	return { start, end };
}

qint64 ParseContentRangeTotal(const QByteArray &contentRangeHeader) {
	// Format: "bytes 0-131071/1234567" or "bytes */1234567"
	const auto slash = contentRangeHeader.lastIndexOf('/');
	if (slash < 0 || slash + 1 >= contentRangeHeader.size()) {
		return -1;
	}
	const auto tail = contentRangeHeader.mid(slash + 1).trimmed();
	if (tail == "*") {
		return -1;
	}
	auto ok = false;
	const auto total = tail.toLongLong(&ok);
	return (ok && total > 0) ? total : -1;
}

bool ShouldSkipAfterError(int consecutiveErrors, int queueSize) {
	if (queueSize <= 1 || consecutiveErrors < 0) {
		return false;
	}
	const auto limit = std::min(queueSize - 1, kMaxConsecutiveErrors);
	return consecutiveErrors < limit;
}

} // namespace MZGram::Player
