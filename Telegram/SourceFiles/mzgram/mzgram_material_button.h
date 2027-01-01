/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "mzgram/mzgram_material.h"
#include "ui/widgets/buttons.h"

namespace MZGram::Material {

// Used in place of RoundButtonTextTransform::ToUpper: Material 3 has no
// captions in capitals.
[[nodiscard]] inline Ui::RoundButtonTextTransform ButtonCaps() {
	return Enabled()
		? Ui::RoundButtonTextTransform::NoTransform
		: Ui::RoundButtonTextTransform::ToUpper;
}

} // namespace MZGram::Material
