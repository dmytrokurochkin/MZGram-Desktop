/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/flat_map.h"
#include "base/weak_ptr.h"
#include "mzgram/mzgram_player_queue_rules.h"
#include "mzgram/mzgram_player_tags.h"

#include <QtCore/QByteArray>
#include <QtCore/QFile>
#include <QtCore/QString>

#include <atomic>
#include <memory>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;

namespace MZGram::Player {

enum class DownloadStatus {
	Queued,
	Resolving,
	Downloading,
	Tagging,
	Done,
	Failed,
	Canceled,
};

struct DownloadItem {
	QString videoId;
	QString title;
	QString artist;
	QString album;
	int durationSec = 0;
	QString coverUrl;
	DownloadStatus status = DownloadStatus::Queued;
	qint64 receivedBytes = 0;
	qint64 totalBytes = 0;
	int progress = 0; // 0..100
	QString error;
	QString savedPath;
};

enum class EnqueueDownloadResult {
	Started,
	AlreadyQueued,
	AlreadyDownloaded,
	Disabled,
	Invalid,
};

// Background YouTube audio download queue (max 2 concurrent).
// Lives independently of the Music widget so closing Music never stops active
// downloads.
class DownloadManager final : public base::has_weak_ptr {
public:
	static constexpr int kMaxConcurrent = 2;

	[[nodiscard]] static DownloadManager &Instance();
	static void Shutdown();

	DownloadManager();
	~DownloadManager();

	void ensureLoaded();

	// Enqueue one or more YouTube tracks.
	EnqueueDownloadResult enqueue(const QueueTrack &track);
	struct BatchResult {
		int started = 0;
		int alreadyDownloaded = 0;
		int alreadyQueued = 0;
		bool disabled = false;
	};
	BatchResult enqueueBatch(const std::vector<QueueTrack> &tracks);

	void cancel(const QString &videoId);
	void retry(const QString &videoId);
	void removeFinished(const QString &videoId);
	void clearFinished();

	// Recognition by videoId (never by filename alone).
	[[nodiscard]] QString downloadedPath(const QString &videoId);
	[[nodiscard]] bool isDownloaded(const QString &videoId);
	[[nodiscard]] bool isDownloadedPath(const QString &filePath);

	// Deletes a downloaded file from disk, removes it from the registry, and
	// refreshes the library.
	bool deleteDownloadedFile(const QString &filePath);

	[[nodiscard]] const std::vector<DownloadItem> &items() const {
		return _items;
	}
	[[nodiscard]] int activeCount() const;

	// Demo data for automated UI scenes (never touches disk or network).
	void setDemoDownloads(std::vector<DownloadItem> items);
	void clearDemoDownloads();

	// Test hooks for automated cancel-at-every-stage verification.
	using TestStreamResolver = Fn<void(
		const QString &videoId,
		Fn<void(QString url, QString userAgent, QString ext, qint64 expectedBytes)> done,
		Fn<void(QString error)> fail)>;
	void setTestStreamResolver(TestStreamResolver resolver);
	void setTestTagDelayMs(int ms);
	void clearTestHooks();

	[[nodiscard]] rpl::producer<> changes() const {
		return _changes.events();
	}

private:
	struct ActiveTransfer {
		QString videoId;
		QString streamUrl;
		QString partPath;
		QString finalPath;
		QString ext;
		QString userAgent;
		qint64 expectedBytes = 0;
		qint64 downloadedBytes = 0;
		std::unique_ptr<QFile> file;
		QNetworkReply *audioReply = nullptr;
		QNetworkReply *coverReply = nullptr;
		QByteArray coverBytes;
		bool audioDone = false;
		bool coverDone = true;
		bool canceled = false;
		bool writeFailed = false;
	};

	void loadRegistry();
	void saveRegistry() const;
	[[nodiscard]] QString registryPath() const;

	[[nodiscard]] DownloadItem *findItem(const QString &videoId);
	void pumpQueue();
	void startItem(const QString &videoId);
	void startTransfer(
		const QString &videoId,
		const QString &streamUrl,
		const QString &userAgent,
		const QString &ext,
		qint64 expectedBytes);
	void requestNextAudioChunk(const QString &videoId);
	void maybeFinalizeTransfer(const QString &videoId);
	void abortTransfer(const QString &videoId, DownloadStatus nextStatus, const QString &error);
	void finishWithError(const QString &videoId, const QString &error);

	std::shared_ptr<QNetworkAccessManager> _network;
	DownloadsRegistry _registry;
	std::vector<DownloadItem> _items;
	base::flat_map<QString, std::unique_ptr<ActiveTransfer>> _active;
	base::flat_map<QString, uint64_t> _itemGen;
	base::flat_map<QString, std::shared_ptr<std::atomic<bool>>> _taggingCancel;
	TestStreamResolver _testResolver;
	int _testTagDelayMs = 0;
	bool _loaded = false;
	bool _demoMode = false;
	int _tempCounter = 0;
	rpl::event_stream<> _changes;

};

} // namespace MZGram::Player
