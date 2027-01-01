/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_panel.h"

#include "base/call_delayed.h"
#include "base/object_ptr.h"
#include "base/options.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_document.h"
#include "data/data_peer.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "media/audio/media_audio.h"
#include "media/media_common.h"
#include "media/player/media_player_dropdown.h"
#include "media/player/media_player_instance.h"
#include "media/view/media_view_playback_progress.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_options.h"
#include "mzgram/mzgram_player_controls.h"
#include "mzgram/mzgram_player_downloads.h"
#include "mzgram/mzgram_player_engine.h"
#include "mzgram/mzgram_player_library.h"
#include "mzgram/mzgram_player_lyrics_view.h"
#include "mzgram/mzgram_player_rules.h"
#include "mzgram/mzgram_player_track_info.h"
#include "mzgram/mzgram_player_widgets.h"
#include "ui/image/image_prepare.h"
#include "ui/painter.h"
#include "ui/text/format_values.h"
#include "ui/text/text_options.h"
#include "ui/ui_utility.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/scroll_area.h"
#include "ui/widgets/tooltip.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_menu_icons.h"
#include "styles/style_mzgram_player.h"
#include "styles/style_widgets.h"

#include <QtCore/QRegularExpression>
#include <QtGui/QLinearGradient>

namespace MZGram::Player {
namespace {

using ::Media::OrderMode;
using ::Media::RepeatMode;
using ::Media::Player::TrackState;
using Tone = ButtonLook::Tone;

constexpr auto kSong = AudioMsgId::Type::Song;
constexpr auto kCoverDuration = crl::time(400);
constexpr auto kCompactDuration = crl::time(320);
constexpr auto kCoverWait = crl::time(300);
constexpr auto kSeedSample = 48;
constexpr auto kBackdropSample = 96;
constexpr auto kBackdropBlur = 14;
constexpr auto kColumnPart = 0.46;
constexpr auto kSmallRatio = 0.75;
constexpr auto kCardOpacity = 0.55;

[[nodiscard]] not_null<::Media::Player::Instance*> Instance() {
	return ::Media::Player::instance();
}

[[nodiscard]] QString ChatName(const AudioMsgId &track) {
	const auto peer = TrackPeer(track);
	return peer ? PeerTitle(peer) : QString();
}

[[nodiscard]] Argb FromColor(const QColor &color) {
	return Argb(color.rgb()) | 0xFF000000U;
}

[[nodiscard]] QString TabName(int index) {
	return TrNow((index == 0)
		? "player_lyrics"
		: (index == 1)
		? "player_queue"
		: "player_about");
}

[[nodiscard]] int Scaled(int value, float64 ratio) {
	return int(base::SafeRound(value * ratio));
}

[[nodiscard]] ButtonLook HeaderLook() {
	const auto size = st::mzPlayerHeaderButton;
	return {
		.tone = Tone::Plain,
		.size = QSize(size, size),
		.glyph = st::mzPlayerHeaderGlyph,
		.radius = size / 2,
		.activeRadius = size / 2,
		.pressedRadius = size / 3,
	};
}

[[nodiscard]] ButtonLook PlayLook(float64 ratio) {
	const auto size = Scaled(st::mzPlayerBigPlay, ratio);
	return {
		.tone = Tone::Primary,
		.size = QSize(size, size),
		.glyph = size * 9 / 22,
		.radius = size / 2,
		.activeRadius = size * 7 / 22,
		.pressedRadius = size * 5 / 22,
		.pressedGrow = size / 7,
	};
}

[[nodiscard]] ButtonLook SideLook(float64 ratio) {
	const auto size = Scaled(st::mzPlayerBigSide, ratio);
	return {
		.tone = Tone::Container,
		.size = QSize(size, size),
		.glyph = size * 7 / 16,
		.radius = size / 2,
		.activeRadius = size / 2,
		.pressedRadius = size * 9 / 32,
		.pressedGrow = size / 7,
	};
}

[[nodiscard]] ButtonLook ModeLook(float64 ratio) {
	const auto size = Scaled(st::mzPlayerBigMode, ratio);
	return {
		.tone = Tone::Plain,
		.size = QSize(size, size),
		.glyph = size / 2,
		.radius = size / 2,
		.activeRadius = size * 7 / 24,
		.pressedRadius = size * 7 / 24,
	};
}

[[nodiscard]] ButtonLook SegmentLook() {
	const auto height = st::mzPlayerSegmentHeight;
	return {
		.tone = Tone::Segment,
		.size = QSize(height, height),
		.glyph = st::mzPlayerSegmentGlyph,
		.radius = height / 2,
		.activeRadius = height / 2,
		.pressedRadius = st::mzPlayerSegmentInner,
	};
}

[[nodiscard]] int SegmentWidth(const QString &text) {
	return st::mzPlayerSegmentGlyph
		+ st::mzPlayerSegmentSkip
		+ st::mzPlayerSegmentFont->width(text)
		+ 2 * st::mzPlayerSegmentPadding;
}

} // namespace

// The chat the music plays from, a click opens the message in it.
class Panel::From final : public Ui::AbstractButton {
public:
	From(QWidget *parent, not_null<const Scheme*> scheme)
	: AbstractButton(parent)
	, _scheme(scheme) {
		resize(st::mzPlayerFromWidth, st::mzPlayerHeaderButton);
	}

	void setSource(const QString &label, const QString &name, bool clickable) {
		_label = label;
		_name = name;
		_clickable = clickable;
		setPointerCursor(clickable);
		setAccessibleName(label.isEmpty() ? name : (label + u": "_q + name));
		update();
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		if (_clickable && isOver()) {
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(ToColor(_scheme->onSurface, 0.08));
			p.drawRoundedRect(rect(), height() / 2., height() / 2.);
		}
		const auto &small = st::mzPlayerFromLabelFont;
		const auto &font = st::mzPlayerFromFont;
		const auto padding = st::mzPlayerFromPadding;
		const auto inner = width() - 2 * padding;
		const auto top = (height() - small->height - font->height) / 2;
		p.setPen(ToColor(_scheme->onSurfaceVariant));
		p.setFont(small);
		p.drawText(
			QRect(padding, top, inner, small->height),
			small->elided(_label.isEmpty() ? TrNow("player_from_label") : _label, inner),
			style::al_center);
		p.setPen(ToColor(_scheme->onSurface));
		p.setFont(font);
		p.drawText(
			QRect(padding, top + small->height, inner, font->height),
			font->elided(_name, inner),
			style::al_center);
	}
	void onStateChanged(State was, StateChangeSource source) override {
		update();
	}

private:
	const not_null<const Scheme*> _scheme;
	QString _label;
	QString _name;
	bool _clickable = true;

};

// The tab about the file: names on the left, values on the right.
class Panel::About final : public Ui::RpWidget {
public:
	explicit About(QWidget *parent) : RpWidget(parent) {
	}

	void setTrack(const AudioMsgId &track);
	void setScheme(const Scheme &scheme);

protected:
	int resizeGetHeight(int newWidth) override;

private:
	struct Row {
		not_null<Ui::FlatLabel*> label;
		not_null<Ui::FlatLabel*> value;
	};

	void colorize(const Row &row);

	std::vector<Row> _rows;
	Scheme _scheme;

};

void Panel::About::setScheme(const Scheme &scheme) {
	_scheme = scheme;
	for (const auto &row : _rows) {
		colorize(row);
	}
}

void Panel::About::colorize(const Row &row) {
	row.label->setTextColorOverride(ToColor(_scheme.onSurfaceVariant));
	row.value->setTextColorOverride(ToColor(_scheme.onSurface));
}

void Panel::About::setTrack(const AudioMsgId &track) {
	for (const auto &row : base::take(_rows)) {
		delete row.label.get();
		delete row.value.get();
	}
	const auto document = track.audio();
	const auto add = [&](const char *key, const QString &value) {
		if (value.isEmpty()) {
			return;
		}
		const auto label = Ui::CreateChild<Ui::FlatLabel>(
			this,
			TrNow(key),
			st::mzPlayerAboutLabel);
		const auto text = Ui::CreateChild<Ui::FlatLabel>(
			this,
			value,
			st::mzPlayerAboutValue);
		text->setSelectable(true);
		text->setBreakEverywhere(true);
		label->show();
		text->show();
		_rows.push_back({ label, text });
		colorize(_rows.back());
	};
	if (!document) {
		if (const auto ext = Engine::Instance().trackForAudioId(track)) {
			const auto sourceText = ext->isYouTube()
				? QString::fromLatin1("YouTube Music")
				: TrNow("player_source_local");
			add("player_about_source", sourceText);
			add("player_about_album", ext->album);
			const auto size = (ext->fileSize > 0)
				? Ui::FormatSizeText(ext->fileSize)
				: QString();
			add("player_about_format", QStringList{ ext->format, size }.filter(
				QRegularExpression(u"."_q)).join(u", "_q));
			add("player_about_duration", TrackDuration(track));
			add("player_about_file", ext->localPath);
		}
		if (width() > 0) {
			resizeToWidth(width());
		}
		return;
	}
	const auto item = TrackItem(track);
	const auto real = item && ::Media::Player::IsRealPlaybackContext(item);
	const auto format = AudioFormat(
		document->filename(),
		document->mimeString());
	const auto size = (document->size > 0)
		? Ui::FormatSizeText(document->size)
		: QString();
	add("player_about_source", QString::fromLatin1("Telegram"));
	add("player_about_file", document->filename());
	add("player_about_format", QStringList{ format, size }.filter(
		QRegularExpression(u"."_q)).join(u", "_q));
	add("player_about_duration", TrackDuration(track));
	add("player_about_chat", ChatName(track));
	add("player_about_sent", (real && item->date() > 0)
		? CurrentLocale().toString(
			base::unixtime::parse(item->date()),
			u"d MMMM yyyy, HH:mm"_q)
		: QString());
	if (width() > 0) {
		resizeToWidth(width());
	}
}

int Panel::About::resizeGetHeight(int newWidth) {
	const auto &padding = st::mzPlayerAboutPadding;
	const auto &skip = st::mzPlayerAboutSkip;
	auto labels = 0;
	for (const auto &row : _rows) {
		labels = std::max(labels, row.label->textMaxWidth());
	}
	const auto available = newWidth - padding.left() - padding.right();
	labels = std::min(labels, available / 2);
	const auto values = std::max(available - labels - skip.width(), 1);
	auto top = padding.top();
	for (const auto &row : _rows) {
		row.label->resizeToWidth(labels);
		row.value->resizeToWidth(values);
		row.label->moveToLeft(padding.left(), top, newWidth);
		row.value->moveToLeft(
			padding.left() + labels + skip.width(),
			top,
			newWidth);
		top += std::max(row.label->height(), row.value->height())
			+ skip.height();
	}
	return top - (_rows.empty() ? 0 : skip.height()) + padding.bottom();
}

Panel::Panel(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _progress(std::make_unique<::Media::View::PlaybackProgress>())
, _collapse(Ui::CreateChild<SchemeButton>(
	this,
	&_scheme,
	HeaderLook(),
	Glyph::ChevronDown))
, _from(Ui::CreateChild<From>(this, &_scheme))
, _music(Ui::CreateChild<SchemeButton>(
	this,
	&_scheme,
	HeaderLook(),
	Glyph::Note))
, _more(Ui::CreateChild<SchemeButton>(
	this,
	&_scheme,
	HeaderLook(),
	Glyph::More))
, _seek(Ui::CreateChild<SchemeLine>(
	this,
	&_scheme,
	SchemeLine::Type::Seek))
, _shuffle(Ui::CreateChild<SchemeButton>(
	this,
	&_scheme,
	ModeLook(1.),
	Glyph::Shuffle))
, _previous(Ui::CreateChild<SchemeButton>(
	this,
	&_scheme,
	SideLook(1.),
	Glyph::Previous))
, _play(Ui::CreateChild<SchemeButton>(
	this,
	&_scheme,
	PlayLook(1.),
	Glyph::Play))
, _next(Ui::CreateChild<SchemeButton>(
	this,
	&_scheme,
	SideLook(1.),
	Glyph::Next))
, _repeat(Ui::CreateChild<SchemeButton>(
	this,
	&_scheme,
	ModeLook(1.),
	Glyph::Repeat))
, _speed(Ui::CreateChild<SchemeButton>(
	this,
	&_scheme,
	SegmentLook(),
	Glyph::Speed))
, _favorite(Ui::CreateChild<SchemeButton>(
	this,
	&_scheme,
	HeaderLook(),
	Glyph::Star))
, _download(Ui::CreateChild<SchemeButton>(
	this,
	&_scheme,
	HeaderLook(),
	Glyph::Download))
, _artistLink(Ui::CreateChild<Ui::AbstractButton>(this))
, _volume(Ui::CreateChild<SchemeButton>(
	this,
	&_scheme,
	HeaderLook(),
	Glyph::Volume))
, _volumeLine(Ui::CreateChild<SchemeLine>(
	this,
	&_scheme,
	SchemeLine::Type::Volume))
, _tabs{ {
	Ui::CreateChild<SchemeButton>(
		this,
		&_scheme,
		SegmentLook(),
		Glyph::Lyrics),
	Ui::CreateChild<SchemeButton>(
		this,
		&_scheme,
		SegmentLook(),
		Glyph::Queue),
	Ui::CreateChild<SchemeButton>(
		this,
		&_scheme,
		SegmentLook(),
		Glyph::Info),
} }
, _lyrics(Ui::CreateChild<LyricsView>(this, &_scheme))
, _queueScroll(Ui::CreateChild<Ui::ScrollArea>(this, st::mzPlayerScroll))
, _aboutScroll(Ui::CreateChild<Ui::ScrollArea>(this, st::mzPlayerScroll)) {
	setAttribute(Qt::WA_OpaquePaintEvent);

	setupHeader();
	setupSeek();
	setupControls();
	setupVolume();
	setupActions();
	setupTabs();
	setupQueue();
	_about = _aboutScroll->setOwnedWidget(object_ptr<About>(_aboutScroll));

	style::PaletteChanged(
	) | rpl::on_next([=] {
		refreshScheme(anim::type::instant);
	}, lifetime());

	Instance()->trackChanged(
	) | rpl::filter([=](AudioMsgId::Type type) {
		return (type == kSong);
	}) | rpl::on_next([=] {
		refreshTrack();
	}, lifetime());
	Instance()->updatedNotifier(
	) | rpl::on_next([=](const TrackState &state) {
		refreshState(state);
	}, lifetime());
	rpl::merge(
		Instance()->playlistChanges(kSong),
		Engine::Instance().queueChanges(),
		Core::App().settings().playerOrderModeValue() | rpl::to_empty
	) | rpl::on_next([=] {
		refreshQueue();
		refreshNearby();
	}, lifetime());
	Engine::Instance().metadataChanges(
	) | rpl::on_next([=] {
		if (_track && !_track.audio()) {
			refreshTrack();
		}
	}, lifetime());

	refreshScheme(anim::type::instant);
	refreshTrack();
	refreshState(Instance()->getState(kSong));
}

Panel::~Panel() = default;

void Panel::setInnerFocus() {
	if (!_lyrics->isHidden()) {
		_lyrics->setFocus();
	} else if (!_queueScroll->isHidden() && _queue) {
		_queue->setFocus();
	} else {
		setFocus();
	}
}

void Panel::setupHeader() {
	_collapse->setClickedCallback([=] {
		_closeRequests.fire({});
	});
	SetButtonName(_collapse, [] { return TrNow("player_collapse"); });
	_from->setClickedCallback([=] {
		ShowTrackInChat(_controller, _track);
	});
	Ui::InstallTooltip(_from, [] { return TrNow("player_to_message"); });
	_music->setClickedCallback([=] {
		_musicRequests.fire({});
	});
	SetButtonName(_music, [] { return TrNow("player_music"); });
	_more->setClickedCallback([=] {
		showMenu();
	});
	SetButtonName(_more, [] { return TrNow("player_more"); });
	_collapse->show();
	_music->show();
	_more->show();
}

void Panel::showMenu() {
	if (!_track) {
		return;
	}
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	const auto track = unified();
	if (track.valid()) {
		FillQueueTrackMenu(_menu.get(), _controller, track);
	} else {
		FillTrackMenu(_menu.get(), _controller, _track);
	}
	if (track.isYouTube() && PlayerYouTube()) {
		_menu->addAction(TrNow("player_start_radio"), [=] {
			Engine::Instance().startRadio(track, TrNow("player_start_radio"));
		}, &st::menuIconSoundSelect);
	}
	if (!track.displayArtist().isEmpty()) {
		_menu->addAction(
			TrNow("player_go_to_artist").arg(track.displayArtist()),
			[=] { _artistRequests.fire_copy(track); },
			&st::menuIconProfile);
	}
	auto order = std::make_unique<Ui::PopupMenu>(
		_menu.get(),
		st::popupMenuWithIcons);
	FillOrderMenu(order.get());
	_menu->addAction(
		TrNow("player_order"),
		std::move(order),
		&st::menuIconOrderNumber);
	_menu->addAction(TrNow("player_close"), [] {
		Instance()->stopAndClose();
	}, &st::menuIconCancel);
	_menu->popup(QCursor::pos());
}

QueueTrack Panel::unified() const {
	return _track
		? Engine::Instance().trackFromTelegram(_track)
		: QueueTrack();
}

void Panel::setupActions() {
	_favorite->setClickedCallback([=] {
		const auto track = unified();
		if (track.valid()) {
			Library::Instance().toggleFavorite(track);
			refreshActions();
		}
	});
	SetButtonName(_favorite, [=] {
		return TrNow(_favoriteNow ? "player_unfavorite" : "player_favorite");
	});
	_download->setClickedCallback([=] {
		TriggerDownloadTrack(_controller, unified());
	});
	SetButtonName(_download, [=] {
		return TrNow(_downloadedNow
			? "player_downloaded_badge"
			: "player_download");
	});
	_artistLink->setClickedCallback([=] {
		_artistRequests.fire(unified());
	});
	_artistLink->setPointerCursor(true);
	_artistLink->events(
	) | rpl::on_next([=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Enter || e->type() == QEvent::Leave) {
			update();
		}
	}, _artistLink->lifetime());
	rpl::merge(
		Library::Instance().libraryChanges(),
		Library::Instance().playlistsChanges(),
		DownloadManager::Instance().changes()
	) | rpl::on_next([=] {
		refreshActions();
	}, lifetime());
	_favorite->show();
}

void Panel::refreshActions() {
	const auto track = unified();
	_favoriteNow = track.valid()
		&& Library::Instance().isFavorite(track.id);
	_favorite->setGlyph(_favoriteNow ? Glyph::StarFilled : Glyph::Star);
	_favorite->setActive(_favoriteNow);
	_favorite->setAccessibleName(TrNow(_favoriteNow
		? "player_unfavorite"
		: "player_favorite"));
	const auto downloadable = track.isYouTube() && PlayerYouTube();
	_downloadedNow = downloadable
		&& DownloadManager::Instance().isDownloaded(track.videoId);
	_download->setGlyph(_downloadedNow ? Glyph::Done : Glyph::Download);
	_download->setAccessibleName(TrNow(_downloadedNow
		? "player_downloaded_badge"
		: "player_download"));
	if (_downloadable != downloadable) {
		_downloadable = downloadable;
		updateLayout();
	}
	_artistLink->setAccessibleName(
		TrNow("player_go_to_artist").arg(track.displayArtist()));
}

void Panel::setupSeek() {
	_seek->setAccessibleName(TrNow("player_progress"));
	_seek->lower(); // The time over it goes under the lyrics.
	_seek->show();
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
		_seek->setBubble(Ui::FormatDurationText(position / 1000));
		if (_seekPosition != position) {
			_seekPosition = position;
			_lyrics->setPosition(position, false, 1.);
			Instance()->startSeeking(kSong);
		}
	});
	_seek->setChangeFinishedCallback([=](float64 value) {
		_seek->setBubble(QString());
		if (!_duration) {
			return;
		}
		_progress->setValue(value, false);
		_seekPosition = -1;
		Instance()->finishSeeking(kSong, value);
	});
}

void Panel::setupControls() {
	_previous->setClickedCallback([] {
		Instance()->previous(kSong);
	});
	SetButtonName(_previous, [] { return TrNow("player_previous"); });
	_next->setClickedCallback([] {
		Instance()->next(kSong);
	});
	SetButtonName(_next, [] { return TrNow("player_next"); });
	_play->setClickedCallback([] {
		Instance()->playPauseCancelClicked(kSong);
	});
	SetButtonName(_play, [=] {
		return TrNow(_playing ? "player_pause" : "player_play");
	});
	_repeat->setClickedCallback([] {
		SwitchRepeat();
	});
	SetButtonName(_repeat, [] { return TrNow("player_repeat"); });
	_shuffle->setAcceptBoth();
	_shuffle->clicks(
	) | rpl::on_next([=](Qt::MouseButton button) {
		if (button == Qt::RightButton) {
			_menu = ShowOrderMenu(this);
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

	_speed->setAccessibleName(TrNow("player_speed"));
	_speedController = SetupSpeed(
		_speed,
		st::mzPlayerSpeedBig,
		this,
		lifetime());
	_speedController->realtimeValue(
	) | rpl::on_next([=](float64 speed) {
		const auto rounded = base::SafeRound(speed * 100.) / 100.;
		_speed->setText(QString::number(rounded) + 'x');
		_speed->setActive(rounded != 1.);
		if (width() > 0) {
			updateLayout();
		}
	}, _speed->lifetime());

	for (const auto &button : { _shuffle, _previous, _play, _next, _repeat }) {
		button->show();
	}
}

void Panel::refreshModes() {
	const auto repeat = Core::App().settings().playerRepeatMode();
	_repeat->setActive(repeat != RepeatMode::None);
	_repeat->setBadge((repeat == RepeatMode::One) ? u"1"_q : QString());
	const auto order = Core::App().settings().playerOrderMode();
	_shuffle->setActive(order != OrderMode::Default);
	_shuffle->setGlyph((order == OrderMode::Reverse)
		? Glyph::Reverse
		: Glyph::Shuffle);
}

void Panel::refreshNearby() {
	_previous->setAvailable(Instance()->previousAvailable(kSong));
	_next->setAvailable(Instance()->nextAvailable(kSong));
}

void Panel::setupVolume() {
	_volume->setClickedCallback([] {
		SwitchMute();
	});
	SetButtonName(_volume, [] { return TrNow("player_volume"); });
	_volumeLine->setAccessibleName(TrNow("player_volume"));
	_volumeLine->setMoveByWheel(true);
	const auto apply = [](float64 volume) {
		if (volume != Core::App().settings().songVolume()) {
			::Media::Player::mixer()->setSongVolume(volume);
			Core::App().settings().setSongVolume(volume);
		}
	};
	_volumeLine->setChangeProgressCallback(apply);
	_volumeLine->setChangeFinishedCallback([=](float64 volume) {
		if (volume > 0) {
			Core::App().settings().setRememberedSongVolume(volume);
		}
		apply(volume);
		Core::App().saveSettingsDelayed();
	});
	Core::App().settings().songVolumeChanges(
	) | rpl::on_next([=] {
		refreshVolume();
	}, lifetime());
	refreshVolume();
}

void Panel::refreshVolume() {
	const auto volume = Core::App().settings().songVolume();
	if (!_volumeLine->isChanging()) {
		_volumeLine->setValue(volume);
	}
	_volume->setGlyph((volume > 0.) ? Glyph::Volume : Glyph::VolumeOff);
}

void Panel::setupTabs() {
	for (auto i = 0; i != kTabs; ++i) {
		_tabs[i]->setClickedCallback([=] {
			showTab(Tab(i));
		});
		SetButtonName(_tabs[i], [=] { return TabName(i); });
		_tabs[i]->show();
	}
	_lyrics->seekRequests(
	) | rpl::on_next([=](crl::time time) {
		if (_duration > 0) {
			Instance()->startSeeking(kSong);
			Instance()->finishSeeking(
				kSong,
				std::clamp(time / float64(_duration), 0., 1.));
		}
	}, lifetime());
	_lyrics->buttonClicks(
	) | rpl::on_next([=] {
		if (!_info) {
			return;
		} else if (_info->lyricsState() == LyricsState::Offer) {
			// The consent: the text above the button tells what is sent.
			base::options::lookup<bool>(kOptionPlayerOnline).set(true);
		} else {
			_info->retryLyrics();
		}
	}, lifetime());
}

void Panel::refreshLyrics() {
	switch (_info->lyricsState()) {
	case LyricsState::Loading:
		_lyrics->showLoading(TrNow("player_lyrics_searching"));
		break;
	case LyricsState::Ready: {
		const auto lyrics = _info->lyrics();
		_lyrics->showLyrics(lyrics, TrNow(lyrics->online
			? (lyrics->synced
				? "player_lyrics_synced"
				: "player_lyrics_plain")
			: (lyrics->synced
				? "player_lyrics_synced_file"
				: "player_lyrics_plain_file")));
	} break;
	case LyricsState::Instrumental:
		_lyrics->showMessage(
			TrNow("player_instrumental"),
			TrNow("player_instrumental_text"));
		break;
	case LyricsState::Offer:
		_lyrics->showMessage(
			TrNow("player_no_lyrics"),
			TrNow("player_no_lyrics_text"),
			TrNow("player_find_lyrics"));
		break;
	case LyricsState::NotFound:
		_lyrics->showMessage(TrNow("player_lyrics_not_found"), QString());
		break;
	case LyricsState::Failed:
		_lyrics->showMessage(
			TrNow("player_lyrics_error"),
			TrNow("player_lyrics_error_text"),
			TrNow("player_retry"));
		break;
	}
}

void Panel::setupQueue() {
	const auto inner = _queueScroll->setOwnedWidget(
		object_ptr<Ui::VerticalLayout>(_queueScroll));
	const auto header = inner->add(
		object_ptr<Ui::FixedHeightWidget>(inner, st::mzPlayerQueueHeader));
	header->paintRequest(
	) | rpl::on_next([=] {
		auto p = QPainter(header);
		const auto &font = st::mzPlayerSmallFont;
		const auto left = st::mzPlayerListPadding.left()
			+ st::mzPlayerRowPadding;
		const auto inside = header->rect().marginsRemoved(
			{ left, 0, left, 0 });
		const auto countWidth = font->width(_queueCount);
		p.setFont(font);
		p.setPen(ToColor(_scheme.onSurfaceVariant));
		p.drawText(inside, _queueCount, style::RightToLeft()
			? style::al_left
			: style::al_right);
		p.drawText(inside, font->elided(
			_queueFrom,
			inside.width() - countWidth - st::mzPlayerRowSkip
		), style::RightToLeft() ? style::al_right : style::al_left);
	}, header->lifetime());
	_queueHeader = header;

	_queue = inner->add(
		object_ptr<TrackList>(inner, TrackList::Descriptor{
			.controller = _controller,
			.queueMode = true,
			.play = [](AudioMsgId track) {
				Instance()->playPause(
					track,
					Instance()->playlistContext(kSong));
			},
			.playIndex = [](int index) {
				Engine::Instance().playQueueIndex(index);
			},
			.moveRow = [](int from, int to) {
				Engine::Instance().moveInQueue(from, to);
			},
			.removeRow = [](int index) {
				Engine::Instance().removeFromQueue(index);
			},
			.clearQueue = [] {
				Engine::Instance().clearUpNext();
			},
		}),
		st::mzPlayerListPadding);
	_queue->setScheme(&_scheme);
	_queue->edgeReached(
	) | rpl::on_next([=] {
		extendQueue();
	}, _queue->lifetime());
	_queue->rowSelected(
	) | rpl::on_next([=](int index) {
		const auto top = _queue->y() + _queue->rowTop(index);
		_queueScroll->scrollToY(ScrollToShow(
			_queueScroll->scrollTop(),
			_queueScroll->height(),
			top,
			top + _queue->rowHeight()));
	}, _queue->lifetime());
}

void Panel::extendQueue() {
	// Not from the list's own geometry change: the answer may be instant.
	if (std::exchange(_extendScheduled, true)) {
		return;
	}
	InvokeQueued(this, [=] {
		_extendScheduled = false;
		Instance()->extendQueue(kSong);
	});
}

void Panel::refreshTrack() {
	const auto track = Instance()->current(kSong);
	if (!track) {
		return;
	}
	_track = track;
	_seekPosition = -1;
	_sessionLifetime.destroy();
	if (const auto doc = track.audio()) {
		doc->session().account().sessionChanges(
		) | rpl::on_next([=] {
			_track = AudioMsgId(); // The file goes away with its session.
			_menu = nullptr;
			update();
		}, _sessionLifetime);
	}

	const auto title = TrackTitle(track);
	const auto artist = TrackArtist(track);
	const auto &options = Ui::NameTextOptions();
	_title.setText(st::mzPlayerTitleStyle, title, options);
	_artist.setText(st::mzPlayerArtistStyle, artist, options);
	_titleSmall.setText(st::mzPlayerTitleSmallStyle, title, options);
	_artistSmall.setText(st::mzPlayerArtistSmallStyle, artist, options);
	setAccessibleName(artist.isEmpty() ? title : (title + u", "_q + artist));

	const auto chat = ChatName(track);
	if (!chat.isEmpty()) {
		_from->setSource(TrNow("player_from_label"), chat, true);
		_from->setVisible(true);
	} else if (const auto ext = Engine::Instance().trackForAudioId(track)) {
		const auto label = ext->isYouTube()
			? QString::fromLatin1("YouTube Music")
			: TrNow("player_source_local");
		const auto name = !ext->sourceLabel.isEmpty()
			? ext->sourceLabel
			: !Engine::Instance().queue().sourceName().isEmpty()
			? Engine::Instance().queue().sourceName()
			: TrNow("player_music");
		_from->setSource(label, name, false);
		_from->setVisible(true);
	} else {
		_from->setVisible(false);
	}
	_total = TrackDuration(track);
	_about->setTrack(track);
	_speedController->reloadFromLookup();
	refreshInfo();
	refreshQueue();
	refreshNearby();
	refreshActions();
	updateLayout();
	update();
}

void Panel::refreshInfo() {
	auto info = TrackInfo::For(_track);
	if (_info == info) {
		return;
	}
	_infoLifetime.destroy();
	_info = std::move(info);
	_info->setUrgent();
	_info->coverChanges(
	) | rpl::on_next([=] {
		coverChanged();
	}, _infoLifetime);
	_info->lyricsChanges(
	) | rpl::on_next([=] {
		refreshLyrics();
	}, _infoLifetime);
	coverChanged();
	refreshLyrics();
}

void Panel::refreshState(const TrackState &state) {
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
	_play->setGlyph(loading
		? Glyph::Close
		: showPause
		? Glyph::Pause
		: Glyph::Play);
	_play->setActive(showPause && !loading);
	if (_playing != showPause) {
		_playing = showPause;
		_play->setAccessibleName(
			TrNow(_playing ? "player_pause" : "player_play"));
	}
	_seek->setDisabled(loading);
	_seek->setPlaying(showPause && !loading && !seeking);

	const auto frequency = std::max(int64(state.frequency), int64(1));
	_duration = (state.length > 0)
		? crl::time((state.length * 1000LL) / frequency)
		: crl::time(0);
	const auto stopped = ::Media::Player::IsStoppedOrStopping(state.state);
	const auto position = stopped
		? crl::time(0)
		: crl::time((state.position * 1000LL) / frequency);
	if (_seekPosition < 0) {
		_lyrics->setPosition(
			position,
			showPause && !loading && !seeking && !state.waitingForData,
			(SpeedAvailable(_track)
				? Core::App().settings().audioPlaybackSpeed()
				: 1.));
	}

	const auto shown = loading
		? (QString::number(
			int(base::SafeRound(document->progress() * 100))) + '%')
		: Ui::FormatDurationText(
			((_seekPosition >= 0) ? _seekPosition : position) / 1000);
	const auto total = (_duration > 0)
		? Ui::FormatDurationText(_duration / 1000)
		: TrackDuration(_track);
	if (_position != shown || _total != total) {
		_position = shown;
		_total = total;
		update(_timesRect);
	}
}

void Panel::refreshQueue() {
	if (Engine::Instance().hasCustomQueue()) {
		const auto &model = Engine::Instance().queue();
		const auto &tracks = model.tracks();
		const auto source = model.sourceName();
		_queueFrom = source.isEmpty()
			? TrNow("player_queue")
			: TrNow("player_playing_from").arg(source);
		_queueCount = TrNow("player_tracks_count").arg(int(tracks.size()));
		_queueHeader->update();
		_queue->setQueueTracks(tracks, model.currentIndex());
		if (!_queueScrolled) {
			scrollToCurrent();
		}
		return;
	}
	auto queue = Instance()->queue(kSong);
	if (queue.tracks.empty()) {
		return;
	}
	if (Core::App().settings().playerOrderMode()
		== ::Media::OrderMode::Reverse) {
		ranges::reverse(queue.tracks);
	}
	const auto chat = ChatName(Instance()->current(kSong));
	const auto count = std::max(
		queue.fullCount.value_or(0),
		int(queue.tracks.size()));
	_queueFrom = chat.isEmpty()
		? QString()
		: TrNow("player_playing_from").arg(chat);
	_queueCount = TrNow("player_tracks_count").arg(count);
	_queueHeader->update();

	const auto &was = _queue->tracks();
	const auto same = (was.size() == queue.tracks.size())
		&& ranges::equal(was, queue.tracks, SameTrack);
	if (same) {
		return;
	}

	// Rows are added above too: the first one seen stays where it is.
	const auto scrollTop = _queueScroll->scrollTop();
	const auto index = std::clamp(
		(scrollTop - _queue->y()) / _queue->rowHeight(),
		0,
		std::max(int(was.size()) - 1, 0));
	const auto anchor = was.empty() ? AudioMsgId() : was[index];
	const auto shift = scrollTop - _queue->y() - _queue->rowTop(index);
	_queue->setTracks(std::move(queue.tracks));
	const auto now = anchor ? _queue->indexOf(anchor) : -1;
	if (now >= 0 && _queueScrolled) {
		_queueScroll->scrollToY(_queue->y() + _queue->rowTop(now) + shift);
	} else {
		scrollToCurrent();
	}
}

void Panel::scrollToCurrent() {
	const auto index = _queue->indexOf(Instance()->current(kSong));
	if (index < 0 || _queueScroll->height() <= 0 || _cardRect.isEmpty()) {
		return;
	}
	_queueScrolled = true;
	const auto top = _queue->y() + _queue->rowTop(index);
	_queueScroll->scrollToY(std::max(
		top - (_queueScroll->height() - _queue->rowHeight()) / 2,
		0));
}

void Panel::coverChanged() {
	if (!_info->cover().isNull() || _cover.isNull()) {
		showCover(_info->cover());
		return;
	}
	// The cover of the next track is usually here in a moment.
	base::call_delayed(kCoverWait, this, [=] {
		if (_info->cover().isNull() && !_cover.isNull()) {
			showCover(QImage());
		}
	});
}

void Panel::showCover(QImage cover) {
	if (_cover.cacheKey() == cover.cacheKey()) {
		return;
	}
	_cover = std::move(cover);
	_coverBigWas = base::take(_coverBig);
	_coverSmall = QImage();
	_backdropWas = base::take(_backdrop);
	prepareBackdrop();
	_coverAnimation.stop(); // Always from the start.
	_coverAnimation.start([=] {
		if (!_coverAnimation.animating()) {
			_coverBigWas = QImage();
			_backdropWas = QPixmap();
		}
		update();
	}, 0., 1., kCoverDuration);
	refreshScheme(anim::type::normal);
	update();
}

void Panel::refreshScheme(anim::type animated) {
	const auto accent = FromColor(st::windowBgActive->c);
	const auto dark = (st::windowBg->c.lightnessF() < 0.5);
	auto seed = accent;
	if (!_cover.isNull()) {
		const auto sample = _cover.scaled(
			kSeedSample,
			kSeedSample,
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation
		).convertToFormat(QImage::Format_ARGB32);
		auto pixels = std::vector<Argb>();
		pixels.reserve(kSeedSample * kSeedSample);
		for (auto y = 0; y != sample.height(); ++y) {
			const auto line = reinterpret_cast<const QRgb*>(
				sample.constScanLine(y));
			for (auto x = 0; x != sample.width(); ++x) {
				pixels.push_back(Argb(line[x]) | 0xFF000000U);
			}
		}
		seed = SeedColor(pixels, accent);
	}
	const auto scheme = MakeScheme(seed, dark);
	if (animated == anim::type::instant || anim::Disabled()) {
		_schemeAnimation.stop();
		_schemeTo = scheme;
		applyScheme();
	} else if (_schemeTo != scheme) {
		_schemeAnimation.stop();
		_schemeFrom = _scheme;
		_schemeTo = scheme;
		_schemeAnimation.start([=] {
			applyScheme();
		}, 0., 1., kCoverDuration);
	}
}

void Panel::applyScheme() {
	_scheme = _schemeAnimation.animating()
		? BlendSchemes(_schemeFrom, _schemeTo, _schemeAnimation.value(1.))
		: _schemeTo;
	if (_about) {
		_about->setScheme(_scheme);
	}
	update(); // With all of the children.
}

void Panel::prepareBackdrop() {
	if (_cover.isNull() || size().isEmpty()) {
		_backdrop = QPixmap();
		return;
	}
	const auto blurred = Images::BlurLargeImage(_cover.scaled(
		kBackdropSample,
		kBackdropSample,
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation), kBackdropBlur);
	const auto ratio = style::DevicePixelRatio();
	auto result = QPixmap(size() * ratio);
	result.setDevicePixelRatio(ratio);
	result.fill(Qt::black);
	{
		auto p = QPainter(&result);
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		const auto side = std::max(width(), height());
		p.drawImage(
			QRect(
				(width() - side) / 2,
				(height() - side) / 2,
				side,
				side),
			blurred);
	}
	_backdrop = std::move(result);
}

QImage Panel::prepareCover(int side) const {
	const auto ratio = style::DevicePixelRatio();
	const auto extend = st::mzPlayerCoverShadow * ratio;
	const auto inner = side * ratio;
	const auto radius = float64(ratio * ((side == st::mzPlayerCoverSmall)
		? st::mzPlayerCoverSmallRadius
		: st::mzPlayerCoverBigRadius));
	auto result = QImage(
		QSize(inner + 2 * extend, inner + 2 * extend),
		QImage::Format_ARGB32_Premultiplied);
	result.fill(Qt::transparent);
	{
		auto p = QPainter(&result);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0, 0, 0, 8)); // Many of them make the shadow.
		const auto down = extend / 3;
		for (auto i = extend - down; i > 0; --i) {
			p.drawRoundedRect(
				QRect(extend, extend + down, inner, inner).marginsAdded(
					{ i, i, i, i }),
				radius + i,
				radius + i);
		}
		p.translate(extend, extend);
		p.setBrush(QBrush(_cover.scaled(
			inner,
			inner,
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation)));
		p.drawRoundedRect(QRect(0, 0, inner, inner), radius, radius);
	}
	return result;
}

Panel::Tab Panel::shownTab() const {
	return (!_narrow && _tab == Tab::None) ? Tab::Lyrics : _tab;
}

void Panel::showTab(Tab tab) {
	const auto was = _narrow && (_tab != Tab::None);
	_tab = (_narrow && _tab == tab) ? Tab::None : tab;
	const auto now = _narrow && (_tab != Tab::None);
	if (was != now) {
		_compactAnimation.start([=] {
			updateLayout();
			update();
		}, was ? 1. : 0., now ? 1. : 0., kCompactDuration, anim::easeOutCubic);
	}
	updateLayout();
	update();
	setInnerFocus();
}

void Panel::resizeEvent(QResizeEvent *e) {
	_backdropWas = QPixmap();
	prepareBackdrop();
	updateLayout();
	update();
}

void Panel::keyPressEvent(QKeyEvent *e) {
	const auto key = e->key();
	if (key == Qt::Key_Escape) {
		_closeRequests.fire({});
		return;
	}
	if (key == Qt::Key_Space && _track) {
		Instance()->playPause(_track);
		return;
	}
	if ((key == Qt::Key_Left || key == Qt::Key_Right) && _duration > 0) {
		const auto step = (key == Qt::Key_Right) ? crl::time(5000) : crl::time(-5000);
		const auto currentPos = crl::time(
			std::clamp(_seek->value(), 0., 1.) * double(_duration));
		const auto nextPos = std::clamp(currentPos + step, crl::time(0), _duration);
		const auto ratio = double(nextPos) / double(_duration);
		Instance()->startSeeking(kSong);
		Instance()->finishSeeking(kSong, ratio, nextPos);
		return;
	}
	e->ignore();
}

void Panel::updateLayout() {
	const auto outer = width();
	if (outer <= 0 || height() <= 0 || !_queue || !_about) {
		return;
	}
	const auto narrow = (outer < st::mzPlayerSideBySideFrom);
	if (_narrow != narrow) {
		_narrow = narrow;
		_compactAnimation.stop();
	}
	layoutHeader();

	const auto top = st::mzPlayerHeader;
	const auto body = std::max(height() - top, 1);
	const auto column = _narrow ? outer : int(outer * kColumnPart);
	const auto inner = QRect(0, top, column, body).marginsRemoved(_narrow
		? st::mzPlayerNowPaddingNarrow
		: st::mzPlayerNowPadding);
	if (!_narrow) {
		_cardRect = QRect(
			column,
			top,
			outer - column,
			body
		).marginsRemoved(st::mzPlayerCardMargin);
	}
	layoutColumn(inner);

	if (_narrow) {
		const auto opened = (_tab != Tab::None);
		layoutContent(
			_cardRect,
			opened && !_compactAnimation.animating());
	} else {
		const auto padding = st::mzPlayerCardPadding;
		const auto tabs = QRect(
			_cardRect.x() + padding,
			_cardRect.y() + padding,
			_cardRect.width() - 2 * padding,
			st::mzPlayerSegmentHeight);
		layoutTabs(tabs, false);
		const auto skip = tabs.y() + tabs.height() + padding / 2;
		layoutContent(
			QRect(
				_cardRect.x(),
				skip,
				_cardRect.width(),
				std::max(
					_cardRect.y() + _cardRect.height() - skip - padding / 2,
					0)),
			true);
	}
	const auto shown = shownTab();
	for (auto i = 0; i != kTabs; ++i) {
		_tabs[i]->setActive(Tab(i) == shown);
	}

	// Everything above is counted from the left.
	for (const auto rect : {
		&_coverRect,
		&_smallRect,
		&_namesRect,
		&_smallNamesRect,
		&_timesRect,
		&_cardRect,
	}) {
		*rect = style::rtlrect(*rect, outer);
	}
	layoutArtistLink();
	if (!_queueScrolled) {
		scrollToCurrent();
	}
}

void Panel::layoutArtistLink() {
	const auto small = (_compact == 1.);
	const auto shown = !_artist.isEmpty() && (small || _compact == 0.);
	_artistLink->setVisible(shown);
	if (!shown) {
		return;
	}
	const auto &style = small
		? st::mzPlayerArtistSmallStyle
		: st::mzPlayerArtistStyle;
	const auto &names = small ? _smallNamesRect : _namesRect;
	const auto &text = small ? _artistSmall : _artist;
	const auto height = style.font->height;
	const auto title = st::mzPlayerTitleSmallStyle.font->height;
	const auto top = small
		? (names.y() + (names.height() - title - height) / 2 + title)
		: (names.y() + names.height() - height);
	const auto width = std::min(text.maxWidth(), names.width());
	const auto centered = !small && (_coverRect.width() < names.width());
	const auto left = centered
		? (names.x() + (names.width() - width) / 2)
		: style::RightToLeft()
		? (names.x() + names.width() - width)
		: names.x();
	_artistLink->setGeometry(left, top, width, height);
}

void Panel::layoutHeader() {
	const auto outer = width();
	const auto skip = st::mzPlayerHeaderSkip;
	const auto button = st::mzPlayerHeaderButton;
	const auto top = (st::mzPlayerHeader - button) / 2;
	_collapse->moveToLeft(skip, top, outer);
	_more->moveToRight(skip, top, outer);
	_music->moveToRight(skip + button, top, outer);
	const auto from = std::clamp(
		outer - 2 * (2 * skip + 2 * button),
		1,
		st::mzPlayerFromWidth);
	_from->resize(from, button);
	_from->move((outer - from) / 2, top);
	if (_narrow) {
		_favorite->moveToLeft(skip + button, top, outer);
	}
}

void Panel::layoutColumn(QRect inner) {
	const auto skip = st::mzPlayerCoverSkip;
	const auto small = st::mzPlayerCoverSmall;
	const auto limit = std::clamp(inner.width(), 1, st::mzPlayerColumnMax);
	const auto controls = 2 * st::mzPlayerBigMode
		+ 2 * st::mzPlayerBigSide
		+ st::mzPlayerBigPlay
		+ 4 * st::mzPlayerControlsSkipBig;
	const auto ratio = std::clamp(
		std::min(
			limit / float64(controls),
			(inner.height() < st::mzPlayerShortBelow) ? kSmallRatio : 1.),
		0.5,
		1.);
	const auto block = st::mzPlayerLineHeight
		+ st::mzPlayerTimesHeight
		+ st::mzPlayerBigTop
		+ Scaled(st::mzPlayerBigPlay, ratio)
		+ st::mzPlayerBigBottom
		+ st::mzPlayerSegmentHeight;
	const auto space = inner.height() - block - skip;
	const auto names = [&](int width) {
		const auto line = st::mzPlayerTitleStyle.font->height;
		return std::min(_title.countHeight(width), (_narrow ? 1 : 2) * line)
			+ (_artist.isEmpty()
				? 0
				: (st::mzPlayerNameSkip + st::mzPlayerArtistStyle.font->height));
	};
	const auto coverFor = [&](int width) {
		return std::min({
			width,
			space - skip - names(width),
			st::mzPlayerCoverMax,
		});
	};
	// The cover, the names and the line are equally wide when they can.
	auto side = coverFor(limit);
	const auto width = _narrow
		? limit
		: std::max(side, std::min(controls, limit));
	side = std::min(side, coverFor(width));
	const auto noPlace = (side < st::mzPlayerCoverMin);
	const auto opened = _compactAnimation.value(
		(_narrow && _tab != Tab::None) ? 1. : 0.);
	_compact = noPlace ? 1. : opened;

	const auto left = inner.x() + (inner.width() - width) / 2;
	const auto used = noPlace ? small : (side + skip + names(width));
	const auto free = std::max(space - used, 0);
	const auto top = inner.y() + free / 2;
	const auto blockTop = _narrow
		? (inner.y() + std::max(space, small) + skip)
		: (top + used + skip);
	const auto smallTop = noPlace
		? (top - int(base::SafeRound((top - inner.y()) * opened)))
		: inner.y();

	_coverRect = QRect(left + (width - side) / 2, top, side, side);
	_namesRect = QRect(left, top + side + skip, width, names(width));
	_smallRect = QRect(left, smallTop, small, small);
	const auto smallLeft = small + st::mzPlayerCoverSmallSkip;
	_smallNamesRect = QRect(
		left + smallLeft,
		smallTop,
		std::max(width - smallLeft, 1),
		small);
	if (_narrow) {
		const auto cardTop = inner.y() + small + skip / 2;
		_cardRect = QRect(
			inner.x(),
			cardTop,
			inner.width(),
			std::max(blockTop - cardTop, 0));
	}
	layoutControls(QRect(left, blockTop, width, block), ratio);
}

void Panel::layoutControls(QRect inner, float64 ratio) {
	const auto outer = width();
	if (_ratio != ratio) {
		_ratio = ratio;
		_shuffle->setLook(ModeLook(ratio));
		_previous->setLook(SideLook(ratio));
		_play->setLook(PlayLook(ratio));
		_next->setLook(SideLook(ratio));
		_repeat->setLook(ModeLook(ratio));
	}
	// The time is shown above the line while it is dragged.
	const auto seek = st::mzPlayerLineHeight + st::mzPlayerBubbleHeight;
	auto top = inner.y() + st::mzPlayerLineHeight;
	_seek->resize(inner.width(), seek);
	_seek->moveToLeft(inner.x(), top - seek, outer);
	_timesRect = QRect(
		inner.x(),
		top,
		inner.width(),
		st::mzPlayerTimesHeight);
	top += st::mzPlayerTimesHeight + st::mzPlayerBigTop;

	const auto play = Scaled(st::mzPlayerBigPlay, ratio);
	const auto side = Scaled(st::mzPlayerBigSide, ratio);
	const auto mode = Scaled(st::mzPlayerBigMode, ratio);
	const auto gap = st::mzPlayerControlsSkipBig;
	const auto wanted = play + 2 * side + 2 * mode + 4 * gap;
	const auto middle = top + play / 2;
	auto x = inner.x() + (inner.width() - wanted) / 2;
	const auto place = [&](not_null<SchemeButton*> button, int size) {
		button->moveToLeft(
			x + (size - button->width()) / 2,
			middle - button->height() / 2,
			outer);
		x += size + gap;
	};
	place(_shuffle, mode);
	place(_previous, side);
	place(_play, play);
	place(_next, side);
	place(_repeat, mode);
	top += play + st::mzPlayerBigBottom;

	const auto speed = SpeedAvailable(_track);
	_speed->setVisible(speed);
	_volume->setVisible(!_narrow);
	_volumeLine->setVisible(!_narrow);
	_download->setVisible(!_narrow && _downloadable);
	const auto actions = QRect(
		inner.x(),
		top,
		inner.width(),
		st::mzPlayerSegmentHeight);
	if (_narrow) {
		layoutTabs(actions, speed);
		return;
	}
	const auto pill = speed ? SegmentWidth(_speed->text()) : 0;
	const auto skip = speed ? st::mzPlayerCoverSkip : 0;
	const auto buttons = _favorite->width()
		+ (_downloadable ? _download->width() : 0)
		+ st::mzPlayerCoverSkip;
	const auto fixed = buttons + pill + skip + _volume->width();
	const auto line = std::min(
		st::mzPlayerVolumeLineWidth,
		std::max(actions.width() - fixed, 1));
	x = actions.x() + (actions.width() - fixed - line) / 2;
	const auto buttonTop = top
		+ (actions.height() - _favorite->height()) / 2;
	_favorite->moveToLeft(x, buttonTop, outer);
	_download->moveToLeft(x + _favorite->width(), buttonTop, outer);
	x += buttons;
	_speed->setJoined(false, false);
	_speed->setBodyWidth(std::max(pill, 1));
	_speed->moveToLeft(x, top, outer);
	x += pill + skip;
	_volume->moveToLeft(
		x,
		top + (actions.height() - _volume->height()) / 2,
		outer);
	x += _volume->width();
	_volumeLine->resize(line, actions.height());
	_volumeLine->moveToLeft(x, top, outer);
}

void Panel::layoutTabs(QRect rect, bool withSpeed) {
	const auto gap = st::mzPlayerSegmentGap;
	const auto count = kTabs + (withSpeed ? 1 : 0);
	const auto each = std::max(
		(rect.width() - gap * (count - 1)) / count,
		1);
	auto widest = 0;
	auto full = gap * (count - 1);
	for (auto i = 0; i != kTabs; ++i) {
		const auto wanted = SegmentWidth(TabName(i));
		widest = std::max(widest, wanted);
		full += wanted;
	}
	const auto names = _narrow
		? (widest <= each)
		: (full <= rect.width());
	auto x = rect.x();
	auto index = 0;
	const auto place = [&](not_null<SchemeButton*> button, int width) {
		button->setJoined(index > 0, index + 1 < count);
		button->setBodyWidth(width);
		button->moveToLeft(x, rect.y(), this->width());
		x += width + gap;
		++index;
	};
	if (withSpeed) {
		place(_speed, each);
	}
	for (auto i = 0; i != kTabs; ++i) {
		const auto name = names ? TabName(i) : QString();
		_tabs[i]->setText(name);
		place(_tabs[i], (names && !_narrow) ? SegmentWidth(name) : each);
	}
}

void Panel::layoutContent(QRect rect, bool shown) {
	const auto place = style::rtlrect(rect, width());
	const auto tab = shownTab();
	_lyrics->setGeometry(place);
	_queueScroll->setGeometry(place);
	_aboutScroll->setGeometry(place);
	if (const auto inner = _queueHeader->parentWidget()) {
		static_cast<Ui::RpWidget*>(inner)->resizeToWidth(rect.width());
	}
	_about->resizeToWidth(rect.width());
	_lyrics->setVisible(shown && tab == Tab::Lyrics);
	_queueScroll->setVisible(shown && tab == Tab::Queue);
	_aboutScroll->setVisible(shown && tab == Tab::About);
}

void Panel::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	paintBackground(p, e->rect());
	paintCover(p);
	paintNames(p);
	paintTimes(p);
}

void Panel::paintBackground(QPainter &p, QRect clip) {
	p.fillRect(clip, ToColor(_scheme.surface));
	const auto shown = _coverAnimation.value(1.);
	if (_backdrop.isNull() && (shown == 1. || _backdropWas.isNull())) {
		auto gradient = QLinearGradient(0, 0, 0, height());
		gradient.setColorAt(0., ToColor(_scheme.primaryContainer, 0.5));
		gradient.setColorAt(1., ToColor(_scheme.primaryContainer, 0.));
		p.fillRect(clip, gradient);
	} else {
		if (shown < 1. && !_backdropWas.isNull()) {
			p.setOpacity(_backdrop.isNull() ? (1. - shown) : 1.);
			p.drawPixmap(0, 0, _backdropWas);
		}
		if (!_backdrop.isNull()) {
			p.setOpacity(shown);
			p.drawPixmap(0, 0, _backdrop);
		}
		p.setOpacity(1.);
		p.fillRect(
			clip,
			ToColor(_scheme.surface, _scheme.dark ? 0.66 : 0.7));
	}
	if (!_narrow) {
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(ToColor(_scheme.surfaceContainer, kCardOpacity));
		p.drawRoundedRect(
			_cardRect,
			st::mzPlayerCardRadius,
			st::mzPlayerCardRadius);
	}
}

void Panel::paintCover(QPainter &p) {
	const auto mix = [&](float64 from, float64 till) {
		return from + (till - from) * _compact;
	};
	const auto small = (_compact == 1.);
	const auto rect = QRectF(
		mix(_coverRect.x(), _smallRect.x()),
		mix(_coverRect.y(), _smallRect.y()),
		mix(_coverRect.width(), _smallRect.width()),
		mix(_coverRect.height(), _smallRect.height()));
	if (rect.isEmpty()) {
		return;
	}
	auto hq = PainterHighQualityEnabler(p);
	const auto ratio = style::DevicePixelRatio();
	const auto shadow = st::mzPlayerCoverShadow;
	const auto paint = [&](const QImage &image, float64 opacity) {
		const auto side = image.width() / float64(ratio) - 2 * shadow;
		const auto extend = shadow * rect.width() / std::max(side, 1.);
		p.setOpacity(opacity);
		p.drawImage(
			rect.marginsAdded({ extend, extend, extend, extend }),
			image);
	};
	const auto shown = _coverAnimation.value(1.);
	if (_cover.isNull() || (shown < 1. && _coverBigWas.isNull())) {
		const auto radius = mix(
			st::mzPlayerCoverBigRadius,
			st::mzPlayerCoverSmallRadius);
		p.setPen(Qt::NoPen);
		p.setBrush(ToColor(_scheme.primaryContainer));
		p.drawRoundedRect(rect, radius, radius);
		const auto iconColor = ToColor(_scheme.onPrimaryContainer);
		const auto &logo = (rect.width() >= st::mzPlayerLogoLarge.width() * 1.4)
			? st::mzPlayerLogoLarge
			: st::mzPlayerLogoSmall;
		logo.paintInCenter(p, rect.toAlignedRect(), iconColor);
	}
	if (shown < 1. && !_coverBigWas.isNull()) {
		paint(_coverBigWas, _cover.isNull() ? (1. - shown) : 1.);
	}
	if (!_cover.isNull()) {
		auto &image = small ? _coverSmall : _coverBig;
		const auto side = small ? _smallRect.width() : _coverRect.width();
		if (image.width() != (side + 2 * shadow) * ratio) {
			image = prepareCover(side);
		}
		paint(image, shown);
	}
	p.setOpacity(1.);
}

void Panel::paintNames(QPainter &p) {
	const auto artistColor = ToColor(_artistLink->isOver()
		? _scheme.primary
		: _scheme.onSurfaceVariant);
	const auto big = std::clamp(1. - 2. * _compact, 0., 1.);
	const auto small = std::clamp(2. * _compact - 1., 0., 1.);
	const auto leading = style::RightToLeft()
		? style::al_right
		: style::al_left;
	if (big > 0.) {
		const auto align = (_coverRect.width() < _namesRect.width())
			? style::al_top
			: leading;
		const auto line = st::mzPlayerTitleStyle.font->height;
		const auto lines = _narrow ? 1 : 2;
		const auto height = std::min(
			_title.countHeight(_namesRect.width()),
			lines * line);
		p.setOpacity(big);
		p.setPen(ToColor(_scheme.onSurface));
		_title.drawElided(
			p,
			_namesRect.x(),
			_namesRect.y(),
			_namesRect.width(),
			lines,
			align);
		p.setPen(artistColor);
		_artist.drawElided(
			p,
			_namesRect.x(),
			_namesRect.y() + height + st::mzPlayerNameSkip,
			_namesRect.width(),
			1,
			align);
	}
	if (small > 0.) {
		const auto title = st::mzPlayerTitleSmallStyle.font->height;
		const auto artist = _artistSmall.isEmpty()
			? 0
			: st::mzPlayerArtistSmallStyle.font->height;
		const auto top = _smallNamesRect.y()
			+ (_smallNamesRect.height() - title - artist) / 2;
		p.setOpacity(small);
		p.setPen(ToColor(_scheme.onSurface));
		_titleSmall.drawElided(
			p,
			_smallNamesRect.x(),
			top,
			_smallNamesRect.width(),
			1,
			leading);
		p.setPen(artistColor);
		if (artist) {
			_artistSmall.drawElided(
				p,
				_smallNamesRect.x(),
				top + title,
				_smallNamesRect.width(),
				1,
				leading);
		}
	}
	p.setOpacity(1.);
}

void Panel::paintTimes(QPainter &p) {
	const auto rtl = style::RightToLeft();
	p.setFont(st::mzPlayerSmallFont);
	p.setPen(ToColor(_scheme.onSurfaceVariant));
	p.drawText(
		_timesRect,
		_position,
		rtl ? style::al_right : style::al_left);
	p.drawText(
		_timesRect,
		_total,
		rtl ? style::al_left : style::al_right);
}

} // namespace MZGram::Player
