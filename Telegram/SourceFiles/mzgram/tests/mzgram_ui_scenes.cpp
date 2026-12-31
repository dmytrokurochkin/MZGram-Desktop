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
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_options.h"
#include "mzgram/mzgram_player_downloads.h"
#include "mzgram/mzgram_player_engine.h"
#include "mzgram/mzgram_player_library.h"
#include "mzgram/mzgram_player_music.h"
#include "mzgram/mzgram_player_stats.h"
#include "mzgram/mzgram_settings.h"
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
	engine.playList(std::move(tracks), 0, u"Mixed Queue"_q, false);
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
	PlaylistsStore store;
	store.toggleFavorite(tracks[0].toQueueTrack());
	store.toggleFavorite(tracks[2].toQueueTrack());
	const auto pl1 = store.create(u"Evening Focus"_q);
	store.addTrack(pl1, tracks[0].toQueueTrack());
	store.addTrack(pl1, tracks[2].toQueueTrack());
	const auto pl2 = store.create(u"Road Mix"_q);
	store.addTrack(pl2, tracks[1].toQueueTrack());
	store.addTrack(pl2, tracks[4].toQueueTrack());
	Library::Instance().setDemoData(std::move(tracks), std::move(store));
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
			SeedDemoLocalLibrary();
			Core::App().activePrimaryWindow()->widget()->showMusic();
		},
		.afterSettle = [] {
			for (auto *child : Root()->findChildren<QWidget*>()) {
				if (auto *music = dynamic_cast<MZGram::Player::Music*>(child)) {
					music->setSearchQuery(u"Pulse"_q);
					return;
				}
			}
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
		},
		.cleanup = [] {
			Core::App().activePrimaryWindow()->widget()->hidePlayerOverlay();
			MZGram::Player::Engine::Instance().clearQueue();
		},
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
	for (auto &scene : MZGram::Test::ServerDataScenes()) {
		pages.push_back(std::move(scene));
	}
	result.insert(menus, pages.begin(), pages.end());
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
		for (const auto &scene : Scenes()) {
			known.push_back(scene.name);
			if (all || wanted.contains(scene.name)) {
				AppendScene(runner, theme, scene);
			}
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

#endif // _DEBUG || TDESKTOP_RELEASE_TEST_HARNESS
