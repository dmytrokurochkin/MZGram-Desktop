/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/weak_ptr.h"
#include "mzgram/mzgram_player_queue_rules.h"
#include "mzgram/mzgram_player_stats_rules.h"

#include <QtCore/QString>
#include <QtGui/QImage>

#include <vector>

namespace MZGram::Player {

// On-device-only listening statistics manager and PNG Recap card exporter.
// Never sends any data anywhere; respects MZGram::PlayerStats() switch.
class ListeningStats final : public base::has_weak_ptr {
public:
	[[nodiscard]] static ListeningStats &Instance();
	static void Shutdown();

	ListeningStats();
	~ListeningStats();

	void ensureLoaded();
	void recordPlay(const QueueTrack &track, int playedSeconds);
	[[nodiscard]] RecapReport buildRecap(ListeningPeriod period);
	void reset();

	// Renders a high-resolution (1080x1350) Recap PNG card locally.
	[[nodiscard]] static QImage RenderRecapImage(
		const RecapReport &report,
		const QString &titleText,
		const QString &periodLabel,
		const QString &timeLabel,
		const QString &playsLabel,
		const QString &topArtistsLabel,
		const QString &topTracksLabel,
		bool darkTheme);

	// Demo data for automated UI scenes (never writes to disk).
	void setDemoEvents(std::vector<PlayEvent> events);
	void clearDemoEvents();

	[[nodiscard]] rpl::producer<> changes() const {
		return _changes.events();
	}

private:
	[[nodiscard]] QString eventsFilePath() const;
	void loadFromDisk();
	void appendToDisk(const PlayEvent &ev);
	void rewriteTrimmed();

	bool _loaded = false;
	bool _demoMode = false;
	std::vector<PlayEvent> _events;
	rpl::event_stream<> _changes;

};

} // namespace MZGram::Player
