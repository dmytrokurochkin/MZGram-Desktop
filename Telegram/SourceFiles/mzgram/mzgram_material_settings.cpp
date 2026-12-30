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
#include "ui/widgets/fields/input_field.h"

#include "styles/style_mzgram_material.h"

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

[[nodiscard]] QColor LerpColor(const QColor &a, const QColor &b, float64 t) {
	const auto k = std::clamp(t, 0., 1.);
	return QColor(
		int(std::lround(a.red() + (b.red() - a.red()) * k)),
		int(std::lround(a.green() + (b.green() - a.green()) * k)),
		int(std::lround(a.blue() + (b.blue() - a.blue()) * k)),
		int(std::lround(a.alpha() + (b.alpha() - a.alpha()) * k)));
}

[[nodiscard]] bool IsCardRowWidget(const QWidget *w) {
	if (!w || !w->isVisibleTo(w->parentWidget())) {
		return false;
	}
	if (w->property("mzMaterialDivider").toBool()
		|| w->property("mzMaterialHeader").toBool()) {
		return false;
	}
	if (dynamic_cast<const Ui::BoxContentDivider*>(w)) {
		return false;
	}
	return (dynamic_cast<const Ui::SettingsButton*>(w) != nullptr);
}

// Determines whether a SettingsButton is the top and/or bottom row of its
// contiguous group inside its parent layout, so card corners round cleanly.
struct GroupEdges {
	bool top = true;
	bool bottom = true;
};

[[nodiscard]] GroupEdges ComputeGroupEdges(not_null<const QWidget*> row) {
	const auto parent = row->parentWidget();
	if (!parent) {
		return {};
	}
	const auto rowTop = row->y();
	const auto rowBottom = row->y() + row->height();
	auto hasAbove = false;
	auto hasBelow = false;
	constexpr auto kMaxGap = 4;
	for (const auto child : parent->children()) {
		const auto sibling = qobject_cast<const QWidget*>(child);
		if (!sibling || sibling == row.get() || !sibling->isVisibleTo(parent)) {
			continue;
		}
		if (!IsCardRowWidget(sibling)) {
			continue;
		}
		const auto sibTop = sibling->y();
		const auto sibBottom = sibling->y() + sibling->height();
		if (std::abs(sibBottom - rowTop) <= kMaxGap) {
			hasAbove = true;
		}
		if (std::abs(sibTop - rowBottom) <= kMaxGap) {
			hasBelow = true;
		}
	}
	return { .top = !hasAbove, .bottom = !hasBelow };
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
	const auto borderCol = Color(colors.outlineVariant);
	const auto marginX = st::mzMaterialCardMargin.left();
	const auto radius = float64(st::mzMaterialCardRadius);
	const auto borderW = float64(st::mzMaterialBorderWidth);
	const auto edges = ComputeGroupEdges(_button);

	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	// 1. Mask outer left/right margins and card corners with surfaceLow.
	if (w > marginX * 2 + 4) {
		const auto cardLeft = float64(marginX);
		const auto cardRight = float64(w - marginX);
		const auto cardRect = QRectF(cardLeft, 0., cardRight - cardLeft, float64(h));

		auto outer = QPainterPath();
		outer.addRect(QRectF(0., 0., float64(w), float64(h)));

		auto inner = QPainterPath();
		const auto rTop = edges.top ? std::min(radius, float64(h) / 2.) : 0.;
		const auto rBot = edges.bottom ? std::min(radius, float64(h) / 2.) : 0.;
		if (rTop == 0. && rBot == 0.) {
			inner.addRect(cardRect);
		} else {
			// Build path with selective top/bottom rounding.
			inner.moveTo(cardRect.left() + rTop, cardRect.top());
			inner.lineTo(cardRect.right() - rTop, cardRect.top());
			if (rTop > 0.) {
				inner.quadTo(
					cardRect.topRight(),
					QPointF(cardRect.right(), cardRect.top() + rTop));
			}
			inner.lineTo(cardRect.right(), cardRect.bottom() - rBot);
			if (rBot > 0.) {
				inner.quadTo(
					cardRect.bottomRight(),
					QPointF(cardRect.right() - rBot, cardRect.bottom()));
			}
			inner.lineTo(cardRect.left() + rBot, cardRect.bottom());
			if (rBot > 0.) {
				inner.quadTo(
					cardRect.bottomLeft(),
					QPointF(cardRect.left(), cardRect.bottom() - rBot));
			}
			inner.lineTo(cardRect.left(), cardRect.top() + rTop);
			if (rTop > 0.) {
				inner.quadTo(
					cardRect.topLeft(),
					QPointF(cardRect.left() + rTop, cardRect.top()));
			}
			inner.closeSubpath();
		}

		p.setPen(Qt::NoPen);
		p.setBrush(pageBg);
		p.drawPath(outer.subtracted(inner));

		// Subtle 1px card outline along sides (and top/bottom edges).
		const auto half = borderW / 2.;
		p.setPen(QPen(borderCol, borderW));
		p.setBrush(Qt::NoBrush);
		if (edges.top && edges.bottom) {
			p.drawRoundedRect(
				cardRect.marginsRemoved({ half, half, half, half }),
				std::max(0., rTop - half),
				std::max(0., rTop - half));
		} else {
			// Side lines always.
			p.drawLine(
				QPointF(cardRect.left() + half, rTop),
				QPointF(cardRect.left() + half, float64(h) - rBot));
			p.drawLine(
				QPointF(cardRect.right() - half, rTop),
				QPointF(cardRect.right() - half, float64(h) - rBot));
			if (edges.top) {
				auto topPath = QPainterPath();
				topPath.moveTo(cardRect.left() + half, rTop);
				topPath.quadTo(
					QPointF(cardRect.left() + half, half),
					QPointF(cardRect.left() + rTop, half));
				topPath.lineTo(cardRect.right() - rTop, half);
				topPath.quadTo(
					QPointF(cardRect.right() - half, half),
					QPointF(cardRect.right() - half, rTop));
				p.drawPath(topPath);
			}
			if (edges.bottom) {
				auto botPath = QPainterPath();
				botPath.moveTo(cardRect.left() + half, float64(h) - rBot);
				botPath.quadTo(
					QPointF(cardRect.left() + half, float64(h) - half),
					QPointF(cardRect.left() + rBot, float64(h) - half));
				botPath.lineTo(cardRect.right() - rBot, float64(h) - half);
				botPath.quadTo(
					QPointF(cardRect.right() - half, float64(h) - half),
					QPointF(cardRect.right() - half, float64(h) - rBot));
				p.drawPath(botPath);
			}
		}
	}

	// 2. Material 3 switch over Telegram's stock toggle area.
	if (_hasToggle) {
		const auto &st = _button->st();
		const auto &toggleSt = st.toggle;
		const auto toggleSize = QSize(
			2 * toggleSt.border + toggleSt.diameter + toggleSt.width,
			2 * toggleSt.border + toggleSt.diameter);
		const auto stockRect = QRect(
			QPoint(w - st.toggleSkip - toggleSize.width(), (h - toggleSize.height()) / 2),
			toggleSize);
		if (!stockRect.isEmpty()) {
			const auto over = (_button->isOver() || _button->isDown())
				&& !_button->isDisabled();
			const auto rowBg = over ? st.textBgOver->c : st.textBg->c;
			const auto pad = st::mzMaterialSwitchOutline;
			const auto cover = stockRect.marginsAdded({ pad, pad, pad, pad });
			const auto rtlCover = style::rtlrect(cover, w);

			p.setPen(Qt::NoPen);
			p.setBrush(rowBg);
			p.drawRect(rtlCover);

			const auto progress = _toggleAnim.value(_toggled ? 1. : 0.);
			PaintMaterialSwitch(
				p,
				stockRect,
				w,
				progress,
				_button->isDisabled());
		}
	}

	// 3. Keyboard focus ring.
	if (_button->hasFocus()) {
		const auto inset = float64(marginX + st::mzMaterialBorderWidth);
		if (w > inset * 2 + 8) {
			PaintFocusRing(
				p,
				QRectF(inset, 2., float64(w) - inset * 2., float64(h) - 4.),
				float64(st::mzMaterialRowRadius));
		}
	}
}

void AttachToButton(not_null<Ui::SettingsButton*> button) {
	if (button->property(kRowDecoratedProp).toBool()) {
		return;
	}
	button->setProperty(kRowDecoratedProp, true);
	Ui::CreateChild<RowOverlay>(button.get());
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
	for (const auto child : widget->children()) {
		if (const auto childWidget = qobject_cast<QWidget*>(child)) {
			scan(childWidget);
		}
	}
}

bool SettingsTreeWatcher::eventFilter(QObject *o, QEvent *e) {
	if (e->type() == QEvent::ChildAdded) {
		const auto ce = static_cast<QChildEvent*>(e);
		if (const auto childWidget = qobject_cast<QWidget*>(ce->child())) {
			const auto weak = QPointer<QWidget>(childWidget);
			InvokeQueued(this, [=] {
				if (const auto strong = weak.data()) {
					scan(strong);
				}
			});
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
