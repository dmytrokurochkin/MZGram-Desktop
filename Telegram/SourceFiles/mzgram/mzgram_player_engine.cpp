/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_engine.h"

#include "apiwrap.h"
#include "base/call_delayed.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "media/audio/media_audio.h"
#include "media/media_common.h"
#include "media/player/media_player_instance.h"
#include "media/streaming/media_streaming_document.h"
#include "media/streaming/media_streaming_loader_local.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_options.h"
#include "mzgram/mzgram_player_downloads.h"
#include "mzgram/mzgram_player_ffmpeg.h"
#include "mzgram/mzgram_player_stats.h"
#include "mzgram/mzgram_player_library.h"
#include "mzgram/mzgram_player_rules.h"
#include "mzgram/mzgram_player_youtube.h"
#include "ui/image/image_prepare.h"
#include "ui/text/format_song_document_name.h"

#include <crl/crl_async.h>
#include <crl/crl_on_main.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace MZGram::Player {
namespace {

constexpr auto kSong = AudioMsgId::Type::Song;
constexpr auto kSaveDelay = crl::time(1500);
constexpr auto kPeriodicSaveInterval = crl::time(10000);
constexpr auto kMaxCoverDim = 1000;
constexpr auto kTelegramStartTimeout = crl::time(15000);
constexpr auto kTelegramPeerCheckDelay = crl::time(500);

std::unique_ptr<Engine> SingleEngine;

[[nodiscard]] QueueRepeat ToQueueRepeat(::Media::RepeatMode mode) {
	switch (mode) {
	case ::Media::RepeatMode::None: return QueueRepeat::None;
	case ::Media::RepeatMode::One: return QueueRepeat::One;
	case ::Media::RepeatMode::All: return QueueRepeat::All;
	}
	return QueueRepeat::None;
}

[[nodiscard]] QueueOrder ToQueueOrder(::Media::OrderMode mode) {
	switch (mode) {
	case ::Media::OrderMode::Default: return QueueOrder::Default;
	case ::Media::OrderMode::Shuffle: return QueueOrder::Shuffle;
	case ::Media::OrderMode::Reverse: return QueueOrder::Reverse;
	}
	return QueueOrder::Default;
}

[[nodiscard]] QImage DecodeSquareCover(const QByteArray &bytes) {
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
	if (side > kMaxCoverDim) {
		img = img.scaled(
			kMaxCoverDim,
			kMaxCoverDim,
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation);
	}
	img.setDevicePixelRatio(1.);
	return std::move(img).convertToFormat(
		QImage::Format_ARGB32_Premultiplied);
}

} // namespace

Engine &Engine::Instance() {
	if (!SingleEngine) {
		SingleEngine = std::make_unique<Engine>();
	}
	return *SingleEngine;
}

void Engine::Shutdown() {
	if (SingleEngine) {
		SingleEngine->saveStateNow();
		SingleEngine.reset();
	}
	DownloadManager::Shutdown();
	ListeningStats::Shutdown();
	YouTubeClient::Shutdown();
	Library::Shutdown();
}

Engine::Engine()
: _saveTimer([=] { saveStateNow(); }) {
}

Engine::~Engine() {
	if (_activeCoverReply) {
		_activeCoverReply->disconnect();
		_activeCoverReply->abort();
		_activeCoverReply->deleteLater();
		_activeCoverReply = nullptr;
	}
	_coverNetwork.reset();
}

void Engine::ensureSubscribed() {
	if (_subscribed || !Core::IsAppLaunched()) {
		return;
	}
	_subscribed = true;
	YouTubeClient::Instance().attachToEngine();
	Core::App().settings().playerOrderModeChanges(
	) | rpl::on_next([=](::Media::OrderMode mode) {
		if (mode == ::Media::OrderMode::Shuffle && _customQueueActive) {
			_queue.reshuffle(uint32_t(crl::now() & 0xFFFFFFFFu));
			_queueChanges.fire({});
		}
	}, _lifetime);

	::Media::Player::instance()->updatedNotifier(
	) | rpl::on_next([=](const ::Media::Player::TrackState &state) {
		if (state.id.type() != kSong) {
			return;
		}
		if (state.state == ::Media::Player::State::Playing) {
			_consecutiveErrors = 0;
			const auto now = crl::now();
			if (_customQueueActive
				&& (now - _lastPeriodicSave >= kPeriodicSaveInterval)) {
				_lastPeriodicSave = now;
				scheduleSave();
			}
			if (state.frequency > 0) {
				if (const auto track = trackForAudioId(state.id)) {
					if (track->id == _lastPlayedId) {
						_lastPlayedPosition = crl::time(
							(state.position * 1000) / state.frequency);
					}
					if (_statsTrackId != track->id) {
						_statsTrackId = track->id;
						_statsRecorded = false;
					}
					const auto posSec = state.position / state.frequency;
					const auto lenSec = (state.length > 0)
						? (state.length / state.frequency)
						: (track->durationMs / 1000);
					if (!_statsRecorded
						&& (posSec >= 15
							|| (lenSec > 0 && posSec >= 5 && posSec * 2 >= lenSec))) {
						_statsRecorded = true;
						ListeningStats::Instance().recordPlay(
							*track,
							int(std::max<qint64>(posSec, lenSec)));
					}
				}
			}
		} else if (::Media::Player::IsPaused(state.state)
			&& _customQueueActive) {
			_radioPendingAutoContinue = false;
			scheduleSave();
		}
	}, _lifetime);
}

QueueTrack Engine::trackFromTelegram(const AudioMsgId &track) {
	QueueTrack result;
	const auto doc = track.audio();
	if (!doc) {
		if (const auto existing = trackForAudioId(track)) {
			return *existing;
		}
		return result;
	}
	const auto contextId = track.contextId();
	result.source = TrackSource::Telegram;
	result.peerId = qint64(contextId.peer.value);
	result.msgId = qint64(contextId.msg.bare);
	result.docId = qint64(doc->id);
	result.accountUserId = qint64(doc->session().userId().bare);
	result.id = MakeTelegramTrackId(result.peerId, result.msgId, result.docId);
	const auto composed = Ui::Text::FormatSongNameFor(doc).composedName();
	result.title = composed.title;
	result.artist = composed.performer;
	result.durationMs = std::max<qint64>(0, doc->duration());
	result.fileSize = doc->size;
	result.format = AudioFormat(doc->filename(), doc->mimeString());
	if (const auto item = contextId ? doc->owner().message(contextId) : nullptr) {
		const auto peer = item->history()->peer;
		result.sourceLabel = peer->isSelf()
			? TrNow("player_saved")
			: peer->name();
	}
	rememberTelegram(result.id, track);
	return result;
}

AudioMsgId Engine::telegramAudioId(const QueueTrack &track) const {
	if (!track.isTelegram()) {
		return AudioMsgId();
	}
	return resolveTelegramTrack(track);
}

void Engine::rememberTelegram(const QString &id, const AudioMsgId &audioId) {
	const auto doc = audioId.audio();
	if (!doc || id.isEmpty()) {
		return;
	}
	subscribeSession(&doc->session());
	_telegramTracks[id] = audioId;
}

void Engine::subscribeSession(not_null<Main::Session*> session) {
	if (!_primarySession) {
		_primarySession = session.get();
	}
	if (!_sessions.emplace(session).second) {
		return;
	}
	session->account().sessionChanges(
	) | rpl::on_next([=] {
		for (auto it = _telegramTracks.begin(); it != _telegramTracks.end();) {
			const auto doc = it->second.audio();
			if (!doc || &doc->session() == session.get()) {
				it = _telegramTracks.erase(it);
			} else {
				++it;
			}
		}
		_sessions.remove(session);
		if (_primarySession == session.get()) {
			_primarySession = _sessions.empty()
				? nullptr
				: (*_sessions.begin()).get();
		}
	}, _lifetime);
}

Main::Session *Engine::sessionForAccount(qint64 accountUserId) const {
	if (accountUserId != 0) {
		for (const auto &session : _sessions) {
			if (qint64(session->userId().bare) == accountUserId) {
				return session.get();
			}
		}
		if (Core::IsAppLaunched()) {
			for (const auto &[index, account] : Core::App().domain().accounts()) {
				if (account && account->sessionExists()) {
					auto *session = &account->session();
					if (qint64(session->userId().bare) == accountUserId) {
						return session;
					}
				}
			}
		}
		return nullptr;
	}
	return _primarySession;
}

AudioMsgId Engine::resolveTelegramTrack(const QueueTrack &track) const {
	if (const auto it = _telegramTracks.find(track.id);
		it != _telegramTracks.end()) {
		const auto doc = it->second.audio();
		if (doc
			&& (track.accountUserId == 0
				|| qint64(doc->session().userId().bare) == track.accountUserId)) {
			return it->second;
		}
	}
	auto *session = sessionForAccount(track.accountUserId);
	if (!session || track.peerId == 0 || track.msgId == 0) {
		return AudioMsgId();
	}
	const auto fullId = FullMsgId(
		PeerId(uint64(track.peerId)),
		MsgId(track.msgId));
	const auto item = session->data().message(fullId);
	const auto media = item ? item->media() : nullptr;
	const auto doc = media ? media->document() : nullptr;
	if (doc && doc->isSong()) {
		return AudioMsgId(doc, fullId);
	}
	return AudioMsgId();
}

void Engine::playTrack(QueueTrack track, const QString &sourceName) {
	if (!track.valid()) {
		return;
	}
	playList({ std::move(track) }, 0, sourceName, false);
}

void Engine::startRadio(QueueTrack seed, const QString &sourceName) {
	if (!seed.valid() || !seed.isYouTube()) {
		return;
	}
	playList({ std::move(seed) }, 0, sourceName, false);
	_radioMode = true;
	_radioFetchInFlight = false;
	_radioPendingAutoContinue = false;
	maybePrefetchRadio();
}

void Engine::playList(
		std::vector<QueueTrack> tracks,
		int startIndex,
		const QString &sourceName,
		bool shuffle) {
	ensureSubscribed();
	if (tracks.empty()) {
		return;
	}
	if (shuffle) {
		Core::App().settings().setPlayerOrderMode(::Media::OrderMode::Shuffle);
		Core::App().saveSettingsDelayed();
	}
	_customQueueActive = true;
	_pendingRestoreStart = false;
	_pendingRestorePositionMs = 0;
	_radioMode = false;
	_radioFetchInFlight = false;
	_radioPendingAutoContinue = false;
	++_radioSessionToken;
	_consecutiveErrors = 0;
	_queue.setQueue(
		std::move(tracks),
		startIndex,
		sourceName,
		uint32_t(crl::now() & 0xFFFFFFFFu));
	startCurrentTrack(0, false);
	_queueChanges.fire({});
	scheduleSave();
}

void Engine::playQueueIndex(int index) {
	ensureSubscribed();
	if (!_customQueueActive) {
		promoteChatQueueIfNeeded();
	}
	if (!_queue.setCurrentIndex(index)) {
		return;
	}
	_pendingRestoreStart = false;
	_pendingRestorePositionMs = 0;
	_consecutiveErrors = 0;
	startCurrentTrack(0, false);
	_queueChanges.fire({});
	scheduleSave();
}

void Engine::promoteChatQueueIfNeeded() {
	if (_customQueueActive && !_queue.empty()) {
		return;
	}
	const auto instance = ::Media::Player::instance();
	const auto current = instance->current(kSong);
	if (!current) {
		return;
	}
	const auto chatQueue = instance->queue(kSong);
	auto tracks = std::vector<QueueTrack>();
	tracks.reserve(chatQueue.tracks.size());
	auto currentIndex = 0;
	for (const auto &audioId : chatQueue.tracks) {
		auto t = trackFromTelegram(audioId);
		if (!t.valid()) {
			continue;
		}
		if (audioId.audio() == current.audio()
			&& audioId.contextId() == current.contextId()) {
			currentIndex = int(tracks.size());
		}
		tracks.push_back(std::move(t));
	}
	if (!tracks.empty()) {
		const auto label = tracks[currentIndex].sourceLabel;
		_queue.setQueue(
			std::move(tracks),
			currentIndex,
			label,
			uint32_t(crl::now() & 0xFFFFFFFFu));
		_customQueueActive = true;
	}
}

void Engine::playNext(QueueTrack track) {
	ensureSubscribed();
	if (!track.valid()) {
		return;
	}
	promoteChatQueueIfNeeded();
	const auto wasEmpty = _queue.empty();
	_customQueueActive = true;
	_queue.playNext(std::move(track));
	if (wasEmpty) {
		startCurrentTrack(0, false);
	}
	_queueChanges.fire({});
	scheduleSave();
}

void Engine::addToQueue(QueueTrack track) {
	ensureSubscribed();
	if (!track.valid()) {
		return;
	}
	promoteChatQueueIfNeeded();
	const auto wasEmpty = _queue.empty();
	_customQueueActive = true;
	_queue.addToQueue(std::move(track));
	if (wasEmpty) {
		startCurrentTrack(0, false);
	}
	_queueChanges.fire({});
	scheduleSave();
}

void Engine::removeFromQueue(int index) {
	ensureSubscribed();
	promoteChatQueueIfNeeded();
	const auto result = _queue.removeAt(index);
	if (!result.removed) {
		return;
	}
	if (result.currentChanged) {
		if (result.newCurrentIndex >= 0) {
			startCurrentTrack(0, false);
		} else {
			_customQueueActive = false;
			_activeExternalId = AudioMsgId();
			_activeExternalTrack = std::nullopt;
			_activeExternalCover = QImage();
			_activeExternalLyrics.clear();
			::Media::Player::instance()->stop(kSong);
		}
	}
	_queueChanges.fire({});
	scheduleSave();
}

void Engine::moveInQueue(int fromIndex, int toIndex) {
	ensureSubscribed();
	promoteChatQueueIfNeeded();
	if (_queue.move(fromIndex, toIndex)) {
		_queueChanges.fire({});
		scheduleSave();
	}
}

void Engine::clearQueue() {
	++_youtubeRequestToken;
	_startInFlight = false;
	_stoppedByError = false;
	++_radioSessionToken;
	_queue.clear();
	_customQueueActive = false;
	_pendingRestoreStart = false;
	_pendingRestorePositionMs = 0;
	_radioMode = false;
	_radioFetchInFlight = false;
	_radioPendingAutoContinue = false;
	_activeExternalId = AudioMsgId();
	_activeExternalTrack = std::nullopt;
	_activeExternalCover = QImage();
	_activeExternalLyrics.clear();
	if (_activeCoverReply) {
		_activeCoverReply->disconnect();
		_activeCoverReply->abort();
		_activeCoverReply->deleteLater();
		_activeCoverReply = nullptr;
	}
	::Media::Player::instance()->stopAndClose();
	_queueChanges.fire({});
	saveStateNow();
}

void Engine::clearUpNext() {
	promoteChatQueueIfNeeded();
	_queue.clearUpNext();
	_queueChanges.fire({});
	scheduleSave();
}

std::optional<QueueTrack> Engine::currentTrack() const {
	if (_customQueueActive) {
		if (const auto *cur = _queue.current()) {
			return *cur;
		}
	}
	if (_activeExternalTrack) {
		return _activeExternalTrack;
	}
	const auto current = ::Media::Player::instance()->current(kSong);
	if (current.audio()) {
		return const_cast<Engine*>(this)->trackFromTelegram(current);
	}
	return std::nullopt;
}

std::optional<QueueTrack> Engine::trackForAudioId(
		const AudioMsgId &id) const {
	if (!id) {
		if (_pendingRestoreStart && _activeExternalTrack) {
			return _activeExternalTrack;
		}
		return std::nullopt;
	}
	if (!id.audio()) {
		if (_activeExternalTrack
			&& id.externalPlayId() != 0
			&& id.externalPlayId() == _activeExternalId.externalPlayId()) {
			return _activeExternalTrack;
		}
		if (_activeExternalTrack && id.type() == kSong) {
			return _activeExternalTrack;
		}
		return std::nullopt;
	}
	return const_cast<Engine*>(this)->trackFromTelegram(id);
}

ExternalSystemMediaInfo Engine::systemMediaInfo() const {
	ExternalSystemMediaInfo info;
	if (const auto track = currentTrack()) {
		info.title = track->displayTitle();
		info.artist = track->displayArtist();
		info.durationMs = track->durationMs;
		info.cover = _activeExternalCover;
	}
	return info;
}

QueueRepeat Engine::currentRepeat() const {
	return ToQueueRepeat(Core::App().settings().playerRepeatMode());
}

QueueOrder Engine::currentOrder() const {
	return ToQueueOrder(Core::App().settings().playerOrderMode());
}

bool Engine::nextAvailable() const {
	if (!_customQueueActive || _queue.empty()) {
		return false;
	}
	return _queue.hasNext(currentRepeat(), currentOrder());
}

bool Engine::previousAvailable() const {
	if (!_customQueueActive || _queue.empty()) {
		return false;
	}
	return _queue.hasPrevious(currentRepeat(), currentOrder());
}

bool Engine::next(bool autonext) {
	if (!_customQueueActive || _queue.empty()) {
		return false;
	}
	const auto target = _queue.nextIndex(
		currentRepeat(),
		currentOrder(),
		!autonext);
	if (!target) {
		if (_radioMode && _radioAutoExtend) {
			_radioPendingAutoContinue = true;
			maybePrefetchRadio();
		}
		return false;
	}
	_queue.advanceTo(*target);
	_pendingRestoreStart = false;
	_pendingRestorePositionMs = 0;
	_radioPendingAutoContinue = false;
	startCurrentTrack(0, false);
	_queueChanges.fire({});
	scheduleSave();
	return true;
}

bool Engine::previous() {
	if (!_customQueueActive || _queue.empty()) {
		return false;
	}
	const auto target = _queue.previousIndex(currentRepeat(), currentOrder());
	if (!target) {
		return false;
	}
	_queue.advanceTo(*target);
	_pendingRestoreStart = false;
	_pendingRestorePositionMs = 0;
	_radioPendingAutoContinue = false;
	startCurrentTrack(0, false);
	_queueChanges.fire({});
	scheduleSave();
	return true;
}

void Engine::onTelegramPlayDirect(const AudioMsgId &id) {
	if (_internalTransition || id.type() != kSong || !id.audio()) {
		return;
	}
	// User explicitly started a track from a Telegram chat: release any
	// previous custom queue so chat playback follows the chat normally.
	// A track that was still on its way must not replace the chosen one.
	++_youtubeRequestToken;
	_startInFlight = false;
	_stoppedByError = false;
	++_radioSessionToken;
	_radioMode = false;
	_radioFetchInFlight = false;
	_radioPendingAutoContinue = false;
	_pendingRestoreStart = false;
	_pendingRestorePositionMs = 0;
	_activeExternalId = AudioMsgId();
	_activeExternalTrack = std::nullopt;
	_activeExternalCover = QImage();
	_activeExternalLyrics.clear();
	if (_customQueueActive) {
		_customQueueActive = false;
		_queue.clear();
		_queueChanges.fire({});
	}
}

void Engine::emitError(const QString &message) {
	if (message.isEmpty()) {
		return;
	}
	const auto now = crl::now();
	if (message == _lastErrorMessage && (now - _lastErrorAt) < 2500) {
		return;
	}
	_lastErrorMessage = message;
	_lastErrorAt = now;
	_errors.fire_copy(message);
}

void Engine::onExternalStreamingError(const QString &overrideMessage) {
	const auto title = _activeExternalTrack
		? _activeExternalTrack->displayTitle()
		: QString();
	const auto msg = !overrideMessage.isEmpty()
		? overrideMessage
		: title.isEmpty()
		? TrNow("player_file_unavailable")
		: TrNow("player_track_unavailable").arg(title);
	emitError(msg);

	++_consecutiveErrors;
	if (_customQueueActive
		&& ShouldSkipAfterError(_consecutiveErrors, _queue.size())) {
		if (next(true)) {
			return;
		}
	}
	// Stop cleanly without infinite looping. Play tries this track again.
	::Media::Player::instance()->stop(kSong);
	_stoppedByError = _customQueueActive;
}

void Engine::onSongStopped() {
	// Whatever was still on its way must not start after that.
	++_youtubeRequestToken;
	_startInFlight = false;
	_radioPendingAutoContinue = false;
	if (_customQueueActive) {
		scheduleSave();
	}
}

void Engine::setYouTubeLoaderFactory(YouTubeLoaderFactory factory) {
	_youtubeLoaderFactory = std::move(factory);
}

void Engine::setRadioAutoExtend(RadioFetcher callback) {
	_radioAutoExtend = std::move(callback);
}

void Engine::maybePrefetchRadio() {
	if (!_radioMode
		|| !_customQueueActive
		|| _queue.empty()
		|| _radioFetchInFlight
		|| !_radioAutoExtend) {
		return;
	}
	const auto remaining = _queue.size() - 1 - _queue.currentIndex();
	if (remaining > 1) {
		return;
	}
	// Pick the tail YouTube track (or current YouTube track) as radio seed.
	std::optional<QueueTrack> seed;
	for (auto i = _queue.size() - 1; i >= 0; --i) {
		if (const auto *t = _queue.at(i); t && t->isYouTube() && !t->videoId.isEmpty()) {
			seed = *t;
			break;
		}
	}
	if (!seed) {
		return;
	}
	_radioFetchInFlight = true;
	const auto token = _radioSessionToken;
	const auto weak = base::make_weak(this);
	_radioAutoExtend(*seed, [=](std::vector<QueueTrack> incoming) {
		crl::on_main(weak, [=, incoming = std::move(incoming)]() mutable {
			applyRadioTracks(token, std::move(incoming));
		});
	});
}

void Engine::applyRadioTracks(
		uint64_t token,
		std::vector<QueueTrack> incoming) {
	if (token != _radioSessionToken || !_radioMode || !_customQueueActive) {
		return;
	}
	_radioFetchInFlight = false;
	auto added = 0;
	for (auto &t : incoming) {
		if (!t.valid() || _queue.indexOfId(t.id) >= 0) {
			continue;
		}
		_queue.addToQueue(std::move(t));
		if (++added >= 10) {
			break;
		}
	}
	const auto shouldContinue = std::exchange(_radioPendingAutoContinue, false);
	if (added <= 0) {
		return;
	}
	_queueChanges.fire({});
	scheduleSave();
	if (shouldContinue) {
		const auto state = ::Media::Player::instance()->getState(kSong);
		if (!::Media::Player::IsPaused(state.state)) {
			next(true);
		}
	}
}

void Engine::startCurrentTrack(crl::time startPosition, bool startPaused) {
	const auto *cur = _queue.current();
	if (!cur) {
		return;
	}
	const auto track = *cur;
	++_youtubeRequestToken;
	_startInFlight = false;
	_stoppedByError = false;
	_lastPlayedId = track.id;
	_lastPlayedPosition = startPosition;
	if (_radioMode) {
		maybePrefetchRadio();
	}

	if (track.isTelegram()) {
		startTelegramTrack(track, startPosition, startPaused);
		return;
	}
	if (!track.localPath.isEmpty() && QFileInfo::exists(track.localPath)) {
		startLocalTrack(track, track.localPath, startPosition, startPaused);
		return;
	}
	if (track.isYouTube()) {
		const auto dlPath = DownloadManager::Instance().downloadedPath(
			track.videoId);
		if (!dlPath.isEmpty()) {
			auto offlineTrack = track;
			offlineTrack.localPath = dlPath;
			startLocalTrack(offlineTrack, dlPath, startPosition, startPaused);
			return;
		}
		startYouTubeTrack(track, startPosition, startPaused);
		return;
	}
	// Missing local file.
	_activeExternalTrack = track;
	onExternalStreamingError();
}

void Engine::startLocalTrack(
		const QueueTrack &track,
		const QString &filePath,
		crl::time startPosition,
		bool startPaused) {
	const auto info = QFileInfo(filePath);
	if (!info.exists() || !info.isFile() || info.size() <= 0) {
		_activeExternalTrack = track;
		onExternalStreamingError();
		return;
	}
	auto loader = ::Media::Streaming::MakeFileLoader(filePath);
	auto document = std::make_shared<::Media::Streaming::Document>(
		std::move(loader));

	_activeExternalTrack = track;
	_activeExternalCover = QImage();
	_activeExternalLyrics.clear();

	_internalTransition = true;
	const auto guard = gsl::finally([&] { _internalTransition = false; });
	_activeExternalId = ::Media::Player::instance()->playExternalSong(
		std::move(document),
		startPosition,
		startPaused,
		track.durationMs);
	_metadataChanges.fire({});
	probeExternalMetadataAsync(_activeExternalId, track);
}

void Engine::startYouTubeTrack(
		const QueueTrack &track,
		crl::time startPosition,
		bool startPaused) {
	_activeExternalTrack = track;
	_activeExternalCover = QImage();
	_activeExternalLyrics.clear();
	if (!_youtubeLoaderFactory) {
		onExternalStreamingError();
		return;
	}
	_startInFlight = true;
	const auto token = _youtubeRequestToken;
	const auto weak = base::make_weak(this);
	_youtubeLoaderFactory(
		track,
		[=](std::unique_ptr<::Media::Streaming::Loader> loader, crl::time dur) {
			crl::on_main(weak, [=, loader = std::move(loader)]() mutable {
				if (token != _youtubeRequestToken) {
					return;
				}
				_startInFlight = false;
				if (!loader) {
					onExternalStreamingError();
					return;
				}
				auto document = std::make_shared<::Media::Streaming::Document>(
					std::move(loader));
				const auto useDuration = (dur > 0) ? dur : track.durationMs;
				_internalTransition = true;
				const auto guard = gsl::finally([&] {
					_internalTransition = false;
				});
				_activeExternalId = ::Media::Player::instance()->playExternalSong(
					std::move(document),
					startPosition,
					startPaused,
					useDuration);
				_metadataChanges.fire({});
				probeExternalMetadataAsync(_activeExternalId, track);
			});
		},
		[=](QString error) {
			crl::on_main(weak, [=] {
				if (token != _youtubeRequestToken) {
					return;
				}
				_startInFlight = false;
				onExternalStreamingError(error);
			});
		});
}

void Engine::startTelegramTrack(
		const QueueTrack &track,
		crl::time startPosition,
		bool startPaused) {
	if (const auto audioId = resolveTelegramTrack(track)) {
		playResolvedTelegramTrack(audioId, track, startPosition, startPaused);
		return;
	}
	auto *session = sessionForAccount(track.accountUserId);
	if (!session || track.peerId == 0 || track.msgId == 0) {
		_activeExternalTrack = track;
		onExternalStreamingError();
		return;
	}
	_activeExternalTrack = track;
	_startInFlight = true;
	const auto token = _youtubeRequestToken;
	// Without a connection the answer may never come.
	base::call_delayed(kTelegramStartTimeout, crl::guard(this, [=] {
		if (token == _youtubeRequestToken && _startInFlight) {
			_startInFlight = false;
			onExternalStreamingError();
		}
	}));
	requestTelegramTrack(
		track,
		startPosition,
		startPaused,
		crl::now() + kTelegramStartTimeout);
}

void Engine::requestTelegramTrack(
		const QueueTrack &track,
		crl::time startPosition,
		bool startPaused,
		crl::time deadline) {
	auto *session = sessionForAccount(track.accountUserId);
	if (!session) {
		_startInFlight = false;
		onExternalStreamingError();
		return;
	}
	const auto token = _youtubeRequestToken;
	const auto peerId = PeerId(uint64(track.peerId));
	const auto msgId = MsgId(track.msgId);
	const auto peer = session->data().peerLoaded(peerId);
	if (!peer && peerIsChannel(peerId)) {
		// Right after the start the chats are still loading, and without the
		// channel the same number would mean a message in another chat.
		if (crl::now() + kTelegramPeerCheckDelay < deadline) {
			base::call_delayed(kTelegramPeerCheckDelay, crl::guard(this, [=] {
				if (token == _youtubeRequestToken && _startInFlight) {
					requestTelegramTrack(
						track,
						startPosition,
						startPaused,
						deadline);
				}
			}));
		}
		return;
	}
	const auto weak = base::make_weak(this);
	session->api().requestMessageData(
		peer,
		msgId,
		[=] {
			crl::on_main(weak, [=] {
				if (token != _youtubeRequestToken) {
					return;
				}
				_startInFlight = false;
				if (const auto audioId = resolveTelegramTrack(track)) {
					rememberTelegram(track.id, audioId);
					playResolvedTelegramTrack(
						audioId,
						track,
						startPosition,
						startPaused);
				} else {
					_activeExternalTrack = track;
					onExternalStreamingError();
				}
			});
		});
}

void Engine::playResolvedTelegramTrack(
		const AudioMsgId &audioId,
		const QueueTrack &track,
		crl::time startPosition,
		bool startPaused) {
	_activeExternalId = AudioMsgId();
	_activeExternalTrack = std::nullopt;
	_activeExternalCover = QImage();
	_activeExternalLyrics.clear();

	_internalTransition = true;
	const auto guard = gsl::finally([&] { _internalTransition = false; });
	::Media::Player::instance()->play(audioId);
	if (startPosition > 0 && track.durationMs > 0) {
		::Media::Player::instance()->finishSeeking(
			kSong,
			double(startPosition) / double(track.durationMs),
			startPosition);
	}
	if (startPaused) {
		::Media::Player::instance()->pause(kSong);
	}
}

void Engine::probeExternalMetadataAsync(
		const AudioMsgId &id,
		const QueueTrack &track) {
	const auto weak = base::make_weak(this);
	if (!track.localPath.isEmpty() && QFileInfo::exists(track.localPath)) {
		const auto path = track.localPath;
		crl::async([=] {
			const auto probe = ProbeAudioFile(path, true);
			auto cover = DecodeSquareCover(probe.coverBytes);
			if (cover.isNull()) {
				const auto folderCover = FindFolderCoverPath(path);
				if (!folderCover.isEmpty()) {
					QFile f(folderCover);
					if (f.open(QIODevice::ReadOnly)) {
						cover = DecodeSquareCover(f.readAll());
					}
				}
			}
			crl::on_main(weak, [=, cover = std::move(cover)]() mutable {
				if (id != _activeExternalId || !_activeExternalTrack) {
					return;
				}
				if (probe.ok) {
					if (_activeExternalTrack->title.isEmpty()
						&& !probe.title.isEmpty()) {
						_activeExternalTrack->title = probe.title;
					}
					if (_activeExternalTrack->artist.isEmpty()
						&& !probe.artist.isEmpty()) {
						_activeExternalTrack->artist = probe.artist;
					}
					if (_activeExternalTrack->album.isEmpty()
						&& !probe.album.isEmpty()) {
						_activeExternalTrack->album = probe.album;
					}
					if (_activeExternalTrack->genre.isEmpty()
						&& !probe.genre.isEmpty()) {
						_activeExternalTrack->genre = probe.genre;
					}
					if (_activeExternalTrack->durationMs <= 0
						&& probe.durationMs > 0) {
						_activeExternalTrack->durationMs = probe.durationMs;
					}
					if (_activeExternalTrack->format.isEmpty()
						&& !probe.format.isEmpty()) {
						_activeExternalTrack->format = probe.format;
					}
					_activeExternalLyrics = probe.lyrics;
					_queue.updateTrack(*_activeExternalTrack);
				}
				if (!cover.isNull()) {
					_activeExternalCover = std::move(cover);
				}
				_metadataChanges.fire({});
			});
		});
		return;
	}
	if (!track.coverUrl.isEmpty()) {
		if (track.isYouTube() && !PlayerYouTube()) {
			return;
		}
		if (_activeCoverReply) {
			_activeCoverReply->disconnect();
			_activeCoverReply->abort();
			_activeCoverReply->deleteLater();
			_activeCoverReply = nullptr;
		}
		if (!_coverNetwork) {
			_coverNetwork = std::make_shared<QNetworkAccessManager>();
		}
		QNetworkRequest req{ QUrl(track.coverUrl) };
		req.setAttribute(
			QNetworkRequest::RedirectPolicyAttribute,
			QNetworkRequest::NoLessSafeRedirectPolicy);
		req.setTransferTimeout(12000);
		auto *reply = _coverNetwork->get(req);
		_activeCoverReply = reply;
		const auto guarded = QPointer<QNetworkReply>(reply);
		QObject::connect(
			reply,
			&QNetworkReply::finished,
			reply,
			crl::guard(this, [=] {
				if (!guarded) {
					return;
				}
				const auto guard = gsl::finally([&] { guarded->deleteLater(); });
				if (_activeCoverReply == guarded) {
					_activeCoverReply = nullptr;
				}
				if (id != _activeExternalId
					|| guarded->error() != QNetworkReply::NoError) {
					return;
				}
				const auto bytes = guarded->readAll();
				if (bytes.isEmpty()) {
					return;
				}
				crl::async([=] {
					auto cover = DecodeSquareCover(bytes);
					crl::on_main(weak, [=, cover = std::move(cover)]() mutable {
						if (id != _activeExternalId || cover.isNull()) {
							return;
						}
						_activeExternalCover = std::move(cover);
						_metadataChanges.fire({});
					});
				});
			}));
	}
}

void Engine::updateTrackMetadata(const QueueTrack &updated) {
	auto changed = _queue.updateTrack(updated);
	if (_activeExternalTrack && _activeExternalTrack->id == updated.id) {
		if (!updated.localPath.isEmpty()) {
			_activeExternalTrack->localPath = updated.localPath;
		}
		if (!updated.title.isEmpty()) {
			_activeExternalTrack->title = updated.title;
		}
		if (!updated.artist.isEmpty()) {
			_activeExternalTrack->artist = updated.artist;
		}
		if (!updated.album.isEmpty()) {
			_activeExternalTrack->album = updated.album;
		}
		if (!updated.coverUrl.isEmpty()) {
			_activeExternalTrack->coverUrl = updated.coverUrl;
		}
		changed = true;
	}
	if (changed) {
		_metadataChanges.fire({});
		_queueChanges.fire({});
	}
}

crl::time Engine::currentPlaybackPositionMs() const {
	if (_pendingRestoreStart) {
		return _pendingRestorePositionMs;
	} else if (_stoppedByError) {
		return _lastPlayedPosition;
	}
	const auto state = ::Media::Player::instance()->getState(kSong);
	if (!state.id || state.frequency <= 0 || state.position <= 0) {
		return 0;
	}
	return crl::time((state.position * 1000) / state.frequency);
}

QString Engine::stateFilePath() const {
	return cWorkingDir() + u"tdata/mzgram_player_queue.json"_q;
}

void Engine::scheduleSave() {
	if (!_saveTimer.isActive()) {
		_saveTimer.callOnce(kSaveDelay);
	}
}

void Engine::saveStateNow() {
	_saveTimer.cancel();
	const auto path = stateFilePath();
	if (!_customQueueActive || _queue.empty()) {
		QFile::remove(path);
		return;
	}
	const auto bytes = _queue.serialize(currentPlaybackPositionMs());
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile file(path);
	if (file.open(QIODevice::WriteOnly)) {
		file.write(bytes);
		file.commit();
	}
}

void Engine::restoreSavedQueue(not_null<Main::Session*> session) {
	ensureSubscribed();
	subscribeSession(session);
	if (_restoredOnce || !qEnvironmentVariableIsEmpty("MZGRAM_SCENES")) {
		return;
	}
	_restoredOnce = true;
	restoreSavedQueueFromDisk();
}

void Engine::restoreSavedQueueFromDisk() {
	QFile file(stateFilePath());
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto restored = QueueModel::Deserialize(file.readAll());
	if (!restored || restored->tracks.empty()) {
		return;
	}
	// Never wipe the saved queue when a track is temporarily unavailable
	// (offline, disconnected drive, Telegram message not fetched yet), and
	// never contact YouTube at startup: hold the queue paused until Play.
	_queue.setQueue(
		restored->tracks,
		restored->currentIndex,
		restored->sourceName);
	const auto *cur = _queue.current();
	if (!cur) {
		return;
	}
	_customQueueActive = true;
	_pendingRestoreStart = true;
	_pendingRestorePositionMs = std::max<crl::time>(0, restored->positionMs);
	_activeExternalId = AudioMsgId();
	_activeExternalTrack = *cur;
	_activeExternalCover = QImage();
	_activeExternalLyrics.clear();
	_queueChanges.fire({});
	_metadataChanges.fire({});
}

bool Engine::resumePendingRestore() {
	if (!_pendingRestoreStart || !_customQueueActive || _queue.empty()) {
		return false;
	}
	const auto pos = _pendingRestorePositionMs;
	_pendingRestoreStart = false;
	_pendingRestorePositionMs = 0;
	_consecutiveErrors = 0;
	startCurrentTrack(pos, false);
	_queueChanges.fire({});
	return true;
}

bool Engine::restartStoppedTrack() {
	if (!_customQueueActive || _queue.empty()) {
		return false;
	} else if (_startInFlight) {
		return true;
	}
	const auto position = _stoppedByError ? _lastPlayedPosition : 0;
	_consecutiveErrors = 0;
	_radioPendingAutoContinue = false;
	startCurrentTrack(position, false);
	_queueChanges.fire({});
	return true;
}

bool EngineHandlesSongQueue() {
	return SingleEngine && SingleEngine->handlesSongQueue();
}

bool EngineNextAvailable() {
	return SingleEngine && SingleEngine->nextAvailable();
}

bool EnginePreviousAvailable() {
	return SingleEngine && SingleEngine->previousAvailable();
}

bool EngineNext(bool autonext) {
	return SingleEngine && SingleEngine->next(autonext);
}

bool EnginePrevious() {
	return SingleEngine && SingleEngine->previous();
}

bool EngineResumePending() {
	return SingleEngine
		&& (SingleEngine->resumePendingRestore()
			|| SingleEngine->restartStoppedTrack());
}

void EngineOnTelegramPlayDirect(const AudioMsgId &id) {
	if (SingleEngine) {
		SingleEngine->onTelegramPlayDirect(id);
	}
}

void EngineOnExternalStreamingError() {
	if (SingleEngine) {
		SingleEngine->onExternalStreamingError();
	}
}

void EngineOnSongStopped() {
	if (SingleEngine) {
		SingleEngine->onSongStopped();
	}
}

void EngineShutdown() {
	Engine::Shutdown();
}

ExternalSystemMediaInfo EngineSystemMediaInfo() {
	return SingleEngine
		? SingleEngine->systemMediaInfo()
		: ExternalSystemMediaInfo{};
}

rpl::producer<> EngineMetadataChanges() {
	return Engine::Instance().metadataChanges();
}

} // namespace MZGram::Player
