/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "lang/lang_text_entity.h"
#include "mzgram/mzgram_material.h"

namespace MZGram::Material {
namespace details {

// Used in place of tr::upper: Material 3 has no captions in capitals.
struct CapsProjection {
	[[nodiscard]] QString operator()(const QString &value) const {
		return Enabled() ? value : tr::upper(value);
	}
	[[nodiscard]] TextWithEntities operator()(
			const TextWithEntities &value) const {
		return Enabled() ? value : tr::upper(value);
	}
	[[nodiscard]] TextWithEntities operator()(
			TextWithEntities &&value) const {
		return Enabled() ? std::move(value) : tr::upper(std::move(value));
	}
};

} // namespace details

inline constexpr details::CapsProjection Caps{};

} // namespace MZGram::Material
