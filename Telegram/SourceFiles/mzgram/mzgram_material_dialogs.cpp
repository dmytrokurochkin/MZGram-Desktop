/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_material_dialogs.h"

#include "base/invoke_queued.h"
#include "mzgram/mzgram_material.h"
#include "mzgram/mzgram_material_settings.h"
#include "ui/effects/animations.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/style/style_core.h"
#include "ui/style/style_core_direction.h"
#include "ui/ui_utility.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"

#include "styles/palette.h"
#include "styles/style_dialogs.h"
#include "styles/style_mzgram_material.h"

#include <QtCore/QChildEvent>
#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>

#include <algorithm>

namespace MZGram::Material {
namespace {

constexpr auto kMenuRowDecoratedProp = "mzMaterialMenuRowDecorated";
constexpr auto kMenuWatchedProp = "mzMaterialMenuWatched";

// Lightweight overlay on MainMenu SettingsButtons: rounds outer edges with
// surface tone, paints Material 3 switch on toggle rows (e.g. Night Mode),
// and draws keyboard focus ring.
class MenuRowOverlay final : public Ui::RpWidget {
public:
	explicit MenuRowOverlay(not_null<Ui::SettingsButton*> button);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	void setToggled(bool toggled, bool animated);

	const not_null<Ui::SettingsButton*> _button;
	bool _hasToggle = false;
	bool _toggled = false;
	Ui::Animations::Simple _toggleAnim;

};

MenuRowOverlay::MenuRowOverlay(not_null<Ui::SettingsButton*> button)
: RpWidget(button.get())
, _button(button) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	setGeometry(_button->rect());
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

void MenuRowOverlay::setToggled(bool toggled, bool animated) {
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

bool MenuRowOverlay::eventFilter(QObject *o, QEvent *e) {
	if (o == _button.get()) {
		switch (e->type()) {
		case QEvent::Resize:
			setGeometry(_button->rect());
			break;
		case QEvent::ChildAdded:
			InvokeQueued(this, [=] { raise(); });
			break;
		case QEvent::FocusIn:
		case QEvent::FocusOut:
		case QEvent::Enter:
		case QEvent::Leave:
			update();
			break;
		default:
			break;
		}
	}
	return false;
}

void MenuRowOverlay::paintEvent(QPaintEvent *e) {
	const auto w = width();
	const auto h = height();
	const auto m = st::mzMaterialMainMenuRowMargin;
	if (w <= m.left() + m.right() + 4 || h <= 4) {
		return;
	}
	const auto over = (_button->isOver() || _button->isDown())
		&& !_button->isDisabled();
	const auto focused = _button->hasFocus();
	if (!over && !focused && !_hasToggle) {
		return;
	}

	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	const auto innerRect = QRectF(
		float64(m.left()),
		float64(m.top()),
		float64(w - m.left() - m.right()),
		float64(h - m.top() - m.bottom()));
	const auto radius = std::min(
		float64(st::mzMaterialRowRadius),
		innerRect.height() / 2.);

	if (over) {
		auto outer = QPainterPath();
		outer.addRect(QRectF(0., 0., float64(w), float64(h)));
		auto inner = QPainterPath();
		inner.addRoundedRect(innerRect, radius, radius);
		p.setPen(Qt::NoPen);
		p.setBrush(Color(Colors().surface));
		p.drawPath(outer.subtracted(inner));
	}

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
			m.left() + 8,
			w - m.right() - st::mzMaterialSwitchRightPadding - sw);
		const auto m3Rect = QRect(m3Left, (h - sh) / 2, sw, sh);
		const auto rowBg = over ? st.textBgOver->c : st.textBg->c;
		const auto pad = st::mzMaterialSwitchOutline + 2;
		const auto cover = stockRect.united(m3Rect).marginsAdded(
			{ pad, pad, pad, pad });
		const auto safeCover = cover.intersected(
			QRect(m.left(), 0, std::max(0, w - m.left() - m.right()), h));
		p.setPen(Qt::NoPen);
		p.setBrush(rowBg);
		p.drawRect(style::rtlrect(safeCover, w));

		PaintMaterialSwitch(
			p,
			m3Rect,
			w,
			_toggleAnim.value(_toggled ? 1. : 0.),
			_button->isDisabled());
	}

	if (focused) {
		PaintFocusRing(p, innerRect, radius);
	}
}

class MenuTreeWatcher final : public QObject {
public:
	explicit MenuTreeWatcher(not_null<QWidget*> root);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;

private:
	void scan(not_null<QWidget*> widget);

};

MenuTreeWatcher::MenuTreeWatcher(not_null<QWidget*> root)
: QObject(root.get()) {
	scan(root);
}

void MenuTreeWatcher::scan(not_null<QWidget*> widget) {
	if (!widget->property(kMenuWatchedProp).toBool()) {
		widget->setProperty(kMenuWatchedProp, true);
		widget->installEventFilter(this);
	}
	if (const auto btn = dynamic_cast<Ui::SettingsButton*>(widget.get())) {
		if (!btn->property(kMenuRowDecoratedProp).toBool()) {
			btn->setProperty(kMenuRowDecoratedProp, true);
			Ui::CreateChild<MenuRowOverlay>(btn);
		}
		return;
	}
	for (const auto child : widget->children()) {
		if (const auto w = qobject_cast<QWidget*>(child)) {
			scan(w);
		}
	}
}

bool MenuTreeWatcher::eventFilter(QObject *o, QEvent *e) {
	if (e->type() == QEvent::ChildAdded) {
		const auto ce = static_cast<QChildEvent*>(e);
		if (const auto w = qobject_cast<QWidget*>(ce->child())) {
			const auto weak = QPointer<QWidget>(w);
			InvokeQueued(this, [=] {
				if (const auto strong = weak.data()) {
					scan(strong);
				}
			});
		}
	}
	return false;
}

class DialogsSearchOverlay final : public Ui::RpWidget {
public:
	explicit DialogsSearchOverlay(not_null<Ui::InputField*> search);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	const not_null<Ui::InputField*> _search;

};

DialogsSearchOverlay::DialogsSearchOverlay(not_null<Ui::InputField*> search)
: RpWidget(search.get())
, _search(search) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	setGeometry(_search->rect());
	_search->installEventFilter(this);
	style::PaletteChanged(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
	show();
	raise();
}

bool DialogsSearchOverlay::eventFilter(QObject *o, QEvent *e) {
	if (o == _search.get()) {
		if (e->type() == QEvent::Resize) {
			setGeometry(_search->rect());
		} else if (e->type() == QEvent::FocusIn
			|| e->type() == QEvent::FocusOut) {
			update();
		}
	}
	return false;
}

void DialogsSearchOverlay::paintEvent(QPaintEvent *e) {
	if (!_search->hasFocus()) {
		return;
	}
	const auto full = QRectF(rect());
	const auto radius = std::min(
		float64(st::mzMaterialSearchRadius),
		full.height() / 2.);
	auto p = QPainter(this);
	PaintFocusRing(p, full, radius);
}

// Backdrop painted underneath folder rail buttons inside the vertical
// container: draws the Material 3 pill indicator behind the active folder
// and subtle hover pills behind hovered folders (transparent button bg).
class RailPillBackdrop final : public Ui::RpWidget {
public:
	explicit RailPillBackdrop(not_null<Ui::RpWidget*> container);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	void watchChild(not_null<QWidget*> w);

	const not_null<Ui::RpWidget*> _container;

};

RailPillBackdrop::RailPillBackdrop(not_null<Ui::RpWidget*> container)
: RpWidget(container.get())
, _container(container) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	setGeometry(_container->rect());
	_container->installEventFilter(this);
	for (const auto child : _container->children()) {
		if (const auto w = qobject_cast<QWidget*>(child)) {
			if (w != this) {
				watchChild(w);
			}
		}
	}
	style::PaletteChanged(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
	show();
	lower();
}

void RailPillBackdrop::watchChild(not_null<QWidget*> w) {
	if (!w->property(kMenuWatchedProp).toBool()) {
		w->setProperty(kMenuWatchedProp, true);
		w->installEventFilter(this);
	}
	for (const auto child : w->children()) {
		if (const auto cw = qobject_cast<QWidget*>(child)) {
			if (cw != this) {
				watchChild(cw);
			}
		}
	}
}

bool RailPillBackdrop::eventFilter(QObject *o, QEvent *e) {
	if (o == _container.get()) {
		if (e->type() == QEvent::Resize) {
			setGeometry(_container->rect());
		} else if (e->type() == QEvent::ChildAdded) {
			const auto ce = static_cast<QChildEvent*>(e);
			if (const auto w = qobject_cast<QWidget*>(ce->child())) {
				if (w != this) {
					const auto weak = QPointer<QWidget>(w);
					InvokeQueued(this, [=] {
						if (const auto strong = weak.data()) {
							watchChild(strong);
							lower();
							update();
						}
					});
				}
			}
		} else if (e->type() == QEvent::Paint) {
			lower();
		}
		return false;
	}
	switch (e->type()) {
	case QEvent::Enter:
	case QEvent::Leave:
	case QEvent::FocusIn:
	case QEvent::FocusOut:
	case QEvent::Move:
	case QEvent::Resize:
	case QEvent::Show:
	case QEvent::Hide:
		update();
		break;
	default:
		break;
	}
	return false;
}

void RailPillBackdrop::paintEvent(QPaintEvent *e) {
	const auto &colors = Colors();
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	auto visit = [&](auto &&self, not_null<QWidget*> parent) -> void {
		for (const auto child : parent->children()) {
			const auto w = qobject_cast<QWidget*>(child);
			if (!w || w == this || !w->isVisible()) {
				continue;
			}
			if (const auto btn = dynamic_cast<Ui::AbstractButton*>(w)) {
				const auto active = btn->property("mzMaterialActive").toBool();
				const auto over = (btn->isOver() || btn->isDown())
					&& !btn->isDisabled();
				const auto focused = btn->hasFocus();
				if (!active && !over && !focused) {
					continue;
				}
				const auto topLeft = btn->mapTo(_container.get(), QPoint(0, 0));
				const auto r = QRect(topLeft, btn->size());
				const auto pw = std::min(r.width() - 10, st::mzMaterialRailPillWidth);
				const auto ph = std::min(r.height() - 6, st::mzMaterialRailPillHeight);
				if (pw <= 0 || ph <= 0) {
					continue;
				}
				const auto pillTop = r.top()
					+ std::min(
						st::mzMaterialRailPillTop,
						std::max(0, (r.height() - ph) / 2));
				const auto pill = QRectF(
					float64(r.left() + (r.width() - pw) / 2),
					float64(pillTop),
					float64(pw),
					float64(ph));
				const auto radius = std::min(
					float64(st::mzMaterialRailPillRadius),
					pill.height() / 2.);

				if (active) {
					p.setPen(Qt::NoPen);
					p.setBrush(Color(colors.secondaryContainer));
					p.drawRoundedRect(pill, radius, radius);
				} else if (over) {
					p.setPen(Qt::NoPen);
					p.setBrush(Color(colors.hoverOverlay));
					p.drawRoundedRect(pill, radius, radius);
				}
				if (focused) {
					PaintFocusRing(p, pill, radius);
				}
			} else {
				self(self, w);
			}
		}
	};
	visit(visit, _container);
}

} // namespace

void PaintDialogRowBackground(
		QPainter &p,
		const QRect &geometry,
		bool active,
		bool selected,
		const QBrush &currentBg) {
	if (!Enabled()) {
		if (active) {
			p.fillRect(geometry, st::dialogsBgActive);
		} else if (selected) {
			p.fillRect(geometry, st::dialogsBgOver);
		} else {
			p.fillRect(geometry, currentBg);
		}
		return;
	}

	p.fillRect(geometry, currentBg);
	if (!active && !selected) {
		return;
	}

	const auto m = st::mzMaterialDialogRowMargin;
	const auto pill = QRectF(geometry.marginsRemoved(m));
	if (pill.width() <= 0. || pill.height() <= 0.) {
		return;
	}
	const auto radius = std::min(
		float64(st::mzMaterialRowRadius),
		pill.height() / 2.);

	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	if (active) {
		// Use dialogsBgActive inside the rounded M3 pill so Telegram's
		// active row text colors (dialogsNameFgActive) always keep contrast
		// across all built-in and custom user themes.
		p.setBrush(st::dialogsBgActive);
	} else {
		p.setBrush(Color(Colors().hoverOverlay));
	}
	p.drawRoundedRect(pill, radius, radius);
}

bool PaintUnreadBadgePill(
		QPainter &p,
		const QRect &rect,
		style::color bg) {
	if (!Enabled()) {
		return false;
	}
	const auto radius = float64(rect.height()) / 2.;
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(bg);
	p.drawRoundedRect(QRectF(rect), radius, radius);
	return true;
}

void DecorateDialogsSearch(
		not_null<Ui::RpWidget*> container,
		not_null<Ui::InputField*> search) {
	if (!Enabled()) {
		return;
	}
	Ui::CreateChild<DialogsSearchOverlay>(search.get());
}

bool PaintFiltersRailBackground(
		QPainter &p,
		const QRect &clip,
		int totalWidth,
		int totalHeight) {
	if (!Enabled()) {
		return false;
	}
	const auto &colors = Colors();
	p.fillRect(clip, Color(colors.surfaceLow));
	const auto bw = st::mzMaterialBorderWidth;
	const auto edgeX = style::RightToLeft() ? 0 : (totalWidth - bw);
	const auto edge = QRect(edgeX, 0, bw, totalHeight);
	if (edge.intersects(clip)) {
		p.fillRect(edge.intersected(clip), Color(colors.outlineVariant));
	}
	return true;
}

void DecorateFiltersRail(not_null<Ui::RpWidget*> container) {
	if (!Enabled()) {
		return;
	}
	Ui::CreateChild<RailPillBackdrop>(container.get());
}

bool PaintMainMenuBackground(
		QPainter &p,
		const QRect &clip,
		int totalWidth,
		int totalHeight) {
	if (!Enabled()) {
		return false;
	}
	const auto &colors = Colors();
	p.fillRect(clip, Color(colors.surface));
	const auto bw = st::mzMaterialBorderWidth;
	const auto edgeX = style::RightToLeft() ? 0 : (totalWidth - bw);
	const auto edge = QRect(edgeX, 0, bw, totalHeight);
	if (edge.intersects(clip)) {
		p.fillRect(edge.intersected(clip), Color(colors.outlineVariant));
	}
	return true;
}

void DecorateMainMenu(not_null<Ui::RpWidget*> menu) {
	if (!Enabled()) {
		return;
	}
	Ui::CreateChild<MenuTreeWatcher>(menu.get());
}

} // namespace MZGram::Material
