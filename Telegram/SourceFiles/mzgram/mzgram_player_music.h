/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/object_ptr.h"
#include "base/timer.h"
#include "base/unique_qptr.h"
#include "data/data_audio_msg_id.h"
#include "data/data_messages.h"
#include "mtproto/sender.h"
#include "mzgram/mzgram_player_library_rules.h"
#include "mzgram/mzgram_player_rules.h"
#include "mzgram/mzgram_player_search_rules.h"
#include "mzgram/mzgram_player_stats_rules.h"
#include "mzgram/mzgram_player_youtube_rules.h"
#include "ui/rp_widget.h"

class HistoryItem;
class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Ui {
class FlatLabel;
class InputField;
class PopupMenu;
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

// Unified Music section: local library (Tracks, Playlists with Favorites,
// Albums, Artists, Folders) + Online (Telegram chats, Saved Messages,
// Downloaded, and YouTube Music in later stages).
class Music final : public Ui::RpWidget {
public:
	enum class Section {
		Tracks,
		Online,
		Playlists,
		Albums,
		Artists,
		Folders,
		Recap,
	};

	Music(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~Music();

	void setInnerFocus();
	void selectSection(Section section);
	void setSearchQuery(const QString &query);
	// The artist in the library, in YouTube Music or found by the name.
	void openArtist(const QueueTrack &track);

	// Demo state injection for automated UI scenes (zero network).
	void setDemoYouTubeHome(
		std::vector<SearchItem> items,
		bool loading = false,
		const QString &error = QString());
	void setDemoYouTubeBrowse(
		YouTubeBrowsePage page,
		bool loading = false,
		const QString &error = QString());
	void setDemoUnifiedSearch(
		const QString &query,
		std::vector<SearchItem> localItems,
		std::vector<SearchItem> telegramItems,
		std::vector<SearchItem> youtubeItems);
	void setDemoMultiSelect(std::vector<int> indices);
	void clearDemoStates();

	[[nodiscard]] rpl::producer<> closeRequests() const {
		return _closeRequests.events();
	}

protected:
	void resizeEvent(QResizeEvent *e) override;
	void paintEvent(QPaintEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;
	void dragEnterEvent(QDragEnterEvent *e) override;
	void dropEvent(QDropEvent *e) override;

private:
	class ActionPill;
	struct SearchStyle;
	class AlbumGrid;
	class DownloadsQueueCard;
	class GroupList;
	class PeerGrid;
	class QuickPicksGrid;
	class RailButton;
	class RecapCard;

	enum class OnlineSub {
		YouTube,
		Overview,
		Saved,
		Downloads,
	};
	enum class DetailKind {
		None,
		Favorites,
		Playlist,
		Album,
		Artist,
		Folder,
		TelegramPeer,
		YouTubeBrowse,
	};

	void setupRail();
	void setupSearch();
	void setupContent();
	void setupUpdates();

	void openSection(Section section);
	void openOnlineSub(OnlineSub sub);
	void openPeer(not_null<PeerData*> peer);
	void openDetail(DetailKind kind, const QString &key, const QString &title);
	void openYouTubeBrowse(const QString &browseId, const QString &title);
	void startYouTubeRadio(const QueueTrack &seed);
	void loadYouTubeHome(bool forceRefresh = false);
	void closeDetail();
	void queryChanged();
	void applyQuery();

	void pickAndAddFolder();
	void showSortMenu();
	void showSearchSourceMenu();
	void runUnifiedSearch();
	void setSearchKind(SearchKind kind);
	void setSearchSource(SearchSource source);
	void playDisplayedTracks(bool shuffle);
	void triggerRefresh();

	// Telegram online search & pagination.
	[[nodiscard]] PeerData *searchPeer() const;
	void restartTelegram();
	void loadMoreTelegram();
	void requestGlobal();
	void requestInPeer(not_null<PeerData*> peer);
	void addReceived(const std::vector<FullMsgId> &ids);
	void received();
	void failed();

	void scheduleRefresh();
	void refreshView();
	void refreshRailSelection();
	void refreshActionRow();
	void refreshDownloadsCard();
	void refreshMultiSelectBar();
	void refreshRecap();
	void setRecapPeriod(ListeningPeriod period);
	void saveRecapPng();
	void confirmClearRecap();
	void refreshPeers();
	void refreshTexts();
	[[nodiscard]] std::vector<QueueTrack> collectSelectedTracks() const;
	void showAddSelectedToPlaylistMenu();

	[[nodiscard]] std::vector<AudioMsgId> collectTelegramTracks() const;
	[[nodiscard]] std::vector<AudioMsgId> collectTelegramDownloads() const;
	[[nodiscard]] std::vector<QueueTrack> collectDisplayedLocalTracks() const;
	[[nodiscard]] bool matchesTelegram(const AudioMsgId &track) const;
	void fillLocalTrackMenu(not_null<Ui::PopupMenu*> menu, int index);
	void updateLayout();

	const not_null<Window::SessionController*> _controller;
	const not_null<Main::Session*> _session;
	MTP::Sender _api;

	std::vector<not_null<RailButton*>> _rail;
	const std::unique_ptr<SearchStyle> _searchStyle;
	object_ptr<Ui::InputField> _search;
	ActionPill *_refreshBtn = nullptr;
	const not_null<Ui::ScrollArea*> _scroll;
	Ui::VerticalLayout *_content = nullptr;

	// Online sub-tabs bar (YouTube / Overview / Saved / Downloads).
	Ui::SlideWrap<Ui::RpWidget> *_onlineBarWrap = nullptr;
	ActionPill *_onlineYouTubeBtn = nullptr;
	ActionPill *_onlineOverviewBtn = nullptr;
	ActionPill *_onlineSavedBtn = nullptr;
	ActionPill *_onlineDownloadsBtn = nullptr;

	// YouTube consent card (shown when !PlayerYouTube()).
	Ui::SlideWrap<Ui::RpWidget> *_ytConsentWrap = nullptr;
	ActionPill *_ytAllowBtn = nullptr;
	ActionPill *_ytTelegramOnlyBtn = nullptr;

	// Unified search filter row (shown only while searching).
	Ui::SlideWrap<Ui::RpWidget> *_searchFilterWrap = nullptr;
	ActionPill *_kindAllBtn = nullptr;
	ActionPill *_kindTracksBtn = nullptr;
	ActionPill *_kindAlbumsBtn = nullptr;
	ActionPill *_kindArtistsBtn = nullptr;
	ActionPill *_sourceBtn = nullptr;
	Ui::SlideWrap<Ui::FlatLabel> *_searchNoticeWrap = nullptr;

	// Detail header & action bar (single row: summary left, Play/Shuffle/Sort right).
	Ui::SlideWrap<Ui::RpWidget> *_actionBarWrap = nullptr;
	Ui::FlatLabel *_summary = nullptr;
	ActionPill *_backDetailBtn = nullptr;
	ActionPill *_playAllBtn = nullptr;
	ActionPill *_shuffleBtn = nullptr;
	ActionPill *_downloadAllBtn = nullptr;
	ActionPill *_sortBtn = nullptr;
	ActionPill *_newPlaylistBtn = nullptr;
	ActionPill *_renamePlaylistBtn = nullptr;
	ActionPill *_deletePlaylistBtn = nullptr;
	ActionPill *_addFolderBtn = nullptr;

	// Online YouTube Home: Quick picks 9-card grid + Recommended heading.
	Ui::SlideWrap<QuickPicksGrid> *_quickPicksWrap = nullptr;
	QuickPicksGrid *_quickPicks = nullptr;
	Ui::SlideWrap<Ui::FlatLabel> *_recHeadingWrap = nullptr;

	// Background YouTube download queue card.
	Ui::SlideWrap<DownloadsQueueCard> *_downloadsCardWrap = nullptr;
	DownloadsQueueCard *_downloadsCard = nullptr;

	// Multi-select bulk actions bar.
	Ui::SlideWrap<Ui::RpWidget> *_multiSelectWrap = nullptr;
	Ui::FlatLabel *_multiSelectCount = nullptr;
	ActionPill *_msPlayNextBtn = nullptr;
	ActionPill *_msAddQueueBtn = nullptr;
	ActionPill *_msAddPlaylistBtn = nullptr;
	ActionPill *_msDownloadBtn = nullptr;
	ActionPill *_msCancelBtn = nullptr;

	// Listening stats & Recap section.
	Ui::SlideWrap<Ui::RpWidget> *_recapBarWrap = nullptr;
	std::array<ActionPill*, 5> _recapPeriodBtns = {};
	ActionPill *_recapSaveBtn = nullptr;
	ActionPill *_recapClearBtn = nullptr;
	Ui::SlideWrap<RecapCard> *_recapCardWrap = nullptr;
	RecapCard *_recapCard = nullptr;
	ListeningPeriod _recapPeriod = ListeningPeriod::Season;

	Ui::SlideWrap<Ui::VerticalLayout> *_peersWrap = nullptr;
	PeerGrid *_peers = nullptr;
	Ui::SlideWrap<Ui::FlatLabel> *_headingWrap = nullptr;
	Ui::FlatLabel *_heading = nullptr;
	Ui::SlideWrap<AlbumGrid> *_albumsWrap = nullptr;
	AlbumGrid *_albums = nullptr;
	Ui::SlideWrap<GroupList> *_groupsWrap = nullptr;
	GroupList *_groups = nullptr;
	Ui::SlideWrap<TrackList> *_listWrap = nullptr;
	TrackList *_list = nullptr;
	Ui::SlideWrap<Ui::RpWidget> *_ytErrorWrap = nullptr;
	Ui::FlatLabel *_ytErrorLabel = nullptr;
	ActionPill *_ytRetryBtn = nullptr;
	Ui::SlideWrap<Ui::FlatLabel> *_empty = nullptr;

	Section _section = Section::Tracks;
	OnlineSub _onlineSub = OnlineSub::Overview;
	DetailKind _detailKind = DetailKind::None;
	QString _detailKey;
	QString _detailTitle;
	PeerData *_peer = nullptr;
	QString _query;
	base::Timer _queryTimer;
	SearchCoordinator _searchCoord;
	uint64_t _telegramSearchGen = 0;

	std::vector<QueueTrack> _displayedLocalTracks;
	std::vector<SearchItem> _displayedSearchGroups;
	std::vector<SearchItem> _ytHomeItems;
	bool _ytHomeLoading = false;
	bool _ytHomeLoaded = false;
	bool _hasSummary = false;
	bool _ytConsentDismissed = false;
	QString _ytHomeError;

	std::vector<YouTubeBrowsePage> _browseStack;
	bool _browseLoading = false;
	QString _browseError;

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
	base::unique_qptr<Ui::PopupMenu> _menu;

	rpl::event_stream<> _closeRequests;

};

} // namespace MZGram::Player
