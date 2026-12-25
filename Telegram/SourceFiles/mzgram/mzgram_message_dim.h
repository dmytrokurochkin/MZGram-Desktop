/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class HistoryItem;
class QPainter;

namespace Ui {
struct ChatPaintContext;
} // namespace Ui

namespace HistoryView {
class Element;
} // namespace HistoryView

namespace MZGram {

// Draws a message view, semi-transparent when it is a kept deleted message.
// Stands in for view->draw(p, context) in the chat lists.
void DrawMessage(
	QPainter &p,
	not_null<const HistoryView::Element*> view,
	const Ui::ChatPaintContext &context);

// Whether an album has both deleted and other files, so it dims the deleted
// ones itself, see DrawAlbumPart.
[[nodiscard]] bool DimsAlbumParts(
	not_null<const HistoryView::Element*> view);

// Draws one file of such an album, taking this rect: semi-transparent when
// its own message is deleted.
void DrawAlbumPart(
	QPainter &p,
	not_null<const HistoryItem*> item,
	QRect rect,
	Fn<void(QPainter&)> draw);

} // namespace MZGram
