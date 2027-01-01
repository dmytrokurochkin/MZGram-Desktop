/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_youtube.h"

#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_options.h"
#include "mzgram/mzgram_player_engine.h"
#include "mzgram/mzgram_player_http_loader.h"
#include "ui/image/image_prepare.h"

#include <crl/crl_async.h>
#include <crl/crl_on_main.h>

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace MZGram::Player {
namespace {

constexpr auto kRequestTimeoutMs = 15000;
constexpr auto kStreamCacheTtlMs = crl::time(10 * 60 * 1000);
constexpr auto kMaxStreamCacheEntries = 16;
constexpr auto kHomeCacheTtlSec = qint64(6 * 3600);
constexpr auto kThumbSide = 144;
constexpr auto kMaxThumbCache = 300;
constexpr auto kMaxThumbConcurrent = 4;
constexpr auto kMaxThumbQueue = 32;
constexpr auto kThumbTimeoutMs = 10000;
constexpr auto kMaxThumbBytes = 2 * 1024 * 1024;

const char kUaWeb[] =
	"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
	"(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";

struct ClientProfile {
	const char *name;
	const char *version;
	const char *clientId;
	const char *userAgent;
	const char *deviceMake;
	const char *deviceModel;
	const char *osName;
	const char *osVersion;
};

// Verified live against YouTube InnerTube /player (2026-12-31):
// VISIONOS & IOS both return HTTP 206 audio/mp4 and audio/webm streams.
constexpr ClientProfile kStreamProfiles[] = {
	{
		"VISIONOS",
		"0.1",
		"101",
		"Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 "
			"(KHTML, like Gecko) Version/17.0 Safari/605.1.15",
		"Apple",
		"RealityDevice14,1",
		"visionOS",
		"1.3.21O771",
	},
	{
		"IOS",
		"20.10.4",
		"5",
		"com.google.ios.youtube/20.10.4 (iPhone16,2; U; CPU iOS 18_3_2 like Mac OS X;)",
		"Apple",
		"iPhone16,2",
		"iPhone",
		"18.3.2.22D82",
	},
};

std::unique_ptr<YouTubeClient> SingleYouTube;

[[nodiscard]] QJsonObject MakeWebRemixContext(const QString &visitorData) {
	QJsonObject client;
	client[u"clientName"_q] = u"WEB_REMIX"_q;
	client[u"clientVersion"_q] = u"1.20251201.01.00"_q;
	client[u"hl"_q] = u"en"_q;
	client[u"gl"_q] = u"US"_q;
	if (!visitorData.isEmpty()) {
		client[u"visitorData"_q] = visitorData;
	}
	QJsonObject ctx;
	ctx[u"client"_q] = client;
	return ctx;
}

[[nodiscard]] QString SearchParamsForKind(SearchKind kind) {
	switch (kind) {
	case SearchKind::Tracks: return u"EgWKAQIIAWoKEAkQBRAKEAMQBA%3D%3D"_q;
	case SearchKind::Albums: return u"EgWKAQIYAWoKEAkQBRAKEAMQBA%3D%3D"_q;
	case SearchKind::Artists: return u"EgWKAQIgAWoKEAkQBRAKEAMQBA%3D%3D"_q;
	case SearchKind::All: return QString();
	}
	return QString();
}

[[nodiscard]] QString SmallThumbRequestUrl(const QString &url) {
	if (!url.contains(u"googleusercontent.com"_q, Qt::CaseInsensitive)
		&& !url.contains(u"ggpht.com"_q, Qt::CaseInsensitive)) {
		return url;
	}
	const auto eq = url.lastIndexOf('=');
	if (eq > 0 && url.mid(eq + 1).startsWith('w')) {
		return url.left(eq + 1) + u"w180-h180-l90-rj"_q;
	}
	return url;
}

[[nodiscard]] QImage DecodeSmallSquareThumb(const QByteArray &bytes) {
	if (bytes.isEmpty() || bytes.size() > kMaxThumbBytes) {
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
	if (side > kThumbSide) {
		img = img.scaled(
			kThumbSide,
			kThumbSide,
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation);
	}
	img.setDevicePixelRatio(1.);
	return std::move(img).convertToFormat(
		QImage::Format_ARGB32_Premultiplied);
}

} // namespace

YouTubeClient &YouTubeClient::Instance() {
	if (!SingleYouTube) {
		SingleYouTube = std::make_unique<YouTubeClient>();
	}
	return *SingleYouTube;
}

void YouTubeClient::Shutdown() {
	SingleYouTube.reset();
}

YouTubeClient::YouTubeClient()
: _network(std::make_shared<QNetworkAccessManager>())
, _thumbRetryTimer([=] {
	// Whoever shows the covers repaints and asks for the missing ones.
	scheduleThumbnailRetry();
	_thumbLoaded.fire(QString());
}) {
}

YouTubeClient::~YouTubeClient() {
	for (auto &[url, rep] : base::take(_thumbActive)) {
		if (rep) {
			rep->disconnect();
			rep->abort();
			rep->deleteLater();
		}
	}
	_thumbQueue.clear();
}

void YouTubeClient::attachToEngine() {
	if (_attachedToEngine) {
		return;
	}
	_attachedToEngine = true;

	auto &engine = Engine::Instance();
	engine.setYouTubeLoaderFactory([](
			const QueueTrack &track,
			Fn<void(std::unique_ptr<::Media::Streaming::Loader>, crl::time)> ready,
			Fn<void(QString)> failed) {
		if (!PlayerYouTube()) {
			failed(TrNow("player_yt_disabled"));
			return;
		}
		auto &yt = YouTubeClient::Instance();
		const auto videoId = track.videoId;
		// Instant offline cache hit!
		if (const auto cached = yt.cachedFileFor(videoId); !cached.isEmpty()) {
			HttpRangeLoader::Options opts;
			opts.cachePath = cached;
			opts.size = QFileInfo(cached).size();
			ready(std::make_unique<HttpRangeLoader>(std::move(opts)), track.durationMs);
			return;
		}
		yt.resolveStream(
			videoId,
			false,
			false,
			[=](YouTubeStream stream) {
				auto &client = YouTubeClient::Instance();
				client.enforceCacheLimit();
				HttpRangeLoader::Options opts;
				opts.url = stream.url;
				opts.size = stream.contentLength;
				opts.userAgent = stream.userAgent;
				opts.cachePath = client.cacheDir() + u"/"_q + videoId + stream.extension();
				opts.refresher = [videoId](Fn<void(QString, int64)> done) {
					YouTubeClient::Instance().resolveStream(
						videoId,
						false,
						true,
						[=](YouTubeStream fresh) {
							done(fresh.url, fresh.contentLength);
						},
						[=](QString) {
							done(QString(), 0);
						});
				};
				ready(
					std::make_unique<HttpRangeLoader>(std::move(opts)),
					stream.durationMs > 0 ? stream.durationMs : track.durationMs);
			},
			std::move(failed));
	});

	engine.setRadioAutoExtend([](
			const QueueTrack &seed,
			Fn<void(std::vector<QueueTrack>)> done) {
		if (!PlayerYouTube() || seed.videoId.isEmpty()) {
			done({});
			return;
		}
		YouTubeClient::Instance().fetchRadio(
			seed.videoId,
			[seedId = seed.id, done = std::move(done)](
					std::vector<SearchItem> items) {
				std::vector<QueueTrack> tracks;
				for (auto &it : items) {
					if (it.kind != SearchKind::Tracks
						|| !it.track.valid()
						|| it.track.id == seedId) {
						continue;
					}
					tracks.push_back(std::move(it.track));
				}
				done(std::move(tracks));
			},
			[done](QString) {
				done({});
			});
	});
}

void YouTubeClient::ensureVisitorData(Fn<void(QString)> ready) {
	if (!_visitorData.isEmpty()) {
		ready(_visitorData);
		return;
	}
	_visitorWaiters.push_back(std::move(ready));
	if (_fetchingVisitor) {
		return;
	}
	_fetchingVisitor = true;
	QJsonObject body;
	QJsonObject client;
	client[u"clientName"_q] = u"WEB"_q;
	client[u"clientVersion"_q] = u"2.20251201.01.00"_q;
	QJsonObject ctx;
	ctx[u"client"_q] = client;
	body[u"context"_q] = ctx;

	const auto guard = base::make_weak(this);
	postInnerTube(
		QUrl(u"https://www.youtube.com/youtubei/v1/visitor_id?prettyPrint=false"_q),
		QJsonDocument(body).toJson(QJsonDocument::Compact),
		QString::fromLatin1(kUaWeb),
		{},
		{},
		QString(),
		false,
		[=](QByteArray bytes) {
			if (!guard) return;
			_fetchingVisitor = false;
			const auto doc = QJsonDocument::fromJson(bytes);
			_visitorData = doc.object()
				.value(u"responseContext"_q).toObject()
				.value(u"visitorData"_q).toString();
			auto waiters = base::take(_visitorWaiters);
			for (auto &cb : waiters) {
				cb(_visitorData);
			}
		},
		[=](QString) {
			if (!guard) return;
			_fetchingVisitor = false;
			auto waiters = base::take(_visitorWaiters);
			for (auto &cb : waiters) {
				cb(QString());
			}
		});
}

void YouTubeClient::postInnerTube(
		const QUrl &url,
		const QByteArray &body,
		const QString &userAgent,
		const QByteArray &clientId,
		const QByteArray &clientVersion,
		const QString &visitorData,
		bool isMusicOrigin,
		Fn<void(QByteArray)> done,
		Fn<void(QString)> fail) {
	if (!PlayerYouTube()) {
		fail(TrNow("player_yt_disabled"));
		return;
	}
	QNetworkRequest req(url);
	req.setTransferTimeout(kRequestTimeoutMs);
	req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json; charset=UTF-8");
	req.setRawHeader("User-Agent", userAgent.toUtf8());
	if (!clientId.isEmpty()) {
		req.setRawHeader("X-YouTube-Client-Name", clientId);
	}
	if (!clientVersion.isEmpty()) {
		req.setRawHeader("X-YouTube-Client-Version", clientVersion);
	}
	if (!visitorData.isEmpty()) {
		req.setRawHeader("X-Goog-Visitor-Id", visitorData.toUtf8());
	}
	if (isMusicOrigin) {
		req.setRawHeader("Origin", "https://music.youtube.com");
		req.setRawHeader("Referer", "https://music.youtube.com/");
	}

	const auto guard = base::make_weak(this);
	auto *reply = _network->post(req, body);
	QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
		const auto cleanup = gsl::finally([&] { reply->deleteLater(); });
		if (!guard) {
			return;
		}
		if (reply->error() != QNetworkReply::NoError) {
			fail(reply->errorString());
			return;
		}
		done(reply->readAll());
	});
}

void YouTubeClient::search(
		const QString &query,
		SearchKind kind,
		Fn<void(std::vector<SearchItem>)> done,
		Fn<void(QString)> fail) {
	if (!PlayerYouTube() || query.trimmed().isEmpty()) {
		fail(TrNow("player_yt_disabled"));
		return;
	}
	const auto guard = base::make_weak(this);
	ensureVisitorData([=](QString vd) {
		if (!guard) return;
		const auto doRequest = [=](const QString &params, Fn<void(std::vector<SearchItem>)> onDone) {
			QJsonObject body;
			body[u"context"_q] = MakeWebRemixContext(vd);
			body[u"query"_q] = query.trimmed();
			if (!params.isEmpty()) {
				body[u"params"_q] = params;
			}
			postInnerTube(
				QUrl(u"https://music.youtube.com/youtubei/v1/search?prettyPrint=false"_q),
				QJsonDocument(body).toJson(QJsonDocument::Compact),
				QString::fromLatin1(kUaWeb),
				"67",
				"1.20251201.01.00",
				vd,
				true,
				[=](QByteArray bytes) {
					crl::async([=] {
						auto parsed = ParseYouTubeSearchResponse(bytes);
						crl::on_main(guard, [=, parsed = std::move(parsed)]() mutable {
							onDone(std::move(parsed));
						});
					});
				},
				fail);
		};
		const auto params = SearchParamsForKind(kind);
		doRequest(params, [=](std::vector<SearchItem> results) {
			if (results.empty() && !params.isEmpty()) {
				// Fallback to unfiltered search when filtered returns empty.
				doRequest(QString(), done);
				return;
			}
			done(std::move(results));
		});
	});
}

void YouTubeClient::fetchHome(
		Fn<void(std::vector<SearchItem>)> done,
		Fn<void(QString)> fail,
		bool forceRefresh) {
	if (!PlayerYouTube()) {
		fail(TrNow("player_yt_disabled"));
		return;
	}
	if (!forceRefresh) {
		const auto cached = loadCachedHome();
		if (!cached.empty()) {
			done(cached);
		}
	}
	const auto guard = base::make_weak(this);
	ensureVisitorData([=](QString vd) {
		if (!guard) return;
		QJsonObject body;
		body[u"context"_q] = MakeWebRemixContext(vd);
		body[u"browseId"_q] = u"FEmusic_home"_q;
		postInnerTube(
			QUrl(u"https://music.youtube.com/youtubei/v1/browse?prettyPrint=false"_q),
			QJsonDocument(body).toJson(QJsonDocument::Compact),
			QString::fromLatin1(kUaWeb),
			"67",
			"1.20251201.01.00",
			vd,
			true,
			[=](QByteArray bytes) {
				crl::async([=] {
					auto items = ParseYouTubeHomeResponse(bytes);
					crl::on_main(guard, [=, items = std::move(items)]() mutable {
						if (!items.empty()) {
							saveHomeCache(items);
						}
						done(std::move(items));
					});
				});
			},
			fail);
	});
}

void YouTubeClient::fetchBrowse(
		const QString &browseId,
		Fn<void(YouTubeBrowsePage)> done,
		Fn<void(QString)> fail) {
	if (!PlayerYouTube() || browseId.isEmpty()) {
		fail(TrNow("player_yt_disabled"));
		return;
	}
	const auto guard = base::make_weak(this);
	ensureVisitorData([=](QString vd) {
		if (!guard) return;
		QJsonObject body;
		body[u"context"_q] = MakeWebRemixContext(vd);
		body[u"browseId"_q] = browseId;
		postInnerTube(
			QUrl(u"https://music.youtube.com/youtubei/v1/browse?prettyPrint=false"_q),
			QJsonDocument(body).toJson(QJsonDocument::Compact),
			QString::fromLatin1(kUaWeb),
			"67",
			"1.20251201.01.00",
			vd,
			true,
			[=](QByteArray bytes) {
				crl::async([=] {
					auto page = ParseYouTubeBrowseResponse(bytes, browseId);
					crl::on_main(guard, [=, page = std::move(page)]() mutable {
						if (!page.ok) {
							fail(TrNow("player_yt_unavailable"));
						} else {
							done(std::move(page));
						}
					});
				});
			},
			fail);
	});
}

void YouTubeClient::fetchRadio(
		const QString &videoId,
		Fn<void(std::vector<SearchItem>)> done,
		Fn<void(QString)> fail) {
	if (!PlayerYouTube() || videoId.isEmpty()) {
		fail(TrNow("player_yt_disabled"));
		return;
	}
	const auto guard = base::make_weak(this);
	ensureVisitorData([=](QString vd) {
		if (!guard) return;
		QJsonObject body;
		body[u"context"_q] = MakeWebRemixContext(vd);
		body[u"videoId"_q] = videoId;
		body[u"playlistId"_q] = u"RDAMVM"_q + videoId;
		body[u"isAudioOnly"_q] = true;
		postInnerTube(
			QUrl(u"https://music.youtube.com/youtubei/v1/next?prettyPrint=false"_q),
			QJsonDocument(body).toJson(QJsonDocument::Compact),
			QString::fromLatin1(kUaWeb),
			"67",
			"1.20251201.01.00",
			vd,
			true,
			[=](QByteArray bytes) {
				crl::async([=] {
					auto items = ParseYouTubeRadioResponse(bytes);
					crl::on_main(guard, [=, items = std::move(items)]() mutable {
						done(std::move(items));
					});
				});
			},
			fail);
	});
}

void YouTubeClient::resolveStream(
		const QString &videoId,
		bool preferMp4,
		bool forceFresh,
		Fn<void(YouTubeStream)> done,
		Fn<void(QString)> fail) {
	if (!PlayerYouTube() || videoId.isEmpty()) {
		fail(TrNow("player_yt_disabled"));
		return;
	}
	const auto cacheKey = videoId + (preferMp4 ? u":mp4"_q : u":play"_q);
	if (!forceFresh) {
		if (const auto it = _streamCache.find(cacheKey); it != _streamCache.end()) {
			if (crl::now() - it->second.resolvedAt < kStreamCacheTtlMs) {
				done(it->second.stream);
				return;
			}
			_streamCache.erase(it);
		}
	}
	const auto guard = base::make_weak(this);
	ensureVisitorData([=](QString vd) {
		if (!guard) return;
		resolveStreamWithProfile(videoId, preferMp4, vd, 0, done, fail);
	});
}

void YouTubeClient::resolveStreamWithProfile(
		const QString &videoId,
		bool preferMp4,
		const QString &visitorData,
		int profileIndex,
		Fn<void(YouTubeStream)> done,
		Fn<void(QString)> fail) {
	constexpr auto kProfileCount = int(std::size(kStreamProfiles));
	if (profileIndex >= kProfileCount) {
		fail(TrNow("player_yt_unavailable"));
		return;
	}
	const auto &p = kStreamProfiles[profileIndex];
	QJsonObject client;
	client[u"clientName"_q] = QString::fromLatin1(p.name);
	client[u"clientVersion"_q] = QString::fromLatin1(p.version);
	client[u"hl"_q] = u"en"_q;
	client[u"gl"_q] = u"US"_q;
	client[u"deviceMake"_q] = QString::fromLatin1(p.deviceMake);
	client[u"deviceModel"_q] = QString::fromLatin1(p.deviceModel);
	client[u"osName"_q] = QString::fromLatin1(p.osName);
	client[u"osVersion"_q] = QString::fromLatin1(p.osVersion);
	if (!visitorData.isEmpty()) {
		client[u"visitorData"_q] = visitorData;
	}
	QJsonObject ctx;
	ctx[u"client"_q] = client;
	QJsonObject body;
	body[u"videoId"_q] = videoId;
	body[u"contentCheckOk"_q] = true;
	body[u"racyCheckOk"_q] = true;
	body[u"context"_q] = ctx;

	const auto ua = QString::fromLatin1(p.userAgent);
	const auto guard = base::make_weak(this);
	postInnerTube(
		QUrl(u"https://www.youtube.com/youtubei/v1/player?prettyPrint=false"_q),
		QJsonDocument(body).toJson(QJsonDocument::Compact),
		ua,
		QByteArray(p.clientId),
		QByteArray(p.version),
		visitorData,
		false,
		[=](QByteArray bytes) {
			if (!guard) return;
			const auto parsed = ParseYouTubePlayerResponse(bytes, preferMp4, ua);
			if (parsed.ok) {
				const auto key = videoId + (preferMp4 ? u":mp4"_q : u":play"_q);
				if (int(_streamCache.size()) >= kMaxStreamCacheEntries) {
					_streamCache.clear();
				}
				_streamCache[key] = CachedStream{
					.stream = parsed.stream,
					.resolvedAt = crl::now(),
					.preferMp4 = preferMp4,
				};
				done(parsed.stream);
				return;
			}
			// Try fallback profile if one remains; never bypass DRM/bot check.
			if (profileIndex + 1 < kProfileCount) {
				resolveStreamWithProfile(
					videoId,
					preferMp4,
					visitorData,
					profileIndex + 1,
					done,
					fail);
			} else {
				const auto msg = !parsed.reason.isEmpty()
					? parsed.reason
					: (parsed.error == YouTubeStreamError::InvalidResponse)
					? TrNow("player_yt_err_invalid")
					: (parsed.error == YouTubeStreamError::NoPlayableAudio)
					? TrNow("player_yt_err_no_audio")
					: TrNow("player_yt_unavailable");
				fail(msg);
			}
		},
		[=](QString err) {
			if (!guard) return;
			if (profileIndex + 1 < kProfileCount) {
				resolveStreamWithProfile(
					videoId,
					preferMp4,
					visitorData,
					profileIndex + 1,
					done,
					fail);
			} else {
				fail(err);
			}
		});
}

QString YouTubeClient::cacheDir() const {
	return cWorkingDir() + u"tdata/mzgram_yt_cache"_q;
}

QString YouTubeClient::cachedFileFor(const QString &videoId) const {
	if (videoId.isEmpty()) {
		return QString();
	}
	const auto base = cacheDir() + u"/"_q + videoId;
	for (const auto *ext : { ".webm", ".m4a" }) {
		const auto path = base + QLatin1String(ext);
		if (QFileInfo::exists(path) && QFileInfo(path).size() > 0) {
			return path;
		}
	}
	return QString();
}

qint64 YouTubeClient::cacheSizeBytes() const {
	qint64 total = 0;
	QDirIterator it(cacheDir(), QDir::Files);
	while (it.hasNext()) {
		total += QFileInfo(it.next()).size();
	}
	return total;
}

void YouTubeClient::enforceCacheLimit() {
	const auto dir = cacheDir();
	crl::async([=] {
		std::vector<CacheFileEntry> entries;
		QDirIterator it(dir, QDir::Files);
		while (it.hasNext()) {
			const auto p = it.next();
			if (p.endsWith(u".tmp"_q)) {
				continue;
			}
			const auto fi = QFileInfo(p);
			entries.push_back({
				.path = p,
				.sizeBytes = fi.size(),
				.lastModifiedSec = fi.lastModified().toSecsSinceEpoch(),
			});
		}
		const auto evict = SelectCacheFilesToEvict(std::move(entries));
		for (const auto &p : evict) {
			QFile::remove(p);
		}
	});
}

void YouTubeClient::clearCache() {
	_streamCache.clear();
	QDir dir(cacheDir());
	if (dir.exists()) {
		dir.removeRecursively();
	}
}

void YouTubeClient::saveHomeCache(const std::vector<SearchItem> &items) const {
	if (!qEnvironmentVariableIsEmpty("MZGRAM_SCENES")) {
		return;
	}
	QJsonObject root;
	root[u"ts"_q] = QDateTime::currentSecsSinceEpoch();
	QJsonArray arr;
	const auto limit = std::min(int(items.size()), 36);
	for (auto i = 0; i < limit; ++i) {
		const auto &it = items[i];
		QJsonObject o;
		o[u"k"_q] = int(it.kind);
		o[u"id"_q] = it.id;
		o[u"vid"_q] = it.track.videoId;
		o[u"bid"_q] = it.browseId;
		o[u"t"_q] = it.title;
		o[u"a"_q] = it.artist;
		o[u"al"_q] = it.album;
		o[u"dur"_q] = it.durationMs;
		o[u"cov"_q] = it.coverUrl;
		arr.append(o);
	}
	root[u"items"_q] = arr;
	const auto path = cWorkingDir() + u"tdata/mzgram_yt_home_cache.json"_q;
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile f(path);
	if (f.open(QIODevice::WriteOnly)) {
		f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
		f.commit();
	}
}

std::vector<SearchItem> YouTubeClient::loadCachedHome() const {
	std::vector<SearchItem> out;
	if (!qEnvironmentVariableIsEmpty("MZGRAM_SCENES")) {
		return out;
	}
	QFile f(cWorkingDir() + u"tdata/mzgram_yt_home_cache.json"_q);
	if (!f.open(QIODevice::ReadOnly)) {
		return out;
	}
	const auto root = QJsonDocument::fromJson(f.readAll()).object();
	const auto ts = root.value(u"ts"_q).toVariant().toLongLong();
	if (QDateTime::currentSecsSinceEpoch() - ts > kHomeCacheTtlSec) {
		return out;
	}
	for (const auto &v : root.value(u"items"_q).toArray()) {
		const auto o = v.toObject();
		SearchItem it;
		it.kind = SearchKind(o.value(u"k"_q).toInt(int(SearchKind::Tracks)));
		it.source = TrackSource::YouTube;
		it.id = o.value(u"id"_q).toString();
		it.browseId = o.value(u"bid"_q).toString();
		it.title = o.value(u"t"_q).toString();
		it.artist = o.value(u"a"_q).toString();
		it.album = o.value(u"al"_q).toString();
		it.durationMs = o.value(u"dur"_q).toVariant().toLongLong();
		it.coverUrl = o.value(u"cov"_q).toString();
		it.sourceLabel = u"YouTube"_q;
		if (it.kind == SearchKind::Tracks) {
			it.track.source = TrackSource::YouTube;
			it.track.id = it.id;
			it.track.videoId = o.value(u"vid"_q).toString();
			it.track.browseId = it.browseId;
			it.track.title = it.title;
			it.track.artist = it.artist;
			it.track.album = it.album;
			it.track.durationMs = it.durationMs;
			it.track.coverUrl = it.coverUrl;
			it.track.sourceLabel = u"YouTube"_q;
		}
		if (it.valid()) {
			out.push_back(std::move(it));
		}
	}
	return out;
}

QImage YouTubeClient::thumbnailFor(const QString &coverUrl) {
	if (coverUrl.isEmpty()) {
		return QImage();
	}
	if (const auto it = _demoThumbs.find(coverUrl); it != _demoThumbs.end()) {
		return it->second;
	}
	if (const auto it = _thumbCache.find(coverUrl); it != _thumbCache.end()) {
		return it->second;
	}
	if (_thumbActive.contains(coverUrl) || thumbnailWaitsForRetry(coverUrl)) {
		return QImage();
	}
	if (!PlayerYouTube() || !qEnvironmentVariableIsEmpty("MZGRAM_SCENES")) {
		return QImage();
	}
	const auto existing = std::find(
		_thumbQueue.begin(),
		_thumbQueue.end(),
		coverUrl);
	if (existing == _thumbQueue.end()) {
		_thumbQueue.push_front(coverUrl);
		while (int(_thumbQueue.size()) > kMaxThumbQueue) {
			_thumbQueue.pop_back();
		}
	}
	pumpThumbnailQueue();
	return QImage();
}

void YouTubeClient::pumpThumbnailQueue() {
	if (!PlayerYouTube() || !qEnvironmentVariableIsEmpty("MZGRAM_SCENES")) {
		_thumbQueue.clear();
		return;
	}
	while (int(_thumbActive.size()) < kMaxThumbConcurrent
		&& !_thumbQueue.empty()) {
		const auto url = _thumbQueue.front();
		_thumbQueue.pop_front();
		if (url.isEmpty()
			|| _thumbCache.contains(url)
			|| _thumbActive.contains(url)
			|| thumbnailWaitsForRetry(url)) {
			continue;
		}
		QNetworkRequest req{ QUrl(SmallThumbRequestUrl(url)) };
		req.setAttribute(
			QNetworkRequest::RedirectPolicyAttribute,
			QNetworkRequest::NoLessSafeRedirectPolicy);
		req.setTransferTimeout(kThumbTimeoutMs);
		auto *reply = _network->get(req);
		const auto guarded = QPointer<QNetworkReply>(reply);
		_thumbActive.emplace(url, guarded);
		const auto weak = base::make_weak(this);
		QObject::connect(
			reply,
			&QNetworkReply::finished,
			reply,
			crl::guard(this, [=] {
				if (!guarded) {
					return;
				}
				const auto cleanup = gsl::finally([&] {
					guarded->deleteLater();
				});
				_thumbActive.remove(url);
				if (guarded->error() != QNetworkReply::NoError) {
					const auto error = guarded->error();
					thumbnailFailed(
						url,
						(error == QNetworkReply::ContentNotFoundError)
							|| (error == QNetworkReply::ContentGoneError));
					pumpThumbnailQueue();
					return;
				}
				const auto bytes = guarded->readAll();
				pumpThumbnailQueue();
				if (bytes.isEmpty() || bytes.size() > kMaxThumbBytes) {
					thumbnailFailed(url, !bytes.isEmpty());
					return;
				}
				crl::async([=] {
					auto img = DecodeSmallSquareThumb(bytes);
					crl::on_main(weak, [=, img = std::move(img)]() mutable {
						if (img.isNull()) {
							thumbnailFailed(url, true);
							return;
						}
						_thumbFailures.remove(url);
						if (!_thumbCache.contains(url)) {
							while (int(_thumbOrder.size()) >= kMaxThumbCache) {
								_thumbCache.remove(_thumbOrder.front());
								_thumbOrder.pop_front();
							}
							_thumbOrder.push_back(url);
						}
						_thumbCache[url] = std::move(img);
						_thumbLoaded.fire_copy(url);
					});
				});
			}));
	}
}

bool YouTubeClient::thumbnailWaitsForRetry(const QString &url) const {
	const auto i = _thumbFailures.find(url);
	return (i != end(_thumbFailures))
		&& (!i->second.retryAt || i->second.retryAt > crl::now());
}

void YouTubeClient::thumbnailFailed(const QString &url, bool permanent) {
	auto &failure = _thumbFailures[url];
	const auto delay = ThumbRetryDelayMs(++failure.count, permanent);
	failure.retryAt = (delay < 0) ? 0 : (crl::now() + delay);
	scheduleThumbnailRetry();
}

void YouTubeClient::scheduleThumbnailRetry() {
	const auto now = crl::now();
	auto nearest = crl::time();
	for (const auto &[url, failure] : _thumbFailures) {
		// The ones in the past are only waiting to be painted.
		if (failure.retryAt > now
			&& (!nearest || failure.retryAt < nearest)) {
			nearest = failure.retryAt;
		}
	}
	if (nearest) {
		_thumbRetryTimer.callOnce(nearest - now);
	} else {
		_thumbRetryTimer.cancel();
	}
}

void YouTubeClient::setDemoThumbnail(const QString &coverUrl, QImage image) {
	if (coverUrl.isEmpty() || image.isNull()) {
		return;
	}
	_demoThumbs[coverUrl] = std::move(image);
	_thumbLoaded.fire_copy(coverUrl);
}

void YouTubeClient::clearDemoThumbnails() {
	_demoThumbs.clear();
}

} // namespace MZGram::Player
