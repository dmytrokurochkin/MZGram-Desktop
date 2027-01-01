/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_lang.h"

#include "base/basic_types.h"
#include "base/options.h"

#include <cstring>
#include <map>
#include <string>

namespace MZGram {
namespace {

// Every MZGram text shown to the user, in English and Ukrainian; the
// other languages are in mzgram_lang_translations.cpp.
// Placeholders are Qt's %1, %2.
const std::vector<Phrase> kPhrases = {
	// Settings > MZGram: sections.
	{ "settings_title", "MZGram", "MZGram" },
	{ "section_archive", "Archive", "Архів" },
	{ "section_ghost_mode", "Ghost Mode", "Режим привида" },
	{ "section_message_menu", "Message menu", "Меню повідомлення" },
	{ "section_media_calls", "Media and calls", "Медіа і дзвінки" },
	{ "section_interface", "Interface", "Інтерфейс" },
	{ "section_ads_filters", "Ads and filters", "Реклама і фільтри" },

	// Archive.
	{ "save_deleted_messages",
		"Save deleted messages",
		"Зберігати видалені повідомлення" },
	{ "save_edit_history", "Save edit history", "Зберігати історію редагувань" },
	{ "save_archive_media", "Save media", "Зберігати медіа" },
	{ "save_formatting", "Save formatting", "Зберігати форматування" },
	{ "save_reactions", "Save reactions", "Зберігати реакції" },
	{ "save_for_bots", "Save in chats with bots", "Зберігати в чатах з ботами" },
	{ "keep_from_title", "Keep messages", "Зберігати повідомлення" },
	{ "keep_from_users", "From users", "Від користувачів" },
	{ "keep_from_bots", "From bots", "Від ботів" },
	{ "keep_from_groups", "In groups", "У групах" },
	{ "keep_from_channels", "In channels", "У каналах" },
	{ "keep_from_info", "A bot's messages follow From bots in every chat; other messages follow the kind of chat: a private chat, a group or a channel. Turning one off stops new saves; what is already kept stays.", "Повідомлення бота в будь-якому чаті йдуть за «Від ботів»; інші за типом чату: особистий чат, група чи канал. Вимкнення зупиняє нове збереження; уже збережене лишається." },
	{ "deleted_mark_text", "Deleted mark", "Позначка видаленого" },
	{ "edited_mark_text", "Edited mark", "Позначка редагованого" },
	{ "semi_transparent_deleted",
		"Semi-transparent deleted messages",
		"Напівпрозорі видалені повідомлення" },
	{ "archive_mark_info",
		"Shown before the time of another person's message. Any text; "
		"leave empty for none.",
		"Показується перед часом чужого повідомлення. Будь-який текст; "
		"порожньо, щоб не показувати." },
	{ "archive_look_info",
		"The marks are shown before the time of another person's deleted "
		"or edited message. Deleted messages kept in the chat are drawn at "
		"75% opacity.",
		"Позначки показуються перед часом чужого видаленого чи "
		"редагованого повідомлення. Видалені повідомлення, що лишаються в "
		"чаті, малюються з непрозорістю 75%." },
	{ "archive_info",
		"In every private chat, group, channel and secret chat, other "
		"people's deleted messages, earlier versions of their edited "
		"messages and their view-once media are kept. Your own messages "
		"are not. Everything is saved on this device, in an unencrypted "
		"database, and stays after a restart.",
		"У всіх приватних чатах, групах, каналах і секретних чатах "
		"зберігаються чужі видалені повідомлення, попередні версії їхніх "
		"відредагованих повідомлень і їхні одноразові медіа. Ваші власні "
		"повідомлення не зберігаються. Усе зберігається на цьому пристрої "
		"в незашифрованій базі і лишається після перезапуску." },
	{ "saved_media_note",
		"Other people's photos, voice messages, round videos, view-once "
		"media, videos and files are saved to Downloads/MZGram/Saved "
		"Attachments as they arrive, of any size. There is no total quota, "
		"and saved files are never deleted on their own. Formatting and "
		"reactions are kept with the text; chats with bots are saved only "
		"while their switch is on.",
		"Чужі фото, голосові, відеоповідомлення, одноразові медіа, відео і "
		"файли зберігаються в Downloads/MZGram/Saved Attachments, щойно "
		"надходять, будь-якого розміру. Загальної квоти немає, і збережені "
		"файли ніколи не видаляються самі. Форматування і реакції "
		"зберігаються разом з текстом; чати з ботами зберігаються, лише поки "
		"їхній перемикач увімкнений." },
	{ "export_archive", "Export archive", "Експортувати архів" },
	{ "erase_local_database",
		"Clear Telegram local database",
		"Стерти локальну базу Telegram" },
	{ "erase_local_database_button", "Clear and restart", "Стерти й перезапустити" },
	{ "erase_local_database_info",
		"Clears Telegram's cache on this device and restarts the app; "
		"messages and chats load again from the server. The MZGram archive "
		"is not cleared.",
		"Стирає кеш Telegram на цьому пристрої і перезапускає застосунок; "
		"повідомлення й чати знову завантажаться з сервера. Архів MZGram не "
		"стирається." },
	{ "erase_local_database_confirm",
		"This clears Telegram's local cache on this device and restarts the "
		"app; messages and chats then load again from the server. The MZGram "
		"archive (kept deleted and edited messages, and the Saved Attachments "
		"folder) is NOT cleared; use \"Clear archive\" for that. A message "
		"deleted on the server while the app restarts is not kept.",
		"Буде стерто локальний кеш Telegram на цьому пристрої і "
		"перезапущено застосунок; повідомлення й чати потім знову "
		"завантажаться з сервера. Архів MZGram (збережені видалені й "
		"редаговані повідомлення і тека Saved Attachments) НЕ стирається; "
		"для нього є \"Очистити архів\". Повідомлення, видалене на сервері, "
		"поки застосунок перезапускається, не збережеться." },
	{ "import_archive", "Import archive", "Імпортувати архів" },
	{ "export_archive_title", "Export MZGram archive", "Експорт архіву MZGram" },
	{ "import_archive_title", "Import MZGram archive", "Імпорт архіву MZGram" },
	{ "sqlite_database_filter", "SQLite database (*.db)", "База даних SQLite (*.db)" },
	{ "archive_exported", "Archive exported.", "Архів експортовано." },
	{ "archive_export_failed", "Could not export the archive.", "Не вдалося експортувати архів." },
	{ "archive_imported", "Archive imported.", "Архів імпортовано." },
	{ "archive_import_failed", "Could not import the archive.", "Не вдалося імпортувати архів." },
	{ "save_media_failed", "Could not save the file.", "Не вдалося зберегти файл." },
	{ "import_archive_confirm",
		"This replaces the current local archive with a previously "
		"exported file. This cannot be undone. Continue?",
		"Це замінить поточний локальний архів раніше експортованим файлом. "
		"Цю дію не можна скасувати. Продовжити?" },
	{ "import", "Import", "Імпортувати" },
	{ "export_import_info",
		"Export saves the archive database as a file you choose where to "
		"put. Import replaces the current archive with a previously "
		"exported file (media files are not included in either).",
		"Експорт зберігає базу архіву файлом у вибране вами місце. Імпорт "
		"замінює поточний архів раніше експортованим файлом (медіафайли не "
		"входять ні в те, ні в інше)." },
	{ "clear_archive", "Clear archive", "Очистити архів" },
	{ "clear_archive_confirm",
		"This permanently deletes the whole local archive of deleted and "
		"edited messages, including saved media. This cannot be undone. "
		"Continue?",
		"Це назавжди видалить увесь локальний архів видалених і змінених "
		"повідомлень разом зі збереженими медіа. Цю дію не можна скасувати. "
		"Продовжити?" },
	{ "clear_archive_info",
		"Deletes every archived message and saved media file in every "
		"chat. Does not change the settings above.",
		"Видаляє всі збережені повідомлення і медіафайли в усіх чатах. "
		"Не змінює налаштування вище." },
	{ "archive_cleared", "Archive cleared.", "Архів очищено." },
	{ "archive_files_deleted", "Archive files deleted, %1 freed.", "Файли архіву видалено, звільнено %1." },
	{ "archive_files_left", "Some archive files could not be deleted. MZGram will try again at the next start.", "Деякі файли архіву не вдалося видалити. MZGram спробує ще раз під час наступного запуску." },
	{ "archive_size", "Archive size", "Розмір архіву" },
	{ "archive_size_counting", "Counting…", "Рахую…" },
	{ "archive_size_database", "Messages", "Повідомлення" },
	{ "archive_size_media", "Media", "Медіа" },
	{ "archive_size_attachments", "Saved Attachments", "Збережені вкладення" },
	{ "archive_size_other", "Other", "Інше" },

	// Ghost Mode.
	{ "ghost_mode", "Ghost mode", "Режим привида" },
	{ "send_read_receipts", "Send read receipts", "Надсилати позначки про прочитання" },
	{ "send_typing", "Send typing status", "Надсилати статус набору" },
	{ "send_online", "Send online status", "Надсилати статус у мережі" },
	{ "ghost_mode_info",
		"Ghost mode hides your read receipts, typing and online status. "
		"The switches above let some of them through.",
		"Режим привида приховує ваші позначки про прочитання, набір тексту "
		"і статус у мережі. Перемикачі вище пропускають частину з них." },
	{ "delay_sending", "Delay sending messages", "Затримувати надсилання повідомлень" },
	{ "delay_sending_info",
		"Holds an outgoing message (about 12 seconds, longer for "
		"photos/videos/files) before actually sending it, so composing and "
		"sending right away does not make you look online. Not recommended "
		"on an unreliable connection: a delayed message can still be "
		"waiting to send if the app closes or the network drops in the "
		"meantime.",
		"Тримає вихідне повідомлення (близько 12 секунд, довше для фото, "
		"відео і файлів), перш ніж справді його надіслати, щоб написання і "
		"надсилання не показували вас у мережі. Не радимо при нестабільному "
		"зʼєднанні: затримане повідомлення може лишитися ненадісланим, якщо "
		"застосунок закриється або зникне мережа." },
	{ "send_without_sound", "Send without sound", "Надсилати без звуку" },
	{ "send_without_sound_info",
		"Sends every outgoing message without a notification sound for the "
		"recipient, regardless of the per-message \"send without sound\" "
		"choice.",
		"Надсилає кожне вихідне повідомлення без звуку сповіщення для "
		"одержувача, незалежно від вибору «Надіслати без звуку» для "
		"окремого повідомлення." },
	{ "offer_ghost_stories", "Offer ghost mode before Stories", "Пропонувати режим привида перед історіями" },
	{ "offer_ghost_stories_info",
		"Before opening a story for the first time (not when swiping to the "
		"next one), asks whether to turn ghost mode on first, so viewing it "
		"does not mark it as seen.",
		"Перед першим відкриттям історії (не під час гортання до "
		"наступної) питає, чи увімкнути режим привида, щоб перегляд не "
		"позначав її переглянутою." },
	{ "ghost_stories_question",
		"Ghost mode is off. Viewing this story will mark it as seen. Turn "
		"ghost mode on first?",
		"Режим привида вимкнено. Перегляд цієї історії позначить її "
		"переглянутою. Спершу увімкнути режим привида?" },
	{ "enable_and_view", "Enable and view", "Увімкнути і переглянути" },
	{ "view_anyway", "View anyway", "Все одно переглянути" },

	// Message menu.
	{ "show_repeat", "Show \"Repeat\" in the message menu", "Показувати «Повторити» в меню повідомлення" },
	{ "show_details", "Show \"Message details\" in the message menu", "Показувати «Деталі повідомлення» в меню повідомлення" },
	{ "show_scan_qr", "Show \"Scan for QR code\" on photos", "Показувати «Сканувати QR-код» на фото" },
	{ "show_save_message", "Show \"Save message\" in the message menu", "Показувати «Зберегти повідомлення» в меню повідомлення" },
	{ "show_set_reminder", "Show \"Set a reminder\" in the message menu", "Показувати «Встановити нагадування» в меню повідомлення" },
	{ "show_open_in", "Show \"Open in...\" for downloaded files", "Показувати «Відкрити в…» для завантажених файлів" },
	{ "save_protected_content", "Forward and save protected content", "Пересилати і зберігати захищений вміст" },
	{ "save_protected_content_info",
		"In chats and channels whose owner restricted saving content, you "
		"can forward, save and copy messages and media and take "
		"screenshots, like anywhere else. Telegram does not forward such "
		"messages, so they are sent as new messages without the original "
		"sender; media not downloaded yet is downloaded first.",
		"У чатах і каналах, де власник обмежив збереження вмісту, ви "
		"можете пересилати, зберігати й копіювати повідомлення і медіа та "
		"робити скріншоти, як і деінде. Telegram не пересилає такі "
		"повідомлення, тож вони надсилаються як нові, без початкового "
		"автора; ще не завантажене медіа спершу завантажується." },
	{ "message_menu_info",
		"Repeat sends the same message to this chat again. Message details "
		"shows its id, dates, views and file. Scan for QR code decodes an "
		"already-downloaded photo entirely offline. Save message forwards "
		"to Saved Messages in one click, Set a reminder forwards there "
		"scheduled for a chosen time, and Open in... shows the system "
		"\"Open with\" dialog for a downloaded file.",
		"«Повторити» знову надсилає те саме повідомлення в цей чат. "
		"«Деталі повідомлення» показують його ідентифікатор, дати, "
		"перегляди і файл. «Сканувати QR-код» розпізнає вже завантажене "
		"фото повністю офлайн. «Зберегти повідомлення» одним кліком "
		"пересилає його в Збережене, «Встановити нагадування» пересилає "
		"туди як заплановане на обраний час, а «Відкрити в…» показує "
		"системне вікно «Відкрити за допомогою» для завантаженого файлу." },
	{ "repeat", "Repeat", "Повторити" },
	{ "message_details", "Message details", "Деталі повідомлення" },
	{ "details_id", "ID", "ID" },
	{ "details_date", "Date", "Дата" },
	{ "details_edited", "Edited", "Змінено" },
	{ "details_read", "Read", "Прочитано" },
	{ "details_read_local",
		"%1 (when this device learned of it)",
		"%1 (коли про це дізнався цей пристрій)" },
	{ "details_read_unknown", "time unknown", "час невідомий" },
	{ "details_originally_sent", "Originally sent", "Спершу надіслано" },
	{ "details_views", "Views", "Перегляди" },
	{ "details_file_size", "File size", "Розмір файлу" },
	{ "details_mime_type", "MIME type", "MIME-тип" },
	{ "details_file_name", "File name", "Назва файлу" },
	{ "details_resolution", "Resolution", "Роздільна здатність" },
	{ "save_message", "Save message", "Зберегти повідомлення" },
	{ "set_reminder", "Set a reminder", "Встановити нагадування" },
	{ "open_in", "Open in...", "Відкрити в…" },
	{ "scan_qr", "Scan for QR code", "Сканувати QR-код" },
	{ "qr_code", "QR code", "QR-код" },
	{ "copy", "Copy", "Копіювати" },
	{ "no_qr_code", "No QR code was found in this photo.", "На цьому фото немає QR-коду." },

	// Media and calls.
	{ "media_preview", "Media preview instead of Chat Preview", "Перегляд медіа замість попереднього перегляду чату" },
	{ "media_preview_info",
		"Press-and-hold a chat's avatar normally opens the Chat Preview "
		"peek. When the last message is a photo or video, this shows it "
		"directly instead.",
		"Утримання аватара чату зазвичай відкриває попередній перегляд "
		"чату. Якщо останнє повідомлення це фото або відео, натомість "
		"показується саме воно." },
	{ "auto_pause_video", "Auto pause video", "Автопауза відео" },
	{ "confirm_voice", "Confirm before sending voice messages", "Підтверджувати надсилання голосових" },
	{ "confirm_round", "Confirm before sending round videos", "Підтверджувати надсилання відеоповідомлень" },
	{ "media_calls_info",
		"Pauses the video viewer when the window is minimized or loses "
		"focus. Voice messages and round videos ask for confirmation before "
		"they are sent.",
		"Ставить переглядач відео на паузу, коли вікно згорнуто або воно "
		"втрачає фокус. Голосові та відеоповідомлення перед надсиланням "
		"просять підтвердження." },
	{ "send_video_message_question", "Send this video message?", "Надіслати це відеоповідомлення?" },
	{ "send_voice_message_question", "Send this voice message?", "Надіслати це голосове повідомлення?" },

	// Interface.
	{ "mzgram_language", "MZGram language", "Мова MZGram" },
	{ "mzgram_language_system", "System", "Як у системі" },
	{ "mzgram_language_info", "The language of MZGram's own settings and features. Same as Telegram: Telegram's language when MZGram has it, otherwise English. System: the system's language when MZGram has it, otherwise English.", "Мова власних налаштувань і функцій MZGram. Як у Telegram: мова Telegram, якщо MZGram її має, інакше англійська. Як у системі: мова системи, якщо MZGram її має, інакше англійська." },
	{ "message_seconds", "Show seconds in message time", "Показувати секунди в часі повідомлень" },
	{ "hide_stories", "Hide Stories", "Приховати історії" },
	{ "disable_greeting_sticker", "Disable greeting sticker", "Вимкнути вітальний стікер" },
	{ "hide_channel_button", "Hide channel bottom button", "Приховати нижню кнопку каналу" },
	{ "interface_info",
		"Message times with seconds; no stories row in the chat list; an "
		"empty chat without the suggested greeting sticker; no bottom bar "
		"with the mute button in channels where you cannot post.",
		"Час повідомлень із секундами; без рядка історій у списку чатів; "
		"порожній чат без запропонованого вітального стікера; без нижньої "
		"панелі з кнопкою вимкнення звуку в каналах, де ви не можете "
		"писати." },
	{ "open_archive_on_pull", "Open Archive on pull down", "Відкривати архів потягуванням униз" },
	{ "open_archive_on_pull_info",
		"Pulling the chat list down past the Archive row opens it.",
		"Якщо потягнути список чатів униз далі за рядок архіву, він "
		"відкривається." },
	{ "check_updates", "Check for MZGram updates", "Перевіряти оновлення MZGram" },
	{ "check_updates_info",
		"Every few hours MZGram looks for its latest stable release on GitHub "
		"and shows a bar at the bottom of the chat list when it is newer. "
		"Update downloads that release from GitHub, checks its SHA-256 and "
		"installs it on restart, keeping the old files until the new ones "
		"are in place. Check for updates looks at once and says what it "
		"found, also when this is off. The updater of Telegram Desktop is "
		"off: it installs the official app.",
		"Раз на кілька годин MZGram шукає свій останній стабільний реліз на "
		"GitHub і показує плашку внизу списку чатів, якщо він новіший. Оновити "
		"завантажує цей реліз із GitHub, перевіряє його SHA-256 і встановлює "
		"під час перезапуску, зберігаючи старі файли, доки нові не стануть на "
		"місце. Перевірити оновлення шукає одразу і каже, що знайшло, навіть "
		"коли це вимкнено. Оновлювач Telegram Desktop вимкнений: він "
		"встановлює офіційний застосунок." },
	{ "check_updates_now", "Check for updates", "Перевірити оновлення" },
	{ "update_check_latest", "You have the latest version of MZGram", "У вас остання версія MZGram" },
	{ "update_check_available", "MZGram %1 is available", "Доступна версія MZGram %1" },
	{ "update_check_failed",
		"Could not check for updates. Check the connection and try again.",
		"Не вдалося перевірити оновлення. Перевірте з'єднання і спробуйте ще "
		"раз." },
	{ "update_available", "MZGram %1 update available", "Доступне оновлення MZGram %1" },
	{ "update_open", "Update", "Оновити" },
	{ "update_close", "Close", "Закрити" },
	{ "update_retry", "Retry", "Повторити" },
	{ "update_page", "Release page", "Сторінка релізу" },
	{ "update_downloading",
		"Downloading MZGram %1: %2%",
		"Завантаження MZGram %1: %2%" },
	{ "update_verifying",
		"Checking the SHA-256 of MZGram %1...",
		"Перевірка SHA-256 для MZGram %1..." },
	{ "update_installing",
		"Restarting to install MZGram %1...",
		"Перезапуск для встановлення MZGram %1..." },
	{ "update_failed_network",
		"MZGram %1 could not be downloaded. Check the connection and try "
		"again.",
		"Не вдалося завантажити MZGram %1. Перевірте з’єднання і спробуйте "
		"ще раз." },
	{ "update_failed_server",
		"GitHub did not give MZGram %1 right now, often because of its "
		"hourly limit. Try again later or use the release page.",
		"GitHub зараз не віддав MZGram %1, часто через погодинне "
		"обмеження. Спробуйте пізніше або скористайтеся сторінкою "
		"релізу." },
	{ "update_failed_address",
		"MZGram %1 was not downloaded: GitHub sent it from an address "
		"MZGram does not trust. Nothing was installed.",
		"MZGram %1 не завантажено: GitHub віддав його з адреси, якій "
		"MZGram не довіряє. Нічого не встановлено." },
	{ "update_failed_release",
		"The MZGram %1 release on GitHub is not the one that was found. "
		"Check for updates again.",
		"Реліз MZGram %1 на GitHub не той, що був знайдений. Перевірте "
		"оновлення ще раз." },
	{ "update_failed_disk",
		"MZGram %1 could not be saved: the disk may be full or the "
		"update folder cannot be written. Nothing was installed.",
		"Не вдалося зберегти MZGram %1: можливо, диск заповнений або в "
		"папку оновлень не можна записувати. Нічого не встановлено." },
	{ "update_failed_checksum",
		"The MZGram %1 archive did not pass the SHA-256 check and was "
		"deleted. Nothing was installed.",
		"Архів MZGram %1 не пройшов перевірку SHA-256 і був видалений. "
		"Нічого не встановлено." },
	{ "update_failed_unpack",
		"The MZGram %1 archive could not be prepared for installing. "
		"Nothing was installed.",
		"Архів MZGram %1 не вдалося підготувати до встановлення. Нічого не "
		"встановлено." },
	{ "update_not_writable",
		"MZGram cannot update itself here: its folder cannot be written. "
		"MZGram %1 can be installed from the release page.",
		"MZGram не може оновитися тут: у його папку не можна записувати. "
		"MZGram %1 можна встановити зі сторінки релізу." },
	{ "update_rolled_back",
		"MZGram %1 could not be installed, so the previous version was "
		"put back and kept. It can be installed from the release page.",
		"Не вдалося встановити MZGram %1, тому попередню версію повернуто "
		"і збережено. Нову можна встановити зі сторінки релізу." },
	{ "pin_locally", "Pin in MZGram only", "Закріпити лише в MZGram" },
	{ "unpin_locally", "Unpin from MZGram", "Відкріпити з MZGram" },
	{ "pinned_locally",
		"Pinned in MZGram only: the server allows no more pinned chats, so "
		"this one is pinned on this device and not on your other devices.",
		"Закріплено лише в MZGram: сервер не дозволяє більше закріплених "
		"чатів, тому цей закріплено на цьому пристрої, а на інших ваших "
		"пристроях ні." },

	// Ads and filters.
	{ "disable_sponsored", "Disable ads", "Вимкнути рекламу" },
	{ "disable_sponsored_info", "Ads in channels, bots, videos, News and search are no longer requested. The promoted chat and offers above the chat list are not shown.", "Реклама в каналах, ботах, відео, новинах і пошуку більше не запитується. Рекламний чат і пропозиції над списком чатів не показуються." },
	{ "popup_corners", "Rounded corners", "Заокруглення кутів" },
	{ "zalgo_filter", "Zalgo filter", "Фільтр Zalgo" },
	{ "zalgo_filter_info",
		"Removes stacked Unicode combining marks (Zalgo-style corrupted "
		"text) from names and chat titles shown to you.",
		"Прибирає нагромаджені комбіновані знаки Unicode (зіпсований текст "
		"у стилі Zalgo) з імен і назв чатів, які ви бачите." },

	// Chat menu.

	// Messages.
	{ "edit_history", "Edit history", "Історія змін" },
	{ "no_earlier_versions",
		"No earlier versions were recorded for this message.",
		"Для цього повідомлення не збережено попередніх версій." },
	{ "replaced_at", "Replaced %1", "Замінено %1" },
	{ "empty_text", "(empty)", "(порожньо)" },
	{ "current_version", "Current", "Поточна" },
	// Buttons of the boxes MZGram shows (not Telegram's, so they follow the MZGram language).
	{ "button_cancel", "Cancel", "Скасувати" },
	{ "button_ok", "OK", "Гаразд" },
	{ "button_save", "Save", "Зберегти" },
	{ "button_delete", "Delete", "Видалити" },
	{ "button_close", "Close", "Закрити" },
	{ "button_send", "Send", "Надіслати" },
	// Branding (mzgram_branding.cpp, about_box.cpp)
	{ "brand_about_text", "Unofficial messaging client based on Telegram Desktop {version}.", "Неофіційний клієнт для обміну повідомленнями на базі Telegram Desktop {version}." },
	{ "brand_intro_about", "Welcome to MZGram Desktop,\nan unofficial client for Telegram.", "Ласкаво просимо до MZGram Desktop,\nнеофіційного клієнта Telegram." },
	// Ask AI (mzgram_ai.cpp, Settings > MZGram > AI)
	{ "section_ai", "AI", "ШІ" },
	{ "ai_show_action", "Show \"Ask AI\" in the message menu", "Показувати «Запитати ШІ» в меню повідомлення" },
	{ "ai_default_provider", "Default AI", "ШІ за замовчуванням" },
	{ "ai_sign_out", "Sign out of AI sites", "Вийти з сайтів ШІ" },
	{ "ai_sign_out_confirm", "Sign out of every AI site in MZGram? Your Telegram accounts stay signed in.", "Вийти з усіх сайтів ШІ в MZGram? Ваші акаунти Telegram лишаться в системі." },
	{ "ai_signed_out", "Signed out of the AI sites.", "Ви вийшли з сайтів ШІ." },
	{ "ai_ask", "Ask AI", "Запитати ШІ" },
	{ "ai_message", "Message", "Повідомлення" },
	{ "ai_prompt", "Your prompt (optional)", "Ваш промпт (необов'язково)" },
	{ "ai_provider", "AI site", "Сайт ШІ" },
	{ "ai_open", "Open", "Відкрити" },
	{ "ai_privacy_title", "The text leaves Telegram", "Текст залишає Telegram" },
	{ "ai_continue", "Continue", "Продовжити" },
	{ "ai_status_opening", "Opening %1…", "Відкриваю %1…" },
	{ "ai_status_inserted", "The text is in the input field. Check it and press Send yourself.", "Текст у полі вводу. Перевірте його і натисніть «Надіслати» самі." },
	{ "ai_status_no_field", "No input field found. Sign in if the site asks, then press Insert text, or copy the text and paste it.", "Поле вводу не знайдено. Увійдіть, якщо сайт просить, і натисніть «Вставити текст» або скопіюйте текст і вставте його." },
	{ "ai_insert", "Insert text", "Вставити текст" },
	{ "ai_copy", "Copy text", "Копіювати текст" },
	{ "ai_copied", "Text copied.", "Текст скопійовано." },
	{ "ai_no_webview", "The built-in browser cannot start here. On Windows install Microsoft Edge WebView2 Runtime, on Linux WebKitGTK, then try again.", "Вбудований браузер тут не запускається. На Windows встановіть Microsoft Edge WebView2 Runtime, на Linux WebKitGTK, і спробуйте ще раз." },
	// The 1.0.9 batch: Ask AI attachments, hidden rows, AI menu buttons,
	// Other, the moved message menu items, the unblock button
	{ "mzgram_language_telegram", "Same as Telegram", "Як у Telegram" },
	{ "section_other", "Other", "Інше" },
	{ "hide_rows_title", "Hide in Telegram's Settings", "Приховати в налаштуваннях Telegram" },
	{ "hide_rows_info", "A hidden row is gone from Telegram's Settings and from its search; nothing else changes.", "Прихований рядок зникає з налаштувань Telegram і з пошуку в них; більше нічого не змінюється." },
	{ "hide_row_premium", "Telegram Premium", "Telegram Premium" },
	{ "hide_row_stars", "My Stars", "Мої зірки" },
	{ "hide_row_currency", "Gram Earnings", "Заробіток у Gram" },
	{ "hide_row_business", "Telegram Business", "Telegram Business" },
	{ "hide_row_send_gift", "Premium Gifting", "Подарувати Premium" },
	{ "hide_row_faq", "Telegram FAQ", "Часті запитання про Telegram" },
	{ "hide_row_features", "Telegram Features", "Можливості Telegram" },
	{ "hide_row_ask_question", "Ask a Question", "Поставити запитання" },
	{ "unblock_files", "Unblock MZGram files", "Розблокувати файли MZGram" },
	{ "unblock_files_confirm", "MZGram will remove the \"downloaded from the internet\" mark from the files in its folder, so Windows stops asking before they run. Windows protection stays on. Do this only if you downloaded MZGram from its GitHub page. Continue?", "MZGram зніме з файлів у своїй теці позначку «завантажено з інтернету», і Windows перестане питати перед їх запуском. Захист Windows лишається увімкненим. Робіть це, лише якщо завантажили MZGram з його сторінки на GitHub. Продовжити?" },
	{ "unblock_files_done", "Files unblocked: %1.", "Розблоковано файлів: %1." },
	{ "unblock_files_denied", "Windows did not allow it: MZGram's folder needs administrator rights. Run PowerShell as administrator and use Unblock-File on that folder.", "Windows не дозволив: для теки MZGram потрібні права адміністратора. Запустіть PowerShell від імені адміністратора і виконайте Unblock-File для цієї теки." },
	{ "unblock_files_info", "If Windows asks before starting MZGram (\"Windows protected your PC\"), this removes the \"downloaded from the internet\" mark from MZGram's own files. Windows protection stays on, and nothing happens until you press the button.", "Якщо Windows питає перед запуском MZGram («Windows protected your PC»), ця кнопка знімає позначку «завантажено з інтернету» з власних файлів MZGram. Захист Windows лишається увімкненим, і нічого не відбувається, поки ви не натиснете кнопку." },
	{ "show_copy_photo", "Copy Photo", "Копіювати фото" },
	{ "photo_copied", "Photo copied to clipboard", "Фото скопійовано в буфер обміну" },
	{ "show_delete_downloaded", "Delete Downloaded File", "Видалити завантажений файл" },
	{ "show_forward_no_quote", "Forward without sender", "Переслати без автора" },
	{ "message_menu_more_info", "Copy Photo copies a photo or a picture sent as a file; while it is on, it stands for Telegram's Copy Image. Delete Downloaded File removes a message's file from this computer; the message stays. Forward without sender opens the forward box with the sender's name hidden.", "Копіювати фото копіює фото або картинку, надіслану файлом; поки перемикач увімкнено, він заміняє «Копіювати зображення» Telegram. Видалити завантажений файл прибирає файл повідомлення з цього комп'ютера; повідомлення лишається. Переслати без автора відкриває вікно пересилання з уже прихованим іменем автора." },
	{ "downloaded_file_deleted", "The downloaded file is deleted.", "Завантажений файл видалено." },
	{ "delete_downloaded_confirm", "Delete the downloaded file from this computer? The message stays, and the file can be downloaded again.", "Видалити завантажений файл з цього комп'ютера? Повідомлення лишиться, а файл можна буде завантажити знову." },
	{ "delete_downloaded_confirm_path", "Delete %1 from this computer? The message stays, and the file can be downloaded again.", "Видалити %1 з цього комп'ютера? Повідомлення лишиться, а файл можна буде завантажити знову." },
	{ "ai_attachments", "Attachments (%1): %2", "Вкладення (%1): %2" },
	{ "ai_left_out", "Not attached: %1", "Не додано: %1" },
	{ "ai_left_over_limit", "over the limit of 10: %1", "понад ліміт у 10: %1" },
	{ "ai_left_too_large", "larger than 30 MB: %1", "більші за 30 МБ: %1" },
	{ "ai_left_archives", "archives: %1", "архіви: %1" },
	{ "ai_left_media", "video, GIFs, stickers, voice and music: %1", "відео, GIF, стікери, голосові й музика: %1" },
	{ "ai_left_other", "other file types: %1", "інші типи файлів: %1" },
	{ "ai_status_downloading", "Downloading attachments: %1 of %2…", "Завантажую вкладення: %1 з %2…" },
	{ "ai_status_attached", "Attachments added: %1. Check the message on the site and press Send yourself.", "Додано вкладень: %1. Перевірте повідомлення на сайті й натисніть «Надіслати» самі." },
	{ "ai_status_no_attach", "The site took no attachments: press Save files and add them on the site by hand.", "Сайт не прийняв вкладення: натисніть «Зберегти файли» і додайте їх на сайті вручну." },
	{ "ai_save_files", "Save files", "Зберегти файли" },
	{ "ai_files_saved", "Files saved to %1", "Файли збережено в %1" },
	{ "ask_selected", "Ask AI about the selected (%1)", "Запитати ШІ про виділені (%1)" },
	{ "ai_restricted", "This chat does not allow copying, so its messages are not sent to AI.", "У цьому чаті заборонено копіювання, тому його повідомлення не передаються ШІ." },
	{ "peer_id", "Show ID", "Показувати ID" },
	{ "peer_id_hidden", "Hidden", "Сховано" },
	{ "peer_id_telegram", "As in Telegram API", "Як у Telegram API" },
	{ "peer_id_bot", "As in Bot API (-100…)", "Як у Bot API (-100…)" },
	{ "peer_id_info", "The ID of a user, bot, group or channel in its profile. Bot API puts -100 before the ID of a channel or supergroup and - before the ID of a group. Click the ID to copy it.", "ID користувача, бота, групи чи каналу в їхньому профілі. Bot API ставить -100 перед ID каналу чи супергрупи і - перед ID групи. Клацніть ID, щоб скопіювати." },
	{ "peer_id_copied", "ID copied", "ID скопійовано" },
	{ "archive_limits", "Download in advance", "Завантажувати наперед" },
	{ "archive_limit_users", "Users", "Користувачі" },
	{ "archive_limit_bots", "Bots", "Боти" },
	{ "archive_limit_groups", "Groups", "Групи" },
	{ "archive_limit_channels", "Channels", "Канали" },
	{ "archive_limit_none", "No limit", "Без обмежень" },
	{ "archive_limits_info", "Files up to this size are downloaded as soon as a message comes. When a message is deleted, a file up to 100 MB larger is downloaded then, if the server still gives it. Files saved earlier stay.", "Файли до цього розміру завантажуються одразу, щойно приходить повідомлення. Коли повідомлення видаляють, тоді завантажується файл, більший на 100 МБ, якщо сервер ще його віддає. Збережені раніше файли лишаються." },
	{ "archive_counters", "Saved files", "Збережені файли" },
	{ "archive_counter_saved", "Saved: %1 in advance, %2 when deleted", "Збережено: %1 наперед, %2 при видаленні" },
	{ "archive_counter_failed", "Not downloaded: %1", "Не завантажено: %1" },
	{ "archive_counter_expired", "Link expired: %1", "Посилання застаріло: %1" },
	{ "archive_counters_reset", "Reset counters", "Скинути лічильники" },
	{ "archive_counters_info", "These numbers show how the limits work on this device. Link expired means the server no longer gives the file of a deleted message.", "Ці числа показують, як працюють ліміти на цьому пристрої. «Посилання застаріло» означає, що сервер уже не віддає файл видаленого повідомлення." },
	{ "ai_warning_files", "To add the photos and files of the messages, press the site's own button for adding files: MZGram then shows them to choose from.", "Щоб додати фото й файли з повідомлень, натисніть на сайті його кнопку додавання файлів: MZGram покаже їх для вибору." },
	{ "ai_files_title", "Files for %1", "Файли для %1" },
	{ "ai_files_hint", "Tick the files to give the site, at most 10 at once.", "Позначте файли, які віддати сайту, до 10 за раз." },
	{ "ai_files_add", "Add (%1)", "Додати (%1)" },
	{ "ai_files_other", "Choose another file on this computer", "Вибрати інший файл на комп'ютері" },
	{ "ai_files_photos_only", "The site takes only photos here.", "Тут сайт приймає лише фото." },
	{ "ai_files_downloading", "Downloading…", "Завантаження…" },
	{ "ai_status_press_add", "Files ready: %1. Press the site's button for adding files to choose them.", "Файли готові: %1. Натисніть на сайті кнопку додавання файлів, щоб вибрати їх." },
	{ "ai_status_one_by_one", "The site takes one file at a time: press its button for adding files again (%1 left).", "Сайт приймає по одному файлу: натисніть його кнопку додавання файлів ще раз (лишилося %1)." },
	{ "ai_menu_buttons", "Buttons in the main menu", "Кнопки в головному меню" },
	{ "ai_menu_buttons_info", "A button opens that AI site in MZGram's window, without a message.", "Кнопка відкриває цей сайт ШІ у вікні MZGram, без повідомлення." },
	{ "ai_model_on_site", "Model: chosen on the %1 site.", "Модель: обирається на сайті %1." },
	{ "ai_privacy_text", "The text, the attachments and your prompt will go into the chat of %1, a service outside Telegram and MZGram, under the account you sign in with there. The site uploads attachments to its servers as soon as they are added, before you press Send; the text is sent only when you press Send. This warning is shown once.", "Текст, вкладення і ваш промпт потраплять у чат %1, сервісу поза Telegram і MZGram, під акаунтом, з яким ви там увійдете. Сайт вивантажує вкладення на свої сервери одразу, щойно їх додано, ще до натискання «Надіслати»; текст надсилається, лише коли ви натиснете «Надіслати». Це попередження показується один раз." },
	{ "ai_info", "Ask AI opens the chosen AI site in an MZGram window, with a sign-in of its own apart from Telegram's. No paid API is used: you sign in to the site with your own account. The text, your prompt and up to 10 photos and files go into the site's message, and you send it there yourself. Messages in chats that restrict copying have no Ask AI.", "«Запитати ШІ» відкриває вибраний сайт ШІ у вікні MZGram з окремим входом, не пов'язаним із Telegram. Платний API не використовується: ви входите на сайт зі своїм акаунтом. Текст, ваш промпт і до 10 фото та файлів потрапляють у повідомлення на сайті, і ви надсилаєте його там самі. У чатах, що забороняють копіювання, «Запитати ШІ» немає." },
	{ "player_progress", "Playback position", "Позиція відтворення" },
	{ "player_expand", "Open the player", "Відкрити плеєр" },
	{ "player_collapse", "Collapse the player", "Згорнути плеєр" },
	{ "player_open", "Now playing", "Зараз грає" },
	{ "player_previous", "Previous track", "Попередній трек" },
	{ "player_next", "Next track", "Наступний трек" },
	{ "player_play", "Play", "Відтворити" },
	{ "player_pause", "Pause", "Призупинити" },
	{ "player_close", "Stop and close", "Зупинити і закрити" },
	{ "player_speed", "Playback speed", "Швидкість відтворення" },
	{ "player_volume", "Volume", "Гучність" },
	{ "player_repeat", "Repeat", "Повтор" },
	{ "player_shuffle", "Shuffle", "Випадковий порядок" },
	{ "player_reverse", "Reverse order", "Зворотний порядок" },
	{ "player_play_once", "Play once", "Відтворити один раз" },
	{ "player_repeat_one", "Repeat one", "Повторювати трек" },
	{ "player_repeat_all", "Repeat list", "Повторювати список" },
	{ "player_order", "Playback order", "Порядок відтворення" },
	{ "player_go_to_artist", "Artist: %1", "Виконавець: %1" },
	{ "player_copy_link", "Copy link", "Копіювати посилання" },
	{ "player_link_copied", "Link copied", "Посилання скопійовано" },
	{ "player_queue", "Queue", "Черга" },
	{ "player_about", "About the file", "Про файл" },
	{ "player_music", "Music", "Музика" },
	{ "player_from_chat", "From the chat: %1", "З чату: %1" },
	{ "player_playing_from", "Playing from: %1", "Грає з: %1" },
	{ "player_tracks_count", "Tracks: %1", "Треків: %1" },
	{ "player_about_file", "File", "Файл" },
	{ "player_about_format", "Format", "Формат" },
	{ "player_about_duration", "Duration", "Тривалість" },
	{ "player_about_chat", "Chat", "Чат" },
	{ "player_about_sent", "Sent", "Надіслано" },
	{ "player_search", "Title, artist or chat", "Назва, виконавець або чат" },
	{ "player_chats", "Chats", "Чати" },
	{ "player_overview", "Overview", "Огляд" },
	{ "player_saved", "Saved Messages", "Збережене" },
	{ "player_downloads", "Downloaded", "Завантажені" },
	{ "player_chats_with_music", "Chats with music", "Чати з музикою" },
	{ "player_recent", "Recently added", "Нещодавно додані" },
	{ "player_found", "Found", "Знайдено" },
	{ "player_nothing_found", "Nothing found. Check the title or search by the chat.", "Нічого не знайдено. Перевірте назву або пошукайте за чатом." },
	{ "player_no_music", "No music here yet.", "Тут ще немає музики." },
	{ "player_loading", "Loading…", "Завантаження…" },
	{ "player_to_message", "Go to message", "Перейти до повідомлення" },
	{ "player_lyrics", "Lyrics", "Текст пісні" },
	{ "player_from_label", "From chat", "З чату" },
	{ "player_more", "More", "Більше" },
	{ "player_lyrics_searching", "Searching for lyrics…", "Пошук тексту…" },
	{ "player_no_lyrics", "No lyrics in the file", "У файлі немає тексту" },
	{ "player_no_lyrics_text", "You can search online lyrics services for lyrics. The track name will be sent to these services and to Apple Music search. Apple Music search also finds covers for tracks without one. This is also done in advance for the tracks you see in music lists and for the next ones.", "Текст можна пошукати в онлайн-сервісах текстів пісень. Назва треку буде надіслана цим сервісам і пошуку Apple Music. Пошук Apple Music також знайде обкладинки для треків без них. Це також робиться завчасно для треків, які ти бачиш у списках музики, і для наступних." },
	{ "player_find_lyrics", "Search online", "Шукати в мережі" },
	{ "player_lyrics_not_found", "Lyrics not found", "Текст не знайдено" },
	{ "player_lyrics_error", "Couldn't load lyrics", "Не вдалося завантажити текст" },
	{ "player_lyrics_error_text", "Check your connection and try again.", "Перевірте з'єднання й спробуйте ще раз." },
	{ "player_retry", "Try again", "Спробувати ще раз" },
	{ "player_instrumental", "Instrumental", "Інструментал" },
	{ "player_instrumental_text", "This track has no lyrics.", "У цього треку немає слів." },
	{ "player_lyrics_synced", "Synced lyrics found online", "Синхронізований текст з інтернету" },
	{ "player_lyrics_plain", "Lyrics found online", "Текст з інтернету" },
	{ "player_lyrics_synced_file", "Synced lyrics from the file", "Синхронізований текст із файлу" },
	{ "player_lyrics_plain_file", "Lyrics from the file", "Текст із файлу" },
	{ "player_online", "Find lyrics and covers", "Шукати тексти й обкладинки" },
	{ "player_online_info", "For tracks without lyrics or a cover. The track name is sent to Apple Music search and to online lyrics services. This is also done in advance for the tracks you see in music lists and for the next ones.", "Для треків без тексту чи обкладинки. Назва треку надсилається пошуку Apple Music, а також онлайн-сервісам текстів пісень. Це також робиться завчасно для треків, які ти бачиш у списках музики, і для наступних." },
	{ "player_play_next", "Play next", "Грати далі" },
	{ "player_add_to_queue", "Add to queue", "Додати в чергу" },
	{ "player_remove_from_queue", "Remove from queue", "Прибрати з черги" },
	{ "player_clear_queue", "Clear queue", "Очистити чергу" },
	{ "player_source_local", "On device", "На комп'ютері" },
	{ "player_about_source", "Source", "Джерело" },
	{ "player_about_album", "Album", "Альбом" },
	{ "player_file_unavailable", "Audio file is unavailable or corrupted.", "Аудіофайл недоступний або пошкоджений." },
	{ "player_track_unavailable", "Couldn't play %1.", "Не вдалося відтворити %1." },
	{ "player_search_all", "Track, artist, album or chat", "Трек, виконавець, альбом або чат" },
	{ "player_tab_tracks", "Tracks", "Треки" },
	{ "player_tab_online", "Online", "Онлайн" },
	{ "player_tab_playlists", "Playlists", "Плейлисти" },
	{ "player_tab_albums", "Albums", "Альбоми" },
	{ "player_tab_artists", "Artists", "Виконавці" },
	{ "player_tab_folders", "Folders", "Папки" },
	{ "player_favorites", "Favorites", "Обране" },
	{ "player_favorite", "Add to Favorites", "Додати в Обране" },
	{ "player_unfavorite", "Remove from Favorites", "Прибрати з Обраного" },
	{ "player_add_to_playlist", "Add to playlist", "Додати в плейлист" },
	{ "player_playlist_new", "New playlist", "Новий плейлист" },
	{ "player_playlist_name", "Playlist name", "Назва плейлиста" },
	{ "player_playlist_create", "Create", "Створити" },
	{ "player_playlist_rename", "Rename", "Перейменувати" },
	{ "player_playlist_delete", "Delete", "Видалити" },
	{ "player_playlist_exists", "A playlist with this name already exists.", "Плейлист із такою назвою вже існує." },
	{ "player_playlist_delete_confirm", "Delete playlist \"%1\"? Your audio files will not be deleted.", "Видалити плейлист \"%1\"? Аудіофайли залишаться на комп'ютері." },
	{ "player_playlist_empty", "This playlist is empty.", "У цьому плейлисті ще немає треків." },
	{ "player_favorites_empty", "No favorite tracks yet.", "В Обраному ще немає треків." },
	{ "player_local_empty", "No music files yet. Add a folder or drag audio files here.", "Тут ще немає музики. Додайте папку або перетягніть сюди аудіофайли." },
	{ "player_scanning", "Scanning music folders…", "Сканування папок із музикою…" },
	{ "player_add_folder", "Add folder", "Додати папку" },
	{ "player_remove_folder", "Remove folder", "Прибрати папку" },
	{ "player_folder_added", "Folder added to music library.", "Папку додано до бібліотеки музики." },
	{ "player_show_in_folder", "Show in folder", "Показати в папці" },
	{ "player_refresh", "Refresh", "Оновити" },
	{ "player_back", "Back", "Назад" },
	{ "player_save", "Save", "Зберегти" },
	{ "player_sort_title", "Title", "Назва" },
	{ "player_sort_artist", "Artist", "Виконавець" },
	{ "player_sort_album", "Album", "Альбом" },
	{ "player_sort_newest", "Newest", "Нові" },
	{ "player_sort_duration", "Duration", "Тривалість" },
	{ "player_duration_m", "%1 min", "%1 хв" },
	{ "player_duration_hm", "%1 h %2 min", "%1 год %2 хв" },
	{ "player_move_up", "Move up", "Вище" },
	{ "player_move_down", "Move down", "Нижче" },
	{ "player_remove_from_playlist", "Remove from playlist", "Прибрати з плейлиста" },
	{ "player_filter_all", "All", "Усі" },
	{ "player_source_all", "All sources", "Усі джерела" },
	{ "player_source_telegram", "Telegram", "Telegram" },
	{ "player_source_youtube", "YouTube", "YouTube" },
	{ "player_search_partial_error", "Some sources didn't respond: %1", "Частина джерел не відповіла: %1" },
	{ "player_youtube", "YouTube Music", "YouTube Music" },
	{ "sub_player_youtube", "Search and stream music from YouTube without signing in", "Пошук і прослуховування музики з YouTube без входу" },
	{ "player_youtube_info", "Connects directly to YouTube Music without a Google account. YouTube sees your IP address and search queries. This feature is unofficial and may stop working at any time.", "Підключається напряму до YouTube Music без акаунта Google. YouTube бачить твою IP-адресу й пошукові запити. Функція неофіційна й може перестати працювати будь-коли." },
	{ "player_yt_clear_cache", "Clear YouTube audio cache", "Очистити кеш аудіо YouTube" },
	{ "sub_player_yt_clear_cache", "Remove cached YouTube streams (up to 150 MB)", "Видалити кешовані потоки YouTube (до 150 МБ)" },
	{ "player_yt_clear_cache_info", "Removes temporary audio files cached during YouTube Music playback. Downloaded tracks in your library are not affected.", "Видаляє тимчасові аудіофайли кешу відтворення YouTube Music. Завантажені треки в бібліотеці не видаляються." },
	{ "player_yt_cache_cleared", "YouTube audio cache cleared.", "Кеш аудіо YouTube очищено." },
	{ "player_yt_consent_title", "Enable YouTube Music?", "Увімкнути YouTube Music?" },
	{ "player_yt_consent_body", "YouTube will see your IP address and search queries. No Google account is used. This feature is unofficial and may stop working at any time. You can turn it off in Settings.", "YouTube бачитиме твою IP-адресу й пошукові запити. Вхід у Google не використовується. Функція неофіційна й може перестати працювати будь-коли. Вимкнути можна в Налаштуваннях." },
	{ "player_yt_allow", "Allow", "Дозволити" },
	{ "player_yt_telegram_only", "Telegram only", "Тільки Telegram" },
	{ "player_yt_disabled", "YouTube Music is disabled.", "YouTube Music вимкнено." },
	{ "player_yt_unavailable", "This track is unavailable on YouTube Music.", "Цей трек недоступний у YouTube Music." },
	{ "player_yt_err_invalid", "Invalid server response.", "Некоректна відповідь сервера." },
	{ "player_yt_err_no_audio", "No playable audio stream found.", "Не знайдено аудіопотік для відтворення." },
	{ "player_start_radio", "Start radio", "Запустити радіо" },
	{ "player_yt_home", "Quick picks and recommendations", "Швидкий вибір і рекомендації" },
	{ "player_quick_picks", "Quick picks", "Швидкий вибір" },
	{ "player_quick_picks_sub", "Based on your listening", "За вашим смаком" },
	{ "player_recommended", "Recommended for you", "Рекомендоване" },
	{ "player_yt_singles", "Singles and EPs", "Сингли" },
	{ "player_yt_similar", "Similar artists", "Схожі виконавці" },
	{ "material_design", "Material 3 design", "Дизайн Material 3" },
	{ "material_design_info", "Tonal surfaces, grouped cards and Material 3 controls on top of your current theme. Turn off for the standard Telegram look. Requires a restart.", "Тональні поверхні, згруповані картки й елементи Material 3 поверх поточної теми. Вимкніть, щоб повернути стандартний вигляд Telegram. Потрібен перезапуск." },
	{ "material_design_restart", "Restart MZGram now to apply the new look?", "Перезапустити MZGram зараз, щоб застосувати новий вигляд?" },
	{ "button_restart", "Restart", "Перезапустити" },
	{ "button_later", "Later", "Пізніше" },
	{ "settings_mzgram_title", "MZGram Preferences", "Налаштування MZGram" },
	{ "settings_mzgram_sub", "Ghost mode, archive, interface, AI", "Режим привида, архів, інтерфейс, ШІ" },
	{ "settings_account_sub", "Number, username, bio", "Номер, ім'я користувача, про себе" },
	{ "settings_notify_sub", "Sounds, calls, badges", "Звуки, дзвінки, лічильники" },
	{ "settings_privacy_sub", "Last seen, devices, passcode", "Остання активність, пристрої, код-пароль" },
	{ "settings_chat_sub", "Themes, wallpaper, animations", "Теми, шпалери, анімації" },
	{ "settings_folders_sub", "Sort chats into folders", "Сортування чатів у папки" },
	{ "settings_advanced_sub", "Data, network, updates", "Дані, мережа, оновлення" },
	{ "settings_calls_sub", "Microphone, camera, calls", "Мікрофон, камера, дзвінки" },
	{ "settings_power_sub", "Animations, power saving", "Анімації, енергозбереження" },
	{ "mzgram_categories", "Categories", "Категорії" },
	{ "mzgram_links", "Links", "Посилання" },
	{ "mzgram_source_code", "Source code", "Вихідний код" },
	{ "section_archive_sub", "Deleted messages, edit history, saved media", "Видалені повідомлення, історія змін, збережені медіа" },
	{ "section_ghost_mode_sub", "Stay invisible, read receipts, delayed send", "Невидимість, прочитання, відкладене надсилання" },
	{ "section_message_menu_sub", "Repeat, details, QR scan, protected content", "Повтор, деталі, QR-код, захищений вміст" },
	{ "section_media_calls_sub", "Video pause, confirmations, music player", "Пауза відео, підтвердження, музичний плеєр" },
	{ "section_interface_sub", "Material 3, language, seconds, hidden rows", "Material 3, мова, секунди, приховані рядки" },
	{ "section_ads_filters_sub", "Disable ads, Zalgo text filter", "Вимкнення реклами, фільтр Zalgo" },
	{ "section_ai_sub", "Ask AI in message menu and main menu", "Запитати ШІ в меню повідомлення й головному меню" },
	{ "section_other_sub", "Updates and tools", "Оновлення та інструменти" },
	{ "mzgram_group_saving", "Saving", "Збереження" },
	{ "mzgram_group_appearance", "Appearance", "Вигляд" },
	{ "mzgram_group_data", "Backup and cleanup", "Резервна копія та очищення" },
	{ "sub_save_deleted", "Keep deleted messages and view-once media locally", "Зберігати видалені повідомлення та одноразові медіа локально" },
	{ "sub_save_edits", "Store previous versions of edited messages", "Зберігати попередні версії змінених повідомлень" },
	{ "sub_save_media", "Save photos, voice, video and files to disk", "Зберігати фото, голосові, відео й файли на диск" },
	{ "sub_deleted_mark", "Text shown before the message time", "Текст перед часом повідомлення" },
	{ "sub_dim_deleted", "Draw deleted messages at 75% opacity", "Показувати видалені повідомлення з 75% прозорості" },
	{ "sub_export_archive", "Save archive database to a file", "Зберегти базу архіву у файл" },
	{ "sub_import_archive", "Replace current archive from a file", "Замінити поточний архів із файлу" },
	{ "sub_clear_archive", "Delete all archived messages and media", "Видалити всі збережені повідомлення й медіа" },
	{ "sub_erase_cache", "Clear Telegram cache and restart; keeps archive", "Очистити кеш Telegram і перезапустити; архів лишиться" },
	{ "sub_ghost_mode", "Hide read receipts, typing and online status", "Приховувати прочитання, набір тексту й статус онлайн" },
	{ "sub_delay_sending", "Hold outgoing messages briefly to stay offline", "Коротко затримувати надсилання, щоб лишатися офлайн" },
	{ "sub_silent_send", "Deliver all outgoing messages silently", "Надсилати всі повідомлення без звуку сповіщення" },
	{ "sub_offer_ghost_stories", "Ask before opening your first story", "Питати перед відкриттям першої історії" },
	{ "sub_show_repeat", "Resend a message to the same chat", "Надіслати повідомлення ще раз у той самий чат" },
	{ "sub_show_details", "Show ID, dates, views and file info", "Показати ID, дати, перегляди й дані про файл" },
	{ "sub_show_scan_qr", "Read QR codes offline from downloaded photos", "Зчитувати QR-коди офлайн із завантажених фото" },
	{ "sub_show_save_message", "Forward to Saved Messages in one click", "Переслати у Збережене в один клік" },
	{ "sub_show_set_reminder", "Schedule a message in Saved Messages", "Запланувати повідомлення у Збереженому" },
	{ "sub_show_open_in", "Open downloaded files with system apps", "Відкривати завантажені файли системними програмами" },
	{ "sub_copy_photo", "Copy an image directly to the clipboard", "Копіювати зображення одразу в буфер обміну" },
	{ "sub_delete_downloaded", "Remove a downloaded file from disk", "Видалити завантажений файл із диска" },
	{ "sub_forward_no_quote", "Forward without showing the original sender", "Пересилати без згадки початкового відправника" },
	{ "sub_save_protected", "Copy, forward and save from restricted chats", "Копіювати, пересилати й зберігати із захищених чатів" },
	{ "sub_auto_pause_video", "Pause playback on minimize or window switch", "Ставити відео на паузу при згортанні чи перемиканні вікна" },
	{ "sub_player_online", "Look up missing lyrics and covers online", "Шукати відсутні тексти й обкладинки в інтернеті" },
	{ "sub_media_preview", "View photos and videos inside chat preview", "Переглядати фото й відео у попередньому перегляді чату" },
	{ "sub_material_design", "Tonal surfaces and cards; requires restart", "Тональні поверхні й картки; потрібен перезапуск" },
	{ "sub_mzgram_language", "Language for MZGram settings and features", "Мова налаштувань і функцій MZGram" },
	{ "sub_open_archive_pull", "Scroll past the top of the chat list", "Прокрутити вище верхнього краю списку чатів" },
	{ "sub_peer_id", "Show user, group and channel IDs in profiles", "Показувати ID користувачів, груп і каналів у профілях" },
	{ "sub_disable_sponsored", "Hide ads in channels and search results", "Приховувати рекламу в каналах і результатах пошуку" },
	{ "sub_zalgo_filter", "Clean up corrupted overlapping characters", "Очищати пошкоджені символи, що накладаються" },
	{ "sub_ai_action", "Open a message in your chosen AI site", "Відкривати повідомлення на обраному сайті ШІ" },
	{ "sub_check_updates", "Look for new releases on GitHub", "Перевіряти нові версії на GitHub" },
	{ "sub_unblock_files", "Remove Windows download mark from app files", "Зняти позначку завантаження Windows із файлів програми" },
	{ "ghost_mode_off_info", "Ghost mode hides your read receipts, typing and online status. Turn it on to configure exceptions, delayed sending and silent sending.", "Режим привида приховує сповіщення про прочитання, набір тексту й статус онлайн. Увімкни його, щоб налаштувати винятки, відкладене та беззвучне надсилання." },
	{ "player_downloads_folder", "Music downloads folder", "Папка завантажень музики" },
	{ "player_downloads_folder_saved", "Downloads folder updated", "Папку завантажень оновлено" },
	{ "player_downloads_folder_info", "Where downloaded YouTube Music tracks are saved. Always included in your library.", "Куди зберігаються завантажені треки з YouTube Music. Завжди входить до бібліотеки." },
	{ "player_download", "Download", "Завантажити" },
	{ "player_download_started", "Download started", "Завантаження розпочато" },
	{ "player_downloads_started", "Added %1 to downloads", "Додано до завантажень: %1" },
	{ "player_already_downloaded", "Already downloaded", "Уже завантажено" },
	{ "player_download_in_queue", "Already in download queue", "Уже в черзі завантажень" },
	{ "player_download_queue", "Downloads", "Завантаження" },
	{ "player_download_queued", "Queued", "У черзі" },
	{ "player_downloaded_badge", "Downloaded", "Завантажено" },
	{ "player_download_failed", "Download failed", "Помилка завантаження" },
	{ "player_dl_err_folder", "Cannot create downloads folder.", "Не вдалося створити папку завантажень." },
	{ "player_dl_err_temp", "Cannot create temporary file.", "Не вдалося створити тимчасовий файл." },
	{ "player_dl_err_write", "Could not write file (disk full?).", "Не вдалося записати файл (немає місця?)." },
	{ "player_download_canceled", "Canceled", "Скасовано" },
	{ "player_download_retry", "Retry", "Повторити" },
	{ "player_clear_finished", "Clear", "Очистити" },
	{ "player_folder_open", "Folder", "Папка" },
	{ "player_forward_to_telegram", "Forward to Telegram", "Переслати в Telegram" },
	{ "player_save_to_saved", "Save to Saved Messages", "Зберегти у Збережене" },
	{ "player_remove_from_profile", "Remove from profile", "Прибрати з профілю" },
	{ "player_removed_from_profile", "Removed from profile", "Прибрано з профілю" },
	{ "player_sent_to_chat", "Sent to Telegram", "Надіслано в Telegram" },
	{ "player_delete_from_pc", "Delete from computer", "Видалити з комп'ютера" },
	{ "player_delete_file_confirm", "Delete \"%1\" from your computer?", "Видалити \"%1\" з комп'ютера?" },
	{ "player_file_deleted", "File deleted", "Файл видалено" },
	{ "player_select_tracks", "Select", "Вибрати" },
	{ "player_selected_count", "%1 selected", "Вибрано: %1" },
	{ "player_stats_toggle", "Listening statistics", "Статистика прослуховувань" },
	{ "sub_player_stats_toggle", "Keep private Recap stats on this computer", "Зберігати приватну статистику на цьому комп'ютері" },
	{ "player_stats_info", "Listening statistics are stored strictly on this computer and are never sent anywhere.", "Статистика прослуховувань зберігається лише на цьому комп'ютері й нікуди не надсилається." },
	{ "player_stats_clear", "Clear listening statistics", "Очистити статистику прослуховувань" },
	{ "sub_player_stats_clear", "Delete all local playback history", "Видалити всю локальну історію прослуховувань" },
	{ "player_stats_clear_info", "Deletes all saved listening history from this computer. Your music files and playlists are untouched.", "Видаляє всю збережену історію прослуховувань із цього комп'ютера. Файли музики й плейлисти не чіпаються." },
	{ "player_stats_clear_confirm", "Clear all local listening statistics?", "Очистити всю локальну статистику прослуховувань?" },
	{ "player_stats_cleared", "Listening statistics cleared", "Статистику прослуховувань очищено" },
	{ "player_stats_disabled_note", "Listening statistics are turned off in Settings.", "Статистику прослуховувань вимкнено в Налаштуваннях." },
	{ "player_recap", "Recap", "Підсумки" },
	{ "player_recap_day", "Day", "День" },
	{ "player_recap_week", "Week", "Тиждень" },
	{ "player_recap_month", "Month", "Місяць" },
	{ "player_recap_season", "Season", "Сезон" },
	{ "player_recap_year", "Year", "Рік" },
	{ "player_recap_time", "Listening time", "Час прослуховування" },
	{ "player_recap_plays", "Plays", "Прослуховувань" },
	{ "player_recap_days", "Active days", "Активних днів" },
	{ "player_recap_top_artists", "Top artists", "Топ виконавців" },
	{ "player_recap_top_tracks", "Top tracks", "Топ треків" },
	{ "player_recap_top_albums", "Top albums", "Топ альбомів" },
	{ "player_recap_save_png", "Save PNG", "Зберегти PNG" },
	{ "player_recap_saved", "Recap card saved", "Картку підсумків збережено" },
	{ "player_recap_empty", "Listen to a few songs to see your local Recap here.", "Послухайте кілька пісень, щоб побачити тут локальні підсумки." },
};

const std::map<std::string, const Phrase*> &Index() {
	static const auto result = [] {
		auto map = std::map<std::string, const Phrase*>();
		for (const auto &phrase : kPhrases) {
			map.emplace(phrase.key, &phrase);
		}
		return map;
	}();
	return result;
}

} // namespace

const std::vector<Phrase> &Phrases() {
	return kPhrases;
}

const char kOptionLanguage[] = "mzgram-language";

base::options::option<QString> OptionLanguage({
	.id = kOptionLanguage,
	.name = "MZGram language",
	.description = "The language of MZGram's own settings and features: "
		"empty for Telegram's language, system for the system's, or en, uk, "
		"ru, pl, es, de, fr, pt-BR, tr, ar, be, kk",
	.defaultValue = QString(),
});

QString LanguageChoice() {
	const auto value = OptionLanguage.value();
	if (value == QString::fromLatin1(kLanguageSystem)) {
		return value;
	}
	for (const auto code : kLanguages) {
		if (value == QString::fromLatin1(code)) {
			return value;
		}
	}
	return QString();
}

QString ResolveLanguage(
		const QString &choice,
		const QString &telegramLanguage,
		const QString &systemLocale) {
	for (const auto code : kLanguages) {
		if (choice == QString::fromLatin1(code)) {
			return choice;
		}
	}
	return SupportedLanguage((choice == QString::fromLatin1(kLanguageSystem))
		? systemLocale
		: telegramLanguage);
}

QString SupportedLanguage(const QString &localeName) {
	const auto language = localeName.section(QChar('_'), 0, 0)
		.section(QChar('-'), 0, 0)
		.toLower();
	if (language == u"pt"_q) {
		// Brazilian is MZGram's only Portuguese
		return u"pt-BR"_q;
	}
	for (const auto code : kLanguages) {
		if (language == QString::fromLatin1(code)) {
			return language;
		}
	}
	return u"en"_q;
}

QString TranslateTo(const char *key, const QString &language) {
	if (language == u"uk"_q) {
		return Translate(key, true);
	}
	// Asked while painting: an index per language, made once.
	static auto indexes = std::map<QString, std::map<std::string, const char*>>();
	auto i = indexes.find(language);
	if (i == end(indexes)) {
		auto index = std::map<std::string, const char*>();
		for (const auto &translation : Translations(language)) {
			index.emplace(translation.key, translation.text);
		}
		i = indexes.emplace(language, std::move(index)).first;
	}
	const auto j = i->second.find(key);
	return (j != end(i->second))
		? QString::fromUtf8(j->second)
		: Translate(key, false);
}

QString Translate(const char *key, bool ukrainian) {
	const auto &index = Index();
	const auto i = index.find(key);
	if (i == end(index)) {
		return QString::fromUtf8(key);
	}
	return QString::fromUtf8(ukrainian ? i->second->ukrainian : i->second->english);
}

} // namespace MZGram
