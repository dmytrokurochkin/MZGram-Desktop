/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"
#include "base/object_ptr.h"
#include "mzgram/mzgram_material_rules.h"
#include "ui/style/style_core_types.h"

#include <QtCore/QRect>
#include <QtCore/QString>
#include <QtGui/QColor>

#include <optional>

class QPainter;
class QPainterPath;
class QRectF;
class QWidget;

namespace style {
struct InputField;
struct SettingsButton;
} // namespace style

namespace Ui {
class AbstractButton;
class InputField;
class RpWidget;
class SettingsButton;
class VerticalLayout;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace MZGram::Material {

// Android IconBackgroundColors pairs for tonal circles on main Settings.
inline constexpr Argb kIconBlueTop = 0xFF1CA5EDU;
inline constexpr Argb kIconBlueBot = 0xFF1488E1U;
inline constexpr Argb kIconBlueAltTop = 0xFF1CA5EDU;
inline constexpr Argb kIconBlueAltBot = 0xFF1387E1U;
inline constexpr Argb kIconBlueDeepTop = 0xFF4F85F6U;
inline constexpr Argb kIconBlueDeepBot = 0xFF3568E8U;
inline constexpr Argb kIconBlueLightTop = 0xFF1BA4EDU;
inline constexpr Argb kIconBlueLightBot = 0xFF1488E1U;
inline constexpr Argb kIconOrangeTop = 0xFFF09F1BU;
inline constexpr Argb kIconOrangeBot = 0xFFE18A11U;
inline constexpr Argb kIconOrangeBrightTop = 0xFFEFA612U;
inline constexpr Argb kIconOrangeBrightBot = 0xFFE77512U;
inline constexpr Argb kIconOrangeDeepTop = 0xFFF28B31U;
inline constexpr Argb kIconOrangeDeepBot = 0xFFE26314U;
inline constexpr Argb kIconGreenTop = 0xFF55CA47U;
inline constexpr Argb kIconGreenBot = 0xFF27B434U;
inline constexpr Argb kIconRedTop = 0xFFF45255U;
inline constexpr Argb kIconRedBot = 0xFFDF3955U;
inline constexpr Argb kIconCyanTop = 0xFF32C0CEU;
inline constexpr Argb kIconCyanBot = 0xFF1D9CC6U;
inline constexpr Argb kIconPurpleTop = 0xFFC46EF4U;
inline constexpr Argb kIconPurpleBot = 0xFF9F55DFU;
inline constexpr Argb kIconPremiumTop = 0xFFB659FFU;
inline constexpr Argb kIconPremiumBot = 0xFF617CFFU;
inline constexpr Argb kIconGrayTop = 0xFF8699AAU;
inline constexpr Argb kIconGrayBot = 0xFF6E8397U;
inline constexpr Argb kIconMZGramBlue = 0xFF3B9BF2U;

// Decorates a Settings row with a 32px Android-style tonal colored circle
// icon and optional quiet subtitle (56px 2-line row, or 44px 1-line row).
// No-op when Material Design is disabled.
void StyleMainSettingsRow(
	Ui::SettingsButton *button,
	not_null<const style::icon*> icon,
	Argb colorTop,
	Argb colorBottom,
	rpl::producer<QString> subtitle = nullptr);

// Adds a quiet second line to a standard icon SettingsButton (56px 2-line row),
// matching Android MZGramSettingsActivity topic rows. No-op when Material is off.
void StyleRowWithSubtitle(
	Ui::SettingsButton *button,
	rpl::producer<QString> subtitle);

// Decorates a topic SettingsButton with an optional inline short subtitle
// (replacing long inter-card paragraphs) and an "(i)" button next to the title
// that opens a dialog with the full explanation. No-op when Material is off.
void DecorateTopicRow(
	Ui::SettingsButton *button,
	not_null<Window::SessionController*> controller,
	rpl::producer<QString> title,
	rpl::producer<QString> shortSubtitle,
	rpl::producer<QString> fullInfoText);

// Attaches an "(i)" info button next to the most recently added subsection
// title in container. No-op when Material is off.
void DecorateSubsectionTitle(
	Ui::VerticalLayout *container,
	not_null<Window::SessionController*> controller,
	rpl::producer<QString> title,
	rpl::producer<QString> fullInfoText);

// Creates the centered MZGram emblem + title + version header widget for the
// MZGram hub page (matching Android AboutHeaderCell).
[[nodiscard]] object_ptr<Ui::RpWidget> CreateAboutHeader(
	not_null<QWidget*> parent,
	rpl::producer<QString> title,
	QString version,
	Fn<void()> onLogoClick);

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

// Paints a Material 3 card row backdrop directly inside a custom widget's
// paintEvent (for widgets that paint their own foreground, e.g. FilterRowButton).
// Returns true when painted (Material enabled).
[[nodiscard]] bool PaintCardRowBackground(
	QPainter &p,
	not_null<const QWidget*> row,
	bool over = false);

// For a custom row that fills itself edge to edge: covers with the page tone
// what sticks out of the card. Call at the end of its paintEvent.
void MaskCardRow(QPainter &p, not_null<const QWidget*> row);

// The outline of one row of a card.
[[nodiscard]] QPainterPath CardRowPath(
	const QRectF &cardRect,
	float64 rTop,
	float64 rBot);

// Side padding of a checkbox or a slider added right to a Settings page, so
// that it starts on the same line as the text of the rows. Stock padding when
// Material is disabled.
[[nodiscard]] style::margins ContentPadding(const style::margins &stock);

// Loose content with a card of its own, such as a text field.
void MarkOwnCard(not_null<QWidget*> widget);

// A list of people, devices or sites as a card of a page: the side margins
// to add it with and the rounded corners over its rows.
[[nodiscard]] style::margins ListCardMargins(const style::margins &stock = {});
void MakeListCard(not_null<Ui::RpWidget*> list);

// Fields on a page have no background of their own.
[[nodiscard]] const style::InputField &PageInputStyle(
	not_null<QWidget*> parent,
	const style::InputField &stock);

// Moves a radio button to the right edge of the text of a row.
[[nodiscard]] std::optional<QPoint> RowRadioPosition(
	not_null<const Ui::AbstractButton*> button,
	const QRect &check);

// Remembers the lock to show it on the Material switch as well.
void SetToggleLocked(not_null<Ui::SettingsButton*> button, bool locked);

// Boxes have no cards, but their switches are the same as on the pages.
void DecorateBoxToggle(not_null<Ui::SettingsButton*> button);

// The tone of the decorated page shown inside host (Info::WrapWidget), to
// paint the title bar and the bottom edge of the layer as one with it.
[[nodiscard]] std::optional<QColor> PageTone(const QWidget *host);

// Paints a Material 3 switch centered inside rect (RTL-aware via outerWidth).
void PaintMaterialSwitch(
	QPainter &p,
	const QRect &rect,
	int outerWidth,
	float64 progress,
	bool disabled);

enum class PageKind {
	Settings, // Distances between cards are brought to one rhythm.
	Profile, // Only the look of rows, the page keeps its own layout.
};

// Decorates a Settings page with M3 tonal backdrop, grouped rounded cards,
// rounded row edges, M3 switches and keyboard focus rings.
// No-op when Material Design is disabled.
void DecorateSettingsPage(
	not_null<Ui::RpWidget*> page,
	not_null<Ui::RpWidget*> inner,
	PageKind kind);

// Decorates the Info::TopBar search field with an M3 tonal pill container.
// No-op when Material Design is disabled.
void DecorateTopBarSearch(
	not_null<Ui::RpWidget*> wrap,
	not_null<Ui::InputField*> field);

} // namespace MZGram::Material
