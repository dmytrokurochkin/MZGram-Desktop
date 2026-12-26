/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_lyrics_view.h"

#include "mzgram/mzgram_player_controls.h"
#include "ui/painter.h"
#include "ui/power_saving.h"
#include "ui/ui_utility.h"
#include "styles/style_mzgram_player.h"
#include "styles/style_widgets.h"

#include <QtGui/QLinearGradient>
#include <QtGui/QTextOption>

namespace MZGram::Player {
namespace {

constexpr auto kActiveScale = 1.05;
constexpr auto kIdleOpacity = 0.48;
constexpr auto kOverOpacity = 0.72;
constexpr auto kPlainOpacity = 0.92;
constexpr auto kEmphasisSpeed = 9.; // Of the way per second.
constexpr auto kMaxExtrapolate = 2 * crl::time(1000);
constexpr auto kSmallShift = crl::time(200);
constexpr auto kFollowDelay = 3 * crl::time(1000);
constexpr auto kScrollDuration = crl::time(450);
constexpr auto kSmoothLines = 3; // Farther is an instant jump.
constexpr auto kBreathPeriod = crl::time(1600);
constexpr auto kSpinPeriod = crl::time(1100);

[[nodiscard]] bool Still() {
	return anim::Disabled() || PowerSaving::On(PowerSaving::kAnimations);
}

} // namespace

LyricsView::LyricsView(QWidget *parent, not_null<const Scheme*> scheme)
: RpWidget(parent)
, _scheme(scheme)
, _button(Ui::CreateChild<SchemeButton>(
	this,
	scheme,
	ButtonLook{
		.tone = ButtonLook::Tone::Outlined,
		.size = QSize(st::mzPlayerOfferHeight, st::mzPlayerOfferHeight),
		.radius = st::mzPlayerOfferHeight / 2,
		.activeRadius = st::mzPlayerOfferHeight / 2,
		.pressedRadius = st::mzPlayerSegmentInner,
	},
	Glyph::Lyrics)) {
	setMouseTracking(true);
	setFocusPolicy(Qt::StrongFocus);
	_button->hide();
	_button->setClickedCallback([=] {
		_buttonClicks.fire({});
	});
	_frame.init([=](crl::time now) {
		return frame(now);
	});
}

LyricsView::~LyricsView() = default;

void LyricsView::setMode(bool loading) {
	_lyrics = nullptr;
	_lines.clear();
	_source = _title = _text = QString();
	_loading = loading;
	_active = _over = _pressed = -1;
	_followFrom = 0;
	_scroll = 0.;
	_scrollAnimation.stop();
	_button->hide();
	setCursor(style::cur_default);
}

void LyricsView::showLyrics(
		std::shared_ptr<const Lyrics> lyrics,
		const QString &source) {
	if (_lyrics == lyrics && _source == source) {
		return;
	}
	setMode(false);
	_lyrics = std::move(lyrics);
	_source = source;
	relayout();
	scrollToActive(anim::type::instant);
	wake();
	update();
}

void LyricsView::showLoading(const QString &text) {
	setMode(true);
	_text = text;
	layoutMessage();
	wake();
	update();
}

void LyricsView::showMessage(
		const QString &title,
		const QString &text,
		const QString &button) {
	setMode(false);
	_title = title;
	_text = text;
	if (!button.isEmpty()) {
		_button->setText(button);
		_button->setAccessibleName(button);
		_button->setBodyWidth(
			_button->textWidth() + st::mzPlayerOfferHeight);
		_button->show();
	}
	layoutMessage();
	update();
}

void LyricsView::setPosition(
		crl::time position,
		bool playing,
		float64 speed) {
	const auto shown = this->position();
	const auto late = position - shown;
	_position = (playing && _playing && std::abs(late) < kSmallShift)
		? (shown + late / 4)
		: position;
	_positionAt = crl::now();
	_playing = playing;
	_speed = speed;
	wake();
}

crl::time LyricsView::position() const {
	return _playing
		? (_position + crl::time(_speed * std::clamp(
			crl::now() - _positionAt,
			crl::time(0),
			kMaxExtrapolate)))
		: _position;
}

void LyricsView::resizeEvent(QResizeEvent *e) {
	if (_lyrics) {
		relayout();
		scrollToActive(anim::type::instant);
	} else {
		layoutMessage();
	}
}

void LyricsView::showEvent(QShowEvent *e) {
	if (_lyrics) {
		scrollToActive(anim::type::instant);
	}
	wake();
}

void LyricsView::relayout() {
	_lines.clear();
	if (!_lyrics || width() <= 0) {
		return;
	}
	const auto &font = _lyrics->synced
		? st::mzPlayerLyricsFont
		: st::mzPlayerLyricsPlainFont;
	const auto skip = _lyrics->synced
		? st::mzPlayerLyricsSkip
		: st::mzPlayerLyricsPlainSkip;
	const auto available = width() - 2 * st::mzPlayerLyricsSide;
	const auto wrap = std::max(available / kActiveScale, 1.);
	auto top = _lyrics->synced
		? st::mzPlayerLyricsTop
		: st::mzPlayerLyricsPlainTop;
	_lines.reserve(_lyrics->lines.size());
	for (const auto &line : _lyrics->lines) {
		auto &added = _lines.emplace_back();
		added.top = top;
		added.height = font->height;
		if (!line.text.isEmpty()) {
			auto option = QTextOption();
			option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
			option.setTextDirection(line.text.isRightToLeft()
				? Qt::RightToLeft
				: Qt::LeftToRight);
			added.layout = std::make_unique<QTextLayout>(
				line.text,
				font->f);
			added.layout->setTextOption(option);
			added.layout->beginLayout();
			auto y = 0;
			while (true) {
				auto part = added.layout->createLine();
				if (!part.isValid()) {
					break;
				}
				part.setLineWidth(wrap);
				part.setPosition(QPointF(0., y));
				y += font->height;
			}
			added.layout->endLayout();
			added.height = std::max(y, added.height);
		}
		top += added.height + skip;
	}
	_contentHeight = top
		+ st::mzPlayerSmallFont->height
		+ st::mzPlayerLyricsPlainTop;
	_scroll = std::clamp(_scroll, 0., float64(scrollMax()));
}

int LyricsView::scrollMax() const {
	if (_lines.empty()) {
		return 0;
	}
	const auto last = _lyrics->synced
		? scrollFor(int(_lines.size()) - 1)
		: 0;
	return std::max({ _contentHeight - height(), last, 0 });
}

int LyricsView::scrollFor(int index) const {
	const auto offset = std::min(
		st::mzPlayerLyricsActiveTop,
		height() * 3 / 10);
	return std::max(_lines[index].top - offset, 0);
}

void LyricsView::scrollBy(float64 delta) {
	if (_lines.empty()) {
		return;
	}
	_scrollAnimation.stop();
	_followFrom = crl::now() + kFollowDelay;
	_scroll = std::clamp(_scroll + delta, 0., float64(scrollMax()));
	setOver(lineAt(mapFromGlobal(QCursor::pos())));
	wake();
	update();
}

void LyricsView::scrollToActive(anim::type animated) {
	if (!_lyrics || !_lyrics->synced || _lines.empty()) {
		return;
	}
	_active = _lyrics->indexAt(position());
	const auto from = _scroll;
	const auto till = float64((_active < 0) ? 0 : scrollFor(_active));
	if (animated == anim::type::instant || anim::Disabled()) {
		_scrollAnimation.stop();
		_scroll = till;
		update();
	} else if (from != till) {
		_scrollAnimation.start([=](float64 value) {
			_scroll = value;
			update();
		}, from, till, kScrollDuration, anim::easeOutCubic);
	}
}

void LyricsView::wake() {
	if (!isHidden() && !_frame.animating()) {
		_frameLast = 0;
		_frame.start();
	}
}

bool LyricsView::frame(crl::time now) {
	const auto passed = _frameLast ? (now - _frameLast) : crl::time();
	_frameLast = now;
	if (isHidden()) {
		return false;
	} else if (_loading) {
		update();
		return !anim::Disabled();
	} else if (!_lyrics || !_lyrics->synced || _lines.empty()) {
		return false;
	}
	const auto active = _lyrics->indexAt(position());
	const auto resumed = _followFrom && (crl::now() >= _followFrom);
	if (resumed) {
		_followFrom = 0;
	}
	if (_active != active || resumed) {
		const auto smooth = std::abs(active - _active) <= kSmoothLines;
		_active = active;
		if (!_followFrom) {
			scrollToActive((smooth || resumed)
				? anim::type::normal
				: anim::type::instant);
		}
	}
	const auto part = Still()
		? 1.
		: std::clamp(passed * kEmphasisSpeed / 1000., 0., 1.);
	auto settled = true;
	for (auto i = 0, count = int(_lines.size()); i != count; ++i) {
		auto &emphasis = _lines[i].emphasis;
		const auto target = (i == _active) ? 1. : 0.;
		if (emphasis != target) {
			emphasis += (target - emphasis) * part;
			if (std::abs(target - emphasis) < 0.01) {
				emphasis = target;
			} else {
				settled = false;
			}
		}
	}
	update();
	return _playing || !settled || _followFrom;
}

float64 LyricsView::edgeOpacity(float64 middle) const {
	const auto fade = float64(st::mzPlayerLyricsFade);
	return std::clamp(
		std::min(middle, height() - middle) / fade,
		0.,
		1.);
}

void LyricsView::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	if (_loading) {
		paintLoading(p);
		return;
	} else if (!_lyrics) {
		paintMessage(p);
		return;
	}
	const auto now = position();
	for (auto i = 0, count = int(_lines.size()); i != count; ++i) {
		const auto &line = _lines[i];
		const auto top = line.top - _scroll;
		if (top > height()) {
			break;
		} else if (top + line.height * kActiveScale < 0.) {
			continue;
		} else if (line.layout) {
			paintLine(p, i, now);
		} else if (_lyrics->synced) {
			paintPause(p, i, now);
		}
	}
	if (!_source.isEmpty() && !_lines.empty()) {
		const auto &font = st::mzPlayerSmallFont;
		const auto top = _lines.back().top
			+ _lines.back().height
			+ st::mzPlayerLyricsSkip
			- _scroll;
		p.setFont(font);
		p.setPen(ToColor(
			_scheme->onSurfaceVariant,
			edgeOpacity(top + font->height / 2.)));
		p.drawText(
			QRectF(
				st::mzPlayerLyricsSide,
				top,
				width() - 2 * st::mzPlayerLyricsSide,
				font->height),
			_source,
			style::RightToLeft() ? style::al_right : style::al_left);
	}
}

void LyricsView::paintLine(QPainter &p, int index, crl::time position) {
	const auto &line = _lines[index];
	const auto &data = _lyrics->lines[index];
	const auto synced = _lyrics->synced;
	const auto rtl = data.text.isRightToLeft();
	const auto idle = !synced
		? kPlainOpacity
		: (index == _over)
		? kOverOpacity
		: kIdleOpacity;
	const auto full = idle + (1. - idle) * line.emphasis;
	const auto scale = 1. + (kActiveScale - 1.) * line.emphasis;
	const auto top = line.top - _scroll;
	const auto active = synced && (index == _active);
	const auto words = active && !data.words.empty();
	const auto cursor = words ? _lyrics->wordCursor(index, position) : 0.;
	const auto progress = (active && !words)
		? _lyrics->lineProgress(index, position)
		: 0.;
	const auto color = [&](float64 opacity) {
		return ToColor(_scheme->onSurface, opacity);
	};

	p.save();
	p.translate(
		rtl ? (width() - st::mzPlayerLyricsSide) : st::mzPlayerLyricsSide,
		top);
	p.scale(scale, scale);
	if (rtl) {
		p.translate(
			-(width() - 2 * st::mzPlayerLyricsSide) / kActiveScale,
			0.);
	}
	const auto feather = float64(st::mzPlayerLyricsFeather);
	for (auto i = 0, count = line.layout->lineCount(); i != count; ++i) {
		const auto part = line.layout->lineAt(i);
		const auto y = part.y();
		const auto h = part.height();
		const auto shown = edgeOpacity(top + (y + h / 2.) * scale);
		if (shown <= 0.) {
			continue;
		}
		const auto bright = color(full * shown);
		const auto dim = color(idle * shown);
		if (words) {
			const auto from = part.textStart();
			const auto till = from + part.textLength();
			if (cursor >= till) {
				p.setPen(bright);
			} else if (cursor <= from) {
				p.setPen(dim);
			} else {
				const auto whole = int(cursor);
				const auto x1 = part.cursorToX(whole);
				const auto x2 = part.cursorToX(std::min(whole + 1, till));
				const auto x = x1 + (x2 - x1) * (cursor - whole);
				auto gradient = QLinearGradient(
					QPointF(x - feather / 2., 0.),
					QPointF(x + feather / 2., 0.));
				gradient.setColorAt(0., rtl ? dim : bright);
				gradient.setColorAt(1., rtl ? bright : dim);
				p.setPen(QPen(QBrush(gradient), 0));
			}
		} else if (active) {
			// The whole line fills from the top to the bottom.
			const auto soft = line.height * 0.2;
			const auto edge = (line.height + soft) * progress - soft;
			auto gradient = QLinearGradient(
				QPointF(0., edge),
				QPointF(0., edge + soft));
			gradient.setColorAt(0., bright);
			gradient.setColorAt(1., dim);
			p.setPen(QPen(QBrush(gradient), 0));
		} else {
			p.setPen(bright);
		}
		part.draw(&p, QPointF());
	}
	p.restore();
}

void LyricsView::paintPause(QPainter &p, int index, crl::time position) {
	const auto &line = _lines[index];
	const auto shown = line.emphasis
		* edgeOpacity(line.top - _scroll + line.height / 2.);
	if (shown <= 0.) {
		return;
	}
	const auto lit = _lyrics->lineProgress(index, position) * 3.;
	const auto breath = Still()
		? 1.
		: (1. + 0.06 * std::sin(
			2. * M_PI * (crl::now() % kBreathPeriod) / kBreathPeriod));
	const auto size = line.height * 0.3;
	p.setPen(Qt::NoPen);
	for (auto i = 0; i != 3; ++i) {
		const auto part = std::clamp(lit - i, 0., 1.);
		const auto x = st::mzPlayerLyricsSide
			+ size / 2.
			+ i * size * 1.55;
		p.setBrush(ToColor(
			_scheme->onSurface,
			shown * (0.35 + 0.65 * part)));
		p.drawEllipse(
			QPointF(
				style::RightToLeft() ? (width() - x) : x,
				line.top - _scroll + line.height / 2.),
			size * breath / 2.,
			size * breath / 2.);
	}
}

void LyricsView::layoutMessage() {
	const auto available = std::clamp(
		width() - 2 * st::mzPlayerLyricsSide,
		1,
		st::mzPlayerOfferWidth);
	const auto measure = [&](const style::font &font, const QString &text) {
		return text.isEmpty()
			? 0
			: QFontMetrics(font->f).boundingRect(
				QRect(0, 0, available, height() + 1),
				Qt::AlignHCenter | Qt::TextWordWrap,
				text).height();
	};
	const auto skip = st::mzPlayerOfferSkip;
	const auto tile = _loading ? st::mzPlayerSpinner : st::mzPlayerOfferTile;
	const auto title = measure(st::mzPlayerOfferTitleFont, _title);
	const auto text = measure(st::mzPlayerSegmentFont, _text);
	const auto button = _button->isHidden() ? 0 : _button->height();
	const auto full = tile
		+ (title ? (skip + title) : 0)
		+ (text ? (skip / 2 + text) : 0)
		+ (button ? (skip + button) : 0);
	const auto left = (width() - available) / 2;
	auto top = std::max((height() - full) / 2, 0);
	_tile = QRect((width() - tile) / 2, top, tile, tile);
	top += tile;
	_titleRect = QRect(left, top + skip, available, title);
	top += title ? (skip + title) : 0;
	_textRect = QRect(left, top + skip / 2, available, text);
	top += text ? (skip / 2 + text) : 0;
	_button->move((width() - _button->width()) / 2, top + skip);
}

void LyricsView::paintMessage(QPainter &p) {
	if (_title.isEmpty() && _text.isEmpty()) {
		return;
	}
	const auto flags = int(Qt::AlignHCenter | Qt::TextWordWrap);
	const auto radius = _tile.width() * 11 / 32.;
	p.setPen(Qt::NoPen);
	p.setBrush(ToColor(_scheme->secondaryContainer));
	p.drawRoundedRect(_tile, radius, radius);
	const auto glyph = _tile.width() * 7 / 16.;
	PaintGlyph(p, Glyph::Note, QRectF(
		_tile.x() + (_tile.width() - glyph) / 2.,
		_tile.y() + (_tile.height() - glyph) / 2.,
		glyph,
		glyph), ToColor(_scheme->onSecondaryContainer));
	p.setPen(ToColor(_scheme->onSurface));
	p.setFont(st::mzPlayerOfferTitleFont);
	p.drawText(_titleRect, flags, _title);
	p.setPen(ToColor(_scheme->onSurfaceVariant));
	p.setFont(st::mzPlayerSegmentFont);
	p.drawText(_textRect, flags, _text);
}

void LyricsView::paintLoading(QPainter &p) {
	const auto line = float64(st::mzPlayerLine);
	const auto turn = anim::Disabled()
		? 0.
		: ((crl::now() % kSpinPeriod) / float64(kSpinPeriod));
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(
		ToColor(_scheme->primary),
		line,
		Qt::SolidLine,
		Qt::RoundCap));
	p.drawArc(
		QRectF(_tile).marginsRemoved({ line, line, line, line }),
		-int(turn * 360 * 16),
		270 * 16);
	p.setPen(ToColor(_scheme->onSurfaceVariant));
	p.setFont(st::mzPlayerSegmentFont);
	p.drawText(_textRect, int(Qt::AlignHCenter | Qt::TextWordWrap), _text);
}

int LyricsView::lineAt(QPoint point) const {
	if (!_lyrics || !_lyrics->synced || !rect().contains(point)) {
		return -1;
	}
	const auto y = point.y() + _scroll;
	const auto half = st::mzPlayerLyricsSkip / 2;
	for (auto i = 0, count = int(_lines.size()); i != count; ++i) {
		const auto &line = _lines[i];
		if (y < line.top - half) {
			break;
		} else if (y < line.top + line.height + half) {
			return line.layout ? i : -1;
		}
	}
	return -1;
}

void LyricsView::setOver(int index) {
	if (_over != index) {
		_over = index;
		setCursor((index >= 0) ? style::cur_pointer : style::cur_default);
		update();
	}
}

void LyricsView::wheelEvent(QWheelEvent *e) {
	e->accept();
	scrollBy(-Ui::ScrollDeltaF(e).y());
}

void LyricsView::mouseMoveEvent(QMouseEvent *e) {
	setOver(lineAt(e->pos()));
}

void LyricsView::mousePressEvent(QMouseEvent *e) {
	_pressed = (e->button() == Qt::LeftButton) ? lineAt(e->pos()) : -1;
}

void LyricsView::mouseReleaseEvent(QMouseEvent *e) {
	const auto pressed = std::exchange(_pressed, -1);
	if (pressed >= 0 && pressed == lineAt(e->pos())) {
		_followFrom = 0;
		_seekRequests.fire_copy(_lyrics->lines[pressed].time);
	}
}

void LyricsView::leaveEventHook(QEvent *e) {
	setOver(-1);
	return RpWidget::leaveEventHook(e);
}

void LyricsView::keyPressEvent(QKeyEvent *e) {
	const auto line = float64(st::mzPlayerRowHeight);
	switch (e->key()) {
	case Qt::Key_Up: scrollBy(-line); break;
	case Qt::Key_Down: scrollBy(line); break;
	case Qt::Key_PageUp: scrollBy(-height() * 0.8); break;
	case Qt::Key_PageDown: scrollBy(height() * 0.8); break;
	default: e->ignore();
	}
}

} // namespace MZGram::Player
