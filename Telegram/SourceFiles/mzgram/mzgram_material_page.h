/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QPointer>

#include <vector>

class QWidget;

namespace Ui {
class RpWidget;
} // namespace Ui

namespace MZGram::Material {

// A row whose neighbor in the same card is content without its own surface.
inline constexpr auto kJoinAboveProp = "mzMaterialJoinAbove";
inline constexpr auto kJoinBelowProp = "mzMaterialJoinBelow";

// Content without its own surface that lies on a card painted behind it.
inline constexpr auto kOnCardProp = "mzMaterialOnCard";

// Content that starts a card itself, without a header or a row above it.
inline constexpr auto kOwnCardProp = "mzMaterialOwnCard";

// Brings a Settings page built from Telegram's own skips, dividers, rows,
// checkboxes and sliders to one rhythm: the same distance between cards on
// every page, and a card behind the content that has no surface.
class PageLayout final {
public:
	explicit PageLayout(QWidget *inner);

	// Cheap to repeat: changes something only when the page has changed.
	void apply();

private:
	class Backdrop;

	const QPointer<QWidget> _inner;
	QPointer<Backdrop> _backdrop;

};

} // namespace MZGram::Material
