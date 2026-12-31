/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/unique_qptr.h"
#include "base/weak_ptr.h"
#include "ui/effects/animations.h"

namespace Ui {
class RpWidget;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace MZGram::Player {

class Bar;
class Music;
class Panel;

// The music player of a window: the bar at the bottom, Music over the chats
// and the folders, and the open player over all of them. Voice and round video messages stay
// in the player at the top of the chats.
class Controller final {
public:
	// Everything is created in the parent, the body of the window.
	Controller(
		not_null<Ui::RpWidget*> parent,
		not_null<Window::SessionController*> controller);
	~Controller();

	// How much of the bottom of the window the chats leave to the bar.
	[[nodiscard]] rpl::producer<int> barHeightValue() const;

	void updateGeometry();
	// Nothing is shown while the window is locked.
	void setLocked(bool locked);
	void raise();
	// Something was created and must go under the layers.
	[[nodiscard]] rpl::producer<> orderChanges() const;

	void showPlayer();
	void showMusic();
	[[nodiscard]] Music *musicWidget() const {
		return _music;
	}
	void hideOverlay(anim::type animated = anim::type::normal);
	[[nodiscard]] bool overlayShown() const;
	[[nodiscard]] rpl::producer<bool> overlayShownChanges() const;
	// Nothing of the rectangle is seen under Music or the open player. What
	// is only partly covered has to be painted.
	[[nodiscard]] bool overlaps(const QRect &globalRect) const;
	bool setInnerFocus();

private:
	class Overlay;
	struct Layer {
		base::unique_qptr<Overlay> overlay;
		Ui::Animations::Simple animation;
		bool shown = false;
	};

	void toggleBar(bool shown, anim::type animated);
	void createOverlay(Layer &layer, Fn<void()> back);
	void toggleLayer(Layer &layer, bool shown, anim::type animated);
	void hideFinished(Layer &layer);
	void closePlayer();
	void closeMusic();
	void returnFocus();
	[[nodiscard]] bool focused() const;

	const not_null<Ui::RpWidget*> _parent;
	const not_null<Window::SessionController*> _controller;

	base::unique_qptr<Bar> _bar;
	Layer _musicLayer;
	Layer _playerLayer;
	Music *_music = nullptr; // In its layer.
	Panel *_panel = nullptr; // In its layer.

	bool _barShown = false;
	bool _locked = false;
	Ui::Animations::Simple _barAnimation;

	rpl::variable<int> _barHeight = 0;
	rpl::variable<bool> _overlayShown = false;
	rpl::event_stream<> _orderChanges;
	base::has_weak_ptr _barGuard;
	rpl::lifetime _lifetime;

};

} // namespace MZGram::Player
