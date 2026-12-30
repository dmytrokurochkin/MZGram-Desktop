/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"

#include <QtCore/QRect>

class QPainter;

namespace Ui {
class InputField;
class RpWidget;
class SettingsButton;
} // namespace Ui

namespace MZGram::Material {

// Paints a Material 3 switch centered inside rect (RTL-aware via outerWidth).
void PaintMaterialSwitch(
	QPainter &p,
	const QRect &rect,
	int outerWidth,
	float64 progress,
	bool disabled);

// Decorates a Settings page with M3 tonal backdrop, grouped rounded cards,
// rounded row edges, M3 switches and keyboard focus rings.
// No-op when Material Design is disabled.
void DecorateSettingsPage(
	not_null<Ui::RpWidget*> page,
	not_null<Ui::RpWidget*> inner);

// Decorates the Info::TopBar search field with an M3 tonal pill container.
// No-op when Material Design is disabled.
void DecorateTopBarSearch(
	not_null<Ui::RpWidget*> wrap,
	not_null<Ui::InputField*> field);

} // namespace MZGram::Material
