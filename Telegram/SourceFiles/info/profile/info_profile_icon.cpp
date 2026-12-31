/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/profile/info_profile_icon.h"

#include "mzgram/mzgram_material.h"
#include "mzgram/mzgram_material_settings.h"
#include "styles/style_info.h"
#include "styles/style_mzgram_material.h"

namespace Info {
namespace Profile {

FloatingIcon::FloatingIcon(
	RpWidget *parent,
	const style::icon &icon,
	QPoint position)
: FloatingIcon(parent, icon, position, Tag{}) {
}

FloatingIcon::FloatingIcon(
	RpWidget *parent,
	const style::icon &icon,
	QPoint position,
	const Tag &)
: RpWidget(parent)
, _icon(&icon)
, _point(position) {
	const auto right = _point.x() + _icon->width();
	const auto bottom = _point.y() + _icon->height();
	if (MZGram::Material::Enabled() && parent) {
		// The place is chosen when painting, now the page is not ready yet.
		const auto wide = st::mzMaterialRowIconLeft + _icon->width();
		parent->heightValue() | rpl::on_next([=](int height) {
			setGeometry(
				0,
				0,
				std::max(right, wide),
				std::max(bottom, height));
		}, lifetime());
	} else {
		setGeometry(QRect(0, 0, right, bottom));
	}
	setAttribute(Qt::WA_TransparentForMouseEvents);
}

// Icons of the rows on a page of cards, not the ones in boxes and lists of
// features, where the text keeps its own place.
bool FloatingIcon::alignedToRow() const {
	return (_point.x() >= st::infoSharedMediaButtonIconPosition.x())
		&& MZGram::Material::IsInSettingsPage(this);
}

void FloatingIcon::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto position = alignedToRow()
		? QPoint(
			st::mzMaterialRowIconLeft,
			(parentWidget()->height() - _icon->height()) / 2)
		: _point;
	_icon->paint(p, position, width());
}

} // namespace Profile
} // namespace Info
