/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_material_chat.h"

#include "mzgram/mzgram_material.h"
#include "ui/painter.h"

#include "styles/style_mzgram_material.h"

#include <QtGui/QPainter>
#include <QtGui/QPen>

#include <algorithm>

namespace MZGram::Material {

bool PaintChatTopBarBackground(QPainter &p, const QRect &rect) {
	if (!Enabled()) {
		return false;
	}
	const auto &colors = Colors();
	p.fillRect(rect, Color(colors.surface));
	const auto bw = st::mzMaterialBorderWidth;
	p.fillRect(
		QRect(rect.left(), rect.bottom() - bw + 1, rect.width(), bw),
		Color(colors.outlineVariant));
	return true;
}

bool PaintPinnedBarBackground(
		QPainter &p,
		const QRect &full,
		const QRect &clip) {
	if (!Enabled()) {
		return false;
	}
	const auto &colors = Colors();
	p.fillRect(clip, Color(colors.surface));
	const auto bw = st::mzMaterialBorderWidth;
	const auto line = QRect(
		full.left(),
		full.bottom() - bw + 1,
		full.width(),
		bw);
	if (line.intersects(clip)) {
		p.fillRect(line.intersected(clip), Color(colors.outlineVariant));
	}
	return true;
}

bool PaintComposeReplyBackground(QPainter &p, const QRect &rect) {
	if (!Enabled()) {
		return false;
	}
	const auto &colors = Colors();
	p.fillRect(rect, Color(colors.surface));
	const auto bw = st::mzMaterialBorderWidth;
	p.fillRect(
		QRect(rect.left(), rect.top(), rect.width(), bw),
		Color(colors.outlineVariant));
	return true;
}

bool PaintComposeBarBackground(
		QPainter &p,
		const QRect &full,
		const QRect &clip,
		const QRect &fieldGeometry,
		bool fieldVisible,
		bool fieldFocused) {
	if (!Enabled()) {
		return false;
	}
	const auto &colors = Colors();
	p.fillRect(clip, Color(colors.surface));

	const auto bw = st::mzMaterialBorderWidth;
	const auto topLine = QRect(full.left(), full.top(), full.width(), bw);
	if (topLine.intersects(clip)) {
		p.fillRect(topLine.intersected(clip), Color(colors.outlineVariant));
	}

	if (fieldVisible && !fieldGeometry.isEmpty()) {
		const auto m = st::mzMaterialComposeMargin;
		const auto pillTop = std::max(full.top() + m.top(), fieldGeometry.top() - 2);
		const auto pillBottom = std::min(full.bottom() - m.bottom(), fieldGeometry.bottom() + 2);
		const auto pillLeft = std::max(full.left() + m.left(), fieldGeometry.left() - m.left() / 2);
		const auto pillRight = std::min(full.right() - m.right(), fieldGeometry.right() + m.right() / 2);
		if (pillRight > pillLeft + 8 && pillBottom > pillTop + 8) {
			const auto pill = QRectF(
				float64(pillLeft),
				float64(pillTop),
				float64(pillRight - pillLeft),
				float64(pillBottom - pillTop));
			const auto radius = std::min(
				float64(st::mzMaterialComposeRadius),
				pill.height() / 2.);
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(Color(colors.surfaceContainer));
			p.drawRoundedRect(pill, radius, radius);
			if (fieldFocused) {
				const auto fw = float64(st::mzMaterialBorderWidth);
				const auto half = fw / 2.;
				p.setPen(QPen(Color(colors.primary), fw));
				p.setBrush(Qt::NoBrush);
				p.drawRoundedRect(
					pill.marginsRemoved({ half, half, half, half }),
					std::max(0., radius - half),
					std::max(0., radius - half));
			}
		}
	}
	return true;
}

} // namespace MZGram::Material
