/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/timer.h"
#include "mzgram/mzgram_player_rules.h"
#include "mzgram/mzgram_player_scheme.h"
#include "ui/abstract_button.h"
#include "ui/effects/animations.h"
#include "ui/widgets/continuous_sliders.h"

namespace MZGram::Player {

// The buttons and the lines of the open player. They are painted with the
// scheme made from the cover, so its owner repaints them when it changes.

[[nodiscard]] QColor ToColor(Argb color);
[[nodiscard]] QColor ToColor(Argb color, float64 opacity);

enum class Glyph {
	ChevronDown,
	More,
	Shuffle,
	Reverse,
	Repeat,
	Previous,
	Next,
	Play,
	Pause,
	Close,
	Speed,
	Lyrics,
	Queue,
	Note,
	Info,
	Volume,
	VolumeOff,
	Sort,
	Refresh,
	Back,
	Star,
	StarFilled,
	Download,
	Done,
};
void PaintGlyph(QPainter &p, Glyph glyph, QRectF rect, QColor color);

// A rectangle with one radius on the left and another on the right.
[[nodiscard]] QPainterPath RoundedPath(
	QRectF rect,
	float64 left,
	float64 right);

struct ButtonLook {
	enum class Tone {
		Primary,
		Container,
		Plain,
		Segment, // One of the joined buttons, with a text.
		Outlined, // Only a text.
	};
	Tone tone = Tone::Plain;
	QSize size;
	int glyph = 0;
	int radius = 0;
	int activeRadius = 0;
	int pressedRadius = 0;
	int pressedGrow = 0; // Becomes that wider while pressed.
};

// A button that changes its shape while it is pressed or active.
class SchemeButton final : public Ui::AbstractButton {
public:
	SchemeButton(
		QWidget *parent,
		not_null<const Scheme*> scheme,
		ButtonLook look,
		Glyph glyph);

	void setLook(ButtonLook look);
	void setGlyph(Glyph glyph);
	void setActive(bool active);
	void setAvailable(bool available);
	void setBadge(const QString &badge);
	void setText(const QString &text);
	[[nodiscard]] const QString &text() const {
		return _text;
	}
	[[nodiscard]] int textWidth() const;
	// The sides of a joined button that are next to another one.
	void setJoined(bool left, bool right);
	void setBodyWidth(int width);

protected:
	void paintEvent(QPaintEvent *e) override;
	void onStateChanged(State was, StateChangeSource source) override;

private:
	void animate(Ui::Animations::Simple &animation, bool now);

	const not_null<const Scheme*> _scheme;
	ButtonLook _look;
	Glyph _glyph = Glyph::Play;
	Glyph _glyphWas = Glyph::Play;
	QString _badge;
	QString _text;
	bool _active = false;
	bool _available = true;
	bool _joinedLeft = false;
	bool _joinedRight = false;
	Ui::Animations::Simple _overAnimation;
	Ui::Animations::Simple _downAnimation;
	Ui::Animations::Simple _activeAnimation;
	Ui::Animations::Simple _glyphAnimation;

};

// The line of the position in the track: a wave while the music plays, the
// time is over its handle while it is dragged. Or the line of the volume.
class SchemeLine final : public Ui::ContinuousSlider {
public:
	enum class Type {
		Seek,
		Volume,
	};
	SchemeLine(QWidget *parent, not_null<const Scheme*> scheme, Type type);

	void setPlaying(bool playing);
	void setBubble(const QString &text);

protected:
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void focusInEvent(QFocusEvent *e) override;
	void focusOutEvent(QFocusEvent *e) override;

private:
	QSize getSeekDecreaseSize() const override;
	float64 getOverDuration() const override;

	void paintVolume(QPainter &p);
	void paintSeek(QPainter &p);
	void paintBubble(QPainter &p, float64 center);
	[[nodiscard]] float64 waveTarget() const;
	void refreshWave();
	bool waveStep(crl::time now);

	const not_null<const Scheme*> _scheme;
	const Type _type = Type::Seek;
	Ui::Animations::Basic _waveAnimation;
	Ui::Animations::Simple _bubbleAnimation;
	WaveState _wave;
	crl::time _waveLast = 0;
	QString _bubble;
	bool _bubbleShown = false;
	bool _playing = false;

};

} // namespace MZGram::Player
