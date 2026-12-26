/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_panel.h"

#include "base/unixtime.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_document.h"
#include "data/data_peer.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "media/media_common.h"
#include "media/player/media_player_instance.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_player_rules.h"
#include "mzgram/mzgram_player_widgets.h"
#include "ui/painter.h"
#include "ui/text/format_values.h"
#include "ui/ui_utility.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/discrete_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_mzgram_player.h"
#include "styles/style_widgets.h"

#include <QtCore/QRegularExpression>

namespace MZGram::Player {
namespace {

constexpr auto kSong = AudioMsgId::Type::Song;

[[nodiscard]] not_null<::Media::Player::Instance*> Instance() {
	return ::Media::Player::instance();
}

[[nodiscard]] QString ChatName(const AudioMsgId &track) {
	const auto peer = TrackPeer(track);
	return peer ? PeerTitle(peer) : QString();
}

} // namespace

// The tab about the file: names on the left, values on the right.
class Panel::About final : public Ui::RpWidget {
public:
	explicit About(QWidget *parent) : RpWidget(parent) {
	}

	void setTrack(const AudioMsgId &track);

protected:
	int resizeGetHeight(int newWidth) override;

private:
	struct Row {
		not_null<Ui::FlatLabel*> label;
		not_null<Ui::FlatLabel*> value;
	};

	std::vector<Row> _rows;

};

void Panel::About::setTrack(const AudioMsgId &track) {
	for (const auto &row : base::take(_rows)) {
		delete row.label.get();
		delete row.value.get();
	}
	const auto document = track.audio();
	if (!document) {
		return;
	}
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
	};
	const auto item = TrackItem(track);
	const auto real = item && ::Media::Player::IsRealPlaybackContext(item);
	const auto format = AudioFormat(
		document->filename(),
		document->mimeString());
	const auto size = (document->size > 0)
		? Ui::FormatSizeText(document->size)
		: QString();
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
, _covers(std::make_unique<CoverCache>([=] { update(_cover); }))
, _from(Ui::CreateChild<Ui::LinkButton>(
	this,
	QString(),
	st::defaultLinkButton))
, _tabs(Ui::CreateChild<Ui::SettingsSlider>(this, st::mzPlayerTabs))
, _music(Ui::CreateChild<Ui::LinkButton>(
	this,
	TrNow("player_music"),
	st::defaultLinkButton))
, _queueScroll(Ui::CreateChild<Ui::ScrollArea>(this, st::mzPlayerScroll))
, _aboutScroll(Ui::CreateChild<Ui::ScrollArea>(this, st::mzPlayerScroll)) {
	_from->show();
	_tabs->show();
	_music->show();
	_from->setClickedCallback([=] {
		ShowTrackInChat(_controller, _track);
	});
	_music->setClickedCallback([=] {
		_musicRequests.fire({});
	});

	_tabs->setSections({
		TrNow("player_queue"),
		TrNow("player_about"),
	});
	_tabs->sectionActivated(
	) | rpl::on_next([=](int index) {
		showTab(index);
	}, lifetime());

	setupQueue();
	_about = _aboutScroll->setOwnedWidget(object_ptr<About>(_aboutScroll));
	showTab(0);

	Instance()->trackChanged(
	) | rpl::filter([=](AudioMsgId::Type type) {
		return (type == kSong);
	}) | rpl::on_next([=] {
		refreshTrack();
	}, lifetime());
	rpl::merge(
		Instance()->playlistChanges(kSong),
		Core::App().settings().playerOrderModeValue() | rpl::to_empty
	) | rpl::on_next([=] {
		refreshQueue();
	}, lifetime());
	refreshTrack();
}

Panel::~Panel() = default;

void Panel::setInnerFocus() {
	if (_aboutScroll->isHidden() && _queue) {
		_queue->setFocus();
	} else {
		setFocus();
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
		p.setPen(st::windowSubTextFg);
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
			.play = [](AudioMsgId track) {
				Instance()->playPause(
					track,
					Instance()->playlistContext(kSong));
			},
		}),
		st::mzPlayerListPadding);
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
	_sessionLifetime.destroy();
	track.audio()->session().account().sessionChanges(
	) | rpl::on_next([=] {
		_track = AudioMsgId(); // The file goes away with its session.
		update();
	}, _sessionLifetime);

	const auto chat = ChatName(track);
	_hasArtist = !TrackArtist(track).isEmpty();
	_hasFrom = !chat.isEmpty();
	_title.destroy(); // The labels are created for a size in updateLayout.
	_artist.destroy();
	_from->setText(TrNow("player_from_chat").arg(chat));
	_from->setVisible(_hasFrom);
	_about->setTrack(track);
	refreshQueue();
	updateLayout();
	update();
}

void Panel::refreshQueue() {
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
	if (index < 0 || _queueScroll->height() <= 0 || _side.isEmpty()) {
		return;
	}
	_queueScrolled = true;
	const auto top = _queue->y() + _queue->rowTop(index);
	_queueScroll->scrollToY(std::max(
		top - (_queueScroll->height() - _queue->rowHeight()) / 2,
		0));
}

void Panel::showTab(int index) {
	_queueScroll->setVisible(index == 0);
	_aboutScroll->setVisible(index == 1);
}

void Panel::resizeEvent(QResizeEvent *e) {
	updateLayout();
	update();
}

void Panel::updateLayout() {
	if (width() <= 0 || height() <= 0) {
		return;
	}
	const auto narrow = (width() <= st::mzPlayerNarrowBelow);
	if (_narrow != narrow) {
		_narrow = narrow;
		_title.destroy();
		_artist.destroy();
	}
	if (narrow) {
		layoutNow(QRect(0, 0, width(), height()), true);
		const auto &last = _hasFrom
			? _from->geometry()
			: _hasArtist
			? _artist->geometry()
			: _title->geometry();
		const auto top = last.y()
			+ last.height()
			+ st::mzPlayerNowPaddingNarrow.bottom();
		layoutSide(QRect(0, top, width(), std::max(height() - top, 0)));
	} else {
		const auto side = std::max(
			width() * 17 / 40, // .85 of 1.15 + .85
			st::mzPlayerSideMinWidth);
		const auto left = width() - side;
		layoutNow(style::rtlrect(0, 0, left, height(), width()), false);
		layoutSide(style::rtlrect(left, 0, side, height(), width()));
	}
	if (!_queueScrolled) {
		scrollToCurrent();
	}
}

void Panel::layoutNow(QRect rect, bool narrow) {
	const auto &padding = narrow
		? st::mzPlayerNowPaddingNarrow
		: st::mzPlayerNowPadding;
	const auto skip = narrow
		? st::mzPlayerNowSkipNarrow
		: st::mzPlayerNowSkip;
	const auto inner = rect.marginsRemoved(padding);
	if (!_title) {
		_title.create(
			this,
			TrackTitle(_track),
			narrow ? st::mzPlayerTitleNarrow : st::mzPlayerTitle);
		_title->show();
		_artist.create(this, TrackArtist(_track), st::mzPlayerArtist);
		_artist->setVisible(_hasArtist);
	}
	const auto names = std::clamp(
		inner.width(),
		1,
		st::mzPlayerNamesWidth);
	_title->resizeToWidth(names);
	_artist->resizeToWidth(names);
	const auto below = skip
		+ _title->height()
		+ (_hasArtist ? (st::mzPlayerNameSkip + _artist->height()) : 0)
		+ (_hasFrom ? (st::mzPlayerFromSkip + _from->height()) : 0);
	const auto cover = std::max(
		narrow
			? std::min({
				st::mzPlayerCoverMaxNarrow,
				inner.width() * 6 / 10,
				(rect.height() / 2) - padding.top() - below,
			})
			: std::min({
				st::mzPlayerCoverMax,
				inner.width(),
				inner.height() - below,
			}),
		st::mzPlayerCoverMin);
	auto top = narrow
		? inner.y()
		: (inner.y() + std::max((inner.height() - cover - below) / 2, 0));
	const auto center = [&](int width) {
		return inner.x() + (inner.width() - width) / 2;
	};
	_cover = QRect(center(cover), top, cover, cover);
	top += cover + skip;
	_title->move(center(names), top);
	top += _title->height();
	if (_hasArtist) {
		top += st::mzPlayerNameSkip;
		_artist->move(center(names), top);
		top += _artist->height();
	}
	if (_hasFrom) {
		_from->move(center(_from->width()), top + st::mzPlayerFromSkip);
	}
}

void Panel::layoutSide(QRect rect) {
	_side = rect;
	const auto x = [&](int left, int width) {
		return style::RightToLeft()
			? (rect.x() + rect.width() - left - width)
			: (rect.x() + left);
	};
	_music->move(
		x(
			rect.width() - st::mzPlayerMusicLinkRight - _music->width(),
			_music->width()),
		rect.y()
			+ st::mzPlayerTabsTop
			+ (_tabs->st().height - _music->height()) / 2);
	_tabs->fitWidthToSections();
	_tabs->move(
		x(st::mzPlayerTabsLeft, _tabs->width()),
		rect.y() + st::mzPlayerTabsTop);
	const auto top = st::mzPlayerTabsTop + _tabs->height() + st::lineWidth;
	const auto scroll = QRect(
		rect.x(),
		rect.y() + top,
		rect.width(),
		std::max(rect.height() - top, 0));
	_queueScroll->setGeometry(scroll);
	_aboutScroll->setGeometry(scroll);
	if (const auto inner = _queueHeader->parentWidget()) {
		static_cast<Ui::RpWidget*>(inner)->resizeToWidth(scroll.width());
	}
	_about->resizeToWidth(scroll.width());
}

void Panel::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	p.fillRect(rect(), st::windowBgOver);
	p.fillRect(_side, st::windowBg);
	const auto line = _queueScroll->y() - st::lineWidth;
	p.fillRect(_side.x(), line, _side.width(), st::lineWidth, st::shadowFg);
	if (!_narrow) {
		p.fillRect(
			(style::RightToLeft()
				? (_side.x() + _side.width() - st::lineWidth)
				: _side.x()),
			0,
			st::lineWidth,
			height(),
			st::shadowFg);
	}
	_covers->paint(p, _track, _cover, st::mzPlayerCoverLargeRadius);
}

} // namespace MZGram::Player
