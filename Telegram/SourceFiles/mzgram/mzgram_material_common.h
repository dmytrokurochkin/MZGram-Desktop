/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace MZGram::Material {

// Installs a lightweight QApplication event filter that applies Material 3
// outlines and keyboard focus rings to common widgets across the entire app:
// dialogs (BoxLayerWidget), context menus (PopupMenu), tooltips (Tooltip),
// buttons (RoundButton) and input fields (InputField).
// No-op when Material Design is disabled.
void InstallGlobalDecorator();

} // namespace MZGram::Material
