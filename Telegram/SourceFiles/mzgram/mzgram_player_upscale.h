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

// A small cover made larger with sharp edges, for the songs that have no
// larger one anywhere. Both are squares of opaque 0xAARRGGBB pixels. No app
// dependencies, so mzgram_tests checks it. Empty for a wrong input.
[[nodiscard]] std::vector<std::uint32_t> UpscaleCover(
	const std::vector<std::uint32_t> &pixels,
	int side,
	int target);

// The side to make it of: not everything can be saved by this.
[[nodiscard]] int UpscaledSide(int side);

} // namespace MZGram::Player
