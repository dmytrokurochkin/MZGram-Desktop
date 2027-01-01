/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/tests/mzgram_ui_scenes.h"

#if defined _DEBUG || defined TDESKTOP_RELEASE_TEST_HARNESS

#include "api/api_common.h"
#include "api/api_news_feed.h"
#include "api/api_news_interests.h"
#include "api/api_news_settings.h"
#include "apiwrap.h"
#include "boxes/create_poll_box.h"
#include "boxes/filters/edit_filter_box.h"
#include "boxes/contacts_box.h"
#include "boxes/peers/edit_peer_info_box.h"
#include "chat_helpers/tabbed_panel.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_chat_filters.h"
#include "data/data_folder.h"
#include "data/data_poll.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_news_list.h"
#include "dialogs/dialogs_news_section.h"
#include "history/admin_log/history_admin_log_section.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_pinned_section.h"
#include "history/view/history_view_scheduled_section.h"
#include "info/info_controller.h"
#include "info/info_memento.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "menu/menu_send_details.h"
#include "storage/storage_shared_media.h"
#include "ui/layers/generic_box.h"
#include "window/window_controller.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"

namespace MZGram::Test {
namespace {

template <typename Tag, typename Tag::Type Field>
struct Reach {
	friend typename Tag::Type Get(Tag) {
		return Field;
	}
};
struct NewsApplyPage {
	using Type = void (Dialogs::NewsList::*)(const Api::NewsFeedPage &);
	friend Type Get(NewsApplyPage);
};
struct InterestsList {
	using Type = std::vector<Api::NewsInterestCategory>
		Api::NewsInterests::*;
	friend Type Get(InterestsList);
};
struct InterestsStatus {
	using Type = rpl::variable<Api::NewsInterestsStatus>
		Api::NewsInterests::*;
	friend Type Get(InterestsStatus);
};
struct ExpandedView {
	using Type = rpl::variable<std::optional<bool>> Api::NewsSettings::*;
	friend Type Get(ExpandedView);
};
template struct Reach<NewsApplyPage, &Dialogs::NewsList::applyPage>;
template struct Reach<InterestsList, &Api::NewsInterests::_categories>;
template struct Reach<InterestsStatus, &Api::NewsInterests::_status>;
template struct Reach<ExpandedView, &Api::NewsSettings::_expandedView>;

[[nodiscard]] Window::SessionController *Controller() {
	const auto window = Core::App().activePrimaryWindow();
	return window ? window->sessionController() : nullptr;
}

[[nodiscard]] Main::Session &Session() {
	return Controller()->session();
}

[[nodiscard]] not_null<History*> ChatHistory(uint64 id, bool channel) {
	return Session().data().history(channel
		? peerFromChannel(ChannelId(id))
		: peerFromUser(UserId(id)));
}

void OpenNews(bool expanded) {
	Session().api().newsSettings().*Get(ExpandedView())
		= std::make_optional(expanded);
	Controller()->openNews();
}

void FillNews(int interests, bool posts) {
	auto &api = Session().api().newsInterests();
	api.*Get(InterestsList()) = {
		{ 1, u"Technology"_q, QString::fromUtf8("\xf0\x9f\x92\xbb") },
		{ 2, u"Science"_q, QString::fromUtf8("\xf0\x9f\x94\xac") },
		{ 3, u"City and travel"_q, QString::fromUtf8("\xe2\x9c\x88") },
		{ 4, u"Music"_q, QString::fromUtf8("\xf0\x9f\x8e\xb5") },
		{ 5, u"Food"_q, QString::fromUtf8("\xf0\x9f\x8d\x8e") },
		{ 6, u"Sport"_q, QString::fromUtf8("\xe2\x9a\xbd") },
	};
	api.*Get(InterestsStatus()) = Api::NewsInterestsStatus::Loaded;

	auto page = Api::NewsFeedPage();
	if (posts) {
		for (const auto id : { kSceneNewsChannel, kSceneChannel }) {
			for (const auto &block : ChatHistory(id, true)->blocks) {
				for (const auto &view : block->messages) {
					page.ids.push_back(view->data()->fullId());
					page.ranks.push_back(int(page.ranks.size()));
				}
			}
		}
	}
	page.units = int(page.ids.size());
	page.interests = interests;
	const auto root = Core::App().activePrimaryWindow()->widget().get();
	for (const auto child : root->findChildren<QWidget*>()) {
		const auto list = dynamic_cast<Dialogs::NewsList*>(child);
		if (list && list->isVisible()) {
			(list->*Get(NewsApplyPage()))(page);
			return;
		}
	}
	LOG(("TEST_RESULT: FAIL news list not found"));
}

void CloseNews() {
	Controller()->closeNews();
}

void ShowMedia(Storage::SharedMediaType type) {
	// What the server would answer about this chat.
	const auto history = ChatHistory(kSceneDirectChat, false);
	auto ids = std::vector<MsgId>();
	for (const auto &block : history->blocks) {
		for (const auto &view : block->messages) {
			if (view->data()->sharedMediaTypes().test(type)) {
				ids.push_back(view->data()->id);
			}
		}
	}
	const auto count = int(ids.size());
	Session().storage().add(Storage::SharedMediaAddSlice(
		history->peer->id,
		MsgId(0),
		PeerId(0),
		type,
		std::move(ids),
		{ MsgId(0), ServerMaxMsgId },
		count));
	Controller()->showSection(std::make_shared<Info::Memento>(
		history->peer,
		Info::Section(type)));
}

} // namespace

std::vector<Scene> MoreScenes() {
	const auto wide = QSize(1100, 760);
	const auto tall = QSize(1000, 1100);
	auto result = std::vector<Scene>();
	const auto add = [&](
			QString name,
			QSize size,
			Fn<void()> open,
			Fn<void()> afterSettle = nullptr,
			Fn<void()> cleanup = nullptr) {
		result.push_back({
			.name = name,
			.size = size,
			.open = std::move(open),
			.afterSettle = std::move(afterSettle),
			.cleanup = std::move(cleanup),
		});
	};

	// News.
	add(u"news"_q, tall, [] {
		OpenNews(false);
	}, [] { FillNews(2, true); }, CloseNews);
	add(u"news_expanded"_q, tall, [] {
		OpenNews(true);
	}, [] { FillNews(-1, true); }, CloseNews);
	add(u"news_narrow"_q, QSize(400, 760), [] {
		OpenNews(false);
	}, [] { FillNews(-1, true); }, CloseNews);
	add(u"news_empty"_q, wide, [] {
		OpenNews(false);
	}, [] { FillNews(-1, false); }, CloseNews);

	// Other lists and sections.
	add(u"archive"_q, wide, [] {
		const auto folder = Session().data().folder(Data::Folder::kId);
		for (const auto id : { 1007, 1008, 1009 }) {
			ChatHistory(id, false)->setFolder(folder);
		}
		Controller()->openFolder(folder);
	}, nullptr, [] {
		Controller()->closeFolder();
		for (const auto id : { 1007, 1008, 1009 }) {
			ChatHistory(id, false)->clearFolder();
		}
	});
	add(u"saved"_q, wide, [] {
		Controller()->showPeerHistory(Session().user()->id);
	});
	add(u"chat_search"_q, wide, [] {
		Controller()->searchInChat(ChatHistory(kSceneDirectChat, false));
	}, nullptr, [] {
		Controller()->searchMessages(QString(), Dialogs::Key());
	});
	add(u"scheduled"_q, wide, [] {
		Controller()->showSection(
			std::make_shared<HistoryView::ScheduledMemento>(
				ChatHistory(kSceneDirectChat, false)));
	});
	add(u"pinned"_q, wide, [] {
		Controller()->showSection(
			std::make_shared<HistoryView::PinnedMemento>(
				ChatHistory(kSceneDirectChat, false)));
	});
	add(u"media_photos"_q, tall, [] {
		ShowMedia(Storage::SharedMediaType::Photo);
	});
	add(u"media_files"_q, tall, [] {
		ShowMedia(Storage::SharedMediaType::File);
	});
	add(u"media_music"_q, tall, [] {
		ShowMedia(Storage::SharedMediaType::MusicFile);
	});
	add(u"emoji_panel"_q, wide, [] {
		Controller()->showPeerHistory(
			ChatHistory(kSceneDirectChat, false)->peer->id);
	}, [] {
		const auto root = Core::App().activePrimaryWindow()->widget().get();
		for (const auto child : root->findChildren<QWidget*>()) {
			if (const auto panel = dynamic_cast<ChatHelpers::TabbedPanel*>(
					child)) {
				panel->showAnimated();
				return;
			}
		}
	});
	result.back().settle = crl::time(1500);

	// Dialogs.
	add(u"box_contacts"_q, wide, [] {
		Controller()->show(PrepareContactsBox(Controller()));
	});
	add(u"box_forward"_q, wide, [] {
		auto ids = MessageIdsList();
		const auto history = ChatHistory(kSceneDirectChat, false);
		ids.push_back(history->lastMessage()->fullId());
		Window::ShowForwardMessagesBox(Controller(), std::move(ids));
	});
	add(u"box_poll"_q, tall, [] {
		Controller()->show(Box<CreatePollBox>(
			Controller(),
			ChatHistory(kSceneGroup, true)->peer,
			PollData::Flags(),
			PollData::Flags(),
			rpl::single(0),
			Api::SendType::Normal,
			SendMenu::Details()));
	});
	add(u"box_folder"_q, tall, [] {
		Controller()->show(Box(
			EditFilterBox,
			not_null(Controller()),
			Data::ChatFilter(),
			Fn<void(const Data::ChatFilter &)>(
				[](const Data::ChatFilter &) {}),
			Fn<void(
				const Data::ChatFilter &,
				Fn<void(Data::ChatFilter)>)>(nullptr)));
	});
	add(u"toast"_q, wide, [] {
		Controller()->showPeerHistory(
			ChatHistory(kSceneDirectChat, false)->peer->id);
	}, [] {
		Controller()->showToast(u"Message copied to clipboard."_q);
	});
	add(u"lock"_q, wide, [] {
		Core::App().activePrimaryWindow()->widget()->setupPasscodeLock();
	}, nullptr, [] {
		Core::App().activePrimaryWindow()->widget()->clearPasscodeLock();
	});
	return result;
}

} // namespace MZGram::Test

#endif // _DEBUG || TDESKTOP_RELEASE_TEST_HARNESS
