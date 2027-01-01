/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_track_info.h"

#include "base/options.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_file_origin.h"
#include "data/data_session.h"
#include "data/data_types.h"
#include "ffmpeg/ffmpeg_utility.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "media/streaming/media_streaming_loader.h"
#include "mtproto/facade.h"
#include "mtproto/mtproto_config.h"
#include "mzgram/mzgram_options.h"
#include "mzgram/mzgram_player_engine.h"
#include "mzgram/mzgram_player_upscale.h"
#include "mzgram/mzgram_player_widgets.h"
#include "storage/cache/storage_cache_database.h"
#include "ui/image/image.h"
#include "ui/image/image_prepare.h"

#include <QtCore/QBuffer>
#include <QtCore/QFile>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <deque>

namespace MZGram::Player {
namespace {

using ::Media::Streaming::LoadedPart;
using ::Media::Streaming::Loader;

constexpr auto kMaxTagsSize = int64(12 * 1024 * 1024);
constexpr auto kMaxAnswerSize = qint64(12 * 1024 * 1024);
constexpr auto kAnswerTimeout = 12000;
constexpr auto kAlbumCoverPart = 128 * 1024;
constexpr auto kLargeCover = 400; // Good enough not to look for another.
constexpr auto kMaxCover = 1000;
constexpr auto kSmallCover = 144;
constexpr auto kKeepTracks = 16;
constexpr auto kKeepSmallCovers = 300;
constexpr auto kKeepLyrics = 300;

// What is loaded in advance is limited: large tags wait until the track is
// played, and the search of covers answers about twenty times a minute.
constexpr auto kMaxTagsInAdvance = int64(2 * 1024 * 1024);
constexpr auto kPreloadAtOnce = 2;
constexpr auto kCoversMinute = 60 * crl::time(1000);
constexpr auto kCoversInMinute = 14;
constexpr auto kCoversLater = 20 * crl::time(1000);

// What is already found, so opening the player again is instant and asks
// nobody twice.
struct Known {
	DocumentId id = 0;
	QImage cover;
	int coverSide = 0;
	std::shared_ptr<const Lyrics> lyrics; // Of the file.
	bool coverFound = false;
	bool albumCoverAsked = false;
};

[[nodiscard]] std::vector<Known> &KnownTracks() {
	static auto result = std::vector<Known>();
	return result;
}

[[nodiscard]] Known *FindKnown(DocumentId id) {
	auto &list = KnownTracks();
	const auto i = ranges::find(list, id, &Known::id);
	return (i != end(list)) ? &*i : nullptr;
}

struct SmallCovers {
	base::flat_map<DocumentId, QImage> list;
	std::deque<DocumentId> order;
	rpl::event_stream<DocumentId> changes;
};

[[nodiscard]] SmallCovers &KnownSmallCovers() {
	static auto result = SmallCovers();
	return result;
}

void RememberSmallCover(DocumentId id, const QImage &cover) {
	auto &known = KnownSmallCovers();
	if (!known.list.contains(id)) {
		if (int(known.order.size()) >= kKeepSmallCovers) {
			known.list.remove(known.order.front());
			known.order.pop_front();
		}
		known.order.push_back(id);
	}
	known.list[id] = cover.scaled(
		kSmallCover,
		kSmallCover,
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation);
	known.changes.fire_copy(id);
}

[[nodiscard]] base::flat_map<
		not_null<DocumentData*>,
		std::weak_ptr<TrackInfo>> &AllInfos() {
	static auto result = base::flat_map<
		not_null<DocumentData*>,
		std::weak_ptr<TrackInfo>>();
	return result;
}

// One for all the tracks, so the connections are used again.
[[nodiscard]] std::shared_ptr<QNetworkAccessManager> SharedNetwork() {
	static auto weak = std::weak_ptr<QNetworkAccessManager>();
	auto result = weak.lock();
	if (!result) {
		result = std::make_shared<QNetworkAccessManager>();
		weak = result;
	}
	return result;
}

struct CoverLimit {
	std::deque<crl::time> asked;
	crl::time refusedTill = 0;
};

[[nodiscard]] CoverLimit &CoversAsked() {
	static auto result = CoverLimit();
	return result;
}

[[nodiscard]] bool MayAskCover(bool urgent) {
	auto &limit = CoversAsked();
	const auto now = crl::now();
	while (!limit.asked.empty()
		&& limit.asked.front() + kCoversMinute <= now) {
		limit.asked.pop_front();
	}
	if (!urgent
		&& (now < limit.refusedTill
			|| int(limit.asked.size()) >= kCoversInMinute)) {
		return false;
	}
	limit.asked.push_back(now);
	return true;
}

// Found online is kept in the cache of the account with its photos.
[[nodiscard]] Storage::Cache::Key CoverKey(const TrackQuery &query) {
	return Data::UrlCacheKey(u"mzgram-player-cover:"_q + query.key());
}

[[nodiscard]] Storage::Cache::Key LyricsKey(const TrackQuery &query) {
	return Data::UrlCacheKey(u"mzgram-player-lyrics:"_q + query.key());
}

void PutToCache(
		not_null<Main::Session*> session,
		const Storage::Cache::Key &key,
		QByteArray bytes) {
	session->data().cache().put(
		key,
		Storage::Cache::details::TaggedValue(
			std::move(bytes),
			Data::kImageCacheTag));
}

// By the query; null when the services have none.
[[nodiscard]] auto &KnownLyrics() {
	static auto result = base::flat_map<
		QString,
		std::shared_ptr<const Lyrics>>();
	return result;
}

[[nodiscard]] QImage SquareCover(QImage image) {
	const auto side = std::min(image.width(), image.height());
	if (side <= 0) {
		return QImage();
	}
	auto result = (image.width() == image.height())
		? std::move(image)
		: image.copy(
			(image.width() - side) / 2,
			(image.height() - side) / 2,
			side,
			side);
	if (side > kMaxCover) {
		result = result.scaled(
			kMaxCover,
			kMaxCover,
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation);
	}
	result.setDevicePixelRatio(1.);
	return std::move(result).convertToFormat(
		QImage::Format_ARGB32_Premultiplied);
}

[[nodiscard]] QImage ReadCoverImage(const QByteArray &bytes) {
	return bytes.isEmpty()
		? QImage()
		: SquareCover(Images::Read({ .content = bytes }).image);
}

[[nodiscard]] QImage LargerCover(const QImage &cover) {
	const auto side = cover.width();
	const auto target = UpscaledSide(side);
	if (side <= 0 || cover.height() != side || target <= side) {
		return cover;
	}
	const auto source = cover.convertToFormat(QImage::Format_ARGB32);
	auto pixels = std::vector<std::uint32_t>();
	pixels.reserve(size_t(side) * side);
	for (auto y = 0; y != side; ++y) {
		const auto line = reinterpret_cast<const QRgb*>(
			source.constScanLine(y));
		pixels.insert(end(pixels), line, line + side);
	}
	const auto large = UpscaleCover(pixels, side, target);
	if (large.empty()) {
		return cover;
	}
	auto result = QImage(
		target,
		target,
		QImage::Format_ARGB32_Premultiplied);
	for (auto y = 0; y != target; ++y) {
		const auto from = large.data() + size_t(y) * target;
		std::copy(
			from,
			from + target,
			reinterpret_cast<QRgb*>(result.scanLine(y)));
	}
	return result;
}

int DeviceRead(void *opaque, uint8_t *buffer, int size) {
	const auto read = static_cast<QIODevice*>(opaque)->read(
		reinterpret_cast<char*>(buffer),
		size);
	return (read > 0) ? int(read) : AVERROR_EOF;
}

int64_t DeviceSeek(void *opaque, int64_t offset, int whence) {
	const auto device = static_cast<QIODevice*>(opaque);
	const auto position = [&]() -> int64_t {
		switch (whence & ~AVSEEK_FORCE) {
		case SEEK_SET: return offset;
		case SEEK_CUR: return device->pos() + offset;
		case SEEK_END: return device->size() + offset;
		}
		return -1;
	}();
	if (whence & AVSEEK_SIZE) {
		return device->size();
	}
	return (position >= 0
		&& position <= device->size()
		&& device->seek(position)) ? position : -1;
}

void ReadLyricsTag(const AVDictionary *tags, QString &result) {
	const auto synced = [](const QString &text) {
		const auto parsed = ParseLyrics(text);
		return parsed && parsed->synced;
	};
	auto entry = (const AVDictionaryEntry*)nullptr;
	while ((entry = av_dict_get(tags, "", entry, AV_DICT_IGNORE_SUFFIX))) {
		const auto key = QString::fromUtf8(entry->key).toLower();
		if (!key.startsWith(u"lyrics"_q)
			&& !key.startsWith(u"unsyncedlyrics"_q)
			&& !key.startsWith(u"syncedlyrics"_q)) {
			continue;
		}
		const auto text = QString::fromUtf8(entry->value);
		if (!text.trimmed().isEmpty()
			&& (result.isEmpty() || (!synced(result) && synced(text)))) {
			result = text;
		}
	}
}

[[nodiscard]] TrackTags ReadTags(not_null<QIODevice*> device) {
	auto result = TrackTags();
	if (!device->open(QIODevice::ReadOnly)) {
		return result;
	}
	const auto format = FFmpeg::MakeFormatPointer(
		device.get(),
		DeviceRead,
		nullptr,
		DeviceSeek);
	if (!format) {
		return result;
	}
	ReadLyricsTag(format->metadata, result.lyrics);
	for (auto i = 0; i != int(format->nb_streams); ++i) {
		const auto stream = format->streams[i];
		ReadLyricsTag(stream->metadata, result.lyrics);
		const auto &picture = stream->attached_pic;
		if ((stream->disposition & AV_DISPOSITION_ATTACHED_PIC)
			&& picture.data
			&& picture.size > 0
			&& result.cover.isNull()) {
			result.cover = ReadCoverImage(QByteArray(
				reinterpret_cast<const char*>(picture.data),
				picture.size));
		}
	}
	return result;
}

} // namespace

[[nodiscard]] base::flat_map<
		QString,
		std::weak_ptr<TrackInfo>> &AllExternalInfos() {
	static auto result = base::flat_map<
		QString,
		std::weak_ptr<TrackInfo>>();
	return result;
}

std::shared_ptr<TrackInfo> TrackInfo::For(const AudioMsgId &track) {
	const auto document = track.audio();
	if (!document) {
		const auto external = Engine::Instance().trackForAudioId(track);
		const auto key = external ? external->id : QString::number(track.externalPlayId());
		auto &extAll = AllExternalInfos();
		for (auto i = begin(extAll); i != end(extAll);) {
			if (i->second.expired()) {
				i = extAll.erase(i);
			} else {
				++i;
			}
		}
		if (const auto i = extAll.find(key); i != end(extAll)) {
			if (auto result = i->second.lock()) {
				return result;
			}
			extAll.erase(i);
		}
		auto result = std::make_shared<TrackInfo>(track);
		result->_externalTrack = external;
		extAll.emplace(key, result);
		result->startExternal();
		return result;
	}

	auto &all = AllInfos();
	for (auto i = begin(all); i != end(all);) {
		if (i->second.expired()) {
			i = all.erase(i);
		} else {
			++i;
		}
	}
	const auto i = all.find(document);
	if (i != end(all)) {
		// It is empty after its session has ended.
		auto result = i->second.lock();
		if (result && result->_track.audio() == document) {
			return result;
		}
		all.erase(i);
	}
	auto result = std::make_shared<TrackInfo>(track);
	all.emplace(document, result);
	result->start();
	return result;
}

TrackInfo::TrackInfo(const AudioMsgId &track)
: _track(track)
, _network(SharedNetwork()) {
}

TrackInfo::~TrackInfo() = default;

void TrackInfo::clear() {
	invalidate_weak_ptrs(&_guard);
	_trackLifetime.destroy();
	_track = AudioMsgId();
	_loader = nullptr;
	_api = nullptr;
	_media = nullptr;
	_head = QByteArray();
	_albumCover = QByteArray();
	_albumCoverSlot = nullptr;
	_coverPreparing = _coverSearching = _coverDelayed = false;
	_search = std::nullopt;
	_progress.fire({});
}

void TrackInfo::startExternal() {
	_tags = Tags::Ready;
	base::options::lookup<bool>(
		kOptionPlayerOnline
	).changes() | rpl::on_next([=] {
		_search = std::nullopt;
		findLyrics();
		findCover();
	}, _trackLifetime);

	const auto syncFromEngine = [=] {
		if (const auto t = Engine::Instance().trackForAudioId(_track)) {
			_externalTrack = t;
		}
		const auto cover = Engine::Instance().currentExternalCover();
		if (!cover.isNull() && cover.width() >= _coverSide) {
			_coverFound = true;
			setCover(cover);
		}
		const auto rawLyrics = Engine::Instance().currentExternalLyrics();
		if (!rawLyrics.isEmpty() && !_fileLyrics) {
			if (auto parsed = ParseLyrics(rawLyrics)) {
				_fileLyrics = std::make_shared<Lyrics>(std::move(*parsed));
			}
		}
		findLyrics();
		if (!_coverFound) {
			findCover();
		}
	};
	Engine::Instance().metadataChanges(
	) | rpl::on_next([=] {
		syncFromEngine();
	}, _trackLifetime);
	syncFromEngine();
}

void TrackInfo::start() {
	const auto document = _track.audio();
	const auto session = &document->session();
	session->account().sessionChanges(
	) | rpl::on_next([=] {
		clear(); // The file goes away with its session.
	}, _trackLifetime);
	base::options::lookup<bool>(
		kOptionPlayerOnline
	).changes() | rpl::on_next([=] {
		if (_tags != Tags::Loading) {
			_search = std::nullopt;
			findLyrics();
			findCover();
		}
	}, _trackLifetime);

	if (const auto known = FindKnown(document->id)) {
		_coverFound = known->coverFound;
		_albumCoverAsked = known->albumCoverAsked;
		_fileLyrics = known->lyrics;
		_tags = Tags::Ready;
		if (known->cover.width() > known->coverSide) {
			_cover = known->cover;
			_coverSide = known->coverSide;
		} else {
			setCover(known->cover); // It was left before it became larger.
		}
	}
	if (!_coverSide && document->isSongWithCover()) {
		_media = document->createMediaView();
		_media->thumbnailWanted(_track.contextId());
		session->downloaderTaskFinished(
		) | rpl::on_next([=] {
			checkThumbnail();
		}, _trackLifetime);
		checkThumbnail();
	}
	if (_tags == Tags::Ready) {
		findLyrics();
		findCover();
	} else {
		loadTags();
	}
}

void TrackInfo::setUrgent() {
	if (_urgent || !_track) {
		return;
	}
	_urgent = true;
	if (_tags == Tags::Paused) {
		_tags = Tags::Loading;
		loadHead(_track.contextId());
	} else if (base::take(_coverDelayed)) {
		findCover();
	}
}

DocumentId TrackInfo::id() const {
	const auto document = _track.audio();
	return document ? document->id : DocumentId(0);
}

bool TrackInfo::busy() const {
	return _track
		&& (_tags == Tags::Loading
			|| _coverPreparing
			|| _coverSearching
			|| _search.has_value());
}

void TrackInfo::checkThumbnail() {
	if (!_media || _coverSide > 0) {
		return;
	} else if (const auto image = _media->thumbnail()) {
		setCover(SquareCover(image->original()));
	}
}

void TrackInfo::setCover(QImage cover) {
	const auto side = cover.width();
	if (cover.isNull() || side < _coverSide) {
		return;
	}
	_coverSide = side;
	_original = cover;
	if (const auto doc = _track.audio()) {
		if (const auto known = FindKnown(doc->id)) {
			known->cover = cover;
			known->coverSide = side;
		}
	}
	const auto id = ++_coverId;
	if (side >= kLargeCover) {
		publishCover(std::move(cover));
		return;
	}
	_coverPreparing = true;
	const auto guard = base::make_weak(&_guard);
	crl::async([=] {
		auto larger = LargerCover(cover);
		crl::on_main(guard, [=, larger = std::move(larger)] {
			if (_coverId == id) {
				publishCover(larger);
			}
		});
	});
}

void TrackInfo::publishCover(QImage cover) {
	const auto document = _track.audio();
	_coverPreparing = false;
	_cover = std::move(cover);
	_original = QImage();
	if (document) {
		if (const auto known = FindKnown(document->id)) {
			known->cover = _cover;
			known->coverSide = _coverSide;
		}
		if (!document->isSongWithCover()) {
			RememberSmallCover(document->id, _cover);
		}
	}
	_coverChanges.fire({});
	_progress.fire({});
}

void TrackInfo::loadTags() {
	const auto document = _track.audio();
	const auto path = document->filepath(true);
	if (!path.isEmpty()) {
		readTags(path, QByteArray());
		return;
	} else if (const auto media = document->activeMediaView()) {
		if (const auto bytes = media->bytes(); !bytes.isEmpty()) {
			readTags(QString(), bytes);
			return;
		}
	}
	loadHead(_track.contextId());
}

void TrackInfo::loadHead(Data::FileOrigin origin) {
	_loader = _track.audio()->createStreamingLoader(origin, true);
	if (!_loader) {
		tagsReady({});
		return;
	}
	_loader->parts(
	) | rpl::on_next([=](const LoadedPart &part) {
		headPartLoaded(part);
	}, _trackLifetime);
	_loader->load(_head.size());
}

void TrackInfo::headPartLoaded(const LoadedPart &part) {
	if (!_loader || (part.offset >= 0 && part.offset != _head.size())) {
		return;
	}
	const auto size = _loader->size();
	const auto failed = !part.valid(size);
	if (!failed) {
		_head.append(part.bytes);
		const auto wanted = std::min({
			int64(TagsSize(_head, size)),
			size,
			kMaxTagsSize,
		});
		if (!_urgent && wanted > kMaxTagsInAdvance) {
			// Not from the loader's own event.
			crl::on_main(&_guard, [=] {
				_loader = nullptr;
				_tags = Tags::Paused;
				if (_urgent) { // Meanwhile.
					_urgent = false;
					setUrgent();
					return;
				}
				findLyrics();
				findCover();
			});
			return;
		} else if (_head.size() < wanted) {
			_loader->load(_head.size());
			return;
		}
	}
	// Not from the loader's own event.
	crl::on_main(&_guard, [=, bytes = base::take(_head)] {
		_loader = nullptr;
		readTags(QString(), bytes);
	});
}

void TrackInfo::readTags(QString path, QByteArray bytes) {
	const auto guard = base::make_weak(&_guard);
	crl::async([=] {
		auto tags = TrackTags();
		if (!path.isEmpty()) {
			auto file = QFile(path);
			tags = ReadTags(&file);
		} else if (!bytes.isEmpty()) {
			auto buffer = QBuffer();
			buffer.setData(bytes);
			tags = ReadTags(&buffer);
		}
		crl::on_main(guard, [=, tags = std::move(tags)] {
			tagsReady(tags);
		});
	});
}

namespace {

// A long list asks for all of its covers at once, the server answers a few.
class SlotQueue final {
public:
	void ask(Fn<void(std::shared_ptr<void>)> start) {
		_waiting.push_back(std::move(start));
		next();
	}

private:
	static constexpr auto kAtOnce = 4;

	void next() {
		while (_active < kAtOnce && !_waiting.empty()) {
			const auto start = std::move(_waiting.front());
			_waiting.pop_front();
			++_active;
			start(std::shared_ptr<void>(nullptr, [=](void*) {
				--_active;
				crl::on_main([=] { next(); });
			}));
		}
	}

	std::deque<Fn<void(std::shared_ptr<void>)>> _waiting;
	int _active = 0;

};

[[nodiscard]] SlotQueue &AlbumCoverQueue() {
	static auto result = SlotQueue();
	return result;
}

} // namespace

void TrackInfo::tagsReady(TrackTags tags) {
	_tags = Tags::Ready;
	if (auto lyrics = ParseLyrics(tags.lyrics)) {
		_fileLyrics = std::make_shared<Lyrics>(std::move(*lyrics));
	}
	setCover(std::move(tags.cover));

	auto &list = KnownTracks();
	if (int(list.size()) >= kKeepTracks) {
		list.erase(begin(list));
	}
	list.push_back({
		.id = _track.audio()->id,
		.cover = _coverPreparing ? _original : _cover,
		.coverSide = _coverSide,
		.lyrics = _fileLyrics,
		.coverFound = _coverFound,
		.albumCoverAsked = _albumCoverAsked,
	});
	findLyrics();
	findCover();
}

void TrackInfo::findCover() {
	if (_coverFound || _coverSearching) {
		return;
	}
	const auto document = _track.audio();
	if (!document) {
		_coverSearching = true;
		_coverDelayed = false;
		if (_coverSide >= kLargeCover) {
			finishCover();
		} else {
			findCoverOnline();
		}
		return;
	}
	const auto song = document->song();
	_coverSearching = true;
	_coverDelayed = false;
	if (_coverSide >= kLargeCover) {
		finishCover();
	} else if (!_albumCoverAsked
		&& song
		&& !song->title.isEmpty()
		&& !song->performer.isEmpty()
		&& document->hasRemoteLocation()
		// Telegram has no covers for recordings of voice chats.
		&& !document->hasMimeType(u"audio/ogg"_q)) {
		_albumCover = QByteArray();
		_api = std::make_unique<MTP::Sender>(&document->session().mtp());
		const auto weak = base::make_weak(&_guard);
		AlbumCoverQueue().ask([=](std::shared_ptr<void> slot) {
			if (weak) {
				_albumCoverSlot = std::move(slot);
				loadAlbumCover(0);
			}
		});
	} else {
		findCoverOnline();
	}
}

void TrackInfo::loadAlbumCover(int offset) {
	using Flag = MTPDinputWebFileAudioAlbumThumbLocation::Flag;
	const auto document = _track.audio();
	const auto session = &document->session();
	_api->request(MTPupload_GetWebFile(
		MTP_inputWebFileAudioAlbumThumbLocation(
			MTP_flags(Flag::f_document),
			document->mtpInput(),
			MTPstring(),
			MTPstring()),
		MTP_int(offset),
		MTP_int(kAlbumCoverPart)
	)).done([=](const MTPupload_WebFile &result) {
		result.match([&](const MTPDupload_webFile &data) {
			const auto part = data.vbytes().v;
			_albumCover.append(part);
			if (part.size() == kAlbumCoverPart
				&& _albumCover.size() < kMaxAnswerSize) {
				loadAlbumCover(int(_albumCover.size()));
				return;
			}
			readCover(base::take(_albumCover), [=](QImage cover) {
				setCover(std::move(cover));
				albumCoverAnswered();
				findCoverOnline();
			});
		});
	}).fail([=] {
		albumCoverAnswered();
		findCoverOnline();
	}).toDC(MTP::downloadDcId(
		session->serverConfig().webFileDcId,
		0
	)).send();
}

void TrackInfo::albumCoverAnswered() {
	_albumCoverSlot = nullptr;
	_albumCoverAsked = true;
	if (const auto known = FindKnown(_track.audio()->id)) {
		known->albumCoverAsked = true;
	}
}

void TrackInfo::findCoverOnline() {
	if (_coverSide >= kLargeCover) {
		finishCover();
		return;
	}
	const auto query = this->query();
	if (!PlayerOnline() || !query.valid()) {
		stopCover(); // The search may be turned on later.
		return;
	}
	if (!_track.audio()) {
		askCover();
		return;
	}
	const auto guard = base::make_weak(&_guard);
	_track.audio()->owner().cache().get(CoverKey(query), [=](
			QByteArray &&value) {
		crl::on_main(guard, [=, bytes = std::move(value)] {
			if (bytes.isEmpty()) {
				askCover();
				return;
			}
			readCover(bytes, [=](QImage cover) {
				setCover(std::move(cover));
				finishCover();
			});
		});
	});
}

void TrackInfo::askCover() {
	const auto query = this->query();
	if (!PlayerOnline()) {
		stopCover(); // Turned off meanwhile.
		return;
	} else if (!MayAskCover(_urgent)) {
		_coverDelayed = true;
		stopCover();
		return;
	}
	fetch(CoverSearchUrl(query), [=](const Answer &answer) {
		const auto image = CoverFromAnswer(answer.bytes, query);
		if (answer.failed) {
			if (answer.status == 403 || answer.status == 429) {
				CoversAsked().refusedTill = crl::now() + kCoversMinute;
				_coverDelayed = true;
			}
			stopCover();
			return;
		} else if (image.isEmpty()) {
			finishCover();
			return;
		} else if (!PlayerOnline()) {
			stopCover();
			return;
		}
		fetch(image, [=](const Answer &picture) {
			if (picture.failed) {
				stopCover();
				return;
			}
			const auto bytes = picture.bytes;
			readCover(bytes, [=](QImage cover) {
				if (!cover.isNull()) {
					if (const auto doc = _track.audio()) {
						PutToCache(&doc->session(), CoverKey(query), bytes);
					}
				}
				setCover(std::move(cover));
				finishCover();
			});
		});
	});
}

void TrackInfo::readCover(QByteArray bytes, Fn<void(QImage)> done) {
	const auto guard = base::make_weak(&_guard);
	crl::async([=] {
		auto image = ReadCoverImage(bytes);
		crl::on_main(guard, [=, image = std::move(image)] {
			done(image);
		});
	});
}

void TrackInfo::finishCover() {
	_coverFound = true;
	if (const auto doc = _track.audio()) {
		if (const auto known = FindKnown(doc->id)) {
			known->coverFound = true;
		}
	}
	stopCover();
}

void TrackInfo::stopCover() {
	_coverSearching = false;
	_progress.fire({});
}

TrackQuery TrackInfo::query() const {
	if (const auto document = _track.audio()) {
		return MakeTrackQuery(
			TrackTitle(_track),
			TrackArtist(_track),
			int(document->duration() / 1000));
	}
	if (_externalTrack) {
		return MakeTrackQuery(
			_externalTrack->displayTitle(),
			_externalTrack->displayArtist(),
			int(_externalTrack->durationMs / 1000));
	}
	return TrackQuery();
}

void TrackInfo::findLyrics() {
	if (_fileLyrics && _fileLyrics->synced) {
		setLyrics(LyricsState::Ready, _fileLyrics);
		return;
	}
	const auto query = this->query();
	if (!PlayerOnline() || !query.valid()) {
		setLyrics(_fileLyrics
			? LyricsState::Ready
			: PlayerOnline()
			? LyricsState::NotFound
			: LyricsState::Offer, _fileLyrics);
		return;
	}
	const auto &known = KnownLyrics();
	if (const auto i = known.find(query.key()); i != end(known)) {
		const auto &lyrics = i->second;
		if (!lyrics || (_fileLyrics && !lyrics->synced)) {
			setLyrics(_fileLyrics
				? LyricsState::Ready
				: LyricsState::NotFound, _fileLyrics);
		} else if (lyrics->instrumental) {
			setLyrics(LyricsState::Instrumental, nullptr);
		} else {
			setLyrics(LyricsState::Ready, lyrics);
		}
		return;
	}
	setLyrics(_fileLyrics
		? LyricsState::Ready
		: LyricsState::Loading, _fileLyrics);
	const auto id = ++_searchId;
	_search = Search{ .query = query, .id = id };
	if (!_track.audio()) {
		startSearch();
		return;
	}
	const auto guard = base::make_weak(&_guard);
	_track.audio()->owner().cache().get(LyricsKey(query), [=](
			QByteArray &&value) {
		crl::on_main(guard, [=, bytes = std::move(value)] {
			if (!_search || _search->id != id) {
				return;
			}
			// The first byte is the service that has answered.
			const auto source = bytes.isEmpty() ? -1 : int(bytes[0]);
			auto lyrics = (source >= 0 && source < kLyricsSources)
				? LyricsFromAnswer(
					LyricsSource(source),
					bytes.mid(1),
					query)
				: std::nullopt;
			if (!lyrics) {
				startSearch();
				return;
			}
			_search = std::nullopt;
			KnownLyrics()[query.key()] = std::make_shared<Lyrics>(
				std::move(*lyrics));
			findLyrics();
		});
	});
}

void TrackInfo::startSearch() {
	if (!PlayerOnline()) {
		_search = std::nullopt; // Turned off meanwhile.
		findLyrics();
		return;
	}
	for (auto i = 0; i != kLyricsSources; ++i) {
		askLyrics(LyricsSource(i));
	}
	checkSearch();
}

void TrackInfo::retryLyrics() {
	if (_track && _tags != Tags::Loading) {
		_search = std::nullopt;
		findLyrics();
	}
}

void TrackInfo::askLyrics(LyricsSource source) {
	const auto url = LyricsUrl(source, _search->query);
	if (!url.isEmpty()) {
		const auto id = _search->id;
		fetch(url, [=](const Answer &answer) {
			if (_search && _search->id == id) {
				lyricsAnswered(source, answer);
			}
		});
	} else if (source == LyricsSource::Lrclib) {
		searchLrclib();
	} else {
		_search->ready[int(source)] = true;
	}
}

void TrackInfo::searchLrclib() {
	const auto id = _search->id;
	fetch(LrclibSearchUrl(_search->query), [=](const Answer &answer) {
		if (_search && _search->id == id) {
			lyricsAnswered(LyricsSource::Lrclib, answer);
		}
	});
}

void TrackInfo::lyricsAnswered(LyricsSource source, const Answer &answer) {
	const auto index = int(source);
	if (!_search || _search->ready[index]) {
		return;
	}
	const auto lrclib = (source == LyricsSource::Lrclib);
	if (lrclib && answer.status == 404) {
		searchLrclib(); // It does not know this exact track.
		return;
	}
	_search->ready[index] = true;
	if (!answer.failed) {
		_search->bytes[index] = answer.bytes;
		_search->answers[index] = LyricsFromAnswer(
			source,
			answer.bytes,
			_search->query);
	} else if (lrclib) {
		_search->failed = true;
	}
	checkSearch();
}

void TrackInfo::checkSearch() {
	if (!_search) {
		return;
	}
	auto best = -1;
	auto bestRank = 0;
	for (auto i = 0; i != kLyricsSources; ++i) {
		const auto rank = LyricsRank(_search->answers[i]);
		if (rank > bestRank) {
			best = i;
			bestRank = rank;
		}
		if (bestRank == 3) {
			break; // The rest can't be better.
		} else if (!_search->ready[i]) {
			return;
		}
	}
	auto &known = KnownLyrics();
	if (int(known.size()) >= kKeepLyrics) {
		known.clear();
	}
	auto search = base::take(_search);
	if (best < 0 && search->failed) {
		setLyrics(_fileLyrics
			? LyricsState::Ready
			: LyricsState::Failed, _fileLyrics);
		return;
	}
	if (best >= 0) {
		if (const auto doc = _track.audio()) {
			PutToCache(
				&doc->session(),
				LyricsKey(search->query),
				QByteArray(1, char(best)) + search->bytes[best]);
		}
	}
	known[search->query.key()] = (best < 0)
		? nullptr
		: std::make_shared<Lyrics>(std::move(*search->answers[best]));
	findLyrics();
}

void TrackInfo::setLyrics(
		LyricsState state,
		std::shared_ptr<const Lyrics> lyrics) {
	if (_lyricsState != state || _lyrics != lyrics) {
		_lyricsState = state;
		_lyrics = std::move(lyrics);
		_lyricsChanges.fire({});
	}
	_progress.fire({});
}

void TrackInfo::fetch(const QUrl &url, Fn<void(const Answer&)> done) {
	auto request = QNetworkRequest(url);
	request.setRawHeader("User-Agent", "MZGram-Desktop");
	request.setTransferTimeout(kAnswerTimeout);
	const auto guard = base::make_weak(&_guard);
	const auto reply = _network->get(request);
	QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [=](
			qint64 received,
			qint64) {
		if (received > kMaxAnswerSize) {
			reply->abort();
		}
	});
	QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
		reply->deleteLater();
		if (!guard) {
			return;
		}
		const auto good = (reply->error() == QNetworkReply::NoError);
		done({
			.bytes = good ? reply->readAll() : QByteArray(),
			.status = reply->attribute(
				QNetworkRequest::HttpStatusCodeAttribute).toInt(),
			.failed = !good,
		});
	});
}

QImage SmallCover(DocumentId id) {
	const auto &list = KnownSmallCovers().list;
	const auto i = list.find(id);
	return (i != end(list)) ? i->second : QImage();
}

rpl::producer<DocumentId> SmallCoverChanges() {
	return KnownSmallCovers().changes.events();
}

Preloader::Preloader() : _laterTimer([=] { enqueue(); }) {
	base::options::lookup<bool>(
		kOptionPlayerOnline
	).changes() | rpl::on_next([=] {
		_done.clear();
		enqueue();
	}, _lifetime);
}

Preloader::~Preloader() = default;

void Preloader::clear() {
	_tracks.clear();
	_waiting.clear();
	_laterTimer.cancel();
}

void Preloader::setTracks(std::vector<AudioMsgId> tracks) {
	_sessionsLifetime.destroy();
	_tracks = std::move(tracks);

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
				clear();
			}, _sessionsLifetime);
		}
	}
	enqueue();
}

void Preloader::enqueue() {
	_waiting.clear();
	for (const auto &track : _tracks) {
		if (const auto doc = track.audio(); doc && !_done.contains(doc->id)) {
			_waiting.push_back(track);
		}
	}
	scheduleCheck();
}

void Preloader::scheduleCheck() {
	if (std::exchange(_checkScheduled, true)) {
		return;
	}
	// Never from an event of a track: it may be freed here.
	crl::on_main(this, [=] {
		_checkScheduled = false;
		check();
	});
}

void Preloader::check() {
	auto changed = false;
	const auto finished = [&](const std::shared_ptr<TrackInfo> &info) {
		if (info->busy()) {
			return false;
		} else if (info->coverDelayed()) {
			_done.remove(info->id());
			if (!_laterTimer.isActive()) {
				_laterTimer.callOnce(kCoversLater);
			}
		}
		return true;
	};
	for (auto i = begin(_active); i != end(_active);) {
		if (finished(*i)) {
			i = _active.erase(i);
			changed = true;
		} else {
			++i;
		}
	}
	while (!_waiting.empty() && int(_active.size()) < kPreloadAtOnce) {
		const auto track = _waiting.front();
		_waiting.erase(begin(_waiting));
		if (_done.size() >= kKeepSmallCovers / 2) {
			_done.clear();
		}
		_done.emplace(track.audio()->id);
		auto info = TrackInfo::For(track);
		if (!finished(info)) {
			_active.push_back(std::move(info));
			changed = true;
		}
	}
	if (!changed) {
		return;
	}
	_activeLifetime.destroy();
	for (const auto &info : _active) {
		info->progress(
		) | rpl::on_next([=] {
			scheduleCheck();
		}, _activeLifetime);
	}
}

} // namespace MZGram::Player
