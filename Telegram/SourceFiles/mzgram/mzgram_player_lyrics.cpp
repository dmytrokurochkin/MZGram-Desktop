/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_lyrics.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QStringList>
#include <QtCore/QUrlQuery>
#include <QtCore/QXmlStreamReader>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace MZGram::Player {
namespace {

constexpr auto kDefaultWordTime = qint64(300);
constexpr auto kLastLineTime = qint64(4000);
constexpr auto kPauseGap = qint64(5000);
constexpr auto kDurationSlack = 5;
constexpr auto kExactDurationSlack = 3;
constexpr auto kCoverSize = 1200;
constexpr auto kTagsReserve = qint64(64 * 1024);
constexpr auto kOggTagsSize = qint64(1024 * 1024);

[[nodiscard]] const QRegularExpression &LineTime() {
	static const auto result = QRegularExpression(QStringLiteral(
		"\\[(\\d{1,3}):(\\d{1,2})(?:[.:](\\d{1,3}))?\\]"));
	return result;
}

[[nodiscard]] const QRegularExpression &WordTime() {
	static const auto result = QRegularExpression(QStringLiteral(
		"<(\\d{1,3}):(\\d{1,2})(?:[.:](\\d{1,3}))?>"));
	return result;
}

[[nodiscard]] qint64 MatchedTime(const QRegularExpressionMatch &match) {
	const auto fraction = match.captured(3);
	const auto scale = (fraction.size() == 1)
		? 100
		: (fraction.size() == 2)
		? 10
		: 1;
	return match.captured(1).toLongLong() * 60000
		+ match.captured(2).toLongLong() * 1000
		+ fraction.toLongLong() * scale;
}

// Puts a line together from its pieces with one space between the words.
class LineBuilder final {
public:
	void space() {
		if (!_text.isEmpty() && !_text.endsWith(u' ')) {
			_text.append(u' ');
		}
	}
	void append(const QString &piece) {
		add(piece, -1, -1, false);
	}
	void addWord(const QString &piece, qint64 start, qint64 end) {
		add(piece, start, end, true);
	}

	[[nodiscard]] bool hasWords() const {
		return !_words.empty();
	}
	[[nodiscard]] qint64 firstStart() const {
		return _words.empty() ? -1 : _words.front().start;
	}

	[[nodiscard]] LyricsLine build(qint64 time) const {
		auto result = LyricsLine{ .time = time, .text = _text.trimmed() };
		const auto timed = std::any_of(
			_words.begin(),
			_words.end(),
			[](const LyricsWord &word) { return word.start > 0; });
		if (!timed) {
			return result;
		}
		for (auto i = 0, count = int(_words.size()); i != count; ++i) {
			auto word = _words[i];
			const auto next = (i + 1 < count) ? _words[i + 1].start : -1;
			word.start = std::max(word.start, qint64(0));
			if (word.end <= word.start) {
				word.end = (next > word.start)
					? next
					: (word.start + kDefaultWordTime);
			}
			result.words.push_back(word);
		}
		return result;
	}

private:
	void add(const QString &piece, qint64 start, qint64 end, bool word) {
		if (piece.isEmpty()) {
			return;
		} else if (piece.front().isSpace()) {
			space();
		}
		const auto body = piece.trimmed();
		if (body.isEmpty()) {
			return;
		}
		const auto from = int(_text.size());
		_text.append(body);
		if (word) {
			_words.push_back({ start, end, from, int(_text.size()) });
		}
		if (piece.back().isSpace()) {
			space();
		}
	}

	QString _text;
	std::vector<LyricsWord> _words;

};

[[nodiscard]] std::optional<Lyrics> FromTimed(
		std::vector<LyricsLine> lines) {
	std::stable_sort(lines.begin(), lines.end(), [](
			const LyricsLine &a,
			const LyricsLine &b) {
		return a.time < b.time;
	});
	auto result = Lyrics{ .synced = true };
	auto &list = result.lines;
	for (auto i = 0, count = int(lines.size()); i != count; ++i) {
		auto &line = lines[i];
		const auto blank = line.text.isEmpty();
		if (blank
			&& (list.empty()
				|| list.back().text.isEmpty()
				|| i + 1 == count)) {
			continue;
		} else if (!blank && !list.empty() && !list.back().words.empty()) {
			const auto end = list.back().words.back().end;
			if (line.time - end >= kPauseGap) {
				list.push_back({ .time = end });
			}
		}
		list.push_back(std::move(line));
	}
	if (list.empty()) {
		return std::nullopt;
	}
	return result;
}

[[nodiscard]] LyricsLine TimedLine(
		qint64 time,
		const QString &rest,
		qint64 offset,
		bool withWords) {
	if (!withWords) {
		auto text = rest;
		text.remove(WordTime());
		return { .time = time, .text = text.trimmed() };
	}
	auto builder = LineBuilder();
	auto cursor = qsizetype(0);
	auto pending = qint64(-1);
	const auto add = [&](const QString &piece, qint64 start, qint64 end) {
		if (piece.trimmed().isEmpty()) {
			if (!piece.isEmpty()) {
				builder.space();
			}
		} else if (start < 0) {
			builder.append(piece);
		} else {
			builder.addWord(piece, start, end);
		}
	};
	auto matches = WordTime().globalMatch(rest);
	while (matches.hasNext()) {
		const auto match = matches.next();
		const auto tag = std::max(MatchedTime(match) - offset, qint64(0));
		add(rest.mid(cursor, match.capturedStart() - cursor), pending, tag);
		pending = tag;
		cursor = match.capturedEnd();
	}
	add(rest.mid(cursor), pending, -1);
	return builder.build(time);
}

[[nodiscard]] bool SkippedRole(const QXmlStreamReader &reader) {
	for (const auto &attribute : reader.attributes()) {
		if (attribute.name() == u"role") {
			const auto value = attribute.value();
			return (value == u"x-bg")
				|| (value == u"x-translation")
				|| (value == u"x-roman");
		}
	}
	return false;
}

[[nodiscard]] qint64 TtmlTime(const QString &value) {
	auto time = value.trimmed();
	if (time.isEmpty()) {
		return -1;
	}
	auto good = true;
	auto result = 0.;
	if (time.contains(u':')) {
		for (const auto &part : time.split(u':')) {
			auto ok = false;
			result = result * 60. + part.toDouble(&ok);
			good = good && ok;
		}
		result *= 1000.;
	} else {
		auto multiplier = 1000.;
		if (time.endsWith(QStringLiteral("ms"))) {
			multiplier = 1.;
			time.chop(2);
		} else if (time.endsWith(u'h')) {
			multiplier = 3600000.;
			time.chop(1);
		} else if (time.endsWith(u'm')) {
			multiplier = 60000.;
			time.chop(1);
		} else if (time.endsWith(u's')) {
			time.chop(1);
		}
		result = time.toDouble(&good) * multiplier;
	}
	return (good && result >= 0. && result < 1e9)
		? qint64(std::llround(result))
		: -1;
}

[[nodiscard]] std::optional<LyricsLine> ReadParagraph(
		QXmlStreamReader &reader) {
	if (SkippedRole(reader)) {
		reader.skipCurrentElement();
		return std::nullopt;
	}
	const auto paragraph = TtmlTime(
		reader.attributes().value(QStringLiteral("begin")).toString());
	auto builder = LineBuilder();
	auto depth = 1;
	while (depth > 0 && !reader.atEnd()) {
		const auto token = reader.readNext();
		if (token == QXmlStreamReader::StartElement) {
			const auto span = (reader.name() == u"span");
			if (span && SkippedRole(reader)) {
				reader.skipCurrentElement();
				continue;
			}
			const auto time = [&](const QString &name) {
				return span
					? TtmlTime(reader.attributes().value(name).toString())
					: -1;
			};
			const auto begin = time(QStringLiteral("begin"));
			const auto end = time(QStringLiteral("end"));
			if (begin >= 0 && end >= 0) {
				builder.addWord(
					reader.readElementText(
						QXmlStreamReader::IncludeChildElements),
					begin,
					end);
			} else {
				++depth;
			}
		} else if (token == QXmlStreamReader::EndElement) {
			--depth;
		} else if (token == QXmlStreamReader::Characters) {
			const auto text = reader.text().toString();
			if (text.trimmed().isEmpty()) {
				builder.space();
			} else {
				builder.append(text);
			}
		}
	}
	const auto time = (paragraph >= 0) ? paragraph : builder.firstStart();
	if (time < 0) {
		return std::nullopt;
	}
	auto result = builder.build(time);
	if (result.text.isEmpty()) {
		return std::nullopt;
	}
	return result;
}

[[nodiscard]] std::optional<QString> YamlString(const QString &raw) {
	const auto value = raw.trimmed();
	const auto quoted = [&](QChar quote) {
		return (value.size() >= 2)
			&& value.startsWith(quote)
			&& value.endsWith(quote);
	};
	if (value.startsWith(u'|') || value.startsWith(u'>')) {
		return std::nullopt;
	} else if (quoted(u'\'')) {
		return value.mid(1, value.size() - 2).replace(
			QStringLiteral("''"),
			QStringLiteral("'"));
	} else if (quoted(u'"')) {
		const auto list = QJsonDocument::fromJson(
			'[' + value.toUtf8() + ']').array();
		if (list.isEmpty()) {
			return std::nullopt;
		}
		return list.at(0).toString();
	}
	return value;
}

// The words with their time from Lrclib: a small and strict part of YAML,
// anything unexpected there means no lyrics from it.
[[nodiscard]] std::optional<Lyrics> ParseLyricsFile(const QString &yaml) {
	static const auto Entry = QRegularExpression(QStringLiteral(
		"^(\\s*)(- +)?([A-Za-z_]+):(?:\\s+(.*))?$"));

	struct Item {
		QString text;
		qint64 start = -1;
		qint64 end = -1;
	};
	auto lines = std::vector<LyricsLine>();
	auto line = std::optional<Item>();
	auto words = std::vector<Item>();
	const auto finish = [&] {
		if (line && line->start >= 0) {
			auto builder = LineBuilder();
			for (const auto &word : words) {
				if (word.start >= 0) {
					builder.addWord(
						word.text,
						word.start,
						((&word == &words.back() && word.end < 0)
							? line->end
							: word.end));
				}
			}
			const auto text = line->text.trimmed();
			auto built = builder.build(line->start);
			lines.push_back((built.text == text)
				? std::move(built)
				: LyricsLine{ .time = line->start, .text = text });
		}
		line = std::nullopt;
		words.clear();
	};
	auto started = false;
	auto indent = qsizetype(-1);
	for (const auto &row : yaml.split(u'\n')) {
		if (row.trimmed().isEmpty()) {
			continue;
		}
		const auto match = Entry.match(row);
		const auto item = !match.captured(2).isEmpty();
		const auto spaces = match.capturedLength(1);
		const auto key = match.captured(3);
		const auto top = match.hasMatch() && !item && !spaces;
		if (!started) {
			started = top && (key == u"lines");
			continue;
		} else if (top) {
			break;
		} else if (!match.hasMatch()) {
			return std::nullopt;
		}
		const auto value = match.captured(4).trimmed();
		if (item) {
			const auto text = YamlString(value);
			if (key != u"text" || !text) {
				return std::nullopt;
			} else if (indent < 0 || spaces <= indent) {
				finish();
				indent = spaces;
				line = Item{ *text };
			} else {
				words.push_back({ *text });
			}
		} else if (key == u"start_ms" || key == u"end_ms") {
			auto good = false;
			const auto time = value.toLongLong(&good);
			if (!good || !line) {
				return std::nullopt;
			}
			auto &to = words.empty() ? *line : words.back();
			((key == u"start_ms") ? to.start : to.end) = time;
		}
	}
	finish();
	return FromTimed(std::move(lines));
}

[[nodiscard]] QString WithoutBraces(QString name) {
	static const auto Braces = QRegularExpression(QStringLiteral(
		"[(\\[][^)\\]]*[)\\]]"));
	return name.remove(Braces).simplified();
}

[[nodiscard]] QString NameKey(const QString &name) {
	const auto text = WithoutBraces(name.toLower());
	auto result = QString();
	for (const auto ch : text) {
		if (ch.isLetterOrNumber()) {
			result.append(ch);
		}
	}
	return result;
}

[[nodiscard]] bool SimilarNames(const QString &a, const QString &b) {
	return !a.isEmpty()
		&& !b.isEmpty()
		&& (a.contains(b) || b.contains(a));
}

[[nodiscard]] bool SameTrack(
		const TrackQuery &query,
		const QString &title,
		const QString &artist,
		double duration) {
	const auto difference = (query.duration > 0 && duration > 0.)
		? std::abs(duration - query.duration)
		: 0.;
	const auto wanted = NameKey(query.title);
	const auto found = NameKey(title);
	return query.artist.isEmpty()
		? (!wanted.isEmpty()
			&& wanted == found
			&& difference <= kExactDurationSlack)
		: (SimilarNames(wanted, found)
			&& SimilarNames(NameKey(query.artist), NameKey(artist))
			&& difference <= kDurationSlack);
}

// Lyrics of another version of the song end after it.
[[nodiscard]] std::optional<Lyrics> Fitting(
		std::optional<Lyrics> lyrics,
		const TrackQuery &query) {
	if (!lyrics
		|| (lyrics->synced
			&& query.duration > 0
			&& (lyrics->lines.back().time / 1000
				> query.duration + kDurationSlack))) {
		return std::nullopt;
	}
	lyrics->online = true;
	return lyrics;
}

[[nodiscard]] std::optional<Lyrics> FromLrclibTrack(
		const QJsonObject &track,
		const TrackQuery &query) {
	if (track.value(QStringLiteral("instrumental")).toBool()) {
		return Lyrics{ .instrumental = true, .online = true };
	}
	const auto text = [&](const char *key) {
		return track.value(QLatin1String(key)).toString();
	};
	if (track.value(QStringLiteral("hasWordSync")).toBool()) {
		if (auto result = Fitting(
				ParseLyricsFile(text("lyricsfile")),
				query)) {
			return result;
		}
	}
	if (auto result = Fitting(ParseLyrics(text("syncedLyrics")), query)) {
		return result;
	}
	return Fitting(ParseLyrics(text("plainLyrics")), query);
}

[[nodiscard]] std::optional<Lyrics> FromLrclibList(
		const QJsonArray &list,
		const TrackQuery &query) {
	auto result = std::optional<Lyrics>();
	auto best = 0.;
	for (const auto &value : list) {
		const auto track = value.toObject();
		const auto duration = track.value(
			QStringLiteral("duration")).toDouble();
		if (!SameTrack(
				query,
				track.value(QStringLiteral("trackName")).toString(),
				track.value(QStringLiteral("artistName")).toString(),
				duration)) {
			continue;
		}
		auto lyrics = FromLrclibTrack(track, query);
		const auto difference = (query.duration > 0)
			? std::abs(duration - query.duration)
			: 0.;
		const auto score = LyricsRank(lyrics) * 100. - difference;
		if (lyrics && (!result || score > best)) {
			result = std::move(lyrics);
			best = score;
		}
	}
	return result;
}

[[nodiscard]] std::optional<Lyrics> FromWords(
		const QJsonObject &answer,
		const TrackQuery &query) {
	const auto duration = answer.value(
		QStringLiteral("track")).toObject().value(
			QStringLiteral("duration")).toDouble();
	if (query.duration > 0
		&& duration > 0.
		&& std::abs(duration - query.duration) > kDurationSlack) {
		return std::nullopt;
	}
	const auto meta = answer.value(QStringLiteral("meta")).toObject();
	if (meta.value(QStringLiteral("instrumental")).toBool()) {
		return Lyrics{ .instrumental = true, .online = true };
	}
	const auto plain = (meta.value(QStringLiteral("level")).toString()
		== QStringLiteral("none"));
	const auto time = [](const QJsonObject &object, const char *key) {
		return qint64(object.value(QLatin1String(key)).toDouble(-1.));
	};
	auto timed = std::vector<LyricsLine>();
	auto text = QStringList();
	const auto lines = answer.value(QStringLiteral("lines")).toArray();
	for (const auto &value : lines) {
		const auto line = value.toObject();
		const auto content = line.value(
			QStringLiteral("text")).toString().trimmed();
		const auto start = time(line, "start");
		text.push_back(content);
		if (plain || start < 0) {
			continue;
		}
		auto builder = LineBuilder();
		const auto words = line.value(QStringLiteral("words")).toArray();
		for (const auto &item : words) {
			const auto word = item.toObject();
			builder.addWord(
				word.value(QStringLiteral("text")).toString(),
				time(word, "start"),
				time(word, "end"));
		}
		timed.push_back(builder.hasWords()
			? builder.build(start)
			: LyricsLine{ .time = start, .text = content });
	}
	return timed.empty()
		? Fitting(ParseLyrics(text.join(u'\n')), query)
		: Fitting(FromTimed(std::move(timed)), query);
}

[[nodiscard]] QUrl MakeUrl(
		const QString &base,
		const std::vector<std::pair<QString, QString>> &parameters) {
	auto query = QUrlQuery();
	for (const auto &[key, value] : parameters) {
		// A plus or a percent sign in a name has to survive too.
		query.addQueryItem(
			key,
			QString::fromLatin1(QUrl::toPercentEncoding(value)));
	}
	auto result = QUrl(base);
	result.setQuery(query);
	return result;
}

[[nodiscard]] quint32 ReadNumber(
		const QByteArray &bytes,
		qsizetype from,
		int count) {
	auto result = quint32(0);
	for (auto i = 0; i != count; ++i) {
		result = (result << 8) | quint8(bytes[from + i]);
	}
	return result;
}

} // namespace

bool Lyrics::wordSynced() const {
	return synced && std::any_of(
		lines.begin(),
		lines.end(),
		[](const LyricsLine &line) { return !line.words.empty(); });
}

int Lyrics::indexAt(qint64 time) const {
	if (!synced) {
		return -1;
	}
	const auto i = std::upper_bound(
		lines.begin(),
		lines.end(),
		time,
		[](qint64 value, const LyricsLine &line) {
			return value < line.time;
		});
	return int(i - lines.begin()) - 1;
}

double Lyrics::lineProgress(int index, qint64 time) const {
	if (!synced || index < 0 || index >= int(lines.size())) {
		return 0.;
	}
	const auto start = lines[index].time;
	const auto end = (index + 1 < int(lines.size()))
		? lines[index + 1].time
		: (start + kLastLineTime);
	return (end <= start)
		? ((time >= start) ? 1. : 0.)
		: std::clamp((time - start) / double(end - start), 0., 1.);
}

double Lyrics::wordCursor(int index, qint64 time) const {
	if (index < 0 || index >= int(lines.size())) {
		return 0.;
	}
	for (const auto &word : lines[index].words) {
		if (time < word.start) {
			return word.from;
		} else if (time < word.end) {
			return word.from + (word.till - word.from)
				* ((time - word.start) / double(word.end - word.start));
		}
	}
	return double(lines[index].text.size());
}

std::optional<Lyrics> ParseLyrics(const QString &text) {
	static const auto Offset = QRegularExpression(
		QStringLiteral("^\\[offset:\\s*([+-]?\\d+)\\s*\\]"),
		QRegularExpression::CaseInsensitiveOption);
	static const auto Meta = QRegularExpression(
		QStringLiteral("^\\[[a-zA-Z#]+:.*\\]$"));

	auto normalized = text;
	normalized.remove(QChar(0));
	normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
	normalized.replace(u'\r', u'\n');
	const auto rows = normalized.split(u'\n');

	auto offset = qint64(0);
	auto timed = std::vector<LyricsLine>();
	for (const auto &row : rows) {
		const auto line = row.trimmed();
		if (const auto match = Offset.match(line); match.hasMatch()) {
			offset = match.captured(1).toLongLong();
			continue;
		}
		auto times = std::vector<qint64>();
		auto end = qsizetype(0);
		auto matches = LineTime().globalMatch(line);
		while (matches.hasNext()) {
			const auto match = matches.next();
			if (match.capturedStart() != end) {
				break;
			}
			times.push_back(MatchedTime(match));
			end = match.capturedEnd();
		}
		const auto rest = line.mid(end);
		for (const auto time : times) {
			timed.push_back(TimedLine(
				std::max(time - offset, qint64(0)),
				rest,
				offset,
				times.size() == 1));
		}
	}
	if (!timed.empty()) {
		return FromTimed(std::move(timed));
	}
	auto result = Lyrics();
	for (const auto &row : rows) {
		const auto line = row.trimmed();
		if (Meta.match(line).hasMatch()
			|| (line.isEmpty()
				&& (result.lines.empty()
					|| result.lines.back().text.isEmpty()))) {
			continue;
		}
		result.lines.push_back({ .text = line });
	}
	if (!result.lines.empty() && result.lines.back().text.isEmpty()) {
		result.lines.pop_back();
	}
	if (result.lines.empty()) {
		return std::nullopt;
	}
	return result;
}

std::optional<Lyrics> ParseTtml(const QString &xml) {
	auto reader = QXmlStreamReader(xml);
	auto lines = std::vector<LyricsLine>();
	while (!reader.atEnd()) {
		if (reader.readNext() == QXmlStreamReader::StartElement
			&& reader.name() == u"p") {
			if (auto line = ReadParagraph(reader)) {
				lines.push_back(std::move(*line));
			}
		}
	}
	if (reader.hasError()) {
		return std::nullopt;
	}
	return FromTimed(std::move(lines));
}

QString TrackQuery::key() const {
	return artist.toLower()
		+ QChar(1)
		+ title.toLower()
		+ QChar(1)
		+ QString::number(duration);
}

TrackQuery MakeTrackQuery(
		const QString &title,
		const QString &artist,
		int duration) {
	static const auto Extension = QRegularExpression(
		QStringLiteral("\\.(mp3|m4a|flac|ogg|oga|opus|wav|aac|alac|wma)$"),
		QRegularExpression::CaseInsensitiveOption);
	static const auto Decoration = QRegularExpression(
		QStringLiteral("\\s*[(\\[][^)\\]]*\\b(official|lyrics?|video|audio"
			"|visuali[sz]er|remaster(ed)?|hq|hd)\\b[^)\\]]*[)\\]]"),
		QRegularExpression::CaseInsensitiveOption);
	// The names of channels with videos of songs.
	static const auto Channel = QRegularExpression(
		QStringLiteral("(\\s+-\\s+Topic|\\s*VEVO)$"));
	static const auto Dash = QRegularExpression(
		QStringLiteral("\\s+[-\\x{2013}\\x{2014}]\\s+"));

	auto name = title.trimmed();
	auto performer = artist.trimmed();
	const auto file = name.contains(Extension);
	name.remove(Extension);
	if (file || !name.contains(u' ')) {
		name.replace(u'_', u' ');
	}
	performer.remove(Channel);
	if (const auto dash = Dash.match(name); dash.capturedStart() > 0) {
		// "Artist - Song", often with the same artist in its own field.
		const auto left = name.left(dash.capturedStart()).trimmed();
		const auto right = name.mid(dash.capturedEnd()).trimmed();
		if (performer.isEmpty()) {
			performer = left;
			name = right;
		} else if (!NameKey(right).isEmpty()
			&& SimilarNames(NameKey(left), NameKey(performer))) {
			name = right;
		}
	}
	name.remove(Decoration);
	return {
		.title = name.simplified(),
		.artist = performer.simplified(),
		.duration = std::max(duration, 0),
	};
}

QUrl LyricsUrl(LyricsSource source, const TrackQuery &query) {
	const auto duration = QString::number(query.duration);
	if (!query.valid() || query.artist.isEmpty() || !query.duration) {
		return QUrl();
	}
	switch (source) {
	case LyricsSource::Ttml:
		return MakeUrl(
			QStringLiteral("https://lyrics-api.boidu.dev/getLyrics"),
			{
				{ QStringLiteral("s"), query.title },
				{ QStringLiteral("a"), query.artist },
				{ QStringLiteral("d"), duration },
			});
	case LyricsSource::Lrclib:
		return MakeUrl(QStringLiteral("https://lrclib.net/api/get"), {
			{ QStringLiteral("artist_name"), query.artist },
			{ QStringLiteral("track_name"), query.title },
			{ QStringLiteral("duration"), duration },
		});
	case LyricsSource::Words:
		return MakeUrl(QStringLiteral("https://api.lrcmux.dev/get"), {
			{ QStringLiteral("title"), query.title },
			{ QStringLiteral("artist"), query.artist },
			{ QStringLiteral("duration"), duration },
			{ QStringLiteral("level"), QStringLiteral("word") },
			{ QStringLiteral("format"), QStringLiteral("json") },
		});
	}
	return QUrl();
}

QUrl LrclibSearchUrl(const TrackQuery &query) {
	if (!query.valid()) {
		return QUrl();
	}
	auto parameters = std::vector<std::pair<QString, QString>>{
		{ QStringLiteral("track_name"), query.title },
	};
	if (!query.artist.isEmpty()) {
		parameters.push_back({
			QStringLiteral("artist_name"),
			query.artist,
		});
	}
	return MakeUrl(
		QStringLiteral("https://lrclib.net/api/search"),
		parameters);
}

std::optional<Lyrics> LyricsFromAnswer(
		LyricsSource source,
		const QByteArray &answer,
		const TrackQuery &query) {
	const auto document = QJsonDocument::fromJson(answer);
	switch (source) {
	case LyricsSource::Ttml:
		return Fitting(
			ParseTtml(document.object().value(
				QStringLiteral("ttml")).toString()),
			query);
	case LyricsSource::Lrclib:
		return document.isArray()
			? FromLrclibList(document.array(), query)
			: FromLrclibTrack(document.object(), query);
	case LyricsSource::Words:
		return FromWords(document.object(), query);
	}
	return std::nullopt;
}

int LyricsRank(const std::optional<Lyrics> &lyrics) {
	return !lyrics
		? 0
		: lyrics->wordSynced()
		? 3
		: (lyrics->synced || lyrics->instrumental)
		? 2
		: 1;
}

QUrl CoverSearchUrl(const TrackQuery &query) {
	if (!query.valid()) {
		return QUrl();
	}
	const auto plain = WithoutBraces(query.title);
	const auto title = plain.isEmpty() ? query.title : plain;
	return MakeUrl(QStringLiteral("https://itunes.apple.com/search"), {
		{
			QStringLiteral("term"),
			(query.artist + u' ' + title).trimmed(),
		},
		{ QStringLiteral("entity"), QStringLiteral("song") },
		{ QStringLiteral("limit"), QStringLiteral("25") },
	});
}

QUrl CoverFromAnswer(const QByteArray &answer, const TrackQuery &query) {
	static const auto Size = QRegularExpression(
		QStringLiteral("/\\d+x\\d+(bb)?\\.(jpg|png|webp)$"));
	const auto results = QJsonDocument::fromJson(answer).object().value(
		QStringLiteral("results")).toArray();
	auto another = QUrl();
	for (const auto &value : results) {
		const auto track = value.toObject();
		const auto text = [&](const char *key) {
			return track.value(QLatin1String(key)).toString();
		};
		const auto title = text("trackName");
		const auto artist = text("artistName");
		const auto duration = track.value(
			QStringLiteral("trackTimeMillis")).toDouble() / 1000.;
		const auto same = SameTrack(query, title, artist, duration);
		// A video of the song is longer, its cover is the same.
		const auto longer = !query.artist.isEmpty()
			&& SameTrack(query, title, artist, 0.)
			&& (NameKey(query.title) == NameKey(title));
		if (!same && (!longer || !another.isEmpty())) {
			continue;
		}
		auto address = text("artworkUrl100");
		address.replace(
			Size,
			QStringLiteral("/%1x%1bb.jpg").arg(kCoverSize));
		const auto url = QUrl(address);
		// Only the pictures of the same service, whatever is answered.
		if (url.scheme() != QStringLiteral("https")
			|| !url.host().endsWith(QStringLiteral(".mzstatic.com"))) {
			continue;
		} else if (same) {
			return url;
		}
		another = url;
	}
	return another;
}

qint64 TagsSize(const QByteArray &head, qint64 fileSize) {
	const auto limited = [&](qint64 size) {
		return std::min(size + kTagsReserve, fileSize);
	};
	if (head.size() < 12) {
		return 0;
	} else if (head.startsWith("ID3")) {
		auto size = qint64(0);
		for (auto i = 6; i != 10; ++i) {
			size = (size << 7) | (quint8(head[i]) & 0x7F);
		}
		return limited(size + 20);
	} else if (head.startsWith("fLaC")) {
		auto position = qint64(4);
		while (position + 4 <= head.size()) {
			const auto last = (quint8(head[position]) & 0x80) != 0;
			position += 4 + qint64(ReadNumber(head, position + 1, 3));
			if (last) {
				break;
			}
		}
		return limited(position);
	} else if (head.startsWith("OggS")) {
		return std::min(kOggTagsSize, fileSize);
	} else if (head.mid(4, 4) == "ftyp") {
		auto position = qint64(0);
		while (position + 8 <= head.size()) {
			const auto size = qint64(ReadNumber(head, position, 4));
			const auto type = head.mid(position + 4, 4);
			if (type == "mdat" || size < 8) {
				return 0;
			}
			position += size;
			if (type == "moov") {
				return limited(position);
			}
		}
		return limited(position);
	}
	return 0;
}

} // namespace MZGram::Player
