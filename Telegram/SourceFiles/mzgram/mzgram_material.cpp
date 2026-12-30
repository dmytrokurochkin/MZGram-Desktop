/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_material.h"

#include "base/options.h"
#include "ui/effects/animations.h"
#include "ui/painter.h"
#include "ui/power_saving.h"
#include "ui/style/style_core.h"

#include "styles/palette.h"
#include "styles/style_mzgram_material.h"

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
