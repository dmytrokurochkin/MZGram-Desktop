/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <array>

class QWidget;

namespace Ui {
class VerticalLayout;
} // namespace Ui

namespace MZGram {

// The rounding of the notification popups the app draws itself. The ones of
// the system look as the system wants. Zero is Telegram's square look.
inline constexpr auto kPopupRadii = std::array{ 0, 8, 12, 16, 20, 24 };

extern const char kOptionPopupRadius[];
[[nodiscard]] int PopupRadius();

// For a popup window with an own border, before it is shown first. Keeps
// itself above everything the popup has or gets later.
void RoundPopupCorners(not_null<QWidget*> popup);

// The choice in Settings > Notifications.
void AddPopupRadiusSetting(not_null<Ui::VerticalLayout*> container);

} // namespace MZGram
