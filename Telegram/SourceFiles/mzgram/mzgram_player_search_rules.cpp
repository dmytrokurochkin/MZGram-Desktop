/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_search_rules.h"

#include "base/basic_types.h"

#include <QtCore/QRegularExpression>

#include <cmath>

namespace MZGram::Player {
namespace {

constexpr auto kDedupDurationWindowMs = qint64(4000);

[[nodiscard]] bool ArtistsOverlap(const QString &a, const QString &b) {
	if (a.isEmpty() || b.isEmpty()) {
		return true;
	}
	return (a == b) || a.contains(b) || b.contains(a);
}

[[nodiscard]] bool SameTrackDuplicate(
		const SearchItem &a,
		const SearchItem &b) {
	if (a.kind != b.kind) {
		return false;
	}
	if (a.id == b.id) {
		return true;
	}
	if (a.kind != SearchKind::Tracks) {
		return (!a.browseId.isEmpty() && a.browseId == b.browseId)
			|| (NormalizeTrackTitleForDedup(a.title)
					== NormalizeTrackTitleForDedup(b.title)
				&& ArtistsOverlap(
					NormalizeArtistForDedup(a.artist),
					NormalizeArtistForDedup(b.artist)));
	}
	const auto titleA = NormalizeTrackTitleForDedup(a.title);
	const auto titleB = NormalizeTrackTitleForDedup(b.title);
	if (titleA.isEmpty() || titleA != titleB) {
		return false;
	}
	const auto artA = NormalizeArtistForDedup(a.artist);
	const auto artB = NormalizeArtistForDedup(b.artist);
	if (!ArtistsOverlap(artA, artB)) {
		return false;
	}
	if (a.durationMs > 0 && b.durationMs > 0) {
		return std::abs(a.durationMs - b.durationMs) <= kDedupDurationWindowMs;
	}
	return true;
}

} // namespace

QString NormalizeTrackTitleForDedup(const QString &title) {
	auto s = title.trimmed().toLower();
	// Strip noise suffixes in parentheses or brackets, keeping remix/cover/live/acoustic.
	static const auto kNoise = QRegularExpression(
		u"\\s*[\\(\\[]\\s*(?:official\\s+(?:music\\s+)?(?:audio|video|lyric\\s+video|visualizer)|lyric\\s+video|lyrics|audio|video|visualizer|hd|hq|4k|remastered)\\s*[\\)\\]]"_q,
		QRegularExpression::CaseInsensitiveOption);
	s.remove(kNoise);
	// Collapse punctuation & whitespace while keeping meaningful words.
	static const auto kSpaces = QRegularExpression(u"\\s+"_q);
	s.replace(kSpaces, u" "_q);
	return s.trimmed();
}

QString NormalizeArtistForDedup(const QString &artist) {
	auto s = artist.trimmed().toLower();
	static const auto kTopic = QRegularExpression(
		u"\\s*-\\s*topic$"_q,
		QRegularExpression::CaseInsensitiveOption);
	s.remove(kTopic);
	static const auto kSpaces = QRegularExpression(u"\\s+"_q);
	s.replace(kSpaces, u" "_q);
	return s.trimmed();
}

std::vector<SearchItem> DeduplicateSearchItems(
		const std::vector<SearchItem> &items) {
	std::vector<SearchItem> result;
	result.reserve(items.size());
	for (const auto &item : items) {
		if (!item.valid()) {
			continue;
		}
		auto duplicate = false;
		for (const auto &kept : result) {
			if (SameTrackDuplicate(kept, item)) {
				duplicate = true;
				break;
			}
		}
		if (!duplicate) {
			result.push_back(item);
		}
	}
	return result;
}

uint64_t SearchCoordinator::startSearch(
		const QString &query,
		SearchSource source,
		SearchKind kind) {
	++_generation;
	_query = query.trimmed();
	_source = source;
	_kind = kind;
	_local = Bucket();
	_telegram = Bucket();
	_youtube = Bucket();
	return _generation;
}

void SearchCoordinator::setFilter(SearchSource source, SearchKind kind) {
	_source = source;
	_kind = kind;
}

void SearchCoordinator::clear() {
	++_generation;
	_query.clear();
	_local = Bucket();
	_telegram = Bucket();
	_youtube = Bucket();
}

SearchCoordinator::Bucket &SearchCoordinator::bucketFor(TrackSource source) {
	switch (source) {
	case TrackSource::Local: return _local;
	case TrackSource::Telegram: return _telegram;
	case TrackSource::YouTube: return _youtube;
	}
	return _local;
}

const SearchCoordinator::Bucket &SearchCoordinator::bucketFor(
		TrackSource source) const {
	switch (source) {
	case TrackSource::Local: return _local;
	case TrackSource::Telegram: return _telegram;
	case TrackSource::YouTube: return _youtube;
	}
	return _local;
}

bool SearchCoordinator::acceptResults(
		uint64_t generation,
		TrackSource source,
		std::vector<SearchItem> items,
		bool append) {
	if (generation != _generation) {
		return false; // Stale response discarded.
	}
	auto &bucket = bucketFor(source);
	bucket.loading = false;
	bucket.error.clear();
	if (append) {
		bucket.items.insert(
			bucket.items.end(),
			std::make_move_iterator(items.begin()),
			std::make_move_iterator(items.end()));
	} else {
		bucket.items = std::move(items);
	}
	return true;
}

bool SearchCoordinator::markError(
		uint64_t generation,
		TrackSource source,
		const QString &error) {
	if (generation != _generation) {
		return false;
	}
	auto &bucket = bucketFor(source);
	bucket.loading = false;
	bucket.error = error;
	return true;
}

bool SearchCoordinator::markLoading(
		uint64_t generation,
		TrackSource source,
		bool loading) {
	if (generation != _generation) {
		return false;
	}
	bucketFor(source).loading = loading;
	return true;
}

bool SearchCoordinator::isLoading(TrackSource source) const {
	return bucketFor(source).loading;
}

bool SearchCoordinator::anyLoading() const {
	if (_source == SearchSource::All) {
		return _local.loading || _telegram.loading || _youtube.loading;
	} else if (_source == SearchSource::Local) {
		return _local.loading;
	} else if (_source == SearchSource::Telegram) {
		return _telegram.loading;
	}
	return _youtube.loading;
}

QString SearchCoordinator::errorFor(TrackSource source) const {
	return bucketFor(source).error;
}

std::vector<SearchItem> SearchCoordinator::mergedResults() const {
	std::vector<SearchItem> combined;
	const auto includeBucket = [&](const Bucket &b, SearchSource s) {
		if (_source != SearchSource::All && _source != s) {
			return;
		}
		for (const auto &item : b.items) {
			if (_kind == SearchKind::All || item.kind == _kind) {
				combined.push_back(item);
			}
		}
	};
	// Priority order for deduplication: Local > Telegram > YouTube.
	includeBucket(_local, SearchSource::Local);
	includeBucket(_telegram, SearchSource::Telegram);
	includeBucket(_youtube, SearchSource::YouTube);
	return DeduplicateSearchItems(combined);
}

} // namespace MZGram::Player
