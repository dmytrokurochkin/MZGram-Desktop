/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_controls.h"

#include "ui/painter.h"
#include "ui/power_saving.h"
#include "styles/style_mzgram_player.h"
#include "styles/style_widgets.h"

#include <QtGui/QPainterPath>
#include <QtSvg/QSvgRenderer>

#include <array>

namespace MZGram::Player {
namespace {

constexpr auto kMorphDuration = crl::time(180);
constexpr auto kOverOpacity = 0.08;
constexpr auto kDownOpacity = 0.14;
constexpr auto kUnavailableOpacity = 0.38;

[[nodiscard]] float64 Mix(float64 from, float64 till, float64 progress) {
	return from + (till - from) * progress;
}

struct GlyphPath {
	const char *path = nullptr;
	bool fill = false;
};

// On a 24x24 grid, the same as in the player of MZGram for Android.
[[nodiscard]] GlyphPath PathFor(Glyph glyph) {
	switch (glyph) {
	case Glyph::ChevronDown: return { "M6 9l6 6 6-6" };
	case Glyph::More: return {
		"M10.2 5a1.8 1.8 0 1 0 3.6 0a1.8 1.8 0 1 0-3.6 0z"
		"M10.2 12a1.8 1.8 0 1 0 3.6 0a1.8 1.8 0 1 0-3.6 0z"
		"M10.2 19a1.8 1.8 0 1 0 3.6 0a1.8 1.8 0 1 0-3.6 0z", true };
	case Glyph::Shuffle: return {
		"M16 4h4v4M4 20L20 4M20 16v4h-4M14.5 14.5L20 20M4 4l5 5" };
	case Glyph::Reverse: return {
		"M7 4v16M3 16l4 4 4-4M13 6h8M13 11h6M13 16h4" };
	case Glyph::Repeat: return {
		"M17 2l3 3-3 3M4 11V9a4 4 0 0 1 4-4h12"
		"M7 22l-3-3 3-3M20 13v2a4 4 0 0 1-4 4H4" };
	case Glyph::Previous: return {
		"M6.2 5.5h.2a1.2 1.2 0 0 1 1.2 1.2v10.6a1.2 1.2 0 0 1-1.2 1.2h-.2"
		"a1.2 1.2 0 0 1-1.2-1.2V6.7a1.2 1.2 0 0 1 1.2-1.2z"
		"M19 6.6v10.8a1 1 0 0 1-1.55.84l-8.1-5.4a1 1 0 0 1 0-1.68"
		"l8.1-5.4A1 1 0 0 1 19 6.6z", true };
	case Glyph::Next: return {
		"M17.6 5.5h.2a1.2 1.2 0 0 1 1.2 1.2v10.6a1.2 1.2 0 0 1-1.2 1.2h-.2"
		"a1.2 1.2 0 0 1-1.2-1.2V6.7a1.2 1.2 0 0 1 1.2-1.2z"
		"M5 6.6v10.8a1 1 0 0 0 1.55.84l8.1-5.4a1 1 0 0 0 0-1.68"
		"l-8.1-5.4A1 1 0 0 0 5 6.6z", true };
	case Glyph::Play: return {
		"M8 5.8v12.4a1 1 0 0 0 1.54.84l9.6-6.2a1 1 0 0 0 0-1.68"
		"l-9.6-6.2A1 1 0 0 0 8 5.8z", true };
	case Glyph::Pause: return {
		"M7.6 5h1.4a1.6 1.6 0 0 1 1.6 1.6v10.8a1.6 1.6 0 0 1-1.6 1.6H7.6"
		"a1.6 1.6 0 0 1-1.6-1.6V6.6a1.6 1.6 0 0 1 1.6-1.6z"
		"M15 5h1.4a1.6 1.6 0 0 1 1.6 1.6v10.8a1.6 1.6 0 0 1-1.6 1.6H15"
		"a1.6 1.6 0 0 1-1.6-1.6V6.6a1.6 1.6 0 0 1 1.6-1.6z", true };
	case Glyph::Close: return { "M6 6l12 12M18 6L6 18" };
	case Glyph::Speed: return {
		"M12 14l3.5-3.5M4.6 18a8.5 8.5 0 1 1 14.8 0" };
	case Glyph::Lyrics: return { "M4 6h12M4 11h16M4 16h9" };
	case Glyph::Queue: return { "M4 6h12M4 11h12M4 16h7M15 14v6l5-3z" };
	case Glyph::Note: return {
		"M9 17V5l11-2v12"
		"M4 17a2.5 2.5 0 1 0 5 0a2.5 2.5 0 1 0-5 0z"
		"M15 15a2.5 2.5 0 1 0 5 0a2.5 2.5 0 1 0-5 0z" };
	case Glyph::Info: return {
		"M12 3a9 9 0 1 0 0 18a9 9 0 1 0 0-18zM12 11v5.5M12 7.5v.01" };
	case Glyph::Volume: return {
		"M4 9.5v5h3.5l4.5 4v-13l-4.5 4z"
		"M15.5 9a4.2 4.2 0 0 1 0 6M18 6.5a8 8 0 0 1 0 11" };
	case Glyph::VolumeOff: return {
		"M4 9.5v5h3.5l4.5 4v-13l-4.5 4zM16 9.5l5 5M21 9.5l-5 5" };
	case Glyph::Sort: return { "M4 7h16M4 12h16M4 17h16" };
	case Glyph::Refresh: return {
		"M20 11a8 8 0 0 0-14.9-4M4 4v4h4M4 13a8 8 0 0 0 14.9 4M20 20v-4h-4" };
	case Glyph::Back: return { "M15 6l-6 6 6 6" };
	case Glyph::Star: return {
		"M12 4l2.5 5.2 5.7.8-4.1 4 1 5.7L12 17l-5.1 2.7 1-5.7-4.1-4"
		" 5.7-.8z" };
	case Glyph::StarFilled: return {
		"M12 3l2.9 5.9 6.5.9-4.7 4.6 1.1 6.5L12 17.9l-5.8 3 1.1-6.5"
		"-4.7-4.6 6.5-.9z", true };
	case Glyph::Download: return { "M12 4v11M7.5 10.5l4.5 4.5 4.5-4.5M5 20h14" };
	case Glyph::Done: return { "M5 12.5l4.5 4.5L19 7.5" };
	}
	Unexpected("Glyph in PathFor.");
}

[[nodiscard]] QImage GlyphMask(Glyph glyph, int side) {
	static auto cache = base::flat_map<std::pair<int, int>, QImage>();
	const auto key = std::pair(int(glyph), side);
	if (const auto i = cache.find(key); i != end(cache)) {
		return i->second;
	}
	const auto path = PathFor(glyph);
	const QByteArray content = QByteArray(
		"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\">"
		"<path d=\"") + path.path + (path.fill
			? "\" fill=\"#ffffff\"/></svg>"
			: "\" fill=\"none\" stroke=\"#ffffff\" stroke-width=\"2\""
			" stroke-linecap=\"round\" stroke-linejoin=\"round\"/></svg>");
	auto result = QImage(
		QSize(side, side),
		QImage::Format_ARGB32_Premultiplied);
	result.fill(Qt::transparent);
	{
		auto renderer = QSvgRenderer(content);
		auto p = QPainter(&result);
		renderer.render(&p, QRectF(0, 0, side, side));
	}
	return cache.emplace(key, std::move(result)).first->second;
}

} // namespace

QColor ToColor(Argb color) {
	return QColor(
		int((color >> 16) & 0xFF),
		int((color >> 8) & 0xFF),
		int(color & 0xFF));
}

QColor ToColor(Argb color, float64 opacity) {
	auto result = ToColor(color);
	result.setAlphaF(std::clamp(opacity, 0., 1.));
	return result;
}

void PaintGlyph(QPainter &p, Glyph glyph, QRectF rect, QColor color) {
	const auto side = int(base::SafeRound(
		rect.width() * style::DevicePixelRatio()));
	if (side <= 0) {
		return;
	}
	auto image = GlyphMask(glyph, side);
	{
		auto q = QPainter(&image);
		q.setCompositionMode(QPainter::CompositionMode_SourceIn);
		q.fillRect(image.rect(), color);
	}
	auto hq = PainterHighQualityEnabler(p);
	p.drawImage(rect, image);
}

QPainterPath RoundedPath(QRectF rect, float64 left, float64 right) {
	const auto limit = std::min(rect.width(), rect.height()) / 2.;
	const auto l = std::min(left, limit);
	const auto r = std::min(right, limit);
	auto result = QPainterPath();
	result.moveTo(rect.left() + l, rect.top());
	result.lineTo(rect.right() - r, rect.top());
	result.arcTo(rect.right() - 2 * r, rect.top(), 2 * r, 2 * r, 90, -90);
	result.lineTo(rect.right(), rect.bottom() - r);
	result.arcTo(
		rect.right() - 2 * r,
		rect.bottom() - 2 * r,
		2 * r,
		2 * r,
		0,
		-90);
	result.lineTo(rect.left() + l, rect.bottom());
	result.arcTo(
		rect.left(),
		rect.bottom() - 2 * l,
		2 * l,
		2 * l,
		270,
		-90);
	result.lineTo(rect.left(), rect.top() + l);
	result.arcTo(rect.left(), rect.top(), 2 * l, 2 * l, 180, -90);
	result.closeSubpath();
	return result;
}

SchemeButton::SchemeButton(
	QWidget *parent,
	not_null<const Scheme*> scheme,
	ButtonLook look,
	Glyph glyph)
: AbstractButton(parent)
, _scheme(scheme)
, _glyph(glyph)
, _glyphWas(glyph) {
	setLook(look);
}

void SchemeButton::setLook(ButtonLook look) {
	_look = look;
	setBodyWidth(look.size.width());
	update();
}

void SchemeButton::setBodyWidth(int width) {
	_look.size.setWidth(width);
	resize(width + _look.pressedGrow, _look.size.height());
}

void SchemeButton::animate(Ui::Animations::Simple &animation, bool now) {
	animation.start(
		[=] { update(); },
		now ? 0. : 1.,
		now ? 1. : 0.,
		kMorphDuration,
		anim::easeOutCubic);
}

void SchemeButton::setGlyph(Glyph glyph) {
	if (_glyph != glyph) {
		_glyphWas = std::exchange(_glyph, glyph);
		animate(_glyphAnimation, true);
	}
}

void SchemeButton::setActive(bool active) {
	if (_active != active) {
		_active = active;
		animate(_activeAnimation, _active);
	}
}

void SchemeButton::setAvailable(bool available) {
	if (_available != available) {
		_available = available;
		setPointerCursor(available);
		update();
	}
}

void SchemeButton::setBadge(const QString &badge) {
	if (_badge != badge) {
		_badge = badge;
		update();
	}
}

void SchemeButton::setText(const QString &text) {
	if (_text != text) {
		_text = text;
		update();
	}
}

int SchemeButton::textWidth() const {
	return st::mzPlayerSegmentFont->width(_text);
}

void SchemeButton::setJoined(bool left, bool right) {
	_joinedLeft = left;
	_joinedRight = right;
	update();
}

void SchemeButton::onStateChanged(State was, StateChangeSource source) {
	const auto wasOver = bool(was & StateFlag::Over);
	const auto wasDown = bool(was & StateFlag::Down);
	if (wasOver != isOver()) {
		animate(_overAnimation, isOver());
	}
	if (wasDown != isDown()) {
		animate(_downAnimation, isDown());
	}
}

void SchemeButton::paintEvent(QPaintEvent *e) {
	using Tone = ButtonLook::Tone;

	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	const auto over = _overAnimation.value(isOver() ? 1. : 0.);
	const auto down = _downAnimation.value(isDown() ? 1. : 0.);
	const auto active = _activeAnimation.value(_active ? 1. : 0.);

	const auto &s = *_scheme;
	const auto container = (_look.tone == Tone::Primary)
		? s.primary
		: (_look.tone == Tone::Container)
		? s.primaryContainer
		: s.secondaryContainer;
	const auto plain = (_look.tone == Tone::Outlined)
		? s.primary
		: s.onSurfaceVariant;
	const auto solid = (_look.tone == Tone::Primary)
		|| (_look.tone == Tone::Container);
	const auto mixed = [&](Argb from, Argb till) {
		return QColor::fromRgb(anim::color(
			ToColor(from),
			ToColor(till),
			active).rgb());
	};
	const auto fg = (_look.tone == Tone::Primary)
		? ToColor(s.onPrimary)
		: (_look.tone == Tone::Container)
		? ToColor(s.onPrimaryContainer)
		: mixed(plain, s.onSecondaryContainer);

	const auto grow = _look.pressedGrow * down;
	const auto body = QRectF(
		(width() - _look.size.width() - grow) / 2.,
		0.,
		_look.size.width() + grow,
		height());
	const auto radius = Mix(
		Mix(_look.radius, _look.activeRadius, active),
		_look.pressedRadius,
		down);
	const auto inner = Mix(st::mzPlayerSegmentInner, radius, active);
	const auto left = _joinedLeft ? inner : radius;
	const auto right = _joinedRight ? inner : radius;
	const auto line = float64(st::lineWidth);
	const auto path = RoundedPath(
		(_look.tone == Tone::Outlined)
			? body.marginsRemoved({ line, line, line, line })
			: body,
		style::RightToLeft() ? right : left,
		style::RightToLeft() ? left : right);

	p.setPen(Qt::NoPen);
	if (solid) {
		p.fillPath(path, ToColor(container));
	} else if (_look.tone == Tone::Segment) {
		p.fillPath(path, mixed(s.surfaceHigh, container));
	} else if (_look.tone == Tone::Outlined) {
		p.strokePath(path, QPen(ToColor(s.outlineVariant), line));
	} else if (active > 0.) {
		p.fillPath(path, ToColor(container, active));
	}
	const auto light = _available
		? (over * kOverOpacity + down * (kDownOpacity - kOverOpacity))
		: 0.;
	if (light > 0.) {
		auto color = fg;
		color.setAlphaF(light);
		p.fillPath(path, color);
	}

	if (!_available) {
		p.setOpacity(kUnavailableOpacity);
	}
	const auto glyph = float64(_look.glyph);
	const auto &font = st::mzPlayerSegmentFont;
	const auto skip = (glyph > 0. && !_text.isEmpty())
		? st::mzPlayerSegmentSkip
		: 0;
	const auto available = _text.isEmpty()
		? 0
		: std::max(
			int(body.width() - glyph - skip) - 2 * st::mzPlayerSegmentSkip,
			0);
	const auto text = (_text.isEmpty() || available < font->width(u"..."_q))
		? QString()
		: font->elided(_text, available);
	const auto full = text.isEmpty()
		? glyph
		: (glyph + skip + font->width(text));
	const auto from = body.center().x() - full / 2.;
	const auto rtl = style::RightToLeft();
	if (glyph > 0.) {
		const auto center = QPointF(
			rtl ? (from + full - glyph / 2.) : (from + glyph / 2.),
			height() / 2.);
		const auto paint = [&](Glyph what, float64 shown) {
			if (shown <= 0.) {
				return;
			}
			const auto side = glyph * Mix(0.6, 1., shown);
			auto color = fg;
			color.setAlphaF(shown);
			PaintGlyph(p, what, QRectF(
				center.x() - side / 2.,
				center.y() - side / 2.,
				side,
				side), color);
		};
		const auto changed = _glyphAnimation.value(1.);
		paint(_glyphWas, (_glyphWas == _glyph) ? 0. : (1. - changed));
		paint(_glyph, changed);
		if (!_badge.isEmpty()) {
			const auto &small = st::mzPlayerBadgeFont;
			const auto size = float64(small->height);
			const auto badge = QRectF(
				center.x() + glyph / 2. - size / 2.,
				center.y() - glyph / 2. - size / 2.,
				size,
				size);
			p.setPen(Qt::NoPen);
			p.setBrush(ToColor(s.primary));
			p.drawEllipse(badge);
			p.setPen(ToColor(s.onPrimary));
			p.setFont(small);
			p.drawText(badge, _badge, style::al_center);
		}
	}
	if (!text.isEmpty()) {
		p.setPen(fg);
		p.setFont(font);
		p.drawText(
			QPointF(
				rtl ? from : (from + glyph + skip),
				(height() - font->height) / 2. + font->ascent),
			text);
	}
	if (hasFocus()) {
		p.setOpacity(1.);
		p.strokePath(
			path,
			QPen(ToColor(s.primary, 0.7), st::mzPlayerFocusLine));
	}
}

SchemeLine::SchemeLine(
	QWidget *parent,
	not_null<const Scheme*> scheme,
	Type type)
: ContinuousSlider(parent)
, _scheme(scheme)
, _type(type) {
	setCursor(style::cur_pointer);
	_waveAnimation.init([=](crl::time now) {
		return waveStep(now);
	});
}

void SchemeLine::setPlaying(bool playing) {
	if (_playing != playing) {
		_playing = playing;
		refreshWave();
	}
}

void SchemeLine::setBubble(const QString &text) {
	if (!text.isEmpty()) {
		_bubble = text;
	}
	const auto shown = !text.isEmpty();
	if (_bubbleShown != shown) {
		_bubbleShown = shown;
		_bubbleAnimation.start(
			[=] { update(); },
			shown ? 0. : 1.,
			shown ? 1. : 0.,
			kMorphDuration);
	}
	update();
}

float64 SchemeLine::waveTarget() const {
	return (_playing && !anim::Disabled())
		? float64(st::mzPlayerWave)
		: 0.;
}

void SchemeLine::refreshWave() {
	if (!_waveAnimation.animating()
		&& (waveTarget() > 0. || _wave.amplitude > 0.)) {
		_waveLast = 0;
		_waveAnimation.start();
	}
}

bool SchemeLine::waveStep(crl::time now) {
	const auto passed = _waveLast ? (now - _waveLast) : crl::time();
	_waveLast = now;
	const auto target = PowerSaving::On(PowerSaving::kAnimations)
		? 0.
		: waveTarget();
	_wave = AdvanceWave(_wave, target, passed / 1000.);
	update();
	return (target > 0.) || (_wave.amplitude > 0.);
}

QSize SchemeLine::getSeekDecreaseSize() const {
	const auto side = (_type == Type::Seek)
		? st::mzPlayerLineThumb
		: st::mzPlayerVolumeThumb;
	return QSize(side, side);
}

float64 SchemeLine::getOverDuration() const {
	return st::mzPlayerSeekDuration;
}

void SchemeLine::mousePressEvent(QMouseEvent *e) {
	// Above the line there is only the place for the time.
	if (_type == Type::Seek
		&& e->pos().y() < height() - st::mzPlayerLineHeight) {
		e->ignore();
		return;
	}
	ContinuousSlider::mousePressEvent(e);
}

void SchemeLine::focusInEvent(QFocusEvent *e) {
	update();
}

void SchemeLine::focusOutEvent(QFocusEvent *e) {
	update();
}

void SchemeLine::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	if (_type == Type::Volume) {
		paintVolume(p);
	} else {
		paintSeek(p);
	}
}

void SchemeLine::paintVolume(QPainter &p) {
	const auto dot = st::mzPlayerVolumeThumb / 2.;
	const auto line = float64(st::mzPlayerLine);
	const auto middle = height() / 2.;
	const auto length = std::max(width() - 2. * dot, 0.);
	const auto value = length * std::clamp(getCurrentValue(), 0., 1.);
	const auto pen = [&](Argb color) {
		return QPen(ToColor(color), line, Qt::SolidLine, Qt::RoundCap);
	};
	p.setPen(pen(_scheme->secondaryContainer));
	p.drawLine(QPointF(dot, middle), QPointF(dot + length, middle));
	if (value > 0.) {
		p.setPen(pen(_scheme->primary));
		p.drawLine(QPointF(dot, middle), QPointF(dot + value, middle));
	}
	const auto shown = hasFocus() ? 1. : getCurrentOverFactor();
	const auto radius = Mix(line, dot, shown);
	p.setPen(Qt::NoPen);
	p.setBrush(ToColor(_scheme->primary));
	p.drawEllipse(QPointF(dot + value, middle), radius, radius);
}

void SchemeLine::paintSeek(QPainter &p) {
	const auto line = float64(st::mzPlayerLine);
	const auto thumb = float64(st::mzPlayerLineThumb);
	const auto gap = float64(st::mzPlayerLineGap);
	const auto middle = height() - st::mzPlayerLineHeight / 2.;
	const auto side = thumb / 2.;
	const auto length = std::max(width() - 2. * side, 0.);
	const auto center = side
		+ length * std::clamp(getCurrentValue(), 0., 1.);
	const auto pen = [&](Argb color) {
		return QPen(
			ToColor(color),
			line,
			Qt::SolidLine,
			Qt::RoundCap,
			Qt::RoundJoin);
	};

	const auto restFrom = center + thumb / 2. + gap + line / 2.;
	const auto restTill = width() - line / 2.;
	p.setBrush(Qt::NoBrush);
	if (restFrom < restTill) {
		p.setPen(pen(_scheme->secondaryContainer));
		p.drawLine(QPointF(restFrom, middle), QPointF(restTill, middle));
		p.setPen(Qt::NoPen);
		p.setBrush(ToColor(_scheme->primary));
		p.drawEllipse(QPointF(restTill, middle), line / 2., line / 2.);
		p.setBrush(Qt::NoBrush);
	}

	const auto from = line / 2.;
	const auto played = center - thumb / 2. - gap - line / 2. - from;
	if (played > 0.) {
		p.setPen(pen(_scheme->primary));
		const auto scale = style::ConvertScaleExact(1.);
		const auto step = float64(st::mzPlayerSeekStep);
		const auto fade = st::mzPlayerWaveFade / scale;
		auto path = QPainterPath(QPointF(from, middle));
		if (_wave.amplitude > 0.) {
			for (auto x = step; x < played; x += step) {
				path.lineTo(from + x, middle + WaveOffset(
					x / scale,
					played / scale,
					_wave.phase,
					_wave.amplitude,
					fade));
			}
		}
		path.lineTo(from + played, middle);
		p.drawPath(path);
	}

	const auto shown = (hasFocus() || isChanging())
		? 1.
		: getCurrentOverFactor();
	const auto pill = QSizeF(
		isChanging() ? (thumb * 0.6) : thumb,
		Mix(st::mzPlayerLineThumbHeight, st::mzPlayerLineHeight, shown));
	p.setPen(Qt::NoPen);
	p.setBrush(ToColor(isDisabled()
		? _scheme->onSurfaceVariant
		: _scheme->primary));
	p.drawRoundedRect(
		QRectF(
			center - pill.width() / 2.,
			middle - pill.height() / 2.,
			pill.width(),
			pill.height()),
		pill.width() / 2.,
		pill.width() / 2.);
	paintBubble(p, center);
}

void SchemeLine::paintBubble(QPainter &p, float64 center) {
	const auto shown = _bubbleAnimation.value(_bubbleShown ? 1. : 0.);
	if (shown <= 0. || _bubble.isEmpty()) {
		return;
	}
	const auto &font = st::mzPlayerSegmentFont;
	const auto h = float64(st::mzPlayerBubbleHeight);
	const auto w = std::max(font->width(_bubble) + h, 1.5 * h);
	const auto rect = QRectF(
		std::clamp(center - w / 2., 0., std::max(width() - w, 0.)),
		(1. - shown) * h / 4.,
		w,
		h);
	p.setOpacity(shown);
	p.setPen(Qt::NoPen);
	p.setBrush(ToColor(_scheme->primaryContainer));
	p.drawRoundedRect(rect, h / 2., h / 2.);
	p.setPen(ToColor(_scheme->onPrimaryContainer));
	p.setFont(font);
	p.drawText(rect, _bubble, style::al_center);
	p.setOpacity(1.);
}

} // namespace MZGram::Player
