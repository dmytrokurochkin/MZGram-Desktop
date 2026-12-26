/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/object_ptr.h"
#include "base/timer.h"
#include "data/data_audio_msg_id.h"
#include "data/data_messages.h"
#include "mtproto/sender.h"
#include "mzgram/mzgram_player_rules.h"
#include "ui/rp_widget.h"

class HistoryItem;
class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Ui {
class FlatLabel;
class InputField;
class ScrollArea;
class VerticalLayout;
template <typename Widget>
class SlideWrap;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace MZGram::Player {

class TrackList;

// Music of all the chats: the last added, by chat, Saved Messages, the
// downloaded files, with a search in what is loaded and on the server.
class Music final : public Ui::RpWidget {
public:
	Music(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~Music();

	void setInnerFocus();

	[[nodiscard]] rpl::producer<> closeRequests() const {
		return _closeRequests.events();
	}

protected:
	void resizeEvent(QResizeEvent *e) override;
	void paintEvent(QPaintEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	class RailButton;
	class PeerGrid;
	enum class Section {
		Overview,
		Saved,
		Downloads,
	};

	void setupRail();
	void setupSearch();
	void setupContent();
	void setupUpdates();

	void openSection(Section section);
	void openPeer(not_null<PeerData*> peer);
	void queryChanged();
	void applyQuery();

	// The chat to search in; null for all of them.
	[[nodiscard]] PeerData *searchPeer() const;
	void restart();
	void loadMore();
	void requestGlobal();
	void requestInPeer(not_null<PeerData*> peer);
	void addReceived(const std::vector<FullMsgId> &ids);
	void received();
	void failed();

	void scheduleRefresh();
	void refreshList();
	void refreshPeers();
	void refreshTexts();
	[[nodiscard]] std::vector<AudioMsgId> collectTracks() const;
	[[nodiscard]] std::vector<AudioMsgId> collectDownloads() const;
	[[nodiscard]] bool matches(const AudioMsgId &track) const;
	void updateLayout();

	const not_null<Window::SessionController*> _controller;
	const not_null<Main::Session*> _session;
	MTP::Sender _api;

	std::vector<not_null<RailButton*>> _rail;
	object_ptr<Ui::InputField> _search;
	const not_null<Ui::ScrollArea*> _scroll;
	Ui::VerticalLayout *_content = nullptr;
	Ui::SlideWrap<Ui::VerticalLayout> *_peersWrap = nullptr;
	PeerGrid *_peers = nullptr;
	Ui::FlatLabel *_heading = nullptr;
	TrackList *_list = nullptr;
	Ui::SlideWrap<Ui::FlatLabel> *_empty = nullptr;

	Section _section = Section::Overview;
	PeerData *_peer = nullptr;
	QString _query;
	base::Timer _queryTimer;

	// Everything received while Music is open, the search looks in it at
	// once, before the server answers.
	std::vector<FullMsgId> _known;
	base::flat_set<FullMsgId> _knownSet;
	std::vector<FullMsgId> _results;
	base::flat_set<FullMsgId> _resultsSet;
	std::vector<not_null<PeerData*>> _withMusic;

	mtpRequestId _requestId = 0;
	int32 _offsetRate = 0;
	Data::MessagePosition _offsetPosition;
	MsgId _offsetId = 0;
	int _pages = 0;
	bool _loaded = false;
	bool _loadScheduled = false;
	bool _refreshScheduled = false;

	WidthClass _width = WidthClass::Wide;
	QRect _railRect;
	QRect _searchRect;

	rpl::event_stream<> _closeRequests;

};

} // namespace MZGram::Player
