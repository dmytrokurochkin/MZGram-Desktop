/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_popup_corners.h"

#include "base/invoke_queued.h"
#include "base/options.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_material.h"
#include "mzgram/mzgram_material_settings.h"
#include "ui/painter.h"
#include "ui/platform/ui_platform_utility.h"
#include "ui/rp_widget.h"
#include "ui/ui_utility.h"
#include "ui/vertical_list.h"
#include "ui/widgets/discrete_sliders.h"
#include "ui/wrap/vertical_layout.h"

#include "styles/style_settings.h"
#include "styles/style_window.h"

#include <QtGui/QPainterPath>

namespace MZGram {
namespace {

base::options::option<int> OptionPopupRadius({
	.id = kOptionPopupRadius,
	.name = "Rounding of notification popups",
	.defaultValue = 16,
});

// Lies above the whole popup, cuts its corners off and continues its border
// along them, so the popup itself is painted as before.
class Corners final : public Ui::RpWidget {
public:
	Corners(not_null<QWidget*> popup, int radius);

protected:
	bool eventFilter(QObject *object, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	const not_null<QWidget*> _popup;
	const int _radius = 0;

};

Corners::Corners(not_null<QWidget*> popup, int radius)
: RpWidget(popup.get())
, _popup(popup)
, _radius(radius) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	setGeometry(popup->rect());
	popup->installEventFilter(this);
}

bool Corners::eventFilter(QObject *object, QEvent *e) {
	if (object == _popup.get()) {
		if (e->type() == QEvent::Resize) {
			setGeometry(_popup->rect());
		} else if (e->type() == QEvent::ChildAdded) {
			// The new one is not constructed yet.
			InvokeQueued(this, [=] { raise(); });
		}
	}
	return false;
}

void Corners::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	const auto full = QRectF(rect());
	const auto radius = std::min(
		float64(_radius),
		std::min(full.width(), full.height()) / 2.);
	auto outside = QPainterPath();
	outside.addRect(full);
	auto inside = QPainterPath();
	inside.addRoundedRect(full, radius, radius);

	p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
	p.setPen(Qt::NoPen);
	p.setBrush(Qt::black);
	p.drawPath(outside.subtracted(inside));

	const auto line = float64(st::notifyBorderWidth);
	const auto half = line / 2.;
	p.setCompositionMode(QPainter::CompositionMode_SourceAtop);
	// MZGram: align notification border with Material 3 outlineVariant.
	const auto borderColor = Material::Enabled()
		? Material::Color(Material::Colors().outlineVariant)
		: st::notifyBorder->c;
	p.setPen(QPen(borderColor, line));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(
		full.marginsRemoved({ half, half, half, half }),
		radius - half,
		radius - half);
}

} // namespace

const char kOptionPopupRadius[] = "mzgram-popup-radius";

int PopupRadius() {
	return std::clamp(
		OptionPopupRadius.value(),
		kPopupRadii.front(),
		kPopupRadii.back());
}

void RoundPopupCorners(not_null<QWidget*> popup) {
	const auto radius = PopupRadius();
	// Without transparency the corners would be black.
	if (!radius || !Ui::Platform::TranslucentWindowsSupported()) {
		return;
	}
	popup->setAttribute(Qt::WA_TranslucentBackground);
	Ui::CreateChild<Corners>(popup.get(), style::ConvertScale(radius));
}

void AddPopupRadiusSetting(not_null<Ui::VerticalLayout*> container) {
	Ui::AddSubsectionTitle(
		container,
		Tr("popup_corners"));
	const auto slider = container->add(
		object_ptr<Ui::SettingsSlider>(container, st::settingsSlider),
		MZGram::Material::ContentPadding(st::settingsBigScalePadding));
	auto active = 0;
	for (auto i = 0; i != int(kPopupRadii.size()); ++i) {
		slider->addSection(QString::number(kPopupRadii[i]));
		if (kPopupRadii[i] <= PopupRadius()) {
			active = i;
		}
	}
	slider->setActiveSectionFast(active);
	slider->sectionActivated(
	) | rpl::on_next([](int section) {
		OptionPopupRadius.set(kPopupRadii[section]);
	}, slider->lifetime());
}

} // namespace MZGram
