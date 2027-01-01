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
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_channel.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_photo.h"
#include "data/data_replies_list.h"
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
#include "mainwindow.h"
#include "media/view/media_view_overlay_widget.h"
#include "storage/localimageloader.h"
#include "test/test_agent.h"
#include "ui/gl/gl_detection.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/fields/password_input.h"
#include "ui/widgets/rp_window.h"
#include "ui/widgets/separate_panel.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "styles/style_export.h"

#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>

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

// Made-up text, to see how it sits in the fields.
void FillFields() {
	const auto window = Core::App().activePrimaryWindow()->widget();
	for (const auto child : window->findChildren<QWidget*>()) {
		if (const auto password = dynamic_cast<Ui::PasswordInput*>(child)) {
			password->setText(u"bicycle"_q);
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
	add(u"viewer_story"_q, wide, OpenStory, nullptr, [] {
		CloseViewer();
		RemoveStories();
	}, ViewerWindow);
	return result;
}

} // namespace MZGram::Test

#endif // _DEBUG || TDESKTOP_RELEASE_TEST_HARNESS
