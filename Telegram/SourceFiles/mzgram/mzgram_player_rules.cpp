/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_rules.h"

#include <algorithm>
#include <cmath>

namespace MZGram::Player {
namespace {

constexpr auto kWaveLength = 9.; // Pixels per radian.
constexpr auto kWaveSpeed = 3.; // Radians per second.
constexpr auto kAmplitudeSpeed = 8.; // Of the way per second.
constexpr auto kAmplitudeEpsilon = 0.05;

} // namespace

WidthClass ClassifyWidth(int width, int narrowBelow, int wideFrom) {
	return (width < narrowBelow)
		? WidthClass::Narrow
		: (width < wideFrom)
		? WidthClass::Medium
		: WidthClass::Wide;
}

BarButtons ComputeBarButtons(WidthClass width, bool expanded) {
	const auto narrow = (width == WidthClass::Narrow);
	const auto wide = (width == WidthClass::Wide);
	return {
		.meta = !narrow || !expanded,
		.previous = !narrow || expanded,
		.clock = wide || expanded,
		.speed = !narrow || expanded,
		.volume = !narrow,
		.volumeSlider = wide,
		.modes = !narrow || expanded,
	};
}

double WaveOffset(
		double x,
		double played,
		double phase,
		double amplitude,
		double fade) {
	if (x <= 0. || x >= played || fade <= 0.) {
		return 0.;
	}
	const auto envelope = std::min({ x / fade, (played - x) / fade, 1. });
	return std::sin(x / kWaveLength - phase) * amplitude * envelope;
}

WaveState AdvanceWave(WaveState state, double target, double seconds) {
	const auto dt = std::clamp(seconds, 0., 0.1);
	const auto part = std::min(dt * kAmplitudeSpeed, 1.);
	state.amplitude += (target - state.amplitude) * part;
	if (std::abs(target - state.amplitude) < kAmplitudeEpsilon) {
		state.amplitude = target;
	}
	state.phase = std::fmod(
		state.phase + dt * kWaveSpeed,
		2. * 3.14159265358979323846);
	return state;
}

int GridColumns(int width, int minCell, int skip) {
	return (minCell > 0)
		? std::max((width + skip) / (minCell + skip), 1)
		: 1;
}

int GridRows(int count, int columns) {
	return (count > 0 && columns > 0)
		? ((count + columns - 1) / columns)
		: 0;
}

RowsRange VisibleRows(
		int visibleTop,
		int visibleBottom,
		int rowHeight,
		int count) {
	if (rowHeight <= 0 || count <= 0 || visibleBottom <= visibleTop) {
		return {};
	}
	const auto from = std::clamp(
		std::max(visibleTop, 0) / rowHeight,
		0,
		count);
	const auto till = std::clamp(
		(std::max(visibleBottom, 0) + rowHeight - 1) / rowHeight,
		from,
		count);
	return { from, till };
}

int ScrollToShow(int scrollTop, int visibleHeight, int top, int bottom) {
	return (top < scrollTop || bottom - top > visibleHeight)
		? top
		: (bottom > scrollTop + visibleHeight)
		? (bottom - visibleHeight)
		: scrollTop;
}

bool MatchesQuery(const QStringList &fields, const QString &query) {
	const auto words = query.simplified().split(
		QChar(' '),
		Qt::SkipEmptyParts);
	return std::all_of(words.begin(), words.end(), [&](const QString &word) {
		return std::any_of(
			fields.begin(),
			fields.end(),
			[&](const QString &field) {
				return field.contains(word, Qt::CaseInsensitive);
			});
	});
}

QString AudioFormat(const QString &name, const QString &mime) {
	const auto dot = name.lastIndexOf(QChar('.'));
	const auto extension = (dot > 0) ? name.mid(dot + 1) : QString();
	const auto good = !extension.isEmpty()
		&& (extension.size() <= 5)
		&& std::all_of(extension.begin(), extension.end(), [](QChar ch) {
			return ch.isLetterOrNumber();
		});
	if (good) {
		return extension.toUpper();
	}
	const auto slash = mime.indexOf(QChar('/'));
	auto type = (slash > 0) ? mime.mid(slash + 1).toLower() : QString();
	if (type.startsWith(QLatin1String("x-"))) {
		type = type.mid(2);
	}
	if (type == QLatin1String("mpeg")) {
		return QString::fromLatin1("MP3");
	} else if (type == QLatin1String("mp4")) {
		return QString::fromLatin1("M4A");
	}
	return type.toUpper();
}

} // namespace MZGram::Player
