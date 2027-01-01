/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#if defined _DEBUG || defined TDESKTOP_RELEASE_TEST_HARNESS

// Pictures of the real screens with made-up data: no login, no network.
// Run it with tools/mzgram/shots.ps1, which prepares a separate profile.
//
// MZGRAM_SCENES         scene names over a comma, or "all"
// MZGRAM_SCENES_THEME   "day,night" (default), "day" or "night"
// MZGRAM_SCENES_LANG    MZGram language code, "en" by default
//
// Every scene saves <theme>_<scene>.png and <theme>_<scene>.txt with the
// position and size of every visible widget. To add a screen, add an entry
// to Scenes().

#include "mzgram/tests/mzgram_ui_scenes.h"

#include "api/api_authorizations.h"
#include "apiwrap.h"
#include "base/options.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "core/file_location.h"
#include "data/data_chat_filters.h"
#include "data/data_document.h"
#include "data/data_photo.h"
#include "data/data_session.h"
#include "data/data_types.h"
#include "data/data_user.h"
#include "dialogs/dialogs_key.h"
#include "dialogs/dialogs_main_list.h"
#include "history/history.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "mainwindow.h"
#include "media/audio/media_audio.h"
#include "media/player/media_player_instance.h"
#include "mtproto/mtproto_proxy_data.h"
#include "media/streaming/media_streaming_loader_local.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_options.h"
#include "mzgram/mzgram_player_downloads.h"
#include "mzgram/mzgram_player_engine.h"
#include "mzgram/mzgram_player_library.h"
#include "mzgram/mzgram_player_music.h"
#include "mzgram/mzgram_player_panel.h"
#include "mzgram/mzgram_player_stats.h"
#include "mzgram/mzgram_player_youtube.h"
#include "mzgram/mzgram_settings.h"
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include "settings/sections/settings_active_sessions.h"
#include "settings/sections/settings_advanced.h"
#include "settings/sections/settings_blocked_peers.h"
#include "settings/sections/settings_business.h"
#include "settings/sections/settings_chat.h"
#include "settings/sections/settings_dictation.h"
#include "settings/sections/settings_folders.h"
#include "settings/sections/settings_global_ttl.h"
#include "settings/sections/settings_information.h"
#include "settings/sections/settings_local_passcode.h"
#include "settings/sections/settings_local_storage.h"
#include "settings/sections/settings_notifications.h"
#include "settings/sections/settings_privacy_security.h"
#include "settings/sections/settings_shortcuts.h"
#include "settings/sections/settings_stickers.h"
#include "storage/storage_account.h"
#include "test/test_capture.h"
#include "test/test_log.h"
#include "test/test_palette.h"
#include "test/test_runner.h"
#include "ui/abstract_button.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/box_content.h"
#include "ui/layers/generic_box.h"
#include "ui/style/style_core_scale.h"
#include "ui/widgets/scroll_area.h"
#include "window/themes/window_theme.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <QtCore/QFile>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>

namespace {

using namespace Test;

using MZGram::Test::Scene;

constexpr auto kSelf = MZGram::Test::kSceneSelf;
constexpr auto kDirectChat = MZGram::Test::kSceneDirectChat;
constexpr auto kGroup = MZGram::Test::kSceneGroup;
constexpr auto kChannel = MZGram::Test::kSceneChannel;
constexpr auto kSettle = crl::time(700);

[[nodiscard]] QStringList List(const char *name, const QString &fallback) {
	const auto value = qEnvironmentVariable(name);
	return (value.isEmpty() ? fallback : value).split(
		',',
		Qt::SkipEmptyParts);
}

[[nodiscard]] Main::Session &Session() {
	return Core::App().domain().active().session();
}

[[nodiscard]] Window::SessionController *Controller() {
	const auto window = Core::App().activePrimaryWindow();
	return window ? window->sessionController() : nullptr;
}

[[nodiscard]] QWidget *Root() {
	const auto window = Core::App().activePrimaryWindow();
	return window ? window->widget().get() : nullptr;
}

[[nodiscard]] QString TypeName(const QObject *object) {
	const auto name = QString::fromLatin1(typeid(*object).name());
	return name.startsWith(u"class "_q) ? name.mid(6) : name;
}

[[nodiscard]] QWidget *FindVisible(QWidget *root, const QString &type) {
	if (root) {
		for (const auto child : root->findChildren<QWidget*>()) {
			if (child->isVisible() && TypeName(child) == type) {
				return child;
			}
		}
	}
	return nullptr;
}

// Made-up data.

struct Line {
	bool out = false;
	QString text;
	int minutes = 0;
	int replyTo = 0;
	enum class Media { None, Photo, File, Audio } media = Media::None;
	uint64 from = 0;
};

struct Chat {
	uint64 id = 0;
	bool channel = false;
	bool broadcast = false;
	QString first;
	QString last;
	int unread = 0;
	bool pinned = false;
	bool muted = false;
	bool online = false;
	std::vector<Line> lines;
};

[[nodiscard]] MTPUser User(
		uint64 id,
		const QString &first,
		const QString &last,
		bool online) {
	using Flag = MTPDuser::Flag;
	const auto self = (id == kSelf);
	const auto now = base::unixtime::now();
	return MTP_user(
		MTP_flags(Flag::f_access_hash
			| Flag::f_first_name
			| Flag::f_last_name
			| Flag::f_status
			| (self ? (Flag::f_self | Flag::f_phone | Flag::f_username)
				: Flag::f_contact)),
		MTP_long(id),
		MTP_long(id),
		MTP_string(first),
		MTP_string(last),
		MTP_string(self ? u"demo_user"_q : QString()),
		MTP_string(self ? u"9996610000"_q : QString()),
		MTPUserProfilePhoto(),
		(online
			? MTP_userStatusOnline(MTP_int(now + 3600))
			: MTP_userStatusOffline(MTP_int(now - 1500))),
		MTPint(), // bot_info_version
		MTPVector<MTPRestrictionReason>(),
		MTPstring(), // bot_inline_placeholder
		MTPstring(), // lang_code
		MTPEmojiStatus(),
		MTPVector<MTPUsername>(),
		MTPRecentStory(),
		MTPPeerColor(), // color
		MTPPeerColor(), // profile_color
		MTPint(), // bot_active_users
		MTPlong(), // bot_verification_icon
		MTPlong(), // send_paid_messages_stars
		MTPlong()); // linked_community_id
}

[[nodiscard]] MTPChat Channel(const Chat &chat) {
	using Flag = MTPDchannel::Flag;
	return MTP_channel(
		MTP_flags(Flag::f_access_hash
			| Flag::f_participants_count
			| (chat.broadcast ? Flag::f_broadcast : Flag::f_megagroup)),
		MTP_long(chat.id),
		MTP_long(chat.id),
		MTP_string(chat.first),
		MTPstring(), // username
		MTP_chatPhotoEmpty(),
		MTP_int(base::unixtime::now() - 86400 * 30),
		MTPVector<MTPRestrictionReason>(),
		MTPChatAdminRights(),
		MTPChatBannedRights(), // banned_rights
		MTPChatBannedRights(), // default_banned_rights
		MTP_int(chat.broadcast ? 48200 : 24),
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

[[nodiscard]] QImage Picture() {
	auto result = QImage(1280, 860, QImage::Format_RGB32);
	auto p = QPainter(&result);
	auto sky = QLinearGradient(0, 0, 0, 860);
	sky.setColorAt(0., QColor(0x24, 0x3b, 0x55));
	sky.setColorAt(.6, QColor(0xe0, 0x8e, 0x6a));
	sky.setColorAt(1., QColor(0x2b, 0x2d, 0x42));
	p.fillRect(result.rect(), sky);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0xff, 0xe1, 0xa8));
	p.drawEllipse(QPoint(880, 430), 90, 90);
	p.setBrush(QColor(0x1b, 0x26, 0x31));
	p.drawPolygon(QPolygon()
		<< QPoint(0, 860) << QPoint(0, 600) << QPoint(300, 360)
		<< QPoint(620, 640) << QPoint(860, 500) << QPoint(1280, 720)
		<< QPoint(1280, 860));
	return result;
}

[[nodiscard]] MTPMessageMedia Media(Line::Media type, int id) {
	using Media = Line::Media;
	const auto now = MTP_int(base::unixtime::now());
	if (type == Media::Photo) {
		const auto image = Picture();
		const auto size = [&](const char *letter) {
			return MTP_photoSize(
				MTP_string(letter),
				MTP_int(image.width()),
				MTP_int(image.height()),
				MTP_int(1024));
		};
		const auto photo = MTP_photo(
			MTP_flags(0),
			MTP_long(id),
			MTP_long(id),
			MTP_bytes(),
			now,
			MTP_vector<MTPPhotoSize>({ size("m"), size("x"), size("y") }),
			MTPVector<MTPVideoSize>(),
			MTP_int(2));
		auto thumbs = PreparedPhotoThumbs();
		thumbs.emplace('m', PreparedPhotoThumb{ .image = image });
		thumbs.emplace('x', PreparedPhotoThumb{ .image = image });
		thumbs.emplace('y', PreparedPhotoThumb{ .image = image });
		Session().data().processPhoto(photo, thumbs);
		return MTP_messageMediaPhoto(
			MTP_flags(MTPDmessageMediaPhoto::Flag::f_photo),
			photo,
			MTPint(), // ttl_seconds
			MTPDocument()); // video
	} else if (type == Media::None) {
		return MTP_messageMediaEmpty();
	}
	const auto audio = (type == Media::Audio);
	using AudioFlag = MTPDdocumentAttributeAudio::Flag;
	auto attributes = QVector<MTPDocumentAttribute>{
		MTP_documentAttributeFilename(MTP_string(audio
			? u"evening-walk.mp3"_q
			: u"budget-2027.pdf"_q)),
	};
	if (audio) {
		attributes.push_back(MTP_documentAttributeAudio(
			MTP_flags(AudioFlag::f_title | AudioFlag::f_performer),
			MTP_int(214),
			MTP_string(u"Evening walk"_q),
			MTP_string(u"Demo Band"_q),
			MTPbytes()));
	}
	return MTP_messageMediaDocument(
		MTP_flags(MTPDmessageMediaDocument::Flag::f_document),
		MTP_document(
			MTP_flags(0),
			MTP_long(id),
			MTP_long(id),
			MTP_bytes(),
			now,
			MTP_string(audio ? u"audio/mpeg"_q : u"application/pdf"_q),
			MTP_long(4'823'449),
			MTPVector<MTPPhotoSize>(),
			MTPVector<MTPVideoSize>(),
			MTP_int(2),
			MTP_vector<MTPDocumentAttribute>(attributes)),
		MTPVector<MTPDocument>(), // alt_documents
		MTPPhoto(), // video_cover
		MTPint(), // video_timestamp
		MTPint()); // ttl_seconds
}

[[nodiscard]] MTPPeer Peer(const Chat &chat) {
	return chat.channel
		? MTP_peerChannel(MTP_long(chat.id))
		: MTP_peerUser(MTP_long(chat.id));
}

[[nodiscard]] int MessageId(const Chat &chat, int index) {
	return (chat.channel ? 100 : int(chat.id - kSelf) * 100) + index + 1;
}

[[nodiscard]] MTPMessage Message(const Chat &chat, int index) {
	using Flag = MTPDmessage::Flag;
	const auto &line = chat.lines[index];
	const auto media = (line.media != Line::Media::None);
	const auto from = line.out ? kSelf : line.from ? line.from : chat.id;
	const auto reply = line.replyTo
		? MTP_messageReplyHeader(
			MTP_flags(MTPDmessageReplyHeader::Flag::f_reply_to_msg_id),
			MTP_int(MessageId(chat, line.replyTo - 1)),
			MTPPeer(),
			MTPMessageFwdHeader(),
			MTPMessageMedia(),
			MTPint(), // reply_to_top_id
			MTPstring(), // quote_text
			MTPVector<MTPMessageEntity>(),
			MTPint(), // quote_offset
			MTPint(), // todo_item_id
			MTPbytes(), // poll_option
			MTPVector<MTPRichText>())
		: MTPMessageReplyHeader();
	return MTP_message(
		MTP_flags((line.out ? Flag::f_out : Flag())
			| (chat.broadcast ? Flag::f_post : Flag::f_from_id)
			| (line.replyTo ? Flag::f_reply_to : Flag())
			| (media ? Flag::f_media : Flag())),
		MTP_int(MessageId(chat, index)),
		MTP_peerUser(MTP_long(from)),
		MTPint(), // from_boosts_applied
		MTPstring(), // from_rank
		Peer(chat),
		MTPPeer(), // saved_peer_id
		MTPMessageFwdHeader(),
		MTPlong(), // via_bot_id
		MTPlong(), // via_business_bot_id
		MTPPeer(), // guestchat_via_from
		reply,
		MTP_int(base::unixtime::now() - line.minutes * 60),
		MTP_string(line.text),
		Media(line.media, MessageId(chat, index)),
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

[[nodiscard]] MTPDialog Dialog(const Chat &chat) {
	using Flag = MTPDdialog::Flag;
	const auto last = MessageId(chat, int(chat.lines.size()) - 1);
	return MTP_dialog(
		MTP_flags(chat.pinned ? Flag::f_pinned : Flag()),
		Peer(chat),
		MTP_int(last),
		MTP_int(last - chat.unread),
		MTP_int(last),
		MTP_int(chat.unread),
		MTP_int(0), // unread_mentions_count
		MTP_int(0), // unread_reactions_count
		MTP_int(0), // unread_poll_votes_count
		MTP_peerNotifySettings(
			MTP_flags(MTPDpeerNotifySettings::Flag::f_mute_until),
			MTPBool(),
			MTPBool(),
			MTP_int(chat.muted ? std::numeric_limits<int32>::max() : 0),
			MTPNotificationSound(),
			MTPNotificationSound(),
			MTPNotificationSound(),
			MTPBool(),
			MTPBool(),
			MTPNotificationSound(),
			MTPNotificationSound(),
			MTPNotificationSound()),
		MTPint(), // pts
		MTPDraftMessage(),
		MTPint(), // folder_id
		MTPint()); // ttl_period
}

[[nodiscard]] std::vector<Chat> Chats() {
	using Media = Line::Media;
	auto result = std::vector<Chat>();
	result.push_back({
		.id = kDirectChat,
		.first = u"Olena"_q,
		.last = u"Demo"_q,
		.pinned = true,
		.online = true,
		.lines = {
			{ .text = u"Привіт! Дивись, який захід сонця вчора був"_q, .minutes = 96 },
			{ .text = u"Знято з даху"_q, .minutes = 95, .media = Media::Photo },
			{ .out = true, .text = u"Дуже гарно"_q, .minutes = 90, .replyTo = 2 },
			{ .out = true, .text = u"Ось файл, про який ми говорили. Подивись, будь ласка, на другу сторінку: там я змінив суми й додав два нових рядки."_q, .minutes = 60, .media = Media::File },
			{ .text = u"Ок"_q, .minutes = 40 },
			{ .text = u"І пісня на вечір"_q, .minutes = 22, .media = Media::Audio },
			{ .out = true, .text = u"Дякую! Послухаю дорогою додому"_q, .minutes = 9 },
			{ .text = u"See you at 19:00, don't be late"_q, .minutes = 4 },
		},
	});
	result.push_back({
		.id = kGroup,
		.channel = true,
		.first = u"Weekend trip"_q,
		.unread = 3,
		.pinned = true,
		.lines = {
			{ .text = u"Who is driving on Saturday?"_q, .minutes = 50, .from = 1003 },
			{ .text = u"I can take three people"_q, .minutes = 46, .from = 1004 },
			{ .text = u"and the big tent"_q, .minutes = 45, .from = 1004 },
			{ .out = true, .text = u"Count me in"_q, .minutes = 30 },
			{ .text = u"Then we meet at the station at eight. Bring warm clothes, it will be cold at night near the lake."_q, .minutes = 12, .from = 1003 },
		},
	});
	const auto simple = [&](
			uint64 id,
			QString first,
			QString last,
			QString text,
			int minutes) -> Chat& {
		result.push_back({ .id = id, .first = first, .last = last });
		result.back().lines.push_back({ .text = text, .minutes = minutes });
		return result.back();
	};
	auto &news = simple(kChannel, u"City news"_q, {}, u"The new bridge opens for pedestrians this weekend, cars will follow in spring"_q, 33);
	news.channel = news.broadcast = news.muted = true;
	news.lines.push_back(news.lines.front());
	news.unread = 1;
	simple(1003, u"Максим"_q, u"Приклад"_q, u"Надіслав тобі адресу"_q, 71).unread = 12;
	simple(1004, u"Anna"_q, u"Sample"_q, u"Thanks, that helped a lot!"_q, 180).lines.front().out = true;
	simple(1005, u"A person with a very long name that does not fit"_q, u"Surname"_q, u"A long message that has to be cut at the end of the row and never run into the time or the badge"_q, 300).muted = true;
	simple(1006, u"Ірина"_q, u"Тест"_q, u"Добре"_q, 60 * 26).online = true;
	simple(1007, u"Design team"_q, {}, u"Final files are in the folder"_q, 60 * 50);
	simple(1008, u"Tom"_q, u"Example"_q, u"Call me when you can"_q, 60 * 75);
	simple(1009, u"Library"_q, {}, u"Your book is ready"_q, 60 * 24 * 9);
	simple(1010, u"Марія"_q, u"Зразок"_q, u"Фото з відпустки"_q, 60 * 24 * 14);
	auto &space = simple(
		MZGram::Test::kSceneNewsChannel,
		u"Space and science every day"_q,
		{},
		u"A new telescope has taken its first picture of a distant galaxy. The team worked on the mirror for eleven years, and the first night brought more data than the whole previous survey."_q,
		60 * 24 * 15);
	space.channel = space.broadcast = true;
	space.lines.push_back({ .text = u"Sunset over the observatory"_q, .minutes = 60 * 24 * 15 - 40, .media = Media::Photo });
	space.lines.push_back({ .text = u"Сьогодні вночі можна побачити комету без бінокля: дивіться на північний захід одразу після заходу сонця."_q, .minutes = 60 * 24 * 15 - 90 });
	return result;
}

void FillData() {
	auto &data = Session().data();
	const auto chats = Chats();
	auto users = QVector<MTPUser>();
	auto channels = QVector<MTPChat>();
	for (const auto &chat : chats) {
		if (chat.channel) {
			channels.push_back(Channel(chat));
		} else {
			users.push_back(User(
				chat.id,
				chat.first,
				chat.last,
				chat.online));
		}
	}
	data.processUsers(MTP_vector<MTPUser>(users));
	data.processChats(MTP_vector<MTPChat>(channels));

	auto messages = QVector<MTPMessage>();
	auto dialogs = QVector<MTPDialog>();
	for (const auto &chat : chats) {
		messages.push_back(Message(chat, int(chat.lines.size()) - 1));
		dialogs.push_back(Dialog(chat));
	}
	data.applyDialogs(nullptr, messages, dialogs, std::nullopt);
	data.chatsListDone(nullptr);

	for (const auto &chat : chats) {
		auto slice = QVector<MTPMessage>();
		for (auto i = int(chat.lines.size()); i != 0; --i) {
			slice.push_back(Message(chat, i - 1));
		}
		const auto history = data.history(chat.channel
			? peerFromChannel(ChannelId(chat.id))
			: peerFromUser(UserId(chat.id)));
		history->addNewerSlice({});
		history->addOlderSlice(slice);
		history->addOlderSlice({});
	}
}

[[nodiscard]] QVector<MTPDialogFilter> Filters() {
	using Flag = MTPDdialogFilter::Flag;
	const auto filter = [](int id, const QString &title, Flag flag) {
		return MTP_dialogFilter(
			MTP_flags(flag),
			MTP_int(id),
			MTP_textWithEntities(
				MTP_string(title),
				MTP_vector<MTPMessageEntity>()),
			MTPstring(), // emoticon
			MTPint(), // color
			MTP_vector<MTPInputPeer>(),
			MTP_vector<MTPInputPeer>(),
			MTP_vector<MTPInputPeer>());
	};
	return {
		MTP_dialogFilterDefault(),
		filter(2, u"People"_q, Flag::f_contacts),
		filter(3, u"Groups"_q, Flag::f_groups),
		filter(4, u"News"_q, Flag::f_broadcasts),
	};
}

// A theme made by a user: few colors, all the rest are the defaults of the
// palette, with an accent of a middle tone.
void ApplyCustomTheme() {
	const auto path = ScreenshotsDir() + u"../custom.tdesktop-palette"_q;
	auto file = QFile(path);
	if (file.open(QIODevice::WriteOnly)) {
		file.write(R"(windowBg: #2b2118;
windowFg: #f3e6d3;
windowBgOver: #3a2d21;
windowBgRipple: #4a3a2b;
windowFgOver: #f3e6d3;
windowSubTextFg: #b59f86;
windowSubTextFgOver: #c4ae95;
windowBoldFg: #fff4e2;
windowBoldFgOver: #fff4e2;
windowBgActive: #d98324;
windowFgActive: #ffffff;
windowActiveTextFg: #f0a04b;
windowShadowFg: #000000;
boxTitleFg: #fff4e2;
boxTextFg: #f3e6d3;
placeholderFg: #8f7a63;
sideBarBg: #211810;
sideBarBgActive: #3a2d21;
sideBarBadgeBg: #d98324;
checkboxFg: #8f7a63;
menuIconFg: #b59f86;
menuIconFgOver: #d8c2a8;
dialogsBg: #2b2118;
dialogsBgActive: #8a5215;
historyComposeAreaBg: #2b2118;
msgInBg: #3a2d21;
msgOutBg: #6b4414;
historyTextInFg: #f3e6d3;
historyTextOutFg: #fff4e2;
)");
		file.close();
	}
	if (!Window::Theme::Apply(path)) {
		Fail(u"custom theme"_q, u"was not applied"_q);
		return;
	}
	Window::Theme::KeepApplied();
}

void SignIn() {
	// A closed local port: nothing leaves this computer.
	auto proxy = MTP::ProxyData();
	proxy.type = MTP::ProxyData::Type::Socks5;
	proxy.host = u"127.0.0.1"_q;
	proxy.port = 9;
	Core::App().setCurrentProxy(proxy, MTP::ProxyData::Settings::Enabled);

	base::options::lookup<QString>(MZGram::kOptionLanguage).set(
		List("MZGRAM_SCENES_LANG", u"en"_q).front());

	auto settings = std::make_unique<Main::SessionSettings>();
	settings->setDialogsFiltersEnabled(true);
	auto &account = Core::App().domain().active();
	account.createSession(
		User(kSelf, u"Demo"_q, u"User"_q, true),
		std::move(settings));
	Session().data().chatsFilters().setPreloaded(Filters(), false);
	FillData();
}

// Pictures and measurements.

void HideNoise(QWidget *root) {
	// Without a server there is always "Connecting..." and the placeholder
	// of the first loading above the ready chat list.
	for (const auto child : root->findChildren<QWidget*>()) {
		const auto type = TypeName(child);
		if (type == u"Window::ConnectionState::Widget"_q
			|| type.endsWith(u"::LoadingSkeleton"_q)) {
			child->hide();
		}
	}
}

void DumpTree(QWidget *widget, const QPoint &origin, int depth, QString &to) {
	const auto scale = style::Scale() / 100.;
	const auto dp = [&](int value) {
		return QString::number(qRound(value / scale));
	};
	const auto position = widget->mapToGlobal(QPoint()) - origin;
	const auto text = widget->accessibleName().simplified().left(40);
	to += QString(depth, QChar(' '))
		+ TypeName(widget)
		+ u" x=%1 y=%2 w=%3 h=%4"_q.arg(
			dp(position.x()),
			dp(position.y()),
			dp(widget->width()),
			dp(widget->height()))
		+ (text.isEmpty() ? QString() : (u" \""_q + text + '"'))
		+ '\n';
	for (const auto child : widget->children()) {
		if (child->isWidgetType()) {
			const auto inner = static_cast<QWidget*>(child);
			if (inner->isVisible() && !inner->size().isEmpty()) {
				DumpTree(inner, origin, depth + 1, to);
			}
		}
	}
}


// Faults that are wrong in any design: controls on top of each other or
// sticking out of what holds them.
void Audit(QWidget *root, const QString &name) {
	auto lines = QStringList();
	for (const auto widget : root->findChildren<QWidget*>()) {
		const auto button = dynamic_cast<Ui::AbstractButton*>(widget);
		const auto parent = widget->parentWidget();
		if (!button || !button->isVisible() || !parent || button->size().isEmpty()) {
			continue;
		}
		const auto rect = button->geometry();
		if (!parent->rect().contains(rect)
			&& parent->rect().intersects(rect)) {
			lines.push_back(u"cut by its parent: %1 in %2"_q.arg(
				WidgetDescription(button),
				WidgetDescription(parent)));
		}
		for (const auto child : parent->children()) {
			const auto other = dynamic_cast<Ui::AbstractButton*>(child);
			if (!other || other <= button || !other->isVisible()) {
				continue;
			}
			const auto common = rect.intersected(other->geometry());
			const auto inside = rect.contains(other->geometry())
				|| other->geometry().contains(rect);
			// Neighbours share a few pixels of their click areas.
			const auto much = style::ConvertScale(8);
			if (std::min(common.width(), common.height()) > much
				&& !inside) {
				lines.push_back(u"overlap: %1 and %2"_q.arg(
					WidgetDescription(button),
					WidgetDescription(other)));
			}
		}
	}
	for (const auto &line : lines) {
		LogRaw(u"UI_WARNING: %1: %2"_q.arg(name, line));
	}
}

// The list of devices comes only from a server, a scene fills it itself.
template <typename Tag, typename Tag::Type Field>
struct Reach {
	friend typename Tag::Type Get(Tag) {
		return Field;
	}
};
struct SessionsList {
	using Type = Api::Authorizations::List Api::Authorizations::*;
	friend Type Get(SessionsList);
};
struct SessionsTime {
	using Type = crl::time Api::Authorizations::*;
	friend Type Get(SessionsTime);
};
template struct Reach<SessionsList, &Api::Authorizations::_list>;
template struct Reach<SessionsTime, &Api::Authorizations::_lastReceived>;

void FillSessions() {
	auto &api = Session().api().authorizations();
	const auto now = base::unixtime::now();
	const auto entry = [&](uint64 hash, QString name, QString info) {
		auto result = Api::Authorizations::Entry();
		result.hash = hash;
		result.apiId = 2040;
		result.name = name;
		result.info = info;
		result.active = hash ? u"12:40"_q : u"online"_q;
		result.activeTime = now - TimeId(hash) * 3600;
		result.ip = u"192.0.2.1"_q;
		result.location = u"Kyiv, Ukraine"_q;
		result.system = u"Windows 11"_q;
		result.platform = u"Desktop"_q;
		return result;
	};
	api.*Get(SessionsList()) = {
		entry(0, u"Home PC"_q, u"MZGram Desktop, Windows 11"_q),
		entry(1, u"Pixel 8"_q, u"MZGram Android, Android 16"_q),
		entry(2, u"Work laptop"_q, u"MZGram Desktop, Ubuntu 26.04"_q),
	};
	api.*Get(SessionsTime()) = crl::now();
}

void OpenChat(uint64 id, bool channel) {
	Controller()->showPeerHistory(
		(channel
			? peerFromChannel(ChannelId(id))
			: peerFromUser(UserId(id))),
		Window::SectionShow::Way::ClearStack,
		ShowAtUnreadMsgId);
}

// Writes a tiny silent WAV so Media::Player can load and activate the demo song.
[[nodiscard]] QString EnsureSilentTrackFile() {
	const auto path = ScreenshotsDir() + u"../demo_track.wav"_q;
	if (QFile::exists(path)) {
		return path;
	}
	constexpr uint32 sampleRate = 8000;
	constexpr uint16 channels = 1;
	constexpr uint16 bits = 16;
	constexpr uint32 dataBytes = sampleRate * channels * (bits / 8) * 3;
	QByteArray wav;
	wav.reserve(44 + int(dataBytes));
	const auto put32 = [&](uint32 v) {
		char b[4] = {
			char(v & 0xFF),
			char((v >> 8) & 0xFF),
			char((v >> 16) & 0xFF),
			char((v >> 24) & 0xFF),
		};
		wav.append(b, 4);
	};
	const auto put16 = [&](uint16 v) {
		char b[2] = { char(v & 0xFF), char((v >> 8) & 0xFF) };
		wav.append(b, 2);
	};
	wav.append("RIFF", 4);
	put32(36 + dataBytes);
	wav.append("WAVEfmt ", 8);
	put32(16);
	put16(1);
	put16(channels);
	put32(sampleRate);
	put32(sampleRate * channels * (bits / 8));
	put16(channels * (bits / 8));
	put16(bits);
	wav.append("data", 4);
	put32(dataBytes);
	wav.append(int(dataBytes), '\0');
	auto file = QFile(path);
	if (file.open(QIODevice::WriteOnly)) {
		file.write(wav);
	}
	return path;
}

void StartDemoSong() {
	constexpr auto kAudioMsgId = MsgId(106);
	const auto peer = peerFromUser(UserId(kDirectChat));
	const auto doc = Session().data().document(DocumentId(106));
	if (!doc) {
		return;
	}
	doc->setLocation(Core::FileLocation(EnsureSilentTrackFile()));
	::Media::Player::instance()->play(AudioMsgId(doc, FullMsgId(peer, kAudioMsgId)));
}

// Original geometric album cover art generated locally (no external images).
[[nodiscard]] QImage MakeDemoCover(int variant) {
	struct Palette {
		QColor a;
		QColor b;
		QColor accent;
	};
	static const std::array<Palette, 12> kPalettes = {{
		{ QColor(0x16, 0x3A, 0x5F), QColor(0x2B, 0x7A, 0x9B), QColor(0x90, 0xE0, 0xEF) },
		{ QColor(0x4A, 0x19, 0x42), QColor(0x89, 0x31, 0x68), QColor(0xF6, 0xBD, 0x60) },
		{ QColor(0x1B, 0x43, 0x32), QColor(0x40, 0x91, 0x6C), QColor(0xD8, 0xF3, 0xDC) },
		{ QColor(0x6C, 0x2B, 0x1F), QColor(0xC8, 0x55, 0x3D), QColor(0xFF, 0xD5, 0xC2) },
		{ QColor(0x23, 0x2B, 0x4E), QColor(0x4E, 0x5D, 0x94), QColor(0xC5, 0xD1, 0xEB) },
		{ QColor(0x3D, 0x2B, 0x1F), QColor(0x8C, 0x5E, 0x3C), QColor(0xF4, 0xD3, 0x5E) },
		{ QColor(0x0F, 0x3D, 0x3E), QColor(0x1F, 0x7A, 0x7C), QColor(0xE2, 0xDC, 0xC8) },
		{ QColor(0x4A, 0x1C, 0x24), QColor(0x9B, 0x22, 0x26), QColor(0xEE, 0x9B, 0x00) },
		{ QColor(0x26, 0x32, 0x38), QColor(0x54, 0x6E, 0x7A), QColor(0x80, 0xDE, 0xEA) },
		{ QColor(0x3C, 0x16, 0x42), QColor(0x08, 0x63, 0x75), QColor(0xAF, 0xFC, 0x41) },
		{ QColor(0x5F, 0x0F, 0x40), QColor(0x9A, 0x03, 0x1E), QColor(0xFB, 0x8B, 0x24) },
		{ QColor(0x1D, 0x35, 0x57), QColor(0x45, 0x7B, 0x9D), QColor(0xE6, 0x39, 0x46) },
	}};
	const auto &pal = kPalettes[std::abs(variant) % int(kPalettes.size())];
	QImage img(240, 240, QImage::Format_ARGB32_Premultiplied);
	QPainter p(&img);
	p.setRenderHint(QPainter::Antialiasing, true);
	QLinearGradient bg(0, 0, 240, 240);
	bg.setColorAt(0.0, pal.a);
	bg.setColorAt(1.0, pal.b);
	p.fillRect(img.rect(), bg);

	const auto motif = std::abs(variant) % 4;
	if (motif == 0) {
		// Concentric vinyl rings.
		p.setBrush(Qt::NoBrush);
		for (int r = 34; r <= 96; r += 18) {
			QColor c = pal.accent;
			c.setAlpha(45 + r);
			p.setPen(QPen(c, 5.0));
			p.drawEllipse(QPointF(120, 120), r, r);
		}
		p.setPen(Qt::NoPen);
		p.setBrush(pal.accent);
		p.drawEllipse(QPointF(120, 120), 20, 20);
	} else if (motif == 1) {
		// Horizon sun + layered waves.
		p.setPen(Qt::NoPen);
		p.setBrush(pal.accent);
		p.drawEllipse(QPointF(158, 78), 38, 38);
		QPainterPath w1;
		w1.moveTo(0, 152);
		w1.cubicTo(70, 118, 150, 186, 240, 140);
		w1.lineTo(240, 240);
		w1.lineTo(0, 240);
		w1.closeSubpath();
		QColor c1 = pal.a.darker(125);
		c1.setAlpha(210);
		p.setBrush(c1);
		p.drawPath(w1);
	} else if (motif == 2) {
		// Diagonal geometric bands.
		p.setPen(Qt::NoPen);
		QColor band = pal.accent;
		band.setAlpha(180);
		p.setBrush(band);
		QPolygonF tri;
		tri << QPointF(30, 210) << QPointF(120, 42) << QPointF(210, 210);
		p.drawPolygon(tri);
		QColor inner = pal.a;
		inner.setAlpha(190);
		p.setBrush(inner);
		QPolygonF tri2;
		tri2 << QPointF(78, 186) << QPointF(120, 102) << QPointF(162, 186);
		p.drawPolygon(tri2);
	} else {
		// Soundwave bars.
		p.setPen(Qt::NoPen);
		const int heights[] = { 46, 92, 134, 72, 152, 108, 60 };
		for (int i = 0; i < 7; ++i) {
			QColor bar = pal.accent;
			bar.setAlpha(150 + (i % 3) * 35);
			p.setBrush(bar);
			const int h = heights[i];
			p.drawRoundedRect(QRectF(28 + i * 28, (240 - h) / 2.0, 16, h), 8, 8);
		}
	}
	return img;
}

[[nodiscard]] MZGram::Player::Music *FindMusicWidget() {
	for (auto *child : Root()->findChildren<QWidget*>()) {
		if (auto *music = dynamic_cast<MZGram::Player::Music*>(child)) {
			return music;
		}
	}
	return nullptr;
}

void StartMixedDemoQueue() {
	constexpr auto kAudioMsgId = MsgId(106);
	const auto peer = peerFromUser(UserId(kDirectChat));
	const auto doc = Session().data().document(DocumentId(106));
	const auto localPath = EnsureSilentTrackFile();
	auto &engine = MZGram::Player::Engine::Instance();
	std::vector<MZGram::Player::QueueTrack> tracks;
	MZGram::Player::QueueTrack localTrack;
	localTrack.source = MZGram::Player::TrackSource::Local;
	localTrack.id = MZGram::Player::MakeLocalTrackId(localPath);
	localTrack.localPath = localPath;
	localTrack.title = u"Local Morning Breeze"_q;
	localTrack.artist = u"Acoustic Duo"_q;
	localTrack.album = u"Home Sessions"_q;
	localTrack.sourceLabel = u"Music"_q;
	localTrack.format = u"WAV"_q;
	localTrack.durationMs = 3000;
	tracks.push_back(std::move(localTrack));
	if (doc) {
		doc->setLocation(Core::FileLocation(localPath));
		tracks.push_back(engine.trackFromTelegram(
			AudioMsgId(doc, FullMsgId(peer, kAudioMsgId))));
	}
	const auto yt1Url = u"https://demo.invalid/q1.jpg"_q;
	const auto yt2Url = u"https://demo.invalid/q2.jpg"_q;
	MZGram::Player::YouTubeClient::Instance().setDemoThumbnail(yt1Url, MakeDemoCover(1));
	MZGram::Player::YouTubeClient::Instance().setDemoThumbnail(yt2Url, MakeDemoCover(4));
	MZGram::Player::QueueTrack yt1;
	yt1.source = MZGram::Player::TrackSource::YouTube;
	yt1.id = u"yt:demoQueue001"_q;
	yt1.videoId = u"demoQueue001"_q;
	yt1.title = u"Starlight Drive"_q;
	yt1.artist = u"Neon Pulse"_q;
	yt1.album = u"Synth Horizons"_q;
	yt1.coverUrl = yt1Url;
	yt1.durationMs = 234000;
	tracks.push_back(std::move(yt1));
	MZGram::Player::QueueTrack yt2;
	yt2.source = MZGram::Player::TrackSource::YouTube;
	yt2.id = u"yt:demoQueue002"_q;
	yt2.videoId = u"demoQueue002"_q;
	yt2.title = u"Northern Lights"_q;
	yt2.artist = u"Arctic Echo"_q;
	yt2.album = u"Polaris"_q;
	yt2.coverUrl = yt2Url;
	yt2.durationMs = 212000;
	tracks.push_back(std::move(yt2));
	engine.playList(std::move(tracks), 0, u"Mixed Queue"_q, false);
}

void CleanupMusicScene();

// A song of YouTube Music, with the sound from a file and not from there.
void StartDemoYouTubeSong() {
	using namespace MZGram::Player;
	base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(true);
	const auto coverUrl = u"https://demo.invalid/song.jpg"_q;
	YouTubeClient::Instance().setDemoThumbnail(coverUrl, MakeDemoCover(4));
	auto &engine = Engine::Instance();
	engine.setYouTubeLoaderFactory([](
			const QueueTrack &track,
			Fn<void(
				std::unique_ptr<::Media::Streaming::Loader>,
				crl::time)> ready,
			Fn<void(QString)> failed) {
		ready(
			::Media::Streaming::MakeFileLoader(EnsureSilentTrackFile()),
			crl::time(3000));
	});
	auto track = QueueTrack();
	track.source = TrackSource::YouTube;
	track.videoId = u"demoSong001"_q;
	track.id = MakeYouTubeTrackId(track.videoId);
	track.title = u"Starlight Drive"_q;
	track.artist = u"Neon Pulse"_q;
	track.coverUrl = coverUrl;
	track.durationMs = 3000;
	engine.playList({ track }, 0, u"Synth Horizons"_q, false);
}

[[nodiscard]] MZGram::Player::Panel *FindPlayerPanel() {
	for (const auto child : Root()->findChildren<QWidget*>()) {
		if (const auto panel = dynamic_cast<MZGram::Player::Panel*>(child)) {
			return panel;
		}
	}
	return nullptr;
}

// A click on a button of the open player, as of a person.
void ClickInPlayer(const QString &name) {
	if (const auto panel = FindPlayerPanel()) {
		for (const auto child : panel->findChildren<QWidget*>()) {
			const auto button = dynamic_cast<Ui::AbstractButton*>(child);
			if (button
				&& button->isVisible()
				&& button->accessibleName() == name) {
				button->clicked(Qt::NoModifier, Qt::LeftButton);
				return;
			}
		}
	}
	Fail(u"no button in the player"_q, name);
}

void CleanupPlayerScene() {
	Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
	::Media::Player::instance()->stopAndClose();
	MZGram::Player::Engine::Instance().clearQueue();
	MZGram::Player::YouTubeClient::Instance().attachToEngine();
	CleanupMusicScene();
}

void SeedDemoLocalLibrary() {
	using namespace MZGram::Player;
	const auto wav = EnsureSilentTrackFile();
	auto mk = [&](
			const QString &suffix,
			const QString &title,
			const QString &artist,
			const QString &album,
			const QString &folder,
			int num,
			qint64 durMs) {
		LocalTrack t;
		t.path = folder + u"/"_q + suffix;
		t.id = MakeLocalTrackId(t.path);
		t.folderPath = folder;
		t.folderName = QFileInfo(folder).fileName();
		t.title = title;
		t.artist = artist;
		t.album = album;
		t.trackNumber = num;
		t.durationMs = durMs;
		t.addedSec = 1735000000 + num * 60;
		t.format = u"FLAC"_q;
		return t;
	};
	std::vector<LocalTrack> tracks = {
		mk(u"01_breeze.flac"_q, u"Morning Breeze"_q, u"Acoustic Duo"_q, u"Home Sessions"_q, u"C:/Users/Demo/Music/Indie"_q, 1, 214000),
		mk(u"02_rain.flac"_q, u"City Rain"_q, u"Acoustic Duo"_q, u"Home Sessions"_q, u"C:/Users/Demo/Music/Indie"_q, 2, 198000),
		mk(u"01_highway.mp3"_q, u"Midnight Highway"_q, u"Neon Pulse"_q, u"Synth Horizons"_q, u"C:/Users/Demo/Music/Synth"_q, 1, 265000),
		mk(u"02_echoes.mp3"_q, u"Distant Echoes"_q, u"Neon Pulse"_q, u"Synth Horizons"_q, u"C:/Users/Demo/Music/Synth"_q, 2, 241000),
		mk(u"01_creek.ogg"_q, u"Quiet Creek"_q, u"River Stones"_q, u"Woodland"_q, u"C:/Users/Demo/Music/MZGram"_q, 1, 185000),
	};
	tracks[0].path = wav;
	tracks[0].id = MakeLocalTrackId(wav);
	PlaylistsStore store;
	store.toggleFavorite(tracks[0].toQueueTrack());
	store.toggleFavorite(tracks[2].toQueueTrack());
	const auto pl1 = store.create(u"Evening Focus"_q);
	store.addTrack(pl1, tracks[0].toQueueTrack());
	store.addTrack(pl1, tracks[2].toQueueTrack());
	const auto pl2 = store.create(u"Road Mix"_q);
	store.addTrack(pl2, tracks[1].toQueueTrack());
	store.addTrack(pl2, tracks[4].toQueueTrack());
	const std::vector<QString> ids = {
		tracks[0].id,
		tracks[1].id,
		tracks[2].id,
		tracks[3].id,
		tracks[4].id,
	};
	Library::Instance().setDemoData(std::move(tracks), std::move(store));
	// Drawn covers for Home Sessions (0), Synth Horizons (1), Woodland (2).
	const auto cov0 = MakeDemoCover(0);
	const auto cov1 = MakeDemoCover(1);
	const auto cov2 = MakeDemoCover(2);
	Library::Instance().setDemoCover(ids[0], cov0);
	Library::Instance().setDemoCover(ids[1], cov0);
	Library::Instance().setDemoCover(ids[2], cov1);
	Library::Instance().setDemoCover(ids[3], cov1);
	Library::Instance().setDemoCover(ids[4], cov2);
}

void CleanupMusicScene() {
	if (auto *music = FindMusicWidget()) {
		music->clearDemoStates();
	}
	Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
	MZGram::Player::YouTubeClient::Instance().clearDemoThumbnails();
	MZGram::Player::Library::Instance().clearDemoData();
	base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(false);
}

void SelectMusicTab(MZGram::Player::Music::Section section) {
	for (auto *child : Root()->findChildren<QWidget*>()) {
		if (auto *music = dynamic_cast<MZGram::Player::Music*>(child)) {
			music->selectSection(section);
			return;
		}
	}
}

void ContextMenu(const QStringList &types, QPoint shift) {
	auto widget = (QWidget*)nullptr;
	for (const auto &type : types) {
		if (!widget) {
			widget = FindVisible(Root(), type);
		}
	}
	if (!widget) {
		Fail(u"no widget for a menu"_q, types.join(','));
		return;
	}
	const auto visible = widget->visibleRegion().boundingRect();
	const auto point = (shift.y() < 0)
		? QPoint(shift.x(), visible.bottom() + shift.y())
		: (visible.topLeft() + shift);
	auto move = QMouseEvent(
		QEvent::MouseMove,
		point,
		widget->mapToGlobal(point),
		Qt::NoButton,
		Qt::NoButton,
		Qt::NoModifier);
	QApplication::sendEvent(widget, &move);
	auto event = QContextMenuEvent(
		QContextMenuEvent::Mouse,
		point,
		widget->mapToGlobal(point));
	QApplication::sendEvent(widget, &event);
}

[[nodiscard]] std::vector<Scene> Scenes() {
	const auto wide = QSize(1100, 760);
	const auto tall = QSize(1000, 1100);
	const auto whole = QSize(1000, 2600);
	const auto settings = [=](Settings::Type type) {
		return [=] { Controller()->showSettings(type); };
	};
	auto result = std::vector<Scene>{
		{ u"chats"_q, wide, [] {} },
		{ u"chat"_q, wide, [] { OpenChat(kDirectChat, false); } },
		{ u"group"_q, wide, [] { OpenChat(kGroup, true); } },
		{ u"narrow"_q, QSize(400, 760), [] {} },
		{ u"narrow_chat"_q, QSize(400, 760), [] {
			OpenChat(kDirectChat, false);
		} },
		{ u"menu"_q, wide, [] {
			Core::App().activePrimaryWindow()->widget()->showMainMenu();
		} },
		{ u"settings"_q, tall, [] { Controller()->showSettings(); } },
		{ u"settings_chat"_q, tall, settings(Settings::ChatId()) },
		{ u"settings_folders"_q, tall, settings(Settings::FoldersId()) },
		{ u"settings_notifications"_q, tall, settings(
			Settings::NotificationsId()) },
		// Whole pages, what does not fit into a usual window included.
		{ u"long_chat"_q, whole, settings(Settings::ChatId()) },
		{ u"long_notifications"_q, whole, settings(
			Settings::NotificationsId()) },
		{ u"long_advanced"_q, whole, settings(Settings::AdvancedId()) },
		{ u"long_privacy"_q, whole, settings(
			Settings::PrivacySecurityId()) },
		{ u"settings_information"_q, tall, settings(
			Settings::InformationId()) },
		// No page of calls: it turns on the camera and the microphone.
		{ u"settings_sessions"_q, tall, [] {
			FillSessions();
			Controller()->showSettings(Settings::SessionsId());
		} },
		{ u"settings_stickers"_q, tall, settings(Settings::StickersId()) },
		{ u"settings_shortcuts"_q, tall, settings(Settings::ShortcutsId()) },
		{ u"settings_blocked"_q, tall, [] {
			Controller()->showSettings(Settings::BlockedPeersId());
		}, {}, [] {
			// The list is not loaded without a server.
			Session().data().user(UserId(kDirectChat))->setIsBlocked(true);
		}, [] {
			Session().data().user(UserId(kDirectChat))->setIsBlocked(false);
		} },
		{ u"settings_ttl"_q, tall, settings(Settings::GlobalTTLId()) },
		{ u"settings_passcode"_q, tall, settings(
			Settings::LocalPasscodeCreateId()) },
		{ u"settings_business"_q, tall, settings(Settings::BusinessId()) },
		{ u"settings_mzgram"_q, tall, settings(Settings::MZGramId()) },
		{ u"profile"_q, tall, [] {
			Controller()->showPeerInfo(peerFromUser(UserId(kDirectChat)));
		} },
		{ u"profile_group"_q, tall, [] {
			Controller()->showPeerInfo(peerFromChannel(ChannelId(kGroup)));
		} },
		{ u"profile_channel"_q, tall, [] {
			Controller()->showPeerInfo(peerFromChannel(ChannelId(kChannel)));
		} },
		{ u"box_dictation"_q, tall, [] {
			Controller()->show(
				Box(Settings::DictationBox, Controller()->uiShow()));
		} },
		{ u"box"_q, wide, [] {
			OpenChat(kDirectChat, false);
			Controller()->show(Ui::MakeConfirmBox({
				.text = u"Delete this message for everyone? "
					"This cannot be undone."_q,
				.confirmText = u"Delete"_q,
				.title = u"Delete message"_q,
			}));
		} },
		{ u"menu_chat"_q, wide, [] {
			ContextMenu({ u"Dialogs::InnerWidget"_q }, QPoint(120, 40));
		}, true },
		{ u"menu_message"_q, wide, [] {
			OpenChat(kDirectChat, false);
		}, true, [] {
			ContextMenu({
				u"HistoryInner"_q,
				u"HistoryView::ListWidget"_q,
			}, QPoint(80, -30));
			if (!QApplication::activePopupWidget()) {
				ContextMenu({
					u"HistoryInner"_q,
					u"HistoryView::ListWidget"_q,
				}, QPoint(120, -25));
			}
		} },
	};
	// Before the menus: a menu that does not open ends the run.
	const auto menus = ranges::find(result, true, &Scene::popup);
	auto pages = std::vector<Scene>();
	const auto topics = Settings::MZGramTopicIds();
	for (auto i = 0; i != int(topics.size()); ++i) {
		pages.push_back({
			.name = u"mzgram_%1"_q.arg(i + 1),
			.size = tall,
			.open = settings(topics[i]),
		});
		if (i == 1) {
			pages.push_back({
				.name = u"mzgram_2_ghost_on"_q,
				.size = tall,
				.open = [open = settings(topics[i])] {
					base::options::lookup<bool>(
						MZGram::kOptionGhostMode).set(true);
					open();
				},
				.cleanup = [] {
					base::options::lookup<bool>(
						MZGram::kOptionGhostMode).set(false);
				},
			});
		}
	}
	pages.push_back({
		.name = u"music"_q,
		.size = wide,
		.open = [] {
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.cleanup = [] {
			for (auto *child : Root()->findChildren<QWidget*>()) {
				if (auto *music = dynamic_cast<MZGram::Player::Music*>(child)) {
					music->setSearchQuery(QString());
					break;
				}
			}
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			MZGram::Player::Library::Instance().clearDemoData();
		},
	});
	pages.push_back({
		.name = u"music_playlists"_q,
		.size = wide,
		.open = [] {
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			SelectMusicTab(MZGram::Player::Music::Section::Playlists);
		},
		.cleanup = [] {
			for (auto *child : Root()->findChildren<QWidget*>()) {
				if (auto *music = dynamic_cast<MZGram::Player::Music*>(child)) {
					music->setSearchQuery(QString());
					break;
				}
			}
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			MZGram::Player::Library::Instance().clearDemoData();
		},
	});
	pages.push_back({
		.name = u"music_albums"_q,
		.size = wide,
		.open = [] {
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			SelectMusicTab(MZGram::Player::Music::Section::Albums);
		},
		.cleanup = [] {
			for (auto *child : Root()->findChildren<QWidget*>()) {
				if (auto *music = dynamic_cast<MZGram::Player::Music*>(child)) {
					music->setSearchQuery(QString());
					break;
				}
			}
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			MZGram::Player::Library::Instance().clearDemoData();
		},
	});
	pages.push_back({
		.name = u"music_folders"_q,
		.size = wide,
		.open = [] {
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			SelectMusicTab(MZGram::Player::Music::Section::Folders);
		},
		.cleanup = [] {
			for (auto *child : Root()->findChildren<QWidget*>()) {
				if (auto *music = dynamic_cast<MZGram::Player::Music*>(child)) {
					music->setSearchQuery(QString());
					break;
				}
			}
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			MZGram::Player::Library::Instance().clearDemoData();
		},
	});
	pages.push_back({
		.name = u"music_search"_q,
		.size = wide,
		.open = [] {
			base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(true);
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			using namespace MZGram::Player;
			auto *music = FindMusicWidget();
			if (!music) return;
			const auto &lib = Library::Instance();
			std::vector<SearchItem> localItems;
			if (lib.tracks().size() >= 4) {
				SearchItem locAlbum;
				locAlbum.kind = SearchKind::Albums;
				locAlbum.source = TrackSource::Local;
				locAlbum.id = u"local_album:synth"_q;
				locAlbum.browseId = u"synth horizons"_q;
				locAlbum.title = u"Synth Horizons"_q;
				locAlbum.artist = u"Neon Pulse"_q;
				locAlbum.track.id = lib.tracks()[2].id;
				locAlbum.sourceLabel = MZGram::TrNow("player_source_local");
				localItems.push_back(std::move(locAlbum));

				SearchItem locTrack;
				locTrack.kind = SearchKind::Tracks;
				locTrack.source = TrackSource::Local;
				locTrack.id = lib.tracks()[2].id;
				locTrack.title = lib.tracks()[2].title;
				locTrack.artist = lib.tracks()[2].artist;
				locTrack.durationMs = lib.tracks()[2].durationMs;
				locTrack.sourceLabel = MZGram::TrNow("player_source_local");
				locTrack.track = lib.tracks()[2].toQueueTrack();
				localItems.push_back(std::move(locTrack));
			}

			std::vector<SearchItem> tgItems;
			{
				SearchItem tgTrack;
				tgTrack.kind = SearchKind::Tracks;
				tgTrack.source = TrackSource::Telegram;
				tgTrack.id = u"tg:demo:201"_q;
				tgTrack.title = u"Pulse of Kyiv (Live)"_q;
				tgTrack.artist = u"Night Tram"_q;
				tgTrack.durationMs = 228000;
				tgTrack.sourceLabel = u"Music Club"_q;
				tgTrack.track.source = TrackSource::Telegram;
				tgTrack.track.id = tgTrack.id;
				tgTrack.track.title = tgTrack.title;
				tgTrack.track.artist = tgTrack.artist;
				tgTrack.track.durationMs = tgTrack.durationMs;
				tgTrack.track.sourceLabel = tgTrack.sourceLabel;
				tgItems.push_back(std::move(tgTrack));
			}

			std::vector<SearchItem> ytItems;
			const auto ytUrl1 = u"https://demo.invalid/search_yt1.jpg"_q;
			const auto ytUrl2 = u"https://demo.invalid/search_yt2.jpg"_q;
			const auto ytArtUrl = u"https://demo.invalid/search_art.jpg"_q;
			YouTubeClient::Instance().setDemoThumbnail(ytUrl1, MakeDemoCover(3));
			YouTubeClient::Instance().setDemoThumbnail(ytUrl2, MakeDemoCover(5));
			YouTubeClient::Instance().setDemoThumbnail(ytArtUrl, MakeDemoCover(7));
			{
				SearchItem ytArt;
				ytArt.kind = SearchKind::Artists;
				ytArt.source = TrackSource::YouTube;
				ytArt.id = u"yt:artist:UCdemoPulse"_q;
				ytArt.browseId = u"UCdemoPulse"_q;
				ytArt.title = u"Neon Pulse"_q;
				ytArt.artist = u"1.2M monthly listeners"_q;
				ytArt.coverUrl = ytArtUrl;
				ytArt.sourceLabel = u"YouTube Music"_q;
				ytItems.push_back(std::move(ytArt));

				auto mkYt = [&](const QString &vid, const QString &t, const QString &a, const QString &u, qint64 d) {
					SearchItem s;
					s.kind = SearchKind::Tracks;
					s.source = TrackSource::YouTube;
					s.id = u"yt:"_q + vid;
					s.title = t;
					s.artist = a;
					s.coverUrl = u;
					s.durationMs = d;
					s.sourceLabel = u"YouTube Music"_q;
					s.track.source = TrackSource::YouTube;
					s.track.id = s.id;
					s.track.videoId = vid;
					s.track.title = t;
					s.track.artist = a;
					s.track.coverUrl = u;
					s.track.durationMs = d;
					return s;
				};
				ytItems.push_back(mkYt(u"srchYt00001"_q, u"Electric Pulse (Remastered)"_q, u"Neon Pulse"_q, ytUrl1, 254000));
				ytItems.push_back(mkYt(u"srchYt00002"_q, u"Afterglow Pulse"_q, u"Skyline Waves"_q, ytUrl2, 196000));
			}
			music->setDemoUnifiedSearch(u"Pulse"_q, std::move(localItems), std::move(tgItems), std::move(ytItems));
		},
		.cleanup = CleanupMusicScene,
	});
	pages.push_back({
		.name = u"music_yt_home"_q,
		.size = tall,
		.open = [] {
			base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(true);
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			using namespace MZGram::Player;
			auto *music = FindMusicWidget();
			if (!music) return;
			struct DemoSong {
				const char *title;
				const char *artist;
				int durSec;
			};
			static const DemoSong kSongs[] = {
				{ "Instant Horizon", "Neon Pulse", 242 },
				{ "Midnight Overdrive", "Neon Pulse", 218 },
				{ "Around the Coast", "Neon Pulse", 264 },
				{ "Solar Echoes", "Skyline Waves", 195 },
				{ "Velvet Static", "Glass Harbor", 231 },
				{ "Hollow Thunder", "Iron Valley", 287 },
				{ "Copper Rain", "River Stones", 204 },
				{ "Starlight Transit", "Arctic Echo", 256 },
				{ "Paper Lanterns", "Acoustic Duo", 189 },
				{ "Night Ferry", "Olena Synth", 224 },
				{ "Silver Pines", "Mountain Wave", 212 },
				{ "Driftwood", "River Stones", 198 },
				{ "Amber Signal", "Glass Harbor", 245 },
				{ "Redwood Trail", "Urban Folk", 208 },
				{ "Quiet Storm", "Arctic Echo", 271 },
				{ "Blue Hour", "Acoustic Duo", 193 },
				{ "Parallel Lines", "Skyline Waves", 236 },
				{ "Golden Gate Dusk", "Urban Folk", 220 },
				{ "Summer Horizon", "Cerrone Wave", 359 },
				{ "Carpathian Wind", "Mountain Wave", 244 },
				{ "Kyiv After Rain", "Olena Synth", 215 },
				{ "Harbor Lights", "Glass Harbor", 238 },
			};
			std::vector<SearchItem> items;
			items.reserve(std::size(kSongs));
			for (int i = 0; i < int(std::size(kSongs)); ++i) {
				const auto url = u"https://demo.invalid/yt_home_%1.jpg"_q.arg(i);
				YouTubeClient::Instance().setDemoThumbnail(url, MakeDemoCover(i));
				const auto vid = u"ytHome%1"_q.arg(i, 5, 10, QChar('0'));
				SearchItem it;
				it.kind = SearchKind::Tracks;
				it.source = TrackSource::YouTube;
				it.id = u"yt:"_q + vid;
				it.title = QString::fromUtf8(kSongs[i].title);
				it.artist = QString::fromUtf8(kSongs[i].artist);
				it.coverUrl = url;
				it.durationMs = kSongs[i].durSec * 1000LL;
				it.track.source = TrackSource::YouTube;
				it.track.id = it.id;
				it.track.videoId = vid;
				it.track.title = it.title;
				it.track.artist = it.artist;
				it.track.coverUrl = url;
				it.track.durationMs = it.durationMs;
				items.push_back(std::move(it));
			}
			music->setDemoYouTubeHome(std::move(items), false, QString());
		},
		.cleanup = CleanupMusicScene,
	});
	pages.push_back({
		.name = u"music_yt_artist"_q,
		.size = wide,
		.open = [] {
			base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(true);
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			using namespace MZGram::Player;
			auto *music = FindMusicWidget();
			if (!music) return;
			YouTubeBrowsePage page;
			page.ok = true;
			page.isArtist = true;
			page.browseId = u"UCdemoArtist01"_q;
			page.title = u"Neon Pulse"_q;
			page.subtitle = u"1.2M monthly listeners"_q;
			auto mkGroup = [&](SearchKind kind, const QString &bid, const QString &t, const QString &a, int cov) {
				const auto u = u"https://demo.invalid/art_%1.jpg"_q.arg(cov);
				YouTubeClient::Instance().setDemoThumbnail(u, MakeDemoCover(cov));
				SearchItem s;
				s.kind = kind;
				s.source = TrackSource::YouTube;
				s.id = u"yt:g:"_q + bid;
				s.browseId = bid;
				s.title = t;
				s.artist = a;
				s.coverUrl = u;
				return s;
			};
			page.albums.push_back(mkGroup(SearchKind::Albums, u"MPREb_demo1"_q, u"Synth Horizons"_q, u"2026"_q, 1));
			page.albums.push_back(mkGroup(SearchKind::Albums, u"MPREb_demo2"_q, u"Night Drive"_q, u"2024"_q, 4));
			page.singles.push_back(mkGroup(SearchKind::Albums, u"MPREb_demo3"_q, u"Electric Pulse (Single)"_q, u"2026"_q, 9));
			page.similarArtists.push_back(mkGroup(SearchKind::Artists, u"UCdemoSim1"_q, u"Skyline Waves"_q, u"640K listeners"_q, 6));
			for (int i = 0; i < 4; ++i) {
				const auto u = u"https://demo.invalid/art_t_%1.jpg"_q.arg(i);
				YouTubeClient::Instance().setDemoThumbnail(u, MakeDemoCover(i + 2));
				SearchItem tr;
				tr.kind = SearchKind::Tracks;
				tr.source = TrackSource::YouTube;
				tr.id = u"yt:artT%1"_q.arg(i);
				tr.title = QStringList({ u"Midnight Highway"_q, u"Distant Echoes"_q, u"Electric Pulse"_q, u"Neon Horizon"_q })[i];
				tr.artist = u"Neon Pulse"_q;
				tr.coverUrl = u;
				tr.durationMs = (210 + i * 19) * 1000LL;
				tr.track.source = TrackSource::YouTube;
				tr.track.id = tr.id;
				tr.track.videoId = u"artVid0000%1"_q.arg(i);
				tr.track.title = tr.title;
				tr.track.artist = tr.artist;
				tr.track.coverUrl = u;
				tr.track.durationMs = tr.durationMs;
				page.tracks.push_back(std::move(tr));
			}
			music->setDemoYouTubeBrowse(std::move(page), false, QString());
		},
		.cleanup = CleanupMusicScene,
	});
	pages.push_back({
		.name = u"music_yt_album"_q,
		.size = wide,
		.open = [] {
			base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(true);
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			using namespace MZGram::Player;
			auto *music = FindMusicWidget();
			if (!music) return;
			const auto albCov = u"https://demo.invalid/alb_cover.jpg"_q;
			YouTubeClient::Instance().setDemoThumbnail(albCov, MakeDemoCover(1));
			YouTubeBrowsePage page;
			page.ok = true;
			page.isArtist = false;
			page.browseId = u"MPREb_demo1"_q;
			page.title = u"Synth Horizons"_q;
			page.artistName = u"Neon Pulse"_q;
			page.artistBrowseId = u"UCdemoArtist01"_q;
			const QStringList titles = {
				u"01. Opening Signal"_q,
				u"02. Midnight Highway"_q,
				u"03. Distant Echoes"_q,
				u"04. Glass Skyline"_q,
				u"05. Afterglow"_q,
			};
			for (int i = 0; i < titles.size(); ++i) {
				SearchItem tr;
				tr.kind = SearchKind::Tracks;
				tr.source = TrackSource::YouTube;
				tr.id = u"yt:albT%1"_q.arg(i);
				tr.title = titles[i];
				tr.artist = u"Neon Pulse"_q;
				tr.coverUrl = albCov;
				tr.durationMs = (195 + i * 22) * 1000LL;
				tr.track.source = TrackSource::YouTube;
				tr.track.id = tr.id;
				tr.track.videoId = u"albVid0000%1"_q.arg(i);
				tr.track.title = tr.title;
				tr.track.artist = tr.artist;
				tr.track.album = page.title;
				tr.track.coverUrl = albCov;
				tr.track.durationMs = tr.durationMs;
				page.tracks.push_back(std::move(tr));
			}
			music->setDemoYouTubeBrowse(std::move(page), false, QString());
		},
		.cleanup = CleanupMusicScene,
	});
	pages.push_back({
		.name = u"music_yt_loading"_q,
		.size = wide,
		.open = [] {
			base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(true);
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			if (auto *music = FindMusicWidget()) {
				music->setDemoYouTubeHome({}, true, QString());
			}
		},
		.cleanup = CleanupMusicScene,
	});
	pages.push_back({
		.name = u"music_yt_error"_q,
		.size = wide,
		.open = [] {
			base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(true);
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			if (auto *music = FindMusicWidget()) {
				music->setDemoYouTubeHome(
					{},
					false,
					u"YouTube Music request failed (HTTP 503). Check your connection and try again."_q);
			}
		},
		.cleanup = CleanupMusicScene,
	});
	pages.push_back({
		.name = u"music_empty"_q,
		.size = wide,
		.open = [] {
			MZGram::Player::Library::Instance().setDemoData({}, {});
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			SelectMusicTab(MZGram::Player::Music::Section::Tracks);
		},
		.cleanup = CleanupMusicScene,
	});
	pages.push_back({
		.name = u"music_long_titles"_q,
		.size = wide,
		.open = [] {
			using namespace MZGram::Player;
			auto mk = [](int idx, const QString &title, const QString &artist, const QString &album) {
				LocalTrack t;
				t.path = u"C:/Users/Demo/Music/VeryLongCollectionFolderNameForTestingElision/track_%1.flac"_q.arg(idx);
				t.id = MakeLocalTrackId(t.path);
				t.folderPath = QFileInfo(t.path).absolutePath();
				t.folderName = QFileInfo(t.folderPath).fileName();
				t.title = title;
				t.artist = artist;
				t.album = album;
				t.durationMs = 312000 + idx * 45000;
				t.format = u"FLAC"_q;
				return t;
			};
			std::vector<LocalTrack> tracks = {
				mk(1, u"An Extraordinarily Long Symphonic Movement Title With Extended Orchestral Variations in D Minor (2026 Remastered Edition)"_q, u"The Grand Philharmonic Chamber Ensemble Featuring Guest Soloists From Kyiv & Lviv"_q, u"Complete Anthology of Midnight Symphonies Vol. IV"_q),
				mk(2, u"ContinuousUnbrokenSuperLongFilenameWithoutAnySpacesOrHyphensWhatsoever_2026_FinalMaster_24bit_96kHz"_q, u"UnbrokenArtistIdentifierStringWithoutSpacesToVerifyCleanElision"_q, u"UnbrokenAlbumTitleWithoutSpaces"_q),
				mk(3, u"Short Title"_q, u"An Unusually Verbose Collaborative Artist Credit That Keeps Going Past The Column Edge"_q, u"Standard Album"_q),
			};
			std::vector<QString> ids = { tracks[0].id, tracks[1].id, tracks[2].id };
			Library::Instance().setDemoData(std::move(tracks), {});
			for (int i = 0; i < 3; ++i) {
				Library::Instance().setDemoCover(ids[i], MakeDemoCover(i + 5));
			}
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			SelectMusicTab(MZGram::Player::Music::Section::Tracks);
		},
		.cleanup = CleanupMusicScene,
	});
	pages.push_back({
		.name = u"music_multiselect"_q,
		.size = wide,
		.open = [] {
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			SelectMusicTab(MZGram::Player::Music::Section::Tracks);
			if (auto *music = FindMusicWidget()) {
				music->setDemoMultiSelect({ 0, 2 });
			}
		},
		.cleanup = CleanupMusicScene,
	});
	pages.push_back({
		.name = u"music_online_consent"_q,
		.size = wide,
		.open = [] {
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			SelectMusicTab(MZGram::Player::Music::Section::Online);
		},
		.cleanup = [] {
			for (auto *child : Root()->findChildren<QWidget*>()) {
				if (auto *music = dynamic_cast<MZGram::Player::Music*>(child)) {
					music->setSearchQuery(QString());
					break;
				}
			}
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			MZGram::Player::Library::Instance().clearDemoData();
		},
	});
	pages.push_back({
		.name = u"music_downloads"_q,
		.size = wide,
		.open = [] {
			SeedDemoLocalLibrary();
			MZGram::Player::DownloadManager::Instance().setDemoDownloads({
				{
					.videoId = u"dlDemo00001"_q,
					.title = u"Kyiv Midnight (Synth Mix)"_q,
					.artist = u"Olena Synth"_q,
					.status = MZGram::Player::DownloadStatus::Downloading,
					.progress = 64,
				},
				{
					.videoId = u"dlDemo00002"_q,
					.title = u"Carpathian Echoes"_q,
					.artist = u"Mountain Wave"_q,
					.status = MZGram::Player::DownloadStatus::Queued,
					.progress = 0,
				},
				{
					.videoId = u"dlDemo00003"_q,
					.title = u"Dnipro Breeze"_q,
					.artist = u"River Lights"_q,
					.status = MZGram::Player::DownloadStatus::Failed,
					.error = u"Network timeout"_q,
				},
				{
					.videoId = u"dlDemo00004"_q,
					.title = u"Golden Gate Morning"_q,
					.artist = u"Urban Folk"_q,
					.status = MZGram::Player::DownloadStatus::Done,
					.progress = 100,
					.savedPath = u"C:/Music/MZGram/Urban Folk - Golden Gate Morning.m4a"_q,
				},
			});
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			SelectMusicTab(MZGram::Player::Music::Section::Tracks);
		},
		.cleanup = [] {
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			MZGram::Player::DownloadManager::Instance().clearDemoDownloads();
			MZGram::Player::Library::Instance().clearDemoData();
		},
	});
	pages.push_back({
		.name = u"music_recap"_q,
		.size = wide,
		.open = [] {
			SeedDemoLocalLibrary();
			const auto nowMs = qint64(1770000000000LL);
			const auto dayMs = qint64(86400000LL);
			MZGram::Player::ListeningStats::Instance().setDemoEvents({
				{ nowMs - 3600000LL, u"2026-02-01"_q, u"Midnight Highway"_q, u"Neon Pulse"_q, u"Night Drive"_q, u"Synth"_q, 265, QString(), QString() },
				{ nowMs - 7200000LL, u"2026-02-01"_q, u"Midnight Highway"_q, u"Neon Pulse"_q, u"Night Drive"_q, u"Synth"_q, 265, QString(), QString() },
				{ nowMs - dayMs, u"2026-01-31"_q, u"Distant Echoes"_q, u"Neon Pulse"_q, u"Night Drive"_q, u"Synth"_q, 241, QString(), QString() },
				{ nowMs - 2 * dayMs, u"2026-01-30"_q, u"City Rain"_q, u"Acoustic Duo"_q, u"Quiet Streets"_q, u"Indie"_q, 198, QString(), QString() },
				{ nowMs - 3 * dayMs, u"2026-01-29"_q, u"Morning Breeze"_q, u"Acoustic Duo"_q, u"Quiet Streets"_q, u"Indie"_q, 214, QString(), QString() },
				{ nowMs - 5 * dayMs, u"2026-01-27"_q, u"Golden Gate"_q, u"Urban Folk"_q, u"Kyiv Dawn"_q, u"Folk"_q, 232, QString(), QString() },
			});
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			SelectMusicTab(MZGram::Player::Music::Section::Recap);
		},
		.cleanup = [] {
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			MZGram::Player::ListeningStats::Instance().clearDemoEvents();
			MZGram::Player::Library::Instance().clearDemoData();
		},
	});
	pages.push_back({
		.name = u"music_narrow"_q,
		.size = QSize(520, 780),
		.open = [] {
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			SelectMusicTab(MZGram::Player::Music::Section::Tracks);
		},
		.cleanup = [] {
			for (auto *child : Root()->findChildren<QWidget*>()) {
				if (auto *music = dynamic_cast<MZGram::Player::Music*>(child)) {
					music->setSearchQuery(QString());
					break;
				}
			}
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			MZGram::Player::Library::Instance().clearDemoData();
		},
	});
	pages.push_back({
		.name = u"player_narrow"_q,
		.size = QSize(520, 780),
		.open = [] {
			StartDemoSong();
		},
		.afterSettle = [] {
			Core::App().activePrimaryWindow()->widget()->showPlayer();
		},
		.cleanup = [] {
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			Media::Player::instance()->stopAndClose();
		},
	});
	pages.push_back({
		.name = u"player"_q,
		.size = wide,
		.open = [] {
			StartDemoSong();
		},
		.afterSettle = [] {
			Core::App().activePrimaryWindow()->widget()->showPlayer();
		},
		.cleanup = [] {
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			::Media::Player::instance()->stopAndClose();
		},
	});
	pages.push_back({
		.name = u"player_queue"_q,
		.size = wide,
		.open = [] {
			StartMixedDemoQueue();
		},
		.afterSettle = [] {
			// Verify seamless transition from local file -> Telegram chat song -> local file.
			const auto inst = ::Media::Player::instance();
			const auto movedNext = inst->next(AudioMsgId::Type::Song);
			const auto movedPrev = inst->previous(AudioMsgId::Type::Song);
			if (!movedNext || !movedPrev) {
				LOG(("TEST_RESULT: FAIL player_queue next/prev failed"));
			}
			Core::App().activePrimaryWindow()->widget()->showPlayer();
			for (auto *child : Root()->findChildren<QWidget*>()) {
				if (auto *panel = dynamic_cast<MZGram::Player::Panel*>(child)) {
					panel->showTab(MZGram::Player::Panel::Tab::Queue);
					break;
				}
			}
		},
		.cleanup = [] {
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			MZGram::Player::Engine::Instance().clearQueue();
			MZGram::Player::YouTubeClient::Instance().clearDemoThumbnails();
		},
	});
	pages.push_back({
		.name = u"player_youtube"_q,
		.size = wide,
		.open = [] {
			SeedDemoLocalLibrary();
			StartDemoYouTubeSong();
		},
		.afterSettle = [] {
			Core::App().activePrimaryWindow()->widget()->showPlayer();
			ClickInPlayer(MZGram::TrNow("player_favorite"));
			if (!MZGram::Player::Library::Instance().isFavorite(
					MZGram::Player::MakeYouTubeTrackId(u"demoSong001"_q))) {
				Fail(u"player favorite"_q, u"the song was not added"_q);
			}
		},
		.cleanup = [] {
			ClickInPlayer(MZGram::TrNow("player_unfavorite"));
			CleanupPlayerScene();
		},
	});
	pages.push_back({
		.name = u"player_menu"_q,
		.size = wide,
		.open = [] {
			StartDemoYouTubeSong();
		},
		.popup = true,
		.afterSettle = [] {
			Core::App().activePrimaryWindow()->widget()->showPlayer();
			ClickInPlayer(MZGram::TrNow("player_more"));
		},
		.cleanup = CleanupPlayerScene,
	});
	pages.push_back({
		.name = u"player_to_artist"_q,
		.size = wide,
		.open = [] {
			SeedDemoLocalLibrary();
			StartDemoYouTubeSong();
		},
		.afterSettle = [] {
			Core::App().activePrimaryWindow()->widget()->showPlayer();
			ClickInPlayer(
				MZGram::TrNow("player_go_to_artist").arg(u"Neon Pulse"_q));
		},
		.cleanup = CleanupPlayerScene,
	});
	pages.push_back({
		.name = u"search"_q,
		.size = wide,
		.open = [] {
			Controller()->searchMessages(u"Olena"_q, Dialogs::Key());
		},
		.cleanup = [] {
			Controller()->searchMessages(QString(), Dialogs::Key());
			if (const auto focused = QApplication::focusWidget()) {
				auto esc = QKeyEvent(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
				QApplication::sendEvent(focused, &esc);
			}
		},
	});
	for (auto &scene : MZGram::Test::MoreScenes()) {
		pages.push_back(std::move(scene));
	}
	for (auto &scene : MZGram::Test::ServerDataScenes()) {
		pages.push_back(std::move(scene));
	}
	result.insert(menus, pages.begin(), pages.end());
	result.push_back({
		.name = u"music_menu"_q,
		.size = wide,
		.open = [] {
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.popup = true,
		.afterSettle = [] {
			ContextMenu({ u"MZGram::Player::TrackList"_q }, QPoint(180, 28));
		},
		.cleanup = CleanupMusicScene,
	});
	for (auto &scene : MZGram::Test::RestScenes()) {
		result.push_back(std::move(scene));
	}

	// Closed at once, this box comes back above the scenes after it.
	std::stable_partition(result.begin(), result.end(), [](const Scene &scene) {
		return scene.name != u"box_gift_craft"_q;
	});
	return result;
}

void AppendScene(not_null<Runner*> runner, const QString &theme, Scene scene) {
	const auto name = theme + '_' + scene.name;
	const auto opened = std::make_shared<crl::time>();
	runner->add({
		.name = u"open "_q + name,
		.run = [=] {
			*opened = crl::now();
			const auto scale = style::Scale() / 100.;
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			Controller()->hideLayer(anim::type::instant);
			Controller()->clearSectionStack();
			Root()->resize(
				qRound(scene.size.width() * scale),
				qRound(scene.size.height() * scale));
			scene.open();
		},
		.until = [=] {
			return crl::now() - *opened > std::max(kSettle, scene.settle);
		},
	});
	if (scene.afterSettle) {
		const auto settled = std::make_shared<crl::time>();
		runner->add({
			.name = u"popup "_q + name,
			.run = [=] {
				*settled = crl::now();
				scene.afterSettle();
			},
			.until = [=] { return crl::now() - *settled > crl::time(300); },
		});
	}
	runner->captureAndInspect(
		name,
		[=]() -> QWidget* {
			HideNoise(Root());
			return scene.target
				? scene.target()
				: scene.popup
				? QApplication::activePopupWidget()
				: Root();
		},
		{},
		[=](QWidget *widget, const QImage &) {
			auto tree = QString();
			DumpTree(widget, widget->mapToGlobal(QPoint()), 0, tree);
			auto file = QFile(ScreenshotsDir() + name + u".txt"_q);
			if (file.open(QIODevice::WriteOnly)) {
				file.write(tree.toUtf8());
			}
			Audit(widget, name);
			if (scene.popup) {
				widget->close();
			}
			if (scene.cleanup) {
				scene.cleanup();
			}
		});
}

bool Setup(not_null<Runner*> runner) {
	const auto wanted = List("MZGRAM_SCENES", QString());
	if (wanted.isEmpty()) {
		return false;
	}
	runner->add({
		.name = u"window"_q,
		.until = [] { return Root() != nullptr; },
		.timeout = kStartupStageTimeout,
	});
	runner->add({
		.name = u"made-up account"_q,
		.run = SignIn,
		.until = [] { return Controller() != nullptr; },
	});
	const auto all = wanted.contains(u"all"_q);
	// "2/3": the second third of the screens, the rest in other processes.
	const auto part = qEnvironmentVariable("MZGRAM_SCENES_PART").split('/');
	const auto parts = std::max(part.value(1).toInt(), 1);
	const auto index = std::clamp(part.value(0).toInt(), 1, parts) - 1;
	auto known = QStringList();
	for (const auto &theme : List("MZGRAM_SCENES_THEME", u"day,night"_q)) {
		const auto switched = AppendPaletteSwitch(runner, {
			.name = theme,
			.mode = (theme == u"night"_q)
				? PaletteMode::Night
				: PaletteMode::Day,
		});
		if (theme == u"custom"_q) {
			runner->add({ .name = u"custom theme"_q, .run = ApplyCustomTheme });
		}
		auto chosen = std::vector<Scene>();
		for (const auto &scene : Scenes()) {
			known.push_back(scene.name);
			if (all || wanted.contains(scene.name)) {
				chosen.push_back(scene);
			}
		}
		const auto count = int(chosen.size());
		const auto till = count * (index + 1) / parts;
		for (auto i = count * index / parts; i != till; ++i) {
			AppendScene(runner, theme, chosen[i]);
		}
		[[maybe_unused]] const auto restored = AppendPaletteRestore(
			runner,
			switched);
	}
	for (const auto &name : wanted) {
		if (name != u"all"_q && !known.contains(name)) {
			runner->add({ .name = u"scene names"_q, .run = [=] {
				Fail(u"unknown scene"_q, name);
			} });
		}
	}
	return true;
}

const auto Registered = [] {
	RegisterScenarioProvider(Setup);
	return true;
}();

} // namespace

QString MZGram::Test::SilentTrackFile() {
	return EnsureSilentTrackFile();
}

#endif // _DEBUG || TDESKTOP_RELEASE_TEST_HARNESS
