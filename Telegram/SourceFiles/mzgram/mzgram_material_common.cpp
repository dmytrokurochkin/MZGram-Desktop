/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_material_common.h"

#include "base/invoke_queued.h"
#include "mzgram/mzgram_material.h"
#include "ui/layers/box_layer_widget.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/style/style_core.h"
#include "ui/ui_utility.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/tooltip.h"

#include "styles/style_layers.h"
#include "styles/style_mzgram_material.h"
#include "styles/style_widgets.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtGui/QFocusEvent>
#include <QtGui/QPainter>
#include <QtGui/QPen>

#include <algorithm>

namespace MZGram::Material {
namespace {

constexpr auto kCommonDecoratedProp = "mzMaterialCommonDecorated";
constexpr auto kFocusRingProp = "mzMaterialFocusOverlay";

class SurfaceOutlineOverlay final : public Ui::RpWidget {
public:
	SurfaceOutlineOverlay(
		not_null<QWidget*> target,
		int radius,
		QMargins inset);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	const not_null<QWidget*> _target;
	const int _radius = 0;
	const QMargins _inset;

};

SurfaceOutlineOverlay::SurfaceOutlineOverlay(
	not_null<QWidget*> target,
	int radius,
	QMargins inset)
: RpWidget(target.get())
, _target(target)
, _radius(radius)
, _inset(inset) {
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

bool SurfaceOutlineOverlay::eventFilter(QObject *o, QEvent *e) {
	if (o == _target.get()) {
		if (e->type() == QEvent::Resize) {
			setGeometry(_target->rect());
		} else if (e->type() == QEvent::ChildAdded) {
			InvokeQueued(this, [=] { raise(); });
		}
	}
	return false;
}

void SurfaceOutlineOverlay::paintEvent(QPaintEvent *e) {
	const auto inner = QRectF(rect().marginsRemoved(_inset));
	if (inner.width() <= 4. || inner.height() <= 4.) {
		return;
	}
	const auto bw = float64(st::mzMaterialBorderWidth);
	const auto half = bw / 2.;
	const auto radius = std::min(
		float64(_radius),
		std::min(inner.width(), inner.height()) / 2.);
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(QPen(Color(Colors().outlineVariant), bw));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(
		inner.marginsRemoved({ half, half, half, half }),
		std::max(0., radius - half),
		std::max(0., radius - half));
}

class FocusRingOverlay final : public Ui::RpWidget {
public:
	FocusRingOverlay(not_null<QWidget*> target, int radius);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	const not_null<QWidget*> _target;
	const int _radius = 0;

};

FocusRingOverlay::FocusRingOverlay(not_null<QWidget*> target, int radius)
: RpWidget(target.get())
, _target(target)
, _radius(radius) {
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

bool FocusRingOverlay::eventFilter(QObject *o, QEvent *e) {
	if (o == _target.get()) {
		if (e->type() == QEvent::Resize) {
			setGeometry(_target->rect());
		} else if (e->type() == QEvent::FocusIn
			|| e->type() == QEvent::FocusOut) {
			update();
		}
	}
	return false;
}

void FocusRingOverlay::paintEvent(QPaintEvent *e) {
	if (!_target->hasFocus()) {
		return;
	}
	const auto full = QRectF(rect());
	const auto radius = std::min(
		float64(_radius),
		std::min(full.width(), full.height()) / 2.);
	auto p = QPainter(this);
	PaintFocusRing(p, full, radius);
}

class GlobalMaterialFilter final : public QObject {
public:
	using QObject::QObject;

protected:
	bool eventFilter(QObject *o, QEvent *e) override;

};

bool GlobalMaterialFilter::eventFilter(QObject *o, QEvent *e) {
	const auto type = e->type();
	if (type == QEvent::Show) {
		const auto widget = qobject_cast<QWidget*>(o);
		if (!widget || widget->property(kCommonDecoratedProp).toBool()) {
			return false;
		}
		if (dynamic_cast<Ui::BoxLayerWidget*>(widget)) {
			widget->setProperty(kCommonDecoratedProp, true);
			Ui::CreateChild<SurfaceOutlineOverlay>(
				widget,
				st::boxRadius,
				QMargins());
		} else if (const auto popup = dynamic_cast<Ui::PopupMenu*>(widget)) {
			widget->setProperty(kCommonDecoratedProp, true);
			Ui::CreateChild<SurfaceOutlineOverlay>(
				widget,
				st::mzMaterialMenuRadius,
				popup->preparedPadding());
		} else if (dynamic_cast<Ui::Tooltip*>(widget)) {
			widget->setProperty(kCommonDecoratedProp, true);
			Ui::CreateChild<SurfaceOutlineOverlay>(
				widget,
				st::mzMaterialTooltipRadius,
				QMargins());
		}
	} else if (type == QEvent::FocusIn) {
		const auto fe = static_cast<QFocusEvent*>(e);
		const auto reason = fe->reason();
		if (reason != Qt::TabFocusReason && reason != Qt::BacktabFocusReason) {
			return false;
		}
		const auto widget = qobject_cast<QWidget*>(o);
		if (!widget || widget->property(kFocusRingProp).toBool()) {
			return false;
		}
		if (dynamic_cast<Ui::RoundButton*>(widget)) {
			widget->setProperty(kFocusRingProp, true);
			Ui::CreateChild<FocusRingOverlay>(widget, st::mzMaterialRadiusMd);
		}
	}
	return false;
}

} // namespace

void InstallGlobalDecorator() {
	if (!Enabled()) {
		return;
	}
	static auto installed = false;
	if (installed) {
		return;
	}
	if (const auto app = QCoreApplication::instance()) {
		installed = true;
		app->installEventFilter(new GlobalMaterialFilter(app));
	}
}

} // namespace MZGram::Material
