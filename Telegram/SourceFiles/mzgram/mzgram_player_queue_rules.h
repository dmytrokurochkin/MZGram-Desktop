/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>

#include <cstdint>
#include <optional>
#include <vector>

namespace MZGram::Player {

// Unified track representation and queue state machine for all music sources
// (Telegram chats, local files, YouTube Music). Kept free of app/UI
// dependencies so mzgram_tests verifies every queue, shuffle, repeat,
// persistence and HTTP Range rule directly.

enum class TrackSource {
	Telegram,
	Local,
	YouTube,
};

enum class QueueOrder {
	Default,
	Shuffle,
	Reverse,
};

enum class QueueRepeat {
	None,
	One,
	All,
};

struct QueueTrack {
	TrackSource source = TrackSource::Local;
	QString id;
	QString localPath;
	QString videoId;
	QString browseId;
	qint64 peerId = 0;
	qint64 msgId = 0;
	qint64 docId = 0;
	qint64 accountUserId = 0;
	QString title;
	QString artist;
	QString album;
	QString genre;
	QString folderPath;
	QString sourceLabel;
	QString coverUrl;
	QString format;
	qint64 durationMs = 0;
	qint64 fileSize = 0;

	[[nodiscard]] bool valid() const {
		return !id.isEmpty();
	}
	[[nodiscard]] bool isLocal() const {
		return source == TrackSource::Local;
	}
	[[nodiscard]] bool isTelegram() const {
		return source == TrackSource::Telegram;
	}
	[[nodiscard]] bool isYouTube() const {
		return source == TrackSource::YouTube;
	}
	[[nodiscard]] QString displayTitle() const;
	[[nodiscard]] QString displayArtist() const;

	friend inline bool operator==(const QueueTrack &a, const QueueTrack &b) {
		return (a.source == b.source) && (a.id == b.id);
	}
	friend inline bool operator!=(const QueueTrack &a, const QueueTrack &b) {
		return !(a == b);
	}
};

[[nodiscard]] QString MakeLocalTrackId(const QString &path);
[[nodiscard]] QString MakeYouTubeTrackId(const QString &videoId);
[[nodiscard]] QString MakeTelegramTrackId(
	qint64 peerId,
	qint64 msgId,
	qint64 docId);

// Splits "03. Artist - Title" when metadata lacks an artist tag.
struct ParsedFileName {
	QString title;
	QString artist;
};
[[nodiscard]] ParsedFileName ParseArtistTitleFromFileName(
	const QString &fileName);

class QueueModel final {
public:
	struct RemoveResult {
		bool removed = false;
		bool currentChanged = false;
		int newCurrentIndex = -1;
	};
	struct Restored {
		std::vector<QueueTrack> tracks;
		int currentIndex = -1;
		qint64 positionMs = 0;
		QString sourceName;
	};

	void setQueue(
		std::vector<QueueTrack> tracks,
		int startIndex = 0,
		const QString &sourceName = QString(),
		uint32_t shuffleSeed = 0);
	void clear();
	void clearUpNext();

	// Inserts right after the current track (or at 0 when empty).
	// Returns the inserted index.
	int playNext(QueueTrack track);
	// Appends at the end of the queue. Returns the inserted index.
	int addToQueue(QueueTrack track);
	RemoveResult removeAt(int index);
	bool move(int fromIndex, int toIndex);

	bool setCurrentIndex(int index);
	void reshuffle(uint32_t seed);

	[[nodiscard]] bool empty() const {
		return _tracks.empty();
	}
	[[nodiscard]] int size() const {
		return int(_tracks.size());
	}
	[[nodiscard]] int currentIndex() const {
		return _currentIndex;
	}
	[[nodiscard]] const QString &sourceName() const {
		return _sourceName;
	}
	void setSourceName(const QString &name) {
		_sourceName = name;
	}
	[[nodiscard]] const std::vector<QueueTrack> &tracks() const {
		return _tracks;
	}
	[[nodiscard]] const QueueTrack *current() const;
	[[nodiscard]] const QueueTrack *at(int index) const;
	[[nodiscard]] int indexOfId(const QString &id) const;
	[[nodiscard]] const std::vector<int> &shuffleOrder() const {
		return _shuffleOrder;
	}

	// Updates metadata of any matching track in the queue (e.g. after probe
	// or download finishes). Returns true if any track changed.
	bool updateTrack(const QueueTrack &updated);

	[[nodiscard]] bool hasNext(QueueRepeat repeat, QueueOrder order) const;
	[[nodiscard]] bool hasPrevious(
		QueueRepeat repeat,
		QueueOrder order) const;
	[[nodiscard]] std::optional<int> nextIndex(
		QueueRepeat repeat,
		QueueOrder order,
		bool manual) const;
	[[nodiscard]] std::optional<int> previousIndex(
		QueueRepeat repeat,
		QueueOrder order) const;
	bool advanceTo(int index);

	[[nodiscard]] QByteArray serialize(qint64 positionMs) const;
	[[nodiscard]] static std::optional<Restored> Deserialize(
		const QByteArray &json);

private:
	void rebuildShuffle(uint32_t seed);
	void syncShuffleCursor();

	std::vector<QueueTrack> _tracks;
	int _currentIndex = -1;
	QString _sourceName;
	std::vector<int> _shuffleOrder;
	int _shuffleCursor = -1;
	uint32_t _seed = 1;

};

// HTTP Range helpers for streaming loaders (YouTube and remote audio).
struct ByteRange {
	qint64 start = 0;
	qint64 end = 0; // Inclusive, matching HTTP Range header.

	friend inline bool operator==(ByteRange a, ByteRange b) {
		return (a.start == b.start) && (a.end == b.end);
	}
};

[[nodiscard]] ByteRange ComputeHttpRange(
	qint64 offset,
	qint64 chunkSize,
	qint64 totalSize);
[[nodiscard]] qint64 ParseContentRangeTotal(
	const QByteArray &contentRangeHeader);

// Guards against infinite skip loops when many consecutive files are missing
// or corrupted.
[[nodiscard]] bool ShouldSkipAfterError(int consecutiveErrors, int queueSize);

} // namespace MZGram::Player
