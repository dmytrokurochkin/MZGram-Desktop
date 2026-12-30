/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QRect>

class QPainter;

namespace MZGram::Material {

// Paints the chat header bar with M3 surface and 1px bottom outlineVariant.
// Returns true if painted.
[[nodiscard]] bool PaintChatTopBarBackground(QPainter &p, const QRect &rect);

// Paints the pinned message bar with M3 surface and 1px bottom outlineVariant.
// Returns true if painted.
[[nodiscard]] bool PaintPinnedBarBackground(
	QPainter &p,
	const QRect &full,
	const QRect &clip);

// Paints the reply/edit/forward preview bar above compose input.
// Returns true if painted.
[[nodiscard]] bool PaintComposeReplyBackground(QPainter &p, const QRect &rect);

// Paints the full-width docked M3 compose bar with a rounded tonal pill
// container behind the message input field. Returns true if painted.
[[nodiscard]] bool PaintComposeBarBackground(
	QPainter &p,
	const QRect &full,
	const QRect &clip,
	const QRect &fieldGeometry,
	bool fieldVisible,
	bool fieldFocused);

} // namespace MZGram::Material
