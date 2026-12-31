/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <cstdint>

namespace MZGram::Material {

// Pure color role derivation for Material 3 surfaces and controls on top of
// the active Telegram Desktop theme palette (including custom themes).
// No Qt or Telegram dependencies, so mzgram_tests verifies every invariant.

using Argb = std::uint32_t; // 0xAARRGGBB.

struct Palette {
	bool dark = false;

	Argb surfaceLowest = 0;
	Argb surface = 0;
	Argb surfaceLow = 0;
	Argb surfaceContainer = 0;
	Argb surfaceHigh = 0;
	Argb surfaceHighest = 0;

	Argb onSurface = 0;
	Argb onSurfaceVariant = 0;

	Argb outline = 0;
	Argb outlineVariant = 0;

	Argb primary = 0;
	Argb onPrimary = 0;
	Argb primaryContainer = 0;
	Argb onPrimaryContainer = 0;

	Argb secondaryContainer = 0;
	Argb onSecondaryContainer = 0;

	Argb hoverOverlay = 0;
	Argb pressedOverlay = 0;
	Argb focusRing = 0;

	Argb switchOffTrack = 0;
	Argb switchOffOutline = 0;
	Argb switchOffThumb = 0;

	friend inline bool operator==(
		const Palette &a,
		const Palette &b) = default;
};

struct TonalIconColors {
	Argb background = 0;
	Argb foreground = 0;

	friend inline bool operator==(
		const TonalIconColors &a,
		const TonalIconColors &b) = default;
};

// Matches Android M3ListItems.tonalBackground / tonalForeground (HSL lightness
// 0.82 for circle fill, 0.32 for glyph, saturation clamped to [0.55, 1.0]).
[[nodiscard]] TonalIconColors DeriveTonalIcon(Argb top, Argb bottom);

[[nodiscard]] Palette DerivePalette(
	Argb windowBg,
	Argb windowFg,
	Argb subTextFg,
	Argb accentBg);

[[nodiscard]] Argb WithAlpha(Argb color, std::uint8_t alpha);
[[nodiscard]] Argb BlendOpaque(Argb base, Argb overlay, double ratio);
[[nodiscard]] double RelativeLuminance(Argb color);
[[nodiscard]] double Contrast(Argb a, Argb b);

} // namespace MZGram::Material
