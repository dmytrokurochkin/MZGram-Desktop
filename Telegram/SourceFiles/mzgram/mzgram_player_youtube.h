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
#include "mzgram/mzgram_player_youtube_rules.h"

#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtGui/QImage>

#include <deque>
#include <memory>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;

namespace MZGram::Player {

// Isolated YouTube Music InnerTube client: zero requests before user consent,
// no Google login/cookies/keys, no DRM/age/bot bypass, 150 MB LRU disk cache,
// in-memory stream URL cache with 403/410 refresh, and Engine integration.
class YouTubeClient final : public base::has_weak_ptr {
public:
	[[nodiscard]] static YouTubeClient &Instance();
	static void Shutdown();

	YouTubeClient();
	~YouTubeClient();

	// Wires YouTube streaming & radio auto-continuation into Player::Engine.
	void attachToEngine();

	// Public API (all no-op / immediate error if !PlayerYouTube()).
	void search(
		const QString &query,
		SearchKind kind,
		Fn<void(std::vector<SearchItem>)> done,
		Fn<void(QString)> fail);
	void fetchHome(
		Fn<void(std::vector<SearchItem>)> done,
		Fn<void(QString)> fail,
		bool forceRefresh = false);
	void fetchBrowse(
		const QString &browseId,
		Fn<void(YouTubeBrowsePage)> done,
		Fn<void(QString)> fail);
	void fetchRadio(
		const QString &videoId,
		Fn<void(std::vector<SearchItem>)> done,
		Fn<void(QString)> fail);
	void resolveStream(
		const QString &videoId,
		bool preferMp4,
		bool forceFresh,
		Fn<void(YouTubeStream)> done,
		Fn<void(QString)> fail);

	// 150 MB disk audio cache management.
	[[nodiscard]] QString cacheDir() const;
	[[nodiscard]] QString cachedFileFor(const QString &videoId) const;
	[[nodiscard]] qint64 cacheSizeBytes() const;
	void enforceCacheLimit();
	void clearCache();

	// Cached home items for instant 0ms hydration.
	[[nodiscard]] std::vector<SearchItem> loadCachedHome() const;

	// Small square thumbnail cache for visible list rows, album cards, and
	// search results. Bounded in memory and concurrency; zero network requests
	// when PlayerYouTube() is off or in UI scenes (unless demo cover set).
	[[nodiscard]] QImage thumbnailFor(const QString &coverUrl);
	[[nodiscard]] rpl::producer<QString> thumbnailLoaded() const {
		return _thumbLoaded.events();
	}
	void setDemoThumbnail(const QString &coverUrl, QImage image);
	void clearDemoThumbnails();

private:
	struct CachedStream {
		YouTubeStream stream;
		crl::time resolvedAt = 0;
		bool preferMp4 = false;
	};

	struct ThumbFailure {
		int count = 0;
		crl::time retryAt = 0; // Never, if zero.
	};

	void ensureVisitorData(Fn<void(QString)> ready);
	void postInnerTube(
		const QUrl &url,
		const QByteArray &body,
		const QString &userAgent,
		const QByteArray &clientId,
		const QByteArray &clientVersion,
		const QString &visitorData,
		bool isMusicOrigin,
		Fn<void(QByteArray)> done,
		Fn<void(QString)> fail);
	void resolveStreamWithProfile(
		const QString &videoId,
		bool preferMp4,
		const QString &visitorData,
		int profileIndex,
		Fn<void(YouTubeStream)> done,
		Fn<void(QString)> fail);
	void saveHomeCache(const std::vector<SearchItem> &items) const;
	void pumpThumbnailQueue();
	void thumbnailFailed(const QString &url, bool permanent);
	void scheduleThumbnailRetry();
	[[nodiscard]] bool thumbnailWaitsForRetry(const QString &url) const;

	std::shared_ptr<QNetworkAccessManager> _network;
	QString _visitorData;
	bool _fetchingVisitor = false;
	std::vector<Fn<void(QString)>> _visitorWaiters;
	base::flat_map<QString, CachedStream> _streamCache;
	bool _attachedToEngine = false;

	base::flat_map<QString, QImage> _thumbCache;
	std::deque<QString> _thumbOrder;
	base::flat_map<QString, ThumbFailure> _thumbFailures;
	base::Timer _thumbRetryTimer;
	std::deque<QString> _thumbQueue;
	base::flat_map<QString, QPointer<QNetworkReply>> _thumbActive;
	base::flat_map<QString, QImage> _demoThumbs;
	rpl::event_stream<QString> _thumbLoaded;

};

} // namespace MZGram::Player
