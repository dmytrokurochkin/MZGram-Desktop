/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/tests/mzgram_ui_scenes.h"

#if defined _DEBUG || defined TDESKTOP_RELEASE_TEST_HARNESS

#include "base/unique_qptr.h"
#include "base/unixtime.h"
#include "calls/calls_box_controller.h"
#include "calls/calls_call.h"
#include "calls/calls_panel.h"
#include "calls/group/calls_group_call.h"
#include "calls/group/calls_group_common.h"
#include "calls/group/calls_group_panel.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_channel.h"
#include "data/data_document.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_photo.h"
#include "data/data_replies_list.h"
#include "data/data_saved_music.h"
#include "data/data_session.h"
#include "data/data_stories.h"
#include "data/data_story.h"
#include "data/data_user.h"
#include "export/export_settings.h"
#include "export/view/export_view_content.h"
#include "export/view/export_view_progress.h"
#include "export/view/export_view_settings.h"
#include "history/admin_log/history_admin_log_inner.h"
#include "history/admin_log/history_admin_log_section.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_chat_section.h"
#include "intro/intro_code.h"
#include "intro/intro_password_check.h"
#include "intro/intro_phone.h"
#include "intro/intro_signup.h"
#include "intro/intro_step.h"
#include "intro/intro_widget.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "mainwidget.h"
#include "mainwindow.h"
#include "media/player/media_player_instance.h"
#include "media/view/media_view_overlay_widget.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_player_engine.h"
#include "mzgram/mzgram_player_widgets.h"
#include "storage/localimageloader.h"
#include "test/test_agent.h"
#include "test/test_log.h"
#include "window/window_lock_widgets.h"
#include "ui/gl/gl_detection.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/fields/password_input.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/rp_window.h"
#include "ui/widgets/separate_panel.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "styles/style_export.h"
#include "styles/style_intro.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"

#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtCore/QTimer>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QApplication>

namespace MZGram::Test {
namespace {

constexpr auto kForum = uint64(2004);
constexpr auto kStoryAuthor = uint64(1003);
constexpr auto kHeavySettle = crl::time(1500);

template <typename Tag, typename Tag::Type Field>
struct Reach {
	friend typename Tag::Type Get(Tag) {
		return Field;
	}
};
struct IntroData {
	using Type = Intro::details::Data Intro::Widget::*;
	friend Type Get(IntroData);
};
struct IntroMove {
	using Type = void (Intro::Widget::*)(
		Intro::details::Step*,
		Intro::details::StackAction,
		Intro::details::Animate);
	friend Type Get(IntroMove);
};
struct RepliesIds {
	using Type = std::vector<MsgId> Data::RepliesList::*;
	friend Type Get(RepliesIds);
};
struct RepliesBefore {
	using Type = std::optional<int> Data::RepliesList::*;
	friend Type Get(RepliesBefore);
};
struct RepliesAfter {
	using Type = std::optional<int> Data::RepliesList::*;
	friend Type Get(RepliesAfter);
};
struct RepliesCount {
	using Type = rpl::variable<std::optional<int>> Data::RepliesList::*;
	friend Type Get(RepliesCount);
};
struct AppViewer {
	using Type = std::unique_ptr<Media::View::OverlayWidget>
		Core::Application::*;
	friend Type Get(AppViewer);
};
struct CallStateField {
	using Type = rpl::variable<Calls::Call::State> Calls::Call::*;
	friend Type Get(CallStateField);
};
struct CallTypeField {
	using Type = Calls::CallType Calls::Call::*;
	friend Type Get(CallTypeField);
};
struct CallStartField {
	using Type = crl::time Calls::Call::*;
	friend Type Get(CallStartField);
};
struct CallBarsField {
	using Type = rpl::variable<int> Calls::Call::*;
	friend Type Get(CallBarsField);
};
struct CallPrintField {
	using Type = uint64 Calls::Call::*;
	friend Type Get(CallPrintField);
};
struct CallKeyField {
	using Type = bytes::vector Calls::Call::*;
	friend Type Get(CallKeyField);
};
struct MainCall {
	using Type = void (MainWidget::*)(Calls::Call*);
	friend Type Get(MainCall);
};
struct PhoneRefused {
	using Type = void (Intro::details::PhoneWidget::*)(
		rpl::producer<QString>);
	friend Type Get(PhoneRefused);
};
struct LockRefused {
	using Type = void (Window::PasscodeLockWidget::*)();
	friend Type Get(LockRefused);
};
struct PasswordRefused {
	using Type = void (Intro::details::PasswordCheckWidget::*)(
		const MTP::Error&);
	friend Type Get(PasswordRefused);
};
struct MyMusic {
	using Type = std::vector<DocumentId> Data::SavedMusic::*;
	friend Type Get(MyMusic);
};
template struct Reach<CallStateField, &Calls::Call::_state>;
template struct Reach<CallTypeField, &Calls::Call::_type>;
template struct Reach<CallStartField, &Calls::Call::_startTime>;
template struct Reach<CallBarsField, &Calls::Call::_signalBarCount>;
template struct Reach<CallPrintField, &Calls::Call::_keyFingerprint>;
template struct Reach<CallKeyField, &Calls::Call::_ga>;
template struct Reach<MainCall, &MainWidget::setCurrentCall>;
template struct Reach<
	PhoneRefused,
	&Intro::details::PhoneWidget::showPhoneError>;
template struct Reach<LockRefused, &Window::PasscodeLockWidget::error>;
template struct Reach<
	PasswordRefused,
	&Intro::details::PasswordCheckWidget::pwdSubmitFail>;
template struct Reach<MyMusic, &Data::SavedMusic::_myIds>;
template struct Reach<IntroData, &Intro::Widget::_data>;
template struct Reach<IntroMove, &Intro::Widget::moveToStep>;
template struct Reach<RepliesIds, &Data::RepliesList::_list>;
template struct Reach<RepliesBefore, &Data::RepliesList::_skippedBefore>;
template struct Reach<RepliesAfter, &Data::RepliesList::_skippedAfter>;
template struct Reach<RepliesCount, &Data::RepliesList::_fullCount>;
template struct Reach<AppViewer, &Core::Application::_mediaView>;

using LogEvents = QVector<MTPChannelAdminLogEvent>;

// The direction is a private type, so it is only deduced, never named.
template <typename Direction>
void CallAddEvents(
		AdminLog::InnerWidget *widget,
		void (AdminLog::InnerWidget::*method)(Direction, const LogEvents &),
		const LogEvents &events) {
	(widget->*method)(Direction(), events);
}
void AddLogEvents(AdminLog::InnerWidget *widget, const LogEvents &events);
template <auto Method>
struct LogEventsReach {
	friend void AddLogEvents(
			AdminLog::InnerWidget *widget,
			const LogEvents &events) {
		CallAddEvents(widget, Method, events);
	}
};
template struct LogEventsReach<&AdminLog::InnerWidget::addEvents>;

[[nodiscard]] Window::SessionController *Controller() {
	const auto window = Core::App().activePrimaryWindow();
	return window ? window->sessionController() : nullptr;
}

[[nodiscard]] Main::Session &Session() {
	return Controller()->session();
}

// Made-up data.

[[nodiscard]] MTPMessage TextMessage(
		uint64 channel,
		int id,
		uint64 from,
		const QString &text,
		int minutes,
		int topic = 0,
		int replyTo = 0) {
	using Flag = MTPDmessage::Flag;
	using ReplyFlag = MTPDmessageReplyHeader::Flag;
	const auto to = replyTo ? replyTo : topic;
	const auto reply = to
		? MTP_messageReplyHeader(
			MTP_flags(ReplyFlag::f_reply_to_msg_id
				| ((topic && topic != to)
					? ReplyFlag::f_reply_to_top_id
					: ReplyFlag())
				| ((channel == kForum)
					? ReplyFlag::f_forum_topic
					: ReplyFlag())),
			MTP_int(to),
			MTPPeer(),
			MTPMessageFwdHeader(),
			MTPMessageMedia(),
			MTP_int(topic),
			MTPstring(), // quote_text
			MTPVector<MTPMessageEntity>(),
			MTPint(), // quote_offset
			MTPint(), // todo_item_id
			MTPbytes(), // poll_option
			MTPVector<MTPRichText>())
		: MTPMessageReplyHeader();
	return MTP_message(
		MTP_flags(Flag::f_from_id
			| ((from == kSceneSelf) ? Flag::f_out : Flag())
			| (to ? Flag::f_reply_to : Flag())),
		MTP_int(id),
		MTP_peerUser(MTP_long(from)),
		MTPint(), // from_boosts_applied
		MTPstring(), // from_rank
		MTP_peerChannel(MTP_long(channel)),
		MTPPeer(), // saved_peer_id
		MTPMessageFwdHeader(),
		MTPlong(), // via_bot_id
		MTPlong(), // via_business_bot_id
		MTPPeer(), // guestchat_via_from
		reply,
		MTP_int(base::unixtime::now() - minutes * 60),
		MTP_string(text),
		MTP_messageMediaEmpty(),
		MTPReplyMarkup(),
		MTPVector<MTPMessageEntity>(),
		MTPint(), // views
		MTPint(), // forwards
		MTPMessageReplies(),
		MTPint(), // edit_date
		MTPstring(), // post_author
		MTPlong(), // grouped_id
		MTPMessageReactions(),
		MTPVector<MTPRestrictionReason>(),
		MTPint(), // ttl_period
		MTPint(), // quick_reply_shortcut_id
		MTPlong(), // effect
		MTPFactCheck(),
		MTPint(), // report_delivery_until_date
		MTPlong(), // paid_message_stars
		MTPSuggestedPost(),
		MTPint(), // schedule_repeat_period
		MTPstring(), // summary_from_language
		MTPRichMessage());
}

[[nodiscard]] MTPChat ForumChat() {
	using Flag = MTPDchannel::Flag;
	return MTP_channel(
		MTP_flags(Flag::f_access_hash
			| Flag::f_participants_count
			| Flag::f_megagroup
			| Flag::f_forum),
		MTP_long(kForum),
		MTP_long(kForum),
		MTP_string(u"Neighbours"_q),
		MTPstring(), // username
		MTP_chatPhotoEmpty(),
		MTP_int(base::unixtime::now() - 86400 * 30),
		MTPVector<MTPRestrictionReason>(),
		MTPChatAdminRights(),
		MTPChatBannedRights(), // banned_rights
		MTPChatBannedRights(), // default_banned_rights
		MTP_int(312),
		MTPVector<MTPUsername>(),
		MTPRecentStory(),
		MTPPeerColor(), // color
		MTPPeerColor(), // profile_color
		MTPEmojiStatus(),
		MTPint(), // level
		MTPint(), // subscription_until_date
		MTPlong(), // bot_verification_icon
		MTPlong(), // send_paid_messages_stars
		MTPlong(), // linked_monoforum_id
		MTPlong(), // linked_community_id
		MTPint()); // pinned_msg_id
}

struct TopicData {
	int id = 0;
	QString title;
	int color = 0;
	QString last;
	uint64 from = 0;
	int minutes = 0;
	int unread = 0;
	bool pinned = false;
	bool closed = false;
};

[[nodiscard]] std::vector<TopicData> Topics() {
	return {
		{ 1, u"General"_q, 0x6FB9F0, u"Welcome to everyone who joined this week"_q, 1003, 6, 2, true },
		{ 10, u"Repairs and maintenance of the building"_q, 0xFFD67E, u"The lift will be checked on Tuesday from nine to noon"_q, 1004, 14, 5 },
		{ 20, u"Parking"_q, 0xCB86DB, u"Place 14 is free until Friday"_q, kSceneSelf, 41 },
		{ 30, u"Кіт та собаки"_q, 0x8EEE98, u"Хто загубив рудого кота?"_q, 1003, 75, 18 },
		{ 40, u"Old announcements"_q, 0xFB6F5F, u"Closed until spring"_q, 1004, 2900, 0, false, true },
	};
}

not_null<Data::Forum*> PrepareForum() {
	auto &data = Session().data();
	const auto peer = data.processChat(ForumChat());
	auto messages = QVector<MTPMessage>();
	auto topics = QVector<MTPForumTopic>();
	using Flag = MTPDforumTopic::Flag;
	for (const auto &topic : Topics()) {
		const auto top = topic.id + 5;
		messages.push_back(TextMessage(
			kForum,
			top,
			topic.from,
			topic.last,
			topic.minutes,
			(topic.id == 1) ? 0 : topic.id));
		topics.push_back(MTP_forumTopic(
			MTP_flags((topic.pinned ? Flag::f_pinned : Flag())
				| (topic.closed ? Flag::f_closed : Flag())),
			MTP_int(topic.id),
			MTP_int(base::unixtime::now() - 86400),
			MTP_peerChannel(MTP_long(kForum)),
			MTP_string(topic.title),
			MTP_int(topic.color),
			MTPlong(), // icon_emoji_id
			MTP_int(top),
			MTP_int(topic.unread ? (top - 1) : top),
			MTP_int(top),
			MTP_int(topic.unread),
			MTP_int(0), // unread_mentions_count
			MTP_int(0), // unread_reactions_count
			MTP_int(0), // unread_poll_votes_count
			MTP_peerUser(MTP_long(topic.from)),
			MTP_peerNotifySettings(
				MTP_flags(0),
				MTPBool(),
				MTPBool(),
				MTPint(),
				MTPNotificationSound(),
				MTPNotificationSound(),
				MTPNotificationSound(),
				MTPBool(),
				MTPBool(),
				MTPNotificationSound(),
				MTPNotificationSound(),
				MTPNotificationSound()),
			MTPDraftMessage()));
	}
	data.processMessages(
		MTP_vector<MTPMessage>(messages),
		NewMessageType::Existing);
	const auto forum = peer->forum();
	forum->applyReceivedTopics(MTP_vector<MTPForumTopic>(topics));
	return forum;
}

// What the server would answer about one thread, the newest first.
void FillReplies(
		not_null<Data::RepliesList*> list,
		uint64 channel,
		int root,
		int firstId) {
	struct Line {
		uint64 from = 0;
		QString text;
	};
	const auto lines = std::vector<Line>{
		{ 1003, u"Is somebody at home on Tuesday morning?"_q },
		{ 1004, u"I am, until eleven"_q },
		{ 1004, u"After that my neighbour has the keys"_q },
		{ kSceneSelf, u"Good, then I will write to the office that they can come at nine"_q },
		{ 1003, u"Дякую, дуже допомогли"_q },
	};
	auto messages = QVector<MTPMessage>();
	auto ids = std::vector<MsgId>();
	for (auto i = 0; i != int(lines.size()); ++i) {
		messages.push_back(TextMessage(
			channel,
			firstId + i,
			lines[i].from,
			lines[i].text,
			30 - i * 4,
			root,
			(i == 1) ? firstId : 0));
		ids.insert(begin(ids), MsgId(firstId + i));
	}
	Session().data().processMessages(
		MTP_vector<MTPMessage>(messages),
		NewMessageType::Existing);
	list.get()->*Get(RepliesIds()) = std::move(ids);
	list.get()->*Get(RepliesBefore()) = 0;
	list.get()->*Get(RepliesAfter()) = 0;
	(list.get()->*Get(RepliesCount())) = int(lines.size());
}

[[nodiscard]] not_null<History*> GroupHistory() {
	return Session().data().history(
		peerFromChannel(ChannelId(kSceneGroup)));
}

void OpenReplies() {
	const auto history = GroupHistory();
	const auto root = history->blocks.front()->messages.front()->data();
	const auto list = std::make_shared<Data::RepliesList>(history, root->id);
	FillReplies(list.get(), kSceneGroup, root->id.bare, 300);
	auto memento = std::make_shared<HistoryView::ChatMemento>(
		HistoryView::ChatViewId{
			.history = history,
			.repliesRootId = root->id,
		});
	memento->setReplies(list);
	Controller()->showSection(std::move(memento));
}

void FillAdminLog() {
	const auto event = [](
			int id,
			uint64 user,
			int minutes,
			MTPChannelAdminLogEventAction action) {
		return MTP_channelAdminLogEvent(
			MTP_long(id),
			MTP_int(base::unixtime::now() - minutes * 60),
			MTP_long(user),
			action);
	};
	const auto message = [](int id, const QString &text) {
		return TextMessage(kSceneGroup, id, 1004, text, 200);
	};
	const auto events = LogEvents{
		event(6, 1003, 5, MTP_channelAdminLogEventActionDeleteMessage(
			message(401, u"Cheap tickets, write to me"_q))),
		event(5, 1003, 12, MTP_channelAdminLogEventActionEditMessage(
			message(402, u"We meet at seven"_q),
			message(402, u"We meet at eight, not at seven"_q))),
		event(4, 1004, 50, MTP_channelAdminLogEventActionToggleSlowMode(
			MTP_int(0),
			MTP_int(30))),
		event(3, 1004, 90, MTP_channelAdminLogEventActionParticipantJoin()),
		event(2, 1003, 300, MTP_channelAdminLogEventActionChangeAbout(
			MTP_string(u"A trip to the lake"_q),
			MTP_string(u"A trip to the lake, two days with tents"_q))),
		event(1, 1003, 320, MTP_channelAdminLogEventActionChangeTitle(
			MTP_string(u"Trip"_q),
			MTP_string(u"Weekend trip"_q))),
	};
	const auto root = Core::App().activePrimaryWindow()->widget().get();
	for (const auto child : root->findChildren<QWidget*>()) {
		if (const auto inner = dynamic_cast<AdminLog::InnerWidget*>(child)) {
			AddLogEvents(inner, events);
			return;
		}
	}
	LOG(("TEST_RESULT: FAIL admin log list not found"));
}

// Login. The signed in account stays as it is, the steps lie above it.

base::unique_qptr<Intro::Widget> IntroShown;
Media::Player::FloatDelegate *IntroFloatBefore = nullptr;

void OpenIntro(Intro::EnterPoint point) {
	const auto window = Core::App().activePrimaryWindow();
	const auto body = window->widget()->bodyWidget();
	IntroFloatBefore = window->floatPlayerDelegate();
	IntroShown = base::make_unique_q<Intro::Widget>(
		body,
		window,
		&window->account(),
		point,
		nullptr);
	IntroShown->setGeometry(body->rect());
	IntroShown->raise();
}

void CloseIntro() {
	IntroShown = nullptr;
	if (const auto before = base::take(IntroFloatBefore)) {
		Core::App().activePrimaryWindow()->setDefaultFloatPlayerDelegate(
			before);
	}
}

template <typename Step>
void OpenIntroStep() {
	OpenIntro(Intro::EnterPoint::Phone);
	const auto widget = IntroShown.get();
	auto &data = widget->*Get(IntroData());
	data.phone = u"9996610000"_q;
	data.phoneHash = "demo"_q;
	data.codeByTelegram = true;
	data.pwdState.hasPassword = true;
	data.pwdState.hint = u"first bicycle"_q;
	(widget->*Get(IntroMove()))(
		new Step(widget, &Core::App().activePrimaryWindow()->account(), &data),
		Intro::details::StackAction::Forward,
		Intro::details::Animate::Forward);
}

// Media viewer and stories.

Media::View::OverlayWidget *Viewer() {
	static auto Created = false;
	auto &viewer = Core::App().*Get(AppViewer());
	if (!Created) {
		// A hidden window has no graphics card frames, so the viewer
		// is painted by the processor here.
		Created = true;
		Ui::GL::ForceDisable(true);
		viewer = nullptr;
		viewer = std::make_unique<Media::View::OverlayWidget>();
		::Test::PrepareWindow(viewer->widget()->window());
	}
	return viewer.get();
}

[[nodiscard]] QWidget *ViewerWindow() {
	return Viewer()->widget()->window();
}

void CloseViewer() {
	Core::App().hideMediaView();
}

void OpenPhoto() {
	(void)Viewer();
	const auto history = Session().data().history(
		peerFromUser(UserId(kSceneDirectChat)));
	for (const auto &block : history->blocks) {
		for (const auto &view : block->messages) {
			const auto item = view->data();
			const auto media = item->media();
			if (const auto photo = media ? media->photo() : nullptr) {
				Controller()->openPhoto(photo, { item->fullId() });
				return;
			}
		}
	}
	LOG(("TEST_RESULT: FAIL photo message not found"));
}

[[nodiscard]] QImage StoryPicture(int index) {
	auto result = QImage(720, 1280, QImage::Format_RGB32);
	auto p = QPainter(&result);
	auto sky = QLinearGradient(0, 0, 0, 1280);
	sky.setColorAt(0., index ? QColor(0x1f, 0x4e, 0x5f) : QColor(0x35, 0x5c, 0x7d));
	sky.setColorAt(1., index ? QColor(0xf2, 0xc1, 0x4e) : QColor(0xc0, 0x6c, 0x84));
	p.fillRect(result.rect(), sky);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0x1b, 0x26, 0x31));
	p.drawPolygon(QPolygon()
		<< QPoint(0, 1280) << QPoint(0, 980) << QPoint(240, 760)
		<< QPoint(460, 1000) << QPoint(720, 820) << QPoint(720, 1280));
	return result;
}

void AddStories(uint64 userId, int count) {
	using Flag = MTPDstoryItem::Flag;
	auto &data = Session().data();
	auto stories = QVector<MTPStoryItem>();
	const auto now = base::unixtime::now();
	for (auto i = 0; i != count; ++i) {
		const auto image = StoryPicture(i % 2);
		const auto size = [&](const char *letter) {
			return MTP_photoSize(
				MTP_string(letter),
				MTP_int(image.width()),
				MTP_int(image.height()),
				MTP_int(1024));
		};
		const auto id = userId * 1000 + i;
		const auto photo = MTP_photo(
			MTP_flags(0),
			MTP_long(id),
			MTP_long(id),
			MTP_bytes(),
			MTP_int(now),
			MTP_vector<MTPPhotoSize>({ size("m"), size("x"), size("y") }),
			MTPVector<MTPVideoSize>(),
			MTP_int(2));
		auto thumbs = PreparedPhotoThumbs();
		for (const auto letter : { 'm', 'x', 'y' }) {
			thumbs.emplace(letter, PreparedPhotoThumb{ .image = image });
		}
		data.processPhoto(photo, thumbs);
		stories.push_back(MTP_storyItem(
			MTP_flags(Flag::f_caption | Flag::f_public),
			MTP_int(i + 1),
			MTP_int(now - 3600 * (count - i)),
			MTPPeer(), // from_id
			MTPStoryFwdHeader(),
			MTP_int(now + 3600 * 12),
			MTP_string(u"Morning above the lake, the first warm day this year"_q),
			MTPVector<MTPMessageEntity>(),
			MTP_messageMediaPhoto(
				MTP_flags(MTPDmessageMediaPhoto::Flag::f_photo),
				photo,
				MTPint(), // ttl_seconds
				MTPDocument()), // video
			MTPVector<MTPMediaArea>(),
			MTPVector<MTPPrivacyRule>(),
			MTPStoryViews(),
			MTPReaction(),
			MTPVector<MTPint>(), // albums
			MTPDocument())); // music
	}
	const auto peer = data.peer(peerFromUser(UserId(userId)));
	const MTPPeerStories loaded = MTP_peerStories(
		MTP_flags(0),
		MTP_peerUser(MTP_long(userId)),
		MTPint(), // max_read_id
		MTP_vector<MTPStoryItem>(stories));
	data.stories().apply(peer, &loaded);
}

void RemoveStories() {
	auto &data = Session().data();
	for (const auto id : { kStoryAuthor, uint64(1004) }) {
		data.stories().apply(
			data.peer(peerFromUser(UserId(id))),
			static_cast<const MTPPeerStories*>(nullptr));
	}
}

void OpenStory() {
	(void)Viewer();
	AddStories(kStoryAuthor, 3);
	AddStories(1004, 1);
	Controller()->openPeerStory(
		Session().data().peer(peerFromUser(UserId(kStoryAuthor))),
		1,
		{ Data::StoriesContextPeer() });
}

// Export.

base::unique_qptr<Ui::SeparatePanel> ExportPanel;

void OpenExport(bool progress) {
	ExportPanel = base::make_unique_q<Ui::SeparatePanel>(
		Ui::SeparatePanelArgs());
	const auto panel = ExportPanel.get();
	::Test::PrepareWindow(panel);
	panel->setInnerSize(st::exportPanelSize);
	if (progress) {
		panel->setTitle(tr::lng_export_progress_title());
		auto content = Export::View::Content();
		content.rows = {
			{ u"main"_q, u"Chats"_q, u"12 / 48"_q, 0.25 },
			{ u"chat"_q, u"Weekend trip"_q, u"1204 / 5300"_q, 0.23 },
			{ u"file"_q, u"video_2026-12-20.mp4"_q, u"14.2 / 60.0 MB"_q, 0.24, 1 },
		};
		panel->showInner(base::make_unique_q<Export::View::ProgressWidget>(
			panel,
			rpl::single(std::move(content))));
	} else {
		panel->setTitle(tr::lng_export_title());
		auto settings = Export::Settings();
		settings.path = u"C:/Downloads/Export"_q;
		panel->showInner(base::make_unique_q<Export::View::SettingsWidget>(
			panel,
			&Session(),
			std::move(settings)));
	}
}

[[nodiscard]] QWidget *ExportWindow() {
	return ExportPanel.get();
}

// Calls. No instance of the call engine is made: no microphone, no camera,
// no sound, no network, only the windows.

class NoCall final
	: public Calls::Call::Delegate
	, public Calls::GroupCall::Delegate {
public:
	Calls::DhConfig getDhConfig() const override {
		return {};
	}
	void callFinished(not_null<Calls::Call*>) override {
	}
	void callFailed(not_null<Calls::Call*>) override {
	}
	void callRedial(not_null<Calls::Call*>) override {
	}
	void callPlaySound(CallSound) override {
	}
	void callRequestPermissionsOrFail(Fn<void()>, bool) override {
	}
	auto callGetVideoCapture(const QString &, bool)
	-> std::shared_ptr<tgcalls::VideoCaptureInterface> override {
		return nullptr;
	}
	void groupCallFinished(not_null<Calls::GroupCall*>) override {
	}
	void groupCallFailed(not_null<Calls::GroupCall*>) override {
	}
	void groupCallRequestPermissionsOrFail(Fn<void()>) override {
	}
	void groupCallPlaySound(GroupCallSound) override {
	}
	auto groupCallGetVideoCapture(const QString &)
	-> std::shared_ptr<tgcalls::VideoCaptureInterface> override {
		return nullptr;
	}
	FnMut<void()> groupCallAddAsyncWaiter() override {
		return [] {};
	}

};

NoCall CallDelegate;
std::unique_ptr<Calls::Call> DemoCall;
std::unique_ptr<Calls::Panel> DemoCallPanel;
std::unique_ptr<Calls::GroupCall> DemoGroupCall;
std::unique_ptr<Calls::Group::Panel> DemoGroupPanel;

void MakeCall(Calls::Call::State state, bool incoming) {
	// Made as an outgoing one: an incoming one rings at once.
	DemoCall = std::make_unique<Calls::Call>(
		&CallDelegate,
		Session().data().user(UserId(kSceneDirectChat)),
		Calls::CallType::Outgoing,
		false);
	const auto call = DemoCall.get();
	if (incoming) {
		call->*Get(CallTypeField()) = Calls::CallType::Incoming;
	}
	if (state == Calls::Call::State::Established) {
		call->*Get(CallStartField()) = crl::now() - 754 * crl::time(1000);
		call->*Get(CallKeyField()) = bytes::vector(256, bytes::type(7));
		call->*Get(CallPrintField()) = 1;
		call->*Get(CallBarsField()) = 4;
	}
	call->*Get(CallStateField()) = state;
}

void OpenCall(Calls::Call::State state, bool incoming) {
	(void)Viewer(); // Turns the graphics card off.
	MakeCall(state, incoming);
	DemoCallPanel = std::make_unique<Calls::Panel>(DemoCall.get());
}

[[nodiscard]] QWidget *CallWindow() {
	return DemoCallPanel->window();
}

void CloseCall() {
	DemoCallPanel = nullptr;
	DemoCall = nullptr;
}

void ShowCallBar(Calls::Call *call) {
	const auto main = Controller()->widget()->sessionContent();
	(main->*Get(MainCall()))(call);
}

void OpenGroupCall() {
	(void)Viewer();
	DemoGroupCall = std::make_unique<Calls::GroupCall>(
		&CallDelegate,
		Calls::Group::JoinInfo{
			.peer = GroupHistory()->peer,
			.joinAs = Session().user(),
			.scheduleDate = base::unixtime::now() + 5400,
		},
		MTP_inputGroupCall(MTP_long(1), MTP_long(1)));
	DemoGroupPanel = std::make_unique<Calls::Group::Panel>(
		DemoGroupCall.get());
	DemoGroupPanel->showAndActivate();
}

void OpenVideo() {
	(void)Viewer();
	const auto path = qEnvironmentVariable("MZGRAM_SCENES_VIDEO");
	if (!QFile::exists(path)) {
		LOG(("TEST_RESULT: FAIL no video for the scene"));
		return;
	}
	Core::App().settings().setVideoVolume(0.);
	const auto document = Session().data().processDocument(MTP_document(
		MTP_flags(0),
		MTP_long(9700),
		MTP_long(9700),
		MTP_bytes(),
		MTP_int(base::unixtime::now()),
		MTP_string(u"video/mp4"_q),
		MTP_long(QFileInfo(path).size()),
		MTPVector<MTPPhotoSize>(),
		MTPVector<MTPVideoSize>(),
		MTP_int(2),
		MTP_vector<MTPDocumentAttribute>({
			MTP_documentAttributeVideo(
				MTP_flags(MTPDdocumentAttributeVideo::Flag::f_supports_streaming),
				MTP_double(1.),
				MTP_int(1280),
				MTP_int(720),
				MTPint(),
				MTPdouble(),
				MTPstring()),
			MTP_documentAttributeFilename(MTP_string(u"lake.mp4"_q)),
		})));
	document->setLocation(Core::FileLocation(path));
	Controller()->openDocument(document, true, {});
}

// The song menu of a song that is in the profile.
base::unique_qptr<Ui::PopupMenu> SongMenu;

[[nodiscard]] DocumentData *ProfileSong() {
	return Session().data().document(DocumentId(106));
}

void OpenSongMenu() {
	const auto song = ProfileSong();
	auto &music = Session().data().savedMusic();
	(music.*Get(MyMusic())).push_back(song->id);
	SongMenu = base::make_unique_q<Ui::PopupMenu>(
		Controller()->widget(),
		st::popupMenuWithIcons);
	MZGram::Player::FillQueueTrackMenu(
		SongMenu.get(),
		Controller(),
		MZGram::Player::Engine::Instance().trackFromTelegram(AudioMsgId(
			song,
			FullMsgId(peerFromUser(UserId(kSceneDirectChat)), MsgId(106)))));
	SongMenu->popup(Controller()->widget()->mapToGlobal(QPoint(420, 120)));
}

void RemoveSong() {
	const auto text = TrNow("player_remove_from_profile");
	for (const auto &item : SongMenu->items()) {
		if (item->text() == text) {
			item->trigger();
			QCoreApplication::sendPostedEvents(item.get());
		}
	}
	const auto left = Session().data().savedMusic().has(ProfileSong());
	LOG(("TEST_RESULT: %1 song removed from the profile"
		).arg(left ? u"FAIL"_q : u"PASS"_q));
	SongMenu = nullptr;
}

// The screen after an answer that refuses the text. Nothing is sent.
template <typename Step, typename Tag, typename ...Answer>
void Refuse(Answer ...answer) {
	const auto window = Core::App().activePrimaryWindow()->widget();
	QApplication::setActiveWindow(window);
	for (const auto child : window->findChildren<QWidget*>()) {
		if (const auto step = dynamic_cast<Step*>(child)) {
			(step->*Get(Tag()))(answer...);
			return;
		}
	}
	LOG(("TEST_RESULT: FAIL no step to refuse"));
}

// An animation frame by frame: a strip of them goes next to the pictures.
void Film(const QString &name, Fn<void()> action) {
	constexpr auto kColumns = 5;
	constexpr auto kRows = 4;
	constexpr auto kStep = 30;
	struct State {
		std::vector<std::pair<crl::time, QPixmap>> frames;
		crl::time started = 0;
	};
	const auto window = Core::App().activePrimaryWindow()->widget();
	QTimer::singleShot(400, window, [=] {
		const auto state = std::make_shared<State>();
		const auto timer = new QTimer(window);
		QObject::connect(timer, &QTimer::timeout, window, [=] {
			state->frames.emplace_back(
				crl::now() - state->started,
				window->grab());
			if (state->frames.size() < kColumns * kRows) {
				return;
			}
			timer->deleteLater();
			const auto one = state->frames.front().second.size() / 2;
			auto strip = QImage(
				one.width() * kColumns,
				one.height() * kRows,
				QImage::Format_RGB32);
			auto p = QPainter(&strip);
			p.setRenderHint(QPainter::SmoothPixmapTransform);
			auto times = QStringList();
			for (auto i = 0; i != kColumns * kRows; ++i) {
				p.drawPixmap(
					QRect(
						QPoint(
							(i % kColumns) * one.width(),
							(i / kColumns) * one.height()),
						one),
					state->frames[i].second);
				times.push_back(QString::number(state->frames[i].first));
			}
			p.end();
			strip.save(::Test::ScreenshotsDir() + u"film_"_q + name + u".png"_q);
			LOG(("Film %1: %2 ms").arg(name, times.join(' ')));
		});
		state->started = crl::now();
		action();
		timer->start(kStep);
	});
}

void StartSong() {
	const auto song = ProfileSong();
	song->setLocation(Core::FileLocation(SilentTrackFile()));
	::Media::Player::instance()->play(AudioMsgId(
		song,
		FullMsgId(peerFromUser(UserId(kSceneDirectChat)), MsgId(106))));
}

void StopSong() {
	Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
	::Media::Player::instance()->stopAndClose();
}

// Made-up text, to see how it sits in the fields.
void FillFields() {
	const auto window = Core::App().activePrimaryWindow()->widget();
	QApplication::setActiveWindow(window); // For Qt only, to see the focus.
	if (IntroShown) {
		IntroShown->setInnerFocus();
	} else {
		window->setInnerFocus();
	}
	const auto root = IntroShown
		? static_cast<QWidget*>(IntroShown.get())
		: window;
	for (const auto child : root->findChildren<QWidget*>()) {
		if (!child->isVisible()) {
			continue;
		} else if (const auto password = dynamic_cast<Ui::PasswordInput*>(
				child)) {
			password->setText(u"bicycle"_q);
			break;
		} else if (const auto field = dynamic_cast<Ui::InputField*>(child)) {
			if (field->isVisible() && field->getLastText().isEmpty()) {
				field->setText(u"Alexandra"_q);
				break;
			}
		}
	}
}

} // namespace

std::vector<Scene> RestScenes() {
	using Point = Intro::EnterPoint;
	namespace Steps = Intro::details;
	const auto wide = QSize(1100, 760);
	auto result = std::vector<Scene>();
	const auto add = [&](
			QString name,
			QSize size,
			Fn<void()> open,
			Fn<void()> afterSettle = nullptr,
			Fn<void()> cleanup = nullptr,
			Fn<QWidget*()> target = nullptr) {
		result.push_back({
			.name = name,
			.size = size,
			.open = std::move(open),
			.afterSettle = std::move(afterSettle),
			.cleanup = std::move(cleanup),
			.target = std::move(target),
		});
		result.back().settle = kHeavySettle;
	};

	add(u"intro_start"_q, wide, [] {
		OpenIntro(Point::Start);
	}, nullptr, CloseIntro);
	add(u"intro_phone"_q, wide, [] {
		OpenIntro(Point::Phone);
	}, FillFields, CloseIntro);
	add(u"intro_phone_error"_q, wide, [] {
		OpenIntro(Point::Phone);
	}, [] {
		Refuse<Steps::PhoneWidget, PhoneRefused>(tr::lng_bad_phone());
	}, CloseIntro);
	add(
		u"intro_password_error"_q,
		wide,
		OpenIntroStep<Steps::PasswordCheckWidget>,
		[] {
			FillFields();
			Refuse<Steps::PasswordCheckWidget, PasswordRefused>(
				MTP::Error(MTP_rpc_error(
					MTP_int(400),
					MTP_string("PASSWORD_HASH_INVALID"))));
		},
		CloseIntro);
	add(u"intro_qr"_q, wide, [] {
		OpenIntro(Point::Qr);
	}, nullptr, CloseIntro);
	add(
		u"intro_code"_q,
		wide,
		OpenIntroStep<Steps::CodeWidget>,
		nullptr,
		CloseIntro);
	add(
		u"intro_password"_q,
		wide,
		OpenIntroStep<Steps::PasswordCheckWidget>,
		FillFields,
		CloseIntro);
	add(
		u"intro_signup"_q,
		wide,
		OpenIntroStep<Steps::SignupWidget>,
		FillFields,
		CloseIntro);

	add(u"forum"_q, wide, [] {
		Controller()->showForum(PrepareForum());
	}, nullptr, [] { Controller()->closeForum(); });
	add(u"forum_topic"_q, wide, [] {
		const auto forum = PrepareForum();
		const auto topic = forum->topicFor(MsgId(10));
		FillReplies(topic->replies().get(), kForum, 10, 50);
		Controller()->showForum(forum);
		Controller()->showTopic(topic);
	}, nullptr, [] { Controller()->closeForum(); });
	add(u"replies"_q, wide, OpenReplies);
	add(u"admin_log"_q, wide, [] {
		Controller()->showSection(
			std::make_shared<AdminLog::SectionMemento>(
				GroupHistory()->peer->asChannel()));
	}, FillAdminLog);
	add(u"box_calls"_q, wide, [] {
		Calls::ShowCallsBox(Controller());
	});

	add(u"export_settings"_q, wide, [] {
		OpenExport(false);
	}, nullptr, [] { ExportPanel = nullptr; }, ExportWindow);
	add(u"export_progress"_q, wide, [] {
		OpenExport(true);
	}, nullptr, [] { ExportPanel = nullptr; }, ExportWindow);

	add(u"stories_list"_q, wide, [] {
		AddStories(kStoryAuthor, 3);
		AddStories(1004, 1);
	}, nullptr, RemoveStories);
	add(
		u"viewer_photo"_q,
		wide,
		OpenPhoto,
		nullptr,
		CloseViewer,
		ViewerWindow);
	add(u"viewer_video"_q, wide, OpenVideo, nullptr, CloseViewer, ViewerWindow);
	add(u"lock_error"_q, wide, [] {
		Core::App().lockByPasscode();
	}, [] {
		FillFields();
		Refuse<Window::PasscodeLockWidget, LockRefused>();
	}, [] {
		Core::App().unlockPasscode();
	});
	add(u"film_player_open"_q, wide, [] {
		StartSong();
		Film(u"player_open"_q, [] {
			Core::App().activePrimaryWindow()->widget()->showPlayer();
		});
	}, nullptr, StopSong);
	add(u"film_pause"_q, wide, [] {
		StartSong();
		Core::App().activePrimaryWindow()->widget()->showPlayer();
		Film(u"pause"_q, [] {
			::Media::Player::instance()->pause(AudioMsgId::Type::Song);
		});
	}, nullptr, StopSong);
	add(u"film_player_close"_q, wide, [] {
		StartSong();
		Core::App().activePrimaryWindow()->widget()->showPlayer();
		Film(u"player_close"_q, [] {
			auto esc = QKeyEvent(
				QEvent::KeyPress,
				Qt::Key_Escape,
				Qt::NoModifier);
			if (const auto focused = Core::App().activePrimaryWindow()
				->widget()->focusWidget()) {
				QApplication::sendEvent(focused, &esc);
			}
		});
	}, nullptr, StopSong);
	using CallState = Calls::Call::State;
	const auto call = [&](const QString &name, CallState state, bool in) {
		add(name, wide, [=] {
			OpenCall(state, in);
		}, nullptr, CloseCall, CallWindow);
	};
	call(u"call_start"_q, CallState::WaitingUserConfirmation, false);
	call(u"call_ringing"_q, CallState::Ringing, false);
	call(u"call_incoming"_q, CallState::WaitingIncoming, true);
	call(u"call_talk"_q, CallState::Established, false);
	call(u"call_busy"_q, CallState::Busy, false);
	add(u"call_bar"_q, wide, [] {
		MakeCall(CallState::Established, false);
		ShowCallBar(DemoCall.get());
	}, nullptr, [] {
		ShowCallBar(nullptr);
		CloseCall();
	});
	add(u"group_call"_q, wide, OpenGroupCall, nullptr, [] {
		DemoGroupPanel = nullptr;
		DemoGroupCall = nullptr;
	}, [] { return static_cast<QWidget*>(DemoGroupPanel->window().get()); });
	add(u"music_menu_profile"_q, wide, OpenSongMenu, nullptr, RemoveSong, [] {
		return static_cast<QWidget*>(SongMenu.get());
	});
	add(u"viewer_story"_q, wide, OpenStory, nullptr, [] {
		CloseViewer();
		RemoveStories();
	}, ViewerWindow);
	return result;
}

} // namespace MZGram::Test

#endif // _DEBUG || TDESKTOP_RELEASE_TEST_HARNESS
