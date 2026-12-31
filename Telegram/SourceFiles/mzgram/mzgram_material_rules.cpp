/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_material_rules.h"

#include <algorithm>
#include <cmath>

namespace MZGram::Material {
namespace {

[[nodiscard]] double ToLinear(int channel) {
	const auto v = std::clamp(channel, 0, 255) / 255.;
	return (v <= 0.04045) ? (v / 12.92) : std::pow((v + 0.055) / 1.055, 2.4);
}

[[nodiscard]] int Channel(Argb c, int shift) {
	return int((c >> shift) & 0xFFU);
}

[[nodiscard]] Argb PackOpaque(int r, int g, int b) {
	return 0xFF000000U
		| (Argb(std::clamp(r, 0, 255)) << 16)
		| (Argb(std::clamp(g, 0, 255)) << 8)
		| Argb(std::clamp(b, 0, 255));
}

[[nodiscard]] Argb EnsureContrast(
		Argb fg,
		Argb bg,
		Argb fallbackLight,
		Argb fallbackDark,
		double minRatio) {
	if (Contrast(fg, bg) >= minRatio) {
		return fg | 0xFF000000U;
	}
	return (Contrast(fallbackLight, bg) >= Contrast(fallbackDark, bg))
		? (fallbackLight | 0xFF000000U)
		: (fallbackDark | 0xFF000000U);
}

[[nodiscard]] int ColorDistance(Argb a, Argb b) {
	return std::abs(Channel(a, 16) - Channel(b, 16))
		+ std::abs(Channel(a, 8) - Channel(b, 8))
		+ std::abs(Channel(a, 0) - Channel(b, 0));
}

void RgbToHsl(Argb color, double &h, double &s, double &l) {
	const auto r = Channel(color, 16) / 255.;
	const auto g = Channel(color, 8) / 255.;
	const auto b = Channel(color, 0) / 255.;
	const auto mx = std::max({ r, g, b });
	const auto mn = std::min({ r, g, b });
	const auto d = mx - mn;
	l = (mx + mn) / 2.;
	if (d <= 1e-9) {
		h = 0.;
		s = 0.;
		return;
	}
	s = d / (1. - std::abs(2. * l - 1.));
	if (mx == r) {
		h = 60. * std::fmod((g - b) / d, 6.);
	} else if (mx == g) {
		h = 60. * ((b - r) / d + 2.);
	} else {
		h = 60. * ((r - g) / d + 4.);
	}
	if (h < 0.) {
		h += 360.;
	}
}

[[nodiscard]] Argb HslToRgb(double h, double s, double l) {
	const auto c = (1. - std::abs(2. * l - 1.)) * s;
	const auto x = c * (1. - std::abs(std::fmod(h / 60., 2.) - 1.));
	const auto m = l - c / 2.;
	auto r = 0., g = 0., b = 0.;
	if (h < 60.) {
		r = c; g = x;
	} else if (h < 120.) {
		r = x; g = c;
	} else if (h < 180.) {
		g = c; b = x;
	} else if (h < 240.) {
		g = x; b = c;
	} else if (h < 300.) {
		r = x; b = c;
	} else {
		r = c; b = x;
	}
	return PackOpaque(
		int(std::lround((r + m) * 255.)),
		int(std::lround((g + m) * 255.)),
		int(std::lround((b + m) * 255.)));
}

} // namespace

TonalIconColors DeriveTonalIcon(Argb top, Argb bottom) {
	const auto mid = BlendOpaque(top | 0xFF000000U, bottom | 0xFF000000U, 0.5);
	auto h = 0., s = 0., l = 0.;
	RgbToHsl(mid, h, s, l);
	s = std::clamp(s, 0.55, 1.0);
	const auto bg = HslToRgb(h, s, 0.82);
	auto fgL = 0.32;
	auto fg = HslToRgb(h, s, fgL);
	while (fgL > 0.14 && Contrast(fg, bg) < 4.5) {
		fgL -= 0.02;
		fg = HslToRgb(h, s, fgL);
	}
	return {
		.background = bg,
		.foreground = fg,
	};
}

Argb WithAlpha(Argb color, std::uint8_t alpha) {
	return (color & 0x00FFFFFFU) | (Argb(alpha) << 24);
}

Argb BlendOpaque(Argb base, Argb overlay, double ratio) {
	const auto t = std::clamp(ratio, 0., 1.);
	const auto mix = [&](int shift) {
		const auto a = double(Channel(base, shift));
		const auto b = double(Channel(overlay, shift));
		return int(std::lround(a + (b - a) * t));
	};
	return PackOpaque(mix(16), mix(8), mix(0));
}

double RelativeLuminance(Argb color) {
	return 0.2126 * ToLinear(Channel(color, 16))
		+ 0.7152 * ToLinear(Channel(color, 8))
		+ 0.0722 * ToLinear(Channel(color, 0));
}

double Contrast(Argb a, Argb b) {
	const auto la = RelativeLuminance(a) + 0.05;
	const auto lb = RelativeLuminance(b) + 0.05;
	return std::max(la, lb) / std::min(la, lb);
}

Palette DerivePalette(
		Argb windowBg,
		Argb windowFg,
		Argb subTextFg,
		Argb accentBg) {
	const auto bg = windowBg | 0xFF000000U;
	const auto fg = windowFg | 0xFF000000U;
	const auto sub = subTextFg | 0xFF000000U;
	const auto accent = accentBg | 0xFF000000U;

	const auto dark = RelativeLuminance(bg) < 0.25;
	constexpr auto kPureWhite = Argb(0xFFFFFFFFU);
	constexpr auto kPureBlack = Argb(0xFF000000U);
	constexpr auto kDarkInk = Argb(0xFF10161DU);
	constexpr auto kLightInk = Argb(0xFFE8EEF5U);

	// Subtle tonal tint from the active theme accent mixed into neutral
	// surfaces so every theme (including custom themes) gains M3 elevation
	// steps without losing its own identity.
	const auto liftTarget = dark ? kPureWhite : kDarkInk;
	const auto tint = BlendOpaque(liftTarget, accent, 0.28);

	// Page backdrop (surfaceLow) vs card surface (surface).
	// Give dark themes a clear tonal separation between the recessed page
	// backdrop (surfaceLow) and raised cards (surface / surfaceContainer),
	// matching Android's Material 3 surfaces without needing harsh borders.
	auto surface = bg;
	auto surfaceLow = dark
		? BlendOpaque(bg, kPureBlack, 0.36)
		: BlendOpaque(bg, tint, 0.065);
	if (ColorDistance(surface, surfaceLow) < 18) {
		if (dark) {
			// AMOLED pure black: lift cards one tonal step above pure black page.
			surfaceLow = bg;
			surface = BlendOpaque(bg, tint, 0.09);
		} else {
			surfaceLow = BlendOpaque(bg, tint, 0.075);
		}
	}

	const auto surfaceLowest = dark
		? BlendOpaque(surfaceLow, kPureBlack, 0.25)
		: kPureWhite;
	const auto surfaceContainer = BlendOpaque(
		surface,
		tint,
		dark ? 0.11 : 0.06);
	const auto surfaceHigh = BlendOpaque(
		surface,
		tint,
		dark ? 0.18 : 0.105);
	const auto surfaceHighest = BlendOpaque(
		surface,
		tint,
		dark ? 0.24 : 0.15);

	const auto onSurface = EnsureContrast(
		fg,
		surface,
		kLightInk,
		kDarkInk,
		4.5);
	const auto onSurfaceVariant = EnsureContrast(
		sub,
		surface,
		BlendOpaque(surface, kLightInk, 0.72),
		BlendOpaque(surface, kDarkInk, 0.68),
		3.5);

	const auto outline = BlendOpaque(
		surface,
		onSurface,
		dark ? 0.42 : 0.36);
	const auto outlineVariant = WithAlpha(
		onSurface,
		dark ? 0x18 : 0x14);

	// Primary role: keep the theme's accent, adjust brightness if needed so
	// both primary-on-surface (>= 3.0) and onPrimary-on-primary (>= 4.5) hold
	// even on mid-tone custom themes (e.g. medium green or orange).
	auto primary = accent;
	if (Contrast(primary, surface) < 3.0) {
		primary = BlendOpaque(accent, dark ? kPureWhite : kDarkInk, 0.28);
	}
	for (auto step = 0; step != 8; ++step) {
		if (std::max(Contrast(kPureWhite, primary), Contrast(kDarkInk, primary))
			>= 4.5) {
			break;
		}
		primary = BlendOpaque(primary, dark ? kPureWhite : kDarkInk, 0.14);
	}
	const auto onPrimary = EnsureContrast(
		kPureWhite,
		primary,
		kPureWhite,
		kDarkInk,
		4.5);

	const auto primaryContainer = BlendOpaque(
		surface,
		primary,
		dark ? 0.28 : 0.18);
	const auto onPrimaryContainer = EnsureContrast(
		dark ? kLightInk : kDarkInk,
		primaryContainer,
		kLightInk,
		kDarkInk,
		4.5);

	const auto secondaryContainer = BlendOpaque(
		surface,
		primary,
		dark ? 0.20 : 0.14);
	const auto onSecondaryContainer = EnsureContrast(
		onSurface,
		secondaryContainer,
		kLightInk,
		kDarkInk,
		4.5);

	const auto hoverOverlay = WithAlpha(onSurface, dark ? 0x14 : 0x0F);
	const auto pressedOverlay = WithAlpha(onSurface, dark ? 0x20 : 0x1A);
	const auto focusRing = WithAlpha(primary, 0xD8);

	const auto switchOffTrack = surfaceHigh;
	const auto switchOffOutline = outline;
	const auto switchOffThumb = BlendOpaque(
		surface,
		onSurface,
		dark ? 0.56 : 0.48);

	return {
		.dark = dark,
		.surfaceLowest = surfaceLowest,
		.surface = surface,
		.surfaceLow = surfaceLow,
		.surfaceContainer = surfaceContainer,
		.surfaceHigh = surfaceHigh,
		.surfaceHighest = surfaceHighest,
		.onSurface = onSurface,
		.onSurfaceVariant = onSurfaceVariant,
		.outline = outline,
		.outlineVariant = outlineVariant,
		.primary = primary,
		.onPrimary = onPrimary,
		.primaryContainer = primaryContainer,
		.onPrimaryContainer = onPrimaryContainer,
		.secondaryContainer = secondaryContainer,
		.onSecondaryContainer = onSecondaryContainer,
		.hoverOverlay = hoverOverlay,
		.pressedOverlay = pressedOverlay,
		.focusRing = focusRing,
		.switchOffTrack = switchOffTrack,
		.switchOffOutline = switchOffOutline,
		.switchOffThumb = switchOffThumb,
	};
}

} // namespace MZGram::Material
