/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/weak_ptr.h"
#include "data/data_audio_msg_id.h"
#include "mtproto/sender.h"
#include "mzgram/mzgram_player_lyrics.h"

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
// services and to the search of covers.
class TrackInfo final {
public:
	TrackInfo();
	~TrackInfo();

	void setTrack(const AudioMsgId &track);
	void retryLyrics();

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
	struct Search {
		TrackQuery query;
		std::array<std::optional<Lyrics>, kLyricsSources> answers;
		std::array<bool, kLyricsSources> ready = {};
		bool failed = false;
	};

	void clear();
	void checkThumbnail();
	void setCover(QImage cover);

	void loadTags();
	void loadHead(Data::FileOrigin origin);
	void headPartLoaded(const ::Media::Streaming::LoadedPart &part);
	void readTags(QString path, QByteArray bytes);
	void tagsReady(TrackTags tags);

	void findCover();
	void loadAlbumCover(int offset);
	void findCoverOnline();
	void readCover(QByteArray bytes, Fn<void(QImage)> done);
	void finishCover();

	void findLyrics();
	void askLyrics(LyricsSource source);
	void lyricsAnswered(LyricsSource source, const Answer &answer);
	void searchLrclib();
	void checkSearch();
	void setLyrics(LyricsState state, std::shared_ptr<const Lyrics> lyrics);

	void fetch(const QUrl &url, Fn<void(const Answer&)> done);
	[[nodiscard]] TrackQuery query() const;

	AudioMsgId _track;
	std::shared_ptr<Data::DocumentMedia> _media;
	std::unique_ptr<::Media::Streaming::Loader> _loader;
	std::unique_ptr<MTP::Sender> _api;
	const std::unique_ptr<QNetworkAccessManager> _network;
	QByteArray _head;
	QByteArray _albumCover;

	QImage _cover;
	bool _coverFound = false; // Only the thumbnail otherwise.
	bool _tagsReady = false;

	std::shared_ptr<const Lyrics> _fileLyrics;
	std::shared_ptr<const Lyrics> _lyrics;
	LyricsState _lyricsState = LyricsState::Loading;
	std::optional<Search> _search;

	rpl::event_stream<> _coverChanges;
	rpl::event_stream<> _lyricsChanges;
	base::has_weak_ptr _guard; // Of everything started for the track.
	rpl::lifetime _trackLifetime;
	rpl::lifetime _lifetime;

};

} // namespace MZGram::Player
