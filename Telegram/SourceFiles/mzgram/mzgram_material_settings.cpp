/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_material_settings.h"

#include "base/invoke_queued.h"
#include "base/weak_qptr.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_material.h"
#include "mzgram/mzgram_material_page.h"
#include "ui/effects/animations.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/style/style_core.h"
#include "ui/ui_utility.h"
#include "ui/widgets/box_content_divider.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/tooltip.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include "styles/palette.h"
#include "styles/style_layers.h"
#include "styles/style_mzgram_material.h"
#include "styles/style_settings.h"

#include <QtCore/QChildEvent>
#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>

#include <algorithm>
#include <cmath>
#include <typeinfo>

namespace MZGram::Material {
namespace {

constexpr auto kRowDecoratedProp = "mzMaterialRowDecorated";
constexpr auto kToggleLockedProp = "mzMaterialToggleLocked";
constexpr auto kContainerWatchedProp = "mzMaterialContainerWatched";
constexpr auto kCardRowProp = "mzMaterialCardRow";
constexpr auto kCustomLayoutProp = "mzMaterialCustomLayout";
constexpr auto kCircleLeftProp = "mzMaterialCircleLeft";
constexpr auto kTonalCircleIconProp = "mzMaterialTonalCircleIcon";
constexpr auto kPadTopProp = "mzMaterialPadTop";
constexpr auto kPadBottomProp = "mzMaterialPadBottom";
constexpr auto kInfoExtraRightProp = "mzMaterialInfoExtraRight";

[[nodiscard]] QColor LerpColor(const QColor &a, const QColor &b, float64 t) {
	const auto k = std::clamp(t, 0., 1.);
	return QColor(
		int(std::lround(a.red() + (b.red() - a.red()) * k)),
		int(std::lround(a.green() + (b.green() - a.green()) * k)),
		int(std::lround(a.blue() + (b.blue() - a.blue()) * k)),
		int(std::lround(a.alpha() + (b.alpha() - a.alpha()) * k)));
}

[[nodiscard]] bool IsChildSplitToggle(const QWidget *w) {
	return w
		&& dynamic_cast<const Ui::SettingsButton*>(w)
		&& dynamic_cast<const Ui::SettingsButton*>(w->parentWidget());
}

[[nodiscard]] bool IsDirectCardRow(const QWidget *w) {
	if (!w || w->testAttribute(Qt::WA_TransparentForMouseEvents)) {
		return false;
	}
	if (w->property("mzMaterialDivider").toBool()
		|| w->property("mzMaterialHeader").toBool()) {
		return false;
	}
	if (w->property(kCardRowProp).toBool()) {
		return true;
	}
	return dynamic_cast<const Ui::SettingsButton*>(w) != nullptr
		&& !IsChildSplitToggle(w);
}

// Checks whether a sibling widget's touching edge (bottom if above us,
// top if below us) is a card row (directly or through layout wrappers like
// Ui::SlideWrap / Ui::PaddingWrap / Ui::VerticalLayout).
[[nodiscard]] bool EdgeHasCardRow(const QWidget *w, bool checkBottomEdge) {
	if (!w || w->testAttribute(Qt::WA_TransparentForMouseEvents)) {
		return false;
	}
	if (w->property("mzMaterialDivider").toBool()
		|| w->property("mzMaterialHeader").toBool()
		|| dynamic_cast<const Ui::BoxContentDivider*>(w)) {
		return false;
	}
	if (IsDirectCardRow(w)) {
		return true;
	}
	// Do not descend into interactive non-row controls or labels.
	if (dynamic_cast<const Ui::AbstractButton*>(w)) {
		return false;
	}
	const QWidget *edgeChild = nullptr;
	for (const auto child : w->children()) {
		const auto cw = qobject_cast<const QWidget*>(child);
		if (!cw || !cw->isVisibleTo(const_cast<QWidget*>(w))
			|| cw->height() <= 0
			|| cw->testAttribute(Qt::WA_TransparentForMouseEvents)) {
			continue;
		}
		if (!edgeChild) {
			edgeChild = cw;
		} else if (checkBottomEdge) {
			if (cw->y() + cw->height() > edgeChild->y() + edgeChild->height()) {
				edgeChild = cw;
			}
		} else {
			if (cw->y() < edgeChild->y()) {
				edgeChild = cw;
			}
		}
	}
	if (!edgeChild) {
		return false;
	}
	// Only accept if the edge child actually reaches near the touching edge.
	const auto kEdgeTol = style::ConvertScale(6);
	if (checkBottomEdge) {
		if ((w->height() - (edgeChild->y() + edgeChild->height())) > kEdgeTol) {
			return false;
		}
	} else {
		if (edgeChild->y() > kEdgeTol) {
			return false;
		}
	}
	return EdgeHasCardRow(edgeChild, checkBottomEdge);
}

// Walks up through single-child wrappers (e.g. Ui::SlideWrap) so wrapped
// rows like "Chat Folders" group seamlessly with their neighbors.
[[nodiscard]] const QWidget *ResolveLayoutItem(not_null<const QWidget*> row) {
	const QWidget *item = row.get();
	while (const auto parent = item->parentWidget()) {
		auto visibleSiblings = 0;
		for (const auto child : parent->children()) {
			if (const auto w = qobject_cast<const QWidget*>(child)) {
				if (w != item && !w->property(kRowDecoratedProp).toBool()
					&& w->isVisibleTo(parent)
					&& !w->testAttribute(Qt::WA_TransparentForMouseEvents)) {
					++visibleSiblings;
				}
			}
		}
		if (visibleSiblings > 0) {
			break;
		}
		item = parent;
	}
	return item;
}

// Determines whether a Settings row is the top and/or bottom row of its
// contiguous card group inside its layout, so outer corners use 18px and
// inner corners use 4px with a 2px page-colored gap between neighbors.
struct GroupEdges {
	bool top = true;
	bool bottom = true;
};

[[nodiscard]] GroupEdges ComputeGroupEdges(not_null<const QWidget*> row) {
	const auto item = ResolveLayoutItem(row);
	const auto parent = item->parentWidget();
	if (!parent) {
		return {};
	}
	const auto rowTop = item->y();
	const auto rowBottom = item->y() + item->height();
	auto hasAbove = false;
	auto hasBelow = false;
	const auto kMaxGap = style::ConvertScale(6);
	const auto scanParent = [&](const QWidget *target, bool checkAbove, bool checkBelow) {
		const auto p = target->parentWidget();
		if (!p) {
			return;
		}
		const auto tTop = target->y();
		const auto tBot = target->y() + target->height();
		for (const auto child : p->children()) {
			const auto sibling = qobject_cast<const QWidget*>(child);
			if (!sibling || sibling == target || !sibling->isVisibleTo(p)
				|| sibling->height() <= 0
				|| sibling->testAttribute(Qt::WA_TransparentForMouseEvents)) {
				continue;
			}
			const auto sibTop = sibling->y();
			const auto sibBottom = sibling->y() + sibling->height();
			if (checkAbove && std::abs(sibBottom - tTop) <= kMaxGap
				&& EdgeHasCardRow(sibling, true)) {
				hasAbove = true;
			}
			if (checkBelow && std::abs(sibTop - tBot) <= kMaxGap
				&& EdgeHasCardRow(sibling, false)) {
				hasBelow = true;
			}
		}
	};
	scanParent(item, true, true);
	// If the row sits at the top/bottom edge of a toggled scope wrapper
	// (e.g. Ghost Mode exceptions inside SlideWrap), check the scope's neighbors.
	if (!hasAbove && rowTop <= kMaxGap) {
		scanParent(ResolveLayoutItem(parent), true, false);
	}
	if (!hasBelow && (parent->height() - rowBottom) <= kMaxGap) {
		scanParent(ResolveLayoutItem(parent), false, true);
	}
	return {
		.top = !hasAbove && !row->property(kJoinAboveProp).toBool(),
		.bottom = !hasBelow && !row->property(kJoinBelowProp).toBool(),
	};
}

[[nodiscard]] bool HasCardAncestor(const QWidget *w) {
	for (auto p = w; p != nullptr; p = p->parentWidget()) {
		if (IsDirectCardRow(p) || p->property(kOnCardProp).toBool()) {
			return true;
		}
	}
	return false;
}

// Transparent overlay on top of a Ui::SettingsButton:
// 1) Masks the outer left/right margins with surfaceLow and draws the
//    grouped card border & rounded top/bottom corners.
// 2) Paints a Material 3 switch over Telegram's stock toggle area.
// 3) Paints a keyboard focus ring when the button has focus.
void PaintSwitchLock(
		QPainter &p,
		not_null<const Ui::SettingsButton*> button,
		const QRect &rect,
		int outerWidth,
		float64 progress) {
	const auto &icon = button->st().toggle.lockIcon;
	if (icon.empty() || !button->property(kToggleLockedProp).toBool()) {
		return;
	}
	const auto &colors = Colors();
	const auto shift = (rect.width() - rect.height()) * (progress - 0.5);
	const auto thumb = style::rtlrect(
		rect.translated(int(base::SafeRound(shift)), 0),
		outerWidth);
	icon.paintInCenter(p, thumb, LerpColor(
		Color(colors.switchOffTrack),
		Color(colors.primary),
		progress));
}

class RowOverlay final : public Ui::RpWidget {
public:
	explicit RowOverlay(not_null<Ui::SettingsButton*> button);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	void syncGeometry();
	void setToggled(bool toggled, bool animated);

	const not_null<Ui::SettingsButton*> _button;
	bool _hasToggle = false;
	bool _toggled = false;
	Ui::Animations::Simple _toggleAnim;

};

RowOverlay::RowOverlay(not_null<Ui::SettingsButton*> button)
: RpWidget(button.get())
, _button(button) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	syncGeometry();
	_button->installEventFilter(this);

	if (auto toggled = _button->toggledValue()) {
		_hasToggle = true;
		auto first = std::make_shared<bool>(true);
		std::move(
			toggled
		) | rpl::on_next([=](bool value) {
			const auto animated = !(*first);
			*first = false;
			setToggled(value, animated);
		}, lifetime());
	}

	style::PaletteChanged(
	) | rpl::on_next([=] {
		update();
	}, lifetime());

	show();
	raise();
}

void RowOverlay::syncGeometry() {
	setGeometry(_button->rect());
}

void RowOverlay::setToggled(bool toggled, bool animated) {
	const auto changed = (_toggled != toggled);
	_toggled = toggled;
	if (!animated || !changed || !AnimationsEnabled()) {
		_toggleAnim.stop();
		update();
		return;
	}
	_toggleAnim.start(
		[=] { update(); },
		_toggled ? 0. : 1.,
		_toggled ? 1. : 0.,
		Duration(st::mzMaterialDurationNormal));
}

bool RowOverlay::eventFilter(QObject *o, QEvent *e) {
	if (o == _button.get()) {
		switch (e->type()) {
		case QEvent::Resize:
			syncGeometry();
			break;
		case QEvent::ChildAdded:
			InvokeQueued(this, [=] { raise(); });
			break;
		case QEvent::FocusIn:
		case QEvent::FocusOut:
		case QEvent::Enter:
		case QEvent::Leave:
		case QEvent::EnabledChange:
			update();
			break;
		default:
			break;
		}
	}
	return false;
}

void RowOverlay::paintEvent(QPaintEvent *e) {
	const auto w = width();
	const auto h = height();
	if (w <= 0 || h <= 0) {
		return;
	}
	const auto &colors = Colors();
	const auto pageBg = Color(colors.surfaceLow);
	const auto marginX = st::mzMaterialCardMargin.left();
	const auto outerR = float64(st::mzMaterialCardRadius);
	const auto innerR = float64(st::mzMaterialInnerCornerRadius);
	const auto halfGap = float64(st::mzMaterialRowGap) / 2.;
	const auto edges = ComputeGroupEdges(_button);
	const auto topInset = edges.top ? 0. : halfGap;
	const auto botInset = edges.bottom ? 0. : halfGap;
	const auto cardH = std::max(0., float64(h) - topInset - botInset);

	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	// 1. Mask outer left/right margins, 2px page-colored neighbor gaps,
	//    18px outer corners and 4px inner corners with surfaceLow.
	if (w > marginX * 2 + 4 && cardH > 0.) {
		const auto cardLeft = float64(marginX);
		const auto cardRight = float64(w - marginX);
		const auto cardRect = QRectF(cardLeft, topInset, cardRight - cardLeft, cardH);

		auto outer = QPainterPath();
		outer.addRect(QRectF(0., 0., float64(w), float64(h)));

		const auto rTop = std::min(edges.top ? outerR : innerR, cardH / 2.);
		const auto rBot = std::min(edges.bottom ? outerR : innerR, cardH / 2.);
		const auto inner = CardRowPath(cardRect, rTop, rBot);

		p.setPen(Qt::NoPen);
		p.setBrush(pageBg);
		p.drawPath(outer.subtracted(inner));
	}

	// 2. Material 3 switch aligned cleanly inside the card right padding.
	if (_hasToggle) {
		const auto &st = _button->st();
		const auto &toggleSt = st.toggle;
		const auto toggleSize = QSize(
			2 * toggleSt.border + toggleSt.diameter + toggleSt.width,
			2 * toggleSt.border + toggleSt.diameter);
		const auto stockRect = QRect(
			QPoint(w - st.toggleSkip - toggleSize.width(), (h - toggleSize.height()) / 2),
			toggleSize);
		const auto sw = st::mzMaterialSwitchWidth;
		const auto sh = st::mzMaterialSwitchHeight;
		const auto m3Left = std::max(
			marginX + 8,
			w - marginX - st::mzMaterialSwitchRightPadding - sw);
		const auto m3Rect = QRect(m3Left, (h - sh) / 2, sw, sh);
		if (!m3Rect.isEmpty()) {
			const auto over = (_button->isOver() || _button->isDown())
				&& !_button->isDisabled();
			const auto rowBg = over ? st.textBgOver->c : st.textBg->c;
			const auto pad = st::mzMaterialSwitchOutline + 2;
			const auto cover = stockRect.united(m3Rect).marginsAdded(
				{ pad, pad, pad, pad });
			// Clamp cover inside card edges and gap insets so we never overwrite pageBg.
			const auto topBound = int(std::ceil(topInset));
			const auto botBound = h - int(std::ceil(botInset));
			const auto cardBounds = QRect(
				marginX,
				topBound,
				std::max(0, w - marginX * 2),
				std::max(0, botBound - topBound));
			const auto safeCover = cover.intersected(cardBounds);
			const auto rtlCover = style::rtlrect(safeCover, w);

			p.setPen(Qt::NoPen);
			p.setBrush(rowBg);
			p.drawRect(rtlCover);

			const auto progress = _toggleAnim.value(_toggled ? 1. : 0.);
			PaintMaterialSwitch(
				p,
				m3Rect,
				w,
				progress,
				_button->isDisabled());
			PaintSwitchLock(p, _button, m3Rect, w, progress);
		}
	}

	// 3. Keyboard focus ring.
	if (_button->hasFocus()) {
		const auto inset = float64(marginX + st::mzMaterialBorderWidth);
		if (w > inset * 2 + 8 && cardH > 4.) {
			PaintFocusRing(
				p,
				QRectF(inset, topInset + 2., float64(w) - inset * 2., cardH - 4.),
				float64(st::mzMaterialRowRadius));
		}
	}
}

class ListCardMask final : public Ui::RpWidget {
public:
	explicit ListCardMask(not_null<Ui::RpWidget*> list);

protected:
	void paintEvent(QPaintEvent *e) override;

private:
	const not_null<Ui::RpWidget*> _list;

};

ListCardMask::ListCardMask(not_null<Ui::RpWidget*> list)
: RpWidget(list.get())
, _list(list) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	_list->sizeValue() | rpl::on_next([=](QSize size) {
		setGeometry(QRect(QPoint(), size));
	}, lifetime());
	style::PaletteChanged() | rpl::on_next([=] {
		update();
	}, lifetime());
	show();
	raise();
}

void ListCardMask::paintEvent(QPaintEvent *e) {
	const auto edges = ComputeGroupEdges(_list);
	const auto halfGap = float64(st::mzMaterialRowGap) / 2.;
	const auto card = QRectF(rect()).marginsRemoved({
		0.,
		edges.top ? 0. : halfGap,
		0.,
		edges.bottom ? 0. : halfGap,
	});
	if (card.height() <= 0.) {
		return;
	}
	const auto outer = float64(st::mzMaterialCardRadius);
	const auto inner = float64(st::mzMaterialInnerCornerRadius);
	const auto half = card.height() / 2.;
	auto path = QPainterPath();
	path.addRect(QRectF(rect()));
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(Color(Colors().surfaceLow));
	p.drawPath(path.subtracted(CardRowPath(
		card,
		std::min(edges.top ? outer : inner, half),
		std::min(edges.bottom ? outer : inner, half))));
}

class BoxToggleOverlay final : public Ui::RpWidget {
public:
	explicit BoxToggleOverlay(not_null<Ui::SettingsButton*> button);

protected:
	void paintEvent(QPaintEvent *e) override;

private:
	const not_null<Ui::SettingsButton*> _button;
	bool _toggled = false;
	Ui::Animations::Simple _toggleAnim;

};

BoxToggleOverlay::BoxToggleOverlay(not_null<Ui::SettingsButton*> button)
: RpWidget(button.get())
, _button(button)
, _toggled(button->toggled()) {
	setAttribute(Qt::WA_TransparentForMouseEvents);

	const auto &toggle = _button->st().toggle;
	auto padding = _button->st().padding;
	padding.setRight(padding.right()
		+ std::max(
			st::mzMaterialSwitchWidth
				- (2 * toggle.border + toggle.diameter + toggle.width),
			0));
	_button->setPaddingOverride(padding);

	_button->sizeValue() | rpl::on_next([=](QSize size) {
		setGeometry(QRect(QPoint(), size));
	}, lifetime());
	_button->toggledChanges() | rpl::on_next([=](bool toggled) {
		if (_toggled == toggled) {
			return;
		}
		_toggled = toggled;
		_toggleAnim.start(
			[=] { update(); },
			toggled ? 0. : 1.,
			toggled ? 1. : 0.,
			Duration(st::universalDuration));
		update();
	}, lifetime());
	style::PaletteChanged() | rpl::on_next([=] {
		update();
	}, lifetime());
	show();
	raise();
}

void BoxToggleOverlay::paintEvent(QPaintEvent *e) {
	const auto &st = _button->st();
	const auto stock = QSize(
		2 * st.toggle.border + st.toggle.diameter + st.toggle.width,
		2 * st.toggle.border + st.toggle.diameter);
	const auto place = [&](QSize size) {
		return QRect(
			QPoint(
				width() - st.toggleSkip - size.width(),
				(height() - size.height()) / 2),
			size);
	};
	const auto rect = place(
		{ st::mzMaterialSwitchWidth, st::mzMaterialSwitchHeight });
	const auto pad = st::mzMaterialSwitchOutline + 2;
	const auto over = (_button->isOver() || _button->isDown())
		&& !_button->isDisabled();

	auto p = QPainter(this);
	p.fillRect(
		style::rtlrect(
			place(stock).united(rect).marginsAdded({ pad, pad, pad, pad }),
			width()).intersected(this->rect()),
		over ? st.textBgOver : st.textBg);
	const auto progress = _toggleAnim.value(_toggled ? 1. : 0.);
	PaintMaterialSwitch(p, rect, width(), progress, _button->isDisabled());
	PaintSwitchLock(p, _button, rect, width(), progress);
}

void AttachToButton(not_null<Ui::SettingsButton*> button) {
	if (IsChildSplitToggle(button) || button->property(kRowDecoratedProp).toBool()) {
		return;
	}
	button->setProperty(kRowDecoratedProp, true);
	if (!button->property(kCustomLayoutProp).toBool()
		&& button->st().height == st::settingsButton.height) {
		button->setPaddingOverride(SettingsRowPadding(button, button->st()));
	}
	Ui::CreateChild<RowOverlay>(button.get());
}

// The card surface of a row that is not a SettingsButton, by its neighbors.
// Labels give their layouts side margins, the card must not move with them.
[[nodiscard]] QPainterPath CustomRowPath(not_null<const QWidget*> row) {
	const auto widget = dynamic_cast<const Ui::RpWidget*>(row.get());
	const auto full = widget
		? row->rect().marginsRemoved(widget->getMargins())
		: row->rect();
	const auto marginX = st::mzMaterialCardMargin.left();
	const auto halfGap = float64(st::mzMaterialRowGap) / 2.;
	const auto edges = ComputeGroupEdges(row);
	const auto rect = QRectF(full).marginsRemoved({
		float64(marginX),
		edges.top ? 0. : halfGap,
		float64(marginX),
		edges.bottom ? 0. : halfGap,
	});
	if (rect.width() <= 4. || rect.height() <= 0.) {
		return QPainterPath();
	}
	const auto outerR = float64(st::mzMaterialCardRadius);
	const auto innerR = float64(st::mzMaterialInnerCornerRadius);
	return CardRowPath(
		rect,
		std::min(edges.top ? outerR : innerR, rect.height() / 2.),
		std::min(edges.bottom ? outerR : innerR, rect.height() / 2.));
}

// Paints a Material 3 card surface behind a custom non-SettingsButton card
// row (e.g. the interface scale slider row), matching 14px side margins,
// 2px neighbor gaps and 18px/4px outer/inner corner radii.
class CardRowBackdrop final : public Ui::RpWidget {
public:
	explicit CardRowBackdrop(not_null<Ui::RpWidget*> row);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	const not_null<Ui::RpWidget*> _row;

};

CardRowBackdrop::CardRowBackdrop(not_null<Ui::RpWidget*> row)
: RpWidget(row.get())
, _row(row) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	setGeometry(_row->rect());
	_row->installEventFilter(this);
	style::PaletteChanged(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
	show();
	lower();
}

bool CardRowBackdrop::eventFilter(QObject *o, QEvent *e) {
	if (o == _row.get()) {
		if (e->type() == QEvent::Resize) {
			setGeometry(_row->rect());
		} else if (e->type() == QEvent::ChildAdded) {
			InvokeQueued(this, [=] { lower(); });
		}
	}
	return false;
}

void CardRowBackdrop::paintEvent(QPaintEvent *e) {
	const auto path = CustomRowPath(_row);
	if (path.isEmpty()) {
		return;
	}
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(Color(Colors().surface));
	p.drawPath(path);
}

// Transparent overlay on top of Ui::ContinuousSlider inside Settings:
// replaces Telegram's thin slider with a Material 3 thick-track slider with
// vertical pill handle, gap and stop dot (RTL-aware).
class SliderOverlay final : public Ui::RpWidget {
public:
	explicit SliderOverlay(not_null<Ui::ContinuousSlider*> slider);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	const not_null<Ui::ContinuousSlider*> _slider;

};

SliderOverlay::SliderOverlay(not_null<Ui::ContinuousSlider*> slider)
: RpWidget(slider.get())
, _slider(slider) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	setGeometry(_slider->rect());
	_slider->installEventFilter(this);
	style::PaletteChanged(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
	show();
	raise();
}

bool SliderOverlay::eventFilter(QObject *o, QEvent *e) {
	if (o == _slider.get()) {
		switch (e->type()) {
		case QEvent::Resize:
			setGeometry(_slider->rect());
			break;
		case QEvent::MouseMove:
		case QEvent::MouseButtonPress:
		case QEvent::MouseButtonRelease:
		case QEvent::Wheel:
		case QEvent::EnabledChange:
			update();
			break;
		default:
			break;
		}
	}
	return false;
}

void SliderOverlay::paintEvent(QPaintEvent *e) {
	const auto w = width();
	const auto h = height();
	if (w <= 16 || h <= 6) {
		return;
	}
	const auto &colors = Colors();
	const auto val = std::clamp(_slider->value(), 0., 1.);
	const auto disabled = !_slider->isEnabled();

	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	// Cover stock thin slider cleanly with the surrounding surface tone.
	const auto bg = HasCardAncestor(_slider)
		? Color(colors.surface)
		: Color(colors.surfaceLow);
	p.fillRect(rect(), bg);

	const auto prevOpacity = p.opacity();
	if (disabled) {
		p.setOpacity(prevOpacity * 0.45);
	}

	const auto trackH = float64(st::mzMaterialSliderTrackHeight);
	const auto trackR = trackH / 2.;
	const auto handleW = float64(st::mzMaterialSliderHandleWidth);
	const auto handleH = std::min(float64(h - 2), float64(st::mzMaterialSliderHandleHeight));
	const auto gap = float64(st::mzMaterialSliderGap);
	const auto cy = float64(h) / 2.;

	const auto left = handleW / 2. + 1.;
	const auto right = float64(w) - handleW / 2. - 1.;
	const auto handleX = left + (right - left) * val;

	// Active track (left of handle minus gap).
	const auto activeEnd = handleX - handleW / 2. - gap;
	if (activeEnd > left + trackR) {
		const auto activeRect = style::rtlrect(
			QRectF(left, cy - trackR, activeEnd - left, trackH),
			w);
		p.setPen(Qt::NoPen);
		p.setBrush(Color(colors.primary));
		p.drawRoundedRect(activeRect, trackR, trackR);
	}

	// Inactive track (right of handle plus gap).
	const auto inactiveStart = handleX + handleW / 2. + gap;
	if (right > inactiveStart + trackR) {
		const auto inactiveRect = style::rtlrect(
			QRectF(inactiveStart, cy - trackR, right - inactiveStart, trackH),
			w);
		p.setPen(Qt::NoPen);
		p.setBrush(Color(colors.surfaceHighest));
		p.drawRoundedRect(inactiveRect, trackR, trackR);

		// Small M3 end stop dot inside the inactive track.
		const auto dot = float64(st::mzMaterialSliderStopDot);
		const auto dotRect = style::rtlrect(
			QRectF(right - trackR - dot / 2., cy - dot / 2., dot, dot),
			w);
		p.setBrush(Color(colors.primary));
		p.drawEllipse(dotRect);
	}

	// Vertical M3 handle pill.
	const auto handleRect = style::rtlrect(
		QRectF(handleX - handleW / 2., cy - handleH / 2., handleW, handleH),
		w);
	p.setPen(Qt::NoPen);
	p.setBrush(Color(colors.primary));
	p.drawRoundedRect(handleRect, handleW / 2., handleW / 2.);

	if (disabled) {
		p.setOpacity(prevOpacity);
	}
}

void AttachToSlider(not_null<Ui::ContinuousSlider*> slider) {
	if (slider->property(kRowDecoratedProp).toBool()) {
		return;
	}
	slider->setProperty(kRowDecoratedProp, true);
	Ui::CreateChild<SliderOverlay>(slider.get());
}

// Replaces stock gray Divider strips (e.g. on Info::Profile) with clean
// surfaceLow spacing so cards are separated by tone without horizontal bars.
class DividerMaskOverlay final : public Ui::RpWidget {
public:
	explicit DividerMaskOverlay(not_null<QWidget*> target);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	const not_null<QWidget*> _target;

};

DividerMaskOverlay::DividerMaskOverlay(not_null<QWidget*> target)
: RpWidget(target.get())
, _target(target) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	setGeometry(_target->rect());
	_target->installEventFilter(this);
	style::PaletteChanged(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
	show();
	raise();
}

bool DividerMaskOverlay::eventFilter(QObject *o, QEvent *e) {
	if (o == _target.get() && e->type() == QEvent::Resize) {
		setGeometry(_target->rect());
	}
	return false;
}

void DividerMaskOverlay::paintEvent(QPaintEvent *e) {
	QPainter(this).fillRect(e->rect(), Color(Colors().surfaceLow));
}

[[nodiscard]] bool IsPlainProfileDivider(not_null<QWidget*> widget) {
	// Not our own masks: each would get one more mask inside, endlessly.
	const auto name = QByteArray(typeid(*widget).name());
	if (dynamic_cast<DividerMaskOverlay*>(widget.get())
		|| (!name.contains("::Divider")
			&& !dynamic_cast<Ui::BoxContentDivider*>(widget.get()))) {
		return false;
	}
	for (const auto child : widget->children()) {
		if (dynamic_cast<Ui::FlatLabel*>(child)) {
			return false;
		}
	}
	return true;
}

// Watches a Settings page widget tree and decorates existing and newly added
// SettingsButtons, plus paints the tonal surfaceLow backdrop on the container.
class SettingsTreeWatcher final : public QObject {
public:
	SettingsTreeWatcher(not_null<QWidget*> root, PageKind kind);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;

private:
	void scan(not_null<QWidget*> widget);
	void scheduleLayout();

	std::unique_ptr<PageLayout> _layout;
	bool _layoutScheduled = false;

};

SettingsTreeWatcher::SettingsTreeWatcher(
	not_null<QWidget*> root,
	PageKind kind)
: QObject(root.get())
, _layout((kind == PageKind::Settings)
	? std::make_unique<PageLayout>(root.get())
	: nullptr) {
	scan(root);
	if (_layout) {
		_layout->apply();
	}
}

void SettingsTreeWatcher::scheduleLayout() {
	if (!_layout || _layoutScheduled) {
		return;
	}
	_layoutScheduled = true;
	InvokeQueued(this, [=] {
		_layout->apply();
		_layoutScheduled = false;
	});
}

void SettingsTreeWatcher::scan(not_null<QWidget*> widget) {
	if (!widget->property(kContainerWatchedProp).toBool()) {
		widget->setProperty(kContainerWatchedProp, true);
		widget->installEventFilter(this);
	}
	if (const auto button = dynamic_cast<Ui::SettingsButton*>(widget.get())) {
		AttachToButton(button);
		return;
	}
	if (const auto slider = dynamic_cast<Ui::ContinuousSlider*>(widget.get())) {
		AttachToSlider(slider);
		return;
	}
	if (IsPlainProfileDivider(widget)
		&& !widget->property(kRowDecoratedProp).toBool()) {
		widget->setProperty(kRowDecoratedProp, true);
		Ui::CreateChild<DividerMaskOverlay>(widget.get());
		return;
	}
	for (const auto child : widget->children()) {
		if (const auto childWidget = qobject_cast<QWidget*>(child)) {
			scan(childWidget);
		}
	}
}

bool SettingsTreeWatcher::eventFilter(QObject *o, QEvent *e) {
	const auto type = e->type();
	if (type == QEvent::ChildAdded
		|| type == QEvent::ChildRemoved
		|| type == QEvent::Resize
		|| type == QEvent::ShowToParent
		|| type == QEvent::HideToParent) {
		scheduleLayout();
	}
	if (type == QEvent::ChildAdded) {
		const auto ce = static_cast<QChildEvent*>(e);
		if (const auto childWidget = qobject_cast<QWidget*>(ce->child())) {
			const auto weak = QPointer<QWidget>(childWidget);
			InvokeQueued(this, [=] {
				if (const auto strong = weak.data()) {
					scan(strong);
					if (const auto parent = strong->parentWidget()) {
						parent->update();
					}
				}
			});
		}
	} else if (type == QEvent::Show || type == QEvent::Hide) {
		if (const auto w = qobject_cast<QWidget*>(o)) {
			if (const auto parent = w->parentWidget()) {
				const auto weakParent = QPointer<QWidget>(parent);
				InvokeQueued(this, [=] {
					if (const auto p = weakParent.data()) {
						for (const auto child : p->findChildren<QWidget*>()) {
							if (dynamic_cast<RowOverlay*>(child)
								|| dynamic_cast<CardRowBackdrop*>(child)) {
								child->update();
							}
						}
					}
				});
			}
		}
	}
	return false;
}

class SearchPillBackdrop final : public Ui::RpWidget {
public:
	SearchPillBackdrop(
		not_null<Ui::RpWidget*> wrap,
		not_null<Ui::InputField*> field);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	const not_null<Ui::RpWidget*> _wrap;
	const not_null<Ui::InputField*> _field;

};

SearchPillBackdrop::SearchPillBackdrop(
	not_null<Ui::RpWidget*> wrap,
	not_null<Ui::InputField*> field)
: RpWidget(wrap.get())
, _wrap(wrap)
, _field(field) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	setGeometry(_wrap->rect());
	_wrap->installEventFilter(this);
	_field->installEventFilter(this);
	style::PaletteChanged(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
	show();
	lower();
}

bool SearchPillBackdrop::eventFilter(QObject *o, QEvent *e) {
	if (o == _wrap.get() && e->type() == QEvent::Resize) {
		setGeometry(_wrap->rect());
	} else if (o == _field.get()
		&& (e->type() == QEvent::FocusIn
			|| e->type() == QEvent::FocusOut
			|| e->type() == QEvent::Show
			|| e->type() == QEvent::Hide)) {
		update();
	}
	return false;
}

void SearchPillBackdrop::paintEvent(QPaintEvent *e) {
	if (!_field->isVisible()) {
		return;
	}
	const auto &colors = Colors();
	const auto pillHeight = std::min(height() - 4, st::mzMaterialSearchHeight);
	if (pillHeight <= 0) {
		return;
	}
	const auto top = (height() - pillHeight) / 2;
	const auto left = std::max(0, st::mzMaterialSearchMargin.left() / 2);
	const auto pillRect = QRectF(
		float64(left),
		float64(top),
		float64(std::max(0, width() - left * 2)),
		float64(pillHeight));
	const auto radius = std::min(
		float64(st::mzMaterialSearchRadius),
		pillRect.height() / 2.);

	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(Color(colors.surfaceContainer));
	p.drawRoundedRect(pillRect, radius, radius);

	if (_field->hasFocus()) {
		const auto bw = float64(st::mzMaterialFocusWidth);
		const auto half = bw / 2.;
		p.setPen(QPen(Color(colors.primary), bw));
		p.setBrush(Qt::NoBrush);
		p.drawRoundedRect(
			pillRect.marginsRemoved({ half, half, half, half }),
			std::max(0., radius - half),
			std::max(0., radius - half));
	}
}

} // namespace

QPainterPath CardRowPath(
		const QRectF &cardRect,
		float64 rTop,
		float64 rBot) {
	auto path = QPainterPath();
	if (rTop <= 0. && rBot <= 0.) {
		path.addRect(cardRect);
		return path;
	}
	path.moveTo(cardRect.left() + rTop, cardRect.top());
	path.lineTo(cardRect.right() - rTop, cardRect.top());
	if (rTop > 0.) {
		path.quadTo(
			cardRect.topRight(),
			QPointF(cardRect.right(), cardRect.top() + rTop));
	}
	path.lineTo(cardRect.right(), cardRect.bottom() - rBot);
	if (rBot > 0.) {
		path.quadTo(
			cardRect.bottomRight(),
			QPointF(cardRect.right() - rBot, cardRect.bottom()));
	}
	path.lineTo(cardRect.left() + rBot, cardRect.bottom());
	if (rBot > 0.) {
		path.quadTo(
			cardRect.bottomLeft(),
			QPointF(cardRect.left(), cardRect.bottom() - rBot));
	}
	path.lineTo(cardRect.left(), cardRect.top() + rTop);
	if (rTop > 0.) {
		path.quadTo(
			cardRect.topLeft(),
			QPointF(cardRect.left() + rTop, cardRect.top()));
	}
	path.closeSubpath();
	return path;
}

void PaintMaterialSwitch(
		QPainter &p,
		const QRect &rect,
		int outerWidth,
		float64 progress,
		bool disabled) {
	const auto &colors = Colors();
	const auto t = std::clamp(progress, 0., 1.);

	const auto sw = float64(st::mzMaterialSwitchWidth);
	const auto sh = float64(st::mzMaterialSwitchHeight);
	const auto cx = rect.left() + rect.width() / 2.;
	const auto cy = rect.top() + rect.height() / 2.;
	const auto trackLeft = cx - sw / 2.;
	const auto trackTop = cy - sh / 2.;
	const auto rtlTrack = style::rtlrect(
		QRectF(trackLeft, trackTop, sw, sh),
		outerWidth);

	auto hq = PainterHighQualityEnabler(p);
	const auto prevOpacity = p.opacity();
	if (disabled) {
		p.setOpacity(prevOpacity * 0.45);
	}

	const auto offTrack = Color(colors.switchOffTrack);
	const auto onTrack = Color(colors.primary);
	const auto trackFill = LerpColor(offTrack, onTrack, t);
	const auto outlineCol = LerpColor(
		Color(colors.switchOffOutline),
		onTrack,
		t);
	const auto trackRadius = sh / 2.;

	// Track fill.
	p.setPen(Qt::NoPen);
	p.setBrush(trackFill);
	p.drawRoundedRect(rtlTrack, trackRadius, trackRadius);

	// Track outline (fades seamlessly into active fill).
	const auto outlineW = float64(st::mzMaterialSwitchOutline);
	const auto half = outlineW / 2.;
	p.setPen(QPen(outlineCol, outlineW));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(
		rtlTrack.marginsRemoved({ half, half, half, half }),
		std::max(0., trackRadius - half),
		std::max(0., trackRadius - half));

	// Thumb geometry (grows from thumbOff to thumbOn as it travels).
	const auto thumbOff = float64(st::mzMaterialSwitchThumbOff);
	const auto thumbOn = float64(st::mzMaterialSwitchThumbOn);
	const auto thumbDia = thumbOff + (thumbOn - thumbOff) * t;
	const auto thumbRad = thumbDia / 2.;
	const auto travelLeft = trackLeft + sh / 2.;
	const auto travelRight = trackLeft + sw - sh / 2.;
	const auto thumbCenterX = travelLeft + (travelRight - travelLeft) * t;
	const auto thumbLogical = QRectF(
		thumbCenterX - thumbRad,
		cy - thumbRad,
		thumbDia,
		thumbDia);
	const auto rtlThumb = style::rtlrect(thumbLogical, outerWidth);

	const auto thumbCol = LerpColor(
		Color(colors.switchOffThumb),
		Color(colors.onPrimary),
		t);
	p.setPen(Qt::NoPen);
	p.setBrush(thumbCol);
	p.drawEllipse(rtlThumb);

	if (disabled) {
		p.setOpacity(prevOpacity);
	}
}

bool IsInSettingsPage(const QWidget *widget) {
	if (!Enabled() || !widget) {
		return false;
	}
	for (auto p = widget; p != nullptr; p = p->parentWidget()) {
		if (p->property("mzMaterialSurfaceLow").toBool()) {
			return true;
		}
	}
	return false;
}

style::margins SettingsRowPadding(
		not_null<const Ui::SettingsButton*> button,
		const style::SettingsButton &st) {
	if (!IsInSettingsPage(button)) {
		return st.padding;
	}
	const auto hasCircle = button->property(kCircleLeftProp).toBool();
	const auto hasIcon = (st.padding.left() >= st::settingsButton.padding.left());
	const auto left = hasCircle
		? st::mzMaterialCircleRowTextLeft
		: hasIcon
		? st::mzMaterialRowLeftWithIcon
		: st::mzMaterialRowLeftNoIcon;
	const auto extraRight = button->property(kInfoExtraRightProp).toInt();
	const auto right = std::max(st.padding.right(), st::mzMaterialRowRightPadding)
		+ extraRight;
	const auto topProp = button->property(kPadTopProp);
	const auto botProp = button->property(kPadBottomProp);
	const auto top = topProp.isValid()
		? topProp.toInt()
		: st::mzMaterialRowSinglePaddingV;
	const auto bottom = botProp.isValid()
		? botProp.toInt()
		: st::mzMaterialRowSinglePaddingV;
	return style::margins(left, top, right, bottom);
}

void StyleMainSettingsRow(
		Ui::SettingsButton *button,
		not_null<const style::icon*> icon,
		Argb colorTop,
		Argb colorBottom,
		rpl::producer<QString> subtitle) {
	if (!Enabled() || !button) {
		return;
	}
	button->setProperty(kCircleLeftProp, true);

	// Hide Telegram's stock monochrome icon child if AddButtonIcon created one.
	for (const auto child : button->children()) {
		if (const auto w = qobject_cast<Ui::RpWidget*>(child)) {
			if (!dynamic_cast<Ui::AbstractButton*>(w)
				&& !dynamic_cast<Ui::FlatLabel*>(w)
				&& !dynamic_cast<RowOverlay*>(w)
				&& !w->property(kTonalCircleIconProp).toBool()
				&& w->testAttribute(Qt::WA_TransparentForMouseEvents)) {
				w->hide();
			}
		}
	}

	const auto tonal = DeriveTonalIcon(colorTop, colorBottom);
	const auto circle = Ui::CreateChild<Ui::RpWidget>(button);
	circle->setProperty(kTonalCircleIconProp, true);
	circle->setAttribute(Qt::WA_TransparentForMouseEvents);
	const auto side = st::mzMaterialCircleIconSize;
	circle->resize(side, side);
	circle->paintRequest(
	) | rpl::on_next([=] {
		auto p = QPainter(circle);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(Color(tonal.background));
		p.drawEllipse(QRectF(circle->rect()));
		icon->paintInCenter(p, circle->rect(), Color(tonal.foreground));
	}, circle->lifetime());
	button->sizeValue(
	) | rpl::on_next([=](QSize size) {
		circle->moveToLeft(
			st::mzMaterialCircleIconLeft,
			(size.height() - side) / 2,
			size.width());
	}, circle->lifetime());
	circle->show();

	const auto textLeft = st::mzMaterialCircleRowTextLeft;
	const auto rightPad = std::max(
		button->st().padding.right(),
		st::mzMaterialRowRightPadding);
	if (subtitle) {
		button->setProperty(kCustomLayoutProp, true);
		button->setPaddingOverride(style::margins(
			textLeft,
			st::mzMaterialTwoLineTop,
			rightPad,
			st::mzMaterialTwoLineBottom));
		const auto sub = Ui::CreateChild<Ui::FlatLabel>(
			button,
			st::mzMaterialRowSubtitle);
		sub->setAttribute(Qt::WA_TransparentForMouseEvents);
		sub->show();
		const auto subTop = st::mzMaterialTwoLineTop
			+ button->st().height
			+ st::mzMaterialTwoLineSubGap;
		rpl::combine(
			button->sizeValue(),
			std::move(subtitle)
		) | rpl::on_next([=](QSize size, const QString &text) {
			const auto available = std::max(
				size.width() - textLeft - rightPad,
				0);
			const auto &font = sub->st().style.font;
			sub->setText(font->elided(text, available));
			sub->moveToLeft(textLeft, subTop, size.width());
		}, sub->lifetime());
	} else {
		const auto v = st::mzMaterialRowSinglePaddingV;
		button->setPaddingOverride(style::margins(textLeft, v, rightPad, v));
	}
}

void StyleRowWithSubtitle(
		Ui::SettingsButton *button,
		rpl::producer<QString> subtitle) {
	if (!Enabled() || !button || !subtitle) {
		return;
	}
	const auto hasIcon = (button->st().padding.left()
		>= st::settingsButton.padding.left());
	const auto textLeft = hasIcon
		? st::mzMaterialRowLeftWithIcon
		: st::mzMaterialRowLeftNoIcon;
	const auto rightPad = std::max(
		button->st().padding.right(),
		st::mzMaterialRowRightPadding);
	button->setProperty(kCustomLayoutProp, true);
	button->setPaddingOverride(style::margins(
		textLeft,
		st::mzMaterialTwoLineTop,
		rightPad,
		st::mzMaterialTwoLineBottom));
	const auto sub = Ui::CreateChild<Ui::FlatLabel>(
		button,
		st::mzMaterialRowSubtitle);
	sub->setAttribute(Qt::WA_TransparentForMouseEvents);
	sub->show();
	const auto subTop = st::mzMaterialTwoLineTop
		+ button->st().height
		+ st::mzMaterialTwoLineSubGap;
	rpl::combine(
		button->sizeValue(),
		std::move(subtitle)
	) | rpl::on_next([=](QSize size, const QString &text) {
		const auto available = std::max(
			size.width() - textLeft - rightPad,
			0);
		const auto &font = sub->st().style.font;
		sub->setText(font->elided(text, available));
		sub->moveToLeft(textLeft, subTop, size.width());
	}, sub->lifetime());
}

object_ptr<Ui::RpWidget> CreateAboutHeader(
		not_null<QWidget*> parent,
		rpl::producer<QString> title,
		QString version,
		Fn<void()> onLogoClick) {
	auto result = object_ptr<Ui::RpWidget>(parent);
	const auto raw = result.data();
	raw->setProperty("mzMaterialHeader", true);

	const auto logoSide = st::mzMaterialAboutLogoSize;
	const auto logo = Ui::CreateChild<Ui::AbstractButton>(raw);
	logo->resize(logoSide, logoSide);
	logo->setPointerCursor(onLogoClick != nullptr);
	logo->paintRequest(
	) | rpl::on_next([=] {
		auto p = QPainter(logo);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(Color(kIconMZGramBlue));
		p.drawEllipse(QRectF(logo->rect()));
		st::mzMaterialAboutLogoGlyph.paintInCenter(
			p,
			logo->rect(),
			QColor(0xFF, 0xFF, 0xFF));
	}, logo->lifetime());
	if (onLogoClick) {
		logo->setClickedCallback(std::move(onLogoClick));
	}
	logo->show();

	const auto titleLabel = Ui::CreateChild<Ui::FlatLabel>(
		raw,
		std::move(title),
		st::mzMaterialAboutTitle);
	titleLabel->show();

	const auto versionLabel = Ui::CreateChild<Ui::FlatLabel>(
		raw,
		rpl::single(std::move(version)),
		st::mzMaterialAboutVersion);
	versionLabel->show();

	const auto titleTop = st::mzMaterialAboutTop
		+ logoSide
		+ st::mzMaterialAboutTitleTop;
	const auto versionTop = titleTop
		+ st::mzMaterialAboutTitle.style.font->height
		+ st::mzMaterialAboutVersionTop;
	const auto totalHeight = versionTop
		+ st::mzMaterialAboutVersion.style.font->height
		+ st::mzMaterialAboutBottom;
	raw->resize(raw->width(), totalHeight);

	raw->widthValue(
	) | rpl::on_next([=](int w) {
		const auto side = st::mzMaterialRowRightPadding;
		const auto maxW = std::max(0, w - side * 2);
		logo->moveToLeft((w - logoSide) / 2, st::mzMaterialAboutTop, w);
		titleLabel->resizeToNaturalWidth(maxW);
		titleLabel->moveToLeft((w - titleLabel->width()) / 2, titleTop, w);
		versionLabel->resizeToNaturalWidth(maxW);
		versionLabel->moveToLeft((w - versionLabel->width()) / 2, versionTop, w);
	}, raw->lifetime());

	return result;
}

namespace {

[[nodiscard]] not_null<Ui::AbstractButton*> CreateInfoButton(
		not_null<QWidget*> parent,
		not_null<Window::SessionController*> controller,
		rpl::producer<QString> title,
		Fn<QString()> fallbackTitle,
		rpl::producer<QString> fullInfoText,
		int hitHeight) {
	const auto infoIcon = st::mzMaterialInfoIconSize;
	const auto infoHit = st::mzMaterialInfoHitSize;
	const auto infoBtn = Ui::CreateChild<Ui::AbstractButton>(parent.get());
	infoBtn->resize(infoHit, hitHeight);
	infoBtn->setPointerCursor(true);
	infoBtn->setAccessibleName(u"Info"_q);

	const auto infoTextState = infoBtn->lifetime().make_state<QString>();
	const auto titleState = infoBtn->lifetime().make_state<QString>();
	if (title) {
		std::move(title) | rpl::on_next([=](QString value) {
			*titleState = std::move(value);
		}, infoBtn->lifetime());
	}
	std::move(fullInfoText) | rpl::on_next([=](QString value) {
		*infoTextState = std::move(value);
	}, infoBtn->lifetime());

	Ui::InstallTooltip(infoBtn, [=] {
		return infoTextState->left(160);
	});
	infoBtn->paintRequest(
	) | rpl::on_next([=] {
		const auto &colors = Colors();
		const auto col = infoBtn->isOver()
			? Color(colors.primary)
			: Color(colors.onSurfaceVariant);
		auto p = QPainter(infoBtn);
		auto hq = PainterHighQualityEnabler(p);
		const auto cx = infoBtn->width() / 2.;
		const auto cy = infoBtn->height() / 2.;
		const auto r = float64(infoIcon) / 2. - 0.8;
		auto stroke = QPen(col, std::max(1.2, style::ConvertScale(1.4)));
		stroke.setCapStyle(Qt::RoundCap);
		p.setPen(stroke);
		p.setBrush(Qt::NoBrush);
		p.drawEllipse(QPointF(cx, cy), r, r);

		// Dot and stem of "i" (matching Android InfoSpan proportions).
		p.setPen(Qt::NoPen);
		p.setBrush(col);
		const auto dotR = std::max(1.0, r * 0.145);
		p.drawEllipse(QPointF(cx, cy - r * 0.43), dotR, dotR);

		auto stem = QPen(col, std::max(1.4, style::ConvertScale(1.6)));
		stem.setCapStyle(Qt::RoundCap);
		p.setPen(stem);
		p.drawLine(
			QPointF(cx, cy - r * 0.10),
			QPointF(cx, cy + r * 0.48));
	}, infoBtn->lifetime());
	infoBtn->setClickedCallback([=] {
		const auto heading = !titleState->isEmpty()
			? *titleState
			: (fallbackTitle ? fallbackTitle() : QString());
		const auto body = *infoTextState;
		controller->show(Box([=](not_null<Ui::GenericBox*> box) {
			box->setTitle(rpl::single(heading));
			box->addRow(object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(body),
				st::boxLabel));
			box->addButton(MZGram::Tr("button_close"), [=] {
				box->closeBox();
			});
		}));
	});
	infoBtn->show();
	return infoBtn;
}

} // namespace

void DecorateTopicRow(
		Ui::SettingsButton *button,
		not_null<Window::SessionController*> controller,
		rpl::producer<QString> title,
		rpl::producer<QString> shortSubtitle,
		rpl::producer<QString> fullInfoText) {
	if (!Enabled() || !button) {
		return;
	}
	const auto hasToggle = bool(button->toggledValue());
	const auto hasInfo = bool(fullInfoText);
	const auto hasSub = bool(shortSubtitle);
	if (!hasInfo && !hasSub) {
		return;
	}

	const auto hasIcon = (button->st().padding.left()
		>= st::settingsButton.padding.left());
	const auto textLeft = hasIcon
		? st::mzMaterialRowLeftWithIcon
		: st::mzMaterialRowLeftNoIcon;
	const auto rightEdge = st::mzMaterialRowRightPadding;
	const auto switchReserve = hasToggle
		? (rightEdge + st::mzMaterialSwitchWidth + st::mzMaterialCardInnerPadding)
		: rightEdge;
	const auto infoIcon = st::mzMaterialInfoIconSize;
	const auto infoHit = st::mzMaterialInfoHitSize;
	const auto infoGap = st::mzMaterialInfoGap;

	// Detect an existing right-side value label (from CreateRightLabel).
	const auto findRightLabel = [button]() -> Ui::FlatLabel* {
		for (const auto child : button->children()) {
			if (const auto lbl = dynamic_cast<Ui::FlatLabel*>(child)) {
				if (!lbl->property("mzMaterialSub").toBool()) {
					return lbl;
				}
			}
		}
		return nullptr;
	};

	if (hasSub) {
		button->setProperty(kCustomLayoutProp, true);
	}

	Ui::FlatLabel *sub = nullptr;
	if (hasSub) {
		sub = Ui::CreateChild<Ui::FlatLabel>(
			button,
			st::mzMaterialRowSubtitle);
		sub->setProperty("mzMaterialSub", true);
		sub->setAttribute(Qt::WA_TransparentForMouseEvents);
		sub->show();
	}

	Ui::AbstractButton *infoBtn = nullptr;
	if (hasInfo) {
		infoBtn = CreateInfoButton(
			button,
			controller,
			std::move(title),
			[button] { return button->accessibilityName(); },
			std::move(fullInfoText),
			infoHit);
	}

	const auto lastPad = button->lifetime().make_state<style::margins>();
	const auto relayout = [=](QSize size) {
		if (size.width() <= 0) {
			return;
		}
		const auto rightLbl = findRightLabel();
		const auto rightLblW = (rightLbl && rightLbl->isVisible() && rightLbl->width() > 0)
			? (rightLbl->width() + st::mzMaterialCardInnerPadding)
			: 0;
		const auto rightTaken = hasToggle
			? switchReserve
			: (rightEdge + rightLblW);
		const auto infoReserve = hasInfo ? (infoGap + infoIcon + infoGap) : 0;

		const auto stockToggleW = hasToggle
			? (button->st().toggleSkip
				+ 2 * button->st().toggle.border
				+ button->st().toggle.diameter
				+ button->st().toggle.width)
			: 0;
		const auto padRight = std::max(
			rightEdge,
			rightTaken + infoReserve - stockToggleW);

		const auto maxTitleW = std::max(
			1,
			size.width() - textLeft - rightTaken - infoReserve);
		const auto wrappedTitle = (button->fullTextWidth() > maxTitleW);

		auto topPad = wrappedTitle
			? st::mzMaterialMultiLinePaddingV
			: st::mzMaterialRowSinglePaddingV;
		auto botPad = wrappedTitle
			? st::mzMaterialMultiLinePaddingV
			: st::mzMaterialRowSinglePaddingV;
		if (sub) {
			const auto subAvail = std::max(
				1,
				size.width() - textLeft - rightTaken);
			sub->resizeToWidth(subAvail);
			const auto subH = sub->height();
			const auto oneLineSub = (subH <= st::mzMaterialRowSubtitle.style.font->height + 4);
			const auto standardTwoLine = oneLineSub && !wrappedTitle;
			topPad = standardTwoLine
				? st::mzMaterialTwoLineTop
				: st::mzMaterialMultiLinePaddingV;
			botPad = standardTwoLine
				? st::mzMaterialTwoLineBottom
				: (st::mzMaterialTwoLineSubGap
					+ subH
					+ st::mzMaterialMultiLinePaddingV);
		}

		if (hasSub || wrappedTitle) {
			button->setProperty(kPadTopProp, topPad);
			button->setProperty(kPadBottomProp, botPad);
		}
		if (hasInfo) {
			button->setProperty(kInfoExtraRightProp, infoReserve);
		}

		const auto desired = style::margins(textLeft, topPad, padRight, botPad);
		if (*lastPad != desired) {
			*lastPad = desired;
			button->setPaddingOverride(desired);
		}

		const auto rowH = button->height();
		const auto actualTitleH = std::max(
			button->st().height,
			rowH - topPad - botPad);
		if (sub) {
			const auto subTop = topPad
				+ actualTitleH
				+ st::mzMaterialTwoLineSubGap;
			sub->moveToLeft(textLeft, subTop, size.width());
		}
		if (rightLbl && rightLbl->isVisible()) {
			rightLbl->moveToRight(
				rightEdge,
				(rowH - rightLbl->height()) / 2,
				size.width());
		}

		if (infoBtn) {
			// Right after the text of the first line, a long title included.
			const auto shownTitleW = [&] {
				if (wrappedTitle) {
					const auto lines = Ui::Text::String(
						button->st().style,
						button->accessibilityName(),
						kDefaultTextOptions,
						1
					).countLineWidths(maxTitleW);
					if (!lines.empty()) {
						return std::min(lines.front(), maxTitleW);
					}
				}
				return std::min(button->fullTextWidth(), maxTitleW);
			}();
			const auto iconLeft = textLeft + shownTitleW + infoGap;
			const auto hitPadX = (infoHit - infoIcon) / 2;
			const auto minX = textLeft;
			const auto maxX = std::max(minX, size.width() - rightTaken - infoHit);
			const auto hitLeft = std::clamp(iconLeft - hitPadX, minX, maxX);
			const auto titleMidY = topPad + button->st().height / 2;
			const auto maxY = std::max(0, rowH - infoHit);
			const auto hitTop = std::clamp(titleMidY - infoHit / 2, 0, maxY);
			infoBtn->moveToLeft(hitLeft, hitTop, size.width());
		}
	};

	if (const auto rightLbl = findRightLabel()) {
		rightLbl->widthValue(
		) | rpl::on_next([=] {
			relayout(button->size());
		}, rightLbl->lifetime());
	}
	if (sub) {
		rpl::combine(
			button->sizeValue(),
			std::move(shortSubtitle)
		) | rpl::on_next([=](QSize size, const QString &text) {
			sub->setText(text);
			relayout(size);
		}, sub->lifetime());
	} else {
		button->sizeValue(
		) | rpl::on_next([=](QSize size) {
			relayout(size);
		}, button->lifetime());
	}
}

void DecorateSubsectionTitle(
		Ui::VerticalLayout *container,
		not_null<Window::SessionController*> controller,
		rpl::producer<QString> title,
		rpl::producer<QString> fullInfoText) {
	if (!Enabled() || !container || !bool(fullInfoText) || container->count() <= 0) {
		return;
	}
	// The title is followed by an empty spacer, see Ui::AddSubsectionTitle.
	const auto titleLabel = (container->count() < 2)
		? nullptr
		: dynamic_cast<Ui::FlatLabel*>(
			container->widgetAt(container->count() - 2).get());
	if (!titleLabel) {
		return;
	}
	const auto infoIcon = st::mzMaterialInfoIconSize;
	const auto infoHit = st::mzMaterialInfoHitSize;
	const auto infoGap = st::mzMaterialInfoGap;
	// Keep vertical hit height tight so the button never overlaps the card row below.
	const auto hitHeight = std::min(infoHit, titleLabel->height() + style::ConvertScale(6));
	const auto infoBtn = CreateInfoButton(
		container,
		controller,
		std::move(title),
		[titleLabel] { return titleLabel->accessibilityName(); },
		std::move(fullInfoText),
		std::max(infoIcon + style::ConvertScale(4), hitHeight));

	const auto place = [=] {
		const auto g = titleLabel->geometry();
		const auto cw = container->width();
		if (cw <= 0 || g.height() <= 0) {
			return;
		}
		const auto textW = std::min(g.width(), titleLabel->textMaxWidth());
		const auto maxIconLeft = std::max(
			g.left(),
			cw - st::mzMaterialRowRightPadding - infoIcon);
		const auto iconLeft = std::min(g.left() + textW + infoGap, maxIconLeft);
		const auto hitPadX = (infoHit - infoIcon) / 2;
		const auto hitLeft = std::clamp(
			iconLeft - hitPadX,
			g.left(),
			std::max(g.left(), cw - st::mzMaterialRowRightPadding - infoHit));
		const auto hitTop = std::max(0, g.top() + (g.height() - infoBtn->height()) / 2);
		infoBtn->moveToLeft(hitLeft, hitTop, cw);
		infoBtn->raise();
	};
	rpl::merge(
		titleLabel->geometryValue() | rpl::to_empty,
		container->widthValue() | rpl::to_empty
	) | rpl::on_next(place, infoBtn->lifetime());
	place();
}

int SettingsRowIconLeft(
		not_null<const Ui::AbstractButton*> button,
		int stockLeft) {
	if (!IsInSettingsPage(button)) {
		return stockLeft;
	}
	if (stockLeft == st::settingsButton.iconLeft) {
		return st::mzMaterialRowIconLeft;
	}
	return stockLeft;
}

int SettingsRowRightSkip(
		not_null<const Ui::AbstractButton*> button,
		int stockSkip) {
	if (!IsInSettingsPage(button)) {
		return stockSkip;
	}
	return st::mzMaterialRowRightPadding;
}

void MarkCardRow(not_null<Ui::RpWidget*> widget) {
	if (!Enabled()) {
		return;
	}
	if (widget->property(kCardRowProp).toBool()) {
		return;
	}
	widget->setProperty(kCardRowProp, true);
	Ui::CreateChild<CardRowBackdrop>(widget.get());
}

bool PaintCardRowBackground(
		QPainter &p,
		not_null<const QWidget*> row,
		bool over) {
	if (!Enabled()) {
		return false;
	}
	const auto path = CustomRowPath(row);
	if (path.isEmpty()) {
		return true;
	}
	const auto &colors = Colors();
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(Color(colors.surface));
	p.drawPath(path);
	if (over) {
		p.setBrush(Color(colors.hoverOverlay));
		p.drawPath(path);
	}
	return true;
}

void MaskCardRow(QPainter &p, not_null<const QWidget*> row) {
	if (!Enabled()) {
		return;
	}
	auto outer = QPainterPath();
	outer.addRect(QRectF(row->rect()));
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(Color(Colors().surfaceLow));
	p.drawPath(outer.subtracted(CustomRowPath(row)));
}

style::margins ContentPadding(const style::margins &stock) {
	if (!Enabled()) {
		return stock;
	}
	const auto side = st::mzMaterialRowRightPadding;
	return style::margins(
		side,
		stock.top(),
		std::max(stock.right(), side),
		stock.bottom());
}

style::margins ListCardMargins(const style::margins &stock) {
	if (!Enabled()) {
		return stock;
	}
	const auto side = st::mzMaterialCardMargin.left();
	return stock + style::margins(side, 0, side, 0);
}

void MakeListCard(not_null<Ui::RpWidget*> list) {
	if (!Enabled()) {
		return;
	}
	list->setProperty(kCardRowProp, true);
	Ui::CreateChild<ListCardMask>(list.get());
}

void MarkOwnCard(not_null<QWidget*> widget) {
	widget->setProperty(kOwnCardProp, true);
}

const style::InputField &PageInputStyle(
		not_null<QWidget*> parent,
		const style::InputField &stock) {
	if (!Enabled()) {
		return stock;
	}
	const auto result = Ui::AttachAsChild(parent, stock);
	result->textBg = st::transparent;
	return *result;
}

std::optional<QPoint> RowRadioPosition(
		not_null<const Ui::AbstractButton*> button,
		const QRect &check) {
	if (!IsInSettingsPage(button)) {
		return std::nullopt;
	}
	return QPoint(
		(button->width()
			- st::mzMaterialRowRightPadding
			- check.x()
			- check.width()),
		(button->height() - check.height()) / 2 - check.y());
}

void SetToggleLocked(not_null<Ui::SettingsButton*> button, bool locked) {
	button->setToggleLocked(locked);
	button->setProperty(kToggleLockedProp, locked);
	for (const auto child : button->children()) {
		if (const auto widget = qobject_cast<QWidget*>(child)) {
			widget->update();
		}
	}
}

void DecorateBoxToggle(not_null<Ui::SettingsButton*> button) {
	const auto &toggle = button->st().toggle;
	if (!Enabled()
		|| button->property(kRowDecoratedProp).toBool()
		|| !button->toggledValue()
		|| (toggle.toggledFg != st::windowBgActive)
		|| (toggle.untoggledFg != st::checkboxFg
			&& toggle.untoggledFg != st::menuIconFg)
		|| IsInSettingsPage(button)
		|| !IsInBox(button)) {
		return;
	}
	button->setProperty(kRowDecoratedProp, true);
	Ui::CreateChild<BoxToggleOverlay>(button.get());
}

std::optional<QColor> PageTone(const QWidget *host) {
	if (!Enabled() || !host) {
		return std::nullopt;
	}
	for (const auto child : host->children()) {
		const auto w = qobject_cast<const QWidget*>(child);
		if (w && w->property("mzMaterialSurfaceLow").toBool()) {
			return Color(Colors().surfaceLow);
		}
	}
	return std::nullopt;
}

void DecorateSettingsPage(
		not_null<Ui::RpWidget*> page,
		not_null<Ui::RpWidget*> inner,
		PageKind kind) {
	if (!Enabled()) {
		return;
	}
	page->setProperty("mzMaterialSurfaceLow", true);
	inner->setProperty("mzMaterialSurfaceLow", true);
	Ui::CreateChild<SettingsTreeWatcher>(inner.get(), kind);
}

void DecorateTopBarSearch(
		not_null<Ui::RpWidget*> wrap,
		not_null<Ui::InputField*> field) {
	if (!Enabled()) {
		return;
	}
	Ui::CreateChild<SearchPillBackdrop>(wrap.get(), field);
}

} // namespace MZGram::Material
