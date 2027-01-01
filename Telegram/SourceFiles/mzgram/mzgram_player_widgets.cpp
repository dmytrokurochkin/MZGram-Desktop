/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_widgets.h"

#include "api/api_sending.h"
#include "base/options.h"
#include "apiwrap.h"
#include "boxes/share_box.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_file_origin.h"
#include "data/data_peer.h"
#include "data/data_peer_values.h"
#include "data/data_saved_music.h"
#include "data/data_session.h"
#include "data/data_thread.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_helpers.h"
#include "history/view/media/history_view_save_document_action.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "media/audio/media_audio.h"
#include "media/media_common.h"
#include "media/player/media_player_dropdown.h"
#include "media/player/media_player_instance.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_player_controls.h"
#include "mzgram/mzgram_player_downloads.h"
#include "mzgram/mzgram_player_engine.h"
#include "mzgram/mzgram_player_library.h"
#include "mzgram/mzgram_player_youtube.h"
#include "mzgram/mzgram_player_rules.h"
#include "mzgram/mzgram_player_track_info.h"
#include "storage/localimageloader.h"
#include "storage/storage_media_prepare.h"
#include "ui/boxes/confirm_box.h"
#include "ui/chat/attach/attach_prepare.h"
#include "ui/effects/ripple_animation.h"
#include "ui/image/image.h"
#include "ui/image/image_prepare.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/text/format_song_document_name.h"
#include "ui/text/format_values.h"
#include "ui/text/text_options.h"
#include "ui/toast/toast.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/tooltip.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_media_player.h"
#include "styles/style_menu_icons.h"
#include "styles/style_mzgram_player.h"
#include "styles/style_widgets.h"

#include <QtCore/QFileInfo>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>

#include <array>

namespace MZGram::Player {
namespace {

constexpr auto kKeepCovers = 200;
constexpr auto kKeepRows = 200;
constexpr auto kPreloadRows = 10;
constexpr auto kPrepareRows = 3; // After the last one seen.
constexpr auto kPrepareDelay = crl::time(300);

[[nodiscard]] QImage PrepareCover(QImage original, int size, int radius) {
	const auto side = std::min(original.width(), original.height());
	const auto ratio = style::DevicePixelRatio();
	auto result = original.copy(
		(original.width() - side) / 2,
		(original.height() - side) / 2,
		side,
		side
	).scaled(
		QSize(size, size) * ratio,
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation
	).convertToFormat(QImage::Format_ARGB32_Premultiplied);
	result.setDevicePixelRatio(ratio);
	const auto masks = Images::CornersMask(radius);
	return Images::Round(std::move(result), masks);
}

void PaintNoCover(
		QPainter &p,
		QRect rect,
		int radius,
		const Scheme *scheme) {
	{
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(scheme
			? QBrush(ToColor(scheme->primaryContainer))
			: st::windowBgActive->b);
		p.drawRoundedRect(rect, radius, radius);
	}
	const auto color = scheme
		? ToColor(scheme->onPrimaryContainer)
		: st::windowFgActive->c;
	if (rect.width() >= 96) {
		const auto targetSide = std::clamp(rect.width() * 48 / 100, 40, 96);
		const auto ratio = style::DevicePixelRatio();
		const auto src = st::mzPlayerLogoLarge.instance(color, 100);
		const auto scaled = src.scaled(
			QSize(targetSide, targetSide) * ratio,
			Qt::KeepAspectRatio,
			Qt::SmoothTransformation);
		const auto drawRect = QRect(
			rect.x() + (rect.width() - targetSide) / 2,
			rect.y() + (rect.height() - targetSide) / 2,
			targetSide,
			targetSide);
		p.drawImage(drawRect, scaled);
		return;
	}
	if (scheme) {
		st::mzPlayerLogoSmall.paintInCenter(p, rect, color);
		return;
	}
	st::mzPlayerLogoSmall.paintInCenter(p, rect);
}

} // namespace

bool SameTrack(const AudioMsgId &a, const AudioMsgId &b) {
	if (!a.audio() && !b.audio()) {
		return (a.externalPlayId() != 0)
			&& (a.externalPlayId() == b.externalPlayId());
	}
	return (a.audio() == b.audio()) && (a.contextId() == b.contextId());
}

HistoryItem *TrackItem(const AudioMsgId &track) {
	const auto document = track.audio();
	return (document && track.contextId())
		? document->owner().message(track.contextId())
		: nullptr;
}

PeerData *TrackPeer(const AudioMsgId &track) {
	const auto item = TrackItem(track);
	return (item && ::Media::Player::IsRealPlaybackContext(item))
		? item->history()->peer.get()
		: nullptr;
}

QString PeerTitle(not_null<PeerData*> peer) {
	// Telegram's own text: the name of the chat as in the list of chats.
	return peer->isSelf() ? tr::lng_saved_messages(tr::now) : peer->name();
}

QString TrackTitle(const AudioMsgId &track) {
	if (const auto document = track.audio()) {
		return Ui::Text::FormatSongNameFor(document).composedName().title;
	}
	if (const auto external = Engine::Instance().trackForAudioId(track)) {
		return external->displayTitle();
	}
	return QString();
}

QString TrackArtist(const AudioMsgId &track) {
	if (const auto document = track.audio()) {
		return Ui::Text::FormatSongNameFor(document).composedName().performer;
	}
	if (const auto external = Engine::Instance().trackForAudioId(track)) {
		return external->displayArtist();
	}
	return QString();
}

QString TrackDuration(const AudioMsgId &track) {
	if (const auto document = track.audio()) {
		const auto duration = document->duration();
		return (duration > 0)
			? Ui::FormatDurationText(duration / 1000)
			: QString();
	}
	if (const auto external = Engine::Instance().trackForAudioId(track)) {
		return (external->durationMs > 0)
			? Ui::FormatDurationText(external->durationMs / 1000)
			: QString();
	}
	return QString();
}

QString JoinWithDot(const QString &a, const QString &b) {
	return (a.isEmpty() || b.isEmpty())
		? (a + b)
		: (a + QString::fromUtf8(" \xc2\xb7 ") + b);
}

void ShowTrackInChat(
		not_null<Window::SessionController*> controller,
		const AudioMsgId &track) {
	const auto item = TrackItem(track);
	if (!item || !TrackPeer(track)) {
		return;
	}
	const auto peer = item->history()->peer;
	if (const auto window = Core::App().windowFor(peer)) {
		if (const auto separate = window->sessionController()) {
			separate->showMessage(item);
			return;
		}
	}
	controller->showMessage(item);
}

void FillTrackMenu(
		not_null<Ui::PopupMenu*> menu,
		not_null<Window::SessionController*> controller,
		const AudioMsgId &track) {
	if (track.audio()) {
		// The same menu for a track of any source.
		FillQueueTrackMenu(
			menu,
			controller,
			Engine::Instance().trackFromTelegram(track));
		return;
	}
	const auto item = TrackItem(track);
	if (!item) {
		return;
	}
	if (TrackPeer(track)) {
		menu->addAction(
			TrNow("player_to_message"),
			crl::guard(controller, [=] {
				ShowTrackInChat(controller, track);
			}),
			&st::menuIconShowInChat);
	}
	const auto restricted = !item->history()->peer->allowsForwarding()
		|| item->forbidsForward()
		|| item->forbidsSaving();
	if (!restricted
		&& (&item->history()->session() == &controller->session())) {
		HistoryView::AddSaveDocumentAction(
			Ui::Menu::CreateAddActionCallback(menu),
			item,
			track.audio(),
			controller);
	}
}

void ShowCreatePlaylistBox(
		not_null<Window::SessionController*> controller,
		std::optional<QueueTrack> initialTrack,
		Fn<void(QString playlistId)> done) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(Tr("player_playlist_new"));
		const auto field = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				Tr("player_playlist_name")));
		field->setMaxLength(PlaylistsStore::kMaxNameLength);
		const auto error = box->addRow(
			object_ptr<Ui::FlatLabel>(box, QString(), st::boxDividerLabel));
		error->hide();

		const auto submit = [=] {
			const auto name = field->getLastText().trimmed();
			if (name.isEmpty()) {
				field->showError();
				return;
			}
			auto &lib = Library::Instance();
			if (lib.playlists().nameUsed(name)) {
				error->setText(TrNow("player_playlist_exists"));
				error->show();
				field->showError();
				return;
			}
			const auto id = lib.createPlaylist(name);
			if (!id.isEmpty() && initialTrack && initialTrack->valid()) {
				lib.addTrackToPlaylist(id, *initialTrack);
			}
			box->closeBox();
			if (done && !id.isEmpty()) {
				done(id);
			}
		};
		field->submits() | rpl::on_next(submit, field->lifetime());
		box->addButton(Tr("player_playlist_create"), submit);
		box->addButton(Tr("button_cancel"), [=] { box->closeBox(); });
		box->setFocusCallback([=] { field->setFocusFast(); });
	}));
}

void ShowRenamePlaylistBox(
		not_null<Window::SessionController*> controller,
		const QString &playlistId,
		Fn<void()> done) {
	auto &lib = Library::Instance();
	const auto *existing = lib.playlists().find(playlistId);
	if (!existing) {
		return;
	}
	const auto currentName = existing->name;
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(Tr("player_playlist_rename"));
		const auto field = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				Tr("player_playlist_name"),
				currentName));
		field->setMaxLength(PlaylistsStore::kMaxNameLength);
		const auto error = box->addRow(
			object_ptr<Ui::FlatLabel>(box, QString(), st::boxDividerLabel));
		error->hide();

		const auto submit = [=] {
			const auto name = field->getLastText().trimmed();
			if (name.isEmpty()) {
				field->showError();
				return;
			}
			auto &library = Library::Instance();
			if (library.playlists().nameUsed(name, playlistId)) {
				error->setText(TrNow("player_playlist_exists"));
				error->show();
				field->showError();
				return;
			}
			library.renamePlaylist(playlistId, name);
			box->closeBox();
			if (done) {
				done();
			}
		};
		field->submits() | rpl::on_next(submit, field->lifetime());
		box->addButton(Tr("player_save"), submit);
		box->addButton(Tr("button_cancel"), [=] { box->closeBox(); });
		box->setFocusCallback([=] { field->setFocusFast(); });
	}));
}

void ShowDeletePlaylistBox(
		not_null<Window::SessionController*> controller,
		const QString &playlistId,
		Fn<void()> done) {
	auto &lib = Library::Instance();
	const auto *existing = lib.playlists().find(playlistId);
	if (!existing) {
		return;
	}
	const auto name = existing->name;
	controller->show(Ui::MakeConfirmBox({
		.text = TrNow("player_playlist_delete_confirm").arg(name),
		.confirmed = [=](Fn<void()> close) {
			Library::Instance().removePlaylist(playlistId);
			close();
			if (done) {
				done();
			}
		},
		.confirmText = Tr("player_playlist_delete"),
		.cancelText = Tr("button_cancel"),
		.confirmStyle = &st::attentionBoxButton,
	}));
}

void TriggerDownloadTrack(
		not_null<Window::SessionController*> controller,
		const QueueTrack &track) {
	switch (DownloadManager::Instance().enqueue(track)) {
	case EnqueueDownloadResult::Started:
		controller->showToast(TrNow("player_download_started"));
		break;
	case EnqueueDownloadResult::AlreadyDownloaded:
		controller->showToast(TrNow("player_already_downloaded"));
		break;
	case EnqueueDownloadResult::AlreadyQueued:
		controller->showToast(TrNow("player_download_in_queue"));
		break;
	case EnqueueDownloadResult::Disabled:
		controller->showToast(TrNow("player_yt_disabled"));
		break;
	case EnqueueDownloadResult::Invalid:
		break;
	}
}

void TriggerDownloadTracks(
		not_null<Window::SessionController*> controller,
		const std::vector<QueueTrack> &tracks) {
	const auto res = DownloadManager::Instance().enqueueBatch(tracks);
	if (res.disabled) {
		controller->showToast(TrNow("player_yt_disabled"));
	} else if (res.started > 0) {
		controller->showToast(TrNow("player_downloads_started").arg(res.started));
	} else if (res.alreadyDownloaded > 0) {
		controller->showToast(TrNow("player_already_downloaded"));
	} else if (res.alreadyQueued > 0) {
		controller->showToast(TrNow("player_download_in_queue"));
	}
}

void ForwardLocalFileToTelegram(
		not_null<Window::SessionController*> controller,
		const QString &filePath) {
	if (filePath.isEmpty() || !QFileInfo::exists(filePath)) {
		return;
	}
	const auto show = controller->uiShow();
	const auto box = std::make_shared<base::weak_qptr<Ui::BoxContent>>();
	const auto sending = std::make_shared<bool>(false);
	const auto countMessages = [](const TextWithTags &comment) {
		return comment.empty() ? 1 : 2;
	};
	auto submitCallback = [=](
			std::vector<not_null<::Data::Thread*>> &&result,
			Fn<bool()> checkPaid,
			TextWithTags &&comment,
			Api::SendOptions options,
			::Data::ForwardOptions) {
		if (*sending || result.empty()) {
			return;
		}
		const auto error = GetErrorForSending(
			result,
			{ .text = &comment, .messagesCount = countMessages(comment) });
		if (error.error) {
			if (const auto weak = *box) {
				weak->getDelegate()->show(
					MakeSendErrorBox(error, result.size() > 1));
			}
			return;
		} else if (!checkPaid()) {
			return;
		}
		*sending = true;
		auto &session = show->session();
		auto &api = session.api();
		for (const auto &thread : result) {
			auto action = Api::SendAction(thread, options);
			action.clearDraft = false;
			if (!comment.empty()) {
				auto message = Api::MessageToSend(action);
				message.textWithTags = comment;
				api.sendMessage(std::move(message));
			}
			auto list = Storage::PrepareMediaList(
				QStringList{ filePath },
				st::sendMediaPreviewSize,
				session.premium());
			if (!list.files.empty()) {
				api.sendFiles(
					std::move(list),
					SendMediaType::File,
					nullptr,
					std::move(action));
			}
		}
		if (*box) {
			(*box)->closeBox();
		}
		show->showToast(TrNow("player_sent_to_chat"));
	};
	auto filterCallback = [](not_null<::Data::Thread*> thread) {
		if (const auto user = thread->peer()->asUser()) {
			if (user->canSendIgnoreMoneyRestrictions()) {
				return true;
			}
		}
		return ::Data::CanSend(thread, ChatRestriction::SendOther);
	};
	*box = show->show(
		Box<ShareBox>(ShareBox::Descriptor{
			.session = &show->session(),
			.countMessagesCallback = countMessages,
			.submitCallback = std::move(submitCallback),
			.filterCallback = std::move(filterCallback),
			.titleOverride = Tr("player_forward_to_telegram"),
			.moneyRestrictionError = ShareMessageMoneyRestrictionError(),
		}),
		Ui::LayerOption::KeepOther,
		anim::type::normal);
}

void ShowDeleteDownloadedTrackBox(
		not_null<Window::SessionController*> controller,
		const QString &filePath,
		const QString &trackTitle,
		Fn<void()> done) {
	if (filePath.isEmpty()) {
		return;
	}
	controller->show(Ui::MakeConfirmBox({
		.text = TrNow("player_delete_file_confirm").arg(trackTitle),
		.confirmed = [=](Fn<void()> close) {
			const auto ok = DownloadManager::Instance().deleteDownloadedFile(
				filePath);
			close();
			if (ok) {
				controller->showToast(TrNow("player_file_deleted"));
				if (done) {
					done();
				}
			}
		},
		.confirmText = Tr("player_delete_from_pc"),
		.cancelText = Tr("button_cancel"),
		.confirmStyle = &st::attentionBoxButton,
	}));
}

void FillQueueTrackMenu(
		not_null<Ui::PopupMenu*> menu,
		not_null<Window::SessionController*> controller,
		const QueueTrack &track,
		Fn<void(QueueTrack)> onCreatePlaylistWithTrack) {
	if (!track.valid()) {
		return;
	}
	menu->addAction(
		TrNow("player_play_next"),
		[=] { Engine::Instance().playNext(track); },
		&st::menuIconForward);
	menu->addAction(
		TrNow("player_add_to_queue"),
		[=] { Engine::Instance().addToQueue(track); },
		&st::menuIconAddToFolder);

	const auto isFav = Library::Instance().isFavorite(track.id);
	menu->addAction(
		TrNow(isFav ? "player_unfavorite" : "player_favorite"),
		[=] { Library::Instance().toggleFavorite(track); },
		&st::menuIconFave);

	// Submenu: Add to playlist.
	auto sub = std::make_unique<Ui::PopupMenu>(
		menu.get(),
		st::popupMenuWithIcons);
	sub->addAction(
		TrNow("player_playlist_new"),
		crl::guard(controller, [=] {
			if (onCreatePlaylistWithTrack) {
				onCreatePlaylistWithTrack(track);
			} else {
				ShowCreatePlaylistBox(controller, track);
			}
		}),
		&st::menuIconAdd);
	for (const auto &pl : Library::Instance().playlists().playlists()) {
		const auto pid = pl.id;
		sub->addAction(
			pl.name,
			[=] { Library::Instance().addTrackToPlaylist(pid, track); },
			&st::menuIconSoundAdd);
	}
	menu->addAction(
		TrNow("player_add_to_playlist"),
		std::move(sub),
		&st::menuIconSoundAdd);

	// YouTube download & downloaded file actions.
	if (track.isYouTube()) {
		const auto videoId = track.videoId;
		menu->addAction(
			TrNow("player_copy_link"),
			crl::guard(controller, [=] {
				QGuiApplication::clipboard()->setText(
					u"https://music.youtube.com/watch?v="_q + videoId);
				controller->showToast(TrNow("player_link_copied"));
			}),
			&st::menuIconLink);
		const auto dlPath = DownloadManager::Instance().downloadedPath(
			track.videoId);
		menu->addAction(
			TrNow("player_download"),
			crl::guard(controller, [=] {
				TriggerDownloadTrack(controller, track);
			}),
			&st::menuIconDownload);
		if (!dlPath.isEmpty()) {
			menu->addAction(
				TrNow("player_show_in_folder"),
				[=] { File::ShowInFolder(dlPath); },
				&st::menuIconShowInFolder);
			menu->addAction(
				TrNow("player_forward_to_telegram"),
				crl::guard(controller, [=] {
					ForwardLocalFileToTelegram(controller, dlPath);
				}),
				&st::menuIconForward);
			const auto title = track.displayTitle();
			menu->addAction(
				TrNow("player_delete_from_pc"),
				crl::guard(controller, [=] {
					ShowDeleteDownloadedTrackBox(controller, dlPath, title);
				}),
				&st::menuIconDelete);
		}
	} else if (!track.localPath.isEmpty() && QFileInfo::exists(track.localPath)) {
		const auto localPath = track.localPath;
		menu->addAction(
			TrNow("player_show_in_folder"),
			[=] { File::ShowInFolder(localPath); },
			&st::menuIconShowInFolder);
		menu->addAction(
			TrNow("player_forward_to_telegram"),
			crl::guard(controller, [=] {
				ForwardLocalFileToTelegram(controller, localPath);
			}),
			&st::menuIconForward);
		if (DownloadManager::Instance().isDownloadedPath(localPath)) {
			const auto title = track.displayTitle();
			menu->addAction(
				TrNow("player_delete_from_pc"),
				crl::guard(controller, [=] {
					ShowDeleteDownloadedTrackBox(controller, localPath, title);
				}),
				&st::menuIconDelete);
		}
	}
	if (track.isTelegram()) {
		if (const auto tg = Engine::Instance().telegramAudioId(track)) {
			const auto item = TrackItem(tg);
			if (TrackPeer(tg)) {
				menu->addAction(
					TrNow("player_to_message"),
					crl::guard(controller, [=] {
						ShowTrackInChat(controller, tg);
					}),
					&st::menuIconShowInChat);
			}
			if (item) {
				const auto restricted = !item->history()->peer->allowsForwarding()
					|| item->forbidsForward()
					|| item->forbidsSaving();
				if (!restricted
					&& (&item->history()->session() == &controller->session())) {
					menu->addAction(
						TrNow("player_forward_to_telegram"),
						crl::guard(controller, [=] {
							if (const auto it = TrackItem(tg)) {
								FastShareMessage(controller, it);
							}
						}),
						&st::menuIconForward);
					menu->addAction(
						TrNow("player_save_to_saved"),
						crl::guard(controller, [=] {
							if (const auto it = TrackItem(tg)) {
								FastShareMessageToSelf(controller->uiShow(), it);
							}
						}),
						&st::menuIconSavedMessages);
					HistoryView::AddSaveDocumentAction(
						Ui::Menu::CreateAddActionCallback(menu),
						item,
						tg.audio(),
						controller);
				}
				const auto music = &tg.audio()->owner().savedMusic();
				if (music->has(tg.audio())
					&& (&item->history()->session()
						== &controller->session())) {
					menu->addAction(
						TrNow("player_remove_from_profile"),
						crl::guard(controller, [=] {
							music->remove(tg.audio());
							controller->showToast(
								TrNow("player_removed_from_profile"));
						}),
						&st::menuIconDelete);
				}
			}
		}
	}
}

void SetButtonName(not_null<Ui::RpWidget*> button, Fn<QString()> name) {
	button->setAccessibleName(name());
	Ui::InstallTooltip(button, std::move(name));
}

namespace {

[[nodiscard]] base::options::option<bool> &PlayOnceOption() {
	return base::options::lookup<bool>(
		::Media::Player::kOptionDisableAutoplayNext);
}

} // namespace

void SwitchRepeat() {
	using ::Media::RepeatMode;
	auto &settings = Core::App().settings();
	PlayOnceOption().set(false);
	settings.setPlayerRepeatMode([&] {
		switch (settings.playerRepeatMode()) {
		case RepeatMode::None: return RepeatMode::One;
		case RepeatMode::One: return RepeatMode::All;
		case RepeatMode::All: return RepeatMode::None;
		}
		Unexpected("Repeat mode in SwitchRepeat.");
	}());
	Core::App().saveSettingsDelayed();
}

void SwitchShuffle() {
	using ::Media::OrderMode;
	auto &settings = Core::App().settings();
	settings.setPlayerOrderMode(
		(settings.playerOrderMode() == OrderMode::Default)
			? OrderMode::Shuffle
			: OrderMode::Default);
	Core::App().saveSettingsDelayed();
}

QString ShuffleName() {
	return (Core::App().settings().playerOrderMode()
		== ::Media::OrderMode::Reverse)
		? TrNow("player_reverse")
		: TrNow("player_shuffle");
}

void SwitchMute() {
	auto &settings = Core::App().settings();
	const auto volume = (settings.songVolume() > 0)
		? 0.
		: settings.rememberedSongVolume();
	settings.setSongVolume(volume);
	Core::App().saveSettingsDelayed();
	::Media::Player::mixer()->setSongVolume(volume);
}

void FillOrderMenu(not_null<Ui::PopupMenu*> menu) {
	using ::Media::OrderMode;
	using ::Media::RepeatMode;
	const auto once = PlayOnceOption().value();
	const auto repeat = Core::App().settings().playerRepeatMode();
	const auto addRepeat = [&](
			const QString &text,
			bool checked,
			bool setOnce,
			RepeatMode mode) {
		menu->addAction(text, [=] {
			PlayOnceOption().set(!checked && setOnce);
			Core::App().settings().setPlayerRepeatMode(checked
				? RepeatMode::None
				: mode);
			Core::App().saveSettingsDelayed();
		}, checked ? &st::mediaPlayerMenuCheck : nullptr);
	};
	const auto repeatOne = (repeat == RepeatMode::One);
	addRepeat(
		TrNow("player_play_once"),
		once && !repeatOne,
		true,
		RepeatMode::None);
	addRepeat(
		TrNow("player_repeat_one"),
		repeatOne,
		false,
		RepeatMode::One);
	addRepeat(
		TrNow("player_repeat_all"),
		!once && (repeat == RepeatMode::All),
		false,
		RepeatMode::All);
	menu->addSeparator();
	const auto current = Core::App().settings().playerOrderMode();
	const auto add = [&](OrderMode mode, const QString &text) {
		menu->addAction(text, [=] {
			Core::App().settings().setPlayerOrderMode((mode == current)
				? OrderMode::Default
				: mode);
			Core::App().saveSettingsDelayed();
		}, (mode == current) ? &st::mediaPlayerMenuCheck : nullptr);
	};
	add(OrderMode::Shuffle, TrNow("player_shuffle"));
	add(OrderMode::Reverse, TrNow("player_reverse"));
}

base::unique_qptr<Ui::PopupMenu> ShowOrderMenu(not_null<QWidget*> parent) {
	auto result = base::make_unique_q<Ui::PopupMenu>(
		parent,
		st::popupMenuWithIcons);
	FillOrderMenu(result.get());
	result->popup(QCursor::pos());
	return result;
}

std::unique_ptr<::Media::Player::SpeedController> SetupSpeed(
		not_null<Ui::AbstractButton*> button,
		const style::MediaSpeedButton &st,
		not_null<QWidget*> menuParent,
		rpl::lifetime &lifetime) {
	auto result = std::make_unique<::Media::Player::SpeedController>(
		button,
		st,
		menuParent,
		[](bool over) {},
		[](bool lastNonDefault) {
			return Core::App().settings().audioPlaybackSpeed(lastNonDefault);
		},
		[](float64 speed) {
			Core::App().settings().setAudioPlaybackSpeed(speed);
			Core::App().saveSettingsDelayed();
		});
	const auto raw = result.get();
	raw->setApplySpeed([](float64 speed) {
		::Media::Player::instance()->setPlaybackSpeed(speed);
	});
	raw->saved(
	) | rpl::on_next([] {
		::Media::Player::instance()->updatePlaybackSpeed();
	}, lifetime);
	Core::App().settings().audioPlaybackSpeedChanges(
	) | rpl::on_next([=] {
		raw->reloadFromLookup();
	}, lifetime);
	return result;
}

bool SpeedAvailable(const AudioMsgId &track) {
	return track
		&& track.changeablePlaybackSpeed()
		&& ::Media::Audio::SupportsSpeedControl();
}

CoverCache::CoverCache(Fn<void()> repaint) : _repaint(std::move(repaint)) {
	SmallCoverChanges(
	) | rpl::on_next([=](DocumentId id) {
		for (auto i = begin(_entries); i != end(_entries);) {
			if (!i->second.media && i->first->id == id) {
				i = _entries.erase(i);
			} else {
				++i;
			}
		}
		_repaint();
	}, _lifetime);
	Library::Instance().coverLoaded(
	) | rpl::on_next([=](const QString &) {
		_repaint();
	}, _lifetime);
	YouTubeClient::Instance().thumbnailLoaded(
	) | rpl::on_next([=](const QString &) {
		_repaint();
	}, _lifetime);
}

CoverCache::~CoverCache() = default;

void CoverCache::subscribe(not_null<Main::Session*> session) {
	if (!_sessions.emplace(session).second) {
		return;
	}
	session->downloaderTaskFinished(
	) | rpl::on_next([=] {
		for (const auto &[document, entry] : _entries) {
			if (!entry.full) {
				_repaint();
				return;
			}
		}
	}, _lifetime);
	session->account().sessionChanges(
	) | rpl::on_next([=] {
		// The files go away with their session.
		for (auto i = begin(_entries); i != end(_entries);) {
			if (&i->first->session() == session) {
				i = _entries.erase(i);
			} else {
				++i;
			}
		}
		_sessions.remove(session);
	}, _lifetime);
}

void CoverCache::paint(
		QPainter &p,
		const AudioMsgId &track,
		QRect rect,
		int radius,
		const Scheme *scheme) {
	const auto document = track.audio();
	if (!document) {
		const auto externalCover = Engine::Instance().currentExternalCover();
		if (!externalCover.isNull()) {
			const auto rounded = PrepareCover(
				externalCover,
				rect.width(),
				radius);
			p.drawImage(rect.topLeft(), rounded);
			return;
		}
		PaintNoCover(p, rect, radius, scheme);
		return;
	}
	const auto size = rect.width();
	auto i = _entries.find(document);
	if (!document->isSongWithCover()
		&& (i == end(_entries) || i->second.size != size)) {
		const auto found = SmallCover(document->id);
		if (found.isNull()) {
			PaintNoCover(p, rect, radius, scheme);
			return;
		} else if (_entries.size() >= kKeepCovers) {
			_entries.clear();
		}
		subscribe(&document->session());
		_entries[document] = Entry{
			.image = PrepareCover(found, size, radius),
			.size = size,
			.full = true,
		};
		i = _entries.find(document);
	} else if (i == end(_entries)) {
		if (_entries.size() >= kKeepCovers) {
			_entries.clear();
		}
		subscribe(&document->session());
		auto entry = Entry{ .media = document->createMediaView() };
		entry.media->thumbnailWanted(track.contextId());
		i = _entries.emplace(document, std::move(entry)).first;
	}
	auto &entry = i->second;
	if (entry.media && (entry.size != size || !entry.full)) {
		if (const auto image = entry.media->thumbnail()) {
			entry.image = PrepareCover(image->original(), size, radius);
			entry.full = true;
			entry.size = size;
		} else if (entry.size != size) {
			const auto blurred = entry.media->thumbnailInline();
			entry.image = blurred
				? PrepareCover(
					Images::Blur(blurred->original()),
					size,
					radius)
				: QImage();
			entry.full = false;
			entry.size = size;
		}
	}
	if (entry.image.isNull()) {
		PaintNoCover(p, rect, radius, scheme);
	} else {
		p.drawImage(rect.topLeft(), entry.image);
	}
}

void CoverCache::paintLocalCover(
		QPainter &p,
		const QString &trackId,
		QRect rect,
		int radius,
		const Scheme *scheme) {
	if (!trackId.isEmpty()) {
		const auto img = Library::Instance().coverFor(trackId);
		if (!img.isNull()) {
			p.drawImage(
				rect.topLeft(),
				PrepareCover(img, rect.width(), radius));
			return;
		}
	}
	PaintNoCover(p, rect, radius, scheme);
}

void CoverCache::paintRemoteCover(
		QPainter &p,
		const QString &coverUrl,
		QRect rect,
		int radius,
		const Scheme *scheme) {
	if (!coverUrl.isEmpty()) {
		const auto img = YouTubeClient::Instance().thumbnailFor(coverUrl);
		if (!img.isNull()) {
			p.drawImage(
				rect.topLeft(),
				PrepareCover(img, rect.width(), radius));
			return;
		}
	}
	PaintNoCover(p, rect, radius, scheme);
}

void CoverCache::paintQueueTrack(
		QPainter &p,
		const QueueTrack &track,
		QRect rect,
		int radius,
		const Scheme *scheme) {
	if (track.isTelegram()) {
		const auto tg = Engine::Instance().telegramAudioId(track);
		if (tg) {
			paint(p, tg, rect, radius, scheme);
			return;
		}
	}
	if (track.isLocal()) {
		const auto img = Library::Instance().coverFor(track.id);
		if (!img.isNull()) {
			p.drawImage(
				rect.topLeft(),
				PrepareCover(img, rect.width(), radius));
			return;
		}
	}
	if (const auto cur = Engine::Instance().currentTrack();
		cur && cur->id == track.id) {
		const auto cover = Engine::Instance().currentExternalCover();
		if (!cover.isNull()) {
			p.drawImage(
				rect.topLeft(),
				PrepareCover(cover, rect.width(), radius));
			return;
		}
	}
	if (!track.coverUrl.isEmpty()) {
		const auto img = YouTubeClient::Instance().thumbnailFor(track.coverUrl);
		if (!img.isNull()) {
			p.drawImage(
				rect.topLeft(),
				PrepareCover(img, rect.width(), radius));
			return;
		}
	}
	PaintNoCover(p, rect, radius, scheme);
}

SeekLine::SeekLine(QWidget *parent) : ContinuousSlider(parent) {
	setCursor(style::cur_pointer);
}

QSize SeekLine::getSeekDecreaseSize() const {
	return QSize();
}

float64 SeekLine::getOverDuration() const {
	return st::mzPlayerSeekDuration;
}

void SeekLine::focusInEvent(QFocusEvent *e) {
	update();
}

void SeekLine::focusOutEvent(QFocusEvent *e) {
	update();
}

void SeekLine::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	const auto line = float64(st::mzPlayerSeekLine);
	const auto dot = st::mzPlayerSeekDot / 2.;
	const auto left = line / 2.;
	const auto length = std::max(width() - 2. * left, 0.);
	const auto played = length * std::clamp(getCurrentValue(), 0., 1.);
	const auto middle = height() / 2.;
	const auto pen = [&](const style::color &color) {
		return QPen(
			color->c,
			line,
			Qt::SolidLine,
			Qt::RoundCap,
			Qt::RoundJoin);
	};

	p.setBrush(Qt::NoBrush);
	if (played < length) {
		p.setPen(pen(st::mediaPlayerInactiveFg));
		p.drawLine(
			QPointF(left + played, middle),
			QPointF(left + length, middle));
	}
	if (played > 0.) {
		p.setPen(pen(isDisabled()
			? st::mediaPlayerDisabledFg
			: st::mediaPlayerActiveFg));
		p.drawLine(
			QPointF(left, middle),
			QPointF(left + played, middle));
	}
	const auto shown = isDisabled()
		? 0.
		: hasFocus()
		? 1.
		: getCurrentOverFactor();
	if (shown > 0.) {
		p.setPen(Qt::NoPen);
		p.setBrush(st::mediaPlayerActiveFg);
		p.drawEllipse(
			QPointF(left + played, middle),
			dot * shown,
			dot * shown);
	}
}

PlayButton::PlayButton(QWidget *parent)
: RippleButton(parent, st::mzPlayerPlayRipple)
, _layout(st::mediaPlayerPlayIcon, [=] { update(); }) {
	resize(st::mzPlayerPlaySize, st::mzPlayerPlaySize);
}

void PlayButton::setState(State state) {
	_layout.setState(state);
	const auto playing = (state == State::Pause);
	if (_playing != playing) {
		_playing = playing;
		_shapeAnimation.start(
			[=] { update(); },
			_playing ? 0. : 1.,
			_playing ? 1. : 0.,
			st::slideWrapDuration,
			anim::easeOutCubic);
	}
}

void PlayButton::onStateChanged(
		AbstractButton::State was,
		StateChangeSource source) {
	RippleButton::onStateChanged(was, source);
	update();
}

QImage PlayButton::prepareRippleMask() const {
	return Ui::RippleAnimation::RoundRectMask(size(), _playing
		? st::mzPlayerPlayRadius
		: (width() / 2));
}

void PlayButton::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	{
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(isOver() ? st::activeButtonBgOver : st::activeButtonBg);
		const auto shape = _shapeAnimation.value(_playing ? 1. : 0.);
		const auto circle = width() / 2.;
		const auto radius = circle
			+ (st::mzPlayerPlayRadius - circle) * shape;
		p.drawRoundedRect(rect(), radius, radius);
	}
	paintRipple(p, 0, 0);
	const auto icon = st::mediaPlayerPlayIcon.size;
	p.translate(
		(width() - icon.width()) / 2,
		(height() - icon.height()) / 2);
	_layout.paint(p, st::activeButtonFg);
}

ChevronButton::ChevronButton(QWidget *parent)
: RippleButton(parent, st::mzPlayerButton.ripple) {
	resize(st::mzPlayerButton.width, st::mzPlayerButton.height);
}

QImage ChevronButton::prepareRippleMask() const {
	return Ui::RippleAnimation::EllipseMask(size());
}

void ChevronButton::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	paintRipple(p, 0, 0);

	auto hq = PainterHighQualityEnabler(p);
	const auto w = st::mzPlayerChevronSize.width() / 2.;
	const auto h = st::mzPlayerChevronSize.height() / 2.;
	p.translate(width() / 2., height() / 2.);
	p.setBrush(Qt::NoBrush);
	p.setPen(QPen(
		(isOver() ? st::menuIconFgOver : st::menuIconFg)->c,
		st::mzPlayerChevronLine,
		Qt::SolidLine,
		Qt::RoundCap,
		Qt::RoundJoin));
	const auto points = std::array<QPointF, 3>{ {
		QPointF(-w, h),
		QPointF(0., -h),
		QPointF(w, h),
	} };
	p.drawPolyline(points.data(), int(points.size()));
}

MetaButton::MetaButton(QWidget *parent)
: RippleButton(parent, st::defaultRippleAnimation)
, _covers([=] { update(); }) {
	const auto &padding = st::mzPlayerMetaPadding;
	resize(width(), padding.top() + st::mzPlayerMetaCover + padding.bottom());
}

void MetaButton::setTrack(const AudioMsgId &track) {
	_track = track;
	const auto peer = TrackPeer(track);
	const auto source = peer
		? PeerTitle(peer)
		: [&] {
			if (const auto ext = Engine::Instance().trackForAudioId(track)) {
				return ext->sourceLabel;
			}
			return QString();
		}();
	_title.setText(
		st::semiboldTextStyle,
		TrackTitle(track),
		Ui::NameTextOptions());
	_subtitle.setText(
		st::mzPlayerSmallTextStyle,
		JoinWithDot(TrackArtist(track), source),
		Ui::NameTextOptions());
	accessibilityNameChanged();
	update();
}

QString MetaButton::accessibilityName() {
	const auto subtitle = _subtitle.toString();
	return subtitle.isEmpty()
		? _title.toString()
		: (_title.toString() + u", "_q + subtitle);
}

int MetaButton::fullWidth() const {
	const auto &padding = st::mzPlayerMetaPadding;
	return padding.left()
		+ st::mzPlayerMetaCover
		+ st::mzPlayerMetaSkip
		+ std::max(_title.maxWidth(), _subtitle.maxWidth())
		+ padding.right();
}

QImage MetaButton::prepareRippleMask() const {
	return Ui::RippleAnimation::RoundRectMask(size(), st::mzPlayerRadius);
}

void MetaButton::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	if (isOver()) {
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowBgOver);
		p.drawRoundedRect(rect(), st::mzPlayerRadius, st::mzPlayerRadius);
	}
	paintRipple(p, 0, 0);

	const auto &padding = st::mzPlayerMetaPadding;
	const auto cover = style::rtlrect(
		padding.left(),
		padding.top(),
		st::mzPlayerMetaCover,
		st::mzPlayerMetaCover,
		width());
	_covers.paint(p, _track, cover, st::mzPlayerCoverRadius);

	const auto left = padding.left()
		+ st::mzPlayerMetaCover
		+ st::mzPlayerMetaSkip;
	const auto available = width() - left - padding.right();
	if (available <= 0) {
		return;
	}
	const auto titleHeight = st::semiboldTextStyle.font->height;
	const auto subtitleHeight = _subtitle.isEmpty()
		? 0
		: st::mzPlayerSmallFont->height;
	const auto top = (height() - titleHeight - subtitleHeight) / 2;
	p.setPen(st::windowFg);
	_title.drawLeftElided(p, left, top, available, width());
	if (subtitleHeight) {
		p.setPen(st::windowSubTextFg);
		_subtitle.drawLeftElided(
			p,
			left,
			top + titleHeight,
			available,
			width());
	}
}

TrackList::TrackList(QWidget *parent, Descriptor &&descriptor)
: RpWidget(parent)
, _controller(descriptor.controller)
, _play(std::move(descriptor.play))
, _playIndex(std::move(descriptor.playIndex))
, _moveRow(std::move(descriptor.moveRow))
, _removeRow(std::move(descriptor.removeRow))
, _clearQueue(std::move(descriptor.clearQueue))
, _fillMenu(std::move(descriptor.fillMenu))
, _chats(descriptor.chats)
, _queueMode(descriptor.queueMode)
, _covers([=] { update(); })
, _current(::Media::Player::instance()->current(AudioMsgId::Type::Song))
, _preloader(std::make_unique<Preloader>())
, _preloadTimer([=] { preloadVisible(); }) {
	setMouseTracking(true);
	setFocusPolicy(Qt::StrongFocus);

	::Media::Player::instance()->trackChanged(
	) | rpl::filter([=](AudioMsgId::Type type) {
		return (type == AudioMsgId::Type::Song);
	}) | rpl::on_next([=] {
		_current = ::Media::Player::instance()->current(
			AudioMsgId::Type::Song);
		update();
	}, lifetime());
	Engine::Instance().metadataChanges(
	) | rpl::on_next([=] {
		if (_useQueueTracks) {
			_rows.clear();
			update();
		}
	}, lifetime());
}

TrackList::~TrackList() = default;

void TrackList::setTracks(std::vector<AudioMsgId> tracks) {
	_tracksLifetime.destroy();
	_useQueueTracks = false;
	_queueTracks.clear();
	_activeQueueIndex = -1;
	_tracks = std::move(tracks);
	_rows.clear();
	_checked.clear();
	_lastCheckedAnchor = -1;
	_selected = _pressed = _dragging = _dropTarget = -1;
	setCursor(style::cur_default);

	// The files go away with their session.
	auto sessions = base::flat_set<not_null<Main::Session*>>();
	for (const auto &track : _tracks) {
		const auto doc = track.audio();
		if (!doc) {
			continue;
		}
		const auto session = &doc->session();
		if (sessions.emplace(session).second) {
			session->account().sessionChanges(
			) | rpl::on_next([=] {
				clearTracks();
			}, _tracksLifetime);
		}
	}
	updateAccessibleName();
	if (width() > 0) {
		resizeToWidth(width());
	}
	_preloadTimer.callOnce(kPrepareDelay);
	update();
}

void TrackList::setQueueTracks(std::vector<QueueTrack> tracks, int activeIndex) {
	_tracksLifetime.destroy();
	_useQueueTracks = true;
	_tracks.clear();
	_queueTracks = std::move(tracks);
	_activeQueueIndex = activeIndex;
	_rows.clear();
	_checked.clear();
	_lastCheckedAnchor = -1;
	_selected = _pressed = _dragging = _dropTarget = -1;
	setCursor(style::cur_default);
	updateAccessibleName();
	if (width() > 0) {
		resizeToWidth(width());
	}
	update();
}

void TrackList::clearTracks() {
	_tracks.clear();
	_queueTracks.clear();
	_activeQueueIndex = -1;
	_rows.clear();
	_checked.clear();
	_lastCheckedAnchor = -1;
	_current = AudioMsgId();
	_selected = _pressed = _dragging = _dropTarget = -1;
	_menu = nullptr;
	if (width() > 0) {
		resizeToWidth(width());
	}
	update();
}

void TrackList::setSelectionMode(bool enabled) {
	if (_selectionMode == enabled) {
		return;
	}
	_selectionMode = enabled;
	if (!enabled && !_checked.empty()) {
		_checked.clear();
		_lastCheckedAnchor = -1;
	}
	update();
	_selectionChanges.fire({});
}

void TrackList::clearSelection() {
	if (!_selectionMode && _checked.empty()) {
		return;
	}
	_selectionMode = false;
	_checked.clear();
	_lastCheckedAnchor = -1;
	update();
	_selectionChanges.fire({});
}

void TrackList::toggleChecked(int index) {
	if (index < 0 || index >= itemCount()) {
		return;
	}
	if (_checked.contains(index)) {
		_checked.remove(index);
	} else {
		_checked.emplace(index);
	}
	_lastCheckedAnchor = index;
	update();
	_selectionChanges.fire({});
}

std::vector<int> TrackList::selectedIndices() const {
	auto out = std::vector<int>();
	out.reserve(_checked.size());
	for (const auto idx : _checked) {
		if (idx >= 0 && idx < itemCount()) {
			out.push_back(idx);
		}
	}
	std::sort(out.begin(), out.end());
	return out;
}

void TrackList::setChatsShown(bool shown) {
	if (_chats != shown) {
		_chats = shown;
		update();
	}
}

void TrackList::setScheme(not_null<const Scheme*> scheme) {
	_scheme = scheme;
	update();
}

int TrackList::indexOf(const AudioMsgId &track) const {
	if (_useQueueTracks) {
		return _activeQueueIndex;
	}
	const auto i = ranges::find_if(_tracks, [&](const AudioMsgId &other) {
		return SameTrack(track, other);
	});
	return (i != end(_tracks)) ? int(i - begin(_tracks)) : -1;
}

int TrackList::rowHeight() const {
	return st::mzPlayerRowHeight;
}

int TrackList::rowTop(int index) const {
	return index * rowHeight();
}

int TrackList::resizeGetHeight(int newWidth) {
	return itemCount() * rowHeight();
}

void TrackList::visibleTopBottomUpdated(int visibleTop, int visibleBottom) {
	_visibleTop = visibleTop;
	_visibleBottom = visibleBottom;
	if (!_useQueueTracks) {
		_preloadTimer.callOnce(kPrepareDelay);
	}
	checkEdges();
}

void TrackList::showEvent(QShowEvent *e) {
	if (!_useQueueTracks) {
		_preloadTimer.callOnce(kPrepareDelay);
	}
}

// Once the list stops: a long one is not asked about while it scrolls by.
void TrackList::preloadVisible() {
	if (!isVisible() || _useQueueTracks) {
		return;
	}
	const auto shown = VisibleRows(
		_visibleTop,
		_visibleBottom,
		rowHeight(),
		int(_tracks.size()));
	const auto till = std::min(
		shown.till + kPrepareRows,
		int(_tracks.size()));
	auto tracks = std::vector<AudioMsgId>();
	if (shown.from < shown.till) {
		tracks.assign(
			begin(_tracks) + shown.from,
			begin(_tracks) + till);
	}
	// The rows that have only the logo are the first.
	ranges::stable_partition(tracks, [](const AudioMsgId &track) {
		return !track.audio() || !track.audio()->isSongWithCover();
	});
	_preloader->setTracks(std::move(tracks));
}

void TrackList::checkEdges() {
	const auto count = itemCount();
	const auto shown = VisibleRows(
		_visibleTop,
		_visibleBottom,
		rowHeight(),
		count);
	if (shown.till > shown.from
		&& (shown.from < kPreloadRows
			|| shown.till + kPreloadRows > count)) {
		_edgeReached.fire({});
	}
}

TrackList::Row &TrackList::row(int index) {
	const auto i = _rows.find(index);
	if (i != end(_rows)) {
		return i->second;
	} else if (_rows.size() >= kKeepRows) {
		_rows.clear();
	}
	auto result = Row();
	if (_useQueueTracks) {
		const auto &track = _queueTracks[index];
		result.title.setText(
			st::semiboldTextStyle,
			track.displayTitle(),
			Ui::NameTextOptions());
		result.artist.setText(
			st::mzPlayerSmallTextStyle,
			track.displayArtist(),
			Ui::NameTextOptions());
		result.chat.setText(
			st::mzPlayerSmallTextStyle,
			track.sourceLabel,
			Ui::NameTextOptions());
		result.duration = (track.durationMs > 0)
			? Ui::FormatDurationText(track.durationMs / 1000)
			: QString();
	} else {
		const auto &track = _tracks[index];
		const auto peer = TrackPeer(track);
		result.title.setText(
			st::semiboldTextStyle,
			TrackTitle(track),
			Ui::NameTextOptions());
		result.artist.setText(
			st::mzPlayerSmallTextStyle,
			TrackArtist(track),
			Ui::NameTextOptions());
		result.chat.setText(
			st::mzPlayerSmallTextStyle,
			peer ? PeerTitle(peer) : QString(),
			Ui::NameTextOptions());
		result.duration = TrackDuration(track);
	}
	result.durationWidth = st::mzPlayerSmallFont->width(result.duration);
	return _rows.emplace(index, std::move(result)).first->second;
}

void TrackList::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto clip = e->rect();
	const auto count = itemCount();
	const auto shown = VisibleRows(
		clip.top(),
		clip.top() + clip.height(),
		rowHeight(),
		count);
	for (auto i = shown.from; i != shown.till; ++i) {
		p.save();
		p.translate(0, rowTop(i));
		paintRow(p, i);
		p.restore();
	}
	if (_dragging >= 0 && _dropTarget >= 0 && _dropTarget != _dragging) {
		const auto lineY = (_dropTarget > _dragging)
			? rowTop(_dropTarget + 1) - st::lineWidth * 2
			: rowTop(_dropTarget);
		p.fillRect(
			st::mzPlayerRowPadding,
			lineY,
			width() - 2 * st::mzPlayerRowPadding,
			st::lineWidth * 2,
			_scheme ? ToColor(_scheme->primary) : st::windowActiveTextFg->c);
	}
}

void TrackList::paintRow(QPainter &p, int index) {
	auto &data = row(index);
	const auto current = _useQueueTracks
		? (index == _activeQueueIndex)
		: SameTrack(_tracks[index], _current);
	const auto selected = (_menu || _pressed >= 0)
		? (index == ((_pressed >= 0) ? _pressed : _selected))
		: (index == _selected);
	const auto checked = _checked.contains(index);
	const auto inSelect = selectionMode();
	const auto outerw = width();
	const auto s = _scheme;
	const auto fg = s ? ToColor(s->onSurface) : st::windowFg->c;
	const auto subFg = s
		? ToColor(s->onSurfaceVariant)
		: st::windowSubTextFg->c;
	const auto currentFg = s
		? ToColor(s->onSecondaryContainer)
		: st::windowActiveTextFg->c;
	const auto currentSubFg = s ? currentFg : fg;
	const auto currentBg = s
		? ToColor(s->secondaryContainer)
		: st::lightButtonBgOver->c;
	const auto overBg = s
		? ToColor(s->onSurface, 0.08)
		: st::windowBgOver->c;
	const auto checkedBg = s
		? ToColor(s->primaryContainer, 0.55)
		: st::lightButtonBgOver->c;
	if (checked || current || selected) {
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(checked ? checkedBg : (current ? currentBg : overBg));
		p.drawRoundedRect(
			QRect(0, 0, outerw, rowHeight()),
			s ? st::mzPlayerRowRadius : st::mzPlayerRadius,
			s ? st::mzPlayerRowRadius : st::mzPlayerRadius);
	}

	const auto padding = st::mzPlayerRowPadding;
	const auto skip = st::mzPlayerRowSkip;
	const auto checkGap = inSelect ? (style::ConvertScale(20) + skip) : 0;
	if (inSelect) {
		auto hq = PainterHighQualityEnabler(p);
		const auto boxSize = style::ConvertScale(18);
		const auto boxRect = style::rtlrect(
			padding,
			(rowHeight() - boxSize) / 2,
			boxSize,
			boxSize,
			outerw);
		if (checked) {
			p.setPen(Qt::NoPen);
			p.setBrush(s ? ToColor(s->primary) : st::windowActiveTextFg->c);
			p.drawRoundedRect(boxRect, style::ConvertScale(5), style::ConvertScale(5));
			st::menuIconSelect.paintInCenter(
				p,
				boxRect,
				s ? ToColor(s->onPrimary) : st::windowBg->c);
		} else {
			p.setPen(QPen(subFg, std::max(1, style::ConvertScale(1))));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(boxRect, style::ConvertScale(5), style::ConvertScale(5));
		}
	}
	const auto cover = st::mzPlayerRowCover;
	const auto coverRect = style::rtlrect(
		padding + checkGap,
		(rowHeight() - cover) / 2,
		cover,
		cover,
		outerw);
	const auto coverRadius = s
		? st::mzPlayerRowCoverRadius
		: st::mzPlayerCoverRadius;
	if (_useQueueTracks) {
		_covers.paintQueueTrack(p, _queueTracks[index], coverRect, coverRadius, s);
	} else {
		_covers.paint(p, _tracks[index], coverRect, coverRadius, s);
	}

	const auto &font = st::mzPlayerSmallFont;
	p.setFont(font);
	p.setPen(current ? currentSubFg : subFg);
	const auto durationLeft = outerw - padding - data.durationWidth;
	p.drawText(
		style::RightToLeft() ? padding : durationLeft,
		(rowHeight() - font->height) / 2 + font->ascent,
		data.duration);

	auto badgeGap = 0;
	if (_useQueueTracks && _queueTracks[index].isYouTube()) {
		const auto &t = _queueTracks[index];
		if (!t.localPath.isEmpty()
			|| DownloadManager::Instance().isDownloaded(t.videoId)) {
			const auto badgeSize = style::ConvertScale(16);
			const auto badgeX = durationLeft - badgeSize - style::ConvertScale(8);
			const auto badgeRect = style::rtlrect(
				badgeX,
				(rowHeight() - badgeSize) / 2,
				badgeSize,
				badgeSize,
				outerw);
			st::menuIconDownload.paintInCenter(
				p,
				badgeRect,
				s ? ToColor(s->primary) : st::windowActiveTextFg->c);
			badgeGap = badgeSize + style::ConvertScale(10);
		}
	}

	const auto left = padding + checkGap + cover + skip;
	const auto till = (_chats
		? (outerw - padding - st::mzPlayerRowDuration)
		: durationLeft) - badgeGap;
	const auto available = till - skip - left;
	if (available <= 0) {
		return;
	}
	const auto nameWidth = _chats
		? ((available - skip) * 7 / 12)
		: available;
	const auto titleHeight = st::semiboldTextStyle.font->height;
	const auto artistHeight = data.artist.isEmpty() ? 0 : font->height;
	const auto top = (rowHeight() - titleHeight - artistHeight) / 2;
	p.setPen(current ? currentFg : fg);
	data.title.drawLeftElided(p, left, top, nameWidth, outerw);
	p.setPen(current ? currentSubFg : subFg);
	if (artistHeight) {
		data.artist.drawLeftElided(
			p,
			left,
			top + titleHeight,
			nameWidth,
			outerw);
	}
	if (_chats && !data.chat.isEmpty()) {
		data.chat.drawLeftElided(
			p,
			left + nameWidth + skip,
			(rowHeight() - font->height) / 2,
			available - nameWidth - skip,
			outerw);
	}
}

int TrackList::rowAt(QPoint position) const {
	const auto index = position.y() / rowHeight();
	return (rect().contains(position)
		&& index >= 0
		&& index < itemCount())
		? index
		: -1;
}

void TrackList::updateRow(int index) {
	if (index >= 0) {
		update(0, rowTop(index), width(), rowHeight());
	}
}

void TrackList::updateAccessibleName() {
	if (_selected >= 0 && _selected < itemCount()) {
		if (_useQueueTracks) {
			const auto &t = _queueTracks[_selected];
			setAccessibleName(t.displayTitle() + u", "_q + t.displayArtist());
		} else {
			setAccessibleName(TrackTitle(_tracks[_selected])
				+ u", "_q
				+ TrackArtist(_tracks[_selected]));
		}
	} else {
		setAccessibleName(TrNow("player_queue"));
	}
}

void TrackList::setSelected(int index) {
	if (_selected != index) {
		updateRow(std::exchange(_selected, index));
		updateRow(_selected);
		updateAccessibleName();
	}
}

void TrackList::mouseMoveEvent(QMouseEvent *e) {
	const auto index = rowAt(e->pos());
	if (_queueMode
		&& _moveRow
		&& _pressed >= 0
		&& (e->buttons() & Qt::LeftButton)) {
		if (_dragging < 0
			&& (e->pos() - _pressPos).manhattanLength() >= 6) {
			_dragging = _pressed;
		}
		if (_dragging >= 0) {
			const auto clamped = std::clamp(
				e->pos().y() / rowHeight(),
				0,
				std::max(itemCount() - 1, 0));
			if (_dropTarget != clamped) {
				_dropTarget = clamped;
				update();
			}
			setCursor(style::cur_sizeall);
			return;
		}
	}
	setSelected(index);
	setCursor((index >= 0) ? style::cur_pointer : style::cur_default);
}

void TrackList::mousePressEvent(QMouseEvent *e) {
	if (e->button() == Qt::LeftButton) {
		_pressed = rowAt(e->pos());
		_pressPos = e->pos();
		_dragging = -1;
		_dropTarget = -1;
		setSelected(_pressed);
	}
}

void TrackList::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) {
		return;
	}
	const auto dragging = std::exchange(_dragging, -1);
	const auto dropTarget = std::exchange(_dropTarget, -1);
	const auto pressed = std::exchange(_pressed, -1);
	const auto index = rowAt(e->pos());
	setSelected(index);
	setCursor((index >= 0) ? style::cur_pointer : style::cur_default);
	if (dragging >= 0) {
		update();
		if (dropTarget >= 0 && dropTarget != dragging && _moveRow) {
			_moveRow(dragging, dropTarget);
		}
		return;
	}
	if (index >= 0 && index == pressed) {
		const auto mods = e->modifiers();
		if (!_queueMode
			&& ((mods & Qt::ControlModifier)
				|| (mods & Qt::ShiftModifier)
				|| selectionMode())) {
			if ((mods & Qt::ShiftModifier) && _lastCheckedAnchor >= 0) {
				const auto lo = std::min(_lastCheckedAnchor, index);
				const auto hi = std::max(_lastCheckedAnchor, index);
				for (auto i = lo; i <= hi; ++i) {
					_checked.emplace(i);
				}
				update();
				_selectionChanges.fire({});
			} else {
				toggleChecked(index);
			}
			return;
		}
		if (_useQueueTracks) {
			if (_playIndex) {
				_playIndex(index);
			}
		} else if (_play) {
			_play(_tracks[index]);
		}
	}
}

void TrackList::leaveEventHook(QEvent *e) {
	if (!_menu) {
		setSelected(-1);
	}
	RpWidget::leaveEventHook(e);
}

void TrackList::focusOutEvent(QFocusEvent *e) {
	if (!_menu && !underMouse()) {
		setSelected(-1);
	}
}

void TrackList::keyPressEvent(QKeyEvent *e) {
	const auto count = itemCount();
	const auto key = e->key();
	const auto select = [&](int index) {
		if (count > 0) {
			setSelected(std::clamp(index, 0, count - 1));
			_rowSelected.fire_copy(_selected);
		}
	};
	const auto from = (_selected >= 0) ? _selected : indexOf(_current);
	const auto page = std::max(
		(_visibleBottom - _visibleTop) / rowHeight() - 1,
		1);
	if (key == Qt::Key_Down) {
		select(from + 1);
	} else if (key == Qt::Key_Up) {
		select(from - 1);
	} else if (key == Qt::Key_PageDown) {
		select(from + page);
	} else if (key == Qt::Key_PageUp) {
		select(from - page);
	} else if (key == Qt::Key_Home) {
		select(0);
	} else if (key == Qt::Key_End) {
		select(count - 1);
	} else if ((key == Qt::Key_Return
		|| key == Qt::Key_Enter
		|| key == Qt::Key_Space) && _selected >= 0) {
		if (_useQueueTracks) {
			if (_playIndex) {
				_playIndex(_selected);
			}
		} else if (_play) {
			_play(_tracks[_selected]);
		}
	} else {
		e->ignore();
	}
}

void TrackList::contextMenuEvent(QContextMenuEvent *e) {
	const auto index = (e->reason() == QContextMenuEvent::Mouse)
		? rowAt(e->pos())
		: _selected;
	if (index < 0 || index >= itemCount()) {
		return;
	}
	setSelected(index);
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	if (_fillMenu) {
		_fillMenu(_menu.get(), index);
	} else if (_queueMode) {
		if (_removeRow) {
			_menu->addAction(
				TrNow("player_remove_from_queue"),
				[=] { _removeRow(index); },
				&st::menuIconDelete);
		}
		if (_clearQueue && itemCount() > 1) {
			_menu->addAction(
				TrNow("player_clear_queue"),
				[=] { _clearQueue(); },
				&st::menuIconClear);
		}
		if (_useQueueTracks) {
			FillQueueTrackMenu(_menu.get(), _controller, _queueTracks[index]);
		} else {
			FillTrackMenu(_menu.get(), _controller, _tracks[index]);
		}
	} else if (_useQueueTracks) {
		FillQueueTrackMenu(_menu.get(), _controller, _queueTracks[index]);
	} else {
		FillTrackMenu(_menu.get(), _controller, _tracks[index]);
	}
	if (_menu->empty()) {
		_menu = nullptr;
		return;
	}
	_menu->setDestroyedCallback(crl::guard(this, [=] {
		if (!underMouse()) {
			setSelected(-1);
		}
	}));
	_menu->popup(e->globalPos());
}

} // namespace MZGram::Player
