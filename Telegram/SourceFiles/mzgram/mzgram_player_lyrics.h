/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QUrl>

#include <optional>
#include <vector>

namespace MZGram::Player {

// Lyrics of a song: from the tags of its file or found online. This is the
// reading of every format, the search queries and the choice of the best
// answer. No app dependencies, so mzgram_tests checks them. Time is in
// milliseconds everywhere.

struct LyricsWord {
	qint64 start = 0;
	qint64 end = 0;
	int from = 0; // In the text of the line, [from, till).
	int till = 0;
};

struct LyricsLine {
	qint64 time = -1;
	QString text; // Empty for a long pause between the words.
	std::vector<LyricsWord> words;
};

struct Lyrics {
	std::vector<LyricsLine> lines;
	bool synced = false;
	bool instrumental = false;
	bool online = false;

	[[nodiscard]] bool wordSynced() const;
	// The line sung at the moment, -1 before the first one.
	[[nodiscard]] int indexAt(qint64 time) const;
	// How much of the line is sung, from 0 to 1.
	[[nodiscard]] double lineProgress(int index, qint64 time) const;
	// The place in the text of the line up to which it is sung.
	[[nodiscard]] double wordCursor(int index, qint64 time) const;
};

// LRC, also with a time for every word; a text without times is plain
// lyrics.
[[nodiscard]] std::optional<Lyrics> ParseLyrics(const QString &text);
[[nodiscard]] std::optional<Lyrics> ParseTtml(const QString &xml);

// What is asked online: the names without a file extension, "(Official
// Video)" and the like. The duration is in seconds.
struct TrackQuery {
	QString title;
	QString artist;
	int duration = 0;

	[[nodiscard]] bool valid() const {
		return !title.isEmpty();
	}
	[[nodiscard]] QString key() const;
};
[[nodiscard]] TrackQuery MakeTrackQuery(
	const QString &title,
	const QString &artist,
	int duration);

// Everyone who has lyrics, the first one is preferred when the answers are
// equally good.
enum class LyricsSource {
	Ttml,
	Lrclib,
	Words,
};
inline constexpr auto kLyricsSources = 3;

// Empty when the source can't be asked with what is known.
[[nodiscard]] QUrl LyricsUrl(LyricsSource source, const TrackQuery &query);
// The second question to Lrclib, when it does not know the exact track.
[[nodiscard]] QUrl LrclibSearchUrl(const TrackQuery &query);
// Null when there is nothing in the answer or it is about another track.
[[nodiscard]] std::optional<Lyrics> LyricsFromAnswer(
	LyricsSource source,
	const QByteArray &answer,
	const TrackQuery &query);

// Words with their time are the best, then lines with their time or an
// instrumental, then a plain text. Zero for none.
[[nodiscard]] int LyricsRank(const std::optional<Lyrics> &lyrics);

[[nodiscard]] QUrl CoverSearchUrl(const TrackQuery &query);
// A big picture of the same track, empty when it is not in the answer.
[[nodiscard]] QUrl CoverFromAnswer(
	const QByteArray &answer,
	const TrackQuery &query);

// How much of a file is enough to read its tags with the cover and the
// lyrics, by its first bytes. May ask for more once it has more. Zero when
// they are not at the beginning.
[[nodiscard]] qint64 TagsSize(const QByteArray &head, qint64 fileSize);

} // namespace MZGram::Player
