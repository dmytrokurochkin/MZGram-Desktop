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
#include "ffmpeg/ffmpeg_utility.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "media/streaming/media_streaming_loader.h"
#include "mtproto/facade.h"
#include "mtproto/mtproto_config.h"
#include "mzgram/mzgram_options.h"
#include "mzgram/mzgram_player_widgets.h"
#include "ui/image/image.h"
#include "ui/image/image_prepare.h"

#include <QtCore/QBuffer>
#include <QtCore/QFile>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace MZGram::Player {
namespace {

using ::Media::Streaming::LoadedPart;
using ::Media::Streaming::Loader;

constexpr auto kMaxTagsSize = int64(12 * 1024 * 1024);
constexpr auto kMaxAnswerSize = qint64(12 * 1024 * 1024);
constexpr auto kAnswerTimeout = 12000;
constexpr auto kAlbumCoverPart = 128 * 1024;
constexpr auto kLargeCover = 400; // Good enough not to look for another.
constexpr auto kMaxCover = 1200;
constexpr auto kKeepTracks = 8;
constexpr auto kKeepLyrics = 64;

// What is already found, so opening the player again is instant and asks
// nobody twice.
struct Known {
	DocumentId id = 0;
	QImage cover;
	std::shared_ptr<const Lyrics> lyrics; // Of the file.
	bool coverFound = false;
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

TrackInfo::TrackInfo()
: _network(std::make_unique<QNetworkAccessManager>()) {
	base::options::lookup<bool>(
		kOptionPlayerOnline
	).changes() | rpl::on_next([=] {
		if (_track && _tagsReady) {
			_search = std::nullopt;
			findLyrics();
			findCover();
		}
	}, _lifetime);
}

TrackInfo::~TrackInfo() = default;

void TrackInfo::clear() {
	base::invalidate_weak_ptrs(&_guard);
	_trackLifetime.destroy();
	_track = AudioMsgId();
	_loader = nullptr;
	_api = nullptr;
	_media = nullptr;
	_head = QByteArray();
	_albumCover = QByteArray();
	_cover = QImage();
	_coverFound = false;
	_tagsReady = false;
	_fileLyrics = nullptr;
	_lyrics = nullptr;
	_lyricsState = LyricsState::Loading;
	_search = std::nullopt;
}

void TrackInfo::setTrack(const AudioMsgId &track) {
	const auto document = track.audio();
	if (document && document == _track.audio()) {
		_track = track;
		return;
	}
	clear();
	_track = track;
	if (document) {
		const auto session = &document->session();
		session->account().sessionChanges(
		) | rpl::on_next([=] {
			clear(); // The file goes away with its session.
		}, _trackLifetime);

		const auto known = FindKnown(document->id);
		if (known) {
			_cover = known->cover;
			_coverFound = known->coverFound;
			_fileLyrics = known->lyrics;
			_tagsReady = true;
		}
		if (_cover.isNull() && document->isSongWithCover()) {
			_media = document->createMediaView();
			_media->thumbnailWanted(track.contextId());
			session->downloaderTaskFinished(
			) | rpl::on_next([=] {
				checkThumbnail();
			}, _trackLifetime);
			checkThumbnail();
		}
	}
	_coverChanges.fire({});
	_lyricsChanges.fire({});
	if (document) {
		if (_tagsReady) {
			findLyrics();
			findCover();
		} else {
			loadTags();
		}
	}
}

void TrackInfo::checkThumbnail() {
	if (!_media || !_cover.isNull()) {
		return;
	} else if (const auto image = _media->thumbnail()) {
		setCover(SquareCover(image->original()));
	}
}

void TrackInfo::setCover(QImage cover) {
	if (cover.isNull() || cover.width() < _cover.width()) {
		return;
	}
	_cover = std::move(cover);
	_coverChanges.fire({});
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
	_loader->load(0);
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
		if (_head.size() < wanted) {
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

void TrackInfo::tagsReady(TrackTags tags) {
	_tagsReady = true;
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
		.cover = _cover,
		.lyrics = _fileLyrics,
	});
	findLyrics();
	findCover();
}

void TrackInfo::findCover() {
	const auto document = _track.audio();
	const auto song = document->song();
	if (_coverFound) {
		return;
	} else if (_cover.width() >= kLargeCover) {
		finishCover();
	} else if (song
		&& !song->title.isEmpty()
		&& !song->performer.isEmpty()
		&& document->hasRemoteLocation()
		// Telegram has no covers for recordings of voice chats.
		&& !document->hasMimeType(u"audio/ogg"_q)) {
		_albumCover = QByteArray();
		_api = std::make_unique<MTP::Sender>(&document->session().mtp());
		loadAlbumCover(0);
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
				findCoverOnline();
			});
		});
	}).fail([=] {
		findCoverOnline();
	}).toDC(MTP::downloadDcId(
		session->serverConfig().webFileDcId,
		0
	)).send();
}

void TrackInfo::findCoverOnline() {
	if (_cover.width() >= kLargeCover) {
		finishCover();
		return;
	}
	const auto query = this->query();
	const auto url = PlayerOnline() ? CoverSearchUrl(query) : QUrl();
	if (url.isEmpty()) {
		return; // The search may be turned on later.
	}
	fetch(url, [=](const Answer &answer) {
		const auto image = CoverFromAnswer(answer.bytes, query);
		if (image.isEmpty()) {
			if (!answer.failed) {
				finishCover();
			}
			return;
		} else if (!PlayerOnline()) {
			return; // Turned off meanwhile.
		}
		fetch(image, [=](const Answer &picture) {
			if (picture.failed) {
				return;
			}
			readCover(picture.bytes, [=](QImage cover) {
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
	if (const auto known = FindKnown(_track.audio()->id)) {
		known->cover = _cover;
		known->coverFound = true;
	}
}

TrackQuery TrackInfo::query() const {
	const auto document = _track.audio();
	return document
		? MakeTrackQuery(
			TrackTitle(_track),
			TrackArtist(_track),
			int(document->duration() / 1000))
		: TrackQuery();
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
	_search = Search{ .query = query };
	for (auto i = 0; i != kLyricsSources; ++i) {
		askLyrics(LyricsSource(i));
	}
	checkSearch();
}

void TrackInfo::retryLyrics() {
	if (_track && _tagsReady) {
		_search = std::nullopt;
		findLyrics();
	}
}

void TrackInfo::askLyrics(LyricsSource source) {
	const auto url = LyricsUrl(source, _search->query);
	if (!url.isEmpty()) {
		fetch(url, [=](const Answer &answer) {
			lyricsAnswered(source, answer);
		});
	} else if (source == LyricsSource::Lrclib) {
		searchLrclib();
	} else {
		_search->ready[int(source)] = true;
	}
}

void TrackInfo::searchLrclib() {
	fetch(LrclibSearchUrl(_search->query), [=](const Answer &answer) {
		lyricsAnswered(LyricsSource::Lrclib, answer);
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

} // namespace MZGram::Player
