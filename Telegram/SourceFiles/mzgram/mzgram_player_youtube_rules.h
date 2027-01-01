/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "mzgram/mzgram_player_search_rules.h"

#include <QtCore/QByteArray>
#include <QtCore/QString>

#include <vector>

namespace MZGram::Player {

// Pure YouTube Music InnerTube JSON parsing, thumbnail URL normalization,
// stream selection, playability classification, and 150 MB LRU disk cache
// eviction. Zero app/UI/network dependencies so mzgram_tests verifies
// saved YouTube responses offline.

struct YouTubeStream {
	QString url;
	QString mimeType;
	qint64 contentLength = 0;
	int bitrate = 0;
	qint64 durationMs = 0;
	QString userAgent;

	[[nodiscard]] bool valid() const {
		return !url.isEmpty() && contentLength > 0;
	}
	[[nodiscard]] bool isMp4() const {
		return mimeType.contains(QLatin1String("mp4"), Qt::CaseInsensitive);
	}
	[[nodiscard]] QString extension() const {
		return isMp4()
			? QString::fromLatin1(".m4a")
			: QString::fromLatin1(".webm");
	}
};

enum class YouTubeStreamError {
	None,
	InvalidResponse,
	NoPlayableAudio,
	Unplayable,
};

struct YouTubeStreamResult {
	bool ok = false;
	bool unavailable = false; // DRM, age-restricted, bot-check, unplayable.
	YouTubeStreamError error = YouTubeStreamError::None;
	QString playabilityStatus;
	QString reason;
	YouTubeStream stream;
};

struct YouTubeBrowsePage {
	bool ok = false;
	bool isArtist = false;
	QString browseId;
	QString title;
	QString subtitle;
	QString artistName;
	QString artistBrowseId;
	QString coverUrl;
	std::vector<SearchItem> tracks;
	std::vector<SearchItem> albums;
	std::vector<SearchItem> singles;
	std::vector<SearchItem> similarArtists;
};

[[nodiscard]] qint64 ParseYouTubeDurationMs(const QString &text);
[[nodiscard]] QString UpgradeYouTubeThumbnailUrl(
	const QString &url,
	bool square = true);
[[nodiscard]] QString ListYouTubeThumbnailUrl(const QString &url);

[[nodiscard]] std::vector<SearchItem> ParseYouTubeSearchResponse(
	const QByteArray &json);
[[nodiscard]] std::vector<SearchItem> ParseYouTubeHomeResponse(
	const QByteArray &json);
[[nodiscard]] YouTubeBrowsePage ParseYouTubeBrowseResponse(
	const QByteArray &json,
	const QString &browseId);
[[nodiscard]] std::vector<SearchItem> ParseYouTubeRadioResponse(
	const QByteArray &json);
[[nodiscard]] YouTubeStreamResult ParseYouTubePlayerResponse(
	const QByteArray &json,
	bool preferMp4,
	const QString &userAgent);

// When to ask for a small cover again after that many failures in a row.
// A cover that isn't there or can't be read is not asked for again: -1.
[[nodiscard]] qint64 ThumbRetryDelayMs(int failures, bool permanent);

// Disk cache LRU eviction (pure, testable).
struct CacheFileEntry {
	QString path;
	qint64 sizeBytes = 0;
	qint64 lastModifiedSec = 0;
};

inline constexpr auto kYouTubeCacheMaxBytes = qint64(150) * 1024 * 1024;
inline constexpr auto kYouTubeCacheTargetBytes = qint64(120) * 1024 * 1024;

[[nodiscard]] std::vector<QString> SelectCacheFilesToEvict(
	std::vector<CacheFileEntry> entries,
	qint64 maxBytes = kYouTubeCacheMaxBytes,
	qint64 targetBytes = kYouTubeCacheTargetBytes);

} // namespace MZGram::Player
