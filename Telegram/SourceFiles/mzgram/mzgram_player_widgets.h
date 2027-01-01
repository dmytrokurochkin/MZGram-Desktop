/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/timer.h"
#include "base/unique_qptr.h"
#include "data/data_audio_msg_id.h"
#include "media/player/media_player_button.h"
#include "mzgram/mzgram_player_queue_rules.h"
#include "ui/effects/animations.h"
#include "ui/text/text.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/continuous_sliders.h"

class DocumentData;
class HistoryItem;
class PeerData;

namespace Data {
class DocumentMedia;
} // namespace Data

namespace Main {
class Session;
} // namespace Main

namespace Media::Player {
class SpeedController;
} // namespace Media::Player

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace style {
struct MediaSpeedButton;
} // namespace style

namespace Window {
class SessionController;
} // namespace Window

namespace MZGram::Player {

class Preloader;
struct Scheme;

// The parts the bar, the open player and Music are made of. A track is an
// AudioMsgId: the file and the message it plays from.

[[nodiscard]] bool SameTrack(const AudioMsgId &a, const AudioMsgId &b);
[[nodiscard]] HistoryItem *TrackItem(const AudioMsgId &track);
// The chat of the track's message; null for a file with no real message.
[[nodiscard]] PeerData *TrackPeer(const AudioMsgId &track);
[[nodiscard]] QString PeerTitle(not_null<PeerData*> peer);
[[nodiscard]] QString TrackTitle(const AudioMsgId &track);
[[nodiscard]] QString TrackArtist(const AudioMsgId &track);
[[nodiscard]] QString TrackDuration(const AudioMsgId &track);
// The parts that are not empty, with a dot between them.
[[nodiscard]] QString JoinWithDot(const QString &a, const QString &b);

void ShowTrackInChat(
	not_null<Window::SessionController*> controller,
	const AudioMsgId &track);
// To its message, save it: what is possible with the track.
void FillTrackMenu(
	not_null<Ui::PopupMenu*> menu,
	not_null<Window::SessionController*> controller,
	const AudioMsgId &track);
void FillQueueTrackMenu(
	not_null<Ui::PopupMenu*> menu,
	not_null<Window::SessionController*> controller,
	const QueueTrack &track,
	Fn<void(QueueTrack)> onCreatePlaylistWithTrack = nullptr);
void ShowCreatePlaylistBox(
	not_null<Window::SessionController*> controller,
	std::optional<QueueTrack> initialTrack = std::nullopt,
	Fn<void(QString playlistId)> done = nullptr);
void ShowRenamePlaylistBox(
	not_null<Window::SessionController*> controller,
	const QString &playlistId,
	Fn<void()> done = nullptr);
void ShowDeletePlaylistBox(
	not_null<Window::SessionController*> controller,
	const QString &playlistId,
	Fn<void()> done = nullptr);
void TriggerDownloadTrack(
	not_null<Window::SessionController*> controller,
	const QueueTrack &track);
void TriggerDownloadTracks(
	not_null<Window::SessionController*> controller,
	const std::vector<QueueTrack> &tracks);
void ForwardLocalFileToTelegram(
	not_null<Window::SessionController*> controller,
	const QString &filePath);
void ShowDeleteDownloadedTrackBox(
	not_null<Window::SessionController*> controller,
	const QString &filePath,
	const QString &trackTitle,
	Fn<void()> done = nullptr);

// For the buttons of the bar and of the open player.
void SetButtonName(not_null<Ui::RpWidget*> button, Fn<QString()> name);
void SwitchRepeat();
void SwitchShuffle();
void SwitchMute();
// Play once, repeat, shuffle and the reverse order.
void FillOrderMenu(not_null<Ui::PopupMenu*> menu);
[[nodiscard]] base::unique_qptr<Ui::PopupMenu> ShowOrderMenu(
	not_null<QWidget*> parent);
[[nodiscard]] QString ShuffleName();
[[nodiscard]] std::unique_ptr<::Media::Player::SpeedController> SetupSpeed(
	not_null<Ui::AbstractButton*> button,
	const style::MediaSpeedButton &st,
	not_null<QWidget*> menuParent,
	rpl::lifetime &lifetime);
[[nodiscard]] bool SpeedAvailable(const AudioMsgId &track);

// Covers of songs, cut to a square with round corners, or MZGram's logo
// for a song without one. Loads what it paints; a cover from the file or
// from the internet appears once it is found by TrackInfo.
class CoverCache final {
public:
	explicit CoverCache(Fn<void()> repaint);
	~CoverCache();

	void paint(
		QPainter &p,
		const AudioMsgId &track,
		QRect rect,
		int radius,
		const Scheme *scheme = nullptr);
	void paintQueueTrack(
		QPainter &p,
		const QueueTrack &track,
		QRect rect,
		int radius,
		const Scheme *scheme = nullptr);
	void paintLocalCover(
		QPainter &p,
		const QString &trackId,
		QRect rect,
		int radius,
		const Scheme *scheme = nullptr);
	void paintRemoteCover(
		QPainter &p,
		const QString &coverUrl,
		QRect rect,
		int radius,
		const Scheme *scheme = nullptr);

private:
	struct Entry {
		std::shared_ptr<Data::DocumentMedia> media; // Null for a found one.
		QImage image;
		int size = 0;
		bool full = false;
	};

	void subscribe(not_null<Main::Session*> session);

	const Fn<void()> _repaint;
	base::flat_map<not_null<DocumentData*>, Entry> _entries;
	base::flat_set<not_null<Main::Session*>> _sessions;
	rpl::lifetime _lifetime;

};

// The progress line on the edge of the bar.
class SeekLine final : public Ui::ContinuousSlider {
public:
	explicit SeekLine(QWidget *parent);

protected:
	void paintEvent(QPaintEvent *e) override;
	void focusInEvent(QFocusEvent *e) override;
	void focusOutEvent(QFocusEvent *e) override;

private:
	QSize getSeekDecreaseSize() const override;
	float64 getOverDuration() const override;

};

// A circle that becomes a rounded square while the music plays.
class PlayButton final : public Ui::RippleButton {
public:
	using State = ::Media::Player::PlayButtonLayout::State;

	explicit PlayButton(QWidget *parent);

	void setState(State state);

private:
	void paintEvent(QPaintEvent *e) override;
	void onStateChanged(
		AbstractButton::State was,
		StateChangeSource source) override;
	QImage prepareRippleMask() const override;

	::Media::Player::PlayButtonLayout _layout;
	Ui::Animations::Simple _shapeAnimation;
	bool _playing = false;

};

// The arrow that opens the player.
class ChevronButton final : public Ui::RippleButton {
public:
	explicit ChevronButton(QWidget *parent);

private:
	void paintEvent(QPaintEvent *e) override;
	QImage prepareRippleMask() const override;

};

// The cover, the title and the artist with the chat; opens the player.
class MetaButton final : public Ui::RippleButton {
public:
	explicit MetaButton(QWidget *parent);

	void setTrack(const AudioMsgId &track);
	[[nodiscard]] int fullWidth() const;

	QString accessibilityName() override;

private:
	void paintEvent(QPaintEvent *e) override;
	QImage prepareRippleMask() const override;

	CoverCache _covers;
	AudioMsgId _track;
	Ui::Text::String _title;
	Ui::Text::String _subtitle;

};

// A list of tracks that paints only the rows on the screen.
class TrackList final : public Ui::RpWidget {
public:
	struct Descriptor {
		not_null<Window::SessionController*> controller;
		bool chats = false; // The column with the chat's name.
		bool queueMode = false; // Enables drag-reorder and queue menu items.
		Fn<void(AudioMsgId)> play;
		Fn<void(int)> playIndex;
		Fn<void(int, int)> moveRow;
		Fn<void(int)> removeRow;
		Fn<void()> clearQueue;
		Fn<void(not_null<Ui::PopupMenu*>, int)> fillMenu;
	};
	TrackList(QWidget *parent, Descriptor &&descriptor);
	~TrackList();

	void setTracks(std::vector<AudioMsgId> tracks);
	void setQueueTracks(std::vector<QueueTrack> tracks, int activeIndex = -1);
	[[nodiscard]] const std::vector<AudioMsgId> &tracks() const {
		return _tracks;
	}
	[[nodiscard]] const std::vector<QueueTrack> &queueTracks() const {
		return _queueTracks;
	}
	[[nodiscard]] bool usesQueueTracks() const {
		return _useQueueTracks;
	}
	[[nodiscard]] int itemCount() const {
		return _useQueueTracks ? int(_queueTracks.size()) : int(_tracks.size());
	}
	void setChatsShown(bool shown);
	// The colors of the cover instead of the ones of the theme. Its owner
	// repaints the list when they change.
	void setScheme(not_null<const Scheme*> scheme);
	[[nodiscard]] int indexOf(const AudioMsgId &track) const;
	[[nodiscard]] int rowTop(int index) const;
	[[nodiscard]] int rowHeight() const;

	// Multi-select support (Ctrl+Click, Shift+Click, or explicit mode).
	void setSelectionMode(bool enabled);
	[[nodiscard]] bool selectionMode() const {
		return _selectionMode || !_checked.empty();
	}
	void clearSelection();
	void toggleChecked(int index);
	[[nodiscard]] std::vector<int> selectedIndices() const;
	[[nodiscard]] rpl::producer<> selectionChanges() const {
		return _selectionChanges.events();
	}

	// The rows seen are close to the first or the last one.
	[[nodiscard]] rpl::producer<> edgeReached() const {
		return _edgeReached.events();
	}
	// From the keyboard: the row to be scrolled to.
	[[nodiscard]] rpl::producer<int> rowSelected() const {
		return _rowSelected.events();
	}

	QAccessible::Role accessibilityRole() override {
		return QAccessible::Role::List;
	}

protected:
	int resizeGetHeight(int newWidth) override;
	void visibleTopBottomUpdated(
		int visibleTop,
		int visibleBottom) override;
	void showEvent(QShowEvent *e) override;
	void paintEvent(QPaintEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void leaveEventHook(QEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;
	void focusOutEvent(QFocusEvent *e) override;
	void contextMenuEvent(QContextMenuEvent *e) override;

private:
	struct Row {
		Ui::Text::String title;
		Ui::Text::String artist;
		Ui::Text::String chat;
		QString duration;
		int durationWidth = 0;
	};

	[[nodiscard]] Row &row(int index);
	void paintRow(QPainter &p, int index);
	[[nodiscard]] int rowAt(QPoint position) const;
	void setSelected(int index);
	void updateRow(int index);
	void clearTracks();
	void updateAccessibleName();
	void checkEdges();
	void preloadVisible();

	const not_null<Window::SessionController*> _controller;
	const Fn<void(AudioMsgId)> _play;
	const Fn<void(int)> _playIndex;
	const Fn<void(int, int)> _moveRow;
	const Fn<void(int)> _removeRow;
	const Fn<void()> _clearQueue;
	const Fn<void(not_null<Ui::PopupMenu*>, int)> _fillMenu;
	const Scheme *_scheme = nullptr;
	bool _chats = false;
	bool _queueMode = false;
	bool _useQueueTracks = false;
	CoverCache _covers;

	std::vector<AudioMsgId> _tracks;
	std::vector<QueueTrack> _queueTracks;
	int _activeQueueIndex = -1;
	rpl::lifetime _tracksLifetime;
	base::flat_map<int, Row> _rows;
	AudioMsgId _current;
	int _selected = -1;
	int _pressed = -1;
	QPoint _pressPos;
	int _dragging = -1;
	int _dropTarget = -1;
	bool _selectionMode = false;
	base::flat_set<int> _checked;
	int _lastCheckedAnchor = -1;
	int _visibleTop = 0;
	int _visibleBottom = 0;
	const std::unique_ptr<Preloader> _preloader;
	base::Timer _preloadTimer;
	base::unique_qptr<Ui::PopupMenu> _menu;

	rpl::event_stream<> _edgeReached;
	rpl::event_stream<int> _rowSelected;
	rpl::event_stream<> _selectionChanges;

};

} // namespace MZGram::Player
