/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"
#include "ui/style/style_core_types.h"

#include <QtCore/QRect>

class QPainter;
class QWidget;

namespace style {
struct SettingsButton;
} // namespace style

namespace Ui {
class AbstractButton;
class InputField;
class RpWidget;
class SettingsButton;
} // namespace Ui

namespace MZGram::Material {

// Returns true when Material 3 is enabled and widget lives inside a
// decorated Settings page (false for dialogs/boxes or when Material is off).
[[nodiscard]] bool IsInSettingsPage(const QWidget *widget);

// Returns Material 3 aligned padding for a single-line SettingsButton inside
// a Settings page, or stock st.padding otherwise.
[[nodiscard]] style::margins SettingsRowPadding(
	not_null<const Ui::SettingsButton*> button,
	const style::SettingsButton &st);

// Returns Material 3 aligned icon left offset inside a Settings page, or
// stockLeft otherwise.
[[nodiscard]] int SettingsRowIconLeft(
	not_null<const Ui::AbstractButton*> button,
	int stockLeft);

// Returns Material 3 aligned right edge skip inside a Settings page, or
// stockSkip otherwise.
[[nodiscard]] int SettingsRowRightSkip(
	not_null<const Ui::AbstractButton*> button,
	int stockSkip);

// Marks a custom non-SettingsButton widget (e.g. slider row) as a card row
// so it receives M3 card surface fill, 2px neighbor gaps and outer/inner radii.
void MarkCardRow(not_null<Ui::RpWidget*> widget);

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
