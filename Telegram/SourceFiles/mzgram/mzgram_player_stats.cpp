/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_stats.h"

#include "core/core_settings.h"
#include "mzgram/mzgram_options.h"
#include "mzgram/mzgram_player_scheme.h"
#include "styles/style_mzgram_player.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>
#include <QtGui/QFont>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>

#include <memory>

namespace MZGram::Player {
namespace {

std::unique_ptr<ListeningStats> SingleStats;

[[nodiscard]] QString Ellipsize(const QString &text, int maxChars) {
	return (text.size() <= maxChars)
		? text
		: (text.left(maxChars - 1) + QChar(0x2026));
}

} // namespace

ListeningStats &ListeningStats::Instance() {
	if (!SingleStats) {
		SingleStats = std::make_unique<ListeningStats>();
	}
	return *SingleStats;
}

void ListeningStats::Shutdown() {
	SingleStats.reset();
}

ListeningStats::ListeningStats() = default;
ListeningStats::~ListeningStats() = default;

QString ListeningStats::eventsFilePath() const {
	return cWorkingDir() + u"tdata/mzgram_listening_events.jsonl"_q;
}

void ListeningStats::ensureLoaded() {
	if (_loaded || _demoMode) {
		return;
	}
	_loaded = true;
	loadFromDisk();
}

void ListeningStats::loadFromDisk() {
	QFile f(eventsFilePath());
	if (!f.open(QIODevice::ReadOnly)) {
		return;
	}
	_events = ParsePlayEventsJsonl(f.readAll());
}

void ListeningStats::recordPlay(const QueueTrack &track, int playedSeconds) {
	if (_demoMode || !MZGram::PlayerStats() || !track.valid()) {
		return;
	}
	const auto cleanTitle = track.displayTitle().trimmed();
	if (cleanTitle.isEmpty()) {
		return;
	}
	ensureLoaded();
	const auto nowMs = QDateTime::currentMSecsSinceEpoch();
	const auto ev = PlayEvent{
		.timestampMs = nowMs,
		.dayKey = FormatStatDayKey(nowMs),
		.title = cleanTitle,
		.artist = CleanStatArtistName(track.displayArtist()),
		.album = track.album.trimmed(),
		.genre = track.genre.trimmed(),
		.seconds = std::max(1, playedSeconds),
		.coverRef = track.coverUrl.isEmpty() ? track.localPath : track.coverUrl,
		.videoId = track.videoId,
	};
	_events.push_back(ev);
	appendToDisk(ev);
	if (int(_events.size()) > kMaxListeningEvents + 200) {
		_events = TrimPlayEvents(std::move(_events), kMaxListeningEvents);
		rewriteTrimmed();
	}
	_changes.fire({});
}

void ListeningStats::appendToDisk(const PlayEvent &ev) {
	const auto path = eventsFilePath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile f(path);
	if (f.open(QIODevice::WriteOnly | QIODevice::Append)) {
		f.write(SerializePlayEventLine(ev));
		f.write("\n");
		f.close();
	}
}

void ListeningStats::rewriteTrimmed() {
	const auto path = eventsFilePath();
	QDir().mkpath(QFileInfo(path).absolutePath());
	QSaveFile f(path);
	if (f.open(QIODevice::WriteOnly)) {
		for (const auto &ev : _events) {
			f.write(SerializePlayEventLine(ev));
			f.write("\n");
		}
		f.commit();
	}
}

RecapReport ListeningStats::buildRecap(ListeningPeriod period) {
	ensureLoaded();
	auto nowMs = QDateTime::currentMSecsSinceEpoch();
	if (_demoMode && !_events.empty()) {
		nowMs = _events.front().timestampMs;
		for (const auto &ev : _events) {
			if (ev.timestampMs > nowMs) {
				nowMs = ev.timestampMs;
			}
		}
	}
	return AggregateRecap(_events, period, nowMs);
}

void ListeningStats::reset() {
	_events.clear();
	if (!_demoMode) {
		QFile::remove(eventsFilePath());
	}
	_changes.fire({});
}

void ListeningStats::setDemoEvents(std::vector<PlayEvent> events) {
	_demoMode = true;
	_events = std::move(events);
	_changes.fire({});
}

void ListeningStats::clearDemoEvents() {
	if (!_demoMode) {
		return;
	}
	_demoMode = false;
	_events.clear();
	_loaded = false;
	ensureLoaded();
	_changes.fire({});
}

QImage ListeningStats::RenderRecapImage(
		const RecapReport &report,
		const QString &titleText,
		const QString &periodLabel,
		const QString &timeLabel,
		const QString &playsLabel,
		const QString &topArtistsLabel,
		const QString &topTracksLabel,
		bool darkTheme) {
	constexpr auto kW = 1080;
	constexpr auto kH = 1350;
	QImage img(kW, kH, QImage::Format_ARGB32_Premultiplied);
	const auto surface = darkTheme ? QColor(0x14, 0x1A, 0x22) : QColor(0xF6, 0xF8, 0xFB);
	const auto cardBg = darkTheme ? QColor(0x1E, 0x27, 0x33) : QColor(0xFF, 0xFF, 0xFF);
	const auto tileBg = darkTheme ? QColor(0x23, 0x37, 0x4E) : QColor(0xDF, 0xEE, 0xFC);
	const auto accent = darkTheme ? QColor(0x64, 0xB5, 0xF6) : QColor(0x1E, 0x88, 0xE5);
	const auto onSurface = darkTheme ? QColor(0xF1, 0xF5, 0xF9) : QColor(0x10, 0x18, 0x24);
	const auto subFg = darkTheme ? QColor(0x9C, 0xAE, 0xC2) : QColor(0x5A, 0x69, 0x7A);

	QPainter p(&img);
	p.setRenderHint(QPainter::Antialiasing, true);
	p.setRenderHint(QPainter::TextAntialiasing, true);

	QLinearGradient grad(0, 0, kW, kH);
	grad.setColorAt(0.0, darkTheme ? QColor(0x1B, 0x2B, 0x3D) : QColor(0xE8, 0xF3, 0xFD));
	grad.setColorAt(1.0, surface);
	p.fillRect(0, 0, kW, kH, grad);

	// Header badge with mosasaur logo.
	const QRect badgeRect(72, 76, 104, 104);
	p.setPen(Qt::NoPen);
	p.setBrush(tileBg);
	p.drawRoundedRect(badgeRect, 30, 30);
	st::mzPlayerLogoLarge.paintInCenter(p, badgeRect, accent);

	QFont titleFont;
	titleFont.setPixelSize(52);
	titleFont.setBold(true);
	p.setFont(titleFont);
	p.setPen(onSurface);
	p.drawText(204, 128, titleText);

	QFont subFont;
	subFont.setPixelSize(30);
	p.setFont(subFont);
	p.setPen(subFg);
	p.drawText(204, 172, u"MZGram Music  ·  "_q + periodLabel);

	const auto drawTile = [&](QRect r, const QString &val, const QString &lbl) {
		p.setPen(Qt::NoPen);
		p.setBrush(tileBg);
		p.drawRoundedRect(r, 32, 32);
		QFont vf;
		vf.setPixelSize(52);
		vf.setBold(true);
		p.setFont(vf);
		p.setPen(onSurface);
		p.drawText(r.left() + 36, r.top() + 94, val);
		QFont lf;
		lf.setPixelSize(26);
		p.setFont(lf);
		p.setPen(subFg);
		p.drawText(r.left() + 36, r.top() + 142, lbl);
	};
	drawTile(QRect(72, 224, 448, 178), FormatListeningTime(report.totalSeconds), timeLabel);
	drawTile(QRect(560, 224, 448, 178), QString::number(report.totalPlays), playsLabel);

	const auto drawCard = [&](
			QRect r,
			const QString &heading,
			const std::vector<RankedStatItem> &items) {
		p.setPen(Qt::NoPen);
		p.setBrush(cardBg);
		p.drawRoundedRect(r, 32, 32);
		QFont hf;
		hf.setPixelSize(32);
		hf.setBold(true);
		p.setFont(hf);
		p.setPen(accent);
		p.drawText(r.left() + 40, r.top() + 64, heading);

		QFont rf;
		rf.setPixelSize(30);
		QFont cf;
		cf.setPixelSize(28);
		auto y = r.top() + 128;
		const auto limit = std::min<int>(4, int(items.size()));
		for (auto i = 0; i != limit; ++i) {
			const auto &it = items[i];
			const auto text = QStringLiteral("%1. %2")
				.arg(i + 1)
				.arg(Ellipsize(it.title, 34));
			p.setFont(rf);
			p.setPen(onSurface);
			p.drawText(r.left() + 40, y, text);
			p.setFont(cf);
			p.setPen(subFg);
			const auto rightText = QString::number(it.plays);
			p.drawText(
				QRect(r.right() - 180, y - 30, 140, 40),
				rightText,
				Qt::AlignRight | Qt::AlignVCenter);
			y += 66;
		}
	};
	drawCard(QRect(72, 444, 936, 400), topArtistsLabel, report.topArtists);
	drawCard(QRect(72, 884, 936, 400), topTracksLabel, report.topTracks);
	return img;
}

} // namespace MZGram::Player
