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
namespace {

// Chat header and compose bar share one surface tone (matching Android #212d3b
// over the #1d2733 chat list in dark themes, clean surface in light themes).
[[nodiscard]] Argb ChatPanelTone(const Palette &colors) {
	return colors.dark
		? BlendOpaque(colors.surface, colors.surfaceContainer, 0.65)
		: colors.surface;
}

// Input field pill inside the compose bar: panel surface + text 0.10 / 0.06.
[[nodiscard]] Argb ComposeFieldTone(const Palette &colors) {
	return BlendOpaque(
		ChatPanelTone(colors),
		colors.onSurface,
		colors.dark ? 0.10 : 0.06);
}

// Panel edge divider line: text at 0.12 (dark) / 0.08 (light).
[[nodiscard]] Argb PanelBorderTone(const Palette &colors) {
	return WithAlpha(colors.onSurface, colors.dark ? 0x1F : 0x14);
}

} // namespace

bool PaintChatTopBarBackground(QPainter &p, const QRect &rect) {
	if (!Enabled()) {
		return false;
	}
	const auto &colors = Colors();
	p.fillRect(rect, Color(ChatPanelTone(colors)));
	const auto bw = st::mzMaterialBorderWidth;
	p.fillRect(
		QRect(rect.left(), rect.bottom() - bw + 1, rect.width(), bw),
		Color(PanelBorderTone(colors)));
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
	p.fillRect(clip, Color(ChatPanelTone(colors)));
	const auto bw = st::mzMaterialBorderWidth;
	const auto line = QRect(
		full.left(),
		full.bottom() - bw + 1,
		full.width(),
		bw);
	if (line.intersects(clip)) {
		p.fillRect(line.intersected(clip), Color(PanelBorderTone(colors)));
	}
	return true;
}

bool PaintComposeReplyBackground(QPainter &p, const QRect &rect) {
	if (!Enabled()) {
		return false;
	}
	const auto &colors = Colors();
	p.fillRect(rect, Color(ChatPanelTone(colors)));
	const auto bw = st::mzMaterialBorderWidth;
	p.fillRect(
		QRect(rect.left(), rect.top(), rect.width(), bw),
		Color(PanelBorderTone(colors)));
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
	p.fillRect(clip, Color(ChatPanelTone(colors)));

	const auto bw = st::mzMaterialBorderWidth;
	const auto topLine = QRect(full.left(), full.top(), full.width(), bw);
	if (topLine.intersects(clip)) {
		p.fillRect(topLine.intersected(clip), Color(PanelBorderTone(colors)));
	}

	if (fieldVisible && !fieldGeometry.isEmpty()) {
		const auto m = st::mzMaterialComposeMargin;
		// Full-width tonal input pill spanning the entire compose bar.
		const auto pillTop = full.top() + m.top();
		const auto pillBottom = full.bottom() - m.bottom() + 1;
		const auto pillLeft = full.left() + m.left();
		const auto pillRight = full.right() - m.right() + 1;
		if (pillRight > pillLeft + 16 && pillBottom > pillTop + 12) {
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
			p.setBrush(Color(ComposeFieldTone(colors)));
			p.drawRoundedRect(pill, radius, radius);
			if (fieldFocused) {
				const auto fw = float64(st::mzMaterialBorderWidth);
				const auto half = fw / 2.;
				p.setPen(QPen(Color(WithAlpha(colors.primary, 0x88)), fw));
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
