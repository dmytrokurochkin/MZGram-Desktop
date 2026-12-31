/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_material_settings.h"

#include "base/invoke_queued.h"
#include "base/weak_qptr.h"
#include "mzgram/mzgram_material.h"
#include "ui/effects/animations.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/style/style_core.h"
#include "ui/ui_utility.h"
#include "ui/widgets/box_content_divider.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"

#include "styles/palette.h"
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

namespace MZGram::Material {
namespace {

constexpr auto kRowDecoratedProp = "mzMaterialRowDecorated";
constexpr auto kContainerWatchedProp = "mzMaterialContainerWatched";
constexpr auto kCardRowProp = "mzMaterialCardRow";
constexpr auto kCustomLayoutProp = "mzMaterialCustomLayout";
constexpr auto kCircleLeftProp = "mzMaterialCircleLeft";
constexpr auto kTonalCircleIconProp = "mzMaterialTonalCircleIcon";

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
	for (const auto child : parent->children()) {
		const auto sibling = qobject_cast<const QWidget*>(child);
		if (!sibling || sibling == item || !sibling->isVisibleTo(parent)
			|| sibling->height() <= 0
			|| sibling->testAttribute(Qt::WA_TransparentForMouseEvents)) {
			continue;
		}
		const auto sibTop = sibling->y();
		const auto sibBottom = sibling->y() + sibling->height();
		if (std::abs(sibBottom - rowTop) <= kMaxGap
			&& EdgeHasCardRow(sibling, true)) {
			hasAbove = true;
		}
		if (std::abs(sibTop - rowBottom) <= kMaxGap
			&& EdgeHasCardRow(sibling, false)) {
			hasBelow = true;
		}
	}
	return { .top = !hasAbove, .bottom = !hasBelow };
}

[[nodiscard]] QPainterPath BuildCardRowPath(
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

[[nodiscard]] bool HasCardAncestor(const QWidget *w) {
	for (auto p = w; p != nullptr; p = p->parentWidget()) {
		if (IsDirectCardRow(p)) {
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
		const auto inner = BuildCardRowPath(cardRect, rTop, rBot);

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
	const auto w = width();
	const auto h = height();
	const auto marginX = st::mzMaterialCardMargin.left();
	const auto halfGap = float64(st::mzMaterialRowGap) / 2.;
	const auto edges = ComputeGroupEdges(_row);
	const auto topInset = edges.top ? 0. : halfGap;
	const auto botInset = edges.bottom ? 0. : halfGap;
	const auto cardH = std::max(0., float64(h) - topInset - botInset);
	if (w <= marginX * 2 + 4 || cardH <= 0.) {
		return;
	}
	const auto outerR = float64(st::mzMaterialCardRadius);
	const auto innerR = float64(st::mzMaterialInnerCornerRadius);
	const auto rTop = std::min(edges.top ? outerR : innerR, cardH / 2.);
	const auto rBot = std::min(edges.bottom ? outerR : innerR, cardH / 2.);
	const auto cardRect = QRectF(
		float64(marginX),
		topInset,
		float64(w - marginX * 2),
		cardH);

	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(Color(Colors().surface));
	p.drawPath(BuildCardRowPath(cardRect, rTop, rBot));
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

// Watches a Settings page widget tree and decorates existing and newly added
// SettingsButtons, plus paints the tonal surfaceLow backdrop on the container.
class SettingsTreeWatcher final : public QObject {
public:
	explicit SettingsTreeWatcher(not_null<QWidget*> root);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;

private:
	void scan(not_null<QWidget*> widget);

};

SettingsTreeWatcher::SettingsTreeWatcher(not_null<QWidget*> root)
: QObject(root.get()) {
	scan(root);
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
	for (const auto child : widget->children()) {
		if (const auto childWidget = qobject_cast<QWidget*>(child)) {
			scan(childWidget);
		}
	}
}

bool SettingsTreeWatcher::eventFilter(QObject *o, QEvent *e) {
	const auto type = e->type();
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

	// Crisp checkmark inside the active thumb when toggled on.
	if (t > 0.55) {
		const auto checkAlpha = (t - 0.55) / 0.45;
		auto checkCol = onTrack;
		checkCol.setAlphaF(checkCol.alphaF() * checkAlpha);
		const auto tcx = rtlThumb.center().x();
		const auto tcy = rtlThumb.center().y();
		const auto s = thumbDia * 0.24;
		auto pen = QPen(checkCol, float64(st::mzMaterialSwitchCheckStroke));
		pen.setCapStyle(Qt::RoundCap);
		pen.setJoinStyle(Qt::RoundJoin);
		p.setPen(pen);
		p.setBrush(Qt::NoBrush);
		auto checkPath = QPainterPath();
		checkPath.moveTo(tcx - s * 1.05, tcy + s * 0.05);
		checkPath.lineTo(tcx - s * 0.25, tcy + s * 0.85);
		checkPath.lineTo(tcx + s * 1.15, tcy - s * 0.75);
		p.drawPath(checkPath);
	}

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
	const auto right = std::max(st.padding.right(), st::mzMaterialRowRightPadding);
	const auto v = st::mzMaterialRowSinglePaddingV;
	return style::margins(left, v, right, v);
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

void DecorateSettingsPage(
		not_null<Ui::RpWidget*> page,
		not_null<Ui::RpWidget*> inner) {
	if (!Enabled()) {
		return;
	}
	page->setProperty("mzMaterialSurfaceLow", true);
	inner->setProperty("mzMaterialSurfaceLow", true);
	Ui::CreateChild<SettingsTreeWatcher>(inner.get());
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
