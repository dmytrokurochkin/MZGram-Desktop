/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_material.h"

#include "base/options.h"
#include "ui/effects/animations.h"
#include "ui/layers/box_content.h"
#include "ui/painter.h"
#include "ui/power_saving.h"
#include "ui/style/style_core.h"

#include "styles/palette.h"
#include "styles/style_edit_peer_members.h"
#include "styles/style_info.h"
#include "styles/style_layers.h"
#include "styles/style_mzgram_material.h"
#include "styles/style_widgets.h"

#include <QtGui/QPainter>
#include <QtGui/QPen>

namespace MZGram::Material {
namespace {

base::options::toggle OptionMaterialDesign({
	.id = kOptionMaterialDesign,
	.name = "MZGram: Material 3 design",
	.description = "Use Material 3 tonal surfaces, cards and controls.",
	.defaultValue = true,
	.restartRequired = true,
});

struct Cache {
	Palette palette;
	bool valid = false;
	rpl::lifetime lifetime;
};

[[nodiscard]] Argb FromQColor(const QColor &c) {
	return (Argb(c.alpha()) << 24)
		| (Argb(c.red()) << 16)
		| (Argb(c.green()) << 8)
		| Argb(c.blue());
}

[[nodiscard]] Palette ComputeFromCurrentTheme() {
	return DerivePalette(
		FromQColor(st::windowBg->c),
		FromQColor(st::windowFg->c),
		FromQColor(st::windowSubTextFg->c),
		FromQColor(st::windowBgActive->c));
}

} // namespace

const char kOptionMaterialDesign[] = "mzgram-material-design";

bool Enabled() {
	static const auto kLatched = OptionMaterialDesign.value();
	return kLatched;
}

bool OptionEnabled() {
	return OptionMaterialDesign.value();
}

void SetOptionEnabled(bool enabled) {
	OptionMaterialDesign.set(enabled);
}

const Palette &Colors() {
	static auto cache = Cache();
	if (!cache.valid) {
		cache.palette = ComputeFromCurrentTheme();
		cache.valid = true;
		style::PaletteChanged(
		) | rpl::on_next([] {
			cache.palette = ComputeFromCurrentTheme();
		}, cache.lifetime);
	}
	return cache.palette;
}

QColor Color(Argb color) {
	return QColor(
		int((color >> 16) & 0xFFU),
		int((color >> 8) & 0xFFU),
		int(color & 0xFFU),
		int((color >> 24) & 0xFFU));
}

void ApplyControlTones() {
	static auto applied = false;
	if (!Enabled() || applied) {
		return;
	}
	applied = true;

	// The references are const, the styles behind them are plain variables.
	static const auto kPrimary = style::complex_color([] {
		return Color(Colors().primary);
	});
	const_cast<style::Check&>(st::defaultCheck).toggledFg
		= kPrimary.color();
	const_cast<style::Radio&>(st::defaultRadio).toggledFg
		= kPrimary.color();
	const_cast<style::Toggle&>(st::rightsToggle).toggledFg
		= kPrimary.color();
	auto &rights = const_cast<style::SettingsButton&>(st::rightsButton);
	rights.toggle.toggledFg = kPrimary.color();
	rights.toggleOver.toggledFg = kPrimary.color();
}

void ApplyDialogShape() {
	if (!Enabled()) {
		return;
	}
	const auto radius = st::mzMaterialDialogRadius;
	const_cast<int&>(st::boxRadius) = radius;
	const_cast<style::Shadow&>(st::boxRoundShadow)
		= st::mzMaterialDialogShadow;
	const_cast<style::InfoTopBar&>(st::infoLayerTopBar).radius = radius;
	const_cast<style::ShortInfoCover&>(st::shortInfoCover).radius = radius;
}

void KeepDialogCorners(not_null<QObject*> polished) {
	if (!Enabled() || !polished->isWidgetType()) {
		return;
	}
	const auto box = dynamic_cast<Ui::BoxContent*>(polished.get());
	if (!box) {
		return;
	}
	box->geometryValue(
	) | rpl::on_next([=](QRect geometry) {
		const auto dialog = box->parentWidget();
		const auto below = dialog
			? (dialog->height() - geometry.y() - geometry.height())
			: 0;
		if (geometry.y() < st::boxRadius || below < st::boxRadius) {
			box->setAttribute(Qt::WA_OpaquePaintEvent, false);
		}
	}, box->lifetime());
}

bool IsInBox(const QWidget *widget) {
	for (auto p = widget; p != nullptr; p = p->parentWidget()) {
		if (dynamic_cast<const Ui::BoxContent*>(p)) {
			return true;
		}
	}
	return false;
}

bool AnimationsEnabled() {
	return !anim::Disabled()
		&& !PowerSaving::On(PowerSaving::kAnimations);
}

crl::time Duration(int ms) {
	return AnimationsEnabled() ? crl::time(ms) : crl::time(0);
}

void PaintFocusRing(QPainter &p, const QRectF &rect, float64 radius) {
	auto hq = PainterHighQualityEnabler(p);
	const auto width = float64(st::mzMaterialFocusWidth);
	const auto half = width / 2.;
	p.setPen(QPen(Color(Colors().focusRing), width));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(
		rect.marginsRemoved({ half, half, half, half }),
		std::max(0., radius - half),
		std::max(0., radius - half));
}

} // namespace MZGram::Material
