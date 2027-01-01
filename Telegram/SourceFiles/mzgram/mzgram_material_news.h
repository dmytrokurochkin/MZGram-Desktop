/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"
#include "ui/style/style_core.h"

class QPainter;

namespace MZGram::Material {

// News as Material 3: a page tone with a tonal card for every post instead
// of flat rows with lines between them. With the option off nothing changes.

// The paddings of the posts get the margins of the card added. Called once,
// before the first post is laid out.
void ApplyNewsShape();

// The tone around the cards, or the given stock color.
[[nodiscard]] const style::color &NewsPageColor(const style::color &stock);

[[nodiscard]] QRect NewsCardRect(QSize row);
[[nodiscard]] int NewsCardRadius();

// The tabs are as wide as the cards.
[[nodiscard]] style::margins NewsStripPadding(const style::margins &stock);

// The name and the text of an expanded post start after the userpic.
[[nodiscard]] int NewsNameLeft(int stock);

// Both return false for the stock look.
bool PaintNewsCard(QPainter &p, QSize row, bool over);
bool PaintNewsTopBar(QPainter &p, QRect rect);

} // namespace MZGram::Material
