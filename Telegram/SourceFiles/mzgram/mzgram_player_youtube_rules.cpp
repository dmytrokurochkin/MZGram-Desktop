/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_youtube_rules.h"

#include "base/basic_types.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>

#include <algorithm>
#include <functional>

namespace MZGram::Player {
namespace {

[[nodiscard]] QString ReadRunsText(const QJsonObject &obj) {
	const auto runs = obj.value(u"runs"_q).toArray();
	if (!runs.isEmpty()) {
		QString out;
		for (const auto &r : runs) {
			out += r.toObject().value(u"text"_q).toString();
		}
		return out.trimmed();
	}
	return obj.value(u"simpleText"_q).toString().trimmed();
}

[[nodiscard]] QString PickBestThumb(const QJsonObject &thumbContainer) {
	const auto arr = thumbContainer.value(u"thumbnails"_q).toArray();
	QString best;
	auto bestW = -1;
	for (const auto &v : arr) {
		const auto o = v.toObject();
		const auto u = o.value(u"url"_q).toString();
		const auto w = o.value(u"width"_q).toInt(0);
		if (!u.isEmpty() && w >= bestW) {
			best = u;
			bestW = w;
		}
	}
	if (best.startsWith(u"//"_q)) {
		best = u"https:"_q + best;
	}
	return best;
}

[[nodiscard]] QString ExtractThumbFromRenderer(const QJsonObject &o) {
	if (const auto t = o.value(u"thumbnail"_q).toObject(); !t.isEmpty()) {
		if (const auto mt = t.value(u"musicThumbnailRenderer"_q).toObject();
			!mt.isEmpty()) {
			const auto u = PickBestThumb(mt.value(u"thumbnail"_q).toObject());
			if (!u.isEmpty()) return u;
		}
		const auto u = PickBestThumb(t);
		if (!u.isEmpty()) return u;
	}
	if (const auto t = o.value(u"thumbnailRenderer"_q).toObject(); !t.isEmpty()) {
		const auto mt = t.value(u"musicThumbnailRenderer"_q).toObject();
		return PickBestThumb(mt.value(u"thumbnail"_q).toObject());
	}
	return QString();
}

[[nodiscard]] bool LooksLikeVideoId(const QString &s) {
	if (s.size() != 11) {
		return false;
	}
	for (const auto ch : s) {
		if (!ch.isLetterOrNumber() && ch != '_' && ch != '-') {
			return false;
		}
	}
	return true;
}

[[nodiscard]] SearchItem MakeSongSearchItem(
		const QString &videoId,
		const QString &title,
		const QString &artist,
		const QString &album,
		const QString &browseId,
		qint64 durationMs,
		const QString &coverUrl) {
	SearchItem it;
	it.kind = SearchKind::Tracks;
	it.source = TrackSource::YouTube;
	it.id = MakeYouTubeTrackId(videoId);
	it.browseId = browseId;
	it.title = title;
	it.artist = artist;
	it.album = album;
	it.durationMs = durationMs;
	it.coverUrl = UpgradeYouTubeThumbnailUrl(coverUrl, true);
	it.sourceLabel = u"YouTube"_q;

	QueueTrack t;
	t.source = TrackSource::YouTube;
	t.id = it.id;
	t.videoId = videoId;
	t.browseId = browseId;
	t.title = title;
	t.artist = artist;
	t.album = album;
	t.durationMs = durationMs;
	t.coverUrl = it.coverUrl;
	t.sourceLabel = u"YouTube"_q;
	it.track = std::move(t);
	return it;
}

[[nodiscard]] std::optional<SearchItem> ParseResponsiveItem(
		const QJsonObject &item,
		const QString &fallbackArtist = QString(),
		const QString &fallbackAlbum = QString(),
		const QString &fallbackCover = QString()) {
	const auto flexCols = item.value(u"flexColumns"_q).toArray();
	if (flexCols.isEmpty()) {
		return std::nullopt;
	}
	const auto col0Text = flexCols[0].toObject()
		.value(u"musicResponsiveListItemFlexColumnRenderer"_q).toObject()
		.value(u"text"_q).toObject();
	const auto title = ReadRunsText(col0Text);
	if (title.isEmpty()) {
		return std::nullopt;
	}

	// Look for videoId in playlistItemData, overlay, or col0 navigationEndpoint.
	QString videoId = item.value(u"playlistItemData"_q).toObject()
		.value(u"videoId"_q).toString();
	if (videoId.isEmpty()) {
		const auto runs0 = col0Text.value(u"runs"_q).toArray();
		if (!runs0.isEmpty()) {
			videoId = runs0[0].toObject()
				.value(u"navigationEndpoint"_q).toObject()
				.value(u"watchEndpoint"_q).toObject()
				.value(u"videoId"_q).toString();
		}
	}
	if (videoId.isEmpty()) {
		videoId = item.value(u"overlay"_q).toObject()
			.value(u"musicItemThumbnailOverlayRenderer"_q).toObject()
			.value(u"content"_q).toObject()
			.value(u"musicPlayButtonRenderer"_q).toObject()
			.value(u"playNavigationEndpoint"_q).toObject()
			.value(u"watchEndpoint"_q).toObject()
			.value(u"videoId"_q).toString();
	}

	const auto navBrowse = item.value(u"navigationEndpoint"_q).toObject()
		.value(u"browseEndpoint"_q).toObject();
	const auto browseId = navBrowse.value(u"browseId"_q).toString();
	const auto pageType = navBrowse
		.value(u"browseEndpointContextSupportedConfigs"_q).toObject()
		.value(u"browseEndpointContextMusicConfig"_q).toObject()
		.value(u"pageType"_q).toString();

	QString artist = fallbackArtist;
	QString album = fallbackAlbum;
	QString artistBrowseId;
	qint64 durationMs = 0;

	if (flexCols.size() > 1) {
		const auto runs = flexCols[1].toObject()
			.value(u"musicResponsiveListItemFlexColumnRenderer"_q).toObject()
			.value(u"text"_q).toObject()
			.value(u"runs"_q).toArray();
		for (const auto &rv : runs) {
			const auto ro = rv.toObject();
			const auto txt = ro.value(u"text"_q).toString().trimmed();
			if (txt.isEmpty() || txt == u"•"_q || txt == u"·"_q) {
				continue;
			}
			const auto dur = ParseYouTubeDurationMs(txt);
			if (dur > 0) {
				durationMs = dur;
				continue;
			}
			const auto rBrowse = ro.value(u"navigationEndpoint"_q).toObject()
				.value(u"browseEndpoint"_q).toObject()
				.value(u"browseId"_q).toString();
			if (rBrowse.startsWith(u"UC"_q) && artist.isEmpty()) {
				artist = txt;
				artistBrowseId = rBrowse;
			} else if ((rBrowse.startsWith(u"MPRE"_q) || rBrowse.startsWith(u"OLAK"_q))
				&& album.isEmpty()) {
				album = txt;
			} else if (artist.isEmpty()
				&& txt.compare(u"Song"_q, Qt::CaseInsensitive) != 0
				&& txt.compare(u"Video"_q, Qt::CaseInsensitive) != 0
				&& txt.compare(u"Album"_q, Qt::CaseInsensitive) != 0
				&& txt.compare(u"Single"_q, Qt::CaseInsensitive) != 0
				&& txt.compare(u"EP"_q, Qt::CaseInsensitive) != 0
				&& txt.compare(u"Artist"_q, Qt::CaseInsensitive) != 0) {
				artist = txt;
			}
		}
	}
	// Check fixedColumns for duration.
	for (const auto &fc : item.value(u"fixedColumns"_q).toArray()) {
		const auto t = ReadRunsText(fc.toObject()
			.value(u"musicResponsiveListItemFixedColumnRenderer"_q).toObject()
			.value(u"text"_q).toObject());
		if (const auto d = ParseYouTubeDurationMs(t); d > 0) {
			durationMs = d;
		}
	}

	auto thumb = ExtractThumbFromRenderer(item);
	if (thumb.isEmpty()) {
		thumb = fallbackCover;
	}

	if (LooksLikeVideoId(videoId)) {
		return MakeSongSearchItem(
			videoId,
			title,
			artist,
			album,
			artistBrowseId,
			durationMs,
			thumb);
	}
	if (!browseId.isEmpty()) {
		SearchItem res;
		res.source = TrackSource::YouTube;
		res.browseId = browseId;
		res.title = title;
		res.artist = artist;
		res.coverUrl = UpgradeYouTubeThumbnailUrl(thumb, true);
		res.sourceLabel = u"YouTube"_q;
		if (browseId.startsWith(u"UC"_q)
			|| pageType == u"MUSIC_PAGE_TYPE_ARTIST"_q) {
			res.kind = SearchKind::Artists;
			res.id = u"yt:artist:"_q + browseId;
			return res;
		} else if (browseId.startsWith(u"MPRE"_q)
			|| browseId.startsWith(u"OLAK"_q)
			|| pageType == u"MUSIC_PAGE_TYPE_ALBUM"_q) {
			res.kind = SearchKind::Albums;
			res.id = u"yt:album:"_q + browseId;
			return res;
		}
	}
	return std::nullopt;
}

[[nodiscard]] std::optional<SearchItem> ParseTwoRowItem(const QJsonObject &o) {
	const auto title = ReadRunsText(o.value(u"title"_q).toObject());
	if (title.isEmpty()) {
		return std::nullopt;
	}
	const auto subtitle = ReadRunsText(o.value(u"subtitle"_q).toObject());
	const auto nav = o.value(u"navigationEndpoint"_q).toObject();
	const auto videoId = nav.value(u"watchEndpoint"_q).toObject()
		.value(u"videoId"_q).toString();
	const auto browseId = nav.value(u"browseEndpoint"_q).toObject()
		.value(u"browseId"_q).toString();
	const auto thumb = ExtractThumbFromRenderer(o);

	if (LooksLikeVideoId(videoId)) {
		return MakeSongSearchItem(videoId, title, subtitle, QString(), QString(), 0, thumb);
	}
	if (browseId.startsWith(u"UC"_q)) {
		SearchItem it;
		it.kind = SearchKind::Artists;
		it.source = TrackSource::YouTube;
		it.id = u"yt:artist:"_q + browseId;
		it.browseId = browseId;
		it.title = title;
		it.artist = subtitle;
		it.coverUrl = UpgradeYouTubeThumbnailUrl(thumb, true);
		it.sourceLabel = u"YouTube"_q;
		return it;
	}
	if (browseId.startsWith(u"MPRE"_q) || browseId.startsWith(u"OLAK"_q)) {
		SearchItem it;
		it.kind = SearchKind::Albums;
		it.source = TrackSource::YouTube;
		it.id = u"yt:album:"_q + browseId;
		it.browseId = browseId;
		it.title = title;
		it.artist = subtitle;
		it.coverUrl = UpgradeYouTubeThumbnailUrl(thumb, true);
		it.sourceLabel = u"YouTube"_q;
		return it;
	}
	return std::nullopt;
}

[[nodiscard]] std::optional<SearchItem> ParseCardShelfTopResult(
		const QJsonObject &card) {
	const auto titleObj = card.value(u"title"_q).toObject();
	const auto title = ReadRunsText(titleObj);
	if (title.isEmpty()) {
		return std::nullopt;
	}
	QString videoId;
	QString browseId;
	const auto titleRuns = titleObj.value(u"runs"_q).toArray();
	if (!titleRuns.isEmpty()) {
		const auto ep = titleRuns[0].toObject()
			.value(u"navigationEndpoint"_q).toObject();
		videoId = ep.value(u"watchEndpoint"_q).toObject()
			.value(u"videoId"_q).toString();
		browseId = ep.value(u"browseEndpoint"_q).toObject()
			.value(u"browseId"_q).toString();
	}
	if (videoId.isEmpty()) {
		videoId = card.value(u"onTap"_q).toObject()
			.value(u"watchEndpoint"_q).toObject()
			.value(u"videoId"_q).toString();
	}
	if (browseId.isEmpty()) {
		browseId = card.value(u"onTap"_q).toObject()
			.value(u"browseEndpoint"_q).toObject()
			.value(u"browseId"_q).toString();
	}

	QString artist;
	QString artistBrowseId;
	qint64 durationMs = 0;
	for (const auto &rv : card.value(u"subtitle"_q).toObject().value(u"runs"_q).toArray()) {
		const auto ro = rv.toObject();
		const auto txt = ro.value(u"text"_q).toString().trimmed();
		if (txt.isEmpty() || txt == u"•"_q || txt == u"·"_q) {
			continue;
		}
		if (const auto d = ParseYouTubeDurationMs(txt); d > 0) {
			durationMs = d;
			continue;
		}
		const auto rb = ro.value(u"navigationEndpoint"_q).toObject()
			.value(u"browseEndpoint"_q).toObject()
			.value(u"browseId"_q).toString();
		if (rb.startsWith(u"UC"_q)) {
			artist = txt;
			artistBrowseId = rb;
		} else if (artist.isEmpty()
			&& txt.compare(u"Song"_q, Qt::CaseInsensitive) != 0
			&& txt.compare(u"Artist"_q, Qt::CaseInsensitive) != 0
			&& txt.compare(u"Album"_q, Qt::CaseInsensitive) != 0) {
			artist = txt;
		}
	}
	const auto thumb = ExtractThumbFromRenderer(card);

	if (LooksLikeVideoId(videoId)) {
		return MakeSongSearchItem(
			videoId,
			title,
			artist,
			QString(),
			artistBrowseId,
			durationMs,
			thumb);
	}
	if (browseId.startsWith(u"UC"_q)) {
		SearchItem it;
		it.kind = SearchKind::Artists;
		it.source = TrackSource::YouTube;
		it.id = u"yt:artist:"_q + browseId;
		it.browseId = browseId;
		it.title = title;
		it.artist = artist;
		it.coverUrl = UpgradeYouTubeThumbnailUrl(thumb, true);
		it.sourceLabel = u"YouTube"_q;
		return it;
	}
	if (browseId.startsWith(u"MPRE"_q) || browseId.startsWith(u"OLAK"_q)) {
		SearchItem it;
		it.kind = SearchKind::Albums;
		it.source = TrackSource::YouTube;
		it.id = u"yt:album:"_q + browseId;
		it.browseId = browseId;
		it.title = title;
		it.artist = artist;
		it.coverUrl = UpgradeYouTubeThumbnailUrl(thumb, true);
		it.sourceLabel = u"YouTube"_q;
		return it;
	}
	return std::nullopt;
}

void WalkJsonObjects(
		const QJsonValue &val,
		const std::function<void(const QJsonObject&)> &fn) {
	if (val.isObject()) {
		const auto obj = val.toObject();
		fn(obj);
		for (auto it = obj.begin(); it != obj.end(); ++it) {
			WalkJsonObjects(it.value(), fn);
		}
	} else if (val.isArray()) {
		for (const auto &el : val.toArray()) {
			WalkJsonObjects(el, fn);
		}
	}
}

[[nodiscard]] qint64 ExtractContentLength(const QJsonObject &fmt) {
	auto ok = false;
	const auto direct = fmt.value(u"contentLength"_q).toString().toLongLong(&ok);
	if (ok && direct > 0) {
		return direct;
	}
	const auto directNum = fmt.value(u"contentLength"_q).toVariant().toLongLong();
	if (directNum > 0) {
		return directNum;
	}
	// Fallback: clen query parameter in URL.
	const auto url = QUrl(fmt.value(u"url"_q).toString());
	const auto clen = QUrlQuery(url).queryItemValue(u"clen"_q).toLongLong(&ok);
	return (ok && clen > 0) ? clen : 0;
}

} // namespace

qint64 ParseYouTubeDurationMs(const QString &text) {
	const auto parts = text.trimmed().split(QChar(':'));
	if (parts.size() != 2 && parts.size() != 3) {
		return 0;
	}
	qint64 totalSec = 0;
	for (const auto &p : parts) {
		auto ok = false;
		const auto v = p.toLongLong(&ok);
		if (!ok || v < 0) {
			return 0;
		}
		totalSec = totalSec * 60 + v;
	}
	return totalSec * 1000;
}

QString UpgradeYouTubeThumbnailUrl(const QString &url, bool square) {
	if (url.isEmpty()) {
		return QString();
	}
	auto out = url;
	if (out.startsWith(u"//"_q)) {
		out = u"https:"_q + out;
	}
	if (out.contains(u"googleusercontent.com"_q)
		|| out.contains(u"ggpht.com"_q)) {
		static const auto kWh = QRegularExpression(u"=w(\\d+)-h(\\d+)[^&]*"_q);
		const auto m = kWh.match(out);
		if (m.hasMatch()) {
			const auto w = m.captured(1).toInt();
			const auto h = m.captured(2).toInt();
			if (!square && w > 0 && h > 0 && w != h) {
				const auto newH = std::max(1, (1080 * h) / w);
				out.replace(m.capturedStart(), m.capturedLength(),
					u"=w1080-h%1-l90-rj"_q.arg(newH));
			} else {
				out.replace(m.capturedStart(), m.capturedLength(),
					u"=w1080-h1080-l90-rj"_q);
			}
			return out;
		}
		static const auto kSize = QRegularExpression(u"=s\\d+[^&]*"_q);
		if (const auto sm = kSize.match(out); sm.hasMatch()) {
			out.replace(sm.capturedStart(), sm.capturedLength(), u"=s1080"_q);
			return out;
		}
	}
	if (out.contains(u"i.ytimg.com"_q)) {
		out.replace(u"/default.jpg"_q, u"/hqdefault.jpg"_q);
		out.replace(u"/mqdefault.jpg"_q, u"/hqdefault.jpg"_q);
	}
	return out;
}

QString ListYouTubeThumbnailUrl(const QString &url) {
	if (url.isEmpty()) {
		return QString();
	}
	auto out = url;
	if (out.startsWith(u"//"_q)) {
		out = u"https:"_q + out;
	}
	if (out.contains(u"googleusercontent.com"_q)
		|| out.contains(u"ggpht.com"_q)) {
		static const auto kWh = QRegularExpression(u"=w\\d+-h\\d+[^&]*"_q);
		if (const auto m = kWh.match(out); m.hasMatch()) {
			out.replace(m.capturedStart(), m.capturedLength(),
				u"=w360-h360-l90-rj"_q);
		}
	}
	return out;
}

std::vector<SearchItem> ParseYouTubeSearchResponse(const QByteArray &json) {
	std::vector<SearchItem> out;
	const auto doc = QJsonDocument::fromJson(json);
	if (!doc.isObject()) {
		return out;
	}
	WalkJsonObjects(doc.object(), [&](const QJsonObject &obj) {
		if (const auto card = obj.value(u"musicCardShelfRenderer"_q).toObject();
			!card.isEmpty()) {
			if (auto top = ParseCardShelfTopResult(card)) {
				out.push_back(std::move(*top));
			}
		}
		if (const auto item = obj.value(u"musicResponsiveListItemRenderer"_q).toObject();
			!item.isEmpty()) {
			if (auto parsed = ParseResponsiveItem(item)) {
				out.push_back(std::move(*parsed));
			}
		}
	});
	return DeduplicateSearchItems(out);
}

std::vector<SearchItem> ParseYouTubeHomeResponse(const QByteArray &json) {
	std::vector<SearchItem> out;
	const auto doc = QJsonDocument::fromJson(json);
	if (!doc.isObject()) {
		return out;
	}
	WalkJsonObjects(doc.object(), [&](const QJsonObject &obj) {
		if (const auto two = obj.value(u"musicTwoRowItemRenderer"_q).toObject();
			!two.isEmpty()) {
			if (auto parsed = ParseTwoRowItem(two)) {
				out.push_back(std::move(*parsed));
			}
		}
		if (const auto item = obj.value(u"musicResponsiveListItemRenderer"_q).toObject();
			!item.isEmpty()) {
			if (auto parsed = ParseResponsiveItem(item)) {
				out.push_back(std::move(*parsed));
			}
		}
	});
	return DeduplicateSearchItems(out);
}

YouTubeBrowsePage ParseYouTubeBrowseResponse(
		const QByteArray &json,
		const QString &browseId) {
	YouTubeBrowsePage page;
	page.browseId = browseId;
	page.isArtist = browseId.startsWith(u"UC"_q);
	const auto doc = QJsonDocument::fromJson(json);
	if (!doc.isObject()) {
		return page;
	}
	const auto root = doc.object();

	// Parse header (immersive / visual / detail / responsive).
	WalkJsonObjects(root, [&](const QJsonObject &obj) {
		if (!page.title.isEmpty()) {
			return;
		}
		for (const auto *key : {
			"musicImmersiveHeaderRenderer",
			"musicVisualHeaderRenderer",
			"musicDetailHeaderRenderer",
			"musicResponsiveHeaderRenderer",
		}) {
			const auto h = obj.value(QLatin1String(key)).toObject();
			if (h.isEmpty()) {
				continue;
			}
			page.title = ReadRunsText(h.value(u"title"_q).toObject());
			page.subtitle = ReadRunsText(h.value(u"subtitle"_q).toObject());
			page.coverUrl = UpgradeYouTubeThumbnailUrl(
				ExtractThumbFromRenderer(h),
				!page.isArtist);
			// Extract artist link from album header subtitle / strapline.
			for (const auto &rv : h.value(u"straplineTextOne"_q).toObject()
				.value(u"runs"_q).toArray()) {
				const auto ro = rv.toObject();
				const auto bid = ro.value(u"navigationEndpoint"_q).toObject()
					.value(u"browseEndpoint"_q).toObject()
					.value(u"browseId"_q).toString();
				if (bid.startsWith(u"UC"_q)) {
					page.artistName = ro.value(u"text"_q).toString().trimmed();
					page.artistBrowseId = bid;
					break;
				}
			}
			if (page.artistName.isEmpty()) {
				for (const auto &rv : h.value(u"subtitle"_q).toObject()
					.value(u"runs"_q).toArray()) {
					const auto ro = rv.toObject();
					const auto bid = ro.value(u"navigationEndpoint"_q).toObject()
						.value(u"browseEndpoint"_q).toObject()
						.value(u"browseId"_q).toString();
					if (bid.startsWith(u"UC"_q)) {
						page.artistName = ro.value(u"text"_q).toString().trimmed();
						page.artistBrowseId = bid;
						break;
					}
				}
			}
			break;
		}
	});

	// Parse track shelves & carousel shelves (Albums, Singles, Similar artists).
	WalkJsonObjects(root, [&](const QJsonObject &obj) {
		if (const auto shelf = obj.value(u"musicShelfRenderer"_q).toObject();
			!shelf.isEmpty()) {
			for (const auto &cv : shelf.value(u"contents"_q).toArray()) {
				const auto ri = cv.toObject()
					.value(u"musicResponsiveListItemRenderer"_q).toObject();
				if (!ri.isEmpty()) {
					if (auto parsed = ParseResponsiveItem(
						ri,
						page.isArtist ? page.title : page.artistName,
						page.isArtist ? QString() : page.title,
						page.coverUrl)) {
						if (parsed->kind == SearchKind::Tracks) {
							page.tracks.push_back(std::move(*parsed));
						}
					}
				}
			}
		}
		if (const auto car = obj.value(u"musicCarouselShelfRenderer"_q).toObject();
			!car.isEmpty()) {
			const auto heading = ReadRunsText(car.value(u"header"_q).toObject()
				.value(u"musicCarouselShelfBasicHeaderRenderer"_q).toObject()
				.value(u"title"_q).toObject()).toLower();
			for (const auto &cv : car.value(u"contents"_q).toArray()) {
				const auto two = cv.toObject()
					.value(u"musicTwoRowItemRenderer"_q).toObject();
				if (two.isEmpty()) {
					continue;
				}
				if (auto parsed = ParseTwoRowItem(two)) {
					if (parsed->kind == SearchKind::Artists) {
						page.similarArtists.push_back(std::move(*parsed));
					} else if (parsed->kind == SearchKind::Albums) {
						if (heading.contains(u"single"_q) || heading.contains(u"ep"_q)) {
							page.singles.push_back(std::move(*parsed));
						} else {
							page.albums.push_back(std::move(*parsed));
						}
					} else if (parsed->kind == SearchKind::Tracks) {
						page.tracks.push_back(std::move(*parsed));
					}
				}
			}
		}
	});

	page.tracks = DeduplicateSearchItems(page.tracks);
	page.ok = !page.title.isEmpty() || !page.tracks.empty();
	return page;
}

std::vector<SearchItem> ParseYouTubeRadioResponse(const QByteArray &json) {
	std::vector<SearchItem> out;
	const auto doc = QJsonDocument::fromJson(json);
	if (!doc.isObject()) {
		return out;
	}
	WalkJsonObjects(doc.object(), [&](const QJsonObject &obj) {
		const auto v = obj.value(u"playlistPanelVideoRenderer"_q).toObject();
		if (v.isEmpty()) {
			return;
		}
		const auto vid = v.value(u"videoId"_q).toString();
		const auto title = ReadRunsText(v.value(u"title"_q).toObject());
		if (!LooksLikeVideoId(vid) || title.isEmpty()) {
			return;
		}
		const auto artist = ReadRunsText(
			v.value(u"shortBylineText"_q).toObject());
		const auto durMs = ParseYouTubeDurationMs(
			ReadRunsText(v.value(u"lengthText"_q).toObject()));
		const auto thumb = PickBestThumb(v.value(u"thumbnail"_q).toObject());
		out.push_back(MakeSongSearchItem(
			vid,
			title,
			artist,
			QString(),
			QString(),
			durMs,
			thumb));
	});
	return DeduplicateSearchItems(out);
}

YouTubeStreamResult ParseYouTubePlayerResponse(
		const QByteArray &json,
		bool preferMp4,
		const QString &userAgent) {
	YouTubeStreamResult res;
	const auto doc = QJsonDocument::fromJson(json);
	if (!doc.isObject()) {
		res.error = YouTubeStreamError::InvalidResponse;
		return res;
	}
	const auto root = doc.object();
	const auto playability = root.value(u"playabilityStatus"_q).toObject();
	res.playabilityStatus = playability.value(u"status"_q).toString();
	res.reason = playability.value(u"reason"_q).toString();
	if (res.playabilityStatus != u"OK"_q) {
		res.error = YouTubeStreamError::Unplayable;
		res.unavailable = (res.playabilityStatus == u"UNPLAYABLE"_q
			|| res.playabilityStatus == u"LOGIN_REQUIRED"_q
			|| res.playabilityStatus == u"ERROR"_q
			|| res.playabilityStatus == u"CONTENT_CHECK_REQUIRED"_q);
		return res;
	}

	const auto adaptive = root.value(u"streamingData"_q).toObject()
		.value(u"adaptiveFormats"_q).toArray();
	YouTubeStream bestMp4;
	YouTubeStream bestWebm;
	for (const auto &v : adaptive) {
		const auto f = v.toObject();
		const auto mime = f.value(u"mimeType"_q).toString();
		const auto url = f.value(u"url"_q).toString();
		if (!mime.startsWith(u"audio/"_q, Qt::CaseInsensitive) || url.isEmpty()) {
			continue;
		}
		if (f.value(u"drmFamilies"_q).isArray()
			&& !f.value(u"drmFamilies"_q).toArray().isEmpty()) {
			continue; // Never bypass DRM.
		}
		const auto clen = ExtractContentLength(f);
		if (clen <= 0) {
			continue;
		}
		YouTubeStream s;
		s.url = url;
		s.mimeType = mime;
		s.contentLength = clen;
		s.bitrate = f.value(u"bitrate"_q).toInt(0);
		s.durationMs = f.value(u"approxDurationMs"_q).toString().toLongLong();
		s.userAgent = userAgent;
		if (s.isMp4()) {
			if (!bestMp4.valid() || s.bitrate > bestMp4.bitrate) {
				bestMp4 = std::move(s);
			}
		} else if (mime.contains(u"webm"_q, Qt::CaseInsensitive)) {
			if (!bestWebm.valid() || s.bitrate > bestWebm.bitrate) {
				bestWebm = std::move(s);
			}
		}
	}

	const auto chosen = preferMp4
		? (bestMp4.valid() ? bestMp4 : bestWebm)
		: (bestWebm.valid() ? bestWebm : bestMp4);
	if (!chosen.valid()) {
		res.unavailable = true;
		res.error = YouTubeStreamError::NoPlayableAudio;
		return res;
	}
	res.ok = true;
	res.stream = chosen;
	return res;
}

std::vector<QString> SelectCacheFilesToEvict(
		std::vector<CacheFileEntry> entries,
		qint64 maxBytes,
		qint64 targetBytes) {
	qint64 total = 0;
	for (const auto &e : entries) {
		total += std::max<qint64>(0, e.sizeBytes);
	}
	if (total <= maxBytes) {
		return {};
	}
	// Evict oldest-modified files first down to targetBytes.
	std::sort(entries.begin(), entries.end(), [](
			const CacheFileEntry &a,
			const CacheFileEntry &b) {
		return a.lastModifiedSec < b.lastModifiedSec;
	});
	std::vector<QString> toDelete;
	for (const auto &e : entries) {
		if (total <= targetBytes) {
			break;
		}
		toDelete.push_back(e.path);
		total -= std::max<qint64>(0, e.sizeBytes);
	}
	return toDelete;
}

qint64 ThumbRetryDelayMs(int failures, bool permanent) {
	if (permanent) {
		return -1;
	}
	return (failures <= 1)
		? 5'000
		: (failures == 2)
		? 15'000
		: (failures == 3)
		? 60'000
		: 300'000;
}

} // namespace MZGram::Player
