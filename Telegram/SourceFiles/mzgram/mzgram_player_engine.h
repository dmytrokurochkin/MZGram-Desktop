/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/flat_map.h"
#include "base/flat_set.h"
#include "base/timer.h"
#include "base/weak_ptr.h"
#include "data/data_audio_msg_id.h"
#include "mzgram/mzgram_player_queue_rules.h"

#include <QtCore/QPointer>
#include <QtGui/QImage>

#include <memory>
#include <optional>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;

namespace Main {
class Session;
} // namespace Main

namespace Media::Streaming {
class Loader;
} // namespace Media::Streaming

namespace MZGram::Player {

struct ExternalSystemMediaInfo {
	QString title;
	QString artist;
	crl::time durationMs = 0;
	QImage cover;
};

// Unified music playback engine & queue coordinator across Telegram chats,
// local files and YouTube Music. Drives Media::Player::Instance so all
// sources share pause, seek, speed, volume, media keys, OS media controls,
// call pausing and voice ducking without creating fake Telegram documents.
class Engine final : public base::has_weak_ptr {
public:
	using YouTubeLoaderFactory = Fn<void(
		const QueueTrack &track,
		Fn<void(std::unique_ptr<::Media::Streaming::Loader>, crl::time durationMs)> ready,
		Fn<void(QString error)> failed)>;

	[[nodiscard]] static Engine &Instance();
	static void Shutdown();

	Engine();
	~Engine();

	// Convert a live Telegram AudioMsgId into a unified QueueTrack and
	// remember its live reference (pruned automatically on session end).
	[[nodiscard]] QueueTrack trackFromTelegram(const AudioMsgId &track);
	[[nodiscard]] AudioMsgId telegramAudioId(const QueueTrack &track) const;

	// Playback entry points.
	void playTrack(QueueTrack track, const QString &sourceName = QString());
	void startRadio(QueueTrack seed, const QString &sourceName = QString());
	void playList(
		std::vector<QueueTrack> tracks,
		int startIndex = 0,
		const QString &sourceName = QString(),
		bool shuffle = false);
	void playQueueIndex(int index);

	// Queue mutations (promote active Telegram chat playlist into a unified
	// queue automatically when needed).
	void playNext(QueueTrack track);
	void addToQueue(QueueTrack track);
	void removeFromQueue(int index);
	void moveInQueue(int fromIndex, int toIndex);
	void clearQueue();
	void clearUpNext();

	// State queries.
	[[nodiscard]] bool hasCustomQueue() const {
		return _customQueueActive;
	}
	[[nodiscard]] bool radioMode() const {
		return _radioMode;
	}
	[[nodiscard]] const QueueModel &queue() const {
		return _queue;
	}
	[[nodiscard]] std::optional<QueueTrack> currentTrack() const;
	[[nodiscard]] std::optional<QueueTrack> trackForAudioId(
		const AudioMsgId &id) const;
	[[nodiscard]] AudioMsgId activeExternalId() const {
		return _activeExternalId;
	}
	[[nodiscard]] QImage currentExternalCover() const {
		return _activeExternalCover;
	}
	[[nodiscard]] QString currentExternalLyrics() const {
		return _activeExternalLyrics;
	}
	[[nodiscard]] ExternalSystemMediaInfo systemMediaInfo() const;

	// Hooks called by Media::Player::Instance.
	[[nodiscard]] bool handlesSongQueue() const {
		return _customQueueActive && !_queue.empty();
	}
	[[nodiscard]] bool nextAvailable() const;
	[[nodiscard]] bool previousAvailable() const;
	bool next(bool autonext);
	bool previous();
	void onTelegramPlayDirect(const AudioMsgId &id);
	void onExternalStreamingError(const QString &overrideMessage = QString());
	void onSongStopped();

	// Stage 4 YouTube streaming registration & radio auto-continuation hook.
	using RadioFetcher = Fn<void(
		const QueueTrack &seed,
		Fn<void(std::vector<QueueTrack>)> done)>;
	void setYouTubeLoaderFactory(YouTubeLoaderFactory factory);
	void setRadioAutoExtend(RadioFetcher callback);

	// Persistence across restarts (restores paused at saved position).
	void restoreSavedQueue(not_null<Main::Session*> session);
	void restoreSavedQueueFromDisk();
	[[nodiscard]] bool hasPendingRestore() const {
		return _pendingRestoreStart;
	}
	[[nodiscard]] crl::time pendingRestorePositionMs() const {
		return _pendingRestorePositionMs;
	}
	bool resumePendingRestore();
	// Play after an error or after the end of the queue.
	bool restartStoppedTrack();
	void saveStateNow();

	// Update metadata in active track & queue (e.g. after download completes).
	void updateTrackMetadata(const QueueTrack &updated);

	[[nodiscard]] rpl::producer<> queueChanges() const {
		return _queueChanges.events();
	}
	[[nodiscard]] rpl::producer<> metadataChanges() const {
		return _metadataChanges.events();
	}
	[[nodiscard]] rpl::producer<QString> errors() const {
		return _errors.events();
	}

private:
	void ensureSubscribed();
	void promoteChatQueueIfNeeded();
	void maybePrefetchRadio();
	void applyRadioTracks(
		uint64_t token,
		std::vector<QueueTrack> incoming);
	void startCurrentTrack(
		crl::time startPosition = 0,
		bool startPaused = false);
	void startLocalTrack(
		const QueueTrack &track,
		const QString &filePath,
		crl::time startPosition,
		bool startPaused);
	void startYouTubeTrack(
		const QueueTrack &track,
		crl::time startPosition,
		bool startPaused);
	void startTelegramTrack(
		const QueueTrack &track,
		crl::time startPosition,
		bool startPaused);
	void requestTelegramTrack(
		const QueueTrack &track,
		crl::time startPosition,
		bool startPaused,
		crl::time deadline);
	void playResolvedTelegramTrack(
		const AudioMsgId &audioId,
		const QueueTrack &track,
		crl::time startPosition,
		bool startPaused);
	void probeExternalMetadataAsync(
		const AudioMsgId &id,
		const QueueTrack &track);
	void rememberTelegram(const QString &id, const AudioMsgId &audioId);
	void subscribeSession(not_null<Main::Session*> session);
	[[nodiscard]] Main::Session *sessionForAccount(
		qint64 accountUserId) const;
	[[nodiscard]] AudioMsgId resolveTelegramTrack(
		const QueueTrack &track) const;
	[[nodiscard]] QueueRepeat currentRepeat() const;
	[[nodiscard]] QueueOrder currentOrder() const;
	[[nodiscard]] crl::time currentPlaybackPositionMs() const;
	[[nodiscard]] QString stateFilePath() const;
	void emitError(const QString &message);
	void scheduleSave();

	QueueModel _queue;
	bool _customQueueActive = false;
	bool _internalTransition = false;
	bool _subscribed = false;
	bool _restoredOnce = false;
	bool _pendingRestoreStart = false;
	crl::time _pendingRestorePositionMs = 0;
	bool _radioMode = false;
	bool _radioFetchInFlight = false;
	bool _radioPendingAutoContinue = false;
	uint64_t _radioSessionToken = 0;
	int _consecutiveErrors = 0;
	int _youtubeRequestToken = 0;
	bool _startInFlight = false; // The track is not playing yet.
	bool _stoppedByError = false;
	QString _lastPlayedId; // Where to go on from after an error.
	crl::time _lastPlayedPosition = 0;
	QString _statsTrackId;
	bool _statsRecorded = false;

	AudioMsgId _activeExternalId;
	std::optional<QueueTrack> _activeExternalTrack;
	QImage _activeExternalCover;
	QString _activeExternalLyrics;
	std::shared_ptr<QNetworkAccessManager> _coverNetwork;
	QPointer<QNetworkReply> _activeCoverReply;

	base::flat_map<QString, AudioMsgId> _telegramTracks;
	base::flat_set<not_null<Main::Session*>> _sessions;
	Main::Session *_primarySession = nullptr;

	YouTubeLoaderFactory _youtubeLoaderFactory;
	RadioFetcher _radioAutoExtend;

	base::Timer _saveTimer;
	crl::time _lastPeriodicSave = 0;
	QString _lastErrorMessage;
	crl::time _lastErrorAt = 0;

	rpl::event_stream<> _queueChanges;
	rpl::event_stream<> _metadataChanges;
	rpl::event_stream<QString> _errors;
	rpl::lifetime _lifetime;

};

// Small free-function hooks for Media::Player::Instance and
// SystemMediaControlsManager so Telegram files only need a minimal include.
[[nodiscard]] bool EngineHandlesSongQueue();
[[nodiscard]] bool EngineNextAvailable();
[[nodiscard]] bool EnginePreviousAvailable();
bool EngineNext(bool autonext);
bool EnginePrevious();
bool EngineResumePending();
void EngineOnTelegramPlayDirect(const AudioMsgId &id);
void EngineOnExternalStreamingError();
void EngineOnSongStopped();
void EngineShutdown();
[[nodiscard]] ExternalSystemMediaInfo EngineSystemMediaInfo();
[[nodiscard]] rpl::producer<> EngineMetadataChanges();

} // namespace MZGram::Player
