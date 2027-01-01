/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_downloads.h"

#include "core/core_settings.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_options.h"
#include "mzgram/mzgram_player_engine.h"
#include "mzgram/mzgram_player_library.h"
#include "mzgram/mzgram_player_youtube.h"
#include "mzgram/mzgram_player_youtube_rules.h"

#include <crl/crl_async.h>
#include <crl/crl_on_main.h>

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <algorithm>
#include <chrono>
#include <thread>

namespace MZGram::Player {
namespace {

constexpr auto kMaxCoverBytes = 2 * 1024 * 1024;
constexpr auto kDownloadTimeoutMs = 30000;
constexpr auto kRangeChunkBytes = qint64(512) * 1024;

std::unique_ptr<DownloadManager> SingleDownloads;

[[nodiscard]] bool IsActiveStatus(DownloadStatus status) {
	return status == DownloadStatus::Resolving
		|| status == DownloadStatus::Downloading
		|| status == DownloadStatus::Tagging;
}

} // namespace

DownloadManager &DownloadManager::Instance() {
	if (!SingleDownloads) {
		SingleDownloads = std::make_unique<DownloadManager>();
	}
	return *SingleDownloads;
}

void DownloadManager::Shutdown() {
	SingleDownloads.reset();
}

DownloadManager::DownloadManager() = default;

DownloadManager::~DownloadManager() {
	for (auto &[id, flag] : base::take(_taggingCancel)) {
		if (flag) {
			flag->store(true, std::memory_order_release);
		}
	}
	for (auto &[id, tr] : _active) {
		tr->canceled = true;
		if (tr->audioReply) {
			tr->audioReply->disconnect();
			tr->audioReply->abort();
			tr->audioReply->deleteLater();
			tr->audioReply = nullptr;
		}
		if (tr->coverReply) {
			tr->coverReply->disconnect();
			tr->coverReply->abort();
			tr->coverReply->deleteLater();
			tr->coverReply = nullptr;
		}
		if (tr->file) {
			tr->file->close();
			tr->file.reset();
		}
		if (!tr->partPath.isEmpty()) {
			QFile::remove(tr->partPath);
		}
	}
	_active.clear();
}

QString DownloadManager::registryPath() const {
	return cWorkingDir() + u"tdata/mzgram_yt_downloads.json"_q;
}

void DownloadManager::ensureLoaded() {
	if (_loaded || _demoMode) {
		return;
	}
	_loaded = true;
	loadRegistry();
}

void DownloadManager::loadRegistry() {
	QFile f(registryPath());
	if (!f.open(QIODevice::ReadOnly)) {
		return;
	}
	_registry.parse(f.readAll());
}

void DownloadManager::saveRegistry() const {
	if (_demoMode) {
		return;
	}
	const auto path = registryPath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile f(path);
	if (f.open(QIODevice::WriteOnly)) {
		f.write(_registry.serialize());
		f.commit();
	}
}

QString DownloadManager::downloadedPath(const QString &videoId) {
	if (videoId.isEmpty()) {
		return QString();
	}
	ensureLoaded();
	return _registry.findPath(videoId, /*checkDisk=*/true);
}

bool DownloadManager::isDownloaded(const QString &videoId) {
	return !downloadedPath(videoId).isEmpty();
}

bool DownloadManager::isDownloadedPath(const QString &filePath) {
	if (filePath.isEmpty()) {
		return false;
	}
	ensureLoaded();
	return !_registry.findVideoIdByPath(filePath).isEmpty();
}

bool DownloadManager::deleteDownloadedFile(const QString &filePath) {
	if (filePath.isEmpty()) {
		return false;
	}
	ensureLoaded();
	const auto removed = !QFileInfo::exists(filePath) || QFile::remove(filePath);
	if (!removed) {
		return false;
	}
	const auto vid = _registry.findVideoIdByPath(filePath);
	_registry.unregisterFilePath(filePath);
	saveRegistry();
	if (!vid.isEmpty()) {
		_items.erase(
			std::remove_if(_items.begin(), _items.end(), [&](const DownloadItem &it) {
				return it.videoId == vid && it.status == DownloadStatus::Done;
			}),
			_items.end());
	}
	Library::Instance().rescan();
	_changes.fire({});
	return true;
}

DownloadItem *DownloadManager::findItem(const QString &videoId) {
	for (auto &item : _items) {
		if (item.videoId == videoId) {
			return &item;
		}
	}
	return nullptr;
}

int DownloadManager::activeCount() const {
	auto count = 0;
	for (const auto &item : _items) {
		if (IsActiveStatus(item.status)) {
			++count;
		}
	}
	return count;
}

EnqueueDownloadResult DownloadManager::enqueue(const QueueTrack &track) {
	ensureLoaded();
	const auto videoId = track.videoId.trimmed();
	if (!track.isYouTube() || videoId.size() != 11) {
		return EnqueueDownloadResult::Invalid;
	}
	if (!downloadedPath(videoId).isEmpty()) {
		return EnqueueDownloadResult::AlreadyDownloaded;
	}
	if (!MZGram::PlayerYouTube()) {
		return EnqueueDownloadResult::Disabled;
	}
	if (auto *existing = findItem(videoId)) {
		if (existing->status == DownloadStatus::Queued
			|| IsActiveStatus(existing->status)) {
			return EnqueueDownloadResult::AlreadyQueued;
		}
		existing->status = DownloadStatus::Queued;
		existing->progress = 0;
		existing->receivedBytes = 0;
		existing->totalBytes = 0;
		existing->error.clear();
		existing->savedPath.clear();
	} else {
		_items.insert(_items.begin(), DownloadItem{
			.videoId = videoId,
			.title = track.displayTitle(),
			.artist = track.displayArtist(),
			.album = track.album,
			.durationSec = int(track.durationMs / 1000),
			.coverUrl = track.coverUrl,
			.status = DownloadStatus::Queued,
		});
	}
	++_itemGen[videoId];
	_changes.fire({});
	pumpQueue();
	return EnqueueDownloadResult::Started;
}

DownloadManager::BatchResult DownloadManager::enqueueBatch(
		const std::vector<QueueTrack> &tracks) {
	auto result = BatchResult();
	for (const auto &track : tracks) {
		if (!track.isYouTube()) {
			continue;
		}
		switch (enqueue(track)) {
		case EnqueueDownloadResult::Started:
			++result.started;
			break;
		case EnqueueDownloadResult::AlreadyDownloaded:
			++result.alreadyDownloaded;
			break;
		case EnqueueDownloadResult::AlreadyQueued:
			++result.alreadyQueued;
			break;
		case EnqueueDownloadResult::Disabled:
			result.disabled = true;
			return result;
		case EnqueueDownloadResult::Invalid:
			break;
		}
	}
	return result;
}

void DownloadManager::cancel(const QString &videoId) {
	++_itemGen[videoId];
	if (const auto tagIt = _taggingCancel.find(videoId);
		tagIt != _taggingCancel.end()) {
		if (tagIt->second) {
			tagIt->second->store(true, std::memory_order_release);
		}
		_taggingCancel.erase(tagIt);
	}
	if (_active.contains(videoId)) {
		abortTransfer(videoId, DownloadStatus::Canceled, QString());
		pumpQueue();
		return;
	}
	if (auto *item = findItem(videoId)) {
		if (item->status == DownloadStatus::Queued
			|| IsActiveStatus(item->status)) {
			item->status = DownloadStatus::Canceled;
			item->progress = 0;
			item->error.clear();
			_changes.fire({});
			pumpQueue();
		}
	}
}

void DownloadManager::retry(const QString &videoId) {
	if (!MZGram::PlayerYouTube()) {
		return;
	}
	if (auto *item = findItem(videoId)) {
		if (item->status == DownloadStatus::Failed
			|| item->status == DownloadStatus::Canceled) {
			++_itemGen[videoId];
			item->status = DownloadStatus::Queued;
			item->progress = 0;
			item->receivedBytes = 0;
			item->totalBytes = 0;
			item->error.clear();
			_changes.fire({});
			pumpQueue();
		}
	}
}

void DownloadManager::removeFinished(const QString &videoId) {
	_items.erase(
		std::remove_if(_items.begin(), _items.end(), [&](const DownloadItem &it) {
			return it.videoId == videoId
				&& (it.status == DownloadStatus::Done
					|| it.status == DownloadStatus::Failed
					|| it.status == DownloadStatus::Canceled);
		}),
		_items.end());
	_changes.fire({});
}

void DownloadManager::clearFinished() {
	_items.erase(
		std::remove_if(_items.begin(), _items.end(), [](const DownloadItem &it) {
			return it.status == DownloadStatus::Done
				|| it.status == DownloadStatus::Failed
				|| it.status == DownloadStatus::Canceled;
		}),
		_items.end());
	_changes.fire({});
}

void DownloadManager::setDemoDownloads(std::vector<DownloadItem> items) {
	_demoMode = true;
	_items = std::move(items);
	_changes.fire({});
}

void DownloadManager::clearDemoDownloads() {
	if (!_demoMode) {
		return;
	}
	_demoMode = false;
	_items.clear();
	_loaded = false;
	ensureLoaded();
	_changes.fire({});
}

void DownloadManager::setTestStreamResolver(TestStreamResolver resolver) {
	_testResolver = std::move(resolver);
}

void DownloadManager::setTestTagDelayMs(int ms) {
	_testTagDelayMs = ms;
}

void DownloadManager::clearTestHooks() {
	_testResolver = nullptr;
	_testTagDelayMs = 0;
}

void DownloadManager::pumpQueue() {
	if (_demoMode || !MZGram::PlayerYouTube()) {
		return;
	}
	auto running = activeCount();
	if (running >= kMaxConcurrent) {
		return;
	}
	// Pick oldest queued items first (tail of _items since new items prepend).
	for (auto i = int(_items.size()) - 1; i >= 0 && running < kMaxConcurrent; --i) {
		if (_items[i].status == DownloadStatus::Queued) {
			const auto vid = _items[i].videoId;
			startItem(vid);
			++running;
		}
	}
}

void DownloadManager::startItem(const QString &videoId) {
	auto *item = findItem(videoId);
	if (!item) {
		return;
	}
	const auto gen = ++_itemGen[videoId];
	item->status = DownloadStatus::Resolving;
	item->progress = 0;
	item->error.clear();
	_changes.fire({});

	auto onResolved = crl::guard(this, [=](
			QString url,
			QString userAgent,
			QString ext,
			qint64 expectedBytes) {
		const auto genIt = _itemGen.find(videoId);
		if (genIt == _itemGen.end() || genIt->second != gen) {
			pumpQueue();
			return;
		}
		auto *it = findItem(videoId);
		if (!it || it->status != DownloadStatus::Resolving) {
			pumpQueue();
			return;
		}
		startTransfer(videoId, url, userAgent, ext, expectedBytes);
	});
	auto onFailed = crl::guard(this, [=](QString error) {
		const auto genIt = _itemGen.find(videoId);
		if (genIt == _itemGen.end() || genIt->second != gen) {
			pumpQueue();
			return;
		}
		auto *it = findItem(videoId);
		if (!it || it->status != DownloadStatus::Resolving) {
			pumpQueue();
			return;
		}
		finishWithError(videoId, error);
	});

	if (_testResolver) {
		_testResolver(videoId, std::move(onResolved), std::move(onFailed));
		return;
	}

	YouTubeClient::Instance().resolveStream(
		videoId,
		/*preferMp4=*/true,
		/*forceFresh=*/false,
		[onResolved = std::move(onResolved)](YouTubeStream stream) {
			const auto ext = stream.mimeType.contains(u"webm"_q, Qt::CaseInsensitive)
				? u"webm"_q
				: u"m4a"_q;
			onResolved(stream.url, stream.userAgent, ext, stream.contentLength);
		},
		std::move(onFailed));
}

void DownloadManager::startTransfer(
		const QString &videoId,
		const QString &streamUrl,
		const QString &userAgent,
		const QString &ext,
		qint64 expectedBytes) {
	auto *item = findItem(videoId);
	if (!item || item->status != DownloadStatus::Resolving) {
		return;
	}
	if (!_network) {
		_network = std::make_shared<QNetworkAccessManager>();
	}
	const auto folder = Library::Instance().downloadsFolder();
	if (!QDir().mkpath(folder)) {
		finishWithError(videoId, TrNow("player_dl_err_folder"));
		return;
	}

	const auto finalPath = BuildUniqueDownloadPath(
		folder,
		item->artist,
		item->title,
		ext,
		videoId,
		_registry.records());
	const auto partPath = folder
		+ u"/.mzdl_"_q
		+ videoId
		+ u"_"_q
		+ QString::number(++_tempCounter)
		+ u".part"_q;

	auto transfer = std::make_unique<ActiveTransfer>();
	transfer->videoId = videoId;
	transfer->streamUrl = streamUrl;
	transfer->partPath = partPath;
	transfer->finalPath = finalPath;
	transfer->ext = ext;
	transfer->userAgent = userAgent;
	transfer->expectedBytes = expectedBytes;
	transfer->file = std::make_unique<QFile>(partPath);
	if (!transfer->file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		finishWithError(videoId, TrNow("player_dl_err_temp"));
		return;
	}

	item->status = DownloadStatus::Downloading;
	item->totalBytes = std::max<qint64>(0, expectedBytes);
	item->receivedBytes = 0;
	item->progress = 0;
	_changes.fire({});

	// Fetch cover art in parallel for m4a/mp3 tagging.
	if (!item->coverUrl.isEmpty() && ext == u"m4a"_q) {
		transfer->coverDone = false;
		auto coverReq = QNetworkRequest(QUrl(UpgradeYouTubeThumbnailUrl(item->coverUrl)));
		coverReq.setAttribute(
			QNetworkRequest::RedirectPolicyAttribute,
			QNetworkRequest::NoLessSafeRedirectPolicy);
		coverReq.setTransferTimeout(15000);
		auto *coverReply = _network->get(coverReq);
		transfer->coverReply = coverReply;
		QObject::connect(
			coverReply,
			&QNetworkReply::finished,
			coverReply,
			crl::guard(this, [=, this] {
				const auto guard = base::make_weak(this);
				auto bytes = QByteArray();
				if (coverReply->error() == QNetworkReply::NoError) {
					const auto data = coverReply->readAll();
					if (data.size() > 16 && data.size() <= kMaxCoverBytes) {
						bytes = data;
					}
				}
				coverReply->deleteLater();
				if (!guard) {
					return;
				}
				const auto it = _active.find(videoId);
				if (it != _active.end() && it->second->coverReply == coverReply) {
					it->second->coverReply = nullptr;
					it->second->coverBytes = std::move(bytes);
					it->second->coverDone = true;
					maybeFinalizeTransfer(videoId);
				}
			}));
	}

	_active.emplace(videoId, std::move(transfer));
	requestNextAudioChunk(videoId);
}

void DownloadManager::requestNextAudioChunk(const QString &videoId) {
	const auto it = _active.find(videoId);
	if (it == _active.end() || it->second->canceled || it->second->writeFailed) {
		return;
	}
	auto &tr = *it->second;
	if (tr.expectedBytes > 0 && tr.downloadedBytes >= tr.expectedBytes) {
		if (tr.file) {
			tr.file->flush();
			tr.file->close();
		}
		tr.audioDone = true;
		maybeFinalizeTransfer(videoId);
		return;
	}

	const auto offset = tr.downloadedBytes;
	const auto endByte = (tr.expectedBytes > 0)
		? std::min(tr.expectedBytes - 1, offset + kRangeChunkBytes - 1)
		: (offset + kRangeChunkBytes - 1);

	auto req = QNetworkRequest(QUrl(tr.streamUrl));
	req.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::NoLessSafeRedirectPolicy);
	req.setTransferTimeout(kDownloadTimeoutMs);
	if (!tr.userAgent.isEmpty()) {
		req.setRawHeader("User-Agent", tr.userAgent.toUtf8());
	}
	req.setRawHeader(
		"Range",
		QByteArray("bytes=")
			+ QByteArray::number(offset)
			+ "-"
			+ QByteArray::number(endByte));

	auto *reply = _network->get(req);
	tr.audioReply = reply;

	QObject::connect(
		reply,
		&QNetworkReply::finished,
		reply,
		crl::guard(this, [=, this] {
			const auto status = reply->attribute(
				QNetworkRequest::HttpStatusCodeAttribute).toInt();
			const auto err = reply->error();
			const auto errStr = reply->errorString();
			const auto contentRange = reply->rawHeader("Content-Range");
			const auto chunk = reply->readAll();
			reply->deleteLater();

			const auto found = _active.find(videoId);
			if (found == _active.end() || found->second->audioReply != reply) {
				return;
			}
			auto &transfer = *found->second;
			transfer.audioReply = nullptr;
			if (transfer.canceled || transfer.writeFailed) {
				return;
			}
			if (status == 416 && transfer.downloadedBytes > 0) {
				if (transfer.file) {
					transfer.file->flush();
					transfer.file->close();
				}
				transfer.audioDone = true;
				maybeFinalizeTransfer(videoId);
				return;
			}
			if (err != QNetworkReply::NoError || (status >= 400 && status != 0)) {
				abortTransfer(
					videoId,
					DownloadStatus::Failed,
					errStr.isEmpty() ? QStringLiteral("HTTP %1").arg(status) : errStr);
				pumpQueue();
				return;
			}
			if (transfer.expectedBytes <= 0 && contentRange.contains('/')) {
				const auto slash = contentRange.lastIndexOf('/');
				const auto parsed = contentRange.mid(slash + 1).trimmed().toLongLong();
				if (parsed > 0) {
					transfer.expectedBytes = parsed;
				}
			}
			if (!chunk.isEmpty()) {
				if (!transfer.file
					|| transfer.file->write(chunk) != chunk.size()) {
					transfer.writeFailed = true;
					abortTransfer(
						videoId,
						DownloadStatus::Failed,
						TrNow("player_dl_err_write"));
					pumpQueue();
					return;
				}
				transfer.downloadedBytes += chunk.size();
				if (auto *di = findItem(videoId)) {
					di->receivedBytes = transfer.downloadedBytes;
					if (transfer.expectedBytes > 0) {
						di->totalBytes = transfer.expectedBytes;
						di->progress = std::clamp(
							int((di->receivedBytes * 100) / di->totalBytes),
							0,
							99);
					}
					_changes.fire({});
				}
			}
			const auto done = chunk.isEmpty()
				|| status == 200
				|| (transfer.expectedBytes > 0
					&& transfer.downloadedBytes >= transfer.expectedBytes);
			if (done) {
				if (transfer.file) {
					transfer.file->flush();
					transfer.file->close();
				}
				transfer.audioDone = true;
				maybeFinalizeTransfer(videoId);
			} else {
				requestNextAudioChunk(videoId);
			}
		}));
}

void DownloadManager::maybeFinalizeTransfer(const QString &videoId) {
	const auto it = _active.find(videoId);
	if (it == _active.end()) {
		return;
	}
	auto &tr = *it->second;
	if (!tr.audioDone || !tr.coverDone || tr.canceled || tr.writeFailed) {
		return;
	}
	auto *di = findItem(videoId);
	if (!di) {
		abortTransfer(videoId, DownloadStatus::Canceled, QString());
		pumpQueue();
		return;
	}
	di->status = DownloadStatus::Tagging;
	di->progress = 99;
	_changes.fire({});

	const auto partPath = tr.partPath;
	const auto finalPath = tr.finalPath;
	const auto expectedBytes = tr.expectedBytes;
	const auto tags = AudioTagData{
		.title = di->title,
		.artist = di->artist,
		.album = di->album,
		.coverBytes = tr.coverBytes,
	};
	const auto record = DownloadedRecord{
		.videoId = videoId,
		.filePath = finalPath,
		.title = di->title,
		.artist = di->artist,
		.album = di->album,
		.durationSec = di->durationSec,
		.addedAtMs = QDateTime::currentMSecsSinceEpoch(),
	};

	// Transfer ownership of temp cleanup to background finalizer.
	tr.partPath.clear();
	_active.erase(it);

	const auto gen = _itemGen[videoId];
	auto cancelFlag = std::make_shared<std::atomic<bool>>(false);
	_taggingCancel[videoId] = cancelFlag;
	const auto tagDelayMs = _testTagDelayMs;
	const auto weak = base::make_weak(this);
	crl::async([=] {
		if (tagDelayMs > 0) {
			std::this_thread::sleep_for(std::chrono::milliseconds(tagDelayMs));
		}
		if (cancelFlag->load(std::memory_order_acquire)) {
			QFile::remove(partPath);
			crl::on_main([=] {
				if (!weak) {
					return;
				}
				if (const auto cit = _taggingCancel.find(videoId);
					cit != _taggingCancel.end() && cit->second == cancelFlag) {
					_taggingCancel.erase(cit);
				}
				pumpQueue();
			});
			return;
		}
		auto err = QString();
		const auto ok = FinalizeAtomicDownload(
			partPath,
			finalPath,
			expectedBytes,
			tags,
			&err);
		const auto canceledAfter = cancelFlag->load(std::memory_order_acquire);
		if (canceledAfter) {
			QFile::remove(finalPath);
			QFile::remove(partPath);
		}
		crl::on_main([=] {
			if (!weak) {
				if (canceledAfter) {
					QFile::remove(finalPath);
					QFile::remove(partPath);
				}
				return;
			}
			if (const auto cit = _taggingCancel.find(videoId);
				cit != _taggingCancel.end() && cit->second == cancelFlag) {
				_taggingCancel.erase(cit);
			}
			const auto genIt = _itemGen.find(videoId);
			const auto stale = (genIt == _itemGen.end() || genIt->second != gen);
			if (canceledAfter || stale || cancelFlag->load(std::memory_order_acquire)) {
				QFile::remove(finalPath);
				QFile::remove(partPath);
				pumpQueue();
				return;
			}
			if (!ok) {
				finishWithError(videoId, err);
				return;
			}
			_registry.registerRecord(record);
			saveRegistry();
			if (auto *item = findItem(videoId)) {
				item->status = DownloadStatus::Done;
				item->progress = 100;
				item->savedPath = finalPath;
				item->error.clear();
			}
			Library::Instance().rescan();
			_changes.fire({});
			pumpQueue();
		});
	});
}

void DownloadManager::abortTransfer(
		const QString &videoId,
		DownloadStatus nextStatus,
		const QString &error) {
	if (const auto it = _active.find(videoId); it != _active.end()) {
		auto tr = std::move(it->second);
		_active.erase(it);
		tr->canceled = true;
		if (tr->audioReply) {
			tr->audioReply->disconnect();
			tr->audioReply->abort();
			tr->audioReply->deleteLater();
			tr->audioReply = nullptr;
		}
		if (tr->coverReply) {
			tr->coverReply->disconnect();
			tr->coverReply->abort();
			tr->coverReply->deleteLater();
			tr->coverReply = nullptr;
		}
		if (tr->file) {
			tr->file->close();
			tr->file.reset();
		}
		if (!tr->partPath.isEmpty()) {
			QFile::remove(tr->partPath);
		}
	}
	if (auto *item = findItem(videoId)) {
		item->status = nextStatus;
		item->error = error;
		if (nextStatus != DownloadStatus::Done) {
			item->progress = 0;
		}
	}
	_changes.fire({});
}

void DownloadManager::finishWithError(
		const QString &videoId,
		const QString &error) {
	if (auto *item = findItem(videoId)) {
		item->status = DownloadStatus::Failed;
		item->error = error;
		item->progress = 0;
	}
	_changes.fire({});
	pumpQueue();
}

} // namespace MZGram::Player
