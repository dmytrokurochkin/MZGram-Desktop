/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <cstdint>
#include <vector>

namespace MZGram::Player {

// The colors of the open player: a tonal scheme made from one color of the
// cover, so the buttons, the texts and the background go together and stay
// readable. No app dependencies, so mzgram_tests checks them.

using Argb = std::uint32_t; // 0xAARRGGBB, always opaque here.

struct Scheme {
	bool dark = false;
	Argb surface = 0;
	Argb surfaceLow = 0;
	Argb surfaceContainer = 0;
	Argb surfaceHigh = 0;
	Argb onSurface = 0;
	Argb onSurfaceVariant = 0;
	Argb outlineVariant = 0;
	Argb primary = 0;
	Argb onPrimary = 0;
	Argb primaryContainer = 0;
	Argb onPrimaryContainer = 0;
	Argb secondaryContainer = 0;
	Argb onSecondaryContainer = 0;

	friend inline bool operator==(
		const Scheme &a,
		const Scheme &b) = default;
};

[[nodiscard]] Scheme MakeScheme(Argb seed, bool dark);
[[nodiscard]] Scheme BlendSchemes(
	const Scheme &a,
	const Scheme &b,
	double progress);

// The color a cover is remembered by: the one of its most common vivid
// hues. The fallback for a cover with (almost) no color in it.
[[nodiscard]] Argb SeedColor(
	const std::vector<Argb> &pixels,
	Argb fallback);

// Of two colors, from 1 to 21, as WCAG counts it.
[[nodiscard]] double Contrast(Argb a, Argb b);

} // namespace MZGram::Player
