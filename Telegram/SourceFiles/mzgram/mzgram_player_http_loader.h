/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/flat_map.h"
#include "base/weak_ptr.h"
#include "media/streaming/media_streaming_loader.h"

#include <QtCore/QFile>
#include <QtCore/QPointer>
#include <QtCore/QString>

#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace MZGram::Player {

// Streaming::Loader backed by HTTP Range requests (for YouTube Music and
// other remote audio streams) with optional disk-cache read-through,
// sequential opportunistic caching, and single 403/410 URL refresh.
class HttpRangeLoader final
	: public ::Media::Streaming::Loader
	, public base::has_weak_ptr {
public:
	using UrlRefresher = Fn<void(Fn<void(QString newUrl, int64 newSize)>)>;

	struct Options {
		QString url;
		int64 size = 0;
		QString userAgent;
		QString cachePath;
		UrlRefresher refresher;
	};

	explicit HttpRangeLoader(Options options);
	~HttpRangeLoader() override;

	[[nodiscard]] Storage::Cache::Key baseCacheKey() const override;
	[[nodiscard]] int64 size() const override;

	void load(int64 offset) override;
	void cancel(int64 offset) override;
	void resetPriorities() override;
	void setPriority(int priority) override;
	void stop() override;
	void tryRemoveFromQueue() override;

	[[nodiscard]] rpl::producer<::Media::Streaming::LoadedPart> parts()
		const override;
	[[nodiscard]] rpl::producer<::Media::Streaming::SpeedEstimate>
		speedEstimate() const override;

	void attachDownloader(
		not_null<Storage::StreamedFileDownloader*> downloader) override;
	void clearAttachedDownloader() override;

private:
	void loadOnMain(int64 offset);
	void cancelOnMain(int64 offset);
	void stopOnMain();
	void loadFromDisk(int64 offset);
	void loadFromNetwork(int64 offset);
	void handleReply(
		int64 requestedOffset,
		int64 rangeStart,
		QPointer<QNetworkReply> reply);
	void refreshUrlAndRetry();
	void emitPart(int64 offset, QByteArray bytes);
	void recordSequentialCache(int64 offset, const QByteArray &bytes);
	void finalizeCacheFile();
	void fail();

	QString _url;
	int64 _size = 0;
	QString _userAgent;
	QString _cachePath;
	UrlRefresher _refresher;

	bool _useDiskCache = false;
	bool _stopped = false;
	bool _failed = false;
	bool _refreshing = false;
	bool _refreshedOnce = false;
	bool _firstChunkDone = false;

	std::shared_ptr<QNetworkAccessManager> _network;
	base::flat_map<int64, QByteArray> _prefetched;
	base::flat_map<int64, QPointer<QNetworkReply>> _active;
	std::vector<int64> _waitingAfterRefresh;

	// Opportunistic sequential caching to disk when streaming from byte 0.
	QString _tempCachePath;
	std::unique_ptr<QFile> _tempCacheFile;
	int64 _cachedSequentialEnd = 0;
	bool _cacheEligible = true;

	rpl::event_stream<::Media::Streaming::LoadedPart> _parts;

};

} // namespace MZGram::Player
