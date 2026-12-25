/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_update.h"

#include "mzgram/mzgram_self_update.h"
#include "base/algorithm.h"
#include "base/call_delayed.h"
#include "base/options.h"
#include "base/timer.h"
#include "base/weak_ptr.h"
#include "core/file_utilities.h"
#include "settings.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#ifndef MZGRAM_VERSION_CODE
#define MZGRAM_VERSION_CODE 0
#endif // MZGRAM_VERSION_CODE

namespace MZGram {

const char kOptionCheckUpdates[] = "mzgram-check-updates";

base::options::toggle OptionCheckUpdates({
	.id = kOptionCheckUpdates,
	.name = "Check for MZGram updates",
	.description = "Look for a newer stable MZGram release on GitHub, "
		"show a bar about it and install it from GitHub on Update",
	.defaultValue = true,
});

bool CheckUpdates() {
	return OptionCheckUpdates.value();
}

namespace Update {
namespace {

constexpr auto kTimerPeriod = crl::time(60 * 60 * 1000);
constexpr auto kFirstCheckDelay = crl::time(15 * 1000);

class Checker final {
public:
	Checker() {
		_state = load();
		_timer.setCallback([=] { check(false); });
		OptionCheckUpdates.changes() | rpl::on_next([=] {
			if (CheckUpdates()) {
				check(false);
			} else {
				_available = std::nullopt;
			}
		}, _lifetime);
	}

	void start() {
		_timer.callEach(kTimerPeriod);
		base::call_delayed(kFirstCheckDelay, &_guard, [=] { check(false); });
#ifdef MZGRAM_TEST_HOOKS
		// The Update button test in CI (mzgram_update_button_test.ps1): the
		// first release the bar offers is installed as if Update was
		// pressed. Only a build configured with MZGRAM_TEST_HOOKS has it.
		if (!qEnvironmentVariableIsEmpty("MZGRAM_TEST_PRESS_UPDATE")) {
			_available.value(
			) | rpl::filter([](const std::optional<Release> &release) {
				return release.has_value();
			}) | rpl::take(1) | rpl::on_next([](
					const std::optional<Release> &release) {
				const auto offered = *release;
				LOG(("MZGram Update: the test presses Update for %1."
					).arg(offered.tag));
				crl::on_main([=] { Install(offered); });
			}, _lifetime);
		}
#endif // MZGRAM_TEST_HOOKS
		refresh(false);
	}

	rpl::producer<std::optional<Release>> available() const {
		return _available.value();
	}

	void hide() {
		_available = std::nullopt;
	}

	// "Check for updates": now, whatever the interval and the switch; a
	// check already on its way answers it too.
	void checkNow(Fn<void(ManualOutcome)> done) {
		_waiting.push_back(std::move(done));
		if (!_reply) {
			request(true);
		}
	}

	void dismiss(const Release &release) {
		_state.dismissedTag = release.tag;
		save();
		_available = std::nullopt;
	}

private:
	void check(bool force) {
		const auto now = QDateTime::currentMSecsSinceEpoch();
		if (_reply || !Due(_state, now, CheckUpdates(), force)) {
			return;
		}
		request(force);
	}

	void request(bool force) {
		const auto now = QDateTime::currentMSecsSinceEpoch();
		_state.lastCheck = now;
		save();
		auto request = QNetworkRequest(QUrl(QString::fromLatin1(kLatestReleaseUrl)));
		request.setRawHeader("Accept", "application/vnd.github+json");
		request.setRawHeader("User-Agent", "MZGram-Desktop");
		if (!_state.etag.isEmpty()) {
			request.setRawHeader("If-None-Match", _state.etag.toUtf8());
		}
		request.setTransferTimeout(15000);
#ifdef MZGRAM_TEST_HOOKS
		// GitHub answers a runner's shared address only a few times an hour
		// without a token, the test would wait for nothing.
		if (const auto token = qgetenv("GH_TOKEN"); !token.isEmpty()) {
			request.setRawHeader("Authorization", "Bearer " + token);
		}
#endif // MZGRAM_TEST_HOOKS
		_reply = _network.get(request);
		QObject::connect(_reply, &QNetworkReply::finished, [=] {
			const auto reply = base::take(_reply);
			const auto status = reply->attribute(
				QNetworkRequest::HttpStatusCodeAttribute).toInt();
#ifdef MZGRAM_TEST_HOOKS
			if (status != 200 && status != 304) {
				LOG(("MZGram Update Error: the check got HTTP %1, %2."
					).arg(status
					).arg(reply->errorString()));
			}
#endif // MZGRAM_TEST_HOOKS
			// Anything but an answer (no network, the rate limit) is
			// silent for the periodic check, Failed for the user's one.
			const auto outcome = ApplyManual(
				_state,
				reply->error() == QNetworkReply::NoError,
				status,
				(status == 200) ? reply->readAll() : QByteArray(),
				QString::fromUtf8(reply->rawHeader("ETag")),
				InstalledCode());
			save();
			reply->deleteLater();
			const auto waiting = base::take(_waiting);
			refresh(force || !waiting.empty());
			for (const auto &done : waiting) {
				done(outcome);
			}
		});
	}

	void refresh(bool force) {
		_available = Offer(_state, InstalledCode(), CheckUpdates(), force);
	}

	[[nodiscard]] static QString path() {
		return cWorkingDir() + u"tdata/mzgram_update.json"_q;
	}

	[[nodiscard]] static State load() {
		auto file = QFile(path());
		if (!file.open(QIODevice::ReadOnly)) {
			return State();
		}
		const auto object = QJsonDocument::fromJson(file.readAll()).object();
		return State{
			.lastCheck = qint64(object.value(u"last_check"_q).toDouble()),
			.etag = object.value(u"etag"_q).toString(),
			.latestTag = object.value(u"latest_tag"_q).toString(),
			.latestUrl = object.value(u"latest_url"_q).toString(),
			.dismissedTag = object.value(u"dismissed_tag"_q).toString(),
		};
	}

	void save() const {
		QDir().mkpath(cWorkingDir() + u"tdata"_q);
		auto object = QJsonObject();
		object.insert(u"last_check"_q, double(_state.lastCheck));
		object.insert(u"etag"_q, _state.etag);
		object.insert(u"latest_tag"_q, _state.latestTag);
		object.insert(u"latest_url"_q, _state.latestUrl);
		object.insert(u"dismissed_tag"_q, _state.dismissedTag);
		auto file = QSaveFile(path());
		if (file.open(QIODevice::WriteOnly)) {
			file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
			file.commit();
		}
	}

	State _state;
	QNetworkAccessManager _network;
	QNetworkReply *_reply = nullptr;
	base::Timer _timer;
	base::has_weak_ptr _guard;
	rpl::variable<std::optional<Release>> _available;
	std::vector<Fn<void(ManualOutcome)>> _waiting;
	rpl::lifetime _lifetime;

};

// Never destroyed: the network manager must not outlive the application
// object at exit.
[[nodiscard]] Checker &Instance() {
	static const auto result = new Checker();
	return *result;
}

} // namespace

qint64 InstalledCode() {
	return qint64(MZGRAM_VERSION_CODE);
}

void Start() {
	CheckRolledBack();
	Instance().start();
}

rpl::producer<std::optional<Release>> Available() {
	return Instance().available();
}

void OpenReleasePage(const Release &release) {
	File::OpenUrl(release.url);
	ResetStatus();
	Instance().hide();
}

void CheckNow(Fn<void(ManualOutcome)> done) {
	Instance().checkNow(std::move(done));
}

void Dismiss(const Release &release) {
	ResetStatus();
	Instance().dismiss(release);
}

} // namespace Update
} // namespace MZGram
