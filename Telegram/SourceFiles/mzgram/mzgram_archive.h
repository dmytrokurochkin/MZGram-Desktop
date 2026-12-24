/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "data/data_types.h"
#include "mzgram/mzgram_archive_rules.h"

class History;
class HistoryItem;
class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace MZGram {

// Every private chat, group, channel and secret chat is saved while
// "Save deleted and edited messages" is on (mzgram_archive_rules.h).
[[nodiscard]] bool SavesChat(not_null<PeerData*> peer);

// The switch of "Keep messages" that decides for a chat and for a message
// (mzgram_archive_rules.h).
[[nodiscard]] ChatKind ChatKindOf(not_null<PeerData*> peer);
[[nodiscard]] ArchiveSource SourceOfItem(not_null<const HistoryItem*> item);

// Called for every message the server sends, from History::createItem and
// Data::Session::updateEditedMessage. Stores other people's messages and
// saves their media to disk.
void CaptureMessage(not_null<HistoryItem*> item, const MTPMessage &message);

// History::createItem is the one place every server message passes through
// on its way to becoming an item: the chat list, history slices, replies and
// pinned bars all end there. Returns message itself, or the copy kept before
// its view-once media was opened, stored in storage.
[[nodiscard]] const MTPMessage &PreferKeptCopy(
	not_null<History*> history,
	MsgId id,
	const MTPMessage &message,
	std::optional<MTPMessage> &storage);

// Points a new item at its media saved on disk when the server no longer
// has the file: kept deleted messages and view-once media.
void RestoreSavedMedia(not_null<HistoryItem*> item);

// The archive's own copy of the message's file, empty for none.
[[nodiscard]] QString SavedMediaPath(not_null<const HistoryItem*> item);

// Whether the file is a copy the archive made, not one the user saved: then
// saving it still has to be offered, under the file's own name.
[[nodiscard]] bool InArchive(const QString &path);

// Incoming view-once and timed media stays in the chat after it is opened
// (HistoryItem::clearMediaAsExpired), so it may be saved as well.
[[nodiscard]] bool KeepsTimedMedia(not_null<const HistoryItem*> item);

// Kept view-once and timed media and the media of kept deleted messages:
// saving it always asks for the path.
[[nodiscard]] bool AsksWhereToSave(not_null<const HistoryItem*> item);

// True when an edition would only strip view-once media that is kept.
[[nodiscard]] bool KeepsMediaAgainst(
	not_null<HistoryItem*> item,
	const MTPMessage &edition);

// Server deletions, including ones for messages not loaded right now, such
// as those deleted while the app was closed.
void RecordRemoteDeletion(
	not_null<Main::Session*> session,
	PeerId peerId,
	const QVector<MTPint> &ids);
void RecordRemoteDeletion(
	not_null<Main::Session*> session,
	const QVector<MTPint> &ids);

// The user deleted the message, so it must not come back after a restart.
void ForgetDeletedByUser(not_null<HistoryItem*> item);

// The server's link to a file could not be refreshed (the file of a
// deleted message): the archive counts its download as "link expired".
void NoteFileReferenceExpired(uint64 fileId);

// Returns slice itself, or storage filled with slice plus the kept deleted
// messages whose ids fall into the range the slice covers. Newest first, the
// order the server uses.
[[nodiscard]] const QVector<MTPMessage> &MergePreserved(
	not_null<History*> history,
	const QVector<MTPMessage> &slice,
	bool older,
	QVector<MTPMessage> &storage);

} // namespace MZGram
