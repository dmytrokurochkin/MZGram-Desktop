/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>

#include <vector>

namespace MZGram::Player {

// Pure on-device listening statistics & Recap aggregation rules.
// Zero app/UI/network dependencies so mzgram_tests verifies period filtering,
// case-insensitive artist/title merging, Topic suffix stripping, and JSONL
// persistence directly.

enum class ListeningPeriod {
	Day = 1,
	Week = 7,
	Month = 30,
	Season = 90,
	Year = 365,
};

struct PlayEvent {
	qint64 timestampMs = 0;
	QString dayKey; // YYYY-MM-DD
	QString title;
	QString artist;
	QString album;
	QString genre;
	int seconds = 0;
	QString coverRef;
	QString videoId;
};

struct RankedStatItem {
	QString title;
	QString subtitle;
	qint64 seconds = 0;
	int plays = 0;
	int activeDays = 0;
	QString coverRef;
};

struct GenreStatItem {
	QString genre;
	int percent = 0;
	qint64 seconds = 0;
};

struct RecapReport {
	ListeningPeriod period = ListeningPeriod::Season;
	qint64 startMs = 0;
	qint64 endMs = 0;
	qint64 totalSeconds = 0;
	int totalPlays = 0;
	int uniqueDays = 0;
	int uniqueArtists = 0;
	int uniqueTracks = 0;
	std::vector<RankedStatItem> topTracks;
	std::vector<RankedStatItem> topArtists;
	std::vector<RankedStatItem> topAlbums;
	std::vector<GenreStatItem> topGenres;
	std::vector<QString> topArtistDays;

	[[nodiscard]] bool empty() const {
		return totalPlays <= 0 && topTracks.empty() && topArtists.empty();
	}
};

inline constexpr int kMaxListeningEvents = 6000;

[[nodiscard]] QString CleanStatArtistName(const QString &raw);
[[nodiscard]] QString NormalizeStatKey(const QString &raw);
[[nodiscard]] QString PreferBetterCasing(
	const QString &current,
	const QString &candidate);
[[nodiscard]] qint64 ListeningPeriodStartMs(
	ListeningPeriod period,
	qint64 nowMs);
[[nodiscard]] QString FormatStatDayKey(qint64 ms);
[[nodiscard]] QString FormatListeningTime(qint64 totalSeconds);

[[nodiscard]] RecapReport AggregateRecap(
	const std::vector<PlayEvent> &allEvents,
	ListeningPeriod period,
	qint64 nowMs);

[[nodiscard]] QByteArray SerializePlayEventLine(const PlayEvent &ev);
[[nodiscard]] std::vector<PlayEvent> ParsePlayEventsJsonl(
	const QByteArray &data);
[[nodiscard]] std::vector<PlayEvent> TrimPlayEvents(
	std::vector<PlayEvent> events,
	int maxCount = kMaxListeningEvents);

} // namespace MZGram::Player
