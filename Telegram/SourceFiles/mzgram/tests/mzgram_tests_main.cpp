/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "base/basic_types.h"
#include "mzgram/mzgram_ai_rules.h"
#include "mzgram/mzgram_archive_rules.h"
#include "mzgram/mzgram_archive_wipe.h"
#include "mzgram/mzgram_branding_rules.h"
#include "mzgram/mzgram_ipc_rules.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_local_pins_rules.h"
#include "mzgram/mzgram_material_rules.h"
#include "mzgram/mzgram_peer_id.h"
#include "mzgram/mzgram_player_ffmpeg.h"
#include "mzgram/mzgram_player_library_rules.h"
#include "mzgram/mzgram_player_lyrics.h"
#include "mzgram/mzgram_player_queue_rules.h"
#include "mzgram/mzgram_player_rules.h"
#include "mzgram/mzgram_player_scheme.h"
#include "mzgram/mzgram_player_search_rules.h"
#include "mzgram/mzgram_player_stats_rules.h"
#include "mzgram/mzgram_player_tags.h"
#include "mzgram/mzgram_player_upscale.h"
#include "mzgram/mzgram_player_youtube_rules.h"
#include "mzgram/mzgram_presence_rules.h"
#include "mzgram/mzgram_protected_content.h"
#include "mzgram/mzgram_self_update_rules.h"
#include "mzgram/mzgram_settings_rows.h"
#include "mzgram/mzgram_unblock.h"
#include "mzgram/mzgram_text_filters.h"
#include "mzgram/mzgram_update_install.h"
#include "mzgram/mzgram_update_rules.h"
#include "mzgram/mzgram_url_scheme.h"

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QTemporaryDir>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QUrl>

#include "base/options.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif // _WIN32

namespace {

int failures = 0;
int total = 0;

void Check(bool condition, const char *name, const char *detail) {
	++total;
	if (condition) {
		std::printf("PASS: %s\n", name);
	} else {
		++failures;
		std::printf("FAIL: %s (%s)\n", name, detail);
	}
}

void SetZalgoOption(bool enabled) {
	base::options::lookup<bool>(MZGram::kOptionStripZalgoText).set(enabled);
}

void TestStripDoesNothingWhenOff() {
	SetZalgoOption(false);
	const auto zalgo = QString::fromUtf8(
		"Z\xcc\xb6\xcc\xa1\xcd\x81""a\xcc\x80\xcc\x81l\xcc\xb6g\xcc\xb5o\xcc\x80");
	const auto result = MZGram::StripZalgo(zalgo);
	Check(
		result == zalgo,
		"StripZalgo leaves text unchanged when the option is off",
		result.toStdString().c_str());
}

void TestStripRemovesCombiningMarksWhenOn() {
	SetZalgoOption(true);
	const auto zalgo = QString::fromUtf8(
		"Z\xcc\xb6\xcc\xa1\xcd\x81""a\xcc\x80\xcc\x81l\xcc\xb6g\xcc\xb5o\xcc\x80");
	const auto result = MZGram::StripZalgo(zalgo);
	Check(
		result == QString("Zalgo"),
		"StripZalgo removes combining marks when the option is on",
		result.toStdString().c_str());
}

void TestStripLeavesPlainTextUnchanged() {
	SetZalgoOption(true);
	const auto plain = QString("Just a normal message, punctuation included!");
	const auto result = MZGram::StripZalgo(plain);
	Check(
		result == plain,
		"StripZalgo leaves plain text unchanged",
		result.toStdString().c_str());
}

void TestStripHandlesEmpty() {
	SetZalgoOption(true);
	const auto result = MZGram::StripZalgo(QString());
	Check(
		result.isEmpty(),
		"StripZalgo handles an empty string",
		result.toStdString().c_str());
}

// Every MZGram text is in English and Ukrainian, with the same %1, %2.
void TestEveryPhraseInBothLanguages() {
	// Read the same in both languages.
	const auto same = QSet<QString>{
		u"settings_title"_q,
		u"details_id"_q,
		u"hide_row_premium"_q,
		u"hide_row_business"_q,
		u"player_source_telegram"_q,
		u"player_source_youtube"_q,
		u"player_youtube"_q,
	};
	const auto cyrillic = QRegularExpression(u"[\\x{0400}-\\x{04FF}]"_q);
	const auto placeholders = [](const QString &text) {
		auto result = QStringList();
		auto i = QRegularExpression(u"%[0-9]"_q).globalMatch(text);
		while (i.hasNext()) {
			result.push_back(i.next().captured());
		}
		result.sort();
		return result;
	};
	auto keys = QSet<QString>();
	auto problems = QStringList();
	for (const auto &phrase : MZGram::Phrases()) {
		const auto key = QString::fromUtf8(phrase.key);
		const auto english = QString::fromUtf8(phrase.english);
		const auto ukrainian = QString::fromUtf8(phrase.ukrainian);
		if (keys.contains(key)) {
			problems.push_back(key + u": twice"_q);
		}
		keys.insert(key);
		if (english.trimmed().isEmpty() || ukrainian.trimmed().isEmpty()) {
			problems.push_back(key + u": empty"_q);
		} else if (english == ukrainian && !same.contains(key)) {
			problems.push_back(key + u": not translated"_q);
		}
		if (placeholders(english) != placeholders(ukrainian)) {
			problems.push_back(key + u": placeholders differ"_q);
		}
		// Never part English, part Ukrainian
		if (english.contains(cyrillic)) {
			problems.push_back(key + u": Cyrillic in English"_q);
		}
		if (!same.contains(key) && !ukrainian.contains(cyrillic)) {
			problems.push_back(key + u": not Ukrainian"_q);
		}
	}
	std::printf("string table: %d phrases\n", int(keys.size()));
	Check(
		problems.isEmpty() && keys.size() > 50,
		"every MZGram phrase is in English and Ukrainian",
		problems.join(u", "_q).toStdString().c_str());
}

// The app's language picks the text.
void TestTranslatePicksTheLanguage() {
	Check(
		MZGram::Translate("section_archive", false) == u"Archive"_q
			&& MZGram::Translate("section_archive", true)
				== QString::fromUtf8("Архів"),
		"Translate returns English or Ukrainian",
		MZGram::Translate("section_archive", true).toStdString().c_str());
}

// Every key the sources ask for is in the table: MZGram::Tr("..."),
// MZGram::TrNow("..."), and the settings screen's Text("...") and switch
// titles.
void TestEveryUsedKeyIsInTheTable() {
	auto keys = QSet<QString>();
	for (const auto &phrase : MZGram::Phrases()) {
		keys.insert(QString::fromUtf8(phrase.key));
	}
	const auto patterns = {
		QRegularExpression(u"\\bTr(?:Now)?\\(\"([a-z0-9_]+)\"\\)"_q),
		QRegularExpression(u"\\bText\\(\"([a-z0-9_]+)\"\\)"_q),
		QRegularExpression(u"_q,\\s*\"([a-z0-9_]+)\",\\s*kOption"_q),
	};
	auto used = 0;
	auto missing = QStringList();
	auto files = QDirIterator(
		QString::fromUtf8(MZGRAM_SOURCE_DIR),
		{ u"*.cpp"_q },
		QDir::Files,
		QDirIterator::Subdirectories);
	while (files.hasNext()) {
		auto file = QFile(files.next());
		if (!file.open(QIODevice::ReadOnly)) {
			continue;
		}
		const auto text = QString::fromUtf8(file.readAll());
		if (!text.contains(u"mzgram/mzgram_lang.h"_q)) {
			continue;
		}
		for (const auto &pattern : patterns) {
			auto i = pattern.globalMatch(text);
			while (i.hasNext()) {
				const auto key = i.next().captured(1);
				++used;
				if (!keys.contains(key)) {
					missing.push_back(key);
				}
			}
		}
	}
	std::printf("keys used in the sources: %d\n", used);
	Check(
		missing.isEmpty() && used > 50,
		"every key the sources use is in the string table",
		missing.join(u", "_q).toStdString().c_str());
}


// Settings > MZGram > Message menu > "Forward and save protected content".

void SetProtectedContentOption(bool enabled) {
	base::options::lookup<bool>(
		MZGram::kOptionSaveProtectedContent).set(enabled);
}

// The app's checks keep the restriction with the switch off and lift it
// with the switch on; chats without it are never restricted.
void TestProtectedContentFollowsTheSwitch() {
	SetProtectedContentOption(false);
	const auto off = !MZGram::AllowsForwarding(false)
		&& MZGram::ForbidsForward(true)
		&& !MZGram::SendAsCopy(true);
	SetProtectedContentOption(true);
	const auto on = MZGram::AllowsForwarding(false)
		&& !MZGram::ForbidsForward(true)
		&& MZGram::SendAsCopy(true);
	const auto open = MZGram::AllowsForwarding(true)
		&& !MZGram::ForbidsForward(false)
		&& !MZGram::SendAsCopy(false);
	SetProtectedContentOption(false);
	const auto openOff = MZGram::AllowsForwarding(true)
		&& !MZGram::ForbidsForward(false)
		&& !MZGram::SendAsCopy(false);
	Check(
		off && on && open && openOff,
		"protected content checks follow the switch",
		!off
			? "switch off does not restrict"
			: !on
			? "switch on still restricts"
			: "unprotected chat restricted");
}

// Forwarding a protected message sends a copy: its text, or its file
// uploaded again with the text as caption; a file not downloaded yet is
// downloaded first.
void TestProtectedCopyPlan() {
	using namespace MZGram;
	using Media = CopyMedia;
	using Kind = CopyKind;
	struct Case {
		const char *what;
		CopySource source;
		CopyPlan plan;
	};
	const auto cases = std::vector<Case>{
		{ "text",
			{ .media = Media::None, .hasText = true },
			{ .kind = Kind::Text } },
		{ "empty",
			{ .media = Media::None },
			{ .kind = Kind::Skip } },
		{ "photo with caption",
			{ .media = Media::Photo, .hasText = true, .fileOnDisk = true },
			{ .kind = Kind::Photo, .caption = true } },
		{ "photo not downloaded",
			{ .media = Media::Photo },
			{ .kind = Kind::Photo, .download = true } },
		{ "photo, captions dropped",
			{
				.media = Media::Photo,
				.hasText = true,
				.fileOnDisk = true,
				.dropCaption = true,
			},
			{ .kind = Kind::Photo } },
		{ "voice",
			{ .media = Media::Voice, .hasText = true, .fileOnDisk = true },
			{ .kind = Kind::Voice } },
		{ "round not downloaded",
			{ .media = Media::Round },
			{ .kind = Kind::Round, .download = true } },
		{ "file not downloaded",
			{ .media = Media::File, .hasText = true },
			{ .kind = Kind::File, .download = true, .caption = true } },
		{ "poll with text",
			{ .media = Media::Other, .hasText = true },
			{ .kind = Kind::Text } },
		{ "poll",
			{ .media = Media::Other },
			{ .kind = Kind::Skip } },
	};
	auto problems = QStringList();
	for (const auto &[what, source, plan] : cases) {
		const auto result = PlanCopy(source);
		if (result.kind != plan.kind
			|| result.download != plan.download
			|| result.caption != plan.caption) {
			problems.push_back(QString::fromUtf8(what));
		}
	}
	Check(
		problems.isEmpty(),
		"protected messages are copied with their text and file",
		problems.join(u", "_q).toStdString().c_str());
}

// The app's checks and forwarding go through the switch.
void TestProtectedContentIsWired() {
	const auto read = [](const char *path) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
		return file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll())
			: QString();
	};
	const auto peer = u"MZGram::AllowsForwarding(allowsForwardingOnServer())"_q;
	const auto wired = std::vector<std::pair<const char*, QString>>{
		{ "data/data_channel.cpp", peer },
		{ "data/data_chat.cpp", peer },
		{ "data/data_user.cpp", peer },
		{
			"history/history_item.cpp",
			u"MZGram::ForbidsForward(forbidsForwardOnServer())"_q,
		},
		{
			"data/data_peer_values.cpp",
			u"rpl::map(MZGram::AllowsForwarding)"_q,
		},
		{ "mzgram/mzgram_settings.cpp", u"kOptionSaveProtectedContent"_q },
	};
	auto missing = QStringList();
	for (const auto &[path, text] : wired) {
		if (!read(path).contains(text)) {
			missing.push_back(QString::fromUtf8(path));
		}
	}
	// Copies are sent before forwardMessages forwards the rest.
	const auto api = read("apiwrap.cpp");
	const auto start = api.indexOf(u" ApiWrap::forwardMessages("_q);
	const auto copies = api.indexOf(
		u"MZGram::SendProtectedCopies(this, draft, action);"_q,
		start);
	const auto forward = api.indexOf(u"CollectForwardRanges("_q, start);
	if (start < 0 || copies < 0 || forward < 0 || copies > forward) {
		missing.push_back(u"apiwrap.cpp"_q);
	}
	Check(
		missing.isEmpty(),
		"protected content checks and forwarding use the switch",
		missing.join(u", "_q).toStdString().c_str());
}


// Settings > MZGram > Archive: a switch for each part, all on by default.

// Other people's messages are kept in every chat, the owner's own and
// service messages never are; deleted messages and edits each follow their
// own switch, and chats with bots follow theirs.
void TestArchiveRules() {
	using namespace MZGram;
	auto &deleted = base::options::lookup<bool>(kOptionSaveDeletedMessages);
	auto &edits = base::options::lookup<bool>(kOptionSaveEditHistory);
	auto &bots = base::options::lookup<bool>(kOptionSaveForBots);
	auto problems = QStringList();
	for (const auto id : {
			kOptionSaveDeletedMessages,
			kOptionSaveEditHistory,
			kOptionSaveArchiveMedia,
			kOptionSaveFormatting,
			kOptionSaveReactions,
			kOptionSaveForBots,
			kOptionSaveFromUsers,
			kOptionSaveInGroups,
			kOptionSaveInChannels,
			kOptionSemiTransparentDeleted,
		}) {
		if (!base::options::lookup<bool>(id).value()) {
			problems.push_back(QString::fromUtf8(id) + u" off by default"_q);
		}
	}
	if (DeletedMark() != QString::fromUtf8("\xf0\x9f\xa7\xb9")
		|| EditedMark() != QString::fromUtf8("\xe2\x9c\x8f\xef\xb8\x8f")) {
		problems.push_back(u"marks are not the broom and the pencil"_q);
	}
	if (kDeletedOpacity != 0.75) {
		problems.push_back(u"deleted opacity is not 75%"_q);
	}
	const auto user = ArchiveSource::User;
	const auto bot = ArchiveSource::Bot;
	if (!KeepsDeleted(false, false, user) || !KeepsEdit(false, false, user)) {
		problems.push_back(u"other people's message not kept"_q);
	}
	if (KeepsDeleted(false, true, user) || KeepsEdit(false, true, user)) {
		problems.push_back(u"own message kept"_q);
	}
	if (KeepsDeleted(true, false, user) || KeepsEdit(true, false, user)) {
		problems.push_back(u"service message kept"_q);
	}
	if (!KeepsDeleted(false, false, bot)) {
		problems.push_back(u"bot not kept by default"_q);
	}
	bots.set(false);
	if (KeepsDeleted(false, false, bot) || KeepsEdit(false, false, bot)) {
		problems.push_back(u"bot kept with its switch off"_q);
	}
	if (!KeepsDeleted(false, false, user)) {
		problems.push_back(u"bot switch affects other messages"_q);
	}
	bots.set(true);
	edits.set(false);
	if (KeepsEdit(false, false, user) || !KeepsDeleted(false, false, user)) {
		problems.push_back(u"edit history switch not on its own"_q);
	}
	edits.set(true);
	deleted.set(false);
	if (KeepsDeleted(false, false, user) || !KeepsEdit(false, false, user)) {
		problems.push_back(u"deleted switch not on its own"_q);
	}
	deleted.set(true);
	Check(
		problems.isEmpty(),
		"archive keeps other people's messages, a switch for each part",
		problems.join(u", "_q).toStdString().c_str());
}

// Keep messages: from users, from bots, in groups, in channels, all on by
// default. A bot's message goes by "From bots" in any chat; other messages
// by the chat; a group may have bots' messages to keep while "In groups" is
// off. Turning one off keeps what was saved.
[[nodiscard]] QString ReadSource(const char *path);

void TestKeepFrom() {
	using namespace MZGram;
	auto problems = QStringList();
	struct Case {
		bool bot;
		ChatKind chat;
		ArchiveSource source;
	};
	for (const auto &c : {
			Case{ false, ChatKind::Private, ArchiveSource::User },
			Case{ true, ChatKind::Private, ArchiveSource::Bot },
			Case{ true, ChatKind::Group, ArchiveSource::Bot },
			Case{ true, ChatKind::Channel, ArchiveSource::Bot },
			Case{ false, ChatKind::Group, ArchiveSource::Group },
			Case{ false, ChatKind::Channel, ArchiveSource::Channel } }) {
		if (SourceOf(c.bot, c.chat) != c.source) {
			problems.push_back(u"source of bot %1 in chat %2"_q.arg(c.bot).arg(int(c.chat)));
		}
	}
	const auto options = std::array<const char*, 4>{
		kOptionSaveFromUsers,
		kOptionSaveForBots,
		kOptionSaveInGroups,
		kOptionSaveInChannels,
	};
	const auto sources = std::array<ArchiveSource, 4>{
		ArchiveSource::User,
		ArchiveSource::Bot,
		ArchiveSource::Group,
		ArchiveSource::Channel,
	};
	for (auto i = 0; i != 4; ++i) {
		auto &option = base::options::lookup<bool>(options[i]);
		if (!option.value() || !SavesFrom(sources[i])) {
			problems.push_back(QString::fromLatin1(options[i]) + u" off by default"_q);
		}
		option.set(false);
		for (auto j = 0; j != 4; ++j) {
			if (SavesFrom(sources[j]) != (i != j)) {
				problems.push_back(QString::fromLatin1(options[i]) + u" decides for another"_q);
			}
		}
		if (KeepsDeleted(false, false, sources[i]) || KeepsEdit(false, false, sources[i])) {
			problems.push_back(QString::fromLatin1(options[i]) + u": kept while off"_q);
		}
		option.set(true);
	}
	auto &groups = base::options::lookup<bool>(kOptionSaveInGroups);
	auto &bots = base::options::lookup<bool>(kOptionSaveForBots);
	groups.set(false);
	if (!MaySaveChat(false, ChatKind::Group)) {
		problems.push_back(u"a group's bots are not kept with In groups off"_q);
	}
	bots.set(false);
	if (MaySaveChat(false, ChatKind::Group)) {
		problems.push_back(u"a group kept with both off"_q);
	}
	groups.set(true);
	if (MaySaveChat(true, ChatKind::Private) || !MaySaveChat(false, ChatKind::Private)) {
		problems.push_back(u"a private chat with a bot"_q);
	}
	bots.set(true);
	// The author decides; the chats of a channel post, a channel writing in
	// a group and an anonymous admin are what is asked
	const auto archive = ReadSource("mzgram/mzgram_archive.cpp");
	for (const auto needed : {
			"const auto user = item->from()->asUser();",
			"SourceOf(user && user->isBot(), ChatKindOf(item->history()->peer))",
			"MaySaveChat(user && user->isBot(), ChatKindOf(peer))",
			"peer->isBroadcast()",
			"(peer->isChat() || peer->isMegagroup())",
			"SourceOfItem(item))) {" }) {
		if (!archive.contains(QString::fromLatin1(needed))) {
			problems.push_back(u"archive: no "_q + QString::fromLatin1(needed));
		}
	}
	// Turning a switch off deletes nothing: the switches are plain toggles
	const auto settings = ReadSource("mzgram/mzgram_settings.cpp");
	const auto from = settings.indexOf(u"Text(\"keep_from_title\")"_q);
	const auto till = settings.indexOf(u"Text(\"keep_from_info\")"_q);
	if (from < 0 || till < from) {
		problems.push_back(u"no Keep messages in the Archive topic"_q);
	} else {
		const auto part = settings.mid(from, till - from);
		for (const auto needed : { "kOptionSaveFromUsers", "kOptionSaveForBots", "kOptionSaveInGroups", "kOptionSaveInChannels", "\"keep_from_users\"", "\"keep_from_bots\"", "\"keep_from_groups\"", "\"keep_from_channels\"" }) {
			if (!part.contains(QString::fromLatin1(needed))) {
				problems.push_back(u"Keep messages: no "_q + QString::fromLatin1(needed));
			}
		}
		for (const auto never : { "wipe", "remove", "delete", "forget" }) {
			if (part.contains(QString::fromLatin1(never), Qt::CaseInsensitive)) {
				problems.push_back(u"Keep messages: "_q + QString::fromLatin1(never));
			}
		}
	}
	Check(problems.isEmpty(), "keep messages from users, bots, groups, channels: the author, then the chat", problems.join(u", "_q).toStdString().c_str());
}

// No list of chats any more: nothing in the sources picks chats, and the
// archive asks the rules above.
void TestArchiveIsForEveryChat() {
	const auto read = [](const char *path) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
		return file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll())
			: QString();
	};
	auto problems = QStringList();
	const auto gone = {
		u"IsTracked("_q,
		u"SetTracked("_q,
		u"trackedPeers("_q,
		u"addMZGramKeepMessages"_q,
		u"\"tracked_chats\""_q,
	};
	for (const auto path : {
			"mzgram/mzgram_archive.cpp",
			"mzgram/mzgram_anti_recall.cpp",
			"mzgram/mzgram_settings.cpp",
			"mzgram/mzgram_lang_table.cpp",
			"window/window_peer_menu.cpp",
			"history/history_item.cpp",
		}) {
		const auto text = read(path);
		if (text.isEmpty()) {
			problems.push_back(QString::fromUtf8(path) + u": not read"_q);
		}
		for (const auto &word : gone) {
			if (text.contains(word)) {
				problems.push_back(QString::fromUtf8(path) + u": "_q + word);
			}
		}
	}
	const auto antiRecall = read("mzgram/mzgram_anti_recall.cpp");
	if (!antiRecall.contains(
			u"KeepsDeleted(item->isService(), item->out(), SourceOfItem(item))"_q)
		|| !antiRecall.contains(
			u"KeepsEdit(item->isService(), item->out(), SourceOfItem(item))"_q)) {
		problems.push_back(u"anti-recall does not ask the rules"_q);
	}
	const auto archive = read("mzgram/mzgram_archive.cpp");
	if (!archive.contains(u"message.c_message().is_out(),"_q)
		|| !archive.contains(u"KeepsDeleted("_q)
		|| !archive.contains(u"Serialize(WithoutSwitchedOffParts(message))"_q)
		|| !archive.contains(u"if (!SaveArchiveMedia()) {"_q)) {
		problems.push_back(u"capture does not ask the rules"_q);
	}
	const auto settings = read("mzgram/mzgram_settings.cpp");
	for (const auto option : {
			u"kOptionSaveDeletedMessages"_q,
			u"kOptionSaveEditHistory"_q,
			u"kOptionSaveArchiveMedia"_q,
			u"kOptionSaveFormatting"_q,
			u"kOptionSaveReactions"_q,
			u"kOptionSaveForBots"_q,
			u"kOptionSaveFromUsers"_q,
			u"kOptionSaveInGroups"_q,
			u"kOptionSaveInChannels"_q,
			u"kOptionSemiTransparentDeleted"_q,
			u"kOptionDeletedMark"_q,
			u"kOptionEditedMark"_q,
		}) {
		if (!settings.contains(option)) {
			problems.push_back(u"no switch in settings: "_q + option);
		}
	}
	const auto store = read("mzgram/mzgram_message_store.cpp");
	if (!store.contains(u"/MZGram/Saved Attachments/"_q)
		|| !store.contains(u".nomedia"_q)) {
		problems.push_back(u"no Saved Attachments folder"_q);
	}
	if (!read("history/view/history_view_bottom_info.cpp").contains(
			u"MZGram::DeletedMark()"_q)) {
		problems.push_back(u"deleted mark not drawn from the setting"_q);
	}
	Check(
		problems.isEmpty(),
		"archive works in every chat, with no chat list",
		problems.join(u", "_q).toStdString().c_str());
}


// Saved media has no size limit and no total quota, and nothing deletes
// saved files on its own: no limit in the capture, no quota or eviction
// in the store, no setting or text for either.
void TestArchiveMediaHasNoQuota() {
	const auto read = [](const char *path) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
		return file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll())
			: QString();
	};
	auto problems = QStringList();
	const auto gone = {
		u"mediaSizeLimit"_q,
		u"MediaSizeLimit"_q,
		u"totalMediaCap"_q,
		u"TotalMediaCap"_q,
		u"enforceMediaCap"_q,
		u"\"media_size_limit\""_q,
		u"\"total_media_cap\""_q,
		u"document->size >"_q,
	};
	for (const auto path : {
			"mzgram/mzgram_archive.cpp",
			"mzgram/mzgram_message_store.cpp",
			"mzgram/mzgram_message_store.h",
			"mzgram/mzgram_settings.cpp",
			"mzgram/mzgram_lang_table.cpp",
		}) {
		const auto text = read(path);
		if (text.isEmpty()) {
			problems.push_back(QString::fromUtf8(path) + u": not read"_q);
		}
		for (const auto &word : gone) {
			if (text.contains(word)) {
				problems.push_back(QString::fromUtf8(path) + u": "_q + word);
			}
		}
	}
	const auto store = read("mzgram/mzgram_message_store.cpp");
	if (!store.contains(
			u"WHERE key IN ('media_size_limit', 'total_media_cap')"_q)) {
		problems.push_back(u"old limits are not dropped"_q);
	}
	Check(
		problems.isEmpty(),
		"archive media has no total quota, the old limits are dropped",
		problems.join(u", "_q).toStdString().c_str());
}


// Settings > MZGram > Archive > "Clear Telegram local database": clears
// Telegram's cache and restarts, never the MZGram archive.
void TestEraseLocalDatabase() {
	auto file = QFile(
		QString::fromUtf8(MZGRAM_SOURCE_DIR) + u"/mzgram/mzgram_settings.cpp"_q);
	const auto text = file.open(QIODevice::ReadOnly)
		? QString::fromUtf8(file.readAll()).replace(u"\r\n"_q, u"\n"_q)
		: QString();
	const auto start = text.indexOf(u"u\"mzgram/erase-local-database\"_q"_q);
	const auto end = text.indexOf(u"});"_q, start);
	const auto body = (start < 0) ? QString() : text.mid(start, end - start);
	auto problems = QStringList();
	if (body.isEmpty()) {
		problems.push_back(u"no button"_q);
	}
	for (const auto &needed : {
			u"data().cache().clear()"_q,
			u"data().cacheBigFile().clear()"_q,
			u"Core::Restart()"_q,
			u"erase_local_database_confirm"_q,
		}) {
		if (!body.contains(needed)) {
			problems.push_back(u"missing "_q + needed);
		}
	}
	if (body.contains(u"wipeAll"_q)) {
		problems.push_back(u"clears the archive"_q);
	}
	Check(
		problems.isEmpty(),
		"clearing Telegram's local database keeps the archive",
		problems.join(u", "_q).toStdString().c_str());
}


// Hiding the own online status is left to Telegram's own privacy settings:
// no such switch, and no Privacy topic left for it.
void TestNoPrivacyDuplicates() {
	auto problems = QStringList();
	for (const auto path : {
			"mzgram/mzgram_options.cpp",
			"mzgram/mzgram_options.h",
			"mzgram/mzgram_settings.cpp",
			"mzgram/mzgram_lang_table.cpp",
		}) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
		const auto text = file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll())
			: QString();
		if (text.isEmpty()) {
			problems.push_back(QString::fromUtf8(path) + u": not read"_q);
		}
		for (const auto &word : {
				u"SpyHideOnlineStatus"_q,
				u"\"hide_own_online"_q,
				u"BuildPrivacy"_q,
			}) {
			if (text.contains(word)) {
				problems.push_back(QString::fromUtf8(path) + u": "_q + word);
			}
		}
	}
	Check(
		problems.isEmpty(),
		"no switches that copy Telegram's privacy settings",
		problems.join(u", "_q).toStdString().c_str());
}


// A hidden last seen shows the time this device last saw the person online
// only while it fits what the server says; a message's read time is the
// earliest read event covering it.
void TestPresenceRules() {
	using namespace MZGram;
	const auto now = TimeId(1'800'000'000);
	const auto day = TimeId(24 * 60 * 60);
	auto problems = QStringList();
	if (!ApproximateFits(HiddenLastSeen::Recently, now - 3600, now)) {
		problems.push_back(u"an hour ago does not fit recently"_q);
	}
	if (ApproximateFits(HiddenLastSeen::Recently, now - 4 * day, now)) {
		problems.push_back(u"four days ago fits recently"_q);
	}
	if (!ApproximateFits(HiddenLastSeen::WithinWeek, now - 6 * day, now)
		|| !ApproximateFits(HiddenLastSeen::WithinMonth, now - 20 * day, now)) {
		problems.push_back(u"week or month bounds"_q);
	}
	if (ApproximateFits(HiddenLastSeen::None, now - 60, now)
		|| ApproximateFits(HiddenLastSeen::Recently, 0, now)) {
		problems.push_back(u"shown with nothing hidden or nothing seen"_q);
	}
	const auto reads = std::vector<OutboxRead>{
		{ .maxId = 100, .readAt = now - 300 },
		{ .maxId = 200, .readAt = now - 100 },
	};
	if (FirstReadAt(reads, 90) != now - 300
		|| FirstReadAt(reads, 150) != now - 100
		|| FirstReadAt(reads, 250) != 0) {
		problems.push_back(u"read time of a message"_q);
	}
	Check(
		problems.isEmpty(),
		"approximate last seen and read times follow the rules",
		problems.join(u", "_q).toStdString().c_str());
}

// Where the signs and read events come from, and where they are shown.
void TestPresenceIsWired() {
	const auto read = [](const char *path) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
		return file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll())
			: QString();
	};
	const auto wired = std::vector<std::pair<const char*, QString>>{
		{ "data/data_user.cpp", u"MZGram::RecordSeen(this, when);"_q },
		{ "data/data_peer_values.cpp", u"MZGram::ApproximateOnlineText(user, now)"_q },
		{ "api/api_updates.cpp", u"MZGram::RecordOutboxRead(history, d.vmax_id().v);"_q },
		{ "api/api_updates.cpp", u"MZGram::RecordSeen(user, base::unixtime::now());"_q },
		{ "mzgram/mzgram_context_actions.cpp", u"MTPmessages_GetOutboxReadDate("_q },
		{ "mzgram/mzgram_context_actions.cpp", u"MZGram::KeptReadTime(item)"_q },
	};
	auto missing = QStringList();
	for (const auto &[path, text] : wired) {
		if (!read(path).contains(text)) {
			missing.push_back(QString::fromUtf8(path) + u": "_q + text);
		}
	}
	if (read("api/api_updates.cpp").count(u"MZGram::RecordOutboxRead("_q) < 2) {
		missing.push_back(u"channel read events"_q);
	}
	Check(
		missing.isEmpty(),
		"read times and last seen signs are recorded and shown",
		missing.join(u", "_q).toStdString().c_str());
}


// Settings > MZGram lists the topics; each opens its own page with that
// topic's switches. No switch is on the list page itself, and each topic
// page builder is in the topic table.
void TestSettingsAreTopicPages() {
	auto file = QFile(
		QString::fromUtf8(MZGRAM_SOURCE_DIR) + u"/mzgram/mzgram_settings.cpp"_q);
	// A Windows checkout has CRLF line ends.
	const auto text = file.open(QIODevice::ReadOnly)
		? QString::fromUtf8(file.readAll()).replace(u"\r\n"_q, u"\n"_q)
		: QString();
	auto problems = QStringList();
	const auto topics = {
		u"Archive"_q,
		u"GhostMode"_q,
		u"MessageMenu"_q,
		u"MediaCalls"_q,
		u"Interface"_q,
		u"AdsFilters"_q,
		u"Ai"_q,
		u"Other"_q,
	};
	auto toggles = 0;
	for (const auto &topic : topics) {
		const auto name = u"void Build"_q + topic + u"(SectionBuilder &builder) {"_q;
		const auto start = text.indexOf(name);
		if (start < 0) {
			problems.push_back(topic + u": no page"_q);
			continue;
		}
		const auto end = text.indexOf(u"\n}\n"_q, start);
		const auto body = text.mid(start, end - start);
		const auto count = int(body.count(u"AddOptionToggle("_q))
			+ int(body.count(u"AddNamedOptionToggle("_q))
			+ int(body.count(u"addButton({"_q));
		if (!count) {
			problems.push_back(topic + u": empty page"_q);
		}
		toggles += count;
		if (!text.contains(u", Build"_q + topic + u" },"_q)) {
			problems.push_back(topic + u": not in the topic table"_q);
		}
	}
	const auto mainStart = text.indexOf(
		u"void BuildMZGramSection(SectionBuilder &builder) {"_q);
	const auto mainBody = text.mid(
		mainStart,
		text.indexOf(u"\n}\n"_q, mainStart) - mainStart);
	if (mainStart < 0
		|| mainBody.contains(u"AddOptionToggle("_q)
		|| !mainBody.contains(u"addSectionButton("_q)) {
		problems.push_back(u"list page"_q);
	}
	// Only the topics: no note under them saying so
	if (mainBody.contains(u"addDividerText("_q) || text.contains(u"settings_topics_info"_q)) {
		problems.push_back(u"a note under the topics"_q);
	}
	// In Android's order
	auto order = QStringList();
	for (const auto &title : {
			"section_archive", "section_ghost_mode", "section_message_menu",
			"section_media_calls", "section_interface", "section_ads_filters",
			"section_ai", "section_other" }) {
		order.push_back(QString::number(text.indexOf(u"{ \""_q + QString::fromLatin1(title) + u"\","_q)));
	}
	for (auto i = 1; i < order.size(); ++i) {
		if (order[i].toInt() <= order[i - 1].toInt()) {
			problems.push_back(u"topic order"_q);
			break;
		}
	}
	std::printf("settings topic pages: %d switches and buttons\n", toggles);
	Check(
		problems.isEmpty() && toggles == 63,
		"settings are a list of topic pages, every switch on one",
		problems.join(u", "_q).toStdString().c_str());
}

// The MZGram update check (mzgram_update_rules.h).
QByteArray ReleaseJson(
		const char *tag,
		bool draft = false,
		bool prerelease = false,
		const char *url = nullptr) {
	const auto page = url
		? QByteArray(url)
		: ("https://github.com/dmytrokurochkin/MZGram-Desktop/releases/tag/"
			+ QByteArray(tag));
	return "{\"tag_name\":\"" + QByteArray(tag)
		+ "\",\"draft\":" + (draft ? "true" : "false")
		+ ",\"prerelease\":" + (prerelease ? "true" : "false")
		+ ",\"html_url\":\"" + page + "\"}";
}

void TestUpdateVersions() {
	using namespace MZGram::Update;
	Check(StableCode(u"v1.0.0"_q) == 1000099, "update: v1.0.0 code", "");
	Check(StableCode(u"v1.2.3"_q) == 1020399, "update: v1.2.3 code", "");
	Check(
		StableCode(u"v1.10.0"_q) > StableCode(u"v1.9.99"_q),
		"update: 1.10.0 is newer than 1.9.99",
		"");
	Check(StableCode(u"v1.1.0-beta.1"_q) == -1, "update: a beta is not offered", "");
	for (const auto tag : { "1.0.0", "v1.0", "v1.100.0", "v01.0.0", "", "v7.2.8x" }) {
		Check(StableCode(QString::fromLatin1(tag)) == -1, "update: not a release tag", tag);
	}
}

void TestUpdateParse() {
	using namespace MZGram::Update;
	const auto stable = ParseLatest(ReleaseJson("v1.0.1"));
	Check(stable && stable->tag == u"v1.0.1"_q, "update: stable release parsed", "");
	Check(
		stable && stable->url == u"https://github.com/dmytrokurochkin/MZGram-Desktop/releases/tag/v1.0.1"_q,
		"update: release page link",
		"");
	Check(!ParseLatest(ReleaseJson("v2.0.0", true)), "update: a draft is ignored", "");
	Check(!ParseLatest(ReleaseJson("v2.0.0", false, true)), "update: a prerelease is ignored", "");
	Check(!ParseLatest(ReleaseJson("v2.0.0-beta.1")), "update: a beta tag is ignored", "");
	Check(!ParseLatest("not json"), "update: a broken answer is ignored", "");
	const auto other = ParseLatest(ReleaseJson("v2.0.0", false, false, "https://example.com/x"));
	Check(
		other && other->url.startsWith(u"https://github.com/dmytrokurochkin/MZGram-Desktop/releases/"_q),
		"update: only the MZGram releases page is opened",
		"");
}

void TestUpdateOffer() {
	using namespace MZGram::Update;
	const auto installed = StableCode(u"v1.0.0"_q);
	auto state = State();
	Apply(state, 200, ReleaseJson("v1.0.1"), u"\"e1\""_q);
	Check(state.etag == u"\"e1\""_q, "update: the ETag is kept", "");
	const auto offered = Offer(state, installed, true, false);
	Check(offered && offered->version() == u"1.0.1"_q, "update: a newer release is offered", "");
	Check(!Offer(state, installed, false, false), "update: nothing with the switch off", "");
	Check(!Offer(state, 0, true, false), "update: nothing in a build without a version", "");
	Check(!Offer(state, StableCode(u"v1.0.1"_q), true, false), "update: not the installed version", "");
	Check(!Offer(state, StableCode(u"v1.1.0"_q), true, false), "update: not an older version", "");

	state.dismissedTag = u"v1.0.1"_q;
	Check(!Offer(state, installed, true, false), "update: a closed version stays closed", "");
	Check(Offer(state, installed, true, true).has_value(), "update: the user's own check shows it", "");
	Apply(state, 200, ReleaseJson("v1.0.2"), u"\"e2\""_q);
	Check(Offer(state, installed, true, false).has_value(), "update: a newer one after closing is offered", "");

	Apply(state, 304, QByteArray(), u"\"e2\""_q);
	Check(state.latestTag == u"v1.0.2"_q, "update: 304 keeps the saved release", "");
	Apply(state, 500, QByteArray(), QString());
	Check(state.latestTag == u"v1.0.2"_q, "update: an error keeps the saved release", "");
	Apply(state, 200, ReleaseJson("v1.0.3", false, true), u"\"e3\""_q);
	Check(!Offer(state, installed, true, false), "update: a prerelease answer offers nothing", "");
	Apply(state, 404, QByteArray(), QString());
	Check(state.latestTag.isEmpty() && state.etag.isEmpty(), "update: no release yet clears it", "");
	Check(!Offer(state, installed, true, false), "update: nothing without a release", "");
}

// Pinned chats in MZGram only (mzgram_local_pins_rules.h).
void TestLocalPinsRule() {
	using namespace MZGram::LocalPins;
	Check(!PinsLocally(4, 0, 5), "local pins: below the server limit the server pins", "");
	Check(PinsLocally(5, 0, 5), "local pins: at the server limit MZGram pins", "");
	Check(PinsLocally(5, 4, 5), "local pins: up to ten in all", "");
	Check(!PinsLocally(5, 5, 5), "local pins: not past ten in all", "");
	Check(!PinsLocally(10, 0, 10), "local pins: not past ten with a higher limit", "");
}

void TestLocalPinsSortPosition() {
	using namespace MZGram::LocalPins;
	// Dialogs::PinnedDialogPos(index) = 0xFFFFFFFF000000FF - index, server
	// lists hold at most 100 pins; a date key is (date << 32) | counter.
	const auto lowestServerPin = 0xFFFFFFFF000000FFULL - 100;
	const auto newestDate = (quint64(0x7FFFFFFF) << 32) | 0x7FFFFFFFULL;
	const auto unreadOnTop = (quint64(2000000000) << 32 | 0xFFFFFFULL) | 0x8000000000000000ULL;
	Check(SortPosition(0) < lowestServerPin, "local pins: after every server pin", "");
	Check(SortPosition(kMaxTotal) > newestDate, "local pins: before every chat by date", "");
	Check(SortPosition(kMaxTotal) > unreadOnTop, "local pins: before unread on top", "");
	Check(SortPosition(0) > SortPosition(1), "local pins: in pin order", "");
}

void TestLocalPinsStorage() {
	using namespace MZGram::LocalPins;
	auto stored = Stored();
	stored[u"123_0"_q] = { 9000000001ULL, 0x0001000000000002ULL };
	stored[u"123_1"_q] = { 77ULL };
	stored[u"456_0"_q] = {};
	const auto parsed = Parse(Serialize(stored));
	Check(parsed.size() == 2, "local pins: empty lists are not stored", "");
	Check(
		parsed.count(u"123_0"_q)
			&& parsed.at(u"123_0"_q) == std::vector<quint64>{ 9000000001ULL, 0x0001000000000002ULL },
		"local pins: ids and their order kept (64-bit peer ids)",
		"");
	Check(parsed.count(u"123_1"_q) && parsed.at(u"123_1"_q).size() == 1, "local pins: the archive kept apart", "");
	Check(Parse("not json").empty(), "local pins: a broken file reads as none", "");
}

// The chat list sorts, pins and paints the local pins, with no request.
void TestLocalPinsAreWired() {
	const auto read = [](const QString &path) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
		return file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll()).replace(u"\r\n"_q, u"\n"_q)
			: QString();
	};
	auto problems = QStringList();
	if (!read(u"dialogs/dialogs_entry.cpp"_q).contains(u"MZGram::LocalPins::SortPosition(local)"_q)) {
		problems.push_back(u"not sorted"_q);
	}
	const auto menu = read(u"window/window_peer_menu.cpp"_q);
	const auto toggle = menu.indexOf(u"MZGram::LocalPins::WouldPinLocally(history)"_q);
	const auto request = menu.indexOf(u"MTPmessages_ToggleDialogPin("_q);
	if (toggle < 0 || request < 0 || toggle > request || !menu.contains(u"MZGram::LocalPins::Pin(history);"_q)) {
		problems.push_back(u"not pinned before the server request"_q);
	}
	if (!menu.contains(u"\"pin_locally\""_q) || !menu.contains(u"\"unpin_locally\""_q)) {
		problems.push_back(u"no menu labels"_q);
	}
	if (!read(u"dialogs/ui/dialogs_layout.cpp"_q).contains(u"PaintingLocalPin"_q)) {
		problems.push_back(u"no mark in the chat list"_q);
	}
	Check(
		problems.isEmpty(),
		"local pins: sorted, pinned without a request, marked",
		problems.join(u", "_q).toStdString().c_str());
}

// MZGram's own name (mzgram_branding_rules.h).
void TestBrandingRules() {
	using namespace MZGram::Branding;
	Check(VersionText(1000099) == u"1.0.0"_q, "branding: a stable version", VersionText(1000099).toStdString().c_str());
	Check(VersionText(1010002) == u"1.1.0 beta 2"_q, "branding: a beta version", VersionText(1010002).toStdString().c_str());
	Check(VersionText(0).isEmpty(), "branding: no version in a local build", "");
	Check(Rename(u"Quit Telegram"_q) == u"Quit MZGram"_q, "branding: the app's name", "");
	Check(Rename(u"Please don't quit Telegram Desktop"_q) == u"Please don't quit MZGram Desktop"_q, "branding: the desktop app's name", "");
	Check(Rename(QString::fromUtf8("Вийти з Telegram")) == QString::fromUtf8("Вийти з MZGram"), "branding: the name in a cloud pack", "");
	Check(Rename(u"install it from https://desktop.telegram.org"_q).contains(u"desktop.telegram.org"_q), "branding: links stay", "");
	auto missing = QStringList();
	for (const auto &replaced : ReplacedKeys()) {
		if (MZGram::Translate(replaced.phrase, false) == QString::fromUtf8(replaced.phrase)) {
			missing.push_back(QString::fromUtf8(replaced.phrase));
		}
	}
	Check(missing.isEmpty() && RenamedKeys().size() > 10, "branding: replaced texts are in the string table", missing.join(u", "_q).toStdString().c_str());
}

// About and the first screen call MZGram unofficial and never official.
void TestBrandingPhrases() {
	const auto officialEnglish = QRegularExpression(u"\\bofficial\\b"_q, QRegularExpression::CaseInsensitiveOption);
	const auto officialUkrainian = QRegularExpression(QString::fromUtf8("(?<![а-яіїєґА-ЯІЇЄҐ])[оО]фіційн"));
	auto problems = QStringList();
	for (const auto key : { "brand_about_text", "brand_intro_about" }) {
		for (const auto ukrainian : { false, true }) {
			const auto text = MZGram::Translate(key, ukrainian);
			if (text.contains(officialEnglish) || text.contains(officialUkrainian)) {
				problems.push_back(QString::fromUtf8(key) + (ukrainian ? u" uk"_q : u" en"_q) + u": official"_q);
			}
		}
	}
	if (!MZGram::Translate("brand_about_text", false).contains(u"Unofficial"_q)
		|| !MZGram::Translate("brand_about_text", true).contains(QString::fromUtf8("Неофіційний"))
		|| !MZGram::Translate("brand_about_text", false).contains(u"Telegram Desktop {version}"_q)
		|| !MZGram::Translate("brand_about_text", true).contains(u"Telegram Desktop {version}"_q)) {
		problems.push_back(u"About does not say unofficial, based on Telegram Desktop"_q);
	}
	if (!MZGram::Translate("brand_intro_about", false).contains(u"MZGram"_q)
		|| !MZGram::Translate("brand_intro_about", true).contains(u"MZGram"_q)) {
		problems.push_back(u"the first screen does not name MZGram"_q);
	}
	Check(problems.isEmpty(), "branding: About is unofficial, in English and Ukrainian", problems.join(u", "_q).toStdString().c_str());
}

// The name in the windows, About, menus, notifications and the exe.
void TestBrandingIsWired() {
	const auto read = [](const QString &path) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
		return file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll()).replace(u"\r\n"_q, u"\n"_q)
			: QString();
	};
	auto problems = QStringList();
	if (!read(u"lang/lang_instance.h"_q).contains(u"return MZGramBrandedValue(*this, key, _values[key]);"_q)) {
		problems.push_back(u"lang texts not renamed"_q);
	}
	const auto about = read(u"boxes/about_box.cpp"_q);
	if (!about.contains(u"MZGram::Tr(\"brand_about_text\")"_q)
		|| !about.contains(u"MZGram::Branding::kRepositoryUrl"_q)
		|| !about.contains(u"MZGram::Branding::kLicenseUrl"_q)
		|| !about.contains(u"MZGram::Branding::CurrentVersionText()"_q)
		|| about.contains(u"core.telegram.org/api"_q)
		|| about.contains(u"\"https://github.com/telegramdesktop/tdesktop\""_q)) {
		problems.push_back(u"About"_q);
	}
	for (const auto &path : { u"window/main_window.cpp"_q, u"window/window_saved_windows.cpp"_q, u"window/window_restore_shell.cpp"_q }) {
		if (read(path).contains(u"u\"Telegram\"_q"_q)) {
			problems.push_back(path + u": Telegram title"_q);
		}
	}
	for (const auto &path : { u"window/notifications_manager_default.cpp"_q, u"settings/sections/settings_notifications.cpp"_q, u"intro/intro_start.cpp"_q, u"window/window_main_menu.cpp"_q }) {
		if (read(path).contains(u"u\"Telegram Desktop\"_q"_q)) {
			problems.push_back(path + u": Telegram Desktop"_q);
		}
	}
	const auto appId = read(u"platform/win/windows_app_user_model_id.cpp"_q);
	if (!appId.contains(u"L\"MZGram.MZGramDesktop\""_q) || appId.contains(u"L\"Telegram.TelegramDesktop\""_q)) {
		problems.push_back(u"Windows app id"_q);
	}
	const auto rc = read(u"../Resources/winrc/Telegram.rc"_q);
	if (!rc.contains(u"VALUE \"FileDescription\", \"MZGram Desktop\""_q)
		|| !rc.contains(u"VALUE \"ProductName\", \"MZGram Desktop\""_q)
		|| !rc.contains(u"VALUE \"CompanyName\", \"MZGram\""_q)) {
		problems.push_back(u"exe properties"_q);
	}
	if (!read(u"core/version.h"_q).contains(u"AppName = \"MZGram Desktop\"_cs"_q)) {
		problems.push_back(u"AppName"_q);
	}
	Check(problems.isEmpty(), "branding: MZGram in the windows, About, menus, notifications and the exe", problems.join(u", "_q).toStdString().c_str());
}

// Linux ARM64 (aarch64) next to x64: built natively by CI and the release,
// with the same recipe, published and named in the notes.
void TestLinuxArm64IsBuilt() {
	const auto read = [](const QString &path) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
		return file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll()).replace(u"\r\n"_q, u"\n"_q)
			: QString();
	};
	auto problems = QStringList();
	const auto arm = u"matrix.arch == 'arm64' && 'ubuntu-24.04-arm'"_q;
	const auto push = read(u"../../.github/workflows/mzgram-linux.yml"_q);
	if (!push.contains(arm) || !push.contains(u"arch: [x64, arm64]"_q)) {
		problems.push_back(u"no arm64 in Linux CI"_q);
	}
	const auto release = read(u"../../.github/workflows/mzgram-desktop-release.yml"_q);
	if (!release.contains(arm)
		|| !release.contains(u"linux-${{ matrix.arch }}.tar.xz"_q)
		|| !release.contains(u"linux-arm64}'"_q)
		|| !release.contains(u"MZGram-Desktop-$VERSION-linux-arm64.tar.xz"_q)) {
		problems.push_back(u"no arm64 in the release"_q);
	}
	const auto docker = read(u"../build/docker/centos_env/Dockerfile"_q);
	if (docker.isEmpty() || docker.contains(u"x86_64-unknown-linux-gnu"_q)) {
		problems.push_back(u"the image recipe is x86_64 only"_q);
	}
	Check(problems.isEmpty(), "Linux arm64 is built and released", problems.join(u", "_q).toStdString().c_str());
}

// FEATURES.md, the list of what MZGram adds, is kept in both repositories
// with every feature change: it is there, has both platforms and the
// comparison, names no other clients and no commit hashes, and the README
// links to it.
void TestFeaturesFile() {
	const auto read = [](const QString &path) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
		return file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll()).replace(u"\r\n"_q, u"\n"_q)
			: QString();
	};
	const auto features = read(u"../../FEATURES.md"_q);
	auto problems = QStringList();
	if (features.isEmpty()) {
		problems.push_back(u"FEATURES.md is missing"_q);
	}
	for (const auto &heading : { u"\n## Android\n"_q, u"\n## Desktop\n"_q, u"\n## Android and Desktop compared\n"_q }) {
		if (!features.contains(heading)) {
			problems.push_back(heading.trimmed());
		}
	}
	// Kept reversed, as in the release notes script
	for (const auto &reversed : { u"uya"_q, u"oken"_q, u"yrucrem"_q }) {
		auto name = reversed;
		std::reverse(name.begin(), name.end());
		if (features.contains(name, Qt::CaseInsensitive)) {
			problems.push_back(u"names another client"_q);
		}
	}
	if (features.contains(QRegularExpression(u"\\b[0-9a-f]{9,40}\\b"_q))) {
		problems.push_back(u"a commit hash"_q);
	}
	if (!features.contains(u"MZGram interface is available in 12 languages"_q)) {
		problems.push_back(u"the languages are not named"_q);
	}
	if (!read(u"../../README.md"_q).contains(u"(FEATURES.md)"_q)) {
		problems.push_back(u"not linked from the README"_q);
	}
	Check(problems.isEmpty(), "FEATURES.md has Android, Desktop and the comparison", problems.join(u", "_q).toStdString().c_str());
}

// Self-update: the archive for this system and architecture, only from
// this repository's releases on GitHub over https.
void TestSelfUpdateArchiveChoice() {
	using namespace MZGram::Update;
	const auto asset = [](const QString &name) {
		return Asset{ .name = name, .url = QString::fromLatin1(kDownloadPrefix) + u"v1.2.0/"_q + name };
	};
	const auto assets = std::vector<Asset>{
		asset(u"MZGram-Desktop-1.2.0-windows-x64.zip"_q),
		asset(u"MZGram-Desktop-1.2.0-windows-arm64.zip"_q),
		asset(u"MZGram-Desktop-1.2.0-linux-x64.tar.xz"_q),
		asset(u"MZGram-Desktop-1.2.0-linux-arm64.tar.xz"_q),
		asset(u"MZGram-Desktop-1.2.0-source.tar.xz"_q),
		asset(u"SHA256SUMS"_q),
	};
	const auto name = [&](System system, Arch arch) {
		const auto chosen = ChooseArchive(assets, u"1.2.0"_q, system, arch);
		return chosen ? chosen->name : QString();
	};
	auto problems = QStringList();
	if (name(System::Windows, Arch::X64) != u"MZGram-Desktop-1.2.0-windows-x64.zip"_q
		|| name(System::Windows, Arch::Arm64) != u"MZGram-Desktop-1.2.0-windows-arm64.zip"_q
		|| name(System::Linux, Arch::X64) != u"MZGram-Desktop-1.2.0-linux-x64.tar.xz"_q
		|| name(System::Linux, Arch::Arm64) != u"MZGram-Desktop-1.2.0-linux-arm64.tar.xz"_q) {
		problems.push_back(u"wrong archive"_q);
	}
	if (!name(System::Other, Arch::X64).isEmpty()
		|| !name(System::Windows, Arch::Other).isEmpty()
		|| ChooseArchive(assets, u"1.3.0"_q, System::Windows, Arch::X64)) {
		problems.push_back(u"an archive for another build"_q);
	}
	if (!FindAsset(assets, u"SHA256SUMS"_q)) {
		problems.push_back(u"no SHA256SUMS"_q);
	}
	const auto json = QByteArray(R"({"tag_name":"v1.2.0","assets":[{"name":"SHA256SUMS","browser_download_url":"https://github.com/dmytrokurochkin/MZGram-Desktop/releases/download/v1.2.0/SHA256SUMS","size":200,"digest":"sha256:ab"}]})");
	const auto parsed = ParseAssets(json);
	if (parsed.size() != 1 || parsed[0].size != 200 || parsed[0].digest != u"sha256:ab"_q) {
		problems.push_back(u"assets not parsed"_q);
	}
	Check(problems.isEmpty(), "self-update: the archive for each system and architecture", problems.join(u", "_q).toStdString().c_str());
}

void TestSelfUpdateOnlyThisRepository() {
	using namespace MZGram::Update;
	auto problems = QStringList();
	for (const auto &ok : {
		u"https://github.com/dmytrokurochkin/MZGram-Desktop/releases/download/v1.2.0/a.zip"_q,
		u"https://objects.githubusercontent.com/github-production-release-asset/1"_q,
		u"https://release-assets.githubusercontent.com/github-production-release-asset/1"_q,
		u"https://api.github.com/repos/dmytrokurochkin/MZGram-Desktop/releases/tags/v1.2.0"_q,
	}) {
		if (!AllowedUrl(ok)) {
			problems.push_back(u"refused "_q + ok);
		}
	}
	for (const auto &bad : {
		u"http://github.com/dmytrokurochkin/MZGram-Desktop/releases/download/v1.2.0/a.zip"_q,
		u"https://example.com/a.zip"_q,
		u"https://github.com.example.com/a.zip"_q,
		u"https://user@github.com/a.zip"_q,
		u"https://github.com:8443/a.zip"_q,
		u"https://updates.tdesktop.com/tsetup/a.zip"_q,
		u"not an address"_q,
	}) {
		if (AllowedUrl(bad)) {
			problems.push_back(u"allowed "_q + bad);
		}
	}
	const auto prefix = QString::fromLatin1(kDownloadPrefix);
	if (!ReleaseFile(prefix + u"v1.2.0/a.zip"_q, u"v1.2.0"_q)
		|| ReleaseFile(prefix + u"v1.1.0/a.zip"_q, u"v1.2.0"_q)
		|| ReleaseFile(u"https://github.com/someone/MZGram-Desktop/releases/download/v1.2.0/a.zip"_q, u"v1.2.0"_q)
		|| ReleaseFile(u"https://github.com/telegramdesktop/tdesktop/releases/download/v1.2.0/a.zip"_q, u"v1.2.0"_q)) {
		problems.push_back(u"a file of another release or repository"_q);
	}
	Check(problems.isEmpty(), "self-update: only this repository on GitHub, over https", problems.join(u", "_q).toStdString().c_str());
}

// The redirect of a release download as GitHub sends it (v1.0.7 on
// 2026-10-30): to release-assets, with a signed query that keeps an encoded
// space, "attachment%3B%20filename%3D<name>". The signature is made up.
QByteArray GitHubLocation(const QString &name) {
	const auto file = name.toUtf8();
	return "https://release-assets.githubusercontent.com/"
		"github-production-release-asset/1367255579/"
		"2f409d5f-9b90-41ae-b934-6eb7b9737677"
		"?sp=r&sv=2018-11-09&sr=b&spr=https&se=2026-10-30T11%3A33%3A17Z"
		"&rscd=attachment%3B+filename%3D" + file
		+ "&rsct=application%2Foctet-stream&skv=2018-11-09"
		"&sig=Ab12%2BCd%2FEf%3D&jwt=eyJhbGciOiJIUzI1NiJ9.e30.c2ln"
		"&response-content-disposition=attachment%3B%20filename%3D" + file
		+ "&response-content-type=application%2Foctet-stream";
}

// The whole way of SHA256SUMS and of each archive (Windows and Linux): the
// address of the release file, GitHub's 302 to release-assets, the request
// there and its 200. MZGram up to 1.0.7 turned the next address into text,
// which decoded %20 into a space, and refused it (update_failed_network).
void TestSelfUpdateFollowsGitHubRedirect() {
	using namespace MZGram::Update;
	auto problems = QStringList();
	const auto prefix = QString::fromLatin1(kDownloadPrefix) + u"v1.2.0/"_q;
	for (const auto &name : {
		QString::fromLatin1(kSumsName),
		ArchiveName(u"1.2.0"_q, System::Windows, Arch::X64),
		ArchiveName(u"1.2.0"_q, System::Windows, Arch::Arm64),
		ArchiveName(u"1.2.0"_q, System::Linux, Arch::X64),
		ArchiveName(u"1.2.0"_q, System::Linux, Arch::Arm64),
	}) {
		const auto location = GitHubLocation(name);
		if (!AllowedUrl(QString::fromUtf8(location))
			|| !AllowedUrl(QUrl::fromEncoded(location, QUrl::StrictMode))) {
			problems.push_back(u"the address of "_q + name + u" refused"_q);
		}
		const auto start = QUrl(prefix + name, QUrl::StrictMode);
		if (const auto failure = RequestFailure(start, 0)) {
			problems.push_back(name + u": "_q + failure->reason);
			continue;
		}
		const auto outcome = AnswerOutcome(start, Answer{
			.status = 302,
			.location = location,
		});
		if (!outcome.redirect || outcome.failure) {
			problems.push_back(name + u": the 302 is not followed"_q);
			continue;
		}
		const auto next = *outcome.redirect;
		if (const auto failure = RequestFailure(next, 1)) {
			problems.push_back(name + u": the redirect refused, "_q + failure->reason);
		}
		if (next.toEncoded() != location) {
			problems.push_back(name + u": the redirect address changed"_q);
		}
		const auto done = AnswerOutcome(next, Answer{ .status = 200 });
		if (done.redirect || done.failure) {
			problems.push_back(name + u": its 200 is not the end"_q);
		}
	}
	// A Location relative to the address that answered
	const auto relative = AnswerOutcome(
		QUrl(prefix + u"SHA256SUMS"_q, QUrl::StrictMode),
		Answer{ .status = 302, .location = "/a/b?name=x%20y" });
	if (!relative.redirect
		|| relative.redirect->toEncoded() != "https://github.com/a/b?name=x%20y"
		|| RequestFailure(*relative.redirect, 1)) {
		problems.push_back(u"a relative redirect"_q);
	}
	Check(problems.isEmpty(), "self-update: GitHub's redirect of SHA256SUMS and of each archive is followed", problems.join(u", "_q).toStdString().c_str());
}

// Each way a download stops has its own text in the bar and its reason in
// log.txt, without the signed query of the address.
void TestSelfUpdateFailureReasons() {
	using namespace MZGram::Update;
	auto problems = QStringList();
	const auto expect = [&](
			const std::optional<Failure> &failure,
			const char *key,
			const QString &reason,
			const char *what) {
		if (!failure) {
			problems.push_back(QString::fromLatin1(what) + u": no failure"_q);
		} else if (qstrcmp(failure->key, key)) {
			problems.push_back(QString::fromLatin1(what)
				+ u": "_q
				+ QString::fromLatin1(failure->key));
		} else if (!failure->reason.contains(reason)
			|| failure->reason.contains(u"secret"_q)
			|| failure->reason.contains(u"sig="_q)) {
			problems.push_back(QString::fromLatin1(what)
				+ u": the reason "_q
				+ failure->reason);
		}
	};
	const auto good = QUrl(
		QString::fromLatin1(kDownloadPrefix) + u"v1.2.0/SHA256SUMS"_q,
		QUrl::StrictMode);
	const auto evil = QUrl::fromEncoded(
		"https://example.com/a.zip?sig=secret",
		QUrl::StrictMode);
	expect(RequestFailure(evil, 0), "update_failed_address", u"example.com"_q, "another host");
	expect(
		RequestFailure(QUrl(u"http://github.com/a.zip"_q), 0),
		"update_failed_address",
		u"http://github.com"_q,
		"no https");
	expect(RequestFailure(good, kMaxRedirects + 1), "update_failed_address", u"redirects"_q, "too many redirects");
	if (RequestFailure(good, kMaxRedirects)) {
		problems.push_back(u"the last allowed redirect refused"_q);
	}
	const auto away = AnswerOutcome(good, Answer{
		.status = 302,
		.location = "https://example.com/a.zip?sig=secret",
	});
	if (!away.redirect) {
		problems.push_back(u"a redirect to another host not read"_q);
	} else {
		expect(RequestFailure(*away.redirect, 1), "update_failed_address", u"example.com"_q, "a redirect to another host");
	}
	expect(AnswerOutcome(good, Answer{ .status = 403, .error = 201 }).failure, "update_failed_server", u"HTTP 403"_q, "403");
	expect(AnswerOutcome(good, Answer{ .status = 404, .error = 203 }).failure, "update_failed_server", u"HTTP 404"_q, "404");
	expect(AnswerOutcome(good, Answer{ .status = 503 }).failure, "update_failed_server", u"HTTP 503"_q, "503");
	const auto notModified = AnswerOutcome(good, Answer{ .status = 304 });
	if (notModified.redirect) {
		problems.push_back(u"304 taken for a redirect"_q);
	}
	expect(notModified.failure, "update_failed_server", u"HTTP 304"_q, "304");
	const auto nowhere = AnswerOutcome(good, Answer{ .status = 302 });
	if (nowhere.redirect) {
		problems.push_back(u"302 without Location taken for a redirect"_q);
	}
	expect(nowhere.failure, "update_failed_server", u"HTTP 302"_q, "302 without Location");
	expect(
		AnswerOutcome(good, Answer{
			.error = 4,
			.errorText = u"Socket operation timed out on https://x/a?sig=secret"_q,
		}).failure,
		"update_failed_network",
		u"network error 4: Socket operation timed out"_q,
		"a timeout");
	expect(AnswerOutcome(good, Answer{ .status = 200, .error = 2 }).failure, "update_failed_network", u"network error 2"_q, "a closed connection");
	expect(AnswerOutcome(good, Answer{}).failure, "update_failed_network", u"no answer"_q, "no answer");
	expect(BodyFailure(kMaxBodySize + 1), "update_failed_server", u"larger"_q, "a too large answer");
	if (BodyFailure(kMaxBodySize)) {
		problems.push_back(u"an answer of the largest size refused"_q);
	}
	const auto release = ReleaseJson("v1.2.0");
	if (ReleaseFailure(release, u"v1.2.0"_q, StableCode(u"v1.1.0"_q))) {
		problems.push_back(u"the offered release refused"_q);
	}
	expect(ReleaseFailure(release, u"v1.3.0"_q, StableCode(u"v1.1.0"_q)), "update_failed_release", u"v1.2.0, not v1.3.0"_q, "another release");
	expect(ReleaseFailure(release, u"v1.2.0"_q, StableCode(u"v1.2.0"_q)), "update_failed_release", u"not newer"_q, "not newer");
	expect(ReleaseFailure("not json", u"v1.2.0"_q, 0), "update_failed_release", u"not a stable release"_q, "a broken answer");
	if (LogAddress(QUrl::fromEncoded(GitHubLocation(u"a.zip"_q))).contains('?')) {
		problems.push_back(u"the signed query in log.txt"_q);
	}
	Check(problems.isEmpty(), "self-update: each failure has its own text and its reason", problems.join(u", "_q).toStdString().c_str());
}

// Every text a failure shows is in the string table (TrNow of a variable
// is not found by TestEveryUsedKeyIsInTheTable), and the installer writes
// its own one when a file cannot be written.
void TestSelfUpdateFailureTexts() {
	auto keys = QSet<QString>();
	for (const auto &phrase : MZGram::Phrases()) {
		keys.insert(QString::fromUtf8(phrase.key));
	}
	auto problems = QStringList();
	for (const auto key : {
		"update_failed_network",
		"update_failed_server",
		"update_failed_address",
		"update_failed_release",
		"update_failed_disk",
		"update_failed_checksum",
		"update_failed_unpack",
	}) {
		if (!keys.contains(QString::fromLatin1(key))) {
			problems.push_back(QString::fromLatin1(key));
		}
	}
	auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR)
		+ u"/mzgram/mzgram_self_update.cpp"_q);
	const auto installer = file.open(QIODevice::ReadOnly)
		? QString::fromUtf8(file.readAll())
		: QString();
	if (installer.count(u"kFailedDisk"_q) < 3) {
		problems.push_back(u"a file that cannot be written is not update_failed_disk"_q);
	}
	if (installer.contains(u"toString()"_q)
		|| QRegularExpression(u"\\bfail\\(\"[a-z_]+\"\\)"_q).match(installer).hasMatch()) {
		problems.push_back(u"an address as text or a failure without a reason"_q);
	}
	Check(problems.isEmpty(), "self-update: every failure text is in the table", problems.join(u", "_q).toStdString().c_str());
}

// The hook of the Update button test in CI is only in a build that asks for
// it (MZGRAM_TEST_HOOKS), never in a release.
void TestUpdateButtonHookStaysInTests() {
	const auto read = [](const QString &path) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
		return file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll()).replace(u"\r\n"_q, u"\n"_q)
			: QString();
	};
	auto problems = QStringList();
	const auto update = read(u"mzgram/mzgram_update.cpp"_q);
	const auto guard = update.indexOf(u"#ifdef MZGRAM_TEST_HOOKS"_q);
	const auto hook = update.indexOf(u"MZGRAM_TEST_PRESS_UPDATE"_q);
	if (guard < 0 || hook < guard || update.indexOf(u"#endif"_q, guard) < hook) {
		problems.push_back(u"the hook is not behind MZGRAM_TEST_HOOKS"_q);
	}
	if (read(u"../../.github/workflows/mzgram-desktop-release.yml"_q).contains(u"MZGRAM_TEST_HOOKS"_q)) {
		problems.push_back(u"a release build has the hook"_q);
	}
	if (!read(u"../../.github/workflows/mzgram-windows.yml"_q).contains(u"mzgram_update_button_test.ps1"_q)) {
		problems.push_back(u"the Windows CI does not press Update"_q);
	}
	Check(problems.isEmpty(), "self-update: the Update button test hook is never in a release", problems.join(u", "_q).toStdString().c_str());
}

// The archive must match SHA256SUMS and the GitHub digest.
void TestSelfUpdateChecksum() {
	using namespace MZGram::Update;
	const auto good = QString(64, 'a');
	const auto other = QString(64, 'b');
	const auto sums = ParseSums((good + u"  MZGram-Desktop-1.2.0-windows-x64.zip\n"_q
		+ other.toUpper() + u" *MZGram-Desktop-1.2.0-linux-x64.tar.xz\nbroken\n"_q).toUtf8());
	auto problems = QStringList();
	if (sums.size() != 2
		|| sums.at(u"MZGram-Desktop-1.2.0-windows-x64.zip"_q) != good
		|| sums.at(u"MZGram-Desktop-1.2.0-linux-x64.tar.xz"_q) != other) {
		problems.push_back(u"SHA256SUMS not read"_q);
	}
	if (!HashMatches(good, good, QString())
		|| !HashMatches(good, good.toUpper(), u"sha256:"_q + good)) {
		problems.push_back(u"a good file refused"_q);
	}
	if (HashMatches(other, good, QString())
		|| HashMatches(good, good, u"sha256:"_q + other)
		|| HashMatches(good, QString(), QString())
		|| HashMatches(QString(), good, QString())) {
		problems.push_back(u"a corrupt file accepted"_q);
	}
	Check(problems.isEmpty(), "self-update: SHA-256 against SHA256SUMS and the digest", problems.join(u", "_q).toStdString().c_str());
}

// Archive entries stay inside the app folder and never reach tdata.
void TestSelfUpdateEntries() {
	using namespace MZGram::Update;
	auto problems = QStringList();
	const auto expect = [&](const QString &entry, const QString &path) {
		if (EntryPath(entry) != path) {
			problems.push_back(entry + u" -> "_q + EntryPath(entry));
		}
	};
	expect(u"MZGram/"_q, u"/"_q);
	expect(u"MZGram/MZGram.exe"_q, u"MZGram.exe"_q);
	expect(u"MZGram\\Updater.exe"_q, u"Updater.exe"_q);
	expect(u"MZGram/modules/x64/d3d/d3dcompiler_47.dll"_q, u"modules/x64/d3d/d3dcompiler_47.dll"_q);
	expect(u"MZGram/modules/"_q, u"modules/"_q);
	for (const auto &bad : {
		u"MZGram.exe"_q,
		u"Other/MZGram.exe"_q,
		u"/MZGram/MZGram.exe"_q,
		u"MZGram/../evil.exe"_q,
		u"MZGram/a/../../evil.exe"_q,
		u"MZGram/C:/evil.exe"_q,
		u"MZGram//evil.exe"_q,
		u"MZGram/tdata/settings"_q,
		u"MZGram/TData/key_datas"_q,
		u"MZGram/tdata/"_q,
	}) {
		expect(bad, QString());
	}
	Check(problems.isEmpty(), "self-update: archive entries stay in the app folder, never tdata", problems.join(u", "_q).toStdString().c_str());
}

// Linux archives hold regular files and folders only: a link could lead a
// later entry out of the app folder, whatever its name.
void TestSelfUpdateEntryTypes() {
	using namespace MZGram::Update;
	auto problems = QStringList();
	for (const auto &plain : {
		u"-rwxr-xr-x runner/runner 99233284 2026-10-21 15:52 MZGram/MZGram"_q,
		u"drwxr-xr-x runner/runner 0 2026-10-21 15:52 MZGram/"_q,
	}) {
		if (!PlainArchiveEntry(plain)) {
			problems.push_back(u"refused: "_q + plain);
		}
	}
	for (const auto &link : {
		u"lrwxrwxrwx runner/runner 0 2026-10-21 15:52 MZGram/x -> /"_q,
		u"hrwxr-xr-x runner/runner 0 2026-10-21 15:52 MZGram/y link to MZGram/MZGram"_q,
		u"crw-r--r-- root/root 1,3 2026-10-21 15:52 MZGram/null"_q,
		QString(),
	}) {
		if (PlainArchiveEntry(link)) {
			problems.push_back(u"taken: "_q + link);
		}
	}
	auto file = QFile(
		QString::fromUtf8(MZGRAM_SOURCE_DIR) + u"/mzgram/mzgram_self_update.cpp"_q);
	const auto text = file.open(QIODevice::ReadOnly)
		? QString::fromUtf8(file.readAll())
		: QString();
	if (!text.contains(u"u\"-tvJf\"_q"_q) || !text.contains(u"PlainArchiveEntry(line)"_q)) {
		problems.push_back(u"the Linux unpack does not check the entry types"_q);
	}
	Check(problems.isEmpty(), "self-update: Linux archives with links are refused", problems.join(u", "_q).toStdString().c_str());
}

// The Windows Updater keeps the replaced files where the rules say and no
// longer has Telegram Desktop's installer entry to update.
void TestUpdaterBackupFolderIsShared() {
	auto file = QFile(
		QString::fromUtf8(MZGRAM_SOURCE_DIR) + u"/_other/updater_win.cpp"_q);
	const auto text = file.open(QIODevice::ReadOnly)
		? QString::fromUtf8(file.readAll())
		: QString();
	auto problems = QStringList();
	if (text.isEmpty() || text.contains(u"L\"tupdates\\\\mzgram_backup\""_q)) {
		problems.push_back(u"a backup folder of its own"_q);
	}
	if (text.contains(u"updateRegistry"_q)) {
		problems.push_back(u"updateRegistry"_q);
	}
	Check(problems.isEmpty(), "self-update: the Windows Updater uses the shared backup folder", problems.join(u", "_q).toStdString().c_str());
}

// The MZGram code of a prepared update, in its own tdata (never copied).
void TestSelfUpdatePreparedCode() {
	using namespace MZGram::Update;
	auto folder = QTemporaryDir();
	auto problems = QStringList();
	if (PreparedCode(folder.path()) != -1) {
		problems.push_back(u"a code without the file"_q);
	}
	QDir().mkpath(folder.path() + u"/tdata"_q);
	auto file = QFile(folder.path() + '/' + QString::fromLatin1(kPreparedCodeFile));
	if (file.open(QIODevice::WriteOnly)) {
		file.write("1020099");
		file.close();
	}
	if (PreparedCode(folder.path()) != 1020099) {
		problems.push_back(u"the code not read"_q);
	}
	if (QString::fromLatin1(kPreparedCodeFile).left(6) != u"tdata/"_q) {
		problems.push_back(u"the code would be copied into the app folder"_q);
	}
	Check(problems.isEmpty(), "self-update: the prepared update carries the MZGram code", problems.join(u", "_q).toStdString().c_str());
}

// The Updater backs up every file it replaces and puts everything back
// when a copy fails (mzgram_update_install.h).
void TestUpdateInstallRollsBack() {
	using namespace MZGram::UpdateInstall;
	auto problems = QStringList();
	const auto read = [](const std::string &path) {
		auto file = QFile(QString::fromStdString(path));
		return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<none>");
	};
	const auto write = [](const std::string &path, const QByteArray &content) {
		auto file = QFile(QString::fromStdString(path));
		return file.open(QIODevice::WriteOnly) && (file.write(content) == content.size());
	};
	const auto run = [&](int failAt, bool halfWrite) {
		auto folder = QTemporaryDir();
		const auto root = folder.path().toStdString();
		QDir().mkpath(QString::fromStdString(root + "/app"));
		QDir().mkpath(QString::fromStdString(root + "/update"));
		QDir().mkpath(QString::fromStdString(root + "/backup"));
		write(root + "/app/MZGram.exe", "old exe");
		write(root + "/app/lib.dll", "old lib");
		write(root + "/app/tdata_marker", "user data");
		write(root + "/update/MZGram.exe", "new exe");
		write(root + "/update/lib.dll", "new lib");
		write(root + "/update/added.dll", "new file");
		auto steps = std::vector<Step<std::string>>{
			{ root + "/update/MZGram.exe", root + "/app/MZGram.exe" },
			{ root + "/update/lib.dll", root + "/app/lib.dll" },
			{ root + "/update/added.dll", root + "/app/added.dll" },
		};
		auto copies = 0;
		auto files = Files<std::string>();
		files.exists = [](const std::string &path) {
			return QFile::exists(QString::fromStdString(path));
		};
		files.copy = [&](const std::string &from, const std::string &to) {
			const auto isUpdate = from.find("/update/") != std::string::npos;
			if (isUpdate && copies++ == failAt) {
				if (halfWrite) {
					write(to, "half");
				}
				return false;
			}
			QFile::remove(QString::fromStdString(to));
			return QFile::copy(QString::fromStdString(from), QString::fromStdString(to));
		};
		files.remove = [](const std::string &path) {
			return QFile::remove(QString::fromStdString(path));
		};
		files.backup = [&](std::size_t index) {
			return root + "/backup/" + std::to_string(index);
		};
		files.log = [](const char *, const std::string &) {};
		const auto installed = Install(steps, files);
		return std::make_tuple(
			installed,
			read(root + "/app/MZGram.exe"),
			read(root + "/app/lib.dll"),
			read(root + "/app/added.dll"),
			read(root + "/app/tdata_marker"));
	};
	{
		const auto [installed, exe, lib, added, data] = run(-1, false);
		if (!installed || exe != "new exe" || lib != "new lib" || added != "new file") {
			problems.push_back(u"the update is not in place"_q);
		}
		if (data != "user data") {
			problems.push_back(u"other files touched"_q);
		}
	}
	for (const auto failAt : { 0, 1, 2 }) {
		for (const auto halfWrite : { false, true }) {
			const auto [installed, exe, lib, added, data] = run(failAt, halfWrite);
			if (installed || exe != "old exe" || lib != "old lib" || added != "<none>" || data != "user data") {
				problems.push_back(u"not rolled back at %1%2: %3 %4 %5"_q
					.arg(failAt)
					.arg(halfWrite ? u" (half written)"_q : QString())
					.arg(QString::fromUtf8(exe), QString::fromUtf8(lib), QString::fromUtf8(added)));
			}
		}
	}
	Check(problems.isEmpty(), "self-update: the Updater backs up and rolls back", problems.join(u", "_q).toStdString().c_str());
}

// The Updater is built and shipped in every release archive, and wired to
// roll back; Telegram's own update servers stay off.
void TestReleasesCarryTheUpdater() {
	const auto read = [](const QString &path) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
		return file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll()).replace(u"\r\n"_q, u"\n"_q)
			: QString();
	};
	auto problems = QStringList();
	for (const auto &workflow : { u"mzgram-windows.yml"_q, u"mzgram-linux.yml"_q, u"mzgram-desktop-release.yml"_q }) {
		const auto text = read(u"../../.github/workflows/"_q + workflow);
		if (text.isEmpty() || text.contains(u"DESKTOP_APP_DISABLE_AUTOUPDATE=ON"_q)) {
			problems.push_back(workflow + u": the Updater is not built"_q);
		}
	}
	const auto release = read(u"../../.github/workflows/mzgram-desktop-release.yml"_q);
	if (!release.contains(u"cp \"$OUT/Updater.exe\" \"$RUNNER_TEMP/pkg/MZGram/\""_q)
		|| !release.contains(u"cp out/Release/Updater \"$RUNNER_TEMP/pkg/MZGram/\""_q)
		|| !release.contains(u"MZGram/Updater.exe"_q)
		|| !release.contains(u"MZGram/Updater$"_q)) {
		problems.push_back(u"the Updater is not in the release archives"_q);
	}
	for (const auto &updater : { u"_other/updater_win.cpp"_q, u"_other/updater_linux.cpp"_q }) {
		const auto text = read(updater);
		if (!text.contains(u"Install(steps, files)"_q) || !text.contains(u"kFailedMarker"_q)) {
			problems.push_back(updater + u": no rollback"_q);
		}
	}
	if (read(u"_other/updater_win.cpp"_q).contains(u"update()) {\n\t\t\t\t\tupdateRegistry();"_q)) {
		problems.push_back(u"the Updater writes Telegram's uninstall entry"_q);
	}
	const auto checker = read(u"core/update_checker.cpp"_q);
	if (!checker.contains(u"MZGram::Update::PreparedCode(readyPath)"_q)) {
		problems.push_back(u"the prepared MZGram version is not checked"_q);
	}
	// Since 7.5 Telegram Desktop installs only packages it signed on Windows,
	// both before the restart and when it starts the Updater.
	if (checker.count(u"if (MZGram::Update::PreparedReady()) {"_q) != 2) {
		problems.push_back(u"a prepared update is refused on Windows"_q);
	}
	if (!read(u"core/sandbox.cpp"_q).contains(u"MZGram::Update::PreparedReady()"_q)
		|| !read(u"core/launcher.cpp"_q).contains(u"MZGram::Update::PreparedReady()"_q)) {
		problems.push_back(u"a prepared update is not installed"_q);
	}
	if (read(u"mzgram/mzgram_self_update.cpp"_q).contains(u"tdesktop.com"_q)
		|| read(u"mzgram/mzgram_self_update_rules.cpp"_q).contains(u"telegram.org"_q)) {
		problems.push_back(u"Telegram's update servers"_q);
	}
	Check(problems.isEmpty(), "self-update: the Updater is in every release and rolls back", problems.join(u", "_q).toStdString().c_str());
}

// Telegram Desktop's updater is off in the code itself, and the MZGram
// check starts with the app and shows its bar in the chat list.
void TestUpdateIsWired() {
	const auto read = [](const QString &path) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
		return file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll()).replace(u"\r\n"_q, u"\n"_q)
			: QString();
	};
	auto problems = QStringList();
	const auto updater = read(u"core/update_checker.cpp"_q);
	if (!updater.contains(u"\nbool UpdaterIsDisabled = true;\n"_q)
		|| updater.contains(u"UpdaterIsDisabled = false"_q)) {
		problems.push_back(u"Telegram updater not off"_q);
	}
	if (!read(u"core/application.cpp"_q).contains(u"MZGram::Update::Start();"_q)) {
		problems.push_back(u"check not started"_q);
	}
	const auto dialogs = read(u"dialogs/dialogs_widget.cpp"_q);
	if (!dialogs.contains(u"MZGram::Update::Available("_q)
		|| !dialogs.contains(u"putBottomButton(_mzgramUpdate);"_q)) {
		problems.push_back(u"no bar in the chat list"_q);
	}
	Check(
		problems.isEmpty(),
		"update: Telegram's updater is off, the MZGram bar is wired",
		problems.join(u", "_q).toStdString().c_str());
}

void TestUpdateDue() {
	using namespace MZGram::Update;
	auto state = State();
	state.lastCheck = 1000;
	Check(!Due(state, 1000 + kCheckIntervalMs - 1, true, false), "update: not again within the interval", "");
	Check(Due(state, 1000 + kCheckIntervalMs, true, false), "update: due after the interval", "");
	Check(!Due(state, 1000 + kCheckIntervalMs, false, false), "update: never with the switch off", "");
	Check(Due(state, 1001, false, true), "update: the user's own check is always due", "");
}

[[nodiscard]] QString ReadSource(const char *path) {
	auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + '/' + path);
	return file.open(QIODevice::ReadOnly)
		? QString::fromUtf8(file.readAll()).replace(u"\r\n"_q, u"\n"_q)
		: QString();
}

[[nodiscard]] QStringList PlaceholdersOf(const QString &text) {
	auto result = QStringList();
	auto i = QRegularExpression(u"%[0-9]|\\{[a-z_]+\\}"_q).globalMatch(text);
	while (i.hasNext()) {
		result.push_back(i.next().captured());
	}
	result.sort();
	return result;
}

// Every MZGram phrase is in each of the twelve languages, in that language:
// every key, nothing more, the same %1 and {name} placeholders, and the
// language's own script and letters.
void TestEveryPhraseInEveryLanguage() {
	const auto cyrillic = QRegularExpression(u"[\\x{0400}-\\x{04FF}]"_q);
	const auto arabic = QRegularExpression(u"[\\x{0600}-\\x{06FF}]"_q);
	// Letters of the Cyrillic ones that only that language uses
	const auto russianOnly = QRegularExpression(QString::fromUtf8("[ыэъЫЭЪ]"));
	const auto ukrainianOnly = QRegularExpression(QString::fromUtf8("[іїєґІЇЄҐ]"));
	const auto notBelarusian = QRegularExpression(QString::fromUtf8("[ъщиЪЩИїєґЇЄҐ]"));
	const auto belarusianOnly = QRegularExpression(QString::fromUtf8("[ўЎ]"));
	const auto kazakhOnly = QRegularExpression(QString::fromUtf8("[әғқңөұүһӘҒҚҢӨҰҮҺ]"));
	// Texts that read the same in every language: names, ids
	const auto same = QSet<QString>{
		u"settings_title"_q,
		u"details_id"_q,
		u"hide_row_premium"_q,
		u"hide_row_business"_q,
		u"player_source_telegram"_q,
		u"player_source_youtube"_q,
		u"player_youtube"_q,
	};
	auto problems = QStringList();
	auto english = std::map<QString, QString>();
	const auto longDash = QChar(0x2014);
	for (const auto &phrase : MZGram::Phrases()) {
		english.emplace(QString::fromUtf8(phrase.key), QString::fromUtf8(phrase.english));
		if (QString::fromUtf8(phrase.english).contains(longDash)
			|| QString::fromUtf8(phrase.ukrainian).contains(longDash)) {
			problems.push_back(QString::fromUtf8(phrase.key) + u": long dash"_q);
		}
	}
	for (const auto code : MZGram::kLanguages) {
		const auto language = QString::fromLatin1(code);
		if (language == u"en"_q || language == u"uk"_q) {
			if (!MZGram::Translations(language).empty()) {
				problems.push_back(language + u": in the other tables"_q);
			}
			continue;
		}
		const auto cyrillicLanguage = (language == u"ru"_q)
			|| (language == u"be"_q)
			|| (language == u"kk"_q);
		auto seen = QSet<QString>();
		auto letters = QString();
		auto identical = 0;
		for (const auto &translation : MZGram::Translations(language)) {
			const auto key = QString::fromUtf8(translation.key);
			const auto text = QString::fromUtf8(translation.text);
			if (seen.contains(key)) {
				problems.push_back(language + ' ' + key + u": twice"_q);
			}
			seen.insert(key);
			const auto i = english.find(key);
			if (i == end(english)) {
				problems.push_back(language + ' ' + key + u": not an MZGram key"_q);
				continue;
			} else if (text.trimmed().isEmpty()) {
				problems.push_back(language + ' ' + key + u": empty"_q);
			} else if (PlaceholdersOf(text) != PlaceholdersOf(i->second)) {
				problems.push_back(language + ' ' + key + u": placeholders differ"_q);
			}
			if (text == i->second && !same.contains(key)) {
				++identical;
			}
			letters += text;
			if (text.contains(longDash)) {
				problems.push_back(language + ' ' + key + u": long dash"_q);
			}
			if (!cyrillicLanguage && text.contains(cyrillic)) {
				problems.push_back(language + ' ' + key + u": Cyrillic"_q);
			}
			if (language == u"ru"_q && text.contains(ukrainianOnly)) {
				problems.push_back(language + ' ' + key + u": Ukrainian letters"_q);
			} else if (language == u"be"_q && text.contains(notBelarusian)) {
				problems.push_back(language + ' ' + key + u": not Belarusian letters"_q);
			}
		}
		for (const auto &[key, text] : english) {
			if (!seen.contains(key)) {
				problems.push_back(language + ' ' + key + u": missing"_q);
			}
		}
		// The language as a whole, not word by word
		const auto check = [&](bool good, const char *what) {
			if (!good) {
				problems.push_back(language + u": "_q + QString::fromUtf8(what));
			}
		};
		const auto has = [&](const char *pattern) {
			return letters.contains(QRegularExpression(QString::fromUtf8(pattern)));
		};
		if (language == u"ru"_q) {
			check(letters.contains(russianOnly), "not Russian");
		} else if (language == u"be"_q) {
			check(letters.contains(belarusianOnly) && has("і"), "not Belarusian");
		} else if (language == u"kk"_q) {
			check(letters.contains(kazakhOnly), "not Kazakh");
		} else if (language == u"ar"_q) {
			check(letters.contains(arabic), "not Arabic");
		} else if (language == u"pl"_q) {
			check(has("[ąęłśżźćń]"), "not Polish");
		} else if (language == u"de"_q) {
			check(has("[äöüß]"), "not German");
		} else if (language == u"fr"_q) {
			check(has("[éèàçê]"), "not French");
		} else if (language == u"es"_q) {
			check(has("[ñáéíóú]"), "not Spanish");
		} else if (language == u"pt-BR"_q) {
			check(has("[ãõçáéê]"), "not Portuguese");
		} else if (language == u"tr"_q) {
			check(has("[ığşçöü]"), "not Turkish");
		} else {
			check(false, "an unknown language");
		}
		// A few names (MZGram, GitHub) read the same; whole English texts
		// are not translations.
		check(identical * 10 < int(english.size()), "many texts left in English");
	}
	Check(
		problems.isEmpty(),
		"every MZGram phrase is in all twelve languages",
		problems.join(u", "_q).toStdString().c_str());
}

// The MZGram language: the choice in Settings, else the system's language
// when MZGram has it, else English; a missing text is English too.
void TestLanguageChoice() {
	auto problems = QStringList();
	const auto expect = [&](const QString &locale, const QString &language) {
		if (MZGram::SupportedLanguage(locale) != language) {
			problems.push_back(locale + u" -> "_q + MZGram::SupportedLanguage(locale));
		}
	};
	expect(u"de_AT"_q, u"de"_q);
	expect(u"pt-PT"_q, u"pt-BR"_q);
	expect(u"pt_BR"_q, u"pt-BR"_q);
	expect(u"kk"_q, u"kk"_q);
	expect(u"be-BY"_q, u"be"_q);
	expect(u"uk-UA"_q, u"uk"_q);
	expect(u"ar-EG"_q, u"ar"_q);
	expect(u"zh_CN"_q, u"en"_q);
	expect(u"it"_q, u"en"_q);
	expect(QString(), u"en"_q);
	auto &option = base::options::lookup<QString>(MZGram::kOptionLanguage);
	if (!option.value().isEmpty() || !MZGram::LanguageChoice().isEmpty()) {
		problems.push_back(u"not Same as Telegram by default"_q);
	}
	const auto resolve = [&](const QString &choice, const QString &telegram, const QString &system, const QString &language) {
		if (MZGram::ResolveLanguage(choice, telegram, system) != language) {
			problems.push_back(choice + u"/"_q + telegram + u"/"_q + system + u" -> "_q + MZGram::ResolveLanguage(choice, telegram, system));
		}
	};
	const auto system = QString::fromLatin1(MZGram::kLanguageSystem);
	resolve(QString(), u"uk"_q, u"de_DE"_q, u"uk"_q);
	resolve(QString(), u"pt-br"_q, u"de_DE"_q, u"pt-BR"_q);
	resolve(QString(), u"it"_q, u"uk_UA"_q, u"en"_q);
	resolve(system, u"uk"_q, u"de_DE"_q, u"de"_q);
	resolve(u"pl"_q, u"uk"_q, u"de_DE"_q, u"pl"_q);
	option.set(system);
	if (MZGram::LanguageChoice() != system) {
		problems.push_back(u"System is not kept"_q);
	}
	option.set(u"pl"_q);
	if (MZGram::LanguageChoice() != u"pl"_q) {
		problems.push_back(u"the choice is not kept"_q);
	}
	option.set(u"xx"_q);
	if (!MZGram::LanguageChoice().isEmpty()) {
		problems.push_back(u"an unknown choice is not System"_q);
	}
	option.set(QString());
	if (MZGram::TranslateTo("section_archive", u"de"_q) == MZGram::Translate("section_archive", false)) {
		problems.push_back(u"German is English"_q);
	}
	if (MZGram::TranslateTo("section_archive", u"it"_q) != u"Archive"_q
		|| MZGram::TranslateTo("section_archive", u"uk"_q) != MZGram::Translate("section_archive", true)) {
		problems.push_back(u"an unknown language is not English"_q);
	}
	Check(
		problems.isEmpty(),
		"the MZGram language: the choice, else Telegram's (or the system's), else English",
		problems.join(u", "_q).toStdString().c_str());
}

// The picker in Settings > MZGram > Interface, and the texts follow it.
void TestLanguagePickerIsWired() {
	auto missing = QStringList();
	const auto wired = std::vector<std::pair<const char*, QString>>{
		{ "mzgram/mzgram_settings.cpp", u"Box(LanguageBox)"_q },
		{ "mzgram/mzgram_settings.cpp", u"Text(\"mzgram_language\")"_q },
		{ "mzgram/mzgram_settings.cpp", u"TrNow(\"mzgram_language_telegram\")"_q },
		{ "mzgram/mzgram_lang.cpp", u"ResolveLanguage(LanguageChoice(), telegram, system)"_q },
		{ "mzgram/mzgram_lang.cpp", u"lookup<QString>(kOptionLanguage).changes()"_q },
		{ "mzgram/mzgram_lang.cpp", u"TranslateTo(key, CurrentLanguage())"_q },
		{ "../CMakeLists.txt", u"mzgram/mzgram_lang_translations.cpp"_q },
		{ "../cmake/mzgram_tests.cmake", u"mzgram/mzgram_lang_translations.cpp"_q },
	};
	for (const auto &[path, text] : wired) {
		if (!ReadSource(path).contains(text)) {
			missing.push_back(QString::fromUtf8(path) + u": "_q + text);
		}
	}
	// The note under the picker tells both choices apart
	if (!MZGram::Translate("mzgram_language_info", false).contains(u"Same as Telegram: "_q)
		|| !MZGram::Translate("mzgram_language_info", true).contains(QString::fromUtf8("Як у Telegram: "))) {
		missing.push_back(u"mzgram_language_info: no Same as Telegram"_q);
	}
	Check(
		missing.isEmpty(),
		"the MZGram language picker is in Settings and the texts follow it",
		missing.join(u", "_q).toStdString().c_str());
}

// A hidden last seen is shown as any last seen time: no "(approx.)".
void TestLastSeenIsPlain() {
	auto problems = QStringList();
	for (const auto &phrase : MZGram::Phrases()) {
		if (QString::fromUtf8(phrase.key).contains(u"approx"_q)) {
			problems.push_back(QString::fromUtf8(phrase.key));
		}
	}
	const auto presence = ReadSource("mzgram/mzgram_presence.cpp");
	if (presence.contains(u"approx\""_q) || !presence.contains(u"return text;"_q)) {
		problems.push_back(u"mzgram_presence.cpp marks the time"_q);
	}
	Check(
		problems.isEmpty(),
		"a hidden last seen is shown as a plain time",
		problems.join(u", "_q).toStdString().c_str());
}

// A chat whose own messages are all gone stays in the chat list with its
// newest kept deleted message.
void TestDeletedChatStays() {
	using MZGram::ChatListCandidate;
	auto problems = QStringList();
	const auto kept = [](int64 id) {
		return ChatListCandidate{ .id = id, .keptDeleted = true };
	};
	if (MZGram::KeptChatListMessage({ kept(5) }) != 0) {
		problems.push_back(u"the only message, deleted"_q);
	}
	if (MZGram::KeptChatListMessage({ kept(5), kept(9), kept(7) }) != 1) {
		problems.push_back(u"the newest of the whole history"_q);
	}
	if (MZGram::KeptChatListMessage({ ChatListCandidate{ .id = 9, .keptDeleted = true, .service = true }, kept(3) }) != 1) {
		problems.push_back(u"a service message"_q);
	}
	if (MZGram::KeptChatListMessage({ ChatListCandidate{ .id = 9 } }) != -1
		|| MZGram::KeptChatListMessage({}) != -1) {
		problems.push_back(u"nothing kept"_q);
	}
	auto &deleted = base::options::lookup<bool>(MZGram::kOptionSaveDeletedMessages);
	deleted.set(false);
	if (MZGram::KeptChatListMessage({ kept(5) }) != -1) {
		problems.push_back(u"kept with the switch off"_q);
	}
	deleted.set(true);
	const auto history = ReadSource("history/history.cpp");
	const auto hook = history.indexOf(u"item = MZGram::NewestPreservedItem(this);"_q);
	const auto setter = history.indexOf(u"void History::setLastServerMessage(HistoryItem *item) {"_q);
	if (hook < 0 || setter < 0 || hook < setter || hook > setter + 400) {
		problems.push_back(u"History::setLastServerMessage does not keep it"_q);
	}
	if (!ReadSource("mzgram/mzgram_anti_recall.cpp").contains(u"KeptChatListMessage(candidates)"_q)) {
		problems.push_back(u"NewestPreservedItem does not use the rule"_q);
	}
	Check(
		problems.isEmpty(),
		"a chat with only kept deleted messages stays in the chat list",
		problems.join(u", "_q).toStdString().c_str());
}

// An album has one bubble for several messages: the deleted mark is there
// once any file is deleted, only the deleted files are semi-transparent.
void TestDeletedInAlbum() {
	using MZGram::DeletedShown;
	using MZGram::DeletedShownFor;
	auto problems = QStringList();
	if (DeletedShownFor(0, 1) != DeletedShown::None
		|| DeletedShownFor(0, 4) != DeletedShown::None) {
		problems.push_back(u"nothing deleted"_q);
	}
	if (DeletedShownFor(1, 4) != DeletedShown::Part
		|| DeletedShownFor(3, 4) != DeletedShown::Part) {
		problems.push_back(u"some files deleted"_q);
	}
	if (DeletedShownFor(1, 1) != DeletedShown::All
		|| DeletedShownFor(4, 4) != DeletedShown::All) {
		problems.push_back(u"all files deleted"_q);
	}
	if (!ReadSource("history/view/history_view_bottom_info.cpp").contains(u"MZGram::DeletedShownIn("_q)) {
		problems.push_back(u"the date line does not use the rule"_q);
	}
	if (!ReadSource("history/view/media/history_view_media_grouped.cpp").contains(u"MZGram::DrawAlbumPart("_q)) {
		problems.push_back(u"the album does not dim its files"_q);
	}
	Check(
		problems.isEmpty(),
		"an album shows which of its files are deleted",
		problems.join(u", "_q).toStdString().c_str());
}

// "Save as" for view-once, timed and deleted media: one item in the menus,
// a button in both viewers, and the archive's copy does not count as saved.
void TestSaveKeptMedia() {
	using MZGram::InsideFolders;
	auto problems = QStringList();
	const auto folders = QStringList{
		u"D:/Downloads/MZGram/Saved Attachments/"_q,
		u"D:/App/tdata/mzgram/media"_q,
		QString(),
	};
	for (const auto &path : {
			u"D:/Downloads/MZGram/Saved Attachments/1_2.mp4"_q,
			u"D:/App/tdata/mzgram/media/1/2/3.jpg"_q,
			u"D:/App/tdata/../tdata/mzgram/media/3.jpg"_q }) {
		if (!InsideFolders(path, folders)) {
			problems.push_back(u"not found in the archive: "_q + path);
		}
	}
	for (const auto &path : {
			QString(),
			u"D:/Downloads/1_2.mp4"_q,
			u"D:/App/tdata/mzgram/media2/3.jpg"_q,
			u"D:/App/tdata/mzgram/media"_q }) {
		if (InsideFolders(path, folders)) {
			problems.push_back(u"wrongly in the archive: "_q + path);
		}
	}
	const auto has = [&](const char *file, QStringView text) {
		if (!ReadSource(file).contains(text)) {
			problems.push_back(QString::fromLatin1(file)
				+ u": "_q
				+ text.toString());
		}
	};
	has("history/history_item.cpp", u"return !MZGram::KeepsTimedMedia(this);");
	has("mzgram/mzgram_context_actions.cpp", u"	AddSaveMediaAction(menu, fileItem);");
	// Also for the file of an album under the cursor
	has("mzgram/mzgram_context_actions.cpp", u"	return AsksWhereToSave(item);");
	has("history/history_inner_widget.cpp", u"(asGroup ? nullptr : albumPartItem)");
	has("history/view/history_view_context_menu.cpp", u"wholeAlbum ? nullptr : request.item,");
	has("history/history_inner_widget.cpp", u"MZGram::OffersSaveMedia(item)");
	has("history/view/history_view_context_menu.cpp", u"MZGram::OffersSaveMedia(item)");
	has("history/view/media/history_view_save_document_action.cpp", u"MZGram::OffersSaveMedia(item)");
	has("media/view/media_view_overlay_widget.cpp", u"MZGram::InArchive(path)");
	has("media/view/media_view_overlay_widget.cpp", u"MZGram::AsksWhereToSave(_message)");
	has("chat_helpers/ttl_media_layer_widget.cpp", u"MZGram::SaveMediaAs(_item)");
	has("data/data_file_click_handler.cpp", u"MZGram::InArchive(existing)");
	Check(
		problems.isEmpty(),
		"view-once and deleted media can be saved to a chosen path",
		problems.join(u", "_q).toStdString().c_str());
}

// "Check for updates": says latest, available or failed; an error is not
// "the latest version".
void TestManualUpdateCheck() {
	using namespace MZGram::Update;
	auto problems = QStringList();
	const auto installed = StableCode(u"v1.0.1"_q);
	const auto release = [](const QByteArray &tag) {
		return QByteArray("{\"tag_name\":\"") + tag
			+ "\",\"draft\":false,\"prerelease\":false,\"html_url\":\"https://github.com/dmytrokurochkin/MZGram-Desktop/releases/tag/"
			+ tag + "\"}";
	};
	auto state = State();
	auto outcome = ApplyManual(state, true, 200, release("v1.0.2"), u"\"e1\""_q, installed);
	if (outcome.result != ManualResult::Available || !outcome.release || outcome.release->tag != u"v1.0.2"_q) {
		problems.push_back(u"a newer version"_q);
	}
	state.dismissedTag = u"v1.0.2"_q;
	outcome = ApplyManual(state, true, 304, QByteArray(), QString(), installed);
	if (outcome.result != ManualResult::Available) {
		problems.push_back(u"a closed newer version, unchanged answer"_q);
	}
	state = State();
	if (ApplyManual(state, true, 200, release("v1.0.1"), QString(), installed).result != ManualResult::Latest) {
		problems.push_back(u"the installed version"_q);
	}
	if (ApplyManual(state, true, 404, QByteArray(), QString(), installed).result != ManualResult::Latest) {
		problems.push_back(u"no release yet"_q);
	}
	state.latestTag = u"v1.0.5"_q;
	state.latestUrl = u"https://github.com/dmytrokurochkin/MZGram-Desktop/releases/tag/v1.0.5"_q;
	const auto errors = std::vector<std::tuple<bool, int, QByteArray>>{
		{ false, 0, QByteArray() },
		{ false, 403, QByteArray() },
		{ false, 500, QByteArray() },
		{ true, 200, QByteArray("<html>") },
	};
	for (const auto &[ok, status, body] : errors) {
		if (ApplyManual(state, ok, status, body, QString(), installed).result != ManualResult::Failed) {
			problems.push_back(u"an error at "_q + QString::number(status));
		}
	}
	if (state.latestTag != u"v1.0.5"_q) {
		problems.push_back(u"an error changed the saved release"_q);
	}
	const auto settings = ReadSource("mzgram/mzgram_settings.cpp");
	if (!settings.contains(u"Text(\"check_updates_now\")"_q)
		|| !settings.contains(u"MZGram::Update::CheckNow("_q)
		|| !settings.contains(u"update_check_failed"_q)) {
		problems.push_back(u"no button in Settings"_q);
	}
	if (!ReadSource("mzgram/mzgram_update.cpp").contains(u"ApplyManual("_q)) {
		problems.push_back(u"the check does not use the rule"_q);
	}
	Check(
		problems.isEmpty(),
		"Check for updates says latest, available or failed",
		problems.join(u", "_q).toStdString().c_str());
}

// What MZGram shows comes from MZGram's phrases, in the MZGram language:
// Telegram's phrases (tr::lng_*) follow Telegram's language, so a Cancel or
// OK of Telegram's on an MZGram box was in another language than the box.
// MZGram's sources use no tr::lng_ phrase, every confirmation box of MZGram
// names its own Cancel (the box's default is Telegram's), dates on MZGram's
// boxes use the MZGram language, and the update bar's texts follow a change
// of the language. A place that shows Telegram's text on purpose says why:
// "Telegram's own text: <why>" on that line or up to ten lines above it.
void TestMZGramTextsAreInTheMZGramLanguage() {
	auto problems = QStringList();
	const auto allowed = [](const QStringList &lines, int index) {
		for (auto i = std::max(0, index - 10); i <= index; ++i) {
			if (lines[i].contains(u"Telegram's own text: "_q)) {
				return true;
			}
		}
		return false;
	};
	const auto confirmBoxes = [&](const QString &path, const QString &text, bool onlyMZGram) {
		auto from = 0;
		while ((from = text.indexOf(u"MakeConfirmBox({"_q, from)) >= 0) {
			const auto till = text.indexOf(u"}));"_q, from);
			const auto box = text.mid(from, (till < 0 ? text.size() : till) - from);
			from += 16;
			if (onlyMZGram && !box.contains(u"MZGram::Tr"_q)) {
				continue;
			}
			if (!box.contains(u".cancelText = "_q)) {
				problems.push_back(path + u": a confirmation box with Telegram's Cancel"_q);
			}
			if (box.contains(u"tr::lng_"_q)) {
				problems.push_back(path + u": Telegram's phrase in an MZGram box"_q);
			}
		}
	};
	auto files = QDirIterator(
		QString::fromUtf8(MZGRAM_SOURCE_DIR) + u"/mzgram"_q,
		{ u"*.cpp"_q },
		QDir::Files);
	auto checked = 0;
	while (files.hasNext()) {
		const auto path = files.next();
		const auto name = QFileInfo(path).fileName();
		if (name == u"mzgram_lang_table.cpp"_q
			|| name == u"mzgram_lang_translations.cpp"_q) {
			continue;
		}
		auto file = QFile(path);
		if (!file.open(QIODevice::ReadOnly)) {
			continue;
		}
		++checked;
		const auto text = QString::fromUtf8(file.readAll()).replace(u"\r\n"_q, u"\n"_q);
		const auto lines = text.split('\n');
		for (auto i = 0; i != lines.size(); ++i) {
			const auto &line = lines[i];
			if (line.trimmed().startsWith(u"//"_q) || allowed(lines, i)) {
				continue;
			}
			if (line.contains(u"tr::lng_"_q)) {
				problems.push_back(name + ':' + QString::number(i + 1) + u": Telegram's phrase"_q);
			}
			if (line.contains(u"QLocale()"_q)) {
				problems.push_back(name + ':' + QString::number(i + 1) + u": a date in the system's language"_q);
			}
		}
		confirmBoxes(name, text, false);
	}
	// MZGram's boxes in Telegram's sources
	const auto voice = "history/view/controls/history_view_voice_record_bar.cpp";
	const auto voiceText = ReadSource(voice);
	if (!voiceText.contains(u"send_voice_message_question"_q)) {
		problems.push_back(u"the voice message confirmation is not found"_q);
	}
	confirmBoxes(QString::fromUtf8(voice), voiceText, true);
	confirmBoxes(
		u"media_view_overlay_widget.cpp"_q,
		ReadSource("media/view/media_view_overlay_widget.cpp"),
		true);
	// The update bar follows the language
	const auto bar = ReadSource("mzgram/mzgram_update_bar.cpp");
	for (const auto key : { "update_page", "update_open", "update_retry", "update_close" }) {
		if (!bar.contains(u"follow("_q) || !bar.contains(u"\""_q + QString::fromLatin1(key) + u"\");"_q)) {
			problems.push_back(u"update bar: "_q + QString::fromLatin1(key) + u" does not follow the language"_q);
		}
	}
	if (!bar.contains(u"Tr(\"update_available\")"_q)) {
		problems.push_back(u"update bar: the text does not follow the language"_q);
	}
	// Every button phrase is in every language
	for (const auto code : MZGram::kLanguages) {
		const auto language = QString::fromLatin1(code);
		for (const auto key : { "button_cancel", "button_ok", "button_save", "button_delete", "button_close", "button_send" }) {
			const auto text = MZGram::TranslateTo(key, language);
			if (text.isEmpty() || text == QString::fromLatin1(key)) {
				problems.push_back(language + ' ' + QString::fromLatin1(key) + u": missing"_q);
			} else if (language != u"en"_q
				&& QString::fromLatin1(key) != u"button_ok"_q
				&& text == MZGram::TranslateTo(key, u"en"_q)) {
				problems.push_back(language + ' ' + QString::fromLatin1(key) + u": English"_q);
			}
		}
	}
	Check(
		problems.isEmpty() && checked > 10,
		"MZGram's boxes, buttons, dates and update bar are in the MZGram language",
		problems.join(u", "_q).toStdString().c_str());
}

// Another launch of MZGram passes its links to the running one as records
// ending with ';' (mzgram_ipc_rules.h). A link with ';' or '%' in it stays
// one OPEN record, in 7 bits, and comes back as the same link.
void TestIpcLinkStaysOneRecord() {
	using namespace MZGram;
	const auto links = std::vector<QString>{
		u"tg://join?invite=AbC_dEf"_q,
		u"tg://resolve?domain=mzgram&text=a;b"_q,
		u"tg://resolve?domain=mzgram;OPEN:file:///C:/notes.txt"_q,
		u"tg://msg_url?url=https://example.com/a%3Bb&text=100%25;"_q,
		u"tg://resolve?domain=mzgram&text=%D0%BF%D1%80%D0%B8%D0%B2%D1%96%D1%82"_q,
	};
	auto problems = QStringList();
	for (const auto &link : links) {
		const auto url = QUrl(link);
		const auto record = IpcOpenRecord(url);
		auto buffer = record.toLatin1();
		const auto records = IpcRecords(buffer);
		const auto sevenBit = std::all_of(
			record.begin(),
			record.end(),
			[](QChar ch) { return ch.unicode() >= 32 && ch.unicode() < 128; });
		if (records.size() != 1 || !buffer.isEmpty()) {
			problems.push_back(link + u": "_q
				+ QString::number(records.size()) + u" records"_q);
		} else if (!records[0].startsWith(u"OPEN:"_q)
			|| IpcOpenUrl(records[0].mid(5)) != url) {
			problems.push_back(link + u": comes back as "_q
				+ IpcOpenUrl(records[0].mid(5)).toString());
		} else if (!sevenBit) {
			problems.push_back(link + u": not 7 bits"_q);
		}
	}
	// What follows the last ';' waits for the next read.
	auto buffer = (IpcOpenRecord(QUrl(links[0])) + u"OPEN:tg:"_q).toLatin1();
	if (IpcRecords(buffer).size() != 1 || buffer != "OPEN:tg:") {
		problems.push_back(u"the rest of a record is not kept"_q);
	}
	Check(
		problems.isEmpty(),
		"a link with ';' stays one record between two launches",
		problems.join(u", "_q).toStdString().c_str());
}

// A launch with a link passes that link, a launch to send files passes only
// local files. Local files coming in the same connection as a link are left
// out, in that read and in the next reads of that connection.
void TestIpcLocalFilesWithLinkAreDropped() {
	using namespace MZGram;
	const auto link = QUrl(u"tg://resolve?domain=mzgram"_q);
	const auto file = QUrl::fromLocalFile(u"C:/notes.txt"_q);
	const auto other = QUrl::fromLocalFile(u"C:/photo.jpg"_q);
	auto problems = QStringList();

	auto withLink = false;
	const auto first = IpcFilterStartUrls({ file, link }, withLink);
	if (first.open != QList<QUrl>{ link }
		|| first.dropped != QList<QUrl>{ file }
		|| !withLink) {
		problems.push_back(u"a local file with a link is opened"_q);
	}
	const auto next = IpcFilterStartUrls({ other }, withLink);
	if (!next.open.isEmpty() || next.dropped != QList<QUrl>{ other }) {
		problems.push_back(u"a local file after a link is opened"_q);
	}

	auto onlyFiles = false;
	const auto files = IpcFilterStartUrls({ file, other }, onlyFiles);
	if (files.open != QList<QUrl>{ file, other }
		|| !files.dropped.isEmpty()
		|| onlyFiles) {
		problems.push_back(u"local files alone are not opened"_q);
	}
	auto onlyLink = false;
	const auto links = IpcFilterStartUrls({ link }, onlyLink);
	if (links.open != QList<QUrl>{ link } || !links.dropped.isEmpty()) {
		problems.push_back(u"a link alone is not opened"_q);
	}
	Check(
		problems.isEmpty(),
		"local files coming with a link from another launch are left out",
		problems.join(u", "_q).toStdString().c_str());
}

// The running app reads and writes those records with these rules, and keeps
// "a link came" for the whole connection.
void TestIpcRulesAreWired() {
	auto file = QFile(
		QString::fromUtf8(MZGRAM_SOURCE_DIR) + u"/core/sandbox.cpp"_q);
	const auto text = file.open(QIODevice::ReadOnly)
		? QString::fromUtf8(file.readAll())
		: QString();
	auto missing = QStringList();
	for (const auto &call : {
			u"commands += MZGram::IpcOpenRecord(url);"_q,
			u"MZGram::IpcRecords(client->buffer)"_q,
			u"MZGram::IpcOpenUrl(cmd.mid(5))"_q,
			u"alive->externalUrlReceived = externalUrlReceived;"_q,
			u"for (const auto &url : filtered.open) {"_q,
		}) {
		if (!text.contains(call)) {
			missing.push_back(call);
		}
	}
	if (text.contains(u"url.toString(QUrl::FullyEncoded) + ';'"_q)) {
		missing.push_back(u"a link written as it is"_q);
	}
	Check(
		missing.isEmpty(),
		"the running app uses the rules for links from another launch",
		missing.join(u", "_q).toStdString().c_str());
}

// tg://, tonsite:// and ton:// on Windows: the executable of a handler's
// command, and when MZGram may take a protocol over.
void TestUrlSchemeRules() {
	using namespace MZGram;
	auto problems = QStringList();
	const auto quoted = u"\"C:\\Program Files\\MZGram\\MZGram.exe\" -workdir \"C:/data/\" -- \"%1\""_q;
	if (CommandExecutable(quoted) != u"C:\\Program Files\\MZGram\\MZGram.exe"_q) {
		problems.push_back(u"quoted: "_q + CommandExecutable(quoted));
	}
	if (CommandExecutable(u"C:\\Telegram\\Telegram.exe -- \"%1\""_q) != u"C:\\Telegram\\Telegram.exe"_q
		|| !CommandExecutable(QString()).isEmpty()) {
		problems.push_back(u"not quoted or empty"_q);
	}
	if (!IsMZGramExecutable(u"C:\\Temp\\x.zip.610\\MZGram\\mzgram.EXE"_q)
		|| IsMZGramExecutable(u"C:\\Telegram\\Telegram.exe"_q)
		|| IsMZGramExecutable(u"C:\\MZGram\\NotMZGram.exe"_q)) {
		problems.push_back(u"MZGram.exe told apart wrong"_q);
	}
	const auto all = [](const QString &) { return true; };
	const auto none = [](const QString &) { return false; };
	const auto telegram = u"\"C:\\Telegram\\Telegram.exe\" -- \"%1\""_q;
	if (MayTakeUrlScheme(telegram, all)) {
		problems.push_back(u"takes Telegram Desktop's links"_q);
	}
	if (!MayTakeUrlScheme(telegram, none)) {
		problems.push_back(u"leaves a handler that is not there any more"_q);
	}
	if (!MayTakeUrlScheme(QString(), all)
		|| !MayTakeUrlScheme(u"\"D:\\old\\MZGram.exe\" -- \"%1\""_q, all)) {
		problems.push_back(u"leaves no handler or an older MZGram"_q);
	}

	// Windows reads an unquoted path with spaces up to the first .exe
	const auto spaces = u"C:\\Program Files\\Other App\\Other.exe -- \"%1\""_q;
	if (CommandExecutable(spaces) != u"C:\\Program Files\\Other App\\Other.exe"_q) {
		problems.push_back(u"unquoted with spaces: "_q + CommandExecutable(spaces));
	}
	const auto onlyOther = [](const QString &path) {
		return (path == u"C:\\Program Files\\Other App\\Other.exe"_q);
	};
	if (MayTakeUrlScheme(spaces, onlyOther)) {
		problems.push_back(u"takes an unquoted handler with spaces"_q);
	}

	// Linux: GLib quotes with ', the binary is MZGram
	const auto linuxCommand = u"'/opt/My Apps/MZGram/MZGram' -- %u"_q;
	if (CommandExecutable(linuxCommand) != u"/opt/My Apps/MZGram/MZGram"_q
		|| !IsMZGramExecutable(CommandExecutable(linuxCommand))
		|| IsMZGramExecutable(u"/usr/bin/telegram-desktop"_q)
		|| IsMZGramExecutable(u"/opt/MZGram/MZGram.sh"_q)) {
		problems.push_back(u"Linux command: "_q + CommandExecutable(linuxCommand));
	}
	const auto flatpak = u"/usr/bin/flatpak run --command=Telegram org.telegram.desktop -- @@u %u @@"_q;
	if (CommandExecutable(flatpak) != u"/usr/bin/flatpak"_q) {
		problems.push_back(u"flatpak: "_q + CommandExecutable(flatpak));
	}
	if (!HandlerExecutableExists(u"telegram-desktop"_q)
		|| HandlerExecutableExists(u"/mzgram/tests/not/there/Telegram"_q)
		|| MayTakeUrlScheme(u"telegram-desktop -- %u"_q, HandlerExecutableExists)) {
		problems.push_back(u"a Linux handler found in PATH is taken"_q);
	}
	Check(
		problems.isEmpty(),
		"MZGram takes tg:// only from nobody or from MZGram",
		problems.join(u", "_q).toStdString().c_str());
}

#ifdef _WIN32

// The registration goes into HKEY_CURRENT_USER under a key of the test's
// own instead of Software, next to the keys Telegram Desktop 7.3.1 writes
// (lib_base, base_url_scheme_win.cpp).
const auto kUrlSchemeTestRoot = u"Software\\MZGramTests\\UrlScheme\\"_q;

QString TestRegRead(const QString &key, const QString &name = QString()) {
	const auto wkey = (kUrlSchemeTestRoot + key).toStdWString();
	const auto wname = name.toStdWString();
	auto buffer = std::wstring(4096, L'\0');
	auto size = DWORD(buffer.size() * sizeof(WCHAR));
	if (RegGetValue(HKEY_CURRENT_USER, wkey.c_str(), wname.c_str(), RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buffer.data(), &size) != ERROR_SUCCESS) {
		return u"(none)"_q;
	}
	return QString::fromWCharArray(buffer.c_str());
}

void TestRegWrite(const QString &key, const QString &name, const QString &value, DWORD type = REG_SZ) {
	const auto wkey = (kUrlSchemeTestRoot + key).toStdWString();
	const auto wname = name.toStdWString();
	const auto wvalue = value.toStdWString();
	auto handle = HKEY();
	if (RegCreateKeyEx(HKEY_CURRENT_USER, wkey.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &handle, nullptr) != ERROR_SUCCESS) {
		return;
	}
	RegSetValueEx(handle, wname.empty() ? nullptr : wname.c_str(), 0, type, reinterpret_cast<const BYTE*>(wvalue.c_str()), DWORD((wvalue.size() + 1) * sizeof(WCHAR)));
	RegCloseKey(handle);
}

bool TestRegExists(const QString &key) {
	const auto wkey = (kUrlSchemeTestRoot + key).toStdWString();
	auto handle = HKEY();
	if (RegOpenKeyEx(HKEY_CURRENT_USER, wkey.c_str(), 0, KEY_READ, &handle) != ERROR_SUCCESS) {
		return false;
	}
	RegCloseKey(handle);
	return true;
}

void TestRegClear() {
	const auto wkey = kUrlSchemeTestRoot.toStdWString();
	RegDeleteTree(HKEY_CURRENT_USER, wkey.c_str());
}

QString TestOpenCommand(const QString &exe) {
	return '"' + QDir::toNativeSeparators(exe) + u"\"  -- \"%1\""_q;
}

void TestTouch(const QString &path) {
	QDir().mkpath(QFileInfo(path).path());
	auto file = QFile(path);
	if (file.open(QIODevice::WriteOnly)) {
		file.close();
	}
}

// Telegram Desktop as it registers itself, or MZGram up to 1.0.4 that did
// the same with its own name and path.
void TestRegisterAsTelegram(const QString &exe, const QString &name, bool legacy) {
	for (const auto &scheme : MZGram::UrlSchemes()) {
		const auto named = u"tdesktop."_q + scheme.protocol;
		TestRegWrite(u"Classes\\"_q + named + u"\\shell\\open\\command"_q, QString(), TestOpenCommand(exe));
		TestRegWrite(u"TelegramDesktop\\Capabilities\\UrlAssociations"_q, scheme.protocol, named);
		if (legacy) {
			TestRegWrite(u"Classes\\"_q + scheme.protocol + u"\\shell\\open\\command"_q, QString(), TestOpenCommand(exe));
		}
	}
	TestRegWrite(u"TelegramDesktop\\Capabilities"_q, u"ApplicationName"_q, name);
	TestRegWrite(u"TelegramDesktop\\Capabilities"_q, u"ApplicationDescription"_q, name);
	TestRegWrite(u"RegisteredApplications"_q, name, u"SOFTWARE\\TelegramDesktop\\Capabilities"_q);
}

void TestRegisterMZGram(const QString &exe, bool force = false, const QString &arguments = QString()) {
	MZGram::RegisterUrlSchemes({
		.root = kUrlSchemeTestRoot,
		.executable = QDir::toNativeSeparators(exe),
		.arguments = arguments,
		.appName = u"MZGram Desktop"_q,
		.force = force,
	});
}

// Telegram Desktop's installer (Telegram/build/setup.iss) leaves its folder
// in its uninstall entry.
void TestRegisterTelegramInstaller(const QString &exe) {
	TestRegWrite(
		u"Microsoft\\Windows\\CurrentVersion\\Uninstall\\{53F49750-6209-4FBF-9CA8-7A333C87D1ED}_is1"_q,
		u"InstallLocation"_q,
		QDir::toNativeSeparators(QFileInfo(exe).path()) + '\\');
}

// MZGram registers its own entry for Windows Settings > Default apps and
// leaves Telegram Desktop's registration and handler as they are.
void TestUrlSchemeKeepsTelegramDesktop() {
	auto dir = QTemporaryDir();
	const auto telegramExe = dir.path() + u"/Telegram/Telegram.exe"_q;
	const auto mzgramExe = dir.path() + u"/MZGram/MZGram.exe"_q;
	TestTouch(telegramExe);
	TestTouch(mzgramExe);
	const auto telegram = TestOpenCommand(telegramExe);
	const auto mzgram = TestOpenCommand(mzgramExe);
	auto problems = QStringList();

	TestRegClear();
	TestRegisterAsTelegram(telegramExe, u"Telegram Desktop"_q, true);
	TestRegisterMZGram(mzgramExe);
	for (const auto &scheme : MZGram::UrlSchemes()) {
		const auto p = scheme.protocol;
		if (TestRegRead(u"Classes\\tdesktop."_q + p + u"\\shell\\open\\command"_q) != telegram) {
			problems.push_back(u"tdesktop."_q + p + u" changed"_q);
		}
		if (TestRegRead(u"Classes\\"_q + p + u"\\shell\\open\\command"_q) != telegram) {
			problems.push_back(p + u":// taken from Telegram Desktop"_q);
		}
		if (TestRegRead(u"Classes\\mzgram."_q + p + u"\\shell\\open\\command"_q) != mzgram
			|| TestRegRead(u"MZGramDesktop\\Capabilities\\UrlAssociations"_q, p) != u"mzgram."_q + p) {
			problems.push_back(u"no own "_q + p);
		}
	}
	if (TestRegRead(u"TelegramDesktop\\Capabilities"_q, u"ApplicationName"_q) != u"Telegram Desktop"_q) {
		problems.push_back(u"Telegram Desktop's entry renamed"_q);
	}
	if (TestRegRead(u"RegisteredApplications"_q, u"MZGram Desktop"_q) != kUrlSchemeTestRoot + u"MZGramDesktop\\Capabilities"_q
		|| TestRegRead(u"MZGramDesktop\\Capabilities"_q, u"ApplicationName"_q) != u"MZGram Desktop"_q) {
		problems.push_back(u"no own Default apps entry"_q);
	}

	TestRegisterMZGram(mzgramExe, true);
	if (TestRegRead(u"Classes\\tg\\shell\\open\\command"_q) != mzgram
		|| TestRegRead(u"Classes\\tdesktop.tg\\shell\\open\\command"_q) != telegram) {
		problems.push_back(u"registertg does not take tg://"_q);
	}

	TestRegClear();
	TestRegWrite(u"Classes\\tg\\shell\\open\\command"_q, QString(), TestOpenCommand(dir.path() + u"/Gone/Telegram.exe"_q));
	TestRegisterMZGram(mzgramExe);
	if (TestRegRead(u"Classes\\tg\\shell\\open\\command"_q) != mzgram
		|| TestRegRead(u"Classes\\ton\\shell\\open\\command"_q) != mzgram) {
		problems.push_back(u"no handler or a gone one stays"_q);
	}
	// Handlers written as REG_EXPAND_SZ or unquoted with spaces
	const auto otherExe = dir.path() + u"/Other App/Other.exe"_q;
	TestTouch(otherExe);
	qputenv("MZGRAM_TEST_URL_SCHEME", QDir::toNativeSeparators(dir.path()).toUtf8());
	const auto expanded = u"\"%MZGRAM_TEST_URL_SCHEME%\\Other App\\Other.exe\" -- \"%1\""_q;
	const auto unquoted = QDir::toNativeSeparators(otherExe) + u" -- \"%1\""_q;
	TestRegClear();
	TestRegWrite(u"Classes\\tg\\shell\\open\\command"_q, QString(), expanded, REG_EXPAND_SZ);
	TestRegWrite(u"Classes\\ton\\shell\\open\\command"_q, QString(), unquoted);
	TestRegisterMZGram(mzgramExe);
	if (TestRegRead(u"Classes\\tg\\shell\\open\\command"_q) == mzgram) {
		problems.push_back(u"a REG_EXPAND_SZ handler taken"_q);
	}
	if (TestRegRead(u"Classes\\ton\\shell\\open\\command"_q) != unquoted) {
		problems.push_back(u"an unquoted handler with spaces taken"_q);
	}

	// The working folder of a -workdir launch
	TestRegClear();
	TestRegisterMZGram(mzgramExe, false, u"-workdir \"C:/data/\""_q);
	const auto workdir = '"' + QDir::toNativeSeparators(mzgramExe) + u"\" -workdir \"C:/data/\" -- \"%1\""_q;
	if (TestRegRead(u"Classes\\mzgram.tg\\shell\\open\\command"_q) != workdir
		|| TestRegRead(u"Classes\\tg\\shell\\open\\command"_q) != workdir) {
		problems.push_back(u"-workdir lost"_q);
	}
	TestRegClear();
	Check(
		problems.isEmpty(),
		"MZGram registers its links apart from Telegram Desktop",
		problems.join(u", "_q).toStdString().c_str());
}

// What MZGram up to 1.0.4 wrote into Telegram Desktop's registration goes
// back to Telegram Desktop, or away when Telegram Desktop is not there.
void TestUrlSchemeCleansUpTelegramKeys() {
	auto dir = QTemporaryDir();
	const auto telegramExe = dir.path() + u"/Telegram/Telegram.exe"_q;
	const auto oldExe = dir.path() + u"/Old/MZGram/MZGram.exe"_q;
	const auto mzgramExe = dir.path() + u"/MZGram/MZGram.exe"_q;
	TestTouch(telegramExe);
	TestTouch(oldExe);
	TestTouch(mzgramExe);
	const auto telegram = TestOpenCommand(telegramExe);
	const auto old = TestOpenCommand(oldExe);
	const auto mzgram = TestOpenCommand(mzgramExe);
	auto problems = QStringList();

	// Telegram Desktop, then MZGram 1.0.4 over it, then Telegram Desktop's
	// handler back with its next version.
	TestRegClear();
	TestRegisterAsTelegram(telegramExe, u"Telegram Desktop"_q, true);
	TestRegisterAsTelegram(oldExe, u"MZGram Desktop"_q, false);
	TestRegisterMZGram(mzgramExe);
	if (TestRegRead(u"Classes\\tdesktop.tg\\shell\\open\\command"_q) != telegram
		|| TestRegRead(u"Classes\\tdesktop.ton\\shell\\open\\command"_q) != telegram) {
		problems.push_back(u"Telegram Desktop's classes still open MZGram"_q);
	}
	if (TestRegRead(u"TelegramDesktop\\Capabilities"_q, u"ApplicationName"_q) != u"Telegram Desktop"_q
		|| TestRegRead(u"TelegramDesktop\\Capabilities"_q, u"ApplicationDescription"_q) != u"Telegram Desktop"_q) {
		problems.push_back(u"Telegram Desktop's entry still MZGram"_q);
	}
	if (TestRegRead(u"RegisteredApplications"_q, u"MZGram Desktop"_q) != kUrlSchemeTestRoot + u"MZGramDesktop\\Capabilities"_q) {
		problems.push_back(u"MZGram Desktop still on Telegram Desktop's entry"_q);
	}

	// Telegram Desktop, then MZGram 1.0.4 over all of it: the path of
	// Telegram Desktop is not known, its classes wait for its next version.
	TestRegClear();
	TestRegisterAsTelegram(telegramExe, u"Telegram Desktop"_q, true);
	TestRegisterAsTelegram(oldExe, u"MZGram Desktop"_q, true);
	TestRegisterMZGram(mzgramExe);
	if (TestRegRead(u"Classes\\tdesktop.tg\\shell\\open\\command"_q) != old
		|| TestRegRead(u"TelegramDesktop\\Capabilities"_q, u"ApplicationName"_q) != u"Telegram Desktop"_q
		|| TestRegRead(u"Classes\\tg\\shell\\open\\command"_q) != mzgram) {
		problems.push_back(u"Telegram Desktop's keys over 1.0.4 handled wrong"_q);
	}

	// MZGram 1.0.4 alone.
	TestRegClear();
	TestRegisterAsTelegram(oldExe, u"MZGram Desktop"_q, true);
	TestRegisterMZGram(mzgramExe);
	if (TestRegExists(u"Classes\\tdesktop.tg"_q)
		|| TestRegExists(u"Classes\\tdesktop.tonsite"_q)
		|| TestRegExists(u"TelegramDesktop"_q)) {
		problems.push_back(u"the keys of 1.0.4 stay without Telegram Desktop"_q);
	}
	if (TestRegRead(u"Classes\\tg\\shell\\open\\command"_q) != mzgram
		|| TestRegRead(u"Classes\\mzgram.tg\\shell\\open\\command"_q) != mzgram) {
		problems.push_back(u"tg:// does not open this MZGram"_q);
	}

	// MZGram 1.0.4 without Telegram Desktop, another app took tg:// since:
	// Telegram Desktop's class goes, it never opens the other app.
	const auto otherExe = dir.path() + u"/Other/Other.exe"_q;
	TestTouch(otherExe);
	const auto other = TestOpenCommand(otherExe);
	TestRegClear();
	TestRegisterAsTelegram(oldExe, u"MZGram Desktop"_q, true);
	TestRegWrite(u"Classes\\tg\\shell\\open\\command"_q, QString(), other);
	TestRegisterMZGram(mzgramExe);
	if (TestRegExists(u"Classes\\tdesktop.tg"_q)
		|| TestRegRead(u"Classes\\tg\\shell\\open\\command"_q) != other) {
		problems.push_back(u"Telegram Desktop's class opens another app"_q);
	}

	// Telegram Desktop from its installer, MZGram 1.0.4 over all of it:
	// Telegram.exe is found in the installer's folder.
	TestRegClear();
	TestRegisterAsTelegram(telegramExe, u"Telegram Desktop"_q, true);
	TestRegisterTelegramInstaller(telegramExe);
	TestRegisterAsTelegram(oldExe, u"MZGram Desktop"_q, true);
	TestRegisterMZGram(mzgramExe);
	if (TestRegRead(u"Classes\\tdesktop.tg\\shell\\open\\command"_q) != telegram
		|| TestRegRead(u"Classes\\tdesktop.ton\\shell\\open\\command"_q) != telegram
		|| TestRegRead(u"Classes\\tg\\shell\\open\\command"_q) != telegram
		|| TestRegRead(u"Classes\\tonsite\\shell\\open\\command"_q) != telegram) {
		problems.push_back(u"Telegram Desktop from its installer not given back"_q);
	}

	// Telegram Desktop with its own class, tg:// taken by MZGram 1.0.0
	// from a zip in Temp: tg:// goes back to Telegram Desktop.
	TestRegClear();
	TestRegisterAsTelegram(telegramExe, u"Telegram Desktop"_q, false);
	TestRegWrite(u"Classes\\tg\\shell\\open\\command"_q, QString(), old);
	TestRegisterMZGram(mzgramExe);
	if (TestRegRead(u"Classes\\tg\\shell\\open\\command"_q) != telegram) {
		problems.push_back(u"tg:// of an old MZGram not given back"_q);
	}

	// registertg is kept: the next version does not give tg:// back.
	TestRegisterMZGram(mzgramExe, true);
	TestRegisterMZGram(mzgramExe);
	if (TestRegRead(u"Classes\\tg\\shell\\open\\command"_q) != mzgram) {
		problems.push_back(u"registertg undone by the next version"_q);
	}

	// Telegram Desktop not found at first, then its next version writes its
	// class again: tg:// goes back to it then.
	TestRegClear();
	TestRegisterAsTelegram(telegramExe, u"Telegram Desktop"_q, true);
	TestRegisterAsTelegram(oldExe, u"MZGram Desktop"_q, true);
	TestRegisterMZGram(mzgramExe);
	TestRegisterAsTelegram(telegramExe, u"Telegram Desktop"_q, false);
	TestRegisterMZGram(mzgramExe);
	if (TestRegRead(u"Classes\\tg\\shell\\open\\command"_q) != telegram) {
		problems.push_back(u"tg:// not given back once Telegram Desktop is found"_q);
	}
	TestRegClear();
	Check(
		problems.isEmpty(),
		"MZGram gives Telegram Desktop's registration back",
		problems.join(u", "_q).toStdString().c_str());
}

#endif // _WIN32

// The app registers its links with these rules on every platform.
void TestUrlSchemeIsWired() {
	const auto read = [](const QString &path) {
		auto file = QFile(QString::fromUtf8(MZGRAM_SOURCE_DIR) + path);
		return file.open(QIODevice::ReadOnly)
			? QString::fromUtf8(file.readAll())
			: QString();
	};
	const auto application = read(u"/core/application.cpp"_q);
	const auto codes = read(u"/settings/settings_codes.cpp"_q);
	auto missing = QStringList();
	for (const auto &call : {
			u"MZGram::RegisterUrlSchemes({"_q,
			u"if (!force && !MZGram::MayTakeUrlScheme("_q,
			u"MZGram::DefaultUrlSchemeCommand(scheme.protocol),"_q,
			u"MZGram::HandlerExecutableExists)) {"_q,
			u"MZGram::OfferForUrlScheme({"_q,
		}) {
		if (!application.contains(call)) {
			missing.push_back(call);
		}
	}
	if (application.contains(u".shortAppName = u\"tdesktop\"_q"_q)) {
		missing.push_back(u"Telegram Desktop's names"_q);
	}
	if (!codes.contains(u"Core::Application::RegisterUrlScheme(true);"_q)) {
		missing.push_back(u"registertg"_q);
	}
	Check(
		missing.isEmpty(),
		"the app registers its links with MZGram's names",
		missing.join(u", "_q).toStdString().c_str());
}

// "Ask AI" (mzgram_ai_rules.h): the five sites, what goes into their chat
// and where the window may go.
void TestAiProviders() {
	using namespace MZGram::Ai;
	auto problems = QStringList();
	const auto &providers = Providers();
	const auto expected = std::vector<std::tuple<Provider, const char*, const char*, const char*>>{
		{ Provider::Gemini, "gemini", "Gemini", "https://gemini.google.com/app" },
		{ Provider::Claude, "claude", "Claude", "https://claude.ai/new" },
		{ Provider::ChatGpt, "chatgpt", "ChatGPT", "https://chatgpt.com/" },
		{ Provider::DeepSeek, "deepseek", "DeepSeek", "https://chat.deepseek.com/" },
		{ Provider::Grok, "grok", "Grok", "https://grok.com/" },
	};
	if (providers.size() != expected.size()) {
		problems.push_back(u"not the five sites"_q);
	} else {
		for (auto i = 0; i != int(expected.size()); ++i) {
			const auto &[id, key, name, url] = expected[i];
			const auto &info = providers[i];
			const auto label = QString::fromLatin1(key);
			if (info.id != id
				|| QString::fromLatin1(info.key) != label
				|| QString::fromLatin1(info.name) != QString::fromLatin1(name)) {
				problems.push_back(label + u": id, key or name"_q);
			}
			if (QString::fromLatin1(info.startUrl) != QString::fromLatin1(url)) {
				problems.push_back(label + u": start address"_q);
			}
			if (&Info(id) != &info) {
				problems.push_back(label + u": Info"_q);
			}
			if (ProviderByKey(label) != id) {
				problems.push_back(label + u": by key"_q);
			}
			// No text in the address: no site only fills the field from it
			const auto start = QUrl(QString::fromLatin1(info.startUrl));
			if (start.hasQuery() || start.scheme() != u"https"_q) {
				problems.push_back(label + u": a query or not https"_q);
			}
			if (NewWindowTarget(id, QString::fromLatin1(info.startUrl)) != NewWindow::Here) {
				problems.push_back(label + u": its own site leaves the window"_q);
			}
			if (info.inputSelectors.empty()) {
				problems.push_back(label + u": no input field"_q);
			}
			if (info.prefill != Prefill::Script || info.model != ModelChoice::OnSite) {
				problems.push_back(label + u": a prefill or model nobody checked"_q);
			}
		}
	}
	if (ProviderByKey(u"bard"_q) || ProviderByKey(QString())) {
		problems.push_back(u"an unknown key is a site"_q);
	}
	Check(problems.isEmpty(), "ai: Gemini, Claude, ChatGPT, DeepSeek and Grok, each with its site and input field", problems.join(u", "_q).toStdString().c_str());
}

// Settings > MZGram > AI: the default site is kept.
void TestAiDefaultProvider() {
	using namespace MZGram::Ai;
	auto problems = QStringList();
	for (const auto provider : { Provider::Claude, Provider::Grok, Provider::ChatGpt, Provider::DeepSeek, Provider::Gemini }) {
		SetDefaultProvider(provider);
		if (DefaultProvider() != provider) {
			problems.push_back(QString::number(int(provider)));
		}
	}
	Check(problems.isEmpty(), "ai: the default site is kept", problems.join(u", "_q).toStdString().c_str());
}

// The prompt, an empty line, the message.
void TestAiComposeText() {
	using namespace MZGram::Ai;
	auto problems = QStringList();
	const auto expect = [&](const QString &prompt, const QString &message, const QString &result) {
		const auto composed = ComposeText(prompt, message);
		if (composed != result) {
			problems.push_back(u"\""_q + prompt + u"\" + \""_q + message + u"\" = \""_q + composed + '"');
		}
	};
	expect(QString(), u"Hello"_q, u"Hello"_q);
	expect(u"Translate to English"_q, QString::fromUtf8("Привіт"), QString::fromUtf8("Translate to English\n\nПривіт"));
	expect(u"  Summarize \r\n"_q, u" line1\r\nline2 "_q, u"Summarize\n\nline1\nline2"_q);
	expect(u"Explain"_q, u"  "_q, u"Explain"_q);
	expect(QString(), QString(), QString());
	Check(problems.isEmpty(), "ai: the prompt and the message", problems.join(u", "_q).toStdString().c_str());
}

// Any text stays one string literal of the script.
void TestAiScriptString() {
	using namespace MZGram::Ai;
	auto problems = QStringList();
	const auto samples = {
		u"He said \"hi\" \\ 'yes'"_q,
		u"</script><script>alert(1)</script>"_q,
		u"line1\nline2\r\n\tend"_q,
		QString(QString::fromUtf8("Привіт 👋 ") + QChar(0x2028) + QChar(0x2029) + QChar(0)),
		u"${x}`'&<>"_q,
		QString(),
	};
	for (const auto &sample : samples) {
		const auto literal = ScriptString(sample);
		auto ascii = !literal.isEmpty();
		for (const auto byte : literal) {
			if (uchar(byte) >= 0x80 || uchar(byte) < 0x20) {
				ascii = false;
			}
		}
		if (!ascii || !literal.startsWith('"') || !literal.endsWith('"')) {
			problems.push_back(sample + u": not one ASCII literal"_q);
			continue;
		}
		const auto inner = literal.mid(1, literal.size() - 2);
		for (const auto bad : { '"', '\'', '<', '>', '&', '\n', '\r' }) {
			if (inner.contains(bad)) {
				problems.push_back(sample + u": a raw "_q + QChar(bad));
			}
		}
		const auto parsed = QJsonDocument::fromJson("[" + literal + "]");
		if (!parsed.isArray() || parsed.array().at(0).toString() != sample) {
			problems.push_back(sample + u": another text"_q);
		}
	}
	Check(problems.isEmpty(), "ai: any text is one escaped string of the script", problems.join(u", "_q).toStdString().c_str());
}

// The script fills the field and never sends.
void TestAiInsertScript() {
	using namespace MZGram::Ai;
	auto problems = QStringList();
	const auto text = u"Line \"one\"\n</script>"_q;
	auto scripts = QSet<QByteArray>();
	for (const auto &info : Providers()) {
		const auto label = QString::fromLatin1(info.key);
		const auto script = InsertScript(info.id, text);
		scripts.insert(script);
		if (!script.contains(ScriptString(text))) {
			problems.push_back(label + u": not the escaped text"_q);
		}
		if (script.contains("</script>") || script.contains("Line \"one\"")) {
			problems.push_back(label + u": the raw text"_q);
		}
		for (const auto selector : info.inputSelectors) {
			if (!script.contains(ScriptString(QString::fromLatin1(selector)))) {
				problems.push_back(label + u": no selector "_q + QString::fromLatin1(selector));
			}
		}
		if (!script.contains("window.external.invoke")
			|| !script.contains("inserted")
			|| !script.contains("no_field")) {
			problems.push_back(label + u": does not say what happened"_q);
		}
		for (const auto sends : { "click(", "submit(", "requestSubmit", "KeyboardEvent", "keydown", "keypress", "keyup", "Enter" }) {
			if (script.contains(sends)) {
				problems.push_back(label + u": "_q + QString::fromLatin1(sends));
			}
		}
	}
	if (scripts.size() != 5) {
		problems.push_back(u"not a script per site"_q);
	}
	Check(problems.isEmpty(), "ai: the script fills the input field and never sends", problems.join(u", "_q).toStdString().c_str());
}

void TestAiStatus() {
	using namespace MZGram::Ai;
	Check(ParseStatus("{\"mzgram_ai\":\"inserted\"}") == Status::Inserted
		&& ParseStatus("{\"mzgram_ai\":\"no_field\"}") == Status::NoField
		&& ParseStatus("{\"mzgram_ai\":\"sent\"}") == Status::None
		&& ParseStatus("{}") == Status::None
		&& ParseStatus("inserted") == Status::None
		&& ParseStatus(QByteArray()) == Status::None,
		"ai: what the script says",
		"");
}

// Only https in the window; the site and the sign-in pages stay in it.
void TestAiNavigation() {
	using namespace MZGram::Ai;
	auto problems = QStringList();
	for (const auto &[url, allowed] : std::vector<std::pair<QString, bool>>{
		{ u"https://claude.ai/login"_q, true },
		{ u"https://accounts.google.com/v3/signin"_q, true },
		{ u"about:blank"_q, true },
		{ u"http://claude.ai/"_q, false },
		{ u"javascript:alert(1)"_q, false },
		{ u"file:///C:/Users"_q, false },
		{ u"data:text/html,x"_q, false },
		{ QString(), false },
	}) {
		if (AllowedNavigation(url) != allowed) {
			problems.push_back(url);
		}
	}
	using Target = NewWindow;
	for (const auto &[provider, url, target] : std::vector<std::tuple<Provider, QString, Target>>{
		{ Provider::Gemini, u"https://accounts.google.com/signin"_q, Target::Here },
		{ Provider::Claude, u"https://claude.ai/chat/1"_q, Target::Here },
		{ Provider::ChatGpt, u"https://auth.openai.com/log-in"_q, Target::Here },
		{ Provider::ChatGpt, u"https://login.microsoftonline.com/common"_q, Target::Here },
		{ Provider::Grok, u"https://accounts.x.ai/sign-in"_q, Target::Here },
		{ Provider::DeepSeek, u"https://chat.deepseek.com/sign_in"_q, Target::Here },
		{ Provider::Claude, u"https://appleid.apple.com/auth"_q, Target::Here },
		{ Provider::Claude, u"https://en.wikipedia.org/wiki/Kyiv"_q, Target::Browser },
		{ Provider::Gemini, u"https://claude.ai/"_q, Target::Browser },
		{ Provider::ChatGpt, u"https://chatgpt.com.example.org/"_q, Target::Browser },
		{ Provider::ChatGpt, u"https://evilchatgpt.com/"_q, Target::Browser },
		{ Provider::Claude, u"https://claude.ai@example.org/"_q, Target::Browser },
		{ Provider::Claude, u"http://claude.ai/"_q, Target::Refuse },
		{ Provider::Claude, u"javascript:alert(1)"_q, Target::Refuse },
		{ Provider::Grok, u"data:text/html,x"_q, Target::Refuse },
		{ Provider::Grok, u"file:///etc/passwd"_q, Target::Refuse },
	}) {
		if (NewWindowTarget(provider, url) != target) {
			problems.push_back(u"new window "_q + url);
		}
	}
	Check(problems.isEmpty(), "ai: the window goes only to https, the site and its sign-in stay in it", problems.join(u", "_q).toStdString().c_str());
}

// Every text of "Ask AI" is in the table (and so, by
// TestEveryPhraseInEveryLanguage, in the twelve languages).
void TestAiTexts() {
	auto keys = QSet<QString>();
	for (const auto &phrase : MZGram::Phrases()) {
		keys.insert(QString::fromUtf8(phrase.key));
	}
	auto missing = QStringList();
	for (const auto key : {
		"section_ai",
		"ai_show_action",
		"ai_default_provider",
		"ai_sign_out",
		"ai_sign_out_confirm",
		"ai_signed_out",
		"ai_info",
		"ai_ask",
		"ai_message",
		"ai_prompt",
		"ai_provider",
		"ai_model_on_site",
		"ai_open",
		"ai_privacy_title",
		"ai_privacy_text",
		"ai_continue",
		"ai_attachments",
		"ai_left_out",
		"ai_left_over_limit",
		"ai_left_too_large",
		"ai_left_archives",
		"ai_left_media",
		"ai_left_other",
		"ai_status_downloading",
		"ai_status_attached",
		"ai_status_no_attach",
		"ai_save_files",
		"ai_files_saved",
		"ai_warning_files",
		"ai_files_title",
		"ai_files_hint",
		"ai_files_add",
		"ai_files_other",
		"ai_files_photos_only",
		"ai_files_downloading",
		"ai_status_press_add",
		"ai_status_one_by_one",
		"ai_menu_buttons",
		"ai_menu_buttons_info",
		"section_other",
		"hide_rows_title",
		"hide_rows_info",
		"unblock_files",
		"unblock_files_confirm",
		"unblock_files_done",
		"unblock_files_denied",
		"unblock_files_info",
		"show_copy_photo",
		"photo_copied",
		"show_delete_downloaded",
		"show_forward_no_quote",
		"message_menu_more_info",
		"downloaded_file_deleted",
		"delete_downloaded_confirm",
		"delete_downloaded_confirm_path",
		"mzgram_language_telegram",
		"ai_status_opening",
		"ai_status_inserted",
		"ai_status_no_field",
		"ai_insert",
		"ai_copy",
		"ai_copied",
		"ai_no_webview",
	}) {
		if (!keys.contains(QString::fromLatin1(key))) {
			missing.push_back(QString::fromLatin1(key));
		}
	}
	// Said once in the warning, not on every box
	for (const auto gone : { "ai_privacy_note", "ai_model", "settings_topics_info" }) {
		if (keys.contains(QString::fromLatin1(gone))) {
			missing.push_back(QString::fromLatin1(gone) + u" is still there"_q);
		}
	}
	if (!MZGram::Translate("ai_privacy_text", false).contains(u"attachments"_q)
		|| MZGram::Translate("ai_info", false).contains(u"nothing is sent"_q)) {
		missing.push_back(u"the warning or the note"_q);
	}
	Check(missing.isEmpty(), "ai: every text is in the string table", missing.join(u", "_q).toStdString().c_str());
}

// The menu item, the window with its own profile, the warning, the test
// hook only in test builds and its run in the Windows CI.
void TestAiIsWired() {
	auto problems = QStringList();
	const auto ai = ReadSource("mzgram/mzgram_ai.cpp");
	if (ai.isEmpty()) {
		problems.push_back(u"no mzgram_ai.cpp"_q);
	}
	for (const auto needed : {
		"Webview::Window",
		"kStorageFolder",
		"kOptionAiStorageToken",
		"GenerateStorageToken",
		"removeRecursively",
		"InsertScript(",
		"ParseStatus(",
		"NewWindowTarget(",
		"AllowedNavigation(",
		"kOptionAiWarned",
		"\"ai_privacy_text\"",
		"\"ai_model_on_site\"",
	}) {
		if (!ai.contains(QString::fromLatin1(needed))) {
			problems.push_back(u"mzgram_ai.cpp: no "_q + QString::fromLatin1(needed));
		}
	}
	// Never one of Telegram's own web profiles
	for (const auto telegram : { "resolveStorageId", "TonSiteStorageId", "wvproxy" }) {
		if (ai.contains(QString::fromLatin1(telegram))) {
			problems.push_back(u"mzgram_ai.cpp: "_q + QString::fromLatin1(telegram));
		}
	}
	const auto guard = ai.indexOf(u"#ifdef MZGRAM_TEST_HOOKS"_q);
	const auto hook = ai.indexOf(u"MZGRAM_TEST_AI"_q);
	if (guard < 0 || hook < guard || ai.indexOf(u"#endif // MZGRAM_TEST_HOOKS"_q, guard) < ai.lastIndexOf(u"MZGRAM_TEST_AI"_q)) {
		problems.push_back(u"the test hook is not behind MZGRAM_TEST_HOOKS"_q);
	}
	// The menu item is one of the MZGram items of a message, with the copy
	// restriction of the menu (TestMessageMenuItems checks both menus)
	if (!ReadSource("mzgram/mzgram_context_actions.cpp").contains(u"Ai::AddAskAiAction(menu, item, controller, copyRestricted)"_q)) {
		problems.push_back(u"no Ask AI in the message items"_q);
	}
	// The warning once, and no note on every box
	if (!ai.contains(u"if (OptionAiWarned.value()) {"_q) || ai.contains(u"ai_privacy_note"_q)) {
		problems.push_back(u"the warning is not once"_q);
	}
	// The files go only by the site's own button for adding files and
	// MZGram's chooser: nothing is put into the page by itself
	for (const auto needed : {
			"raw->init(PickerHookScript());",
			"ParsePick(message)",
			"ParseGiven(message)",
			"GiveFiles(checked, pick.multiple)",
			"AcceptsFile(pick.accept, file.name, file.mime)",
			"FileChunkScript(",
			"_webview->eval(GiveFilesScript());",
			"FileDialog::GetOpenPaths",
			"Tr(\"ai_files_other\")",
			"TrNow(\"ai_files_title\").arg(Name(_provider))",
			"TrNow(\"ai_status_press_add\")",
			"TrNow(\"ai_status_one_by_one\")",
			"TrNow(\"ai_warning_files\")",
			"widget->hide();",
			"new Ui::Checkbox" }) {
		if (!ai.contains(QString::fromLatin1(needed))
			&& !(QByteArray(needed) == "new Ui::Checkbox"
				&& ai.contains(u"Ui::CreateChild<Ui::Checkbox>("_q))) {
			problems.push_back(u"the chooser: no "_q + QString::fromLatin1(needed));
		}
	}
	for (const auto never : { "AttachScript", "ParseAttach", "ClipboardEvent", "SendInput", "QClipboard::setMimeData", "setMimeData(" }) {
		if (ai.contains(QString::fromLatin1(never))) {
			problems.push_back(u"the files by themselves: "_q + QString::fromLatin1(never));
		}
	}
	// The files given by the chooser are what the attachments are: at most
	// kMaxAttachments, thumbnails only from small pictures
	if (!ai.contains(u"kSmallPicture = 4 * 1024 * 1024"_q)) {
		problems.push_back(u"the thumbnails decode big pictures"_q);
	}
	if (!ReadSource("core/application.cpp").contains(u"MZGram::Ai::StartTestHook()"_q)) {
		problems.push_back(u"the test hook is never started"_q);
	}
	const auto cmake = ReadSource("../CMakeLists.txt");
	const auto hooks = cmake.indexOf(u"if (MZGRAM_TEST_HOOKS)"_q);
	if (hooks < 0 || !cmake.mid(hooks, 400).contains(u"mzgram/mzgram_ai.cpp"_q)) {
		problems.push_back(u"CMake: mzgram_ai.cpp without MZGRAM_TEST_HOOKS"_q);
	}
	if (!ReadSource("../../.github/workflows/mzgram-windows.yml").contains(u"mzgram_ai_window_test.ps1"_q)) {
		problems.push_back(u"the Windows CI does not open the AI window"_q);
	}
	Check(problems.isEmpty(), "ai: menu item, own profile, warning and the window test are wired", problems.join(u", "_q).toStdString().c_str());
}


// The photos and files that go with "Ask AI": what each one is.
void TestAiAttachmentKinds() {
	using namespace MZGram::Ai;
	auto problems = QStringList();
	const auto expect = [&](const char *name, const char *mime, AttachmentKind kind) {
		if (ClassifyFile(QString::fromUtf8(name), QString::fromLatin1(mime)) != kind) {
			problems.push_back(QString::fromUtf8(name) + u" "_q + QString::fromLatin1(mime));
		}
	};
	using Kind = AttachmentKind;
	// Pictures sent as files are photos
	expect("scan.JPG", "image/jpeg", Kind::Photo);
	expect("chart.png", "", Kind::Photo);
	expect("sticker.webp", "image/webp", Kind::Photo);
	expect("photo", "image/png", Kind::Photo);
	// Documents an AI reads
	for (const auto name : {
			"README", "README.md", "notes.txt", "data.csv", "config.json",
			"feed.xml", "server.log", "main.cpp", "app.py", "Main.kt", "doc.pdf",
			"letter.doc", "letter.docx", "table.xls", "table.xlsx", "slides.ppt",
			"slides.pptx", "text.rtf", "text.odt", "sheet.ods", "show.odp",
			"Makefile", "Dockerfile", "query.sql" }) {
		expect(name, "", Kind::File);
	}
	expect("report", "application/pdf", Kind::File);
	expect("unknown.bin", "text/plain", Kind::File);
	expect("sheet", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", Kind::File);
	// Never: archives, packages, media
	for (const auto name : {
			"backup.zip", "backup.rar", "backup.7z", "backup.tar", "backup.tar.gz",
			"backup.tgz", "backup.bz2", "backup.xz", "app.apk", "app.jar", "disk.iso" }) {
		expect(name, "", Kind::Archive);
	}
	expect("download", "application/zip", Kind::Archive);
	expect("download", "application/vnd.android.package-archive", Kind::Archive);
	expect("clip.mp4", "video/mp4", Kind::Media);
	expect("voice.ogg", "audio/ogg", Kind::Media);
	expect("song.mp3", "", Kind::Media);
	expect("funny.gif", "image/gif", Kind::Media);
	expect("sticker.tgs", "application/x-tgsticker", Kind::Media);
	expect("setup.exe", "application/x-msdownload", Kind::Unsupported);
	expect("photo.heic", "image/heic", Kind::Unsupported);
	Check(problems.isEmpty(), "ai: photos, documents, archives and media sorted apart", problems.join(u", "_q).toStdString().c_str());
}

// At most 10 attachments, none over 30 MB, and what is left out is counted.
void TestAiChooseAttachments() {
	using namespace MZGram::Ai;
	using Kind = AttachmentKind;
	auto problems = QStringList();
	auto list = std::vector<AttachmentCandidate>();
	for (auto i = 0; i != 8; ++i) {
		list.push_back({ Kind::Photo, 1000 });
	}
	list.push_back({ Kind::Archive, 1000 });
	list.push_back({ Kind::File, kMaxAttachmentSize + 1 });
	list.push_back({ Kind::Media, 1000 });
	list.push_back({ Kind::File, 2000 });
	list.push_back({ Kind::Unsupported, 1000 });
	list.push_back({ Kind::Photo, kMaxAttachmentSize });
	list.push_back({ Kind::File, 3000 });
	list.push_back({ Kind::Photo, 4000 });
	const auto choice = ChooseAttachments(list);
	const auto chosen = std::vector<int>{ 0, 1, 2, 3, 4, 5, 6, 7, 11, 13 };
	if (choice.chosen != chosen) {
		problems.push_back(u"chosen"_q);
	}
	if (choice.overLimit != 2) {
		problems.push_back(u"over the limit: %1"_q.arg(choice.overLimit));
	}
	if (choice.tooLarge != 1 || choice.archives != 1 || choice.media != 1 || choice.unsupported != 1) {
		problems.push_back(u"left out counts"_q);
	}
	if (kMaxAttachments != 10) {
		problems.push_back(u"the limit is not 10"_q);
	}
	if (!ChooseAttachments({}).chosen.empty()) {
		problems.push_back(u"nothing gives something"_q);
	}
	Check(problems.isEmpty(), "ai: at most 10 attachments, the rest counted by reason", problems.join(u", "_q).toStdString().c_str());
}

// The site's button for adding files opens MZGram's chooser in place of the
// browser's dialog; the chosen files go into the page in pieces and then to
// that input. Nothing presses a key or a button, nothing is sent.
void TestAiFileScripts() {
	using namespace MZGram::Ai;
	auto problems = QStringList();
	const auto start = QString::fromLatin1(FileStartScript(
		3,
		QString::fromUtf8("\xd0\xb7\xd0\xb2\xd1\x96\xd1\x82 \"q\" </script>.pdf"),
		u"application/pdf"_q));
	if (!start.contains(u"__mzgramAiFiles"_q)
		|| !start.contains(u"[3]"_q)
		|| !start.contains(QString::fromLatin1(ScriptString(QString::fromUtf8(
			"\xd0\xb7\xd0\xb2\xd1\x96\xd1\x82 \"q\" </script>.pdf"))))
		|| start.contains(u"</script>"_q)) {
		problems.push_back(u"start: "_q + start);
	}
	const auto bytes = QByteArray("\x00\x01\xff text \"'<>", 13);
	const auto chunk = QString::fromLatin1(FileChunkScript(3, bytes));
	if (!chunk.contains(QString::fromLatin1(bytes.toBase64()))
		|| !chunk.contains(u"[3].parts.push("_q)) {
		problems.push_back(u"chunk: "_q + chunk);
	}
	const auto never = {
		"submit", "keydown", "KeyboardEvent", "Enter", "fetch(",
		"XMLHttpRequest", "ClipboardEvent", "clipboard", "requestSubmit",
	};
	const auto hook = QString::fromLatin1(PickerHookScript());
	for (const auto needed : {
			"HTMLInputElement.prototype.click",
			"HTMLInputElement.prototype.showPicker",
			"addEventListener('click'",
			"node.control",
			"e.preventDefault()",
			"mzgram_ai: 'pick'",
			"multiple: !!input.multiple",
			"accept: input.accept",
			"window.__mzgramAiPick = input",
			"window.external.invoke(" }) {
		if (!hook.contains(QString::fromLatin1(needed))) {
			problems.push_back(u"hook: no "_q + QString::fromLatin1(needed));
		}
	}
	for (const auto bad : never) {
		if (hook.contains(QString::fromLatin1(bad))) {
			problems.push_back(u"hook: "_q + QString::fromLatin1(bad));
		}
	}
	if (hook.contains(u"dispatchEvent"_q)) {
		problems.push_back(u"hook: makes events"_q);
	}
	const auto give = QString::fromLatin1(GiveFilesScript());
	for (const auto needed : {
			"window.__mzgramAiPick",
			"new DataTransfer()",
			"input.files = data.files",
			"new Event('change'",
			"new Event('input'",
			"mzgram_ai: 'given'",
			"atob(" }) {
		if (!give.contains(QString::fromLatin1(needed))) {
			problems.push_back(u"give: no "_q + QString::fromLatin1(needed));
		}
	}
	for (const auto bad : never) {
		if (give.contains(QString::fromLatin1(bad))) {
			problems.push_back(u"give: "_q + QString::fromLatin1(bad));
		}
	}
	if (give.contains(u"click("_q)) {
		problems.push_back(u"give: clicks"_q);
	}
	const auto cancel = QString::fromLatin1(CancelPickScript());
	if (!cancel.contains(u"'cancel'"_q) || cancel.contains(u"click("_q)) {
		problems.push_back(u"cancel: "_q + cancel);
	}
	if (kChunkSize > 1024 * 1024) {
		problems.push_back(u"pieces too large for one script"_q);
	}
	Check(problems.isEmpty(), "ai: the site's button opens MZGram's chooser, the files go in pieces to that input, never sent", problems.join(u", "_q).toStdString().c_str());
}

// All the checked files at once to an input that takes several; to one
// that takes one file, one at a press of the site's button. The input's
// accept list decides which files it takes.
void TestAiGiveFiles() {
	using namespace MZGram::Ai;
	auto problems = QStringList();
	const auto all = GiveFiles({ 3, 1, 4 }, true);
	if (all.now != std::vector<int>{ 3, 1, 4 } || !all.later.empty()) {
		problems.push_back(u"several at once"_q);
	}
	const auto one = GiveFiles({ 3, 1, 4 }, false);
	if (one.now != std::vector<int>{ 3 } || one.later != std::vector<int>{ 1, 4 }) {
		problems.push_back(u"one at a time"_q);
	}
	const auto none = GiveFiles({}, false);
	if (!none.now.empty() || !none.later.empty()) {
		problems.push_back(u"none"_q);
	}
	struct Case {
		const char *accept;
		const char *name;
		const char *mime;
		bool takes;
	};
	for (const auto &c : {
			Case{ "", "notes.txt", "text/plain", true },
			Case{ "*/*", "a.zip", "application/zip", true },
			Case{ "image/*", "pixel.png", "image/png", true },
			Case{ "image/*", "a.pdf", "application/pdf", false },
			Case{ "image/png, image/jpeg", "a.jpg", "image/jpeg", true },
			Case{ "image/png", "a.jpg", "image/jpeg", false },
			Case{ ".pdf, .TXT", "Notes.txt", "", true },
			Case{ ".pdf", "notes.txt", "text/plain", false },
			Case{ "application/pdf", "a.pdf", "application/pdf", true },
			Case{ "image/*", "file", "", true },
			Case{ " , ", "notes.txt", "text/plain", true } }) {
		if (AcceptsFile(
				QString::fromLatin1(c.accept),
				QString::fromLatin1(c.name),
				QString::fromLatin1(c.mime)) != c.takes) {
			problems.push_back(u"accept \"%1\" for %2"_q
				.arg(QString::fromLatin1(c.accept))
				.arg(QString::fromLatin1(c.name)));
		}
	}
	Check(problems.isEmpty(), "ai: the checked files all at once, or one at a time, by the input's accept list", problems.join(u", "_q).toStdString().c_str());
}

void TestAiParsePick() {
	using namespace MZGram::Ai;
	auto problems = QStringList();
	const auto several = ParsePick("{\"mzgram_ai\":\"pick\",\"multiple\":true,\"accept\":\"image/*,.pdf\"}");
	if (!several || !several->multiple || several->accept != u"image/*,.pdf"_q) {
		problems.push_back(u"several"_q);
	}
	const auto one = ParsePick("{\"mzgram_ai\":\"pick\",\"multiple\":false,\"accept\":\"\"}");
	if (!one || one->multiple || !one->accept.isEmpty()) {
		problems.push_back(u"one"_q);
	}
	const auto given = ParseGiven("{\"mzgram_ai\":\"given\",\"count\":2}");
	if (!given || *given != 2) {
		problems.push_back(u"given"_q);
	}
	for (const auto other : { "{\"mzgram_ai\":\"inserted\"}", "", "[1]", "{\"other\":1}", "{\"mzgram_ai\":\"attached\",\"count\":3}" }) {
		if (ParsePick(QByteArray(other)) || ParseGiven(QByteArray(other))) {
			problems.push_back(QString::fromLatin1(other));
		}
	}
	if (ParseGiven("{\"mzgram_ai\":\"pick\",\"multiple\":true}") || ParsePick("{\"mzgram_ai\":\"given\",\"count\":1}")) {
		problems.push_back(u"pick and given mixed"_q);
	}
	if (ParseStatus("{\"mzgram_ai\":\"pick\",\"multiple\":true}") != Status::None
		|| ParseStatus("{\"mzgram_ai\":\"given\",\"count\":2}") != Status::None) {
		problems.push_back(u"a file message is a text status"_q);
	}
	Check(problems.isEmpty(), "ai: what the chooser scripts say", problems.join(u", "_q).toStdString().c_str());
}

// Settings > MZGram > AI: a main menu button for each site, off by default.
void TestAiMenuButtons() {
	using namespace MZGram::Ai;
	auto problems = QStringList();
	for (const auto &info : Providers()) {
		const auto label = QString::fromLatin1(info.key);
		if (MenuButtonOption(info.id) != u"mzgram-ai-menu-"_q + label) {
			problems.push_back(label + u": option id"_q);
		}
		if (MenuButton(info.id)) {
			problems.push_back(label + u": on by default"_q);
		}
		SetMenuButton(info.id, true);
		if (!MenuButton(info.id)) {
			problems.push_back(label + u": not kept"_q);
		}
		SetMenuButton(info.id, false);
	}
	if (!ReadSource("window/window_main_menu.cpp").contains(u"MZGram::Ai::AddMainMenuButtons(_menu, controller)"_q)) {
		problems.push_back(u"not in the main menu"_q);
	}
	const auto ai = ReadSource("mzgram/mzgram_ai.cpp");
	const auto buttons = ai.indexOf(u"void AddMainMenuButtons("_q);
	if (buttons < 0
		|| !ai.mid(buttons, 1500).contains(u"MenuButtonOption(provider)"_q)
		|| !ai.mid(buttons, 1500).contains(u"OpenSite(provider)"_q)) {
		problems.push_back(u"the buttons do not follow the switches"_q);
	}
	// The site alone: no text leaves Telegram, so no warning
	const auto site = ai.indexOf(u"void OpenSite(Provider provider) {"_q);
	if (site < 0 || ai.mid(site, 200).contains(u"OptionAiWarned"_q)) {
		problems.push_back(u"OpenSite"_q);
	}
	if (!ReadSource("mzgram/mzgram_settings.cpp").contains(u"MenuButtonOption(info.id)"_q)) {
		problems.push_back(u"no switches in Settings"_q);
	}
	Check(problems.isEmpty(), "ai: the main menu buttons, one per site, off by default", problems.join(u", "_q).toStdString().c_str());
}

// Settings > MZGram > Interface: rows of Telegram's Settings hidden one by
// one, also from its search.
void TestHiddenSettingsRows() {
	auto problems = QStringList();
	const auto expected = QStringList{
		u"premium"_q, u"stars"_q, u"currency"_q, u"business"_q,
		u"send-gift"_q, u"faq"_q, u"features"_q, u"ask-question"_q,
	};
	auto keys = QStringList();
	auto phrases = QSet<QString>();
	for (const auto &phrase : MZGram::Phrases()) {
		phrases.insert(QString::fromUtf8(phrase.key));
	}
	const auto main = ReadSource("settings/sections/settings_main.cpp");
	for (const auto &row : MZGram::HideableRows()) {
		const auto key = QString::fromLatin1(row.key);
		keys.push_back(key);
		if (MZGram::RowHidden(row.key)) {
			problems.push_back(key + u": hidden by default"_q);
		}
		MZGram::SetRowHidden(row.key, true);
		if (!MZGram::RowHidden(row.key)) {
			problems.push_back(key + u": not kept"_q);
		}
		if (!phrases.contains(QString::fromLatin1(row.phrase))) {
			problems.push_back(key + u": no text"_q);
		}
		const auto at = main.indexOf(u"MZGram::RowHidden(\""_q + key + u"\")"_q);
		if (at < 0) {
			problems.push_back(key + u": not in Settings"_q);
		}
	}
	if (keys != expected) {
		problems.push_back(u"rows: "_q + keys.join(u","_q));
	}
	if (!MZGram::HelpHidden()) {
		problems.push_back(u"help shown with all its rows hidden"_q);
	}
	MZGram::SetRowHidden("features", false);
	if (MZGram::HelpHidden()) {
		problems.push_back(u"help hidden with a row shown"_q);
	}
	for (const auto &row : MZGram::HideableRows()) {
		MZGram::SetRowHidden(row.key, false);
	}
	if (MZGram::RowHidden("main/language")) {
		problems.push_back(u"an unknown row is hidden"_q);
	}
	if (!main.contains(u"if (MZGram::HelpHidden()) {"_q)) {
		problems.push_back(u"the help section stays"_q);
	}
	if (!ReadSource("mzgram/mzgram_settings.cpp").contains(u"for (const auto &row : HideableRows())"_q)) {
		problems.push_back(u"no switches in Settings"_q);
	}
	Check(problems.isEmpty(), "settings: Telegram's rows hidden one by one, off by default", problems.join(u", "_q).toStdString().c_str());
}

// Settings > MZGram > Other > Unblock MZGram files: the mark of the web
// goes, the files stay, nothing else.
void TestUnblockFiles() {
	auto problems = QStringList();
	auto folder = QTemporaryDir();
#ifdef _WIN32
	const auto path = folder.filePath(u"sub/MZGram.exe"_q);
	QDir().mkpath(folder.filePath(u"sub"_q));
	{
		auto file = QFile(path);
		file.open(QIODevice::WriteOnly);
		file.write("MZ test");
	}
	const auto other = folder.filePath(u"plain.txt"_q);
	{
		auto file = QFile(other);
		file.open(QIODevice::WriteOnly);
		file.write("plain");
	}
	const auto mark = (QDir::toNativeSeparators(path) + u":Zone.Identifier"_q).toStdWString();
	const auto handle = CreateFileW(mark.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (handle == INVALID_HANDLE_VALUE) {
		problems.push_back(u"the test could not mark a file"_q);
	} else {
		const auto zone = QByteArray("[ZoneTransfer]\r\nZoneId=3\r\n");
		auto written = DWORD();
		WriteFile(handle, zone.constData(), DWORD(zone.size()), &written, nullptr);
		CloseHandle(handle);
	}
	if (!MZGram::HasInternetMark(path) || MZGram::HasInternetMark(other)) {
		problems.push_back(u"the mark is not seen"_q);
	}
	if (MZGram::MarkedFiles(folder.path()) != 1) {
		problems.push_back(u"marked files"_q);
	}
	const auto count = MZGram::UnblockFolder(folder.path());
	if (count != 1) {
		problems.push_back(u"unblocked %1"_q.arg(count));
	}
	if (MZGram::HasInternetMark(path) || MZGram::MarkedFiles(folder.path())) {
		problems.push_back(u"the mark stays"_q);
	}
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly) || file.readAll() != "MZ test") {
		problems.push_back(u"the file changed"_q);
	}
	if (MZGram::UnblockFolder(folder.path()) != 0) {
		problems.push_back(u"twice"_q);
	}
#else // _WIN32
	if (MZGram::UnblockFolder(folder.path()) != 0) {
		problems.push_back(u"outside Windows"_q);
	}
#endif // _WIN32
	// Only on the button, only on Windows, never Windows' own protection
	const auto settings = ReadSource("mzgram/mzgram_settings.cpp");
	const auto button = settings.indexOf(u"u\"mzgram/unblock-files\"_q"_q);
	const auto guard = settings.lastIndexOf(u"#ifdef Q_OS_WIN"_q, button);
	if (button < 0 || guard < 0 || !settings.mid(button, 1200).contains(u"MZGram::UnblockFolder(folder)"_q)
		|| !settings.mid(button, 1200).contains(u"MakeConfirmBox"_q)) {
		problems.push_back(u"the button"_q);
	}
	auto everything = QString();
	for (auto i = QDirIterator(QString::fromUtf8(MZGRAM_SOURCE_DIR) + u"/mzgram"_q, { u"*.cpp"_q, u"*.h"_q }, QDir::Files); i.hasNext();) {
		auto file = QFile(i.next());
		// The texts may tell the user about PowerShell's Unblock-File
		if (!i.fileName().startsWith(u"mzgram_tests"_q)
			&& !i.fileName().startsWith(u"mzgram_lang_t"_q)
			&& file.open(QIODevice::ReadOnly)) {
			everything += QString::fromUtf8(file.readAll());
		}
	}
	for (const auto never : { "Add-MpPreference", "Set-MpPreference", "ExclusionPath", "powershell", "SmartScreenEnabled" }) {
		if (everything.contains(QString::fromLatin1(never), Qt::CaseInsensitive)) {
			problems.push_back(u"changes protection: "_q + QString::fromLatin1(never));
		}
	}
	Check(problems.isEmpty(), "unblock: the mark goes from MZGram's files on the button only", problems.join(u", "_q).toStdString().c_str());
}

// The message menu items moved from Android and the MZGram items in the
// main chat as in sections.
void TestMessageMenuItems() {
	auto problems = QStringList();
	const auto options = ReadSource("mzgram/mzgram_options.cpp");
	for (const auto id : { "\"mzgram-copy-photo\"", "\"mzgram-delete-downloaded-file\"", "\"mzgram-forward-no-quote\"" }) {
		if (!options.contains(QString::fromLatin1(id))) {
			problems.push_back(QString::fromLatin1(id));
		}
	}
	const auto actions = ReadSource("mzgram/mzgram_context_actions.cpp");
	const auto all = actions.indexOf(u"void AddMessageMenuActions("_q);
	const auto body = actions.mid(all, 900);
	for (const auto call : {
			"AddRepeatMessageAction(", "AddMessageDetailsAction(", "AddSaveMessageAction(",
			"AddSetReminderAction(", "AddForwardNoQuoteAction(", "AddCopyPhotoAction(",
			"AddDeleteDownloadedFileAction(", "Ai::AddAskAiAction(menu, item, controller, copyRestricted)" }) {
		if (all < 0 || !body.contains(QString::fromLatin1(call))) {
			problems.push_back(u"AddMessageMenuActions: "_q + QString::fromLatin1(call));
		}
	}
	if (!actions.contains(u"Data::ForwardOptions::NoSenderNames"_q)
		|| !actions.contains(u"MakeConfirmBox"_q)) {
		problems.push_back(u"forward or delete"_q);
	}
	for (const auto path : { "history/history_inner_widget.cpp", "history/view/history_view_context_menu.cpp" }) {
		const auto text = ReadSource(path);
		const auto label = QString::fromLatin1(path);
		auto from = 0;
		auto found = 0;
		while ((from = text.indexOf(u"MZGram::AddMessageMenuActions("_q, from)) >= 0) {
			++found;
			if (!text.mid(from, 300).contains(u"hasCopyRestriction("_q)) {
				problems.push_back(label + u": without the copy restriction"_q);
			}
			from += 10;
		}
		if (!found) {
			problems.push_back(label + u": no MZGram items"_q);
		}
		const auto selected = text.indexOf(u"MZGram::Ai::AddAskAiSelectedAction("_q);
		if (selected < 0 || !text.mid(selected, 300).contains(u"hasCopyRestrictionForSelected()"_q)) {
			problems.push_back(label + u": no Ask AI for the selection"_q);
		}
		// Telegram's own Copy Image gives way to Copy Photo
		const auto copy = text.indexOf(u"tr::lng_context_copy_image(tr::now)"_q);
		if (copy < 0 || !text.mid(copy - 200, 200).contains(u"MZGram::CopyPhotoAction()"_q)) {
			problems.push_back(label + u": two copy items"_q);
		}
		if (text.contains(u"MZGram::Ai::AddAskAiAction("_q)) {
			problems.push_back(label + u": Ask AI twice"_q);
		}
	}
	const auto inner = ReadSource("history/history_inner_widget.cpp");
	if (!inner.contains(u"MZGram::AddScanQrCodeAction("_q) || !inner.contains(u"MZGram::AddOpenInAction("_q)) {
		problems.push_back(u"main chat: QR or Open in"_q);
	}
	Check(problems.isEmpty(), "message menu: Copy Photo, Delete Downloaded File, Forward without sender, the same items in every chat", problems.join(u", "_q).toStdString().c_str());
}

// Settings > MZGram > Archive > Clear archive: the folders go aside at once
// and are deleted on a background thread, with how much was freed; what an
// earlier wipe left is found again.
// Settings > MZGram > Archive: the archive's size by kind, as Telegram's
// Storage Usage shows it, counted on a background thread, 0 at once after
// Clear archive.
void TestArchiveSize() {
	auto problems = QStringList();
	auto root = QTemporaryDir();
	const auto write = [&](const QString &path, int size) {
		QDir().mkpath(QFileInfo(path).absolutePath());
		auto file = QFile(path);
		if (!file.open(QIODevice::WriteOnly) || file.write(QByteArray(size, 'a')) != size) {
			problems.push_back(u"the test could not write "_q + path);
		}
	};
	const auto database = root.filePath(u"tdata/mzgram_messages.db"_q);
	const auto folder = root.filePath(u"tdata/mzgram"_q);
	const auto media = folder + u"/media"_q;
	const auto attachments = root.filePath(u"Downloads/MZGram/Saved Attachments/"_q);
	write(database, 1000);
	write(database + u"-wal"_q, 24);
	write(root.filePath(u"tdata/settings"_q), 50000);
	write(media + u"/1/2/a.jpg"_q, 3000);
	write(media + u"/1/3/b.pdf"_q, 500);
	write(folder + u"/notes.txt"_q, 7);
	write(folder + u"/media.mzgram-deleting-1/x.jpg"_q, 9000);
	write(attachments + u"c.mp4"_q, 200);
	const auto sizes = MZGram::MeasureArchive(database, folder, media, attachments);
	if (sizes.database != 1024) {
		problems.push_back(u"database %1"_q.arg(sizes.database));
	}
	if (sizes.media != 3500) {
		problems.push_back(u"media %1"_q.arg(sizes.media));
	}
	if (sizes.attachments != 200) {
		problems.push_back(u"attachments %1"_q.arg(sizes.attachments));
	}
	if (sizes.other != 7) {
		problems.push_back(u"other %1"_q.arg(sizes.other));
	}
	if (sizes.total() != 4731) {
		problems.push_back(u"total %1"_q.arg(sizes.total()));
	}
	const auto none = root.filePath(u"none"_q);
	if (MZGram::MeasureArchive(none + u"/a.db"_q, none, none + u"/media"_q, none + u"/b"_q).total() != 0) {
		problems.push_back(u"nothing there"_q);
	}
	// In the Archive topic, counted on a background thread, 0 at once
	// after Clear archive, which gives the database's space back
	const auto settings = ReadSource("mzgram/mzgram_settings.cpp");
	for (const auto needed : {
			"builder.addSubsectionTitle(Text(\"archive_size\"));",
			"return MakeArchiveSize(parent);",
			"MZGram::MeasureArchive(",
			"crl::async([=] {",
			"MZGram::TrNow(\"archive_size_counting\")",
			"Ui::FormatSizeText(sizes->total())",
			"\"archive_size_database\"",
			"\"archive_size_media\"",
			"\"archive_size_attachments\"",
			"\"archive_size_other\"",
			"ArchiveSizeResets().fire({});" }) {
		if (!settings.contains(QString::fromLatin1(needed))) {
			problems.push_back(u"settings: no "_q + QString::fromLatin1(needed));
		}
	}
	const auto archive = settings.indexOf(u"void BuildArchive("_q);
	if (archive < 0 || settings.indexOf(u"MakeArchiveSize(parent)"_q) < archive) {
		problems.push_back(u"the size is not in the Archive topic"_q);
	}
	if (!ReadSource("mzgram/mzgram_message_store.cpp").contains(u"query.exec(u\"VACUUM\"_q)"_q)) {
		problems.push_back(u"Clear archive keeps the database's space"_q);
	}
	Check(problems.isEmpty(), "archive size: by kind, counted in the background, 0 after Clear archive", problems.join(u", "_q).toStdString().c_str());
}

void TestArchiveWipe() {
	auto problems = QStringList();
	auto folder = QTemporaryDir();
	const auto media = folder.filePath(u"tdata/mzgram/media"_q);
	const auto attachments = folder.filePath(u"Downloads/MZGram/Saved Attachments/"_q);
	const auto write = [&](const QString &path, const QByteArray &bytes) {
		QDir().mkpath(QFileInfo(path).absolutePath());
		auto file = QFile(path);
		if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
			problems.push_back(u"the test could not write "_q + path);
		}
	};
	write(media + u"/1/2/2_10.jpg"_q, QByteArray(1000, 'a'));
	write(media + u"/1/3/3_11.pdf"_q, QByteArray(2000, 'b'));
	write(attachments + u"5_12.mp4"_q, QByteArray(3000, 'c'));
	const auto missing = folder.filePath(u"not here"_q);
	const auto aside = MZGram::SetAsideForWipe({ media, attachments, missing });
	if (aside.size() != 2) {
		problems.push_back(u"set aside: %1"_q.arg(aside.join(u", "_q)));
	}
	if (QFileInfo::exists(media) || QFileInfo::exists(attachments)) {
		problems.push_back(u"the folders are still where the archive looks"_q);
	}
	for (const auto &path : aside) {
		if (!QFileInfo(path).isDir() || !path.contains(u".mzgram-deleting-"_q)) {
			problems.push_back(u"not aside: "_q + path);
		}
	}
	if (MZGram::LeftFromWipe({ media, attachments }).size() != 2) {
		problems.push_back(u"an unfinished wipe is not found"_q);
	}
	const auto removed = MZGram::RemoveWiped(aside);
	if (removed.files != 3 || removed.bytes != 6000 || !removed.complete) {
		problems.push_back(u"removed %1 files, %2 bytes, complete %3"_q
			.arg(removed.files).arg(removed.bytes).arg(removed.complete));
	}
	for (const auto &path : aside) {
		if (QFileInfo::exists(path)) {
			problems.push_back(u"still on disk: "_q + path);
		}
	}
	if (!MZGram::LeftFromWipe({ media, attachments }).isEmpty()) {
		problems.push_back(u"left after the wipe"_q);
	}
	// A second wipe while the first is still deleting
	write(media + u"/1/2/2_13.jpg"_q, QByteArray(10, 'd'));
	const auto first = MZGram::SetAsideForWipe({ media });
	write(media + u"/1/2/2_14.jpg"_q, QByteArray(10, 'e'));
	const auto second = MZGram::SetAsideForWipe({ media });
	if (first.size() != 1 || second.size() != 1 || first == second) {
		problems.push_back(u"two wipes share a folder"_q);
	}
	const auto both = MZGram::RemoveWiped(first + second);
	if (both.files != 2 || !both.complete) {
		problems.push_back(u"two wipes: %1 files"_q.arg(both.files));
	}
	if (MZGram::RemoveWiped({}).files != 0 || !MZGram::RemoveWiped({}).complete) {
		problems.push_back(u"nothing to delete"_q);
	}

	// The button: the box closes, the files go in the background, and the
	// result is shown; the store sets the folders aside and finishes an
	// earlier wipe at the start
	const auto settings = ReadSource("mzgram/mzgram_settings.cpp");
	const auto start = settings.indexOf(u"u\"mzgram/wipe-archive\"_q"_q);
	const auto button = (start < 0) ? QString() : settings.mid(start, 1600);
	for (const auto &needed : {
			u"(Fn<void()> close)"_q,
			u"close();"_q,
			u"MessageStore::Instance().wipeAll()"_q,
			u"crl::async("_q,
			u"MZGram::RemoveWiped("_q,
			u"\"archive_cleared\""_q,
			u"\"archive_files_deleted\""_q,
			u"\"archive_files_left\""_q,
			u"Ui::FormatSizeText("_q,
		}) {
		if (!button.contains(needed)) {
			problems.push_back(u"the button: no "_q + needed);
		}
	}
	const auto store = ReadSource("mzgram/mzgram_message_store.cpp");
	const auto wipe = store.mid(store.indexOf(u"MessageStore::wipeAll()"_q), 1400);
	if (!wipe.contains(u"MZGram::SetAsideForWipe("_q) || wipe.contains(u"removeRecursively"_q)) {
		problems.push_back(u"the store deletes on the main thread"_q);
	}
	if (!store.contains(u"MZGram::LeftFromWipe("_q)) {
		problems.push_back(u"an unfinished wipe stays"_q);
	}
	Check(problems.isEmpty(), "clear archive: the files go aside at once and are deleted in the background, the result is shown", problems.join(u", "_q).toStdString().c_str());
}

// Ui::MakeConfirmBox closes itself only when it has no callback: a callback
// without the close argument leaves the box open after its button (Clear
// archive, Import archive and Delete Downloaded File did). Every MZGram box
// takes close and calls it.
void TestConfirmBoxesClose() {
	auto problems = QStringList();
	auto count = 0;
	for (auto i = QDirIterator(QString::fromUtf8(MZGRAM_SOURCE_DIR) + u"/mzgram"_q, { u"*.cpp"_q }, QDir::Files); i.hasNext();) {
		auto file = QFile(i.next());
		if (i.fileName().startsWith(u"mzgram_tests"_q) || !file.open(QIODevice::ReadOnly)) {
			continue;
		}
		const auto text = QString::fromUtf8(file.readAll()).replace(u"\r\n"_q, u"\n"_q);
		for (auto at = text.indexOf(u".confirmed = "_q); at >= 0; at = text.indexOf(u".confirmed = "_q, at + 1)) {
			++count;
			auto line = text.mid(at, text.indexOf('\n', at) - at);
			auto body = text.mid(at, 300);
			// A callback made above: ".confirmed = remove," and
			// "const auto remove = [=](Fn<void()> close) {"
			const auto named = QRegularExpression(u"^\\.confirmed = (\\w+),$"_q).match(line.trimmed());
			if (named.hasMatch()) {
				const auto made = text.lastIndexOf(u"const auto "_q + named.captured(1) + u" = "_q, at);
				if (made >= 0) {
					line = text.mid(made, text.indexOf('\n', made) - made);
					body = text.mid(made, 300);
				}
			}
			if (!line.contains(u"(Fn<void()> close)"_q) || !body.contains(u"close();"_q)) {
				problems.push_back(i.fileName() + u": "_q + line.trimmed());
			}
		}
	}
	if (count < 7) {
		problems.push_back(u"only %1 boxes found"_q.arg(count));
	}
	const auto settings = ReadSource("mzgram/mzgram_settings.cpp");
	const auto import = settings.mid(settings.indexOf(u"u\"mzgram/import-archive\"_q"_q), 1600);
	if (!import.contains(u"(Fn<void()> close)"_q)) {
		problems.push_back(u"import archive"_q);
	}
	const auto actions = ReadSource("mzgram/mzgram_context_actions.cpp");
	if (!actions.contains(u"const auto remove = [=](Fn<void()> close) {\n\t\t\tclose();"_q)
		|| !actions.contains(u".confirmed = remove,"_q)) {
		problems.push_back(u"delete downloaded file"_q);
	}
	Check(problems.isEmpty(), "every MZGram confirm box closes after its button", problems.join(u"; "_q).toStdString().c_str());
}

} // namespace


// Download in advance: the largest file for each kind of chat, 300 / 5 /
// 20 / 5 MB by default; when deleted, 100 MB more; No limit for any size.
void TestArchiveLimits() {
	using namespace MZGram;
	auto problems = QStringList();
	const auto mb = int64(1024) * 1024;
	const auto defaults = std::array<std::pair<ArchiveSource, int>, 4>{ {
		{ ArchiveSource::User, 300 },
		{ ArchiveSource::Bot, 5 },
		{ ArchiveSource::Group, 20 },
		{ ArchiveSource::Channel, 5 },
	} };
	for (const auto &[source, limit] : defaults) {
		if (DefaultLimitMb(source) != limit || LimitMb(source) != limit) {
			problems.push_back(u"default %1: %2"_q.arg(int(source)).arg(LimitMb(source)));
		}
	}
	const auto fetches = [&](int64 size, int limit, MediaFetch when, bool expected, const char *what) {
		if (Fetches(size, limit, when) != expected) {
			problems.push_back(QString::fromUtf8(what));
		}
	};
	fetches(300 * mb, 300, MediaFetch::Ahead, true, "300 MB of 300 in advance");
	fetches(300 * mb + 1, 300, MediaFetch::Ahead, false, "over 300 MB in advance");
	fetches(300 * mb + 1, 300, MediaFetch::OnDeletion, true, "over 300 MB when deleted");
	fetches(400 * mb, 300, MediaFetch::OnDeletion, true, "400 MB of 300 + 100 when deleted");
	fetches(400 * mb + 1, 300, MediaFetch::OnDeletion, false, "over 400 MB when deleted");
	fetches(5 * mb, 5, MediaFetch::Ahead, true, "5 MB of 5");
	fetches(6 * mb, 5, MediaFetch::Ahead, false, "6 MB of 5");
	fetches(105 * mb, 5, MediaFetch::OnDeletion, true, "105 MB of 5 + 100 when deleted");
	fetches(int64(5000) * mb, kNoLimit, MediaFetch::Ahead, true, "no limit");
	fetches(0, 0, MediaFetch::Ahead, true, "an unknown size counts as small");
	SetLimitMb(ArchiveSource::Bot, kNoLimit);
	if (LimitMb(ArchiveSource::Bot) != kNoLimit) {
		problems.push_back(u"No limit is not kept"_q);
	}
	SetLimitMb(ArchiveSource::Bot, 5);
	const auto choices = LimitChoices();
	if (choices.empty() || choices.back() != kNoLimit
		|| (std::find(choices.begin(), choices.end(), 5) == choices.end())
		|| (std::find(choices.begin(), choices.end(), 20) == choices.end())
		|| (std::find(choices.begin(), choices.end(), 300) == choices.end())) {
		problems.push_back(u"choices"_q);
	}
	for (const auto &[source, limit] : defaults) {
		if (QString::fromLatin1(LimitOption(source)).isEmpty()) {
			problems.push_back(u"option id"_q);
		}
	}
	Check(problems.isEmpty(), "archive: download in advance by the kind of chat, 100 MB more when deleted", problems.join(u", "_q).toStdString().c_str());
}

// The counters under the archive size: saved in advance, saved when
// deleted, not downloaded, link expired; Reset sets them to 0.
void TestArchiveCounters() {
	using namespace MZGram;
	auto problems = QStringList();
	ResetCounters();
	AddToCounter(ArchiveCounter::SavedAhead);
	AddToCounter(ArchiveCounter::SavedAhead);
	AddToCounter(ArchiveCounter::SavedOnDeletion);
	AddToCounter(ArchiveCounter::Failed);
	AddToCounter(ArchiveCounter::Expired);
	AddToCounter(ArchiveCounter::Expired);
	AddToCounter(ArchiveCounter::Expired);
	if (CounterValue(ArchiveCounter::SavedAhead) != 2
		|| CounterValue(ArchiveCounter::SavedOnDeletion) != 1
		|| CounterValue(ArchiveCounter::Failed) != 1
		|| CounterValue(ArchiveCounter::Expired) != 3) {
		problems.push_back(u"counted"_q);
	}
	ResetCounters();
	for (auto i = 0; i != kArchiveCounterCount; ++i) {
		if (CounterValue(ArchiveCounter(i)) != 0) {
			problems.push_back(u"not reset"_q);
		}
	}
	Check(problems.isEmpty(), "archive: counters of saved, not downloaded and expired files", problems.join(u", "_q).toStdString().c_str());
}

// The levels: the message as the server sent it always, the file in
// advance by the limit, the file when deleted (a copy from the cache,
// else a download), "link expired" from the downloader.
void TestArchiveLevelsAreWired() {
	auto problems = QStringList();
	const auto archive = ReadSource("mzgram/mzgram_archive.cpp");
	for (const auto needed : {
			"storeRaw(",
			"QueueMediaSave(item, key, MediaFetch::Ahead);",
			"Fetches(FileSize(photo, document), LimitMb(source), when)",
			"FetchOnDeletion(session, key);",
			"MediaFetch::OnDeletion",
			"document->filepath(true)",
			"!OnDevice(photo, document)",
			"AddToCounter(ArchiveCounter::Expired);",
			"AddToCounter(ArchiveCounter::Failed);" }) {
		if (!archive.contains(QString::fromLatin1(needed))) {
			problems.push_back(QString::fromLatin1(needed));
		}
	}
	if (!ReadSource("storage/download_manager_mtproto.cpp").contains(
			u"MZGram::NoteFileReferenceExpired(v->objectId());"_q)) {
		problems.push_back(u"the downloader does not say the link expired"_q);
	}
	const auto settings = ReadSource("mzgram/mzgram_settings.cpp");
	for (const auto needed : {
			"Text(\"archive_limits\")",
			"\"archive_limit_users\"",
			"\"archive_limit_bots\"",
			"\"archive_limit_groups\"",
			"\"archive_limit_channels\"",
			"MakeArchiveCounters(parent)",
			"ResetCounters();" }) {
		if (!settings.contains(QString::fromLatin1(needed))) {
			problems.push_back(u"settings: "_q + QString::fromLatin1(needed));
		}
	}
	Check(problems.isEmpty(), "archive: three levels, the limits and counters in Settings", problems.join(u", "_q).toStdString().c_str());
}

// Show ID: hidden by default; Telegram API the bare number; Bot API -100
// before a channel or supergroup, - before a group, a user as is.
void TestPeerIdFormat() {
	using namespace MZGram;
	auto problems = QStringList();
	if (PeerIdShown() != PeerIdMode::Hidden) {
		problems.push_back(u"shown by default"_q);
	}
	const auto expect = [&](uint64 id, PeerIdKind kind, PeerIdMode mode, const char *expected) {
		const auto result = FormatPeerId(id, kind, mode);
		if (result != QString::fromLatin1(expected)) {
			problems.push_back(u"%1 %2 %3: %4"_q.arg(id).arg(int(kind)).arg(int(mode)).arg(result));
		}
	};
	expect(123, PeerIdKind::User, PeerIdMode::Hidden, "");
	expect(123, PeerIdKind::Channel, PeerIdMode::Hidden, "");
	expect(777000, PeerIdKind::User, PeerIdMode::TelegramApi, "777000");
	expect(777000, PeerIdKind::User, PeerIdMode::BotApi, "777000");
	expect(456, PeerIdKind::Group, PeerIdMode::TelegramApi, "456");
	expect(456, PeerIdKind::Group, PeerIdMode::BotApi, "-456");
	expect(1234567890, PeerIdKind::Channel, PeerIdMode::TelegramApi, "1234567890");
	expect(1234567890, PeerIdKind::Channel, PeerIdMode::BotApi, "-1001234567890");
	expect(123, PeerIdKind::Channel, PeerIdMode::BotApi, "-1000000000123");
	SetPeerIdShown(PeerIdMode::BotApi);
	if (PeerIdShown() != PeerIdMode::BotApi) {
		problems.push_back(u"the choice is not kept"_q);
	}
	SetPeerIdShown(PeerIdMode::Hidden);
	Check(problems.isEmpty(), "peer id: hidden, Telegram API, Bot API (-100)", problems.join(u", "_q).toStdString().c_str());
}

void TestPeerIdIsWired() {
	auto problems = QStringList();
	const auto profile = ReadSource("info/profile/info_profile_actions.cpp");
	for (const auto needed : {
			"addPeerIdLine(user);",
			"addPeerIdLine(_peer);",
			"MZGram::FormatPeerId(bare, kind, MZGram::PeerIdShown())",
			"QGuiApplication::clipboard()->setText(id);",
			"MZGram::TrNow(\"peer_id_copied\")" }) {
		if (!profile.contains(QString::fromLatin1(needed))) {
			problems.push_back(QString::fromLatin1(needed));
		}
	}
	const auto settings = ReadSource("mzgram/mzgram_settings.cpp");
	for (const auto needed : {
			"Box(PeerIdBox)",
			"\"peer_id_hidden\"",
			"\"peer_id_telegram\"",
			"\"peer_id_bot\"",
			"Text(\"peer_id_info\")" }) {
		if (!settings.contains(QString::fromLatin1(needed))) {
			problems.push_back(u"settings: "_q + QString::fromLatin1(needed));
		}
	}
	Check(problems.isEmpty(), "peer id: a row of the profile, copied by a click, chosen in Settings", problems.join(u", "_q).toStdString().c_str());
}

// The own header of Settings: the own ID below the username by Show ID,
// one line more then, hidden by default; a click copies it.
void TestOwnPeerId() {
	using namespace MZGram;
	auto problems = QStringList();
	const auto hidden = FormatPeerId(7000000001ULL, PeerIdKind::User, PeerIdMode::Hidden);
	const auto shown = FormatPeerId(7000000001ULL, PeerIdKind::User, PeerIdMode::BotApi);
	if (PeerIdCoverHeight(96, 21, hidden) != 96) {
		problems.push_back(u"hidden: no line more"_q);
	}
	if (PeerIdCoverHeight(96, 21, shown) != 117) {
		problems.push_back(u"shown: one line more"_q);
	}
	const auto cover = ReadSource("settings/sections/settings_main.cpp");
	for (const auto needed : {
			"MZGram::PeerIdCoverHeight(",
			"MZGram::PeerIdShown());",
			"MZGram::kOptionPeerId",
			"QGuiApplication::clipboard()->setText(_peerIdText);",
			"MZGram::TrNow(\"peer_id_copied\")",
			"refreshPeerIdGeometry(newWidth);" }) {
		if (!cover.contains(QString::fromLatin1(needed))) {
			problems.push_back(u"settings header: "_q + QString::fromLatin1(needed));
		}
	}
	Check(problems.isEmpty(), "peer id: the own ID in the header of Settings, hidden by default", problems.join(u", "_q).toStdString().c_str());
}

// Runes in names (U+16A0-16FF): Windows' Segoe UI Historic after Open Sans
// and Telegram's substitutes, set right after Telegram's fonts start; the
// Windows CI's AI window test checks the letters are drawn.
void TestRunesFontWired() {
	auto problems = QStringList();
	const auto branding = ReadSource("mzgram/mzgram_branding.cpp");
	const auto apply = branding.indexOf(u"void ApplyFontFallbacks() {"_q);
	const auto windows = branding.indexOf(u"#ifdef Q_OS_WIN"_q, apply);
	const auto font = branding.indexOf(u"QFont::insertSubstitution(u\"Open Sans\"_q, u\"Segoe UI Historic\"_q);"_q, apply);
	const auto end = branding.indexOf(u"#endif // Q_OS_WIN"_q, apply);
	if (apply < 0 || windows < 0 || font < windows || end < font) {
		problems.push_back(u"Segoe UI Historic for Open Sans, on Windows only"_q);
	}
	const auto application = ReadSource("core/application.cpp");
	const auto start = application.indexOf(u"style::internal::StartFonts();"_q);
	const auto fallbacks = application.indexOf(u"MZGram::Branding::ApplyFontFallbacks();"_q);
	const auto manager = application.indexOf(u"style::StartManager("_q);
	if (start < 0 || fallbacks < start || manager < fallbacks) {
		problems.push_back(u"after the fonts start, before the styles"_q);
	}
	const auto test = ReadSource("../../.github/scripts/mzgram_ai_window_test.ps1");
	if (!test.contains(u"PASS runes: drawn in the regular and the semibold font"_q)) {
		problems.push_back(u"the AI window test checks the runes"_q);
	}
	Check(problems.isEmpty(), "runes in names: a font on Windows", problems.join(u", "_q).toStdString().c_str());
}

// The AI window: the site alone has no bar above the page; the status
// wraps left of the buttons (no 256px minimum); the chooser has "another
// file" as the last row of its list, only Cancel and Add below.
void TestAiBarLayout() {
	using namespace MZGram::Ai;
	auto problems = QStringList();
	if (BarHeight(false, false, 40, 30) != 0) {
		problems.push_back(u"a bar with nothing in it"_q);
	}
	if (BarHeight(true, false, 10, 30) != 30
		|| BarHeight(false, true, 50, 30) != 50
		|| BarHeight(true, true, 60, 30) != 60) {
		problems.push_back(u"the bar's height"_q);
	}
	if (StatusWidth(960, 400, 8) != 528 || StatusWidth(100, 400, 8) != 1) {
		problems.push_back(u"the status's width"_q);
	}
	const auto ai = ReadSource("mzgram/mzgram_ai.cpp");
	for (const auto needed : {
			"statusSt->minWidth = 0;",
			"StatusWidth(width, right, skip)",
			"const auto bar = BarHeight(",
			"st::settingsButtonLightNoIcon",
			"_otherRow = other;" }) {
		if (!ai.contains(QString::fromLatin1(needed))) {
			problems.push_back(QString::fromLatin1(needed));
		}
	}
	const auto box = ai.indexOf(u"void AiWindow::filesBox("_q);
	const auto end = ai.indexOf(u"QImage AiWindow::thumbOf("_q);
	if (box < 0 || end < box || ai.mid(box, end - box).contains(u"addLeftButton"_q)) {
		problems.push_back(u"a third button below the chooser"_q);
	}
	Check(problems.isEmpty(), "ai: no empty bar, the status beside the buttons, another file in the list", problems.join(u", "_q).toStdString().c_str());
}

// Ask AI about any number of selected messages: a button of the
// selection bar, and the menu also from a message outside the selection.
void TestAiSelectedMessages() {
	auto problems = QStringList();
	const auto bar = ReadSource("history/view/history_view_top_bar_widget.cpp");
	for (const auto needed : {
			"_askAi(this, MZGram::Tr(\"ai_ask\"), st::defaultActiveButton)",
			"_askAiSelection.fire({});",
			"MZGram::Ai::AskAiAction()",
			"_askAi.data()," }) {
		if (!bar.contains(QString::fromLatin1(needed))) {
			problems.push_back(u"bar: "_q + QString::fromLatin1(needed));
		}
	}
	for (const auto path : {
			"history/history_widget.cpp",
			"history/view/history_view_chat_section.cpp" }) {
		const auto text = ReadSource(path);
		if (!text.contains(u"_topBar->setAskAiAvailable(true);"_q)
			|| !text.contains(u"askAiSelectionRequest("_q)
			|| !text.contains(u"MZGram::Ai::AskAboutSelected("_q)) {
			problems.push_back(QString::fromLatin1(path));
		}
	}
	const auto inner = ReadSource("history/history_inner_widget.cpp");
	if (inner.count(u"if (isUponSelected == -2) {"_q) != 2) {
		problems.push_back(u"no Ask AI from a message outside the selection"_q);
	}
	const auto ai = ReadSource("mzgram/mzgram_ai.cpp");
	if (!ai.contains(u"TrNow(\"ask_selected\").arg(int(ids.size()))"_q)
		|| !ai.contains(u"TrNow(\"ai_restricted\")"_q)) {
		problems.push_back(u"texts"_q);
	}
	Check(problems.isEmpty(), "ai: the selection bar's button and the menu for any number of messages", problems.join(u", "_q).toStdString().c_str());
}

// The music player: what fits into the bar, the wave of its line, the grid
// and the rows of the lists, the search and the format of a file.
void TestMaterialPaletteDerive() {
	using namespace MZGram::Material;
	auto problems = QStringList();
	const auto check = [&](bool good, const char *what) {
		if (!good) {
			problems.push_back(QString::fromLatin1(what));
		}
	};
	// Standard light, standard dark, AMOLED pure black, pure white, custom teal.
	struct Sample {
		const char *name;
		Argb bg;
		Argb fg;
		Argb sub;
		Argb accent;
		bool dark;
	};
	const Sample samples[] = {
		{ "light", 0xFFFFFFFFU, 0xFF000000U, 0xFF999999U, 0xFF3B9BF2U, false },
		{ "dark", 0xFF17212BU, 0xFFF5F5F5U, 0xFF708499U, 0xFF5288C1U, true },
		{ "amoled", 0xFF000000U, 0xFFFFFFFFU, 0xFF888888U, 0xFF3B9BF2U, true },
		{ "custom", 0xFFF4F7F2U, 0xFF1A241BU, 0xFF607062U, 0xFF2E8B57U, false },
		{ "low-accent", 0xFFFFFFFFU, 0xFF111111U, 0xFF777777U, 0xFFCCE4FFU, false },
	};
	for (const auto &s : samples) {
		const auto p = DerivePalette(s.bg, s.fg, s.sub, s.accent);
		check(p.dark == s.dark, s.name);
		check(p.surface != p.surfaceLow, s.name);
		check(p.surface != p.surfaceContainer, s.name);
		check(Contrast(p.onSurface, p.surface) >= 4.5, s.name);
		check(Contrast(p.onPrimary, p.primary) >= 4.5, s.name);
		check(Contrast(p.onPrimaryContainer, p.primaryContainer) >= 4.5, s.name);
		check(Contrast(p.onSecondaryContainer, p.secondaryContainer) >= 4.5, s.name);
		check(((p.hoverOverlay >> 24) & 0xFFU) > 0, s.name);
		check(((p.focusRing >> 24) & 0xFFU) > 0, s.name);
	}
	Check(
		problems.isEmpty(),
		"material: derived palette roles keep contrast and surface steps",
		problems.join(u", "_q).toStdString().c_str());

	auto iconProblems = QStringList();
	const Argb iconPairs[][2] = {
		{ 0xFF3B9BF2U, 0xFF3B9BF2U },
		{ 0xFF1CA5EDU, 0xFF1488E1U },
		{ 0xFFF09F1BU, 0xFFE18A11U },
		{ 0xFF55CA47U, 0xFF27B434U },
		{ 0xFFF45255U, 0xFFDF3955U },
		{ 0xFF4F85F6U, 0xFF3568E8U },
		{ 0xFF32C0CEU, 0xFF1D9CC6U },
		{ 0xFFF28B31U, 0xFFE26314U },
		{ 0xFFC46EF4U, 0xFF9F55DFU },
		{ 0xFFB659FFU, 0xFF617CFFU },
		{ 0xFF8699AAU, 0xFF6E8397U },
	};
	for (const auto &pair : iconPairs) {
		const auto t = DeriveTonalIcon(pair[0], pair[1]);
		if (t.background == t.foreground || Contrast(t.foreground, t.background) < 4.5) {
			iconProblems.push_back(QString::number(pair[0], 16));
		}
	}
	Check(
		iconProblems.isEmpty(),
		"material: tonal icon circles keep readable contrast",
		iconProblems.join(u", "_q).toStdString().c_str());
}

void TestMaterialIsWired() {
	auto problems = QStringList();
	const auto checkFile = [&](const char *rel, const char *needle) {
		auto file = QFile(
			QString::fromUtf8(MZGRAM_SOURCE_DIR)
				+ u"/"_q
				+ QString::fromLatin1(rel));
		if (!file.open(QIODevice::ReadOnly)
			|| !QString::fromUtf8(file.readAll()).contains(
				QString::fromLatin1(needle))) {
			problems.push_back(QString::fromLatin1(rel));
		}
	};
	checkFile("mzgram/mzgram_settings.cpp", "kOptionMaterialDesign");
	checkFile("info/settings/info_settings_widget.cpp", "DecorateSettingsPage");
	checkFile("dialogs/ui/dialogs_layout.cpp", "PaintDialogRowBackground");
	checkFile("window/window_filters_menu.cpp", "PaintFiltersRailBackground");
	checkFile("history/view/controls/history_view_compose_controls.cpp", "PaintComposeBarBackground");
	checkFile("mainwindow.cpp", "InstallGlobalDecorator");
	checkFile("mzgram/mzgram_player_bar.cpp", "Material::Enabled");
	Check(
		problems.isEmpty(),
		"material: all 6 UI areas are wired",
		problems.join(u", "_q).toStdString().c_str());
}

void TestPlayerRules() {
	using namespace MZGram::Player;
	auto problems = QStringList();
	const auto check = [&](bool good, const char *what) {
		if (!good) {
			problems.push_back(QString::fromLatin1(what));
		}
	};
	check(ClassifyWidth(639, 640, 900) == WidthClass::Narrow
		&& ClassifyWidth(640, 640, 900) == WidthClass::Medium
		&& ClassifyWidth(899, 640, 900) == WidthClass::Medium
		&& ClassifyWidth(900, 640, 900) == WidthClass::Wide, "width");
	const auto narrow = ComputeBarButtons(WidthClass::Narrow);
	const auto medium = ComputeBarButtons(WidthClass::Medium);
	const auto wide = ComputeBarButtons(WidthClass::Wide);
	check(!narrow.previous
		&& !narrow.clock
		&& !narrow.speed
		&& !narrow.volume
		&& !narrow.volumeSlider
		&& !narrow.modes, "narrow bar");
	check(medium.previous
		&& medium.volume
		&& !medium.volumeSlider
		&& !medium.clock, "medium bar");
	check(wide.clock && wide.volumeSlider && wide.modes, "wide bar");

	check(WaveOffset(0., 100., 1., 3., 20.) == 0.
		&& WaveOffset(100., 100., 1., 3., 20.) == 0.
		&& WaveOffset(150., 100., 1., 3., 20.) == 0., "wave at the ends");
	auto wave = true;
	for (auto x = 0; x <= 100; ++x) {
		if (std::abs(WaveOffset(x, 100., 1., 3., 20.)) > 3.) {
			wave = false;
		}
	}
	check(wave, "wave higher than its amplitude");
	auto state = WaveState();
	for (auto i = 0; i != 120; ++i) {
		state = AdvanceWave(state, 3., 1. / 60);
	}
	check(state.amplitude == 3. && state.phase > 0., "wave grows");
	for (auto i = 0; i != 120; ++i) {
		state = AdvanceWave(state, 0., 1. / 60);
	}
	check(state.amplitude == 0., "wave stops");

	check(GridColumns(100, 210, 4) == 1
		&& GridColumns(424, 210, 4) == 2
		&& GridColumns(423, 210, 4) == 1, "grid columns");
	check(GridRows(0, 3) == 0
		&& GridRows(3, 3) == 1
		&& GridRows(4, 3) == 2, "grid rows");
	check(VisibleRows(0, 100, 50, 10) == RowsRange{ 0, 2 }
		&& VisibleRows(49, 101, 50, 10) == RowsRange{ 0, 3 }
		&& VisibleRows(480, 900, 50, 10) == RowsRange{ 9, 10 }
		&& VisibleRows(0, 100, 50, 0) == RowsRange{}, "visible rows");
	check(ScrollToShow(100, 200, 50, 100) == 50
		&& ScrollToShow(100, 200, 150, 200) == 100
		&& ScrollToShow(100, 200, 280, 330) == 130, "scroll to a row");

	const auto fields = QStringList{ u"Night Drive"_q, u"The Band"_q };
	check(MatchesQuery(fields, QString())
		&& MatchesQuery(fields, u"  band  NIGHT "_q)
		&& !MatchesQuery(fields, u"band day"_q), "search");
	check(AudioFormat(u"a.b.flac"_q, u"audio/x-flac"_q) == u"FLAC"_q
		&& AudioFormat(QString(), u"audio/mpeg"_q) == u"MP3"_q
		&& AudioFormat(u"track"_q, u"audio/mp4"_q) == u"M4A"_q
		&& AudioFormat(u"track"_q, u"audio/x-wav"_q) == u"WAV"_q
		&& AudioFormat(QString(), QString()).isEmpty(), "format");
	Check(problems.isEmpty(), "player: the bar, the wave, the lists, the search", problems.join(u", "_q).toStdString().c_str());
}

// The colors of the open player: the texts are readable with any cover, in
// the light and in the dark theme.
void TestPlayerScheme() {
	using namespace MZGram::Player;
	auto problems = QStringList();
	const auto check = [&](bool good, const QString &what) {
		if (!good && !problems.contains(what)) {
			problems.push_back(what);
		}
	};
	const auto seeds = std::vector<Argb>{
		0xFFFF0000U,
		0xFF00FF00U,
		0xFF0000FFU,
		0xFFFFFF00U,
		0xFF00FFFFU,
		0xFFFF00FFU,
		0xFF7A4B20U,
		0xFF808080U,
		0xFF000000U,
		0xFFFFFFFFU,
	};
	for (const auto seed : seeds) {
		for (const auto dark : { false, true }) {
			const auto s = MakeScheme(seed, dark);
			const auto name = QString::number(seed & 0xFFFFFFU, 16)
				+ (dark ? u" dark"_q : u" light"_q);
			check(s.dark == dark, name);
			check(Contrast(s.onSurface, s.surface) >= 7.
				&& Contrast(s.onSurface, s.surfaceContainer) >= 7.
				&& Contrast(s.onSurfaceVariant, s.surface) >= 4.5
				&& Contrast(s.onPrimary, s.primary) >= 4.5
				&& Contrast(s.onPrimaryContainer, s.primaryContainer) >= 4.5
				&& Contrast(
					s.onSecondaryContainer,
					s.secondaryContainer) >= 4.5, name);
		}
	}
	const auto a = MakeScheme(0xFFFF0000U, false);
	const auto b = MakeScheme(0xFF0000FFU, true);
	check(BlendSchemes(a, b, 0.).primary == a.primary
		&& BlendSchemes(a, b, 1.).primary == b.primary, u"blend"_q);
	check(SeedColor(std::vector<Argb>(100, 0xFF777777U), 0xFF123456U)
		== 0xFF123456U, u"a gray cover"_q);
	check(SeedColor({}, 0xFF123456U) == 0xFF123456U, u"no cover"_q);
	auto pixels = std::vector<Argb>(80, 0xFFD02020U);
	pixels.resize(100, 0xFF2020D0U);
	const auto seed = SeedColor(pixels, 0xFF123456U);
	check(((seed >> 16) & 0xFF) > (seed & 0xFF), u"a red cover"_q);
	Check(problems.isEmpty(), "player: readable colors from any cover", problems.join(u", "_q).toStdString().c_str());
}

// The lyrics: every format, the questions to the services and what is taken
// from their answers.
void TestPlayerLyrics() {
	using namespace MZGram::Player;
	auto problems = QStringList();
	const auto check = [&](bool good, const char *what) {
		if (!good) {
			problems.push_back(QString::fromLatin1(what));
		}
	};
	const auto lines = ParseLyrics(
		u"[ar:X]\n[00:01.50]Hello\r\n[00:03.00]World"_q);
	check(lines
		&& lines->synced
		&& lines->lines.size() == 2
		&& lines->lines[0].time == 1500
		&& lines->lines[1].text == u"World"_q
		&& lines->indexAt(1000) == -1
		&& lines->indexAt(1500) == 0
		&& lines->indexAt(9000) == 1
		&& std::abs(lines->lineProgress(0, 2250) - 0.5) < 0.001
		&& LyricsRank(lines) == 2, "lines with the time");
	const auto moved = ParseLyrics(u"[offset:500]\n[00:01.00]A"_q);
	check(moved && moved->lines.front().time == 500, "offset");
	const auto words = ParseLyrics(
		u"[00:01.00]<00:01.00>Hello <00:01.50>world<00:02.00>\n"
		"[00:10.00]Next"_q);
	check(words
		&& words->wordSynced()
		&& words->lines.size() == 3
		&& words->lines[0].text == u"Hello world"_q
		&& words->lines[0].words.size() == 2
		&& words->lines[0].words[1].from == 6
		&& words->lines[1].text.isEmpty()
		&& words->lines[1].time == 2000
		&& std::abs(words->wordCursor(0, 1250) - 2.5) < 0.001
		&& LyricsRank(words) == 3, "words with the time and a pause");
	const auto plain = ParseLyrics(u"[ti:Song]\n\nOne\n\n\nTwo\n"_q);
	check(plain
		&& !plain->synced
		&& plain->lines.size() == 3
		&& plain->indexAt(1000) == -1
		&& LyricsRank(plain) == 1, "plain text");
	check(!ParseLyrics(QString()) && !LyricsRank(std::nullopt), "nothing");
	const auto ttml = ParseTtml(
		u"<tt><body><div><p begin=\"00:01.000\" end=\"2s\">"
		"<span begin=\"1s\" end=\"1.5s\">Hey</span> "
		"<span begin=\"1.5s\" end=\"2s\">you</span>"
		"</p></div></body></tt>"_q);
	check(ttml
		&& ttml->lines.size() == 1
		&& ttml->lines[0].time == 1000
		&& ttml->lines[0].text == u"Hey you"_q
		&& ttml->lines[0].words.size() == 2, "ttml");
	check(!ParseTtml(u"<tt><p"_q), "broken ttml");

	const auto query = MakeTrackQuery(
		u"Band - Song (Official Video).mp3"_q,
		QString(),
		200);
	check(query.title == u"Song"_q
		&& query.artist == u"Band"_q
		&& query.duration == 200, "query");
	check(LyricsUrl(LyricsSource::Lrclib, query).host() == u"lrclib.net"_q
		&& LyricsUrl(
			LyricsSource::Lrclib,
			MakeTrackQuery(u"Song"_q, QString(), 200)).isEmpty()
		&& LrclibSearchUrl(MakeTrackQuery(u"A+B"_q, u"C"_q, 1))
			.toEncoded().contains("A%2BB"), "addresses");

	const auto named = [](
			const QString &title,
			const QString &artist) -> QString {
		const auto result = MakeTrackQuery(title, artist, 200);
		return result.artist + u'|' + result.title;
	};
	check(named(
			u"Ed Sheeran & Elton John - Merry Christmas [Official Video]"_q,
			u"Ed Sheeran"_q) == u"Ed Sheeran|Merry Christmas"_q
		&& named(u"Kesha - Song (Official Audio)"_q, u"kesha"_q)
			== u"kesha|Song"_q
		&& named(u"Song"_q, u"BandVEVO"_q) == u"Band|Song"_q
		&& named(u"Song"_q, u"Band - Topic"_q) == u"Band|Song"_q
		&& named(u"Song - Live"_q, u"Band"_q) == u"Band|Song - Live"_q,
		"artist in the title");
	check(!CoverSearchUrl(MakeTrackQuery(
			u"Winter (Singles Holiday)"_q,
			u"Band"_q,
			1)).toEncoded().contains("Holiday"), "cover query");

	const auto lrclib = [&](const QByteArray &answer) {
		return LyricsFromAnswer(LyricsSource::Lrclib, answer, query);
	};
	const auto good = lrclib("{\"syncedLyrics\":\"[00:01.00]Hi\"}");
	check(good && good->synced && good->online, "answer");
	check(!lrclib("{\"syncedLyrics\":\"[05:00.00]Hi\"}")
		&& !lrclib("[{\"trackName\":\"Other\",\"artistName\":\"Band\","
			"\"duration\":200,\"plainLyrics\":\"Hi\"}]")
		&& !lrclib("not json"), "answer about another track");
	const auto silent = lrclib("{\"instrumental\":true}");
	check(silent && silent->instrumental, "instrumental");

	const auto cover = [&](
			const char *address,
			const char *title = "Song",
			int duration = 200000) {
		return CoverFromAnswer(
			"{\"results\":[{\"trackName\":\"" + QByteArray(title) + "\","
			"\"artistName\":\"Band\",\"trackTimeMillis\":"
			+ QByteArray::number(duration) + ","
			"\"artworkUrl100\":\"" + QByteArray(address) + "\"}]}",
			query);
	};
	const auto picture = "https://is1-ssl.mzstatic.com/image/a/100x100bb.jpg";
	check(!cover(picture, "Song", 150000).isEmpty()
		&& cover(picture, "Song of another kind", 150000).isEmpty()
		&& cover(picture, "Other").isEmpty(), "cover of a video");
	check(cover("https://is1-ssl.mzstatic.com/image/a/100x100bb.jpg")
		.toString().endsWith(u"/1200x1200bb.jpg"_q)
		&& cover("https://example.com/image/a/100x100bb.jpg").isEmpty()
		&& cover("http://is1-ssl.mzstatic.com/100x100bb.jpg").isEmpty(),
		"cover");
	check(TagsSize(
			QByteArray::fromHex("494433040000000001000000"),
			10'000'000) == 128 + 20 + 64 * 1024
		&& TagsSize("nothing of these", 1000) == 0, "tags");
	Check(problems.isEmpty(), "player: lyrics and covers", problems.join(u", "_q).toStdString().c_str());
}

void TestPlayerUpscale() {
	using namespace MZGram::Player;
	auto problems = QStringList();
	const auto flat = UpscaleCover(
		std::vector<std::uint32_t>(100 * 100, 0xFF336699U),
		100,
		400);
	if (flat.size() != 400 * 400
		|| std::any_of(flat.begin(), flat.end(), [](std::uint32_t pixel) {
			return pixel != 0xFF336699U;
		})) {
		problems.push_back(u"flat color"_q);
	}
	if (!UpscaleCover({ 1, 2, 3 }, 2, 4).empty()
		|| !UpscaleCover({}, 0, 4).empty()) {
		problems.push_back(u"wrong input"_q);
	}
	if (UpscaledSide(90) != 360
		|| UpscaledSide(320) != 800
		|| UpscaledSide(900) != 900) {
		problems.push_back(u"side"_q);
	}
	Check(problems.isEmpty(), "player: small covers become larger", problems.join(u", "_q).toStdString().c_str());
}

// Each place that asks for ads looks at the switch, and the popups are
// rounded before their window appears.
void TestAdsAndPopups() {
	auto problems = QStringList();
	const auto body = [&](const char *path, const char *from) {
		const auto text = ReadSource(path);
		const auto start = text.indexOf(QString::fromLatin1(from));
		const auto end = text.indexOf(u"\n}\n"_q, start);
		if (start < 0) {
			problems.push_back(QString::fromLatin1(from));
		}
		return (start < 0) ? QString() : text.mid(start, end - start);
	};
	const auto guarded = {
		std::pair{ "api/api_news_feed.cpp", "void NewsFeed::requestAds(" },
		std::pair{ "api/api_peer_search.cpp", "void PeerSearch::request(" },
		std::pair{ "api/api_peer_search.cpp", "void PeerSearch::finish(" },
		std::pair{
			"data/components/promo_suggestions.cpp",
			"void PromoSuggestions::refreshTopPromotion(" },
		std::pair{
			"data/components/promo_suggestions.cpp",
			"bool PromoSuggestions::current(" },
		std::pair{
			"data/components/promo_suggestions.cpp",
			"PromoSuggestions::custom() const {" },
	};
	for (const auto &[path, from] : guarded) {
		if (!body(path, from).contains(u"DisableSponsoredMessages()"_q)) {
			problems.push_back(QString::fromLatin1(from));
		}
	}
	const auto popup = body(
		"window/notifications_manager_default.cpp",
		"Widget::Widget(");
	const auto round = popup.indexOf(u"RoundPopupCorners(this)"_q);
	if (round < 0 || round > popup.indexOf(u"InitOnTopPanel(this)"_q)) {
		problems.push_back(u"popup corners"_q);
	}
	Check(problems.isEmpty(), "ads are off everywhere, popups are round", problems.join(u", "_q).toStdString().c_str());
}

// The player is in the window: the chats and the folders leave it a place,
// a lock hides it, an opened chat closes it, and the songs do not open
// Telegram's player at the top.
void TestPlayerIsWired() {
	auto problems = QStringList();
	const auto wired = std::vector<std::pair<const char*, const char*>>{
		{ "mainwindow.cpp", "body.height() - _playerBarHeight.current()" },
		{ "mainwindow.cpp", "_player->setLocked(_passcodeLock || _setupEmailLock);" },
		{ "mainwindow.cpp", "!(_player && _player->overlayShown())" },
		{ "mainwindow.cpp", "if (_player) _player->raise();" },
		{ "window/window_filters_menu.cpp", "_session->widget()->playerBarHeightValue()" },
		{ "window/window_main_menu.cpp", "controller->widget()->showMusic();" },
		{ "mainwidget.cpp", "hideVoicePlayerForSong(state);" },
		{ "mainwidget.cpp", "_controller->widget()->hidePlayerOverlay();" },
		{ "media/player/media_player_instance.cpp", "data->playlistLimit" },
		// Only what is wholly covered is not painted: black areas otherwise.
		{ "mzgram/mzgram_player.cpp", "layer.overlay->size()).contains(globalRect)" },
		// The names of songs go nowhere until the user agrees.
		{ "mzgram/mzgram_options.cpp", "return OptionPlayerOnline.value();" },
		{ "mzgram/mzgram_player_track_info.cpp", "PlayerOnline()" },
		// Otherwise its height is always of one line, under the artist.
		{ "mzgram/mzgram_player_panel.h", "Ui::Text::String _title{ 1 };" },
		{ "mzgram/mzgram_player_widgets.cpp", "_preloader->setTracks(" },
	};
	for (const auto &[path, needed] : wired) {
		if (!ReadSource(path).contains(QString::fromLatin1(needed))) {
			problems.push_back(QString::fromLatin1(needed));
		}
	}
	if (ReadSource("mainwindow.cpp").count(u"	updatePlayerLocked();"_q) != 5) {
		problems.push_back(u"the locks"_q);
	}
	Check(problems.isEmpty(), "player: wired into the window", problems.join(u", "_q).toStdString().c_str());
}

void TestPlayerQueueOperations() {
	using namespace MZGram::Player;
	auto mk = [](TrackSource src, const QString &id, const QString &title) {
		QueueTrack t;
		t.source = src;
		t.id = id;
		t.title = title;
		t.artist = u"Artist"_q;
		t.durationMs = 180000;
		return t;
	};
	QueueModel q;
	const auto tLocal = mk(TrackSource::Local, MakeLocalTrackId(u"/music/a.flac"_q), u"Local A"_q);
	const auto tTg = mk(TrackSource::Telegram, MakeTelegramTrackId(100, 10, 500), u"Chat Song"_q);
	const auto tYt = mk(TrackSource::YouTube, MakeYouTubeTrackId(u"dQw4w9WgXcQ"_q), u"Online Track"_q);

	q.setQueue({ tLocal, tTg }, 0, u"Mixed"_q, 42);
	Check(q.size() == 2 && q.currentIndex() == 0 && q.current()->id == tLocal.id,
		"player queue: initial mixed set", "wrong initial state");

	// Play next inserts right after current (index 1).
	const auto nextPos = q.playNext(tYt);
	Check(nextPos == 1 && q.size() == 3 && q.at(1)->id == tYt.id && q.at(2)->id == tTg.id,
		"player queue: playNext inserts after current", "wrong playNext order");

	// Add to queue appends at end.
	const auto tExtra = mk(TrackSource::Local, MakeLocalTrackId(u"/music/b.mp3"_q), u"Local B"_q);
	q.addToQueue(tExtra);
	Check(q.size() == 4 && q.at(3)->id == tExtra.id,
		"player queue: addToQueue appends to end", "wrong append");

	// Move current track from 0 -> 2 keeps current pointing to Local A.
	Check(q.move(0, 2) && q.currentIndex() == 2 && q.current()->id == tLocal.id,
		"player queue: move keeps current track", "current drifted after move");

	// Remove track before current decrements currentIndex.
	const auto r1 = q.removeAt(0);
	Check(r1.removed && !r1.currentChanged && q.currentIndex() == 1 && q.current()->id == tLocal.id,
		"player queue: remove before current keeps track", "wrong index after remove");

	// Remove current track updates currentChanged.
	const auto r2 = q.removeAt(1);
	Check(r2.removed && r2.currentChanged && q.size() == 2 && q.currentIndex() == 1,
		"player queue: remove current advances cleanly", "wrong remove current");

	// Clear up next keeps only current.
	q.clearUpNext();
	Check(q.size() == 1 && q.currentIndex() == 0,
		"player queue: clearUpNext keeps current only", "wrong clearUpNext");
}

void TestPlayerQueueOrderAndRepeat() {
	using namespace MZGram::Player;
	QueueModel q;
	std::vector<QueueTrack> list;
	for (auto i = 0; i < 4; ++i) {
		QueueTrack t;
		t.source = TrackSource::Local;
		t.id = u"local:%1"_q.arg(i);
		t.title = u"Track %1"_q.arg(i);
		list.push_back(t);
	}
	q.setQueue(list, 0, {}, 12345);

	// Default order & Repeat None / One / All.
	Check(q.nextIndex(QueueRepeat::None, QueueOrder::Default, false) == 1,
		"player queue: default next", "expected 1");
	Check(!q.previousIndex(QueueRepeat::None, QueueOrder::Default).has_value(),
		"player queue: default prev at start is empty", "expected none");
	Check(q.previousIndex(QueueRepeat::All, QueueOrder::Default) == 3,
		"player queue: repeat all wraps backward", "expected 3");
	Check(q.nextIndex(QueueRepeat::One, QueueOrder::Default, false) == 0,
		"player queue: repeat one auto repeats current", "expected 0");
	Check(q.nextIndex(QueueRepeat::One, QueueOrder::Default, true) == 1,
		"player queue: repeat one manual advances", "expected 1");

	// Reverse order.
	q.setCurrentIndex(2);
	Check(q.nextIndex(QueueRepeat::None, QueueOrder::Reverse, false) == 1,
		"player queue: reverse next goes backward", "expected 1");
	Check(q.previousIndex(QueueRepeat::None, QueueOrder::Reverse) == 3,
		"player queue: reverse prev goes forward", "expected 3");

	// Shuffle order: current starts at cursor 0, next follows shuffleOrder,
	// prev goes back through history, and playNext truly plays next.
	q.setQueue(list, 0, {}, 777);
	const auto sNext = q.nextIndex(QueueRepeat::None, QueueOrder::Shuffle, false);
	Check(sNext.has_value() && *sNext != 0,
		"player queue: shuffle picks next", "expected non-zero next");
	q.advanceTo(*sNext);
	const auto sPrev = q.previousIndex(QueueRepeat::None, QueueOrder::Shuffle);
	Check(sPrev == 0, "player queue: shuffle previous returns to history", "expected 0");

	QueueTrack injected;
	injected.source = TrackSource::YouTube;
	injected.id = MakeYouTubeTrackId(u"abc12345678"_q);
	injected.title = u"Injected"_q;
	const auto insIdx = q.playNext(injected);
	const auto afterIns = q.nextIndex(QueueRepeat::None, QueueOrder::Shuffle, false);
	Check(afterIns == insIdx,
		"player queue: playNext plays immediately next in shuffle mode",
		"playNext ignored in shuffle");
}

void TestPlayerQueuePersistence() {
	using namespace MZGram::Player;
	QueueModel q;
	QueueTrack t1;
	t1.source = TrackSource::Local;
	t1.id = MakeLocalTrackId(u"C:/Music/01 - Song.flac"_q);
	t1.localPath = u"C:/Music/01 - Song.flac"_q;
	t1.title = u"Song"_q;
	t1.artist = u"Band"_q;
	t1.album = u"Album"_q;
	t1.durationMs = 245000;
	t1.fileSize = 31457280;

	QueueTrack t2;
	t2.source = TrackSource::Telegram;
	t2.peerId = 123456789LL;
	t2.msgId = 42;
	t2.docId = 9876543210LL;
	t2.id = MakeTelegramTrackId(t2.peerId, t2.msgId, t2.docId);
	t2.title = u"Chat Song"_q;
	t2.artist = u"Channel"_q;
	t2.sourceLabel = u"Music Channel"_q;

	QueueTrack t3;
	t3.source = TrackSource::YouTube;
	t3.videoId = u"dQw4w9WgXcQ"_q;
	t3.id = MakeYouTubeTrackId(t3.videoId);
	t3.title = u"Online Song"_q;
	t3.coverUrl = u"https://lh3.googleusercontent.com/test=w1080-h1080"_q;

	q.setQueue({ t1, t2, t3 }, 1, u"My Mix"_q);
	const auto raw = q.serialize(73500);
	const auto restored = QueueModel::Deserialize(raw);
	Check(restored.has_value()
		&& restored->tracks.size() == 3
		&& restored->currentIndex == 1
		&& restored->positionMs == 73500
		&& restored->sourceName == u"My Mix"_q
		&& restored->tracks[0].localPath == t1.localPath
		&& restored->tracks[1].peerId == t2.peerId
		&& restored->tracks[1].msgId == t2.msgId
		&& restored->tracks[2].videoId == t3.videoId
		&& restored->tracks[2].coverUrl == t3.coverUrl,
		"player queue: serialize and deserialize mixed queue",
		"round-trip mismatch");

	Check(!QueueModel::Deserialize(QByteArray("{broken")).has_value()
		&& !QueueModel::Deserialize(QByteArray("{\"v\":99,\"tracks\":[]}")).has_value(),
		"player queue: rejects invalid serialized data",
		"accepted bad json");
}

void TestPlayerHttpRangeAndErrorGuard() {
	using namespace MZGram::Player;
	const auto r1 = ComputeHttpRange(0, 262144, 1000000);
	const auto r2 = ComputeHttpRange(900000, 262144, 1000000);
	Check(r1 == ByteRange{ 0, 262143 } && r2 == ByteRange{ 900000, 999999 },
		"player http: range clamping", "wrong byte range");
	Check(ParseContentRangeTotal("bytes 0-131071/4567890") == 4567890
		&& ParseContentRangeTotal("bytes */12345") == 12345
		&& ParseContentRangeTotal("invalid") == -1,
		"player http: Content-Range total parsing", "wrong content range parse");
	Check(ShouldSkipAfterError(0, 3)
		&& ShouldSkipAfterError(1, 3)
		&& !ShouldSkipAfterError(2, 3)
		&& !ShouldSkipAfterError(5, 100)
		&& !ShouldSkipAfterError(0, 1),
		"player error guard: avoids infinite skip loop", "wrong skip guard");

	const auto parsed = ParseArtistTitleFromFileName(
		u"03. Pantera - Cemetery Gates.mp3"_q);
	Check(parsed.artist == u"Pantera"_q && parsed.title == u"Cemetery Gates"_q,
		"player filename: splits track prefix, artist and title",
		(parsed.artist + u" / "_q + parsed.title).toStdString().c_str());
}

void TestPlayerAudioFormatsDecodeAndSeek() {
	using namespace MZGram::Player;
	// Every format listed in SupportedAudioExtensions must have a decoder.
	QStringList missingDecoders;
	for (const auto &ext : SupportedAudioExtensions()) {
		if (!HasDecoderForFormat(ext)) {
			missingDecoders.push_back(ext);
		}
	}
	Check(missingDecoders.isEmpty(),
		"player ffmpeg: decoders present for all 8 formats",
		missingDecoders.join(u", "_q).toStdString().c_str());

	QTemporaryDir tmp;
	Check(tmp.isValid(), "player ffmpeg: temp dir", "cannot create temp dir");

	QStringList testedFormats;
	QStringList problems;
	for (const auto &ext : SupportedAudioExtensions()) {
		const auto filePath = tmp.filePath(u"tone."_q + ext);
		if (!GenerateToneFile(filePath, ext, 800)) {
			// Some encoders (e.g. libmp3lame) may not be built into FFmpeg;
			// skip generation only when that specific encoder is absent.
			continue;
		}
		testedFormats.push_back(ext);
		const auto probe = ProbeAudioFile(filePath, true);
		if (!probe.ok || probe.durationMs < 400 || probe.sampleRate <= 0) {
			problems.push_back(ext + u": probe failed"_q);
			continue;
		}
		const auto check = VerifyAudioDecodeAndSeek(filePath, 300);
		if (!check.opened
			|| check.decodedFrames <= 0
			|| !check.seekSucceeded
			|| check.framesAfterSeek <= 0
			|| !check.reachedEof) {
			problems.push_back(ext + u": decode/seek/eof failed"_q);
		}
	}
	Check(!testedFormats.isEmpty() && problems.isEmpty(),
		"player ffmpeg: generated tones decode, seek and reach EOF",
		(u"tested=["_q + testedFormats.join(u","_q) + u"] "_q + problems.join(u"; "_q)).toStdString().c_str());

	// Missing and corrupted files fail cleanly without crashing.
	const auto corruptPath = tmp.filePath(u"corrupt.mp3"_q);
	{
		QFile f(corruptPath);
		f.open(QIODevice::WriteOnly);
		f.write("not valid audio data at all 1234567890");
	}
	const auto badProbe = ProbeAudioFile(corruptPath, true);
	const auto missingProbe = ProbeAudioFile(tmp.filePath(u"missing.flac"_q), true);
	Check(!badProbe.ok && !missingProbe.ok,
		"player ffmpeg: corrupt and missing files fail cleanly",
		"expected failure");
}

void TestPlayerEngineIsWired() {
	auto problems = QStringList();
	if (!ReadSource("data/data_audio_msg_id.h").contains(u"ForExternalSong"_q)) {
		problems.push_back(u"ForExternalSong"_q);
	}
	if (!ReadSource("media/streaming/media_streaming_player.cpp").contains(u"ForExternalSong"_q)) {
		problems.push_back(u"streaming song type"_q);
	}
	if (!ReadSource("media/player/media_player_instance.cpp").contains(u"playExternalSong"_q)) {
		problems.push_back(u"playExternalSong"_q);
	}
	if (!ReadSource("media/system_media_controls_manager.cpp").contains(u"EngineSystemMediaInfo"_q)) {
		problems.push_back(u"system media controls"_q);
	}
	if (!ReadSource("mainwidget.cpp").contains(u"external song open errors"_q)) {
		problems.push_back(u"mainwidget error guard"_q);
	}
	Check(problems.isEmpty(),
		"player engine: wired into Media::Player and SMTC/MPRIS",
		problems.join(u", "_q).toStdString().c_str());
}

void TestPlayerLibrarySortingAndGrouping() {
	using namespace MZGram::Player;
	auto mk = [](
			const QString &path,
			const QString &title,
			const QString &artist,
			const QString &album,
			int trackNum,
			qint64 durMs,
			qint64 added) {
		LocalTrack t;
		t.path = path;
		t.id = MakeLocalTrackId(path);
		t.folderPath = QFileInfo(path).absolutePath();
		t.folderName = QFileInfo(t.folderPath).fileName();
		t.title = title;
		t.artist = artist;
		t.album = album;
		t.trackNumber = trackNum;
		t.durationMs = durMs;
		t.addedSec = added;
		t.format = u"FLAC"_q;
		return t;
	};

	const std::vector<LocalTrack> tracks = {
		mk(u"/home/u/Music/Rock/02. Beta.flac"_q, u"Beta"_q, u"Zeppelin"_q, u"Vol 1"_q, 2, 240000, 100),
		mk(u"/home/u/Music/Rock/01. Alpha.flac"_q, u"Alpha"_q, u"Zeppelin"_q, u"Vol 1"_q, 1, 180000, 300),
		mk(u"/home/u/Music/Jazz/Night.mp3"_q, u"Night"_q, u"Miles"_q, u"Blue"_q, 1, 420000, 200),
	};

	// All 5 sort modes (ported from Android MusicLibraryTest).
	const auto byTitle = SelectLibraryTracks(tracks, LibrarySort::Title);
	const auto byArtist = SelectLibraryTracks(tracks, LibrarySort::Artist);
	const auto byAlbum = SelectLibraryTracks(tracks, LibrarySort::Album);
	const auto byNewest = SelectLibraryTracks(tracks, LibrarySort::Newest);
	const auto byDur = SelectLibraryTracks(tracks, LibrarySort::Duration);
	Check(byTitle[0].title == u"Alpha"_q && byTitle[2].title == u"Night"_q
		&& byArtist[0].artist == u"Miles"_q && byArtist[1].trackNumber == 1
		&& byAlbum[0].album == u"Blue"_q && byAlbum[1].trackNumber == 1
		&& byNewest[0].addedSec == 300 && byNewest[2].addedSec == 100
		&& byDur[0].durationMs == 420000 && byDur[2].durationMs == 180000,
		"player library: sorts by all 5 modes", "wrong sort order");

	// Folder search & time formatting.
	const auto foundRock = SelectLibraryTracks(tracks, LibrarySort::Title, u"rock"_q);
	Check(foundRock.size() == 2
		&& FormatTrackTime(185) == u"3:05"_q
		&& FormatTrackTime(3665) == u"1:01:05"_q,
		"player library: searches by folder and formats time",
		"wrong search/time");

	// Albums, artists, folders grouping & track-number order.
	const auto albums = GroupAlbums(tracks);
	const auto artists = GroupArtists(tracks);
	const auto folders = GroupFolders(tracks, u"/home/u"_q, u"/home/u/Music"_q);
	Check(albums.size() == 2
		&& albums[1].title == u"Vol 1"_q
		&& albums[1].tracks.size() == 2
		&& albums[1].tracks[0].trackNumber == 1
		&& artists.size() == 2
		&& folders.size() == 2
		&& ShortenFolderPath(u"/home/u/Music/Rock"_q, u"/home/u"_q, u"/home/u/Music"_q) == u"Music/Rock"_q,
		"player library: groups albums, artists and folders",
		"wrong grouping");

	// Index persistence round-trip.
	LibraryIndexSnapshot snap;
	snap.userFolders = { u"/home/u/Music/Rock"_q, u"/home/u/Music/Jazz"_q };
	snap.sort = LibrarySort::Newest;
	snap.tracks = tracks;
	const auto raw = SerializeLibraryIndex(snap);
	const auto restored = DeserializeLibraryIndex(raw);
	Check(restored.has_value()
		&& restored->sort == LibrarySort::Newest
		&& restored->userFolders.size() == 2
		&& restored->tracks.size() == 3
		&& restored->tracks[0].album == u"Vol 1"_q,
		"player library: index serialize/deserialize round-trip",
		"index mismatch");
}

void TestPlayerHybridPlaylists() {
	using namespace MZGram::Player;
	PlaylistsStore store;
	const auto plId = store.create(u"Road Trip"_q);
	Check(!plId.isEmpty() && store.create(u"road trip"_q).isEmpty(),
		"player playlists: create & reject case-insensitive duplicate",
		"duplicate check failed");
	Check(store.rename(plId, u"Night Drive"_q)
		&& store.find(plId)->name == u"Night Drive"_q,
		"player playlists: rename", "rename failed");

	LocalTrack local;
	local.path = u"/music/song.flac"_q;
	local.id = MakeLocalTrackId(local.path);
	local.title = u"Local Song"_q;
	local.artist = u"Local Band"_q;

	QueueTrack yt;
	yt.source = TrackSource::YouTube;
	yt.videoId = u"abc12345678"_q;
	yt.id = MakeYouTubeTrackId(yt.videoId);
	yt.title = u"Online Hit"_q;
	yt.artist = u"Online Star"_q;

	QueueTrack tg;
	tg.source = TrackSource::Telegram;
	tg.peerId = 55;
	tg.msgId = 77;
	tg.docId = 99;
	tg.id = MakeTelegramTrackId(55, 77, 99);
	tg.title = u"Chat Classic"_q;
	tg.artist = u"Channel"_q;

	store.addTrack(plId, local.toQueueTrack());
	store.addTrack(plId, yt);
	store.addTrack(plId, tg);
	store.toggleFavorite(yt);
	Check(store.isFavorite(yt.id) && store.find(plId)->trackIds.size() == 3,
		"player playlists: hybrid tracks and favorites", "add failed");

	// Reorder inside playlist.
	Check(store.moveTrack(plId, 2, 0) && store.find(plId)->trackIds[0] == tg.id,
		"player playlists: reorder tracks", "move failed");

	// Serialize, reload, resolve hybrid playlist (with & without local library).
	const auto bytes = store.serialize();
	PlaylistsStore reloaded;
	Check(reloaded.deserialize(bytes)
		&& reloaded.isFavorite(yt.id)
		&& reloaded.playlists().size() == 1,
		"player playlists: serialize/deserialize", "reload failed");

	const auto allResolved = reloaded.resolve(
		reloaded.find(plId)->trackIds,
		{ local });
	const auto onlineOnly = reloaded.resolve(
		reloaded.find(plId)->trackIds,
		{});
	Check(allResolved.size() == 3
		&& allResolved[0].isTelegram()
		&& allResolved[1].isLocal()
		&& allResolved[2].isYouTube()
		&& onlineOnly.size() == 2,
		"player playlists: resolves hybrid local+Telegram+YouTube tracks",
		"hybrid resolve mismatch");
}

void TestPlayerUnifiedSearch() {
	using namespace MZGram::Player;
	auto mk = [](
			TrackSource src,
			SearchKind kind,
			const QString &id,
			const QString &title,
			const QString &artist,
			qint64 durMs) {
		SearchItem it;
		it.source = src;
		it.kind = kind;
		it.id = id;
		it.title = title;
		it.artist = artist;
		it.durationMs = durMs;
		it.track.source = src;
		it.track.id = id;
		it.track.title = title;
		it.track.artist = artist;
		it.track.durationMs = durMs;
		return it;
	};

	// Deduplication: exact copy (Official Audio + - Topic) dropped, Remix & Live kept!
	const std::vector<SearchItem> raw = {
		mk(TrackSource::Local, SearchKind::Tracks, u"local:1"_q, u"Walk"_q, u"Pantera"_q, 315000),
		mk(TrackSource::YouTube, SearchKind::Tracks, u"yt:copy1"_q, u"Walk (Official Audio)"_q, u"Pantera - Topic"_q, 316000),
		mk(TrackSource::YouTube, SearchKind::Tracks, u"yt:remix"_q, u"Walk (Remix)"_q, u"Pantera"_q, 315000),
		mk(TrackSource::Telegram, SearchKind::Tracks, u"tg:live"_q, u"Walk (Live)"_q, u"Pantera"_q, 340000),
	};
	const auto deduped = DeduplicateSearchItems(raw);
	Check(deduped.size() == 3
		&& deduped[0].source == TrackSource::Local
		&& deduped[1].id == u"yt:remix"_q
		&& deduped[2].id == u"tg:live"_q,
		"player search: deduplicates copies while keeping remix and live",
		"wrong dedup result");

	// Coordinator: stale generation rejected, one source failing doesn't hurt others.
	SearchCoordinator coord;
	const auto gen1 = coord.startSearch(u"old"_q, SearchSource::All, SearchKind::All);
	const auto gen2 = coord.startSearch(u"pantera"_q, SearchSource::All, SearchKind::All);
	Check(!coord.acceptResults(gen1, TrackSource::YouTube, { raw[2] }),
		"player search: rejects stale generation response", "accepted stale");
	Check(coord.acceptResults(gen2, TrackSource::Local, { raw[0] })
		&& coord.markError(gen2, TrackSource::YouTube, u"YouTube"_q)
		&& coord.acceptResults(gen2, TrackSource::Telegram, { raw[3] }),
		"player search: isolates failed source without dropping others", "error isolation failed");
	const auto merged = coord.mergedResults();
	Check(merged.size() == 2 && coord.errorFor(TrackSource::YouTube) == u"YouTube"_q,
		"player search: merges surviving sources cleanly", "wrong merged count");

	// Filter by source & kind.
	coord.setFilter(SearchSource::Telegram, SearchKind::Tracks);
	Check(coord.mergedResults().size() == 1
		&& coord.mergedResults()[0].source == TrackSource::Telegram,
		"player search: filters by source and kind", "wrong filter result");
}

void TestPlayerYouTubeParsingAndCache() {
	using namespace MZGram::Player;
	// Duration parsing & thumbnail upgrades (ported from YouTubeMusicClientTest).
	Check(ParseYouTubeDurationMs(u"3:35"_q) == 215000
		&& ParseYouTubeDurationMs(u"1:01:05"_q) == 3665000
		&& ParseYouTubeDurationMs(u"invalid"_q) == 0,
		"player youtube: parses duration formats", "bad duration");
	Check(UpgradeYouTubeThumbnailUrl(u"https://lh3.googleusercontent.com/abc=w120-h120-l90-rj"_q, true)
			== u"https://lh3.googleusercontent.com/abc=w1080-h1080-l90-rj"_q
		&& UpgradeYouTubeThumbnailUrl(u"https://i.ytimg.com/vi/abc/mqdefault.jpg"_q, true)
			== u"https://i.ytimg.com/vi/abc/hqdefault.jpg"_q
		&& ListYouTubeThumbnailUrl(u"https://lh3.googleusercontent.com/abc=w1080-h1080-l90-rj"_q)
			== u"https://lh3.googleusercontent.com/abc=w360-h360-l90-rj"_q,
		"player youtube: upgrades and downscales thumbnail urls", "bad thumb url");

	// Saved search response (top result musicCardShelfRenderer).
	const QByteArray searchJson = R"JSON({
		"contents": {
			"tabbedSearchResultsRenderer": {
				"tabs": [{
					"tabRenderer": {
						"content": {
							"sectionListRenderer": {
								"contents": [{
									"musicCardShelfRenderer": {
										"title": { "runs": [{ "text": "Get Lucky", "navigationEndpoint": { "watchEndpoint": { "videoId": "4D7u5KF7SP8" } } }] },
										"subtitle": { "runs": [{ "text": "Song" }, { "text": " • " }, { "text": "Daft Punk", "navigationEndpoint": { "browseEndpoint": { "browseId": "UC_kRDKYrUlrbtrSiyu5Tflg" } } }, { "text": " • " }, { "text": "4:08" }] },
										"thumbnail": { "musicThumbnailRenderer": { "thumbnail": { "thumbnails": [{ "url": "https://lh3.googleusercontent.com/thumb=w120-h120", "width": 120 }] } } }
									}
								}]
							}
						}
					}
				}]
			}
		}
	})JSON";
	const auto sItems = ParseYouTubeSearchResponse(searchJson);
	Check(sItems.size() == 1
		&& sItems[0].title == u"Get Lucky"_q
		&& sItems[0].artist == u"Daft Punk"_q
		&& sItems[0].track.videoId == u"4D7u5KF7SP8"_q
		&& sItems[0].durationMs == 248000,
		"player youtube: parses top result card shelf search response", "search parse failed");

	// Saved player response: picks mp4 when preferMp4=true and webm when false,
	// rejects DRM & LOGIN_REQUIRED cleanly.
	const QByteArray playerOk = R"JSON({
		"playabilityStatus": { "status": "OK" },
		"streamingData": {
			"adaptiveFormats": [
				{ "mimeType": "audio/mp4; codecs=\"mp4a.40.2\"", "bitrate": 130000, "contentLength": "3000000", "approxDurationMs": "248000", "url": "https://example.com/a.m4a" },
				{ "mimeType": "audio/webm; codecs=\"opus\"", "bitrate": 140000, "contentLength": "2800000", "approxDurationMs": "248000", "url": "https://example.com/a.webm" },
				{ "mimeType": "audio/mp4; codecs=\"mp4a.40.2\"", "bitrate": 256000, "contentLength": "5000000", "drmFamilies": ["WIDEVINE"], "url": "https://example.com/drm.m4a" }
			]
		}
	})JSON";
	const auto mp4 = ParseYouTubePlayerResponse(playerOk, true, u"UA"_q);
	const auto webm = ParseYouTubePlayerResponse(playerOk, false, u"UA"_q);
	Check(mp4.ok && mp4.stream.isMp4() && mp4.stream.extension() == u".m4a"_q && mp4.stream.bitrate == 130000
		&& webm.ok && !webm.stream.isMp4() && webm.stream.extension() == u".webm"_q,
		"player youtube: selects m4a/webm and skips DRM streams", "stream selection failed");

	const QByteArray playerBlocked = R"JSON({
		"playabilityStatus": { "status": "LOGIN_REQUIRED", "reason": "Sign in to confirm you're not a bot" }
	})JSON";
	const auto blocked = ParseYouTubePlayerResponse(playerBlocked, false, u"UA"_q);
	Check(!blocked.ok && blocked.unavailable && blocked.playabilityStatus == u"LOGIN_REQUIRED"_q,
		"player youtube: marks bot-check/login-required tracks unavailable", "expected unavailable");

	// Radio mix response.
	const QByteArray radioJson = R"JSON({
		"contents": {
			"playlistPanelRenderer": {
				"contents": [
					{ "playlistPanelVideoRenderer": { "videoId": "abc12345678", "title": { "runs": [{ "text": "Radio Hit" }] }, "shortBylineText": { "runs": [{ "text": "Synth Artist" }] }, "lengthText": { "runs": [{ "text": "3:20" }] } } }
				]
			}
		}
	})JSON";
	const auto radio = ParseYouTubeRadioResponse(radioJson);
	Check(radio.size() == 1 && radio[0].track.videoId == u"abc12345678"_q && radio[0].durationMs == 200000,
		"player youtube: parses radio mix response", "radio parse failed");

	// 150 MB LRU disk cache eviction.
	const auto mb = qint64(1024 * 1024);
	std::vector<CacheFileEntry> files = {
		{ u"oldest.webm"_q, 60 * mb, 100 },
		{ u"mid.webm"_q, 60 * mb, 200 },
		{ u"newest.webm"_q, 60 * mb, 300 },
	};
	const auto evict = SelectCacheFilesToEvict(files, 150 * mb, 120 * mb);
	Check(evict.size() == 1 && evict[0] == u"oldest.webm"_q,
		"player youtube: 150 MB LRU cache evicts oldest files down to target",
		"wrong cache eviction");

	Check(ThumbRetryDelayMs(1, false) > 0
		&& ThumbRetryDelayMs(2, false) > ThumbRetryDelayMs(1, false)
		&& ThumbRetryDelayMs(3, false) > ThumbRetryDelayMs(2, false)
		&& ThumbRetryDelayMs(4, false) > ThumbRetryDelayMs(3, false)
		&& ThumbRetryDelayMs(1000, false) == ThumbRetryDelayMs(4, false),
		"player youtube: a cover that failed is asked for again, less and less often",
		"wrong cover retry delays");
	Check(ThumbRetryDelayMs(1, true) < 0,
		"player youtube: a cover that isn't there is not asked for again",
		"missing cover is requested again");
}

void TestPlayerDownloadsAndTags() {
	using namespace MZGram::Player;

	// 1. Windows filename sanitization & reserved device names.
	Check(
		SanitizeDownloadBaseName(u"AC/DC: Live?"_q, u"Back*In<Black>."_q)
			== u"AC DC Live - Back In Black"_q
			&& SanitizeDownloadBaseName(QString(), u"CON"_q) == u"CON_"_q
			&& SanitizeDownloadBaseName(QString(), u"nul.txt"_q) == u"nul.txt_"_q
			&& SanitizeDownloadBaseName(QString(), u"COM1"_q) == u"COM1_"_q
			&& SanitizeDownloadBaseName(QString(), u"LPT9"_q) == u"LPT9_"_q
			&& SanitizeDownloadBaseName(QString(), u"   ..."_q) == u"track"_q,
		"player downloads: Windows filename sanitization and reserved names",
		"sanitization mismatch");

	// 2. videoId registry & collision-free naming for tracks with identical titles.
	QTemporaryDir tmp;
	Check(tmp.isValid(), "player downloads: temporary dir created", "");
	DownloadsRegistry reg;
	const auto path1 = BuildUniqueDownloadPath(
		tmp.path(), u"Daft Punk"_q, u"Get Lucky"_q, u"m4a"_q, u"vidAAAAAAAA"_q, reg.records());
	{
		QFile f(path1);
		f.open(QIODevice::WriteOnly);
		f.write("dummy1");
	}
	reg.registerRecord(DownloadedRecord{
		.videoId = u"vidAAAAAAAA"_q,
		.filePath = path1,
		.title = u"Get Lucky"_q,
		.artist = u"Daft Punk"_q,
		.album = u"RAM"_q,
		.durationSec = 248,
	});
	const auto path2 = BuildUniqueDownloadPath(
		tmp.path(), u"Daft Punk"_q, u"Get Lucky"_q, u"m4a"_q, u"vidBBBBBBBB"_q, reg.records());
	Check(
		path1 != path2 && path2.endsWith(u"Daft Punk - Get Lucky (2).m4a"_q),
		"player downloads: different videoId with same title never overwrites",
		path2.toStdString().c_str());

	// Registry round-trip and disk check.
	DownloadsRegistry reg2;
	reg2.parse(reg.serialize());
	Check(
		reg2.findPath(u"vidAAAAAAAA"_q, true) == path1
			&& reg2.findPath(u"vidBBBBBBBB"_q, true).isEmpty()
			&& reg2.findVideoIdByPath(path1) == u"vidAAAAAAAA"_q,
		"player downloads: registry persists and recognizes by videoId",
		"registry round-trip failed");

	// 3. Real FFmpeg M4A tone -> MP4 ilst + stco shift + cover PNG -> FFmpeg probe & decode/seek.
	static const unsigned char kTinyPng[] = {
		0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,
		0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
		0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
		0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53,
		0xDE, 0x00, 0x00, 0x00, 0x0C, 0x49, 0x44, 0x41,
		0x54, 0x08, 0xD7, 0x63, 0xF8, 0xCF, 0xC0, 0x00,
		0x00, 0x03, 0x01, 0x01, 0x00, 0x18, 0xDD, 0x8D,
		0xB0, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E,
		0x44, 0xAE, 0x42, 0x60, 0x82
	};
	const auto tinyPng = QByteArray(
		reinterpret_cast<const char*>(kTinyPng),
		sizeof(kTinyPng));

	const auto m4aPart = tmp.path() + u"/tone.m4a.part"_q;
	const auto m4aFinal = tmp.path() + u"/Artist - Song.m4a"_q;
	const auto genM4a = tmp.path() + u"/gen.m4a"_q;
	Check(GenerateToneFile(genM4a, u"m4a"_q, 900), "player downloads: generate m4a tone", "");
	QFile::copy(genM4a, m4aPart);
	const auto partSize = QFileInfo(m4aPart).size();

	// 4. Aborted / truncated download leaves zero corrupt files.
	auto err = QString();
	const auto badFinal = tmp.path() + u"/truncated.m4a"_q;
	const auto truncOk = FinalizeAtomicDownload(
		m4aPart,
		badFinal,
		partSize + 512,
		AudioTagData{ .title = u"Bad"_q },
		&err);
	Check(
		!truncOk && !QFileInfo::exists(m4aPart) && !QFileInfo::exists(badFinal),
		"player downloads: size mismatch deletes temp file and leaves no corrupt output",
		err.toStdString().c_str());

	// 5. Full atomic finalize + tag injection + FFmpeg readback + decode/seek.
	QFile::copy(genM4a, m4aPart);
	const AudioTagData tags{
		.title = u"Kyiv Night"_q,
		.artist = u"Okean Test"_q,
		.album = u"Single 2026"_q,
		.coverBytes = tinyPng,
	};
	const auto finOk = FinalizeAtomicDownload(m4aPart, m4aFinal, partSize, tags, &err);
	const auto probed = ProbeAudioFile(m4aFinal, true);
	const auto decoded = VerifyAudioDecodeAndSeek(m4aFinal, 300);
	Check(
		finOk
			&& !QFileInfo::exists(m4aPart)
			&& probed.ok
			&& probed.title == u"Kyiv Night"_q
			&& probed.artist == u"Okean Test"_q
			&& probed.album == u"Single 2026"_q
			&& probed.coverBytes == tinyPng
			&& decoded.opened && decoded.seekSucceeded && decoded.reachedEof,
		"player downloads: atomic M4A finalize injects tags/cover without re-encoding and keeps playback intact",
		err.toStdString().c_str());

	// 6. MP3 ID3v2.3 injection preserves audio payload verbatim.
	QByteArray fakeMp3;
	fakeMp3.append("ID3", 3);
	fakeMp3.append(char(3));
	fakeMp3.append(char(0));
	fakeMp3.append(char(0));
	fakeMp3.append(QByteArray(4, '\0')); // 0-byte tag
	const auto audioPayload = QByteArray(128, '\xFF');
	fakeMp3.append(audioPayload);
	const auto taggedMp3 = InjectMp3Tags(fakeMp3, tags);
	Check(
		taggedMp3.startsWith("ID3\x03\x00\x00")
			&& taggedMp3.endsWith(audioPayload)
			&& taggedMp3.contains("TIT2")
			&& taggedMp3.contains("TPE1")
			&& taggedMp3.contains("TALB")
			&& taggedMp3.contains("APIC"),
		"player downloads: MP3 ID3v2.3 writer embeds tags/cover and keeps audio bytes verbatim",
		"mp3 injection mismatch");
}

void TestPlayerStatsAndLargeLibrary() {
	using namespace MZGram::Player;

	// 1. Android ListeningStatsTest port: case merging, Topic stripping, period filtering.
	const qint64 nowMs = 1770000000000LL;
	const qint64 dayMs = 86400000LL;
	std::vector<PlayEvent> events = {
		{ nowMs - 3600000LL, FormatStatDayKey(nowMs), u"Walk"_q, u"PANTERA"_q, u"Vulgar Display"_q, u"Metal"_q, 315, QString(), QString() },
		{ nowMs - 2 * dayMs, FormatStatDayKey(nowMs - 2 * dayMs), u"walk"_q, u"Pantera"_q, u"Vulgar Display"_q, u"Metal"_q, 315, QString(), QString() },
		{ nowMs - 4 * dayMs, FormatStatDayKey(nowMs - 4 * dayMs), u"Cemetery Gates"_q, u"Pantera - Topic"_q, u"Cowboys"_q, u"Metal"_q, 420, QString(), QString() },
		{ nowMs - 20 * dayMs, FormatStatDayKey(nowMs - 20 * dayMs), u"Old Track"_q, u"Another Band"_q, u"Older"_q, u"Rock"_q, 200, QString(), QString() },
	};
	const auto week = AggregateRecap(events, ListeningPeriod::Week, nowMs);
	const auto month = AggregateRecap(events, ListeningPeriod::Month, nowMs);
	Check(
		week.totalPlays == 3
			&& week.uniqueArtists == 1
			&& week.topArtists.size() == 1
			&& week.topArtists[0].title == u"Pantera"_q
			&& week.topArtists[0].plays == 3
			&& week.topTracks.size() == 2
			&& week.topTracks[0].title == u"Walk"_q
			&& week.topTracks[0].plays == 2
			&& month.totalPlays == 4
			&& month.uniqueArtists == 2,
		"player stats: Recap merges artist/title casing, strips Topic, and filters periods",
		"recap aggregation mismatch");

	// JSONL round-trip & 6000-event trimming.
	QByteArray jsonl;
	for (const auto &ev : events) {
		jsonl.append(SerializePlayEventLine(ev));
		jsonl.append('\n');
	}
	const auto parsed = ParsePlayEventsJsonl(jsonl);
	Check(
		parsed.size() == events.size() && parsed[2].artist == u"Pantera - Topic"_q,
		"player stats: JSONL serialization round-trips cleanly",
		"jsonl parse mismatch");

	std::vector<PlayEvent> bigEvents(6250);
	for (auto i = 0; i != 6250; ++i) {
		bigEvents[i].timestampMs = nowMs + i;
		bigEvents[i].title = QStringLiteral("Track %1").arg(i);
	}
	const auto trimmed = TrimPlayEvents(std::move(bigEvents), kMaxListeningEvents);
	Check(
		int(trimmed.size()) == kMaxListeningEvents
			&& trimmed.front().title == u"Track 250"_q
			&& trimmed.back().title == u"Track 6249"_q,
		"player stats: trims event log to 6000 newest events",
		"trim mismatch");

	// 2. 5000-track library sorting, grouping, and virtualized visible range check.
	std::vector<LocalTrack> fiveK;
	fiveK.reserve(5000);
	for (auto i = 0; i != 5000; ++i) {
		LocalTrack t;
		t.id = QStringLiteral("local:%1").arg(i);
		t.path = QStringLiteral("C:/Music/Album%1/Track%2.mp3").arg(i % 100).arg(i);
		t.title = QStringLiteral("Song Title %1").arg(i, 4, 10, QLatin1Char('0'));
		t.artist = QStringLiteral("Artist %1").arg(i % 50);
		t.album = QStringLiteral("Album %1").arg(i % 100);
		t.folderPath = QStringLiteral("C:/Music/Album%1").arg(i % 100);
		t.durationMs = (120 + (i % 240)) * 1000;
		t.addedSec = 1700000000 + i;
		fiveK.push_back(std::move(t));
	}
	const auto sorted = SelectLibraryTracks(fiveK, LibrarySort::Title, QString());
	const auto albums = GroupAlbums(fiveK);
	const auto artists = GroupArtists(fiveK);
	const auto vis = VisibleRows(150000, 150800, 56, int(sorted.size()));
	Check(
		sorted.size() == 5000
			&& albums.size() == 100
			&& artists.size() == 50
			&& (vis.till - vis.from) > 0
			&& (vis.till - vis.from) <= 20,
		"player virtualization: 5000 tracks sort/group cleanly and paint only visible rows",
		"5000-track check failed");
}

void TestPlayerQueueAccountAndRestoreRules() {
	using namespace MZGram::Player;
	QueueTrack tg;
	tg.source = TrackSource::Telegram;
	tg.peerId = 777000;
	tg.msgId = 42;
	tg.docId = 9001;
	tg.accountUserId = 123456789LL;
	tg.id = MakeTelegramTrackId(tg.peerId, tg.msgId, tg.docId);
	tg.title = u"Saved Song"_q;
	tg.artist = u"Artist"_q;
	tg.durationMs = 180000;

	QueueModel q;
	q.setQueue({ tg }, 0, u"Chat"_q);
	const auto json = q.serialize(45000);
	const auto restored = QueueModel::Deserialize(json);
	Check(
		restored.has_value()
			&& restored->tracks.size() == 1
			&& restored->tracks[0].accountUserId == 123456789LL
			&& restored->positionMs == 45000,
		"queue preserves accountUserId and position across restarts",
		"queue uid/pos mismatch");

	const auto legacyJson = QByteArray(
		R"({"v":1,"current":0,"positionMs":5000,"tracks":[{"src":"telegram","id":"tg:777000:42:9001","peer":777000,"msg":42,"doc":9001,"t":"Old"}]})");
	const auto legacy = QueueModel::Deserialize(legacyJson);
	Check(
		legacy.has_value()
			&& legacy->tracks.size() == 1
			&& legacy->tracks[0].accountUserId == 0,
		"legacy queue JSON without uid still deserializes cleanly",
		"legacy queue deserialize failed");

	PlaylistsStore store;
	store.toggleFavorite(tg);
	const auto pid = store.create(u"Mix"_q);
	store.addTrack(pid, tg);
	PlaylistsStore reloaded;
	const auto okReload = reloaded.deserialize(store.serialize());
	const auto resolved = reloaded.resolve(reloaded.favorites(), {});
	Check(
		okReload
			&& resolved.size() == 1
			&& resolved[0].accountUserId == 123456789LL,
		"playlists preserve Telegram accountUserId",
		"playlists uid mismatch");
}

void TestPlayerDownloadsFolderPersistence() {
	using namespace MZGram::Player;
	LibraryIndexSnapshot snap;
	snap.downloadsFolder = u"D:/MyMusic/CustomDownloads"_q;
	snap.userFolders = { u"D:/Archive"_q };
	snap.sort = LibrarySort::Newest;
	LocalTrack lt;
	lt.path = u"D:/Archive/song.flac"_q;
	lt.title = u"Keep Me"_q;
	snap.tracks.push_back(lt);

	const auto bytes = SerializeLibraryIndex(snap);
	const auto parsed = DeserializeLibraryIndex(bytes);
	Check(
		parsed.has_value()
			&& parsed->downloadsFolder == u"D:/MyMusic/CustomDownloads"_q
			&& parsed->userFolders.size() == 1
			&& parsed->sort == LibrarySort::Newest
			&& parsed->tracks.size() == 1
			&& parsed->tracks[0].title == u"Keep Me"_q,
		"library index persists custom downloadsFolder alongside folders and tracks",
		"downloadsFolder round-trip failed");

	// Legacy index JSON without downloadsFolder still loads cleanly without data loss.
	const auto legacy = DeserializeLibraryIndex(QByteArray(
		R"({"v":1,"sort":2,"folders":["C:/OldMusic"],"tracks":[{"p":"C:/OldMusic/a.mp3","t":"Legacy"}]})"));
	Check(
		legacy.has_value()
			&& legacy->downloadsFolder.isEmpty()
			&& legacy->sort == LibrarySort::Album
			&& legacy->userFolders.size() == 1
			&& legacy->tracks.size() == 1
			&& legacy->tracks[0].title == u"Legacy"_q,
		"legacy library index without downloadsFolder loads without loss",
		"legacy library index failed");
}

int main(int argc, char **argv) {
	if (argc == 9 && std::string(argv[1]) == "--verify-download") {
		using namespace MZGram::Player;
		const auto partPath = QString::fromUtf8(argv[2]);
		const auto finalPath = QString::fromUtf8(argv[3]);
		const auto title = QString::fromUtf8(argv[4]);
		const auto artist = QString::fromUtf8(argv[5]);
		const auto album = QString::fromUtf8(argv[6]);
		const auto coverPath = QString::fromUtf8(argv[7]);
		const auto expectedSec = std::atoi(argv[8]);
		QByteArray coverBytes;
		if (!coverPath.isEmpty()) {
			QFile cf(coverPath);
			if (cf.open(QIODevice::ReadOnly)) {
				coverBytes = cf.readAll();
			}
		}
		const auto size = QFileInfo(partPath).size();
		QString err;
		const auto okFin = FinalizeAtomicDownload(
			partPath,
			finalPath,
			size,
			AudioTagData{
				.title = title,
				.artist = artist,
				.album = album,
				.coverBytes = coverBytes,
			},
			&err);
		if (!okFin) {
			std::fprintf(stderr, "FAIL FinalizeAtomicDownload: %s\n", err.toUtf8().constData());
			return 2;
		}
		const auto probe = ProbeAudioFile(finalPath, true);
		const auto seekTarget = std::max<qint64>(1000, probe.durationMs / 2);
		const auto dec = VerifyAudioDecodeAndSeek(finalPath, seekTarget);
		const auto durSec = int(probe.durationMs / 1000);
		const auto durMatch = (expectedSec <= 0) || (std::abs(durSec - expectedSec) <= 3);
		const auto tagsMatch = (probe.title == title) && (probe.artist == artist)
			&& (album.isEmpty() || probe.album == album)
			&& (coverBytes.size() <= 16 || !probe.coverBytes.isEmpty());
		std::printf(
			"VERIFY file=%s dur=%ds (expected=%ds) title=%s artist=%s album=%s cover=%dB opened=%d seek=%d eof=%d frames=%d\n",
			finalPath.toUtf8().constData(),
			durSec,
			expectedSec,
			probe.title.toUtf8().constData(),
			probe.artist.toUtf8().constData(),
			probe.album.toUtf8().constData(),
			int(probe.coverBytes.size()),
			int(dec.opened),
			int(dec.seekSucceeded),
			int(dec.reachedEof),
			dec.decodedFrames);
		return (probe.ok && durMatch && tagsMatch && dec.opened && dec.seekSucceeded && dec.reachedEof) ? 0 : 3;
	}
	const auto tests = std::vector<std::function<void()>>{
		TestStripDoesNothingWhenOff,
		TestStripRemovesCombiningMarksWhenOn,
		TestStripLeavesPlainTextUnchanged,
		TestStripHandlesEmpty,
		TestEveryPhraseInBothLanguages,
		TestTranslatePicksTheLanguage,
		TestEveryUsedKeyIsInTheTable,
		TestProtectedContentFollowsTheSwitch,
		TestProtectedCopyPlan,
		TestProtectedContentIsWired,
		TestArchiveRules,
		TestKeepFrom,
		TestArchiveIsForEveryChat,
		TestArchiveMediaHasNoQuota,
		TestArchiveLimits,
		TestArchiveCounters,
		TestArchiveLevelsAreWired,
		TestPeerIdFormat,
		TestPeerIdIsWired,
		TestOwnPeerId,
		TestRunesFontWired,
		TestAiBarLayout,
		TestAiSelectedMessages,
		TestPlayerRules,
		TestPlayerScheme,
		TestPlayerLyrics,
		TestPlayerUpscale,
		TestPlayerIsWired,
		TestPlayerQueueOperations,
		TestPlayerQueueOrderAndRepeat,
		TestPlayerQueuePersistence,
		TestPlayerHttpRangeAndErrorGuard,
		TestPlayerAudioFormatsDecodeAndSeek,
		TestPlayerEngineIsWired,
		TestPlayerLibrarySortingAndGrouping,
		TestPlayerHybridPlaylists,
		TestPlayerUnifiedSearch,
		TestPlayerYouTubeParsingAndCache,
		TestPlayerDownloadsAndTags,
		TestPlayerStatsAndLargeLibrary,
		TestPlayerQueueAccountAndRestoreRules,
		TestPlayerDownloadsFolderPersistence,
		TestAdsAndPopups,
		TestEraseLocalDatabase,
		TestNoPrivacyDuplicates,
		TestPresenceRules,
		TestPresenceIsWired,
		TestSettingsAreTopicPages,
		TestUpdateVersions,
		TestUpdateParse,
		TestUpdateOffer,
		TestUpdateDue,
		TestUpdateIsWired,
		TestSelfUpdateArchiveChoice,
		TestSelfUpdateOnlyThisRepository,
		TestSelfUpdateFollowsGitHubRedirect,
		TestSelfUpdateFailureReasons,
		TestSelfUpdateFailureTexts,
		TestUpdateButtonHookStaysInTests,
		TestSelfUpdateChecksum,
		TestSelfUpdateEntries,
		TestSelfUpdateEntryTypes,
		TestUpdaterBackupFolderIsShared,
		TestSelfUpdatePreparedCode,
		TestUpdateInstallRollsBack,
		TestReleasesCarryTheUpdater,
		TestBrandingRules,
		TestBrandingPhrases,
		TestBrandingIsWired,
		TestLinuxArm64IsBuilt,
		TestFeaturesFile,
		TestLocalPinsRule,
		TestLocalPinsSortPosition,
		TestLocalPinsStorage,
		TestLocalPinsAreWired,
		TestEveryPhraseInEveryLanguage,
		TestLanguageChoice,
		TestLanguagePickerIsWired,
		TestLastSeenIsPlain,
		TestDeletedChatStays,
		TestDeletedInAlbum,
		TestSaveKeptMedia,
		TestManualUpdateCheck,
		TestMZGramTextsAreInTheMZGramLanguage,
		TestIpcLinkStaysOneRecord,
		TestIpcLocalFilesWithLinkAreDropped,
		TestIpcRulesAreWired,
		TestUrlSchemeRules,
#ifdef _WIN32
		TestUrlSchemeKeepsTelegramDesktop,
		TestUrlSchemeCleansUpTelegramKeys,
#endif // _WIN32
		TestUrlSchemeIsWired,
		TestAiProviders,
		TestAiDefaultProvider,
		TestAiComposeText,
		TestAiScriptString,
		TestAiInsertScript,
		TestAiStatus,
		TestAiNavigation,
		TestAiTexts,
		TestAiIsWired,
		TestAiAttachmentKinds,
		TestAiChooseAttachments,
		TestAiFileScripts,
		TestAiGiveFiles,
		TestAiParsePick,
		TestAiMenuButtons,
		TestHiddenSettingsRows,
		TestUnblockFiles,
		TestMessageMenuItems,
		TestArchiveWipe,
		TestArchiveSize,
		TestConfirmBoxesClose,
		TestMaterialPaletteDerive,
		TestMaterialIsWired,
	};
	for (const auto &test : tests) {
		test();
	}
	std::printf("\n%d/%d passed\n", total - failures, total);
	return failures ? 1 : 0;
}
