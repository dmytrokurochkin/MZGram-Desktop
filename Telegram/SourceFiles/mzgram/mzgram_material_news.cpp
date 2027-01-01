/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_material_news.h"

#include "mzgram/mzgram_material.h"
#include "mzgram/mzgram_material_chat.h"
#include "ui/painter.h"
#include "styles/style_dialogs.h"
#include "styles/style_mzgram_material.h"

namespace MZGram::Material {

void ApplyNewsShape() {
	static auto applied = false;
	if (!Enabled() || applied) {
		return;
	}
	applied = true;

	const auto &margin = st::mzMaterialNewsCardMargin;
	const auto &inner = st::mzMaterialNewsCardPadding;
	const_cast<style::margins&>(st::newsRowPadding) = margin + inner;

	// The card of a hidden post is the same card, its buttons are tonal.
	const_cast<style::margins&>(st::newsHiddenCardPadding)
		= style::margins();
	static const auto kButton = style::complex_color([] {
		return Color(Colors().surfaceContainer);
	});
	const_cast<style::color&>(st::newsHiddenCardOptionBg) = kButton.color();
}

const style::color &NewsPageColor(const style::color &stock) {
	if (!Enabled()) {
		return stock;
	}
	static const auto kPage = style::complex_color([] {
		return Color(Colors().surfaceLow);
	});
	return kPage.color();
}

QRect NewsCardRect(QSize row) {
	return QRect(QPoint(), row).marginsRemoved(Enabled()
		? st::mzMaterialNewsCardMargin
		: style::margins());
}

int NewsCardRadius() {
	return Enabled() ? st::mzMaterialCardRadius : 0;
}

style::margins NewsStripPadding(const style::margins &stock) {
	return Enabled() ? st::mzMaterialNewsCardMargin : stock;
}

int NewsNameLeft(int stock) {
	return Enabled()
		? (st::newsRowPadding.left()
			+ st::defaultDialogRow.photoSize
			+ st::mzMaterialNewsUserpicSkip)
		: stock;
}

bool PaintNewsCard(QPainter &p, QSize row, bool over) {
	if (!Enabled()) {
		return false;
	}
	p.fillRect(QRect(QPoint(), row), NewsPageColor(st::dialogsBg));

	const auto &colors = Colors();
	const auto radius = NewsCardRadius();
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(Color(over
		? BlendOpaque(colors.surface, colors.onSurface, 0.05)
		: colors.surface));
	p.drawRoundedRect(NewsCardRect(row), radius, radius);
	return true;
}

bool PaintNewsTopBar(QPainter &p, QRect rect) {
	return PaintChatTopBarBackground(p, rect);
}

} // namespace MZGram::Material
