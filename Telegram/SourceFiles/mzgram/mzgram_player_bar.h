/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "data/data_audio_msg_id.h"
#include "mzgram/mzgram_player_rules.h"
#include "ui/rp_widget.h"

namespace Media::Player {
class SpeedButton;
class SpeedController;
class VolumeController;
struct TrackState;
} // namespace Media::Player

namespace Media::View {
class PlaybackProgress;
} // namespace Media::View

namespace Ui {
class IconButton;
class PopupMenu;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace MZGram::Player {

class ChevronButton;
class MetaButton;
class PlayButton;
class SeekLine;

// The bar at the bottom of the window. Its top st::mzPlayerSeekOverlap
// pixels are over the chats: only the progress line is there. In the open
// player the line goes inside the bar, so the bar grows upwards.
class Bar final : public Ui::RpWidget {
public:
	Bar(
		QWidget *parent,
		not_null<QWidget*> menuParent,
		not_null<Window::SessionController*> controller);
	~Bar();

	// How much of the chats the closed bar takes.
	[[nodiscard]] static int ClosedHeight();

	// Of the whole widget in the open player, for the present width.
	[[nodiscard]] int expandedHeight() const;

	void setExpanded(bool expanded, float64 progress);

	[[nodiscard]] rpl::producer<> toggleRequests() const {
		return _toggleRequests.events();
	}

protected:
	int resizeGetHeight(int newWidth) override;
	void resizeEvent(QResizeEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	void setupSeek();
	void setupButtons();
	void setupSpeed(not_null<QWidget*> menuParent);
	void setupVolume();
	void setupModes();

	void refreshTrack();
	void refreshState(const ::Media::Player::TrackState &state);
	void refreshNearby();
	void refreshVolume();
	void refreshModes();
	void refreshClock();
	void showModesMenu();
	[[nodiscard]] bool speedAvailable() const;

	[[nodiscard]] int extraHeight() const;
	void updateVisibility();
	void updateLayout();

	const not_null<Window::SessionController*> _controller;
	const std::unique_ptr<::Media::View::PlaybackProgress> _progress;

	const not_null<SeekLine*> _seek;
	const not_null<MetaButton*> _meta;
	const not_null<Ui::IconButton*> _previous;
	const not_null<PlayButton*> _play;
	const not_null<Ui::IconButton*> _next;
	const not_null<::Media::Player::SpeedButton*> _speed;
	const not_null<Ui::IconButton*> _volume;
	const not_null<::Media::Player::VolumeController*> _volumeSlider;
	const not_null<Ui::IconButton*> _repeat;
	const not_null<Ui::IconButton*> _shuffle;
	const not_null<Ui::IconButton*> _close;
	const not_null<ChevronButton*> _chevron;
	std::unique_ptr<::Media::Player::SpeedController> _speedController;
	base::unique_qptr<Ui::PopupMenu> _modesMenu;

	AudioMsgId _track;
	rpl::lifetime _sessionLifetime;
	WidthClass _width = WidthClass::Wide;
	bool _expanded = false;
	float64 _expandedProgress = 0.;
	bool _playing = false;

	QString _clock;
	QRect _clockRect;
	int _clockWidth = 0;
	QString _position;
	crl::time _duration = 0;
	crl::time _seekPosition = -1;

	rpl::event_stream<> _toggleRequests;

};

} // namespace MZGram::Player
