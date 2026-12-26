/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_upscale.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace MZGram::Player {
namespace {

constexpr auto kRadius = 3; // Lanczos.
constexpr auto kTaps = 2 * kRadius;
constexpr auto kPi = 3.14159265358979323846;
constexpr auto kMaxScale = 4;
constexpr auto kMaxSide = 800;
constexpr auto kSharpness = 0.7f;
constexpr auto kSharpenLimit = 22.f;
constexpr auto kNoise = 1.5f; // Marks of the compression stay soft.

using Pixel = std::array<float, 3>;

struct Tap {
	std::array<int, kTaps> from = {};
	std::array<float, kTaps> weight = {};
};

[[nodiscard]] double Lanczos(double x) {
	if (std::abs(x) < 1e-6) {
		return 1.;
	} else if (std::abs(x) >= kRadius) {
		return 0.;
	}
	const auto a = kPi * x;
	return kRadius * std::sin(a) * std::sin(a / kRadius) / (a * a);
}

[[nodiscard]] std::vector<Tap> PrepareTaps(int side, int target) {
	auto result = std::vector<Tap>(target);
	for (auto i = 0; i != target; ++i) {
		const auto center = (i + 0.5) * side / target - 0.5;
		const auto first = int(std::floor(center)) - kRadius + 1;
		auto sum = 0.;
		auto weights = std::array<double, kTaps>();
		for (auto j = 0; j != kTaps; ++j) {
			weights[j] = Lanczos(center - (first + j));
			sum += weights[j];
		}
		for (auto j = 0; j != kTaps; ++j) {
			result[i].from[j] = std::clamp(first + j, 0, side - 1);
			result[i].weight[j] = float(weights[j] / sum);
		}
	}
	return result;
}

// Never brighter or darker than the pixels around: no halos on the edges.
template <typename Source>
[[nodiscard]] Pixel Resample(const Tap &tap, Source &&source) {
	auto result = Pixel();
	auto min = Pixel();
	auto max = Pixel();
	for (auto j = 0; j != kTaps; ++j) {
		const Pixel &pixel = source(tap.from[j]);
		const auto close = (j >= kRadius - 1) && (j <= kRadius);
		for (auto c = 0; c != 3; ++c) {
			result[c] += pixel[c] * tap.weight[j];
			if (!close) {
				continue;
			} else if (j == kRadius - 1) {
				min[c] = max[c] = pixel[c];
			} else {
				min[c] = std::min(min[c], pixel[c]);
				max[c] = std::max(max[c], pixel[c]);
			}
		}
	}
	for (auto c = 0; c != 3; ++c) {
		result[c] = std::clamp(result[c], min[c], max[c]);
	}
	return result;
}

[[nodiscard]] float Luma(const Pixel &pixel) {
	return 0.299f * pixel[0] + 0.587f * pixel[1] + 0.114f * pixel[2];
}

// The mean of the 2 * radius + 1 values around, along the rows; the result
// is turned, so doing it twice blurs both ways.
[[nodiscard]] std::vector<float> BlurTurned(
		const std::vector<float> &values,
		int side,
		int radius) {
	auto result = std::vector<float>(values.size());
	const auto count = float(2 * radius + 1);
	for (auto y = 0; y != side; ++y) {
		const auto row = values.data() + size_t(y) * side;
		const auto at = [&](int x) {
			return row[std::clamp(x, 0, side - 1)];
		};
		auto sum = 0.f;
		for (auto x = -radius; x <= radius; ++x) {
			sum += at(x);
		}
		for (auto x = 0; x != side; ++x) {
			result[size_t(x) * side + y] = sum / count;
			sum += at(x + radius + 1) - at(x - radius);
		}
	}
	return result;
}

[[nodiscard]] std::uint32_t Pack(const Pixel &pixel, float add) {
	const auto channel = [&](int index) {
		return std::uint32_t(std::clamp(
			int(std::lround(pixel[index] + add)),
			0,
			255));
	};
	return 0xFF000000U
		| (channel(0) << 16)
		| (channel(1) << 8)
		| channel(2);
}

} // namespace

int UpscaledSide(int side) {
	return std::max(side, std::min(side * kMaxScale, kMaxSide));
}

std::vector<std::uint32_t> UpscaleCover(
		const std::vector<std::uint32_t> &pixels,
		int side,
		int target) {
	if (side <= 0
		|| target < side
		|| pixels.size() != size_t(side) * side) {
		return {};
	}
	const auto taps = PrepareTaps(side, target);

	auto source = std::vector<Pixel>(pixels.size());
	for (auto i = size_t(0); i != pixels.size(); ++i) {
		source[i] = {
			float((pixels[i] >> 16) & 0xFF),
			float((pixels[i] >> 8) & 0xFF),
			float(pixels[i] & 0xFF),
		};
	}
	auto wide = std::vector<Pixel>(size_t(target) * side);
	for (auto y = 0; y != side; ++y) {
		const auto row = source.data() + size_t(y) * side;
		for (auto x = 0; x != target; ++x) {
			wide[size_t(y) * target + x] = Resample(
				taps[x],
				[&](int from) -> const Pixel& { return row[from]; });
		}
	}
	auto large = std::vector<Pixel>(size_t(target) * target);
	auto luma = std::vector<float>(large.size());
	for (auto y = 0; y != target; ++y) {
		for (auto x = 0; x != target; ++x) {
			const auto index = size_t(y) * target + x;
			large[index] = Resample(
				taps[y],
				[&](int from) -> const Pixel& {
					return wide[size_t(from) * target + x];
				});
			luma[index] = Luma(large[index]);
		}
	}

	const auto radius = std::max(
		int(std::lround(target / double(side))),
		1);
	const auto blurred = BlurTurned(
		BlurTurned(luma, target, radius),
		target,
		radius);
	auto result = std::vector<std::uint32_t>(large.size());
	for (auto i = size_t(0); i != large.size(); ++i) {
		const auto detail = luma[i] - blurred[i];
		const auto strong = std::max(std::abs(detail) - kNoise, 0.f);
		const auto add = std::min(strong * kSharpness, kSharpenLimit);
		result[i] = Pack(large[i], (detail < 0.f) ? -add : add);
	}
	return result;
}

} // namespace MZGram::Player
