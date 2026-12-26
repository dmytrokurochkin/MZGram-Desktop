/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player.h"

#include "media/audio/media_audio.h"
#include "media/player/media_player_instance.h"
#include "mzgram/mzgram_player_bar.h"
#include "mzgram/mzgram_player_music.h"
#include "mzgram/mzgram_player_panel.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/ui_utility.h"
#include "window/window_session_controller.h"
#include "mainwindow.h"
#include "styles/style_basic.h"
#include "styles/style_mzgram_player.h"

namespace MZGram::Player {
namespace {

constexpr auto kSong = AudioMsgId::Type::Song;

[[nodiscard]] bool SongIsActive() {
	const auto instance = ::Media::Player::instance();
	const auto state = instance->getState(kSong);
	return state.id
		&& (state.id == instance->current(kSong))
		&& !::Media::Player::IsStoppedOrStopping(state.state);
}

} // namespace

class Controller::Overlay final : public Ui::RpWidget {
public:
	Overlay(QWidget *parent, Fn<void()> back)
	: RpWidget(parent)
	, _back(std::move(back)) {
		setAttribute(Qt::WA_OpaquePaintEvent);
		setFocusPolicy(Qt::StrongFocus);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		QPainter(this).fillRect(e->rect(), st::windowBg);
	}
	void keyPressEvent(QKeyEvent *e) override {
		if (e->key() == Qt::Key_Escape || e->key() == Qt::Key_Back) {
			// Not from the handler of a widget that is about to go.
			const auto back = _back;
			InvokeQueued(this, [=] { back(); });
		} else {
			e->ignore();
		}
	}
	// Nothing below is for a click or a scroll on an empty place.
	void mousePressEvent(QMouseEvent *e) override {
		e->accept();
	}
	void wheelEvent(QWheelEvent *e) override {
		e->accept();
	}
	void contextMenuEvent(QContextMenuEvent *e) override {
		e->accept();
	}

private:
	const Fn<void()> _back;

};

Controller::Controller(
	not_null<Ui::RpWidget*> parent,
	not_null<Window::SessionController*> controller)
: _parent(parent)
, _controller(controller) {
	const auto instance = ::Media::Player::instance();
	instance->updatedNotifier(
	) | rpl::filter([=](const ::Media::Player::TrackState &state) {
		return (state.id.type() == kSong)
			&& !_barShown
			&& SongIsActive();
	}) | rpl::on_next([=] {
		toggleBar(true, anim::type::normal);
	}, _lifetime);
	instance->closePlayerRequests(
	) | rpl::on_next([=] {
		if (_playerMode) {
			closePlayer();
		}
		toggleBar(false, anim::type::normal);
	}, _lifetime);

	if (SongIsActive()) {
		toggleBar(true, anim::type::instant);
	}
}

Controller::~Controller() = default;

rpl::producer<int> Controller::barHeightValue() const {
	return _barHeight.value();
}

rpl::producer<> Controller::orderChanges() const {
	return _orderChanges.events();
}

rpl::producer<bool> Controller::overlayShownChanges() const {
	return _overlayShown.changes();
}

bool Controller::overlayShown() const {
	return _overlayShown.current();
}

void Controller::toggleBar(bool shown, anim::type animated) {
	if (_barShown == shown) {
		return;
	}
	_barShown = shown;
	if (shown && !_bar) {
		_bar = base::make_unique_q<Bar>(_parent, _parent, _controller);
		_bar->toggleRequests(
		) | rpl::on_next([=] {
			if (_playerMode) {
				closePlayer();
			} else {
				showPlayer();
			}
		}, _bar->lifetime());
		_bar->setVisible(!_locked);
		_orderChanges.fire({});
	}
	const auto finish = [=] {
		updateGeometry();
		if (!_barShown && !_barAnimation.animating()) {
			// The close button of the bar may be what has led here.
			InvokeQueued(_parent, crl::guard(&_barGuard, [=] {
				if (!_barShown) {
					_bar = nullptr;
				}
			}));
		}
	};
	if (animated == anim::type::instant || _locked) {
		_barAnimation.stop();
		finish();
	} else {
		_barAnimation.start(
			finish,
			shown ? 0. : 1.,
			shown ? 1. : 0.,
			st::slideWrapDuration,
			anim::easeOutCirc);
		updateGeometry();
	}
}

void Controller::showPlayer() {
	if (_locked || !_bar || !_barShown || _playerMode) {
		return;
	}
	toggleOverlay(true, anim::type::normal);
	if (!_panel) {
		_panel = Ui::CreateChild<Panel>(_overlay.get(), _controller);
		_panel->musicRequests(
		) | rpl::on_next([=] {
			showMusic();
		}, _panel->lifetime());
	}
	if (_music) {
		_music->hide();
	}
	_panel->show();
	setPlayerMode(true, anim::type::normal);
	_panel->setInnerFocus();
}

void Controller::showMusic() {
	if (_locked) {
		return;
	}
	toggleOverlay(true, anim::type::normal);
	if (!_music) {
		_music = Ui::CreateChild<Music>(_overlay.get(), _controller);
		_music->closeRequests(
		) | rpl::on_next([=] {
			goBack();
		}, _music->lifetime());
	}
	if (const auto panel = base::take(_panel)) {
		panel->hide();
		panel->deleteLater();
	}
	_music->show();
	setPlayerMode(false, anim::type::normal);
	_music->setInnerFocus();
}

void Controller::closePlayer() {
	if (_music) {
		showMusic(); // The player was opened over it.
	} else {
		hideOverlay();
	}
}

void Controller::goBack() {
	if (_playerMode) {
		closePlayer();
	} else {
		hideOverlay();
	}
}

void Controller::setPlayerMode(bool enabled, anim::type animated) {
	if (_playerMode != enabled) {
		_playerMode = enabled;
		if (animated == anim::type::instant) {
			_playerModeAnimation.stop();
		} else {
			_playerModeAnimation.start(
				[=] { updateGeometry(); },
				enabled ? 0. : 1.,
				enabled ? 1. : 0.,
				st::slideDuration,
				anim::easeOutCirc);
		}
	}
	updateGeometry();
}

void Controller::toggleOverlay(bool shown, anim::type animated) {
	if (_overlayShown.current() == shown) {
		return;
	}
	if (shown && !_overlay) {
		_overlay = base::make_unique_q<Overlay>(_parent, [=] {
			goBack();
		});
		_overlay->show();
		_orderChanges.fire({});
	}
	if (animated == anim::type::instant) {
		_overlayAnimation.stop();
	} else {
		_overlayAnimation.start(
			[=] {
				updateGeometry();
				hideFinished();
			},
			shown ? 0. : 1.,
			shown ? 1. : 0.,
			st::slideDuration,
			anim::easeOutCirc);
	}
	_overlayShown = shown;
}

void Controller::hideOverlay(anim::type animated) {
	if (!_overlayShown.current()) {
		if (animated == anim::type::instant && _overlay) {
			_overlayAnimation.stop();
			hideFinished();
		}
		return;
	}
	const auto focused = Ui::InFocusChain(_overlay.get());
	toggleOverlay(false, animated);
	setPlayerMode(false, animated);
	hideFinished();
	if (focused || !_parent->window()->focusWidget()) {
		_controller->widget()->setInnerFocus();
	}
}

void Controller::hideFinished() {
	if (!_overlay
		|| _overlayShown.current()
		|| _overlayAnimation.animating()) {
		return;
	}
	_overlay->hide();
	_panel = nullptr;
	_music = nullptr;
	// A click on a track or a chat in it may be what has led here.
	_overlay.release()->deleteLater();
}

void Controller::setLocked(bool locked) {
	if (_locked == locked) {
		return;
	}
	_locked = locked;
	if (_locked) {
		hideOverlay(anim::type::instant);
	}
	if (_bar) {
		_bar->setVisible(!_locked);
	}
}

void Controller::updateGeometry() {
	const auto body = _parent->rect();
	const auto shown = _barAnimation.value(_barShown ? 1. : 0.);
	const auto overlap = st::mzPlayerSeekOverlap;
	const auto reserved = anim::interpolate(0, Bar::ClosedHeight(), shown);
	if (_bar) {
		_bar->setExpanded(
			_playerMode,
			_playerModeAnimation.value(_playerMode ? 1. : 0.));
		_bar->resizeToWidth(body.width());
		_bar->move(
			body.x(),
			body.y()
				+ body.height()
				- anim::interpolate(0, _bar->height(), shown));
	}
	if (_overlay) {
		// The final size at once, only the place changes in the animation.
		const auto bar = (_panel && !_panel->isHidden() && _bar)
			? (_bar->expandedHeight() - overlap)
			: reserved;
		const auto height = std::max(body.height() - bar, 0);
		const auto progress = _overlayAnimation.value(
			_overlayShown.current() ? 1. : 0.);
		_overlay->setGeometry(
			body.x(),
			body.y() + anim::interpolate(body.height(), 0, progress),
			body.width(),
			height);
		const auto inner = QRect(0, 0, body.width(), height);
		if (_panel) {
			_panel->setGeometry(inner);
		}
		if (_music) {
			_music->setGeometry(inner);
		}
	}
	_barHeight = reserved;
}

void Controller::raise() {
	if (_overlay) {
		_overlay->raise();
	}
	if (_bar) {
		_bar->raise();
	}
}

bool Controller::overlaps(const QRect &globalRect) const {
	const auto check = [&](not_null<const Ui::RpWidget*> widget) {
		return !widget->isHidden()
			&& QRect(
				widget->mapToGlobal(QPoint()),
				widget->size()).intersects(globalRect);
	};
	return (_overlay && _overlayShown.current() && check(_overlay.get()))
		|| (_bar && _barShown && check(_bar.get()));
}

bool Controller::setInnerFocus() {
	if (!_overlayShown.current()) {
		return false;
	} else if (_playerMode && _panel) {
		_panel->setInnerFocus();
	} else if (_music) {
		_music->setInnerFocus();
	} else {
		return false;
	}
	return true;
}

} // namespace MZGram::Player
