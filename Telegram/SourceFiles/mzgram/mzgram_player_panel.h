/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/object_ptr.h"
#include "data/data_audio_msg_id.h"
#include "ui/rp_widget.h"

namespace Ui {
class FlatLabel;
class LinkButton;
class ScrollArea;
class SettingsSlider;
class VerticalLayout;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace MZGram::Player {

class CoverCache;
class TrackList;

// The open player: the cover with the names, the queue and the file. It is
// over the whole window, the bar stays below it.
class Panel final : public Ui::RpWidget {
public:
	Panel(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~Panel();

	void setInnerFocus();

	[[nodiscard]] rpl::producer<> musicRequests() const {
		return _musicRequests.events();
	}

protected:
	void resizeEvent(QResizeEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	class About;

	void setupQueue();
	void refreshTrack();
	void refreshQueue();
	void extendQueue();
	void scrollToCurrent();
	void showTab(int index);
	void updateLayout();
	void layoutNow(QRect rect, bool narrow);
	void layoutSide(QRect rect);

	const not_null<Window::SessionController*> _controller;
	const std::unique_ptr<CoverCache> _covers;
	AudioMsgId _track;
	rpl::lifetime _sessionLifetime;

	object_ptr<Ui::FlatLabel> _title = { nullptr };
	object_ptr<Ui::FlatLabel> _artist = { nullptr };
	const not_null<Ui::LinkButton*> _from;
	const not_null<Ui::SettingsSlider*> _tabs;
	const not_null<Ui::LinkButton*> _music;
	const not_null<Ui::ScrollArea*> _queueScroll;
	const not_null<Ui::ScrollArea*> _aboutScroll;
	Ui::RpWidget *_queueHeader = nullptr;
	TrackList *_queue = nullptr;
	About *_about = nullptr;

	QString _queueFrom;
	QString _queueCount;
	QRect _cover;
	QRect _side;
	bool _narrow = false;
	bool _hasArtist = false;
	bool _hasFrom = false;
	bool _queueScrolled = false;
	bool _extendScheduled = false;

	rpl::event_stream<> _musicRequests;

};

} // namespace MZGram::Player
