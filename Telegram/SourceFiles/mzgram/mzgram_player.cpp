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
#include "mzgram/mzgram_player_engine.h"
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
	if (Engine::Instance().hasPendingRestore()) {
		return true;
	}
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
		closePlayer();
		toggleBar(false, anim::type::normal);
	}, _lifetime);

	Engine::Instance().errors(
	) | rpl::on_next([=](const QString &error) {
		if (!error.isEmpty()) {
			_controller->showToast(error);
		}
	}, _lifetime);
	Engine::Instance().queueChanges(
	) | rpl::on_next([=] {
		if (!_barShown && Engine::Instance().hasPendingRestore()) {
			toggleBar(true, anim::type::instant);
		}
	}, _lifetime);
	Engine::Instance().restoreSavedQueue(&_controller->session());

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
		_bar->openRequests(
		) | rpl::on_next([=] {
			showPlayer();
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

void Controller::createOverlay(Layer &layer, Fn<void()> back) {
	layer.overlay = base::make_unique_q<Overlay>(_parent, std::move(back));
	layer.overlay->show();
}

void Controller::showPlayer() {
	if (_locked || !_bar || !_barShown || _playerLayer.shown) {
		return;
	}
	if (!_playerLayer.overlay) {
		createOverlay(_playerLayer, [=] { closePlayer(); });
		_panel = Ui::CreateChild<Panel>(
			_playerLayer.overlay.get(),
			_controller);
		_panel->closeRequests(
		) | rpl::on_next([=] {
			closePlayer();
		}, _panel->lifetime());
		_panel->musicRequests(
		) | rpl::on_next([=] {
			showMusic();
		}, _panel->lifetime());
		_panel->artistRequests(
		) | rpl::on_next([=](const QueueTrack &track) {
			showMusic();
			if (_music) {
				_music->openArtist(track);
			}
		}, _panel->lifetime());
		_panel->show();
	}
	toggleLayer(_playerLayer, true, anim::type::normal);
	_orderChanges.fire({});
	_panel->setInnerFocus();
}

void Controller::showMusic() {
	if (_locked) {
		return;
	}
	if (!_musicLayer.overlay) {
		createOverlay(_musicLayer, [=] { closeMusic(); });
		_music = Ui::CreateChild<Music>(
			_musicLayer.overlay.get(),
			_controller);
		_music->closeRequests(
		) | rpl::on_next([=] {
			closeMusic();
		}, _music->lifetime());
		_music->show();
	}
	// Under the open player it is in its place at once.
	toggleLayer(_musicLayer, true, _playerLayer.shown
		? anim::type::instant
		: anim::type::normal);
	toggleLayer(_playerLayer, false, anim::type::normal);
	_orderChanges.fire({});
	_music->setInnerFocus();
}

void Controller::closePlayer() {
	if (!_playerLayer.shown) {
		return;
	}
	const auto was = focused();
	toggleLayer(_playerLayer, false, anim::type::normal);
	if (was) {
		returnFocus();
	}
}

void Controller::closeMusic() {
	if (!_musicLayer.shown) {
		return;
	}
	const auto was = focused();
	toggleLayer(_musicLayer, false, anim::type::normal);
	if (was) {
		returnFocus();
	}
}

void Controller::hideOverlay(anim::type animated) {
	const auto shown = _overlayShown.current();
	const auto was = shown && focused();
	toggleLayer(_playerLayer, false, animated);
	toggleLayer(_musicLayer, false, animated);
	if (was) {
		returnFocus();
	}
}

bool Controller::focused() const {
	const auto inside = [](const Layer &layer) {
		return layer.overlay && Ui::InFocusChain(layer.overlay.get());
	};
	return inside(_playerLayer)
		|| inside(_musicLayer)
		|| !_parent->window()->focusWidget();
}

void Controller::returnFocus() {
	if (!setInnerFocus()) {
		_controller->widget()->setInnerFocus();
	}
}

void Controller::toggleLayer(Layer &layer, bool shown, anim::type animated) {
	const auto raw = &layer;
	if (layer.shown != shown) {
		layer.shown = shown;
		if (animated != anim::type::instant) {
			layer.animation.start(
				[=] {
					updateGeometry();
					hideFinished(*raw);
				},
				shown ? 0. : 1.,
				shown ? 1. : 0.,
				st::slideDuration,
				anim::easeOutCirc);
		}
	}
	if (animated == anim::type::instant) {
		layer.animation.stop();
	}
	updateGeometry();
	_overlayShown = _musicLayer.shown || _playerLayer.shown;
	hideFinished(layer);
}

void Controller::hideFinished(Layer &layer) {
	if (!layer.overlay || layer.shown || layer.animation.animating()) {
		return;
	}
	if (&layer == &_playerLayer) {
		_panel = nullptr;
	} else {
		_music = nullptr;
	}
	// A click on a track or a chat in it may be what has led here.
	layer.overlay->hide();
	layer.overlay.release()->deleteLater();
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
	const auto reserved = anim::interpolate(0, Bar::BodyHeight(), shown);
	if (_bar) {
		_bar->resizeToWidth(body.width());
		_bar->move(
			body.x(),
			body.y()
				+ body.height()
				- anim::interpolate(0, _bar->height(), shown));
	}
	// The final size at once, only the place changes in the animation.
	const auto place = [&](Layer &layer, Ui::RpWidget *inner, int height) {
		if (!layer.overlay || !inner) {
			return;
		}
		const auto progress = layer.animation.value(layer.shown ? 1. : 0.);
		layer.overlay->setGeometry(
			body.x(),
			body.y() + anim::interpolate(body.height(), 0, progress),
			body.width(),
			height);
		inner->setGeometry(0, 0, body.width(), height);
	};
	place(_musicLayer, _music, std::max(body.height() - reserved, 0));
	place(_playerLayer, _panel, body.height());
	_barHeight = reserved;
}

void Controller::raise() {
	if (_musicLayer.overlay) {
		_musicLayer.overlay->raise();
	}
	if (_bar) {
		_bar->raise();
	}
	if (_playerLayer.overlay) {
		_playerLayer.overlay->raise();
	}
}

bool Controller::overlaps(const QRect &globalRect) const {
	const auto covers = [&](const Layer &layer) {
		return layer.overlay
			&& layer.shown
			&& !layer.animation.animating()
			&& !layer.overlay->isHidden()
			&& QRect(
				layer.overlay->mapToGlobal(QPoint()),
				layer.overlay->size()).contains(globalRect);
	};
	return covers(_playerLayer) || covers(_musicLayer);
}

bool Controller::setInnerFocus() {
	if (_playerLayer.shown && _panel) {
		_panel->setInnerFocus();
	} else if (_musicLayer.shown && _music) {
		_music->setInnerFocus();
	} else {
		return false;
	}
	return true;
}

} // namespace MZGram::Player
