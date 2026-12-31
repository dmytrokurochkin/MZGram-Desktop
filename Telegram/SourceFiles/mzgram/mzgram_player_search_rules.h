/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "mzgram/mzgram_player_queue_rules.h"

#include <QtCore/QString>

#include <cstdint>
#include <vector>

namespace MZGram::Player {

// Unified search state machine across Local, Telegram, and YouTube sources:
// source/type filtering, stale-response rejection, per-source error
// isolation, and cross-source track deduplication (keeping remixes, covers,
// live and acoustic variants distinct). Zero app/UI dependencies.

enum class SearchSource {
	All = 0,
	Local = 1,
	Telegram = 2,
	YouTube = 3,
};

enum class SearchKind {
	All = 0,
	Tracks = 1,
	Albums = 2,
	Artists = 3,
};

struct SearchItem {
	SearchKind kind = SearchKind::Tracks;
	TrackSource source = TrackSource::Local;
	QString id;
	QString browseId;
	QString title;
	QString artist;
	QString album;
	QString coverUrl;
	QString sourceLabel;
	qint64 durationMs = 0;
	QueueTrack track;

	[[nodiscard]] bool valid() const {
		return !id.isEmpty() && !title.isEmpty();
	}
};

// Strips noise tags like "(Official Audio)", "(Official Video)", "[HD]"
// while preserving meaningful qualifiers (Remix, Live, Acoustic, Cover).
[[nodiscard]] QString NormalizeTrackTitleForDedup(const QString &title);
[[nodiscard]] QString NormalizeArtistForDedup(const QString &artist);

// Deduplicates identical songs (same normalized title, overlapping artist,
// duration within +-4s) while keeping remixes, covers, live and acoustic
// versions. Preserves input priority order (Local > Telegram > YouTube).
[[nodiscard]] std::vector<SearchItem> DeduplicateSearchItems(
	const std::vector<SearchItem> &items);

class SearchCoordinator final {
public:
	uint64_t startSearch(
		const QString &query,
		SearchSource source,
		SearchKind kind);
	void setFilter(SearchSource source, SearchKind kind);
	void clear();

	[[nodiscard]] uint64_t generation() const {
		return _generation;
	}
	[[nodiscard]] const QString &query() const {
		return _query;
	}
	[[nodiscard]] SearchSource sourceFilter() const {
		return _source;
	}
	[[nodiscard]] SearchKind kindFilter() const {
		return _kind;
	}
	[[nodiscard]] bool active() const {
		return !_query.isEmpty();
	}

	// Returns false if generation is stale (old response is ignored).
	bool acceptResults(
		uint64_t generation,
		TrackSource source,
		std::vector<SearchItem> items,
		bool append = false);
	bool markError(
		uint64_t generation,
		TrackSource source,
		const QString &error);
	bool markLoading(uint64_t generation, TrackSource source, bool loading);

	[[nodiscard]] bool isLoading(TrackSource source) const;
	[[nodiscard]] bool anyLoading() const;
	[[nodiscard]] QString errorFor(TrackSource source) const;
	[[nodiscard]] std::vector<SearchItem> mergedResults() const;

private:
	struct Bucket {
		std::vector<SearchItem> items;
		bool loading = false;
		QString error;
	};
	[[nodiscard]] Bucket &bucketFor(TrackSource source);
	[[nodiscard]] const Bucket &bucketFor(TrackSource source) const;

	uint64_t _generation = 0;
	QString _query;
	SearchSource _source = SearchSource::All;
	SearchKind _kind = SearchKind::All;

	Bucket _local;
	Bucket _telegram;
	Bucket _youtube;

};

} // namespace MZGram::Player
