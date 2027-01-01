/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"
#include "mzgram/mzgram_material_rules.h"

#include <QtCore/QRectF>
#include <QtGui/QColor>

class QPainter;
class QWidget;

namespace style {
struct MultiSelect;
} // namespace style

namespace MZGram::Material {

// Master switch stored in base::options.
extern const char kOptionMaterialDesign[];

// Active state for the current process (latched on first read so toggling
// in Settings does not leave half-styled widgets before restart).
[[nodiscard]] bool Enabled();

// Saved option value for the Settings UI toggle.
[[nodiscard]] bool OptionEnabled();
void SetOptionEnabled(bool enabled);

// Cached M3 color roles derived from the active Telegram palette.
// Recomputed only when style::PaletteChanged() fires.
[[nodiscard]] const Palette &Colors();

[[nodiscard]] QColor Color(Argb color);

// Checkboxes and radio buttons of the whole app get the tone of the Material
// switches and sliders. Call when the theme is loaded, before any window.
void ApplyControlTones();

// The strip above a part of a list: "Recent", "Global search". The tone of
// the list or of the box under Material, the grey bar of Telegram otherwise.
[[nodiscard]] const style::color &SectionBarBg(bool inBox = false);
[[nodiscard]] const style::color &SectionBarFg();

// What a part of a dialog that goes on with a divider is painted with.
[[nodiscard]] const style::color &DividerBg();

// The field of a dialog with a search is a pill. False for the stock look.
[[nodiscard]] bool SearchPill(const style::MultiSelect &st);
void PaintSearchPill(QPainter &p, QSize size);

// The corners and the shadow of every dialog. Called once, right after the
// styles are ready and before the first corner is cached.
void ApplyDialogShape();

// A field of the login or of the lock screen lies on a rounded tone with a
// ring while it is typed in, as on the phone, instead of a line below it.
void FillField(not_null<QWidget*> field);

// The ring turns red, next to showError(), till the text is changed.
void FillFieldError(not_null<QWidget*> field, bool shown = true);

// The contents of a dialog are a filled rectangle. Where it reaches into the
// rounded corners the dialog itself, of the same color, is left to be seen.
void KeepDialogCorners(not_null<QObject*> polished);

// Boxes keep the side margins of Telegram's own rows, there are no cards.
[[nodiscard]] bool IsInBox(const QWidget *widget);

// Respects anim::Disabled() and PowerSaving::kAnimations.
[[nodiscard]] bool AnimationsEnabled();
[[nodiscard]] crl::time Duration(int ms);

// Shared keyboard focus ring for Material controls.
void PaintFocusRing(QPainter &p, const QRectF &rect, float64 radius);

} // namespace MZGram::Material
