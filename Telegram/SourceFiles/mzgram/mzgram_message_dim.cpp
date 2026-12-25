/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_message_dim.h"
#include "mzgram/mzgram_archive_rules.h"

#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "mzgram/mzgram_anti_recall.h"
#include "mzgram/mzgram_options.h"
#include "ui/chat/chat_style.h"
#include "ui/painter.h"
#include "ui/style/style_core.h"

namespace MZGram {
namespace {

// Only deleted messages are dimmed (kDeletedOpacity, 75%). Edited ones still
// exist for everyone, so they get the edited mark in their date instead,
// see history_view_bottom_info.cpp.
//
// Message painting sets the painter opacity back to 1 in many places, so
// a plain setOpacity would dim only parts of the bubble. The content is drawn
// into a layer instead and the layer is composed once. The layer keeps the
// coordinates of the painter, so patterns sampled from the viewport line up.
void DrawDimmed(QPainter &p, QRect rect, Fn<void(QPainter&)> draw) {
	if (rect.isEmpty()) {
		return;
	}
	const auto ratio = style::DevicePixelRatio();
	auto layer = QImage(
		rect.size() * ratio,
		QImage::Format_ARGB32_Premultiplied);
	layer.setDevicePixelRatio(ratio);
	layer.fill(Qt::transparent);
	{
		auto q = QPainter(&layer);
		q.translate(-rect.topLeft());
		draw(q);
	}
	const auto was = p.opacity();
	p.setOpacity(was * kDeletedOpacity);
	p.drawImage(rect.topLeft(), layer);
	p.setOpacity(was);
}

} // namespace

void DrawMessage(
		QPainter &p,
		not_null<const HistoryView::Element*> view,
		const Ui::ChatPaintContext &context) {
	if (!SemiTransparentDeleted()
		|| (DeletedShownIn(view) != DeletedShown::All)) {
		view->draw(p, context);
		return;
	}
	DrawDimmed(p, QRect(0, 0, view->width(), view->height()), [&](
			QPainter &q) {
		view->draw(q, context);
	});
}

bool DimsAlbumParts(not_null<const HistoryView::Element*> view) {
	return SemiTransparentDeleted()
		&& (DeletedShownIn(view) == DeletedShown::Part);
}

void DrawAlbumPart(
		QPainter &p,
		not_null<const HistoryItem*> item,
		QRect rect,
		Fn<void(QPainter&)> draw) {
	if (IsPreservedDeleted(item)) {
		DrawDimmed(p, rect, std::move(draw));
	} else {
		draw(p);
	}
}

} // namespace MZGram
