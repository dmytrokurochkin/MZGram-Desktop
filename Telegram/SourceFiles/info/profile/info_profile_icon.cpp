/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/profile/info_profile_icon.h"

#include "mzgram/mzgram_material.h"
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
, _point(MZGram::Material::Enabled()
	? QPoint(st::mzMaterialRowIconLeft, position.y())
	: position) {
	if (MZGram::Material::Enabled() && parent) {
		const auto sync = [=] {
			const auto h = std::max(parent->height(), _icon->height());
			_point.setY((h - _icon->height()) / 2);
			setGeometry(QRect(0, 0, _point.x() + _icon->width(), h));
		};
		parent->heightValue() | rpl::on_next(sync, lifetime());
		sync();
	} else {
		setGeometry(QRect(
			QPoint(0, 0),
			QSize(_point.x() + _icon->width(), _point.y() + _icon->height())));
	}
	setAttribute(Qt::WA_TransparentForMouseEvents);
}

void FloatingIcon::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	_icon->paint(p, _point, width());
}

} // namespace Profile
} // namespace Info
