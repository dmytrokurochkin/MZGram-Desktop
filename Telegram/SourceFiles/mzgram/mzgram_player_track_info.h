/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/flat_set.h"
#include "base/timer.h"
#include "base/weak_ptr.h"
#include "data/data_audio_msg_id.h"
#include "data/data_types.h"
#include "mtproto/sender.h"
#include "mzgram/mzgram_player_lyrics.h"
#include "mzgram/mzgram_player_queue_rules.h"

#include <array>

class QNetworkAccessManager;

namespace Data {
class DocumentMedia;
struct FileOrigin;
} // namespace Data

namespace Media::Streaming {
class Loader;
struct LoadedPart;
} // namespace Media::Streaming

namespace MZGram::Player {

struct TrackTags {
	QImage cover;
	QString lyrics;
};

enum class LyricsState {
	Loading,
	Ready,
	Instrumental,
	Offer, // Nothing in the file, the online search is off.
	NotFound,
	Failed,
};

// The large cover and the lyrics of a track. They come from the tags of the
// file, then the cover from Telegram's album covers. Only with the online
// search on, the title, the artist and the duration go to the lyrics
// services and to the search of covers. A cover that stays small is made
// larger with sharp edges.
class TrackInfo final {
public:
	// One for all who show or prepare the same file, use only this.
	[[nodiscard]] static std::shared_ptr<TrackInfo> For(
		const AudioMsgId &track);

	explicit TrackInfo(const AudioMsgId &track);
	~TrackInfo();

	// Zero after the session of the file has ended.
	[[nodiscard]] DocumentId id() const;

	// The track is played, not only prepared: no limits.
	void setUrgent();
	void retryLyrics();

	// Something is still being loaded.
	[[nodiscard]] bool busy() const;
	// The search of covers was asked too often, it is worth to come later.
	[[nodiscard]] bool coverDelayed() const {
		return _coverDelayed;
	}
	[[nodiscard]] rpl::producer<> progress() const {
		return _progress.events();
	}

	// A square of any size, null when there is none (yet).
	[[nodiscard]] const QImage &cover() const {
		return _cover;
	}
	[[nodiscard]] rpl::producer<> coverChanges() const {
		return _coverChanges.events();
	}

	[[nodiscard]] LyricsState lyricsState() const {
		return _lyricsState;
	}
	// Not null only in the Ready state.
	[[nodiscard]] std::shared_ptr<const Lyrics> lyrics() const {
		return _lyrics;
	}
	[[nodiscard]] rpl::producer<> lyricsChanges() const {
		return _lyricsChanges.events();
	}

private:
	struct Answer {
		QByteArray bytes;
		int status = 0;
		bool failed = false; // No answer at all or an error of the server.
	};
	enum class Tags {
		Loading,
		Paused, // Too large to be read in advance.
		Ready,
	};
	struct Search {
		TrackQuery query;
		int id = 0;
		std::array<QByteArray, kLyricsSources> bytes;
		std::array<std::optional<Lyrics>, kLyricsSources> answers;
		std::array<bool, kLyricsSources> ready = {};
		bool failed = false;
	};

	void start();
	void startExternal();
	void clear();
	void checkThumbnail();
	void setCover(QImage cover);
	void publishCover(QImage cover);

	void loadTags();
	void loadHead(Data::FileOrigin origin);
	void headPartLoaded(const ::Media::Streaming::LoadedPart &part);
	void readTags(QString path, QByteArray bytes);
	void tagsReady(TrackTags tags);

	void findCover();
	void loadAlbumCover(int offset);
	void albumCoverAnswered();
	void findCoverOnline();
	void askCover();
	void readCover(QByteArray bytes, Fn<void(QImage)> done);
	void finishCover();
	void stopCover(); // Not found now, may be found later.

	void findLyrics();
	void startSearch();
	void askLyrics(LyricsSource source);
	void lyricsAnswered(LyricsSource source, const Answer &answer);
	void searchLrclib();
	void checkSearch();
	void setLyrics(LyricsState state, std::shared_ptr<const Lyrics> lyrics);

	void fetch(const QUrl &url, Fn<void(const Answer&)> done);
	[[nodiscard]] TrackQuery query() const;

	AudioMsgId _track;
	std::optional<QueueTrack> _externalTrack;
	std::shared_ptr<Data::DocumentMedia> _media;
	std::unique_ptr<::Media::Streaming::Loader> _loader;
	std::unique_ptr<MTP::Sender> _api;
	const std::shared_ptr<QNetworkAccessManager> _network;
	QByteArray _head;
	QByteArray _albumCover;
	std::shared_ptr<void> _albumCoverSlot; // One of a few at once.

	QImage _cover;
	QImage _original; // The same before it was made larger.
	int _coverSide = 0; // Of the original.
	int _coverId = 0;
	bool _coverPreparing = false;
	bool _coverSearching = false;
	bool _coverDelayed = false;
	bool _coverFound = false; // Only the thumbnail otherwise.
	bool _albumCoverAsked = false;
	bool _urgent = false;
	Tags _tags = Tags::Loading;

	std::shared_ptr<const Lyrics> _fileLyrics;
	std::shared_ptr<const Lyrics> _lyrics;
	LyricsState _lyricsState = LyricsState::Loading;
	std::optional<Search> _search;
	int _searchId = 0;

	rpl::event_stream<> _coverChanges;
	rpl::event_stream<> _lyricsChanges;
	rpl::event_stream<> _progress;
	base::has_weak_ptr _guard; // Of everything started for the track.
	rpl::lifetime _trackLifetime;

};

// For the lists and the bar: the covers found for the files Telegram has no
// thumbnail of. Null when there is none (yet).
[[nodiscard]] QImage SmallCover(DocumentId id);
[[nodiscard]] rpl::producer<DocumentId> SmallCoverChanges();

// Loads the covers and the lyrics before the user opens the tracks, a few
// at a time.
class Preloader final : public base::has_weak_ptr {
public:
	Preloader();
	~Preloader();

	// Instead of the ones that still wait, the first are the first.
	void setTracks(std::vector<AudioMsgId> tracks);

private:
	void clear();
	void enqueue();
	void check();
	void scheduleCheck();

	std::vector<AudioMsgId> _tracks;
	std::vector<AudioMsgId> _waiting;
	std::vector<std::shared_ptr<TrackInfo>> _active;
	base::flat_set<DocumentId> _done;
	base::Timer _laterTimer;
	bool _checkScheduled = false;
	rpl::lifetime _sessionsLifetime;
	rpl::lifetime _activeLifetime;
	rpl::lifetime _lifetime;

};

} // namespace MZGram::Player
