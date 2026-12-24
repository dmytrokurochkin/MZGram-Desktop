/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_anti_recall.h"
#include "mzgram/mzgram_archive_rules.h"
#include "mzgram/mzgram_lang.h"

#include "base/flat_set.h"
#include "data/data_groups.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "history/view/history_view_element.h"
#include "main/main_session.h"
#include "mzgram/mzgram_archive.h"
#include "mzgram/mzgram_edit_history_box.h"
#include "mzgram/mzgram_options.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_menu_icons.h"

namespace MZGram {
namespace {

// Other people's messages, in every chat; never the owner's own.
[[nodiscard]] bool ChatQualifies(not_null<const HistoryItem*> item) {
	return KeepsDeleted(item->isService(), item->out(), SourceOfItem(item));
}

[[nodiscard]] bool EditQualifies(not_null<const HistoryItem*> item) {
	return KeepsEdit(item->isService(), item->out(), SourceOfItem(item));
}

// The date line keeps its text until the view is told that the data changed.
// The first message of an album draws the line for all of them, so it is told
// too. The main view is told directly: its chat may be loaded, but not open.
void RefreshDeletedMarks(const std::vector<not_null<HistoryItem*>> &kept) {
	auto changed = base::flat_set<not_null<HistoryItem*>>();
	for (const auto &item : kept) {
		changed.emplace(item);
		const auto &groups = item->history()->owner().groups();
		if (const auto group = groups.find(item)) {
			changed.emplace(group->items.front());
		}
	}
	for (const auto &item : changed) {
		if (const auto view = item->mainView()) {
			view->itemDataChanged();
		}
		item->history()->owner().notifyItemDataChange(item);
	}
}

} // namespace

MessageKey KeyFor(not_null<const HistoryItem*> item) {
	return {
		.account = item->history()->session().uniqueId(),
		.peer = item->history()->peer->id.value,
		.msg = item->id.bare,
	};
}

void FilterPreserved(std::vector<not_null<HistoryItem*>> &toDestroy) {
	if (!AntiRecall()) {
		return;
	}
	auto &store = MessageStore::Instance();
	auto kept = std::vector<not_null<HistoryItem*>>();
	std::erase_if(toDestroy, [&](not_null<HistoryItem*> item) {
		if (item->isService() || !ChatQualifies(item)) {
			return false;
		}
		store.recordDeleted(
			KeyFor(item),
			item->from()->id.value,
			item->date(),
			item->originalText().text);
		kept.push_back(item);
		return true;
	});
	// After all are recorded, so an album is refreshed with its final state.
	RefreshDeletedMarks(kept);
}

bool IsPreservedDeleted(not_null<const HistoryItem*> item) {
	return AntiRecall() && MessageStore::Instance().isDeleted(KeyFor(item));
}

DeletedShown DeletedShownIn(not_null<const HistoryView::Element*> view) {
	if (!AntiRecall()) {
		return DeletedShown::None;
	}
	const auto item = view->data();
	const auto group = item->history()->owner().groups().find(item);
	if (!group || group->items.front() != item) {
		return DeletedShownFor(IsPreservedDeleted(item) ? 1 : 0, 1);
	}
	return DeletedShownFor(
		int(ranges::count_if(group->items, IsPreservedDeleted)),
		int(group->items.size()));
}

HistoryItem *NewestPreservedItem(not_null<History*> history) {
	if (!AntiRecall()) {
		return nullptr;
	}
	auto items = std::vector<not_null<HistoryItem*>>();
	auto candidates = std::vector<ChatListCandidate>();
	const auto add = [&](not_null<HistoryItem*> item) {
		items.push_back(item);
		candidates.push_back({
			.id = item->id.bare,
			.keptDeleted = item->isRegular() && IsPreservedDeleted(item),
			.service = item->isService(),
		});
	};
	// The chat list's own message, also when the chat was never opened.
	if (history->lastMessageKnown()) {
		if (const auto last = history->lastMessage()) {
			add(last);
		}
	}
	for (const auto &block : history->blocks) {
		for (const auto &view : block->messages) {
			add(view->data());
		}
	}
	const auto index = KeptChatListMessage(candidates);
	return (index >= 0) ? items[index].get() : nullptr;
}

void RecordEditBefore(
		not_null<const HistoryItem*> item,
		const TextWithEntities &incoming) {
	if (!EditHistory() || item->isService() || !EditQualifies(item)) {
		return;
	}
	const auto &previous = item->originalText().text;
	// Editions that only change media, markup or the hide-edited flag arrive
	// with the same text and are not worth a history row.
	if (previous == incoming.text) {
		return;
	}
	MessageStore::Instance().recordEdit(KeyFor(item), previous);
}

void AddEditHistoryAction(
		not_null<Ui::PopupMenu*> menu,
		not_null<HistoryItem*> item,
		not_null<Window::SessionController*> controller) {
	if (!EditHistory() || !item->Get<HistoryMessageEdited>()) {
		return;
	}
	const auto key = KeyFor(item);
	const auto owner = &item->history()->owner();
	const auto itemId = item->fullId();
	menu->addAction(MZGram::TrNow("edit_history"), [=] {
		const auto item = owner->message(itemId);
		const auto current = item ? item->originalText().text : QString();
		controller->show(Box(EditHistoryBox, key, current));
	}, &st::menuIconEdit);
}

} // namespace MZGram
