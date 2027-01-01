/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_bar.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_document.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "media/audio/media_audio.h"
#include "media/media_common.h"
#include "media/player/media_player_button.h"
#include "media/player/media_player_dropdown.h"
#include "media/player/media_player_instance.h"
#include "media/player/media_player_volume_controller.h"
#include "media/view/media_view_playback_progress.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_material.h"
#include "mzgram/mzgram_player_engine.h"
#include "mzgram/mzgram_player_track_info.h"
#include "mzgram/mzgram_player_widgets.h"
#include "ui/painter.h"
#include "ui/text/format_values.h"
#include "ui/ui_utility.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/tooltip.h"
#include "window/window_session_controller.h"
#include "styles/style_media_player.h"
#include "styles/style_menu_icons.h"
#include "styles/style_mzgram_material.h"
#include "styles/style_mzgram_player.h"
#include "styles/style_widgets.h"

#include <array>

namespace MZGram::Player {
namespace {

using ::Media::OrderMode;
using ::Media::RepeatMode;
using ::Media::Player::TrackState;

constexpr auto kSong = AudioMsgId::Type::Song;
constexpr auto kPreloadNearby = 2;

[[nodiscard]] not_null<::Media::Player::Instance*> Instance() {
	return ::Media::Player::instance();
}

} // namespace

Bar::Bar(
	QWidget *parent,
	not_null<QWidget*> menuParent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _progress(std::make_unique<::Media::View::PlaybackProgress>())
, _seek(Ui::CreateChild<SeekLine>(this))
, _meta(Ui::CreateChild<MetaButton>(this))
, _previous(Ui::CreateChild<Ui::IconButton>(this, st::mzPlayerPrevious))
, _play(Ui::CreateChild<PlayButton>(this))
, _next(Ui::CreateChild<Ui::IconButton>(this, st::mzPlayerNext))
, _speed(Ui::CreateChild<::Media::Player::SpeedButton>(
	this,
	st::mzPlayerSpeed))
, _volume(Ui::CreateChild<Ui::IconButton>(this, st::mzPlayerVolume))
, _volumeSlider(Ui::CreateChild<::Media::Player::VolumeController>(
	this,
	controller))
, _repeat(Ui::CreateChild<Ui::IconButton>(this, st::mzPlayerRepeat))
, _shuffle(Ui::CreateChild<Ui::IconButton>(this, st::mzPlayerShuffle))
, _close(Ui::CreateChild<Ui::IconButton>(this, st::mzPlayerClose))
, _chevron(Ui::CreateChild<ChevronButton>(this))
, _preloader(std::make_unique<Preloader>()) {
	setupSeek();
	setupButtons();
	setupSpeed(menuParent);
	setupVolume();
	setupModes();

	Instance()->trackChanged(
	) | rpl::filter([=](AudioMsgId::Type type) {
		return (type == kSong);
	}) | rpl::on_next([=] {
		refreshTrack();
	}, lifetime());
	Instance()->playlistChanges(
		kSong
	) | rpl::on_next([=] {
		refreshNearby();
	}, lifetime());
	Engine::Instance().queueChanges(
	) | rpl::on_next([=] {
		refreshNearby();
	}, lifetime());
	Engine::Instance().metadataChanges(
	) | rpl::on_next([=] {
		if (_track && !_track.audio()) {
			_meta->setTrack(_track);
			refreshClock();
			updateLayout();
		}
	}, lifetime());
	Instance()->updatedNotifier(
	) | rpl::on_next([=](const TrackState &state) {
		refreshState(state);
	}, lifetime());

	for (const auto &widget : std::array<not_null<QWidget*>, 5>{ {
		_seek,
		_meta,
		_play,
		_next,
		_chevron,
	} }) {
		widget->show(); // The rest is shown by the width.
	}
	refreshTrack();
	refreshState(Instance()->getState(kSong));

	// Over the name and the chats, half of the line is outside the bar.
	_seek->raise();
}

Bar::~Bar() = default;

int Bar::BodyHeight() {
	return st::lineWidth + st::mzPlayerControlsHeight;
}

void Bar::setupSeek() {
	_seek->setAccessibleName(TrNow("player_progress"));
	_progress->setInLoadingStateChangedCallback([=](bool loading) {
		_seek->setDisabled(loading);
	});
	_progress->setValueChangedCallback([=](float64 value, float64) {
		_seek->setValue(value);
	});
	_seek->setChangeProgressCallback([=](float64 value) {
		if (!_duration) {
			return;
		}
		_progress->setValue(value, false);
		const auto position = std::clamp(
			crl::time(value * _duration),
			crl::time(0),
			_duration);
		if (_seekPosition != position) {
			_seekPosition = position;
			refreshClock();
			Instance()->startSeeking(kSong);
		}
	});
	_seek->setChangeFinishedCallback([=](float64 value) {
		if (!_duration) {
			return;
		}
		_progress->setValue(value, false);
		_seekPosition = -1;
		Instance()->finishSeeking(kSong, value);
	});
}

void Bar::setupButtons() {
	_meta->setClickedCallback([=] {
		_openRequests.fire({});
	});
	_chevron->setClickedCallback([=] {
		_openRequests.fire({});
	});
	SetButtonName(_chevron, [] { return TrNow("player_expand"); });
	Ui::InstallTooltip(_meta, [] { return TrNow("player_open"); });

	_previous->setClickedCallback([=] {
		Instance()->previous(kSong);
	});
	SetButtonName(_previous, [] { return TrNow("player_previous"); });
	_next->setClickedCallback([=] {
		Instance()->next(kSong);
	});
	SetButtonName(_next, [] { return TrNow("player_next"); });
	_play->setClickedCallback([=] {
		Instance()->playPauseCancelClicked(kSong);
	});
	SetButtonName(_play, [=] {
		return TrNow(_playing ? "player_pause" : "player_play");
	});
	_close->setClickedCallback([=] {
		Instance()->stopAndClose();
	});
	SetButtonName(_close, [] { return TrNow("player_close"); });
}

void Bar::setupSpeed(not_null<QWidget*> menuParent) {
	_speed->setAccessibleName(TrNow("player_speed"));
	_speedController = SetupSpeed(
		_speed,
		_speed->st(),
		menuParent,
		lifetime());
	_speedController->realtimeValue(
	) | rpl::on_next([=](float64 speed) {
		_speed->setSpeed(speed);
	}, _speed->lifetime());
	_speed->finishAnimating();
}

void Bar::setupVolume() {
	_volumeSlider->setIsVertical(false);
	_volume->setClickedCallback([] {
		SwitchMute();
	});
	SetButtonName(_volume, [] { return TrNow("player_volume"); });

	// The slider hides in a narrower window, the wheel still works.
	_volume->events(
	) | rpl::filter([=](not_null<QEvent*> e) {
		return (e->type() == QEvent::Wheel);
	}) | rpl::on_next([=](not_null<QEvent*> e) {
		_volumeSlider->outerWheelEvent(
			static_cast<QWheelEvent*>(e.get()));
	}, _volume->lifetime());

	Core::App().settings().songVolumeChanges(
	) | rpl::on_next([=] {
		refreshVolume();
	}, lifetime());
	refreshVolume();
}

void Bar::refreshVolume() {
	const auto volume = Core::App().settings().songVolume();
	if (volume == 0.) {
		_volume->setIconOverride(
			&st::mzPlayerVolumeOff,
			&st::mzPlayerVolumeOffOver);
	} else if (volume < 0.66) {
		_volume->setIconOverride(
			&st::mzPlayerVolumeHalf,
			&st::mzPlayerVolumeHalfOver);
	} else {
		_volume->setIconOverride(nullptr);
	}
}

void Bar::setupModes() {
	_repeat->setClickedCallback([] {
		SwitchRepeat();
	});
	SetButtonName(_repeat, [] { return TrNow("player_repeat"); });

	_shuffle->setAcceptBoth();
	_shuffle->clicks(
	) | rpl::on_next([=](Qt::MouseButton button) {
		if (button == Qt::RightButton) {
			_modesMenu = ShowOrderMenu(this);
		} else {
			SwitchShuffle();
		}
	}, _shuffle->lifetime());
	SetButtonName(_shuffle, [] { return ShuffleName(); });

	rpl::merge(
		Core::App().settings().playerRepeatModeValue() | rpl::to_empty,
		Core::App().settings().playerOrderModeValue() | rpl::to_empty
	) | rpl::on_next([=] {
		refreshModes();
	}, lifetime());
}

void Bar::refreshModes() {
	switch (Core::App().settings().playerRepeatMode()) {
	case RepeatMode::None: _repeat->setIconOverride(nullptr); break;
	case RepeatMode::One:
		_repeat->setIconOverride(
			&st::mzPlayerRepeatOne,
			&st::mzPlayerRepeatOne);
		break;
	case RepeatMode::All:
		_repeat->setIconOverride(
			&st::mzPlayerRepeatActive,
			&st::mzPlayerRepeatActive);
		break;
	}
	switch (Core::App().settings().playerOrderMode()) {
	case OrderMode::Default: _shuffle->setIconOverride(nullptr); break;
	case OrderMode::Shuffle:
		_shuffle->setIconOverride(
			&st::mzPlayerShuffleActive,
			&st::mzPlayerShuffleActive);
		break;
	case OrderMode::Reverse:
		_shuffle->setIconOverride(
			&st::mzPlayerReverseActive,
			&st::mzPlayerReverseActive);
		break;
	}
	refreshNearby();
}

void Bar::refreshTrack() {
	const auto track = Instance()->current(kSong);
	if (!track) {
		if (Engine::Instance().hasPendingRestore()) {
			_track = AudioMsgId();
			_seekPosition = -1;
			_meta->setTrack(AudioMsgId());
			const auto cur = Engine::Instance().currentTrack();
			_duration = cur ? std::max<crl::time>(0, cur->durationMs) : 0;
			const auto posMs = Engine::Instance().pendingRestorePositionMs();
			_position = Ui::FormatDurationText(posMs / 1000);
			_play->setState(PlayButton::State::Play);
			_playing = false;
			if (_duration > 0) {
				_seek->setValue(std::clamp(
					double(posMs) / double(_duration),
					0.,
					1.));
			}
			refreshClock();
			refreshNearby();
			updateVisibility();
			updateLayout();
		}
		return; // The bar is about to hide with the last track on it.
	}
	_track = track;
	_seekPosition = -1;
	_meta->setTrack(track);
	_sessionLifetime.destroy();
	if (const auto doc = track.audio()) {
		doc->session().account().sessionChanges(
		) | rpl::on_next([=] {
			_track = AudioMsgId(); // The file goes away with its session.
			_meta->setTrack(_track);
		}, _sessionLifetime);
	}
	_info = TrackInfo::For(track);
	if (_info) {
		_info->setUrgent();
	}
	_speedController->reloadFromLookup();
	refreshNearby();
	updateVisibility();
	updateLayout();
}

void Bar::refreshNearby() {
	const auto refresh = [](not_null<Ui::IconButton*> button, bool enabled) {
		button->setIconColorOverride(enabled
			? std::optional<QColor>()
			: std::optional<QColor>(anim::with_alpha(
				st::menuIconFg->c,
				0.4)));
		button->setPointerCursor(enabled);
	};
	refresh(_previous, Instance()->previousAvailable(kSong));
	refresh(_next, Instance()->nextAvailable(kSong));
	preloadNearby();
}

void Bar::preloadNearby() {
	if (Engine::Instance().hasCustomQueue()) {
		return;
	}
	const auto tracks = Instance()->queue(kSong).tracks;
	const auto current = Instance()->current(kSong);
	const auto i = ranges::find_if(tracks, [&](const AudioMsgId &track) {
		return SameTrack(track, current);
	});
	if (i == end(tracks)) {
		return;
	}
	// Both ways: the next one depends on the order.
	auto nearby = std::vector<AudioMsgId>();
	const auto index = int(i - begin(tracks));
	const auto add = [&](int place) {
		if (place >= 0 && place < int(tracks.size())) {
			nearby.push_back(tracks[place]);
		}
	};
	for (auto shift = 1; shift <= kPreloadNearby; ++shift) {
		add(index + shift);
		add(index - shift);
	}
	_preloader->setTracks(std::move(nearby));
}

void Bar::refreshState(const TrackState &state) {
	if (state.id.type() != kSong || !state.id) {
		return;
	}
	const auto document = state.id.audio();
	// A track that plays while it loads is an ordinary playing track.
	const auto loading = document
		&& document->loading()
		&& ::Media::Player::IsStoppedOrStopping(state.state);
	if (loading) {
		_progress->updateLoadingState(document->progress());
	} else {
		_progress->updateState(state);
	}
	const auto seeking = Instance()->isSeeking(kSong);
	const auto showPause = seeking
		|| ::Media::Player::ShowPauseIcon(state.state);
	_play->setState(loading
		? PlayButton::State::Cancel
		: showPause
		? PlayButton::State::Pause
		: PlayButton::State::Play);
	if (_playing != showPause) {
		_playing = showPause;
		_play->setAccessibleName(
			TrNow(_playing ? "player_pause" : "player_play"));
	}
	_seek->setDisabled(loading);

	const auto frequency = std::max(int64(state.frequency), int64(1));
	_duration = (state.length > 0)
		? crl::time((state.length * 1000LL) / frequency)
		: crl::time(0);
	if (loading) {
		_position = QString::number(
			int(base::SafeRound(document->progress() * 100))) + '%';
	} else {
		_position = Ui::FormatDurationText(
			::Media::Player::IsStoppedOrStopping(state.state)
				? 0
				: (state.position / frequency));
	}
	refreshClock();
}

void Bar::refreshClock() {
	const auto total = (_duration > 0)
		? Ui::FormatDurationText(_duration / 1000)
		: TrackDuration(_track);
	const auto position = (_seekPosition >= 0)
		? Ui::FormatDurationText(_seekPosition / 1000)
		: _position;
	const auto text = total.isEmpty()
		? position
		: (position + u" / "_q + total);
	if (_clock == text) {
		return;
	}
	_clock = text;

	// Digits differ in width, so the place is a little wider than the text.
	const auto &font = st::mzPlayerSmallFont;
	const auto width = std::max(
		font->width(total + u" / "_q + total),
		font->width(text)) + font->spacew;
	if (_clockWidth != width) {
		_clockWidth = width;
		updateLayout();
	}
	update(_clockRect);
}

int Bar::resizeGetHeight(int newWidth) {
	const auto was = _width;
	_width = ClassifyWidth(
		newWidth,
		st::mzPlayerNarrowBelow,
		st::mzPlayerWideFrom);
	if (was != _width) {
		updateVisibility();
	}
	return st::mzPlayerSeekOverlap + BodyHeight();
}

void Bar::resizeEvent(QResizeEvent *e) {
	updateLayout();
}

void Bar::updateVisibility() {
	const auto shown = ComputeBarButtons(_width);
	_previous->setVisible(shown.previous);
	_speed->setVisible(shown.speed && SpeedAvailable(_track));
	_volume->setVisible(shown.volume);
	_volumeSlider->setVisible(shown.volumeSlider);
	_repeat->setVisible(shown.modes);
	_shuffle->setVisible(shown.modes);
	_close->setVisible(shown.modes);
}

void Bar::updateLayout() {
	const auto outer = width();
	if (outer <= 0) {
		return;
	}
	const auto shown = ComputeBarButtons(_width);
	const auto narrow = (_width == WidthClass::Narrow);
	_seek->setGeometry(0, 0, outer, st::mzPlayerSeekSize);

	const auto &padding = narrow
		? st::mzPlayerControlsPaddingNarrow
		: st::mzPlayerControlsPadding;
	const auto top = st::mzPlayerSeekOverlap + st::lineWidth;
	const auto middle = top
		+ padding.top()
		+ (st::mzPlayerControlsHeight - padding.top() - padding.bottom()) / 2;
	const auto skip = st::mzPlayerControlsSkip;
	const auto place = [&](not_null<QWidget*> widget, int x) {
		const auto left = style::RightToLeft()
			? (outer - x - widget->width())
			: x;
		widget->move(left, middle - widget->height() / 2);
	};
	auto clock = QRect();
	const auto clockRect = [&](int x, int y, int height) {
		return style::rtlrect(x, y, _clockWidth, height, outer);
	};

	auto left = padding.left();
	auto right = outer - padding.right();
	const auto addLeft = [&](not_null<QWidget*> widget) {
		if (!widget->isHidden()) {
			place(widget, left);
			left += widget->width() + skip;
		}
	};
	const auto addRight = [&](not_null<QWidget*> widget) {
		if (!widget->isHidden()) {
			right -= widget->width();
			place(widget, right);
			right -= skip;
		}
	};
	_volumeSlider->resize(
		st::mzPlayerVolumeWidth,
		st::mzPlayerButton.height);
	if (narrow) {
		addRight(_chevron);
		addRight(_next);
		addRight(_play);
		_meta->resize(std::max(right - left, 0), _meta->height());
		place(_meta, left);
	} else {
		addLeft(_previous);
		addLeft(_play);
		addLeft(_next);
		if (shown.clock) {
			left += st::mzPlayerClockSkip - skip;
			const auto &font = st::mzPlayerSmallFont;
			clock = clockRect(left, middle - font->height / 2, font->height);
			left += _clockWidth + skip;
		}
		addRight(_close);
		addRight(_chevron);
		addRight(_shuffle);
		addRight(_repeat);
		addRight(_volumeSlider);
		addRight(_volume);
		addRight(_speed);

		// In the middle of the window while there is a place for it.
		left += st::mzPlayerColumnsSkip - skip;
		right -= st::mzPlayerColumnsSkip - skip;
		const auto available = std::max(right - left, 0);
		const auto metaWidth = std::min(_meta->fullWidth(), available);
		_meta->resize(metaWidth, _meta->height());
		place(_meta, std::clamp(
			(outer - metaWidth) / 2,
			left,
			left + available - metaWidth));
	}
	if (_clockRect != clock) {
		update(_clockRect);
		_clockRect = clock;
		update(_clockRect);
	}
}

void Bar::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto top = st::mzPlayerSeekOverlap;
	if (Material::Enabled()) {
		const auto &colors = Material::Colors();
		p.fillRect(0, top, width(), height() - top, Material::Color(colors.surface));
		p.fillRect(
			0,
			top,
			width(),
			st::mzMaterialBorderWidth,
			Material::Color(colors.outlineVariant));
	} else {
		p.fillRect(0, top, width(), height() - top, st::windowBg);
		p.fillRect(0, top, width(), st::lineWidth, st::shadowFg);
	}
	if (!_clockRect.isEmpty() && e->rect().intersects(_clockRect)) {
		p.setFont(st::mzPlayerSmallFont);
		p.setPen(Material::Enabled()
			? QPen(Material::Color(Material::Colors().onSurfaceVariant))
			: QPen(st::windowSubTextFg));
		p.drawText(_clockRect, _clock, style::al_left);
	}
}

} // namespace MZGram::Player
