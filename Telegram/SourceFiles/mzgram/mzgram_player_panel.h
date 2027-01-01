/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/unique_qptr.h"
#include "data/data_audio_msg_id.h"
#include "mzgram/mzgram_player_scheme.h"
#include "ui/effects/animations.h"
#include "mzgram/mzgram_player_library_rules.h"
#include "ui/abstract_button.h"
#include "ui/rp_widget.h"
#include "ui/text/text.h"

#include <array>

namespace Media::Player {
class SpeedController;
struct TrackState;
} // namespace Media::Player

namespace Media::View {
class PlaybackProgress;
} // namespace Media::View

namespace Ui {
class PopupMenu;
class ScrollArea;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace MZGram::Player {

class LyricsView;
class SchemeButton;
class SchemeLine;
class TrackInfo;
class TrackList;

// The open player, over the whole window. The cover with the names and the
// buttons, the lyrics, the queue and the file beside it; in a narrow window
// they take the place of the cover. All of its colors come from the cover.
class Panel final : public Ui::RpWidget {
public:
	enum class Tab {
		None = -1,
		Lyrics,
		Queue,
		About,
	};

	Panel(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~Panel();

	void setInnerFocus();
	void showTab(Tab tab);

	[[nodiscard]] rpl::producer<> closeRequests() const {
		return _closeRequests.events();
	}
	[[nodiscard]] rpl::producer<> musicRequests() const {
		return _musicRequests.events();
	}
	// A click on the name of the artist.
	[[nodiscard]] rpl::producer<QueueTrack> artistRequests() const {
		return _artistRequests.events();
	}

protected:
	void resizeEvent(QResizeEvent *e) override;
	void paintEvent(QPaintEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	class About;
	class From;
	static constexpr auto kTabs = 3;

	void setupHeader();
	void setupSeek();
	void setupControls();
	void setupVolume();
	void setupActions();
	void setupTabs();
	void setupQueue();

	void refreshTrack();
	void refreshInfo();
	void refreshState(const ::Media::Player::TrackState &state);
	void refreshNearby();
	void refreshModes();
	void refreshVolume();
	void refreshActions();
	void refreshLyrics();
	void refreshQueue();
	void extendQueue();
	void scrollToCurrent();
	void showMenu();
	[[nodiscard]] QueueTrack unified() const;

	void coverChanged();
	void showCover(QImage cover);
	void refreshScheme(anim::type animated);
	void applyScheme();
	void prepareBackdrop();

	[[nodiscard]] Tab shownTab() const;
	void updateLayout();
	void layoutHeader();
	void layoutArtistLink();
	void layoutColumn(QRect inner);
	void layoutControls(QRect inner, float64 ratio);
	void layoutTabs(QRect rect, bool withSpeed);
	void layoutContent(QRect rect, bool shown);

	void paintBackground(QPainter &p, QRect clip);
	void paintCover(QPainter &p);
	void paintNames(QPainter &p);
	void paintTimes(QPainter &p);
	[[nodiscard]] QImage prepareCover(int side) const;

	const not_null<Window::SessionController*> _controller;
	const std::unique_ptr<::Media::View::PlaybackProgress> _progress;
	AudioMsgId _track;
	std::shared_ptr<TrackInfo> _info; // Null before the first track.
	rpl::lifetime _infoLifetime;
	rpl::lifetime _sessionLifetime;

	// The children keep a pointer to it.
	Scheme _scheme;
	Scheme _schemeFrom;
	Scheme _schemeTo;
	Ui::Animations::Simple _schemeAnimation;

	const not_null<SchemeButton*> _collapse;
	const not_null<From*> _from;
	const not_null<SchemeButton*> _music;
	const not_null<SchemeButton*> _more;
	const not_null<SchemeLine*> _seek;
	const not_null<SchemeButton*> _shuffle;
	const not_null<SchemeButton*> _previous;
	const not_null<SchemeButton*> _play;
	const not_null<SchemeButton*> _next;
	const not_null<SchemeButton*> _repeat;
	const not_null<SchemeButton*> _speed;
	const not_null<SchemeButton*> _favorite;
	const not_null<SchemeButton*> _download;
	const not_null<Ui::AbstractButton*> _artistLink;
	const not_null<SchemeButton*> _volume;
	const not_null<SchemeLine*> _volumeLine;
	const std::array<not_null<SchemeButton*>, kTabs> _tabs;
	const not_null<LyricsView*> _lyrics;
	const not_null<Ui::ScrollArea*> _queueScroll;
	const not_null<Ui::ScrollArea*> _aboutScroll;
	Ui::RpWidget *_queueHeader = nullptr;
	TrackList *_queue = nullptr;
	About *_about = nullptr;
	std::unique_ptr<::Media::Player::SpeedController> _speedController;
	base::unique_qptr<Ui::PopupMenu> _menu;

	// The cover on the screen and the one it replaces.
	QImage _cover;
	QImage _coverBig;
	QImage _coverBigWas;
	QImage _coverSmall;
	QPixmap _backdrop;
	QPixmap _backdropWas;
	Ui::Animations::Simple _coverAnimation;

	// The height of a title in two lines is counted for the real width.
	Ui::Text::String _title{ 1 };
	Ui::Text::String _artist;
	Ui::Text::String _titleSmall;
	Ui::Text::String _artistSmall;
	QString _position;
	QString _total;
	QString _queueFrom;
	QString _queueCount;
	crl::time _duration = 0;
	crl::time _seekPosition = -1;
	bool _playing = false;
	bool _favoriteNow = false;
	bool _downloadable = false;
	bool _downloadedNow = false;

	Tab _tab = Tab::None;
	bool _narrow = false;
	bool _queueScrolled = false;
	bool _extendScheduled = false;
	Ui::Animations::Simple _compactAnimation;
	float64 _ratio = 0.; // Of the size of the buttons.
	float64 _compact = 0.; // From the big cover to the small one.
	QRect _coverRect;
	QRect _smallRect;
	QRect _namesRect;
	QRect _smallNamesRect;
	QRect _timesRect;
	QRect _cardRect;

	rpl::event_stream<> _closeRequests;
	rpl::event_stream<> _musicRequests;
	rpl::event_stream<QueueTrack> _artistRequests;

};

} // namespace MZGram::Player
