/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "data/data_msg_id.h"
#include "mzgram/mzgram_text_filters.h"
#include "ui/text/text_entity.h"

class QTime;
class QString;
class History;

namespace MZGram {

extern const char kOptionGhostMode[];
extern const char kOptionSendReadReceipts[];
extern const char kOptionSendTyping[];
extern const char kOptionSendOnline[];

// Ghost mode is a master switch: each of the three below stays meaningful on
// its own, so a user can keep typing status while withholding read receipts.
[[nodiscard]] bool GhostMode();
[[nodiscard]] bool SendReadReceipts();
[[nodiscard]] bool SendTyping();
[[nodiscard]] bool SendOnline();

// MZGram's own code. While ghost mode is suppressing read receipts,
// replying to or reacting to a specific message is an explicit
// interaction, so that one message is marked read on the server
// regardless -- independent of the batched/suppressed read-request
// queue in Data::Histories.
void MarkMessageReadDueToInteraction(
	not_null<History*> history,
	MsgId messageId);

// MZGram's own code. Holds an outgoing message back for a few seconds
// before it actually sends, so composing and sending right away does not
// create a burst of activity that can make you look online. The settings
// screen warns this is not recommended on an unreliable connection.
extern const char kOptionGhostAutoDelaySend[];
[[nodiscard]] bool GhostAutoDelaySend();

// MZGram's own code. Forces every outgoing message to be sent without a
// notification sound for the recipient while ghost mode is on, regardless
// of the per-message "send without sound" choice.
extern const char kOptionGhostSilentSend[];
[[nodiscard]] bool GhostSilentSend();

// MZGram's own code. Turns ghost mode on (used right before a story is
// shown, when the user picked "enable and view" on the prompt below).
void EnableGhostMode();

// MZGram's own code. Before opening the story viewer for the first time
// (not when swiping to the next already-open story), offers to turn ghost
// mode on so viewing does not mark the story as seen for the other side.
extern const char kOptionOfferGhostModeBeforeStories[];
[[nodiscard]] bool OfferGhostModeBeforeStories();

[[nodiscard]] bool AntiRecall();
[[nodiscard]] bool EditHistory();
[[nodiscard]] bool KeepSelfDestructing();

extern const char kOptionMessageSeconds[];
[[nodiscard]] bool MessageSeconds();
// Formats a message bubble's time, adding seconds when the option is on.
[[nodiscard]] QString FormatMessageTime(const QTime &time);

extern const char kOptionDisableStories[];
[[nodiscard]] bool DisableStories();

extern const char kOptionDisableGreetingSticker[];
[[nodiscard]] bool DisableGreetingSticker();

extern const char kOptionHideChannelBottomButton[];
[[nodiscard]] bool HideChannelBottomButton();

extern const char kOptionAutoPauseVideo[];
[[nodiscard]] bool AutoPauseVideo();

extern const char kOptionVoiceConfirmation[];
extern const char kOptionRoundConfirmation[];
[[nodiscard]] bool VoiceConfirmation();
[[nodiscard]] bool RoundConfirmation();

extern const char kOptionRepeatMessage[];
extern const char kOptionMessageDetails[];
[[nodiscard]] bool RepeatMessageAction();
[[nodiscard]] bool MessageDetailsAction();

extern const char kOptionScanQrCode[];
[[nodiscard]] bool ScanQrCodeAction();

extern const char kOptionOpenArchiveOnPull[];
[[nodiscard]] bool OpenArchiveOnPull();

extern const char kOptionSaveMessage[];
[[nodiscard]] bool SaveMessageAction();

extern const char kOptionSetReminder[];
[[nodiscard]] bool SetReminderAction();

extern const char kOptionOpenIn[];
[[nodiscard]] bool OpenInAction();

// Off until the user turns it on: the names of songs go to other services.
extern const char kOptionPlayerOnline[];
[[nodiscard]] bool PlayerOnline();

// Off until the user consents in the card or Settings: direct YouTube Music
// queries and audio streaming without a Google account.
extern const char kOptionPlayerYouTube[];
[[nodiscard]] bool PlayerYouTube();
void SetPlayerYouTube(bool enabled);

// Local-only listening statistics stored strictly on this computer.
extern const char kOptionPlayerStats[];
[[nodiscard]] bool PlayerStats();

// As on MZGram Android (showCopyPhoto, showDeleteDownloadedFile,
// showNoQuoteForward): Copy Photo for photos and pictures sent as files,
// Delete Downloaded File for a document on this computer, Forward without
// sender opening the forward box with the sender's name hidden.
extern const char kOptionCopyPhoto[];
[[nodiscard]] bool CopyPhotoAction();
extern const char kOptionDeleteDownloadedFile[];
[[nodiscard]] bool DeleteDownloadedFileAction();
extern const char kOptionForwardNoQuote[];
[[nodiscard]] bool ForwardNoQuoteAction();

// Long-pressing
// (Android) or press-and-holding the avatar (Desktop) on a chat list row
// normally opens the native Chat Preview peek. When the chat's last
// message is a photo or video, this shows that media directly instead.
extern const char kOptionMediaPreviewOnChatPreview[];
[[nodiscard]] bool MediaPreviewOnChatPreview();

// Stops sponsored (ad) messages in channels.
extern const char kOptionDisableSponsoredMessages[];
[[nodiscard]] bool DisableSponsoredMessages();

// kOptionStripZalgoText/StripZalgoText/StripZalgo live in
// mzgram_text_filters.h, included above (kept dependency-light on purpose
// for a headless unit test). This one needs TextWithEntities/lib_ui, so it
// stays here instead.
// Strips Zalgo only when there are no entities: entity offsets are fixed
// against the original server-sent text, so shortening the text first
// would misalign any formatting/mention spans applied on top of it.
[[nodiscard]] TextWithEntities StripZalgoMessageText(TextWithEntities text);

} // namespace MZGram
