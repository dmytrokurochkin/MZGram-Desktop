/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"
#include "ui/style/style_core_color.h"

#include <QtCore/QRect>
#include <QtGui/QBrush>

class QPainter;
class QWidget;

namespace Ui {
class InputField;
class RpWidget;
} // namespace Ui

namespace MZGram::Material {

// Paints a chat list row background with M3 rounded selection/active pill.
// Falls back to Telegram's flat fillRect when Material Design is disabled.
void PaintDialogRowBackground(
	QPainter &p,
	const QRect &geometry,
	bool active,
	bool selected,
	const QBrush &currentBg);

// Paints a smooth Material 3 pill unread badge when enabled.
// Returns true if painted, false to let Telegram paint the stock badge.
[[nodiscard]] bool PaintUnreadBadgePill(
	QPainter &p,
	const QRect &rect,
	style::color bg);

// Decorates the dialogs search field with an M3 focus ring and pill tone.
void DecorateDialogsSearch(
	not_null<Ui::RpWidget*> container,
	not_null<Ui::InputField*> search);

// Paints the folder rail tonal backdrop (surfaceLow + 1px outlineVariant).
// Returns true if painted.
[[nodiscard]] bool PaintFiltersRailBackground(
	QPainter &p,
	const QRect &clip,
	int totalWidth,
	int totalHeight);

// Decorates the folder rail buttons with M3 active/hover pill indicators.
void DecorateFiltersRail(not_null<Ui::RpWidget*> container);

// Paints the side menu tonal surface + edge outline.
// Returns true if painted.
[[nodiscard]] bool PaintMainMenuBackground(
	QPainter &p,
	const QRect &clip,
	int totalWidth,
	int totalHeight);

// Decorates side menu rows with rounded hover masks and focus rings.
void DecorateMainMenu(not_null<Ui::RpWidget*> menu);

} // namespace MZGram::Material
