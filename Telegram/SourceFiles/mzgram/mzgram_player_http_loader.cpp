/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_http_loader.h"

#include "mzgram/mzgram_player_queue_rules.h"
#include "storage/cache/storage_cache_types.h"

#include <crl/crl_async.h>
#include <crl/crl_on_main.h>

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace MZGram::Player {
namespace {

using ::Media::Streaming::LoadedPart;
using ::Media::Streaming::SpeedEstimate;

constexpr auto kFirstFetchParts = int64(2); // 256 KiB
constexpr auto kNextFetchParts = int64(4); // 512 KiB
constexpr auto kMaxPrefetchedParts = 10; // ~1.25 MiB
constexpr auto kRequestTimeoutMs = 20000;

[[nodiscard]] std::shared_ptr<QNetworkAccessManager> SharedStreamNetwork() {
	static auto weak = std::weak_ptr<QNetworkAccessManager>();
	auto result = weak.lock();
	if (!result) {
		result = std::make_shared<QNetworkAccessManager>();
		weak = result;
	}
	return result;
}

} // namespace

HttpRangeLoader::HttpRangeLoader(Options options)
: _url(std::move(options.url))
, _size(options.size)
, _userAgent(std::move(options.userAgent))
, _cachePath(std::move(options.cachePath))
, _refresher(std::move(options.refresher))
, _network(SharedStreamNetwork()) {
	if (!_cachePath.isEmpty()) {
		const auto info = QFileInfo(_cachePath);
		if (info.exists() && info.size() > 0) {
			_useDiskCache = true;
			_size = info.size();
		}
	}
	if (_size <= 0) {
		fail();
	}
}

HttpRangeLoader::~HttpRangeLoader() {
	stopOnMain();
}

Storage::Cache::Key HttpRangeLoader::baseCacheKey() const {
	return {};
}

int64 HttpRangeLoader::size() const {
	return _size;
}

void HttpRangeLoader::load(int64 offset) {
	crl::on_main(this, [=] {
		loadOnMain(offset);
	});
}

void HttpRangeLoader::loadOnMain(int64 offset) {
	if (_stopped || _failed) {
		return;
	}
	if (offset < 0 || offset >= _size) {
		fail();
		return;
	}
	if (_useDiskCache) {
		loadFromDisk(offset);
		return;
	}
	if (const auto it = _prefetched.find(offset); it != _prefetched.end()) {
		auto bytes = std::move(it->second);
		_prefetched.erase(it);
		emitPart(offset, std::move(bytes));
		return;
	}
	if (_refreshing) {
		if (!ranges::contains(_waitingAfterRefresh, offset)) {
			_waitingAfterRefresh.push_back(offset);
		}
		return;
	}
	if (_active.contains(offset)) {
		return;
	}
	loadFromNetwork(offset);
}

void HttpRangeLoader::loadFromDisk(int64 offset) {
	const auto path = _cachePath;
	const auto expectedSize = _size;
	const auto partSize = kPartSize;
	const auto guard = base::make_weak(this);
	crl::async([=] {
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly) || !file.seek(offset)) {
			crl::on_main(guard, [=] { fail(); });
			return;
		}
		auto bytes = file.read(partSize);
		const auto ok = !bytes.isEmpty()
			&& ((bytes.size() == partSize)
				|| (offset + bytes.size() == expectedSize));
		crl::on_main(guard, [=, bytes = std::move(bytes)]() mutable {
			if (!ok) {
				fail();
			} else {
				emitPart(offset, std::move(bytes));
			}
		});
	});
}

void HttpRangeLoader::loadFromNetwork(int64 offset) {
	const auto partsCount = _firstChunkDone ? kNextFetchParts : kFirstFetchParts;
	const auto range = ComputeHttpRange(offset, partsCount * kPartSize, _size);
	if (range.end < range.start) {
		fail();
		return;
	}
	QNetworkRequest request{ QUrl(_url) };
	request.setTransferTimeout(kRequestTimeoutMs);
	request.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::NoLessSafeRedirectPolicy);
	request.setRawHeader(
		"Range",
		QByteArray("bytes=")
			+ QByteArray::number(range.start)
			+ "-"
			+ QByteArray::number(range.end));
	if (!_userAgent.isEmpty()) {
		request.setRawHeader("User-Agent", _userAgent.toUtf8());
	}

	auto *reply = _network->get(request);
	const auto guarded = QPointer<QNetworkReply>(reply);
	_active.emplace(offset, guarded);
	QObject::connect(
		reply,
		&QNetworkReply::finished,
		reply,
		crl::guard(this, [=] {
			handleReply(offset, range.start, guarded);
		}));
}

void HttpRangeLoader::handleReply(
		int64 requestedOffset,
		int64 rangeStart,
		QPointer<QNetworkReply> reply) {
	if (!reply) {
		return;
	}
	const auto cleanup = gsl::finally([&] {
		reply->deleteLater();
	});
	const auto activeIt = _active.find(requestedOffset);
	if (activeIt == _active.end() || activeIt->second != reply) {
		// Canceled, superseded, or aborted during URL refresh: ignore.
		return;
	}
	_active.erase(activeIt);
	if (_stopped || _failed) {
		return;
	}
	const auto status = reply->attribute(
		QNetworkRequest::HttpStatusCodeAttribute).toInt();
	if ((status == 403 || status == 410) && _refresher) {
		if (_refreshing) {
			if (!ranges::contains(_waitingAfterRefresh, requestedOffset)) {
				_waitingAfterRefresh.push_back(requestedOffset);
			}
			return;
		}
		if (!_refreshedOnce) {
			if (!ranges::contains(_waitingAfterRefresh, requestedOffset)) {
				_waitingAfterRefresh.push_back(requestedOffset);
			}
			refreshUrlAndRetry();
			return;
		}
	}
	if (reply->error() != QNetworkReply::NoError
		|| (status != 200 && status != 206)) {
		fail();
		return;
	}
	const auto data = reply->readAll();
	if (data.isEmpty()) {
		fail();
		return;
	}
	_firstChunkDone = true;
	_refreshedOnce = false;

	// If the server returned 200 instead of 206, slice from rangeStart.
	const auto baseOffset = (status == 200) ? int64(0) : rangeStart;
	const auto sliceStart = requestedOffset - baseOffset;
	if (sliceStart < 0 || sliceStart >= data.size()) {
		fail();
		return;
	}

	// Slice into exact kPartSize chunks; emit requestedOffset immediately,
	// keep subsequent parts in _prefetched.
	auto cursor = sliceStart;
	auto currentOffset = requestedOffset;
	auto emittedRequested = false;
	while (cursor < data.size() && currentOffset < _size) {
		const auto remainingFile = _size - currentOffset;
		const auto want = std::min<int64>(kPartSize, remainingFile);
		if (data.size() - cursor < want) {
			break;
		}
		auto part = data.mid(int(cursor), int(want));
		recordSequentialCache(currentOffset, part);
		if (currentOffset == requestedOffset) {
			emittedRequested = true;
			emitPart(currentOffset, std::move(part));
		} else if (int(_prefetched.size()) < kMaxPrefetchedParts) {
			_prefetched[currentOffset] = std::move(part);
		}
		cursor += want;
		currentOffset += want;
	}
	if (!emittedRequested) {
		fail();
	}
}

void HttpRangeLoader::refreshUrlAndRetry() {
	if (_refreshing || _refreshedOnce || !_refresher) {
		return;
	}
	_refreshing = true;
	_refreshedOnce = true;

	// Abort any other active requests so they retry on the refreshed URL.
	for (auto &[off, rep] : base::take(_active)) {
		if (!ranges::contains(_waitingAfterRefresh, off)) {
			_waitingAfterRefresh.push_back(off);
		}
		if (rep) {
			rep->abort();
		}
	}

	const auto guard = base::make_weak(this);
	_refresher([=](QString newUrl, int64 newSize) {
		crl::on_main(guard, [=] {
			_refreshing = false;
			if (_stopped || _failed) {
				return;
			}
			if (newUrl.isEmpty()) {
				fail();
				return;
			}
			_url = newUrl;
			if (newSize > 0 && _size <= 0) {
				_size = newSize;
			}
			const auto pending = base::take(_waitingAfterRefresh);
			for (const auto off : pending) {
				loadOnMain(off);
			}
		});
	});
}

void HttpRangeLoader::emitPart(int64 offset, QByteArray bytes) {
	if (_stopped || _failed) {
		return;
	}
	crl::on_main(this, [=, bytes = std::move(bytes)]() mutable {
		if (!_stopped && !_failed) {
			_parts.fire({ offset, std::move(bytes) });
		}
	});
}

void HttpRangeLoader::recordSequentialCache(
		int64 offset,
		const QByteArray &bytes) {
	if (!_cacheEligible || _useDiskCache || _cachePath.isEmpty() || _size <= 0) {
		return;
	}
	if (offset != _cachedSequentialEnd) {
		if (offset > _cachedSequentialEnd) {
			_cacheEligible = false;
			if (_tempCacheFile) {
				_tempCacheFile->close();
				_tempCacheFile->remove();
				_tempCacheFile.reset();
			}
		}
		return;
	}
	if (!_tempCacheFile) {
		QDir().mkpath(QFileInfo(_cachePath).absolutePath());
		_tempCachePath = _cachePath + u".tmp"_q;
		_tempCacheFile = std::make_unique<QFile>(_tempCachePath);
		if (!_tempCacheFile->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			_tempCacheFile.reset();
			_cacheEligible = false;
			return;
		}
	}
	if (_tempCacheFile->write(bytes) != bytes.size()) {
		_tempCacheFile->close();
		_tempCacheFile->remove();
		_tempCacheFile.reset();
		_cacheEligible = false;
		return;
	}
	_cachedSequentialEnd += bytes.size();
	if (_cachedSequentialEnd == _size) {
		finalizeCacheFile();
	}
}

void HttpRangeLoader::finalizeCacheFile() {
	if (!_tempCacheFile) {
		return;
	}
	_tempCacheFile->flush();
	_tempCacheFile->close();
	const auto ok = (QFileInfo(_tempCachePath).size() == _size);
	_tempCacheFile.reset();
	if (ok) {
		QFile::remove(_cachePath);
		if (!QFile::rename(_tempCachePath, _cachePath)) {
			QFile::remove(_tempCachePath);
		}
	} else {
		QFile::remove(_tempCachePath);
	}
}

void HttpRangeLoader::fail() {
	if (_failed) {
		return;
	}
	_failed = true;
	crl::on_main(this, [=] {
		_parts.fire({ LoadedPart::kFailedOffset });
	});
}

void HttpRangeLoader::cancel(int64 offset) {
	crl::on_main(this, [=] {
		cancelOnMain(offset);
	});
}

void HttpRangeLoader::cancelOnMain(int64 offset) {
	if (const auto it = _active.find(offset); it != _active.end()) {
		const auto reply = it->second;
		_active.erase(it);
		if (reply) {
			reply->abort();
		}
	}
	_waitingAfterRefresh.erase(
		std::remove(
			_waitingAfterRefresh.begin(),
			_waitingAfterRefresh.end(),
			offset),
		_waitingAfterRefresh.end());
}

void HttpRangeLoader::resetPriorities() {
}

void HttpRangeLoader::setPriority(int priority) {
}

void HttpRangeLoader::stop() {
	crl::on_main(this, [=] {
		stopOnMain();
	});
}

void HttpRangeLoader::stopOnMain() {
	_stopped = true;
	for (auto &[off, rep] : base::take(_active)) {
		if (rep) {
			rep->disconnect();
			rep->abort();
			rep->deleteLater();
		}
	}
	_waitingAfterRefresh.clear();
	_prefetched.clear();
	if (_tempCacheFile) {
		_tempCacheFile->close();
		_tempCacheFile->remove();
		_tempCacheFile.reset();
	}
}

void HttpRangeLoader::tryRemoveFromQueue() {
}

rpl::producer<LoadedPart> HttpRangeLoader::parts() const {
	return _parts.events();
}

rpl::producer<SpeedEstimate> HttpRangeLoader::speedEstimate() const {
	return rpl::never<SpeedEstimate>();
}

void HttpRangeLoader::attachDownloader(
		not_null<Storage::StreamedFileDownloader*> downloader) {
	Unexpected("Downloader attached to HttpRangeLoader.");
}

void HttpRangeLoader::clearAttachedDownloader() {
	Unexpected("Downloader detached from HttpRangeLoader.");
}

} // namespace MZGram::Player
