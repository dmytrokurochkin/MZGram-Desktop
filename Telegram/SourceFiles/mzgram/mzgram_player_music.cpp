/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_music.h"

#include "core/application.h"
#include "data/data_chat.h"
#include "data/data_document.h"
#include "data/data_download_manager.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_search_controller.h"
#include "data/data_session.h"
#include "data/data_sparse_ids.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "info/profile/info_profile_values.h"
#include "main/main_session.h"
#include "media/player/media_player_instance.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_player_widgets.h"
#include "storage/storage_shared_media.h"
#include "ui/effects/ripple_animation.h"
#include "ui/empty_userpic.h"
#include "ui/painter.h"
#include "ui/text/text_options.h"
#include "ui/ui_utility.h"
#include "ui/userpic_view.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/scroll_area.h"
#include "ui/widgets/tooltip.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_mzgram_player.h"
#include "styles/style_widgets.h"

namespace MZGram::Player {
namespace {

constexpr auto kMusic = Storage::SharedMediaType::MusicFile;
constexpr auto kSearchTimeout = crl::time(300);
constexpr auto kPeersLimit = 12;
constexpr auto kPeersFromPages = 3;

[[nodiscard]] AudioMsgId TrackFromItem(HistoryItem *item) {
	const auto media = item ? item->media() : nullptr;
	const auto document = media ? media->document() : nullptr;
	return (document && document->isSong() && !media->ttlSeconds())
		? AudioMsgId(document, item->fullId())
		: AudioMsgId();
}

} // namespace

// A place in Music: an icon with a name, only the icon in a small window.
class Music::RailButton final : public Ui::RippleButton {
public:
	RailButton(
		QWidget *parent,
		const style::icon &icon,
		const char *key,
		bool accent)
	: RippleButton(parent, st::defaultRippleAnimation)
	, _icon(icon)
	, _text(TrNow(key))
	, _accent(accent) {
		setAccessibleName(_text);
		Ui::InstallTooltip(this, [=] {
			return _compact ? _text : QString();
		});
	}

	void setSelected(bool selected) {
		if (_selected != selected) {
			_selected = selected;
			update();
		}
	}
	void setCompact(bool compact) {
		if (_compact != compact) {
			_compact = compact;
			update();
		}
	}

private:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		if (_selected || isOver()) {
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(_selected
				? st::lightButtonBgOver
				: st::windowBgOver);
			p.drawRoundedRect(
				rect(),
				st::mzPlayerRadius,
				st::mzPlayerRadius);
		}
		paintRipple(p, 0, 0);
		if (_compact) {
			_icon.paintInCenter(p, rect());
			return;
		}
		const auto left = st::mzMusicRailIconLeft;
		_icon.paint(p, left, (height() - _icon.height()) / 2, width());
		const auto &font = _selected ? st::semiboldFont : st::normalFont;
		const auto textLeft = left
			+ _icon.width()
			+ st::mzMusicRailIconSkip;
		const auto available = width() - textLeft - left;
		p.setFont(font);
		p.setPen(_accent ? st::windowActiveTextFg : st::windowFg);
		p.drawText(
			style::rtlrect(textLeft, 0, available, height(), width()),
			font->elided(_text, available),
			style::RightToLeft()
				? (Qt::AlignRight | Qt::AlignVCenter)
				: (Qt::AlignLeft | Qt::AlignVCenter));
	}
	QImage prepareRippleMask() const override {
		return Ui::RippleAnimation::RoundRectMask(
			size(),
			st::mzPlayerRadius);
	}

	const style::icon &_icon;
	const QString _text;
	const bool _accent = false;
	bool _selected = false;
	bool _compact = false;

};

// The chats with music, as many in a row as fit.
class Music::PeerGrid final : public Ui::RpWidget {
public:
	PeerGrid(QWidget *parent, Fn<void(not_null<PeerData*>)> open)
	: RpWidget(parent)
	, _open(std::move(open)) {
	}

	void setPeers(const std::vector<not_null<PeerData*>> &peers);

protected:
	int resizeGetHeight(int newWidth) override;

private:
	class Cell;

	const Fn<void(not_null<PeerData*>)> _open;
	base::flat_map<not_null<PeerData*>, not_null<Cell*>> _cells;
	std::vector<not_null<Cell*>> _order;

};

class Music::PeerGrid::Cell final : public Ui::RippleButton {
public:
	Cell(QWidget *parent, not_null<PeerData*> peer)
	: RippleButton(parent, st::defaultRippleAnimation)
	, _peer(peer) {
		_name.setText(
			st::semiboldTextStyle,
			PeerTitle(peer),
			Ui::NameTextOptions());
		setAccessibleName(PeerTitle(peer));
		peer->loadUserpic();
		peer->session().downloaderTaskFinished(
		) | rpl::filter([=] {
			return Ui::PeerUserpicLoading(_userpic);
		}) | rpl::on_next([=] {
			update();
		}, lifetime());
		Info::Profile::SharedMediaCountValue(
			peer,
			MsgId(0),
			PeerId(0),
			peer->migrateFrom(),
			kMusic
		) | rpl::on_next([=](int count) {
			_count = (count > 0)
				? TrNow("player_tracks_count").arg(count)
				: QString();
			update();
		}, lifetime());
	}

private:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		if (isOver()) {
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgOver);
			p.drawRoundedRect(
				rect(),
				st::mzPlayerRadius,
				st::mzPlayerRadius);
		}
		paintRipple(p, 0, 0);

		const auto photo = st::mzMusicCellPhoto;
		const auto padding = st::mzMusicCellPadding;
		const auto photoTop = (height() - photo) / 2;
		if (_peer->isSelf()) {
			Ui::EmptyUserpic::PaintSavedMessages(
				p,
				padding.x(),
				photoTop,
				width(),
				photo);
		} else {
			_peer->paintUserpicLeft(
				p,
				_userpic,
				padding.x(),
				photoTop,
				width(),
				photo);
		}
		const auto left = padding.x() + photo + st::mzPlayerRowSkip;
		const auto available = width() - left - padding.x();
		if (available <= 0) {
			return;
		}
		const auto &font = st::mzPlayerSmallFont;
		const auto nameHeight = st::semiboldTextStyle.font->height;
		const auto top = (height()
			- nameHeight
			- (_count.isEmpty() ? 0 : font->height)) / 2;
		p.setPen(st::windowFg);
		_name.drawLeftElided(p, left, top, available, width());
		if (!_count.isEmpty()) {
			p.setFont(font);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				style::rtlrect(
					left,
					top + nameHeight,
					available,
					font->height,
					width()),
				font->elided(_count, available),
				style::RightToLeft() ? style::al_right : style::al_left);
		}
	}
	QImage prepareRippleMask() const override {
		return Ui::RippleAnimation::RoundRectMask(
			size(),
			st::mzPlayerRadius);
	}

	const not_null<PeerData*> _peer;
	Ui::PeerUserpicView _userpic;
	Ui::Text::String _name;
	QString _count;

};

void Music::PeerGrid::setPeers(
		const std::vector<not_null<PeerData*>> &peers) {
	// The chats are only added while Music is open.
	_order.clear();
	for (const auto &peer : peers) {
		const auto i = _cells.find(peer);
		if (i != end(_cells)) {
			_order.push_back(i->second);
			continue;
		}
		const auto cell = Ui::CreateChild<Cell>(this, peer);
		cell->setClickedCallback([=] {
			_open(peer);
		});
		cell->show();
		_cells.emplace(peer, cell);
		_order.push_back(cell);
	}
	if (width() > 0) {
		resizeToWidth(width());
	}
}

int Music::PeerGrid::resizeGetHeight(int newWidth) {
	const auto skip = st::mzMusicCellSkip;
	const auto columns = GridColumns(newWidth, st::mzMusicCellWidth, skip);
	const auto cellWidth = (newWidth - (columns - 1) * skip) / columns;
	const auto cellHeight = st::mzMusicCellHeight;
	auto index = 0;
	for (const auto &cell : _order) {
		cell->resize(cellWidth, cellHeight);
		cell->moveToLeft(
			(index % columns) * (cellWidth + skip),
			(index / columns) * (cellHeight + skip),
			newWidth);
		++index;
	}
	const auto rows = GridRows(int(_order.size()), columns);
	return rows ? (rows * (cellHeight + skip) - skip) : 0;
}

Music::Music(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _session(&controller->session())
, _api(&_session->mtp())
, _search(this, st::mzMusicSearch, Tr("player_search"))
, _scroll(Ui::CreateChild<Ui::ScrollArea>(this, st::mzPlayerScroll))
, _queryTimer([=] { applyQuery(); }) {
	setupRail();
	setupSearch();
	setupContent();
	setupUpdates();
	restart();
}

Music::~Music() = default;

void Music::setInnerFocus() {
	_search->setFocusFast();
}

void Music::setupRail() {
	const auto add = [&](
			const style::icon &icon,
			const char *key,
			Fn<void()> callback,
			bool accent = false) {
		const auto button = Ui::CreateChild<RailButton>(
			this,
			icon,
			key,
			accent);
		button->setClickedCallback(std::move(callback));
		button->show();
		_rail.push_back(button);
	};
	add(st::mzMusicBackIcon, "player_chats", [=] {
		_closeRequests.fire({});
	}, true);
	add(st::mzMusicOverviewIcon, "player_overview", [=] {
		openSection(Section::Overview);
	});
	add(st::mzMusicSavedIcon, "player_saved", [=] {
		openSection(Section::Saved);
	});
	add(st::mzMusicDownloadsIcon, "player_downloads", [=] {
		openSection(Section::Downloads);
	});
}

void Music::setupSearch() {
	_search->show();
	_search->customUpDown(true); // Down goes to the list.
	_search->changes(
	) | rpl::on_next([=] {
		queryChanged();
	}, _search->lifetime());
	_search->submits(
	) | rpl::on_next([=] {
		applyQuery();
	}, _search->lifetime());
	_search->cancelled(
	) | rpl::on_next([=] {
		if (_search->getLastText().isEmpty()) {
			_closeRequests.fire({});
		} else {
			_search->clear();
			applyQuery();
		}
	}, _search->lifetime());
	_search->focusedChanges(
	) | rpl::on_next([=] {
		update(_searchRect);
	}, _search->lifetime());
}

void Music::setupContent() {
	_scroll->show();
	const auto content = _scroll->setOwnedWidget(
		object_ptr<Ui::VerticalLayout>(_scroll)).data();
	_content = content;
	const auto &padding = st::mzMusicPadding;
	const auto left = padding.left();
	const auto right = padding.right();
	const auto heading = st::mzMusicHeadingSkip;

	// Rows go out of the headings by the padding inside of them.
	const auto rowLeft = left - st::mzPlayerRowPadding;
	const auto rowRight = right - st::mzPlayerRowPadding;

	_peersWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			content,
			object_ptr<Ui::VerticalLayout>(content)));
	const auto inside = _peersWrap->entity();
	inside->add(
		object_ptr<Ui::FlatLabel>(
			inside,
			TrNow("player_chats_with_music"),
			st::mzMusicHeading),
		{ left, 0, right, heading });
	_peers = inside->add(
		object_ptr<PeerGrid>(inside, [=](not_null<PeerData*> peer) {
			openPeer(peer);
		}),
		{ rowLeft, 0, rowRight, st::mzMusicHeadingTop });
	_peersWrap->hide(anim::type::instant);

	_heading = content->add(
		object_ptr<Ui::FlatLabel>(content, st::mzMusicHeading),
		{ left, 0, right, heading });
	_list = content->add(
		object_ptr<TrackList>(content, TrackList::Descriptor{
			.controller = _controller,
			.chats = true,
			.play = [](AudioMsgId track) {
				::Media::Player::instance()->playPause(track);
			},
		}),
		{ rowLeft, 0, rowRight, padding.bottom() });
	_empty = content->add(object_ptr<Ui::SlideWrap<Ui::FlatLabel>>(
		content,
		object_ptr<Ui::FlatLabel>(content, st::mzMusicEmpty),
		style::margins(left, 0, right, padding.bottom())));
	_empty->hide(anim::type::instant);

	_list->edgeReached(
	) | rpl::on_next([=] {
		// Not from the list's own geometry change.
		if (_loaded || _requestId || std::exchange(_loadScheduled, true)) {
			return;
		}
		InvokeQueued(this, [=] {
			_loadScheduled = false;
			loadMore();
		});
	}, _list->lifetime());
	_list->rowSelected(
	) | rpl::on_next([=](int index) {
		const auto top = _list->y() + _list->rowTop(index);
		_scroll->scrollToY(ScrollToShow(
			_scroll->scrollTop(),
			_scroll->height(),
			top,
			top + _list->rowHeight()));
	}, _list->lifetime());
}

void Music::setupUpdates() {
	_session->data().itemRemoved(
	) | rpl::on_next([=](not_null<const HistoryItem*> item) {
		const auto id = item->fullId();
		if (_knownSet.remove(id)) {
			_known.erase(ranges::remove(_known, id), end(_known));
		}
		if (_resultsSet.remove(id)) {
			_results.erase(ranges::remove(_results, id), end(_results));
			scheduleRefresh();
		}
	}, lifetime());

	auto &manager = Core::App().downloadManager();
	rpl::merge(
		manager.loadedAdded() | rpl::to_empty,
		manager.loadedRemoved() | rpl::to_empty,
		manager.loadedResolveDone()
	) | rpl::filter([=] {
		return (_section == Section::Downloads);
	}) | rpl::on_next([=] {
		scheduleRefresh();
	}, lifetime());
}

void Music::openSection(Section section) {
	_section = section;
	_peer = nullptr;
	_search->clear();
	_queryTimer.cancel();
	_query = QString();
	_scroll->scrollToY(0);
	restart();
}

void Music::openPeer(not_null<PeerData*> peer) {
	if (peer->isSelf()) {
		openSection(Section::Saved);
		return;
	}
	openSection(Section::Overview);
	_peer = peer;
	restart();
}

void Music::queryChanged() {
	if (_search->getLastText().trimmed().isEmpty()) {
		applyQuery();
	} else {
		_queryTimer.callOnce(kSearchTimeout);
	}
}

void Music::applyQuery() {
	_queryTimer.cancel();
	const auto query = _search->getLastText().trimmed();
	if (_query != query) {
		_query = query;
		_scroll->scrollToY(0);
		restart();
	}
}

PeerData *Music::searchPeer() const {
	return (_section == Section::Saved)
		? _session->user().get()
		: _peer;
}

void Music::restart() {
	_api.request(base::take(_requestId)).cancel();
	_results.clear();
	_resultsSet.clear();
	_offsetRate = 0;
	_offsetPosition = {};
	_offsetId = ServerMaxMsgId - 1;
	_pages = 0;
	_loaded = (_section == Section::Downloads);
	loadMore();
	refreshList();
}

void Music::loadMore() {
	if (_loaded || _requestId) {
		return;
	} else if (const auto peer = searchPeer()) {
		requestInPeer(peer);
	} else {
		requestGlobal();
	}
}

void Music::requestGlobal() {
	auto request = Api::PrepareGlobalMediaRequest(
		_session,
		_offsetRate,
		_offsetPosition,
		kMusic,
		_query);
	if (!request) {
		_loaded = true;
		return;
	}
	_requestId = _api.request(
		std::move(*request)
	).done([=](const MTPmessages_Messages &data) {
		const auto result = Api::ParseGlobalMediaResult(
			_session,
			data,
			false);
		if (!result.offsetPosition
			|| (result.offsetPosition == _offsetPosition)) {
			_loaded = true;
		} else {
			_offsetPosition = result.offsetPosition;
			_offsetRate = result.offsetRate;
		}
		auto ids = std::vector<FullMsgId>();
		ids.reserve(result.messageIds.size());
		for (const auto &position : result.messageIds) {
			ids.push_back(position.fullId);
		}
		addReceived(ids);
		received();
	}).fail([=] {
		failed();
	}).send();
}

void Music::requestInPeer(not_null<PeerData*> peer) {
	auto request = Api::PrepareSearchRequest(
		peer,
		MsgId(0),
		PeerId(0),
		kMusic,
		_query,
		_offsetId,
		Data::LoadDirection::Before);
	if (!request) {
		_loaded = true;
		return;
	}
	const auto offsetId = _offsetId;
	_requestId = _api.request(
		std::move(*request)
	).done([=](const Api::SearchRequestResult &data) {
		const auto result = Api::ParseSearchResult(
			peer,
			kMusic,
			offsetId,
			Data::LoadDirection::Before,
			data);
		auto ids = std::vector<FullMsgId>();
		ids.reserve(result.messageIds.size());
		for (const auto &id : result.messageIds) {
			ids.push_back(FullMsgId(peer->id, id));
			_offsetId = std::min(_offsetId, id);
		}
		ranges::sort(ids, std::greater<>(), &FullMsgId::msg);
		if (_offsetId >= offsetId) {
			_loaded = true;
		}
		addReceived(ids);
		received();
	}).fail([=] {
		failed();
	}).send();
}

void Music::addReceived(const std::vector<FullMsgId> &ids) {
	const auto peers = !searchPeer()
		&& _query.isEmpty()
		&& (_pages < kPeersFromPages);
	auto &owner = _session->data();
	for (const auto &id : ids) {
		const auto item = owner.message(id);
		if (!TrackFromItem(item)) {
			continue;
		}
		if (_resultsSet.emplace(id).second) {
			_results.push_back(id);
		}
		if (_knownSet.emplace(id).second) {
			_known.push_back(id);
		}
		const auto peer = item->history()->peer;
		if (peers
			&& (int(_withMusic.size()) < kPeersLimit)
			&& !ranges::contains(_withMusic, peer)) {
			_withMusic.push_back(peer);
		}
	}
	++_pages;
}

void Music::received() {
	_requestId = 0;
	refreshList();
	if (_results.empty()) {
		loadMore(); // Nothing to scroll to ask for the next part.
	}
}

void Music::failed() {
	_requestId = 0;
	_loaded = true;
	refreshList();
}

void Music::scheduleRefresh() {
	if (std::exchange(_refreshScheduled, true)) {
		return;
	}
	InvokeQueued(this, [=] {
		_refreshScheduled = false;
		refreshList();
	});
}

bool Music::matches(const AudioMsgId &track) const {
	const auto peer = TrackPeer(track);
	return MatchesQuery({
		TrackTitle(track),
		TrackArtist(track),
		peer ? PeerTitle(peer) : QString(),
	}, _query);
}

std::vector<AudioMsgId> Music::collectDownloads() const {
	auto result = std::vector<AudioMsgId>();
	for (const auto id : Core::App().downloadManager().loadedList()) {
		if (!id->object) {
			continue;
		}
		const auto item = id->object->item;
		const auto document = id->object->document;
		if (!document
			|| !document->isSong()
			|| (&document->session() != _session)) {
			continue;
		}
		const auto track = AudioMsgId(document, item->fullId());
		if (_query.isEmpty() || matches(track)) {
			result.push_back(track);
		}
	}
	ranges::reverse(result); // The last downloaded are the first.
	return result;
}

std::vector<AudioMsgId> Music::collectTracks() const {
	if (_section == Section::Downloads) {
		return collectDownloads();
	}
	auto &owner = _session->data();
	auto result = std::vector<AudioMsgId>();
	auto added = base::flat_set<FullMsgId>();
	if (!_query.isEmpty()) {
		const auto peer = searchPeer();
		for (const auto &id : _known) {
			if (peer && (id.peer != peer->id)) {
				continue;
			}
			const auto track = TrackFromItem(owner.message(id));
			if (track && matches(track)) {
				added.emplace(id);
				result.push_back(track);
			}
		}
	}
	for (const auto &id : _results) {
		if (added.contains(id)) {
			continue;
		} else if (const auto track = TrackFromItem(owner.message(id))) {
			result.push_back(track);
		}
	}
	return result;
}

void Music::refreshList() {
	_list->setTracks(collectTracks());
	refreshPeers();
	refreshTexts();

	const auto selected = [&] {
		switch (_section) {
		case Section::Overview: return 1;
		case Section::Saved: return 2;
		case Section::Downloads: return 3;
		}
		Unexpected("Section in Music::refreshList.");
	}();
	for (auto i = 0, count = int(_rail.size()); i != count; ++i) {
		_rail[i]->setSelected(i == selected);
	}
}

void Music::refreshPeers() {
	const auto shown = (_section == Section::Overview)
		&& !_peer
		&& _query.isEmpty()
		&& !_withMusic.empty();
	if (shown) {
		_peers->setPeers(_withMusic);
	}
	_peersWrap->toggle(shown, anim::type::instant);
}

void Music::refreshTexts() {
	_heading->setText(!_query.isEmpty()
		? TrNow("player_found")
		: (_section == Section::Saved)
		? TrNow("player_saved")
		: (_section == Section::Downloads)
		? TrNow("player_downloads")
		: _peer
		? PeerTitle(_peer)
		: TrNow("player_recent"));
	const auto empty = _list->tracks().empty();
	if (empty) {
		_empty->entity()->setText(!_loaded
			? TrNow("player_loading")
			: _query.isEmpty()
			? TrNow("player_no_music")
			: TrNow("player_nothing_found"));
	}
	_empty->toggle(empty, anim::type::instant);
	if (_content->width() > 0) {
		_content->resizeToWidth(_content->width());
	}
}

void Music::keyPressEvent(QKeyEvent *e) {
	if (e->key() == Qt::Key_Down && !_list->tracks().empty()) {
		_list->setFocus();
	} else {
		e->ignore();
	}
}

void Music::resizeEvent(QResizeEvent *e) {
	updateLayout();
	update();
}

void Music::updateLayout() {
	const auto outer = width();
	if (outer <= 0 || height() <= 0) {
		return;
	}
	_width = ClassifyWidth(
		outer,
		st::mzPlayerNarrowBelow,
		st::mzPlayerWideFrom);
	const auto narrow = (_width == WidthClass::Narrow);
	const auto compact = (_width != WidthClass::Wide);
	auto left = 0;
	auto top = 0;
	if (narrow) {
		const auto &rail = st::mzMusicRailNarrowPadding;
		const auto size = st::mzMusicRailButton;
		auto x = rail.left();
		for (const auto &button : _rail) {
			button->setCompact(true);
			button->resize(size);
			button->moveToLeft(x, rail.top(), outer);
			x += size.width() + st::mzMusicRailRowSkip;
		}
		top = rail.top() + size.height() + rail.bottom();
		_railRect = QRect(0, 0, outer, top);
	} else {
		const auto &rail = st::mzMusicRailPadding;
		left = compact ? st::mzMusicRailWidthMedium : st::mzMusicRailWidth;
		auto y = rail.top();
		for (const auto &button : _rail) {
			button->setCompact(compact);
			button->resize(
				left - rail.left() - rail.right(),
				st::mzMusicRailRowHeight);
			button->moveToLeft(rail.left(), y, outer);
			y += button->height() + ((button == _rail.front())
				? st::mzMusicRailBackSkip
				: st::mzMusicRailRowSkip);
		}
		_railRect = style::rtlrect(0, 0, left, height(), outer);
	}

	const auto &padding = narrow
		? st::mzMusicPaddingNarrow
		: st::mzMusicPadding;
	const auto inner = std::max(
		outer - left - padding.left() - padding.right(),
		1);
	const auto searchWidth = std::min(inner, st::mzMusicSearchWidth);
	const auto searchTop = top + padding.top();
	_searchRect = style::rtlrect(
		left + padding.left(),
		searchTop,
		searchWidth,
		st::mzMusicSearchHeight,
		outer);
	_search->resizeToWidth(std::max(
		searchWidth - st::mzMusicSearchLeft - st::mzMusicSearchRight,
		1));
	_search->moveToLeft(
		left + padding.left() + st::mzMusicSearchLeft,
		searchTop + (st::mzMusicSearchHeight - _search->height()) / 2,
		outer);

	const auto scrollTop = searchTop
		+ st::mzMusicSearchHeight
		+ st::mzMusicSearchBottom;
	_scroll->setGeometry(style::rtlrect(
		left,
		scrollTop,
		outer - left,
		std::max(height() - scrollTop, 0),
		outer));

	_list->setChatsShown(!narrow);
	_content->resizeToWidth(outer - left);
}

void Music::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	p.fillRect(e->rect(), st::windowBg);
	p.fillRect(
		_railRect.intersected(e->rect()),
		st::windowBgOver);

	auto hq = PainterHighQualityEnabler(p);
	const auto outline = st::mzMusicSearchOutline;
	const auto half = outline / 2.;
	p.setBrush(st::windowBgOver);
	if (_search->hasFocus() || Ui::InFocusChain(_search.data())) {
		p.setPen(QPen(st::windowActiveTextFg->c, outline));
	} else {
		p.setPen(Qt::NoPen);
	}
	p.drawRoundedRect(
		QRectF(_searchRect).marginsRemoved({ half, half, half, half }),
		st::mzPlayerRadius,
		st::mzPlayerRadius);
	const auto &icon = st::mzMusicSearchIcon;
	const auto place = st::mzMusicSearchLeft;
	icon.paintInCenter(p, QRect(
		(style::RightToLeft()
			? (_searchRect.x() + _searchRect.width() - place)
			: _searchRect.x()),
		_searchRect.y(),
		place,
		_searchRect.height()));
}

} // namespace MZGram::Player
