/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_stats_rules.h"

#include <QtCore/QDate>
#include <QtCore/QDateTime>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QTime>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace MZGram::Player {
namespace {

struct StatBucket {
	QString displayTitle;
	QString displaySubtitle;
	qint64 seconds = 0;
	int plays = 0;
	QString coverRef;
	std::set<QString> days;

	void add(
			const QString &candTitle,
			const QString &candSub,
			int sec,
			const QString &day,
			const QString &cover) {
		displayTitle = PreferBetterCasing(displayTitle, candTitle);
		displaySubtitle = PreferBetterCasing(displaySubtitle, candSub);
		seconds += sec;
		++plays;
		if (!day.isEmpty()) {
			days.insert(day);
		}
		if ((coverRef.isEmpty() || !coverRef.startsWith(QLatin1String("http")))
			&& !cover.isEmpty()) {
			coverRef = cover;
		}
	}
};

[[nodiscard]] bool HasMixedCase(const QString &s) {
	auto upper = false;
	auto lower = false;
	for (const auto ch : s) {
		if (ch.isUpper()) {
			upper = true;
		} else if (ch.isLower()) {
			lower = true;
		}
		if (upper && lower) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] std::vector<RankedStatItem> ToRankedList(
		const std::map<QString, StatBucket> &buckets,
		int limit) {
	auto list = std::vector<const StatBucket*>();
	list.reserve(buckets.size());
	for (const auto &[k, b] : buckets) {
		list.push_back(&b);
	}
	std::sort(list.begin(), list.end(), [](const StatBucket *a, const StatBucket *b) {
		if (a->seconds != b->seconds) {
			return a->seconds > b->seconds;
		}
		if (a->plays != b->plays) {
			return a->plays > b->plays;
		}
		return a->displayTitle.compare(b->displayTitle, Qt::CaseInsensitive) < 0;
	});
	auto out = std::vector<RankedStatItem>();
	const auto n = std::min<int>(limit, int(list.size()));
	out.reserve(n);
	for (auto i = 0; i != n; ++i) {
		const auto *b = list[i];
		out.push_back(RankedStatItem{
			.title = b->displayTitle,
			.subtitle = b->displaySubtitle,
			.seconds = b->seconds,
			.plays = b->plays,
			.activeDays = int(b->days.size()),
			.coverRef = b->coverRef,
		});
	}
	return out;
}

} // namespace

QString CleanStatArtistName(const QString &raw) {
	auto t = raw;
	t.replace(QLatin1String(" - Topic"), QString(), Qt::CaseInsensitive);
	t = t.trimmed();
	if (t.compare(QLatin1String("Unknown Artist"), Qt::CaseInsensitive) == 0
		|| t.compare(QLatin1String("<unknown>"), Qt::CaseInsensitive) == 0) {
		return QString();
	}
	return t;
}

QString NormalizeStatKey(const QString &raw) {
	auto t = raw;
	t.replace(QLatin1String(" - Topic"), QString(), Qt::CaseInsensitive);
	static const auto kSpaces = QRegularExpression(QStringLiteral("\\s+"));
	return t.trimmed().toLower().replace(kSpaces, QStringLiteral(" "));
}

QString PreferBetterCasing(
		const QString &current,
		const QString &candidate) {
	const auto cand = candidate.trimmed();
	if (cand.isEmpty()) {
		return current;
	}
	if (current.isEmpty()) {
		return cand;
	}
	const auto curMixed = HasMixedCase(current);
	const auto candMixed = HasMixedCase(cand);
	if (!curMixed && candMixed) {
		return cand;
	}
	return current;
}

qint64 ListeningPeriodStartMs(ListeningPeriod period, qint64 nowMs) {
	const auto dt = QDateTime::fromMSecsSinceEpoch(nowMs);
	auto date = dt.date();
	if (period != ListeningPeriod::Day) {
		date = date.addDays(-(int(period) - 1));
	}
	return QDateTime(date, QTime(0, 0, 0, 0), dt.timeSpec()).toMSecsSinceEpoch();
}

QString FormatStatDayKey(qint64 ms) {
	return QDateTime::fromMSecsSinceEpoch(ms).date().toString(Qt::ISODate);
}

QString FormatListeningTime(qint64 totalSeconds) {
	if (totalSeconds < 0) {
		totalSeconds = 0;
	}
	const auto mins = totalSeconds / 60;
	const auto hours = mins / 60;
	const auto rem = mins % 60;
	if (hours > 0) {
		return QStringLiteral("%1 h %2 m")
			.arg(hours)
			.arg(rem, 2, 10, QLatin1Char('0'));
	}
	if (mins > 0) {
		return QStringLiteral("%1 min").arg(mins);
	}
	return QStringLiteral("%1 s").arg(totalSeconds);
}

RecapReport AggregateRecap(
		const std::vector<PlayEvent> &allEvents,
		ListeningPeriod period,
		qint64 nowMs) {
	const auto startMs = ListeningPeriodStartMs(period, nowMs);
	qint64 totalSec = 0;
	int totalPlays = 0;
	std::set<QString> allDays;

	std::map<QString, StatBucket> trackBuckets;
	std::map<QString, StatBucket> artistBuckets;
	std::map<QString, StatBucket> albumBuckets;
	std::map<QString, qint64> genreSeconds;
	std::map<QString, QString> genreLabels;

	for (const auto &ev : allEvents) {
		if (ev.timestampMs < startMs || ev.timestampMs > nowMs + 60000) {
			continue;
		}
		const auto cleanTitle = ev.title.trimmed();
		if (cleanTitle.isEmpty()) {
			continue;
		}
		++totalPlays;
		const auto sec = (ev.seconds > 0) ? ev.seconds : 180;
		totalSec += sec;
		const auto day = ev.dayKey.isEmpty()
			? FormatStatDayKey(ev.timestampMs)
			: ev.dayKey;
		allDays.insert(day);

		const auto cleanArtist = CleanStatArtistName(ev.artist);
		const auto normArtist = NormalizeStatKey(cleanArtist);
		const auto normTitle = NormalizeStatKey(cleanTitle);
		const auto trackKey = normTitle + QLatin1Char('|') + normArtist;
		auto &tb = trackBuckets[trackKey];
		if (tb.displayTitle.isEmpty()) {
			tb.displayTitle = cleanTitle;
			tb.displaySubtitle = cleanArtist;
		}
		tb.add(cleanTitle, cleanArtist, sec, day, ev.coverRef);

		if (!normArtist.isEmpty()) {
			auto &ab = artistBuckets[normArtist];
			if (ab.displayTitle.isEmpty()) {
				ab.displayTitle = cleanArtist;
			}
			ab.add(cleanArtist, QString(), sec, day, ev.coverRef);
		}

		const auto cleanAlbum = ev.album.trimmed();
		const auto normAlbum = NormalizeStatKey(cleanAlbum);
		if (!normAlbum.isEmpty()) {
			const auto albKey = normAlbum + QLatin1Char('|') + normArtist;
			auto &alb = albumBuckets[albKey];
			if (alb.displayTitle.isEmpty()) {
				alb.displayTitle = cleanAlbum;
				alb.displaySubtitle = cleanArtist;
			}
			alb.add(cleanAlbum, cleanArtist, sec, day, ev.coverRef);
		}

		const auto cleanGenre = ev.genre.trimmed();
		const auto normGenre = NormalizeStatKey(cleanGenre);
		if (!normGenre.isEmpty()) {
			genreSeconds[normGenre] += sec;
			if (genreLabels.find(normGenre) == genreLabels.end()) {
				genreLabels[normGenre] = cleanGenre;
			}
		}
	}

	RecapReport report;
	report.period = period;
	report.startMs = startMs;
	report.endMs = nowMs;
	report.totalSeconds = totalSec;
	report.totalPlays = totalPlays;
	report.uniqueDays = int(allDays.size());
	report.uniqueArtists = int(artistBuckets.size());
	report.uniqueTracks = int(trackBuckets.size());
	report.topTracks = ToRankedList(trackBuckets, 5);
	report.topArtists = ToRankedList(artistBuckets, 5);
	report.topAlbums = ToRankedList(albumBuckets, 5);

	if (!report.topArtists.empty()) {
		const auto key = NormalizeStatKey(report.topArtists.front().title);
		if (const auto it = artistBuckets.find(key); it != artistBuckets.end()) {
			report.topArtistDays.assign(it->second.days.begin(), it->second.days.end());
		}
	}

	qint64 genreTotal = 0;
	for (const auto &[k, s] : genreSeconds) {
		genreTotal += s;
	}
	if (genreTotal > 0) {
		auto entries = std::vector<std::pair<QString, qint64>>(
			genreSeconds.begin(),
			genreSeconds.end());
		std::sort(entries.begin(), entries.end(), [](const auto &a, const auto &b) {
			return a.second > b.second;
		});
		const auto n = std::min<int>(5, int(entries.size()));
		for (auto i = 0; i != n; ++i) {
			const auto pct = std::max(
				1,
				int(std::lround(100.0 * double(entries[i].second) / double(genreTotal))));
			report.topGenres.push_back(GenreStatItem{
				.genre = genreLabels[entries[i].first],
				.percent = pct,
				.seconds = entries[i].second,
			});
		}
	}

	return report;
}

QByteArray SerializePlayEventLine(const PlayEvent &ev) {
	QJsonObject obj;
	obj.insert(QStringLiteral("ts"), double(ev.timestampMs));
	obj.insert(QStringLiteral("d"), ev.dayKey);
	obj.insert(QStringLiteral("t"), ev.title);
	obj.insert(QStringLiteral("a"), ev.artist);
	obj.insert(QStringLiteral("al"), ev.album);
	obj.insert(QStringLiteral("g"), ev.genre);
	obj.insert(QStringLiteral("s"), ev.seconds);
	obj.insert(QStringLiteral("c"), ev.coverRef);
	obj.insert(QStringLiteral("yt"), ev.videoId);
	return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

std::vector<PlayEvent> ParsePlayEventsJsonl(const QByteArray &data) {
	auto out = std::vector<PlayEvent>();
	if (data.isEmpty()) {
		return out;
	}
	const auto lines = data.split('\n');
	out.reserve(lines.size());
	for (const auto &rawLine : lines) {
		const auto line = rawLine.trimmed();
		if (line.isEmpty()) {
			continue;
		}
		const auto doc = QJsonDocument::fromJson(line);
		if (!doc.isObject()) {
			continue;
		}
		const auto o = doc.object();
		PlayEvent ev;
		ev.timestampMs = qint64(o.value(QStringLiteral("ts")).toDouble());
		ev.dayKey = o.value(QStringLiteral("d")).toString();
		ev.title = o.value(QStringLiteral("t")).toString();
		ev.artist = o.value(QStringLiteral("a")).toString();
		ev.album = o.value(QStringLiteral("al")).toString();
		ev.genre = o.value(QStringLiteral("g")).toString();
		ev.seconds = std::max(0, o.value(QStringLiteral("s")).toInt());
		ev.coverRef = o.value(QStringLiteral("c")).toString();
		ev.videoId = o.value(QStringLiteral("yt")).toString();
		if (!ev.title.isEmpty() && ev.timestampMs > 0) {
			out.push_back(std::move(ev));
		}
	}
	return out;
}

std::vector<PlayEvent> TrimPlayEvents(
		std::vector<PlayEvent> events,
		int maxCount) {
	if (maxCount <= 0) {
		events.clear();
		return events;
	}
	if (int(events.size()) > maxCount) {
		events.erase(events.begin(), events.end() - maxCount);
	}
	return events;
}

} // namespace MZGram::Player
