/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/tests/mzgram_ui_scenes.h"

#if defined _DEBUG || defined TDESKTOP_RELEASE_TEST_HARNESS

#include "api/api_chat_links.h"
#include "api/api_websites.h"
#include "apiwrap.h"
#include "base/unixtime.h"
#include "boxes/add_contact_box.h"
#include "boxes/connection_box.h"
#include "boxes/keys_legend.h"
#include "boxes/peer_list_box.h"
#include "boxes/peers/edit_peer_color_box.h"
#include "boxes/peers/prepare_short_info_box.h"
#include "boxes/peers/toggle_topics_box.h"
#include "boxes/premium_preview_box.h"
#include "boxes/star_gift_box.h"
#include "boxes/star_gift_craft_box.h"
#include "boxes/star_gift_preview_box.h"
#include "boxes/stickers_box.h"
#include "core/application.h"
#include "data/business/data_shortcut_messages.h"
#include "data/data_boosts.h"
#include "data/data_channel.h"
#include "data/data_document.h"
#include "data/data_session.h"
#include "data/data_star_gift.h"
#include "data/data_user.h"
#include "data/notify/data_notify_settings.h"
#include "data/notify/data_peer_notify_settings.h"
#include "info/channel_statistics/boosts/create_giveaway_box.h"
#include "info/channel_statistics/boosts/info_boosts_widget.h"
#include "info/channel_statistics/earn/info_channel_earn_widget.h"
#include "info/info_memento.h"
#include "info/peer_gifts/info_peer_gifts_common.h"
#include "info/peer_gifts/info_peer_gifts_widget.h"
#include "info/statistics/info_statistics_common.h"
#include "info/statistics/info_statistics_widget.h"
#include "info/userpic/info_userpic_emoji_builder.h"
#include "info/userpic/info_userpic_emoji_builder_common.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "settings/business/settings_chat_links.h"
#include "settings/business/settings_greeting.h"
#include "settings/business/settings_shortcut_messages.h"
#include "settings/sections/settings_credits.h"
#include "settings/sections/settings_local_storage.h"
#include "settings/sections/settings_news_hidden_channels.h"
#include "settings/sections/settings_notifications_type.h"
#include "settings/sections/settings_passkeys.h"
#include "settings/sections/settings_premium.h"
#include "settings/sections/settings_websites.h"
#include "settings/settings_credits_graphics.h"
#include "settings/settings_intro.h"
#include "statistics/statistics_data_deserialize.h"
#include "ui/boxes/about_cocoon_box.h"
#include "ui/boxes/boost_box.h"
#include "ui/boxes/calendar_box.h"
#include "ui/boxes/choose_date_time.h"
#include "ui/boxes/collectible_info_box.h"
#include "ui/boxes/edit_birthday_box.h"
#include "ui/boxes/edit_invite_link.h"
#include "ui/boxes/emoji_stake_box.h"
#include "ui/boxes/peer_qr_box.h"
#include "ui/dynamic_thumbnails.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/separate_panel.h"
#include "wallet/wallet_panel.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include "styles/style_settings.h"

namespace MZGram::Test {
namespace {

template <typename Tag, typename Tag::Type Field>
struct Reach {
	friend typename Tag::Type Get(Tag) {
		return Field;
	}
};
struct WebsitesList {
	using Type = Api::Websites::List Api::Websites::*;
	friend Type Get(WebsitesList);
};
struct WebsitesTime {
	using Type = crl::time Api::Websites::*;
	friend Type Get(WebsitesTime);
};
struct LinksList {
	using Type = std::vector<Api::ChatLink> Api::ChatLinks::*;
	friend Type Get(LinksList);
};
struct LinksLoaded {
	using Type = bool Api::ChatLinks::*;
	friend Type Get(LinksLoaded);
};
struct ShortcutsLoaded {
	using Type = bool Data::ShortcutMessages::*;
	friend Type Get(ShortcutsLoaded);
};
struct PremiumPossible {
	using Type = rpl::variable<bool> Main::Session::*;
	friend Type Get(PremiumPossible);
};
template struct Reach<WebsitesList, &Api::Websites::_list>;
template struct Reach<WebsitesTime, &Api::Websites::_lastReceived>;
template struct Reach<LinksList, &Api::ChatLinks::_list>;
template struct Reach<LinksLoaded, &Api::ChatLinks::_loaded>;
template struct Reach<
	ShortcutsLoaded,
	&Data::ShortcutMessages::_shortcutsLoaded>;
template struct Reach<PremiumPossible, &Main::Session::_premiumPossible>;

[[nodiscard]] Window::SessionController *Controller() {
	const auto window = Core::App().activePrimaryWindow();
	return window ? window->sessionController() : nullptr;
}

[[nodiscard]] Main::Session &Session() {
	return Controller()->session();
}

[[nodiscard]] not_null<UserData*> Person(uint64 id) {
	return Session().data().user(UserId(id));
}

[[nodiscard]] not_null<ChannelData*> News() {
	return Session().data().channel(ChannelId(kSceneChannel));
}

void FillWebsites() {
	auto &api = Session().api().websites();
	const auto now = base::unixtime::now();
	const auto entry = [&](uint64 hash, uint64 bot, QString domain) {
		return Api::Websites::Entry{
			.hash = hash,
			.bot = Person(bot),
			.activeTime = now - TimeId(hash) * 3600,
			.active = u"12:40"_q,
			.platform = u"Windows"_q,
			.domain = domain,
			.browser = u"Firefox"_q,
			.ip = u"192.0.2.1"_q,
			.location = u"Kyiv, Ukraine"_q,
		};
	};
	api.*Get(WebsitesList()) = {
		entry(1, 1007, u"design.example.com"_q),
		entry(2, 1009, u"library.example.org"_q),
		entry(3, 1008, u"a-very-long-name-of-a-site.example.net"_q),
	};
	api.*Get(WebsitesTime()) = crl::now();
}

void FillChatLinks() {
	auto &api = Session().api().chatLinks();
	api.*Get(LinksList()) = {
		{ u"https://t.me/m/demo1"_q, u"Order a cake"_q, { u"Hello! I want to order a cake"_q }, 14 },
		{ u"https://t.me/m/demo2"_q, QString(), { u"Good evening"_q }, 0 },
		{ u"https://t.me/m/demo3"_q, u"Delivery"_q, { u"Where is my order?"_q }, 3 },
	};
	api.*Get(LinksLoaded()) = true;
}

// The page asks a server for the list, so the rows are put in by hand.
void FillHiddenChannels() {
	const auto root = Core::App().activePrimaryWindow()->widget().get();
	for (const auto child : root->findChildren<QWidget*>()) {
		const auto list = dynamic_cast<PeerListContent*>(child);
		if (list && list->isVisible()) {
			for (const auto id : { kSceneChannel, kSceneGroup }) {
				list->appendRow(std::make_unique<PeerListRow>(
					Session().data().channel(ChannelId(id))));
			}
			list->refreshRows();
		}
	}
}

[[nodiscard]] Data::StatisticalGraph Graph(bool bars) {
	constexpr auto kDays = 60;
	auto x = QStringList();
	auto first = QStringList();
	auto second = QStringList();
	const auto start = (base::unixtime::now() / 86400 - kDays) * 86400LL;
	for (auto i = 0; i != kDays; ++i) {
		x.push_back(QString::number((start + i * 86400LL) * 1000));
		first.push_back(QString::number(400 + i * 9 + (i * 37) % 120));
		second.push_back(QString::number(150 + (i * 53) % 170));
	}
	const auto type = bars ? u"bar"_q : u"line"_q;
	const auto json = u"{\"columns\":[[\"x\",%1],[\"y0\",%2],[\"y1\",%3]],"
		"\"types\":{\"y0\":\"%4\",\"y1\":\"%4\",\"x\":\"x\"},"
		"\"names\":{\"y0\":\"Views\",\"y1\":\"Shares\"},"
		"\"colors\":{\"y0\":\"BLUE#2373DB\",\"y1\":\"GREEN#4BB34B\"}}"_q
		.arg(x.join(','), first.join(','), second.join(','), type);
	return { .chart = Statistic::StatisticalChartFromJSON(json.toUtf8()) };
}

[[nodiscard]] Data::StatisticalValue Value(float64 now, float64 before) {
	return { now, before, (now - before) / before * 100. };
}

void ShowStatistics() {
	auto state = Info::Statistics::SavedState();
	auto &channel = state.stats.channel;
	channel.endDate = base::unixtime::now();
	channel.startDate = channel.endDate - 60 * 86400;
	channel.memberCount = Value(12840, 12310);
	channel.meanViewCount = Value(4100, 4420);
	channel.meanShareCount = Value(86, 71);
	channel.meanReactionCount = Value(240, 200);
	channel.enabledNotificationsPercentage = 41.5;
	channel.memberCountGraph = Graph(false);
	channel.joinGraph = Graph(false);
	channel.messageInteractionGraph = Graph(true);
	auto memento = std::make_shared<Info::Statistics::Memento>(
		News(),
		FullMsgId());
	memento->setState(std::move(state));
	Controller()->showSection(std::make_shared<Info::Memento>(
		std::vector<std::shared_ptr<Info::ContentMemento>>(
			1,
			std::move(memento))));
}

void ShowEarn() {
	auto state = Info::ChannelEarn::Memento::SavedState();
	auto &earn = state.currencyEarn;
	earn.topHoursGraph = Graph(true);
	earn.revenueGraph = Graph(true);
	earn.usdRate = 2.5;
	earn.currentBalance = CreditsAmount(41, 500'000'000, CreditsType::Ton);
	earn.availableBalance = CreditsAmount(30, 0, CreditsType::Ton);
	earn.overallRevenue = CreditsAmount(120, 0, CreditsType::Ton);
	earn.firstHistorySlice.allLoaded = true;
	auto memento = std::make_shared<Info::ChannelEarn::Memento>(News());
	memento->setState(std::move(state));
	Controller()->showSection(std::make_shared<Info::Memento>(
		std::vector<std::shared_ptr<Info::ContentMemento>>(
			1,
			std::move(memento))));
}

void ShowBoosts() {
	auto status = Data::BoostStatus();
	status.link = u"https://t.me/boost/demo"_q;
	status.overview = {
		.mine = 1,
		.level = 3,
		.boostCount = 34,
		.currentLevelBoostCount = 30,
		.nextLevelBoostCount = 40,
		.premiumMemberCount = 120,
		.premiumMemberPercentage = 12.5,
	};
	const auto now = QDateTime::currentDateTime();
	for (const auto id : { kSceneDirectChat, uint64(1004), uint64(1006) }) {
		status.firstSliceBoosts.list.push_back({
			.id = QString::number(id),
			.userId = UserId(id),
			.date = now.addDays(-20),
			.expiresAt = now.addDays(40),
			.expiresAfterMonths = 2,
			.multiplier = 1,
		});
	}
	status.firstSliceBoosts.multipliedTotal = 3;
	status.firstSliceBoosts.allLoaded = true;
	status.prepaidGiveaway.push_back({
		.date = now,
		.id = 1,
		.months = 6,
		.quantity = 5,
		.boosts = 20,
	});
	Controller()->showSection(
		Info::Boosts::Make(News(), std::move(status)));
}

[[nodiscard]] not_null<DocumentData*> Sticker(uint64 id) {
	return Session().data().processDocument(MTP_document(
		MTP_flags(0),
		MTP_long(id),
		MTP_long(id),
		MTP_bytes(),
		MTP_int(base::unixtime::now()),
		MTP_string(u"application/x-tgsticker"_q),
		MTP_long(4096),
		MTPVector<MTPPhotoSize>(),
		MTPVector<MTPVideoSize>(),
		MTP_int(2),
		MTP_vector<MTPDocumentAttribute>({
			MTP_documentAttributeImageSize(MTP_int(512), MTP_int(512)),
			MTP_documentAttributeSticker(
				MTP_flags(0),
				MTP_string(QString::fromUtf8("\xF0\x9F\x8E\x81")),
				MTP_inputStickerSetEmpty(),
				MTPMaskCoords()),
			MTP_documentAttributeFilename(MTP_string(u"gift.tgs"_q)),
		})));
}

[[nodiscard]] std::shared_ptr<Data::UniqueGift> Unique(int number) {
	auto model = Data::UniqueGiftModel{ { u"Amber"_q, 15 }, Sticker(9001) };
	auto pattern = Data::UniqueGiftPattern{ { u"Leaf"_q, 5 }, Sticker(9002) };
	auto backdrop = Data::UniqueGiftBackdrop{ { u"Dusk"_q, 12 } };
	backdrop.centerColor = QColor(0x8e, 0x6f, 0xd6);
	backdrop.edgeColor = QColor(0x45, 0x35, 0x86);
	backdrop.patternColor = QColor(0x32, 0x25, 0x66);
	backdrop.textColor = QColor(0xd8, 0xcc, 0xff);
	backdrop.id = 1;
	return std::make_shared<Data::UniqueGift>(Data::UniqueGift{
		.id = CollectibleId(500 + number),
		.initialGiftId = 77,
		.slug = u"DemoGift-%1"_q.arg(number),
		.title = u"Demo Gift"_q,
		.ownerId = Session().userPeerId(),
		.craftChancePermille = 250,
		.starsForTransfer = 25,
		.number = number,
		.model = model,
		.pattern = pattern,
		.backdrop = backdrop,
	});
}

[[nodiscard]] Data::StarGift Gift(std::shared_ptr<Data::UniqueGift> unique) {
	return Data::StarGift{
		.id = 77,
		.unique = std::move(unique),
		.stars = 50,
		.starsConverted = 40,
		.starsToUpgrade = 100,
		.document = Sticker(9001),
		.limitedLeft = 300,
		.limitedCount = 1000,
	};
}

[[nodiscard]] Ui::BoostFeatures Features() {
	auto result = Ui::BoostFeatures();
	result.nameColorsByLevel = { { 1, 7 }, { 5, 14 } };
	result.linkStylesByLevel = { { 4, 7 } };
	result.linkLogoLevel = 4;
	result.emojiStatusLevel = 8;
	result.wallpaperLevel = 9;
	result.wallpapersCount = 8;
	result.customWallpaperLevel = 10;
	return result;
}

} // namespace

std::vector<Scene> ServerDataScenes() {
	const auto tall = QSize(1000, 1100);
	auto result = std::vector<Scene>();
	const auto add = [&](
			QString name,
			Fn<void()> open,
			Fn<void()> afterSettle = nullptr,
			Fn<void()> cleanup = nullptr) {
		result.push_back({
			.name = name,
			.size = tall,
			.open = std::move(open),
			.afterSettle = std::move(afterSettle),
			.cleanup = std::move(cleanup),
		});
	};
	// Without this the pages of Premium close themselves.
	const auto addPremium = [&](QString name, Fn<void()> open) {
		add(name, [=] {
			Session().*Get(PremiumPossible()) = true;
			open();
		}, nullptr, [] {
			Controller()->window().hideSettingsAndLayer(
				anim::type::instant);
			Session().*Get(PremiumPossible()) = false;
		});
	};
	const auto page = [](Settings::Type type) {
		return [=] { Controller()->showSettings(type); };
	};

	// Pages.
	add(u"settings_websites"_q, [] {
		FillWebsites();
		Controller()->showSettings(Settings::WebsitesId());
	});
	add(u"settings_exceptions"_q, [] {
		for (const auto id : { uint64(1005), uint64(1006), uint64(1007) }) {
			Session().data().notifySettings().apply(
				peerFromUser(UserId(id)),
				MTP_peerNotifySettings(
					MTP_flags(MTPDpeerNotifySettings::Flag::f_mute_until),
					MTPBool(),
					MTPBool(),
					MTP_int((id == 1006)
						? 0
						: std::numeric_limits<int32>::max()),
					MTPNotificationSound(),
					MTPNotificationSound(),
					MTPNotificationSound(),
					MTPBool(),
					MTPBool(),
					MTPNotificationSound(),
					MTPNotificationSound(),
					MTPNotificationSound()));
		}
		Controller()->showSettings(
			Settings::NotificationsType::Id(Data::DefaultNotify::User));
	});
	add(
		u"settings_news_hidden"_q,
		page(Settings::NewsHiddenChannelsId()),
		FillHiddenChannels);
	add(u"settings_chat_links"_q, [] {
		FillChatLinks();
		Controller()->showSettings(Settings::ChatLinksId());
	});
	addPremium(u"settings_quick_replies"_q, [] {
		auto &shortcuts = Session().data().shortcutMessages();
		shortcuts.*Get(ShortcutsLoaded()) = true;
		const auto id = shortcuts.emplaceShortcut(u"hello"_q);
		Controller()->showSettings(Settings::ShortcutMessagesId(id));
	});
	addPremium(u"settings_greeting"_q, page(Settings::GreetingId()));
	add(u"settings_storage"_q, page(Settings::LocalStorageId()));
	add(u"settings_passkeys"_q, page(Settings::PasskeysId()));
	addPremium(u"settings_premium"_q, page(Settings::PremiumId()));
	addPremium(u"settings_stars"_q, page(Settings::CreditsId()));
	addPremium(u"settings_ton"_q, page(Settings::CurrencyId()));
	result.back().settle = crl::time(3000);
	add(u"statistics"_q, ShowStatistics);
	add(u"statistics_earn"_q, ShowEarn);
	add(u"statistics_boosts"_q, ShowBoosts);
	addPremium(u"gifts"_q, [] {
		Controller()->showSection(
			Info::PeerGifts::Make(Person(kSceneDirectChat)));
	});

	// Dialogs that paint their corners themselves.
	add(u"box_premium_unavailable"_q, [] {
		ShowPremiumPreviewBox(Controller(), PremiumFeature::Stories);
	});
	addPremium(u"box_premium_stories"_q, [] {
		ShowPremiumPreviewBox(Controller(), PremiumFeature::Stories);
	});
	addPremium(u"box_premium_upload"_q, [] {
		ShowPremiumPreviewBox(Controller(), PremiumFeature::MoreUpload);
	});
	addPremium(u"box_premium_limits"_q, [] {
		Controller()->show(Box(DoubledLimitsPreviewBox, &Session()));
	});
	addPremium(u"box_premium_business"_q, [] {
		Controller()->show(Box(TelegramBusinessPreviewBox, &Session()));
	});
	add(u"box_cocoon"_q, [] {
		Controller()->show(Box(Ui::AboutCocoonBox));
	});
	add(u"box_gift_send"_q, [] {
		Controller()->show(Box(
			Ui::SendGiftBox,
			not_null(Controller()),
			not_null<PeerData*>(Person(kSceneDirectChat)),
			std::shared_ptr<Api::PremiumGiftCodeOptions>(),
			Info::PeerGifts::GiftDescriptor(
				Info::PeerGifts::GiftTypeStars{ .info = Gift(nullptr) }),
			rpl::producer<Data::GiftAuctionState>()));
	});
	add(u"box_gift_unique"_q, [] {
		Controller()->show(Box(
			Settings::GlobalStarGiftBox,
			Controller()->uiShow(),
			Gift(Unique(17)),
			Settings::StarGiftResaleInfo(),
			Settings::CreditsEntryBoxStyleOverrides(),
			std::shared_ptr<const Settings::UniqueGiftCoverActions>()));
	});
	add(u"box_gift_wear"_q, [] {
		Ui::ShowUniqueGiftWearBox(
			Controller()->uiShow(),
			Session().user(),
			*Unique(17),
			Settings::GiftWearBoxStyleOverride());
	});
	add(u"box_gift_variants"_q, [] {
		const auto gift = Unique(17);
		Controller()->show(Box(
			Ui::StarGiftPreviewBox,
			gift->title,
			Data::UniqueGiftAttributes{
				{ gift->model },
				{ gift->backdrop },
				{ gift->pattern },
			},
			Data::GiftAttributeIdType::Model,
			gift));
	});
	add(u"box_gift_craft_info"_q, [] {
		Ui::ShowGiftCraftInfoBox(
			Controller(),
			Unique(17),
			Data::SavedStarGiftId::User(MsgId(5)));
	});
	add(u"box_giveaway"_q, [] {
		Controller()->show(Box(
			CreateGiveawayBox,
			not_null<Window::SessionNavigation*>(Controller()),
			not_null<PeerData*>(News()),
			Fn<void()>([] {}),
			std::optional<Data::BoostPrepaidGiveaway>()));
	});
	add(u"box_boost"_q, [] {
		Controller()->show(Box(Ui::BoostBox, Ui::BoostBoxData{
			.name = u"City news"_q,
			.boost = { 3, 34, 30, 40, 0 },
			.features = Features(),
		}, Fn<void(Fn<void(Ui::BoostCounters)>)>([](auto) {})));
	});
	result.back().settle = crl::time(1500); // The bubble slides in.
	add(u"box_boost_ask"_q, [] {
		Controller()->show(Box(Ui::AskBoostBox, Ui::AskBoostBoxData{
			.link = u"https://t.me/boost/demo"_q,
			.boost = { 3, 34, 30, 40, 0 },
			.features = Features(),
			.reason = { Ui::AskBoostChannelColor{ 5 } },
		}, Fn<void()>([] {}), Fn<void()>([] {})));
	});
	result.back().settle = crl::time(1500); // The bubble slides in.
	add(u"box_stake"_q, [] {
		Controller()->show(Ui::MakeEmojiGameStakeBox({
			.session = &Session(),
			.currentStake = 1'000'000'000,
			.milliRewards = { 0, 0, 1300, 1600, 2000, 2500 },
			.jackpotMilliReward = 20000,
			.submit = [](int64) {},
		}));
	});
	add(u"box_ton_low"_q, [] {
		Controller()->show(Box(
			Ui::InsufficientTonBox,
			&Session(),
			CreditsAmount(5, 0, CreditsType::Ton)));
	});
	add(u"box_collectible"_q, [] {
		Controller()->show(Box(Ui::CollectibleInfoBox, Ui::CollectibleInfo{
			.entity = u"demo"_q,
			.copyText = u"@demo"_q,
			.ownerUserpic = Ui::MakeUserpicThumbnail(
				Person(kSceneDirectChat)),
			.ownerName = u"Olena Demo"_q,
			.cryptoAmount = 5'000'000'000,
			.amount = 1500,
			.cryptoCurrency = u"TON"_q,
			.currency = u"USD"_q,
			.date = base::unixtime::now(),
		}));
	});
	add(u"box_qr"_q, [] {
		Controller()->show(Box(
			Ui::FillPeerQrBox,
			static_cast<PeerData*>(Person(kSceneDirectChat).get()),
			std::make_optional(u"https://t.me/demo"_q),
			rpl::producer<QString>(),
			rpl::producer<QString>()));
	});
	add(u"box_short_info"_q, [] {
		Controller()->show(PrepareShortInfoBox(
			Person(kSceneDirectChat),
			not_null<Window::SessionNavigation*>(Controller())));
	});
	add(u"box_userpic_builder"_q, [] {
		UserpicBuilder::ShowLayer(Controller(), {}, [](auto &&) {});
	});
	add(u"box_keys"_q, [] {
		ShowKeysLegend(Core::App().activePrimaryWindow());
	});

	add(u"settings_before_login"_q, [] {
		const auto window = Core::App().activePrimaryWindow();
		window->widget()->showSpecialLayer(
			Box<Settings::LayerWidget>(window),
			anim::type::normal);
	});

	// Usual dialogs of different contents.
	add(u"box_stickers"_q, [] {
		Controller()->show(Box<StickersBox>(
			Controller()->uiShow(),
			StickersBox::Section::Installed));
	});
	add(u"box_topics"_q, [] {
		Controller()->show(Box(
			Ui::ToggleTopicsBox,
			true,
			true,
			Fn<void(bool, bool)>([](bool, bool) {})));
	});
	add(u"box_colors"_q, [] {
		Controller()->show(Box(
			EditPeerColorBox,
			not_null(Controller()),
			not_null<PeerData*>(Session().user()),
			std::shared_ptr<Ui::ChatStyle>(),
			std::shared_ptr<Ui::ChatTheme>(),
			PeerColorTab::Profile));
	});
	add(u"box_birthday"_q, [] {
		Controller()->show(Box(
			Ui::EditBirthdayBox,
			Data::Birthday(12, 5, 1994),
			Fn<void(Data::Birthday)>([](Data::Birthday) {}),
			Ui::EditBirthdayType::Edit));
	});
	add(u"box_calendar"_q, [] {
		Controller()->show(Box<Ui::CalendarBox>(Ui::CalendarBoxArgs{
			.month = QDate::currentDate(),
			.highlighted = QDate::currentDate(),
			.callback = Ui::JumpCallback([](QDate, Fn<void()>) {}),
		}));
	});
	add(u"box_schedule"_q, [] {
		Controller()->show(Box([](not_null<Ui::GenericBox*> box) {
			Ui::ChooseDateTimeBox(box, {
				.title = rpl::single(u"Schedule message"_q),
				.submit = rpl::single(u"Schedule"_q),
				.done = [](TimeId) {},
				.time = base::unixtime::now() + 7200,
			});
		}));
	});
	add(u"box_invite_link"_q, [] {
		Controller()->show(Box(
			Ui::CreateInviteLinkBox,
			Fn<Ui::InviteLinkSubscriptionToggle()>(),
			true,
			false,
			false,
			QString(),
			QString(),
			Fn<void(Ui::InviteLinkFields)>([](Ui::InviteLinkFields) {})));
	});
	add(u"box_new_group"_q, [] {
		Controller()->show(Box<GroupInfoBox>(
			not_null<Window::SessionNavigation*>(Controller()),
			GroupInfoBox::Type::Channel));
	});
	add(u"box_new_contact"_q, [] {
		Controller()->show(Box<AddContactBox>(&Session()));
	});
	add(u"box_proxies"_q, [] {
		Controller()->show(ProxiesBoxController::CreateOwningBox(
			&Session().account()));
	});
	// The wallet lives in a window of its own.
	result.push_back({
		.name = u"wallet"_q,
		.size = tall,
		.open = [] { Wallet::ShowWallet(&Session()); },
		.cleanup = [] { Wallet::CloseWallet(&Session()); },
		.target = []() -> QWidget* {
			return Wallet::ShowWallet(&Session());
		},
	});

	// Moved to the very end of the run, see Scenes().
	add(u"box_gift_craft"_q, [] {
		Ui::ShowTestGiftCraftBox(Controller(), {
			{ Unique(17), Data::SavedStarGiftId::User(MsgId(5)) },
			{ Unique(18), Data::SavedStarGiftId::User(MsgId(6)) },
		});
	});
	return result;
}

} // namespace MZGram::Test

#endif // _DEBUG || TDESKTOP_RELEASE_TEST_HARNESS
