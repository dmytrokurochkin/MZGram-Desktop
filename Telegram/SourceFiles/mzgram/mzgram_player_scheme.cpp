/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_scheme.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace MZGram::Player {
namespace {

constexpr auto kPi = 3.14159265358979323846;
constexpr auto kHues = 36;
constexpr auto kMinSeedChroma = 0.035;
constexpr auto kMinSeedShare = 0.01; // Of all the pixels.
constexpr auto kSeedChromaWeight = 0.7;

// Chroma of the palettes, in OKLCH.
constexpr auto kPrimaryChroma = 0.095;
constexpr auto kSecondaryChroma = 0.042;
constexpr auto kNeutralChroma = 0.014;
constexpr auto kNeutralVariantChroma = 0.02;

struct Rgb {
	double r = 0.; // Linear.
	double g = 0.;
	double b = 0.;
};

struct Lab {
	double l = 0.;
	double a = 0.;
	double b = 0.;
};

[[nodiscard]] double ToLinear(double value) {
	return (value <= 0.04045)
		? (value / 12.92)
		: std::pow((value + 0.055) / 1.055, 2.4);
}

[[nodiscard]] double FromLinear(double value) {
	return (value <= 0.0031308)
		? (value * 12.92)
		: (1.055 * std::pow(value, 1. / 2.4) - 0.055);
}

[[nodiscard]] Rgb Unpack(Argb color) {
	return {
		ToLinear(((color >> 16) & 0xFF) / 255.),
		ToLinear(((color >> 8) & 0xFF) / 255.),
		ToLinear((color & 0xFF) / 255.),
	};
}

[[nodiscard]] Argb Pack(const Rgb &color) {
	const auto channel = [](double value) {
		return Argb(std::lround(
			FromLinear(std::clamp(value, 0., 1.)) * 255.));
	};
	return 0xFF000000U
		| (channel(color.r) << 16)
		| (channel(color.g) << 8)
		| channel(color.b);
}

[[nodiscard]] double Luminance(const Rgb &color) {
	return 0.2126 * color.r + 0.7152 * color.g + 0.0722 * color.b;
}

[[nodiscard]] Lab ToLab(const Rgb &c) {
	const auto l = std::cbrt(
		0.4122214708 * c.r + 0.5363325363 * c.g + 0.0514459929 * c.b);
	const auto m = std::cbrt(
		0.2119034982 * c.r + 0.6806995451 * c.g + 0.1073969566 * c.b);
	const auto s = std::cbrt(
		0.0883024619 * c.r + 0.2817188376 * c.g + 0.6299787005 * c.b);
	return {
		0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
		1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
		0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s,
	};
}

[[nodiscard]] Rgb FromLab(const Lab &c) {
	const auto cube = [](double value) { return value * value * value; };
	const auto l = cube(c.l + 0.3963377774 * c.a + 0.2158037573 * c.b);
	const auto m = cube(c.l - 0.1055613458 * c.a - 0.0638541728 * c.b);
	const auto s = cube(c.l - 0.0894841775 * c.a - 1.2914855480 * c.b);
	return {
		4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
		-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
		-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s,
	};
}

[[nodiscard]] bool InGamut(const Rgb &color) {
	const auto good = [](double value) {
		return (value > -0.0005) && (value < 1.0005);
	};
	return good(color.r) && good(color.g) && good(color.b);
}

// The luminance of a tone: 0 is black, 100 is white.
[[nodiscard]] double ToneLuminance(double tone) {
	const auto value = (tone + 16.) / 116.;
	return (tone > 8.)
		? (value * value * value)
		: (tone * 27. / 24389.);
}

[[nodiscard]] Rgb WithLuminance(double a, double b, double luminance) {
	auto from = 0.;
	auto till = 1.;
	auto result = Rgb();
	for (auto i = 0; i != 24; ++i) {
		const auto middle = (from + till) / 2.;
		result = FromLab({ middle, a, b });
		if (Luminance(result) < luminance) {
			from = middle;
		} else {
			till = middle;
		}
	}
	return result;
}

// The tone comes first, the chroma goes down until the color exists.
[[nodiscard]] Argb Tone(double hue, double chroma, double tone) {
	const auto luminance = ToneLuminance(tone);
	const auto make = [&](double value) {
		return WithLuminance(
			value * std::cos(hue),
			value * std::sin(hue),
			luminance);
	};
	const auto full = make(chroma);
	if (InGamut(full)) {
		return Pack(full);
	}
	auto from = 0.;
	auto till = chroma;
	for (auto i = 0; i != 12; ++i) {
		const auto middle = (from + till) / 2.;
		(InGamut(make(middle)) ? from : till) = middle;
	}
	return Pack(make(from));
}

[[nodiscard]] Argb Blend(Argb a, Argb b, double progress) {
	const auto channel = [&](int shift) {
		const auto from = double((a >> shift) & 0xFF);
		const auto till = double((b >> shift) & 0xFF);
		return Argb(std::lround(from + (till - from) * progress)) << shift;
	};
	return 0xFF000000U | channel(16) | channel(8) | channel(0);
}

} // namespace

Scheme MakeScheme(Argb seed, bool dark) {
	const auto lab = ToLab(Unpack(seed));
	const auto gray = std::hypot(lab.a, lab.b) < 0.01;
	const auto hue = std::atan2(lab.b, lab.a);
	const auto pick = [&](double chroma, double light, double night) {
		return Tone(hue, gray ? 0. : chroma, dark ? night : light);
	};
	return {
		.dark = dark,
		.surface = pick(kNeutralChroma, 98., 6.),
		.surfaceLow = pick(kNeutralChroma, 96., 10.),
		.surfaceContainer = pick(kNeutralChroma, 94., 12.),
		.surfaceHigh = pick(kNeutralChroma, 92., 17.),
		.onSurface = pick(kNeutralChroma, 10., 90.),
		.onSurfaceVariant = pick(kNeutralVariantChroma, 30., 80.),
		.outlineVariant = pick(kNeutralVariantChroma, 80., 30.),
		.primary = pick(kPrimaryChroma, 40., 80.),
		.onPrimary = pick(kPrimaryChroma, 100., 20.),
		.primaryContainer = pick(kPrimaryChroma, 90., 30.),
		.onPrimaryContainer = pick(kPrimaryChroma, 10., 90.),
		.secondaryContainer = pick(kSecondaryChroma, 90., 30.),
		.onSecondaryContainer = pick(kSecondaryChroma, 10., 90.),
	};
}

Scheme BlendSchemes(const Scheme &a, const Scheme &b, double progress) {
	if (progress <= 0.) {
		return a;
	} else if (progress >= 1.) {
		return b;
	}
	auto result = b;
	constexpr auto kFields = std::array{
		&Scheme::surface,
		&Scheme::surfaceLow,
		&Scheme::surfaceContainer,
		&Scheme::surfaceHigh,
		&Scheme::onSurface,
		&Scheme::onSurfaceVariant,
		&Scheme::outlineVariant,
		&Scheme::primary,
		&Scheme::onPrimary,
		&Scheme::primaryContainer,
		&Scheme::onPrimaryContainer,
		&Scheme::secondaryContainer,
		&Scheme::onSecondaryContainer,
	};
	for (const auto field : kFields) {
		result.*field = Blend(a.*field, b.*field, progress);
	}
	return result;
}

Argb SeedColor(const std::vector<Argb> &pixels, Argb fallback) {
	struct Bin {
		double count = 0.;
		double l = 0.;
		double a = 0.;
		double b = 0.;
		double chroma = 0.;
	};
	auto bins = std::array<Bin, kHues>();
	for (const auto pixel : pixels) {
		const auto lab = ToLab(Unpack(pixel));
		const auto chroma = std::hypot(lab.a, lab.b);
		if (chroma < kMinSeedChroma || lab.l < 0.2 || lab.l > 0.96) {
			continue;
		}
		const auto turn = std::atan2(lab.b, lab.a) / (2. * kPi) + 0.5;
		auto &bin = bins[std::clamp(int(turn * kHues), 0, kHues - 1)];
		bin.count += 1.;
		bin.l += lab.l;
		bin.a += lab.a;
		bin.b += lab.b;
		bin.chroma += chroma;
	}
	const auto around = [&](int index) {
		auto result = Bin();
		for (const auto shift : { -1, 0, 1 }) {
			const auto &bin = bins[(index + shift + kHues) % kHues];
			result.count += bin.count;
			result.l += bin.l;
			result.a += bin.a;
			result.b += bin.b;
			result.chroma += bin.chroma;
		}
		return result;
	};
	auto best = Bin();
	auto bestScore = 0.;
	for (auto i = 0; i != kHues; ++i) {
		const auto bin = around(i);
		if (bin.count <= 0. || bin.count < pixels.size() * kMinSeedShare) {
			continue;
		}
		const auto share = bin.count / pixels.size();
		const auto vivid = std::min(bin.chroma / bin.count / 0.2, 1.);
		const auto score = share + kSeedChromaWeight * vivid;
		if (score > bestScore) {
			bestScore = score;
			best = bin;
		}
	}
	if (best.count <= 0.) {
		return fallback;
	}
	return Pack(FromLab({
		best.l / best.count,
		best.a / best.count,
		best.b / best.count,
	}));
}

double Contrast(Argb a, Argb b) {
	const auto first = Luminance(Unpack(a)) + 0.05;
	const auto second = Luminance(Unpack(b)) + 0.05;
	return std::max(first, second) / std::min(first, second);
}

} // namespace MZGram::Player
