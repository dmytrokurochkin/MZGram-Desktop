/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

#include <vector>

namespace MZGram::Player {

// The arithmetic of the music player (mzgram_player.cpp): what fits into
// the bar at a width, the wave of its progress line, the grid and the rows
// of the lists and the search in what is already loaded. No app
// dependencies, so mzgram_tests checks them.

enum class WidthClass {
	Narrow, // The cover with the name, play, next and the arrow.
	Medium, // No volume slider, no clock in the closed player.
	Wide,
};
[[nodiscard]] WidthClass ClassifyWidth(
	int width,
	int narrowBelow,
	int wideFrom);

// What the bar shows. In a narrow window the name gives its place to the
// buttons once the player is open: the player itself shows the name.
struct BarButtons {
	bool meta = true;
	bool previous = true;
	bool clock = true;
	bool speed = true;
	bool volume = true;
	bool volumeSlider = true;
	bool modes = true; // Repeat and shuffle.
};
[[nodiscard]] BarButtons ComputeBarButtons(WidthClass width, bool expanded);

// The played part of the line is a wave while the music plays. The wave
// goes down to nothing at both ends of the played part, so it always meets
// the straight rest of the line and the dot. x is counted from its start.
[[nodiscard]] double WaveOffset(
	double x,
	double played,
	double phase,
	double amplitude,
	double fade);
// One frame: the amplitude goes to its target smoothly, the phase moves.
struct WaveState {
	double amplitude = 0.;
	double phase = 0.;
};
[[nodiscard]] WaveState AdvanceWave(
	WaveState state,
	double target,
	double seconds);

// Columns of a grid at least minCell wide each, always at least one.
[[nodiscard]] int GridColumns(int width, int minCell, int skip);
// How many rows that many cells take.
[[nodiscard]] int GridRows(int count, int columns);

// The rows of a list seen between two offsets, [from, till).
struct RowsRange {
	int from = 0;
	int till = 0;

	friend inline bool operator==(RowsRange a, RowsRange b) {
		return (a.from == b.from) && (a.till == b.till);
	}
};
[[nodiscard]] RowsRange VisibleRows(
	int visibleTop,
	int visibleBottom,
	int rowHeight,
	int count);

// The scroll position that shows [top, bottom) with the least movement.
[[nodiscard]] int ScrollToShow(
	int scrollTop,
	int visibleHeight,
	int top,
	int bottom);

// Every word of the query is somewhere in the fields, in any case.
// An empty query matches everything.
[[nodiscard]] bool MatchesQuery(
	const QStringList &fields,
	const QString &query);

// "FLAC", "MP3": by the name's extension, else by the MIME type, else
// empty.
[[nodiscard]] QString AudioFormat(const QString &name, const QString &mime);

} // namespace MZGram::Player
