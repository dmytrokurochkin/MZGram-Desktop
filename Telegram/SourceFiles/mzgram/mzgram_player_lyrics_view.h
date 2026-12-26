/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "mzgram/mzgram_player_lyrics.h"
#include "mzgram/mzgram_player_scheme.h"
#include "ui/effects/animations.h"
#include "ui/rp_widget.h"

#include <QtGui/QTextLayout>

namespace MZGram::Player {

class SchemeButton;

// The lyrics in the open player. The ones with the time follow the music
// and a click on a line goes to it; or a message instead of them.
class LyricsView final : public Ui::RpWidget {
public:
	LyricsView(QWidget *parent, not_null<const Scheme*> scheme);
	~LyricsView();

	void showLyrics(
		std::shared_ptr<const Lyrics> lyrics,
		const QString &source);
	void showLoading(const QString &text);
	void showMessage(
		const QString &title,
		const QString &text,
		const QString &button = QString());

	void setPosition(crl::time position, bool playing, float64 speed);

	[[nodiscard]] rpl::producer<crl::time> seekRequests() const {
		return _seekRequests.events();
	}
	[[nodiscard]] rpl::producer<> buttonClicks() const {
		return _buttonClicks.events();
	}

protected:
	void resizeEvent(QResizeEvent *e) override;
	void showEvent(QShowEvent *e) override;
	void paintEvent(QPaintEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void leaveEventHook(QEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	struct Line {
		std::unique_ptr<QTextLayout> layout;
		int top = 0;
		int height = 0;
		float64 emphasis = 0.;
	};

	void setMode(bool loading);
	void relayout();
	void layoutMessage();
	void paintMessage(QPainter &p);
	void paintLoading(QPainter &p);
	void paintLine(QPainter &p, int index, crl::time position);
	void paintPause(QPainter &p, int index, crl::time position);
	[[nodiscard]] float64 edgeOpacity(float64 middle) const;

	[[nodiscard]] crl::time position() const;
	[[nodiscard]] int lineAt(QPoint point) const;
	[[nodiscard]] int scrollMax() const;
	[[nodiscard]] int scrollFor(int index) const;
	void scrollBy(float64 delta);
	void scrollToActive(anim::type animated);
	void setOver(int index);
	void wake();
	bool frame(crl::time now);

	const not_null<const Scheme*> _scheme;
	const not_null<SchemeButton*> _button;

	std::shared_ptr<const Lyrics> _lyrics;
	std::vector<Line> _lines;
	QString _source;
	int _contentHeight = 0;

	bool _loading = false;
	QString _title;
	QString _text;
	QRect _tile;
	QRect _titleRect;
	QRect _textRect;

	crl::time _position = 0;
	crl::time _positionAt = 0;
	float64 _speed = 1.;
	bool _playing = false;

	Ui::Animations::Basic _frame;
	crl::time _frameLast = 0;
	Ui::Animations::Simple _scrollAnimation;
	float64 _scroll = 0.;
	crl::time _followFrom = 0; // After a scroll by the user.
	int _active = -1;
	int _over = -1;
	int _pressed = -1;

	rpl::event_stream<crl::time> _seekRequests;
	rpl::event_stream<> _buttonClicks;

};

} // namespace MZGram::Player
