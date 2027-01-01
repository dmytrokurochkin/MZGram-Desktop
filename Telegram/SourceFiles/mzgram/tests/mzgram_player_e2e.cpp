/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#if defined _DEBUG || defined TDESKTOP_RELEASE_TEST_HARNESS

// End-to-end automated tests for MZGram's music player:
//   MZGRAM_PLAYER_E2E=local  Local 127.0.0.1 HTTP server + real Engine +
//                            HttpRangeLoader + Media::Player::Instance
//                            (position growth, forward/backward/double seek,
//                            403 URL refresh, connection drop error, cover).
//   MZGRAM_PLAYER_E2E=live   Live YouTube Music verification through app code
//                            (search, 3 tracks >30s + seeks, 3 downloads with
//                            tag & duration checks). Never runs by default.

#include "base/options.h"
#include "base/timer.h"
#include "core/application.h"
#include "media/audio/media_audio.h"
#include "media/player/media_player_instance.h"
#include "mzgram/mzgram_options.h"
#include "mzgram/mzgram_player_downloads.h"
#include "mzgram/mzgram_player_engine.h"
#include "mzgram/mzgram_player_ffmpeg.h"
#include "mzgram/mzgram_player_http_loader.h"
#include "mzgram/mzgram_player_library.h"
#include "mzgram/mzgram_player_youtube.h"
#include "test/test_log.h"
#include "test/test_runner.h"
#include "window/window_controller.h"

#include <QtCore/QBuffer>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QTimer>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

#include <memory>

namespace {

using namespace Test;
using namespace MZGram::Player;

constexpr auto kSong = AudioMsgId::Type::Song;

[[nodiscard]] QByteArray MakeSilentWav(int seconds) {
	constexpr uint32 sampleRate = 16000;
	constexpr uint16 channels = 1;
	constexpr uint16 bits = 16;
	const uint32 dataBytes = sampleRate * channels * (bits / 8) * uint32(seconds);
	QByteArray wav;
	wav.reserve(44 + int(dataBytes));
	const auto put32 = [&](uint32 v) {
		char b[4] = {
			char(v & 0xFF),
			char((v >> 8) & 0xFF),
			char((v >> 16) & 0xFF),
			char((v >> 24) & 0xFF),
		};
		wav.append(b, 4);
	};
	const auto put16 = [&](uint16 v) {
		char b[2] = { char(v & 0xFF), char((v >> 8) & 0xFF) };
		wav.append(b, 2);
	};
	wav.append("RIFF", 4);
	put32(36 + dataBytes);
	wav.append("WAVEfmt ", 8);
	put32(16);
	put16(1);
	put16(channels);
	put32(sampleRate);
	put32(sampleRate * channels * (bits / 8));
	put16(channels * (bits / 8));
	put16(bits);
	wav.append("data", 4);
	put32(dataBytes);
	wav.append(int(dataBytes), '\0');
	return wav;
}

[[nodiscard]] QByteArray MakeCoverPng() {
	QImage img(256, 256, QImage::Format_ARGB32);
	img.fill(QColor(0x23, 0x57, 0x89));
	QPainter p(&img);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0x3b, 0x9b, 0xf2));
	p.drawEllipse(QRect(48, 48, 160, 160));
	p.end();
	QByteArray out;
	QBuffer buf(&out);
	buf.open(QIODevice::WriteOnly);
	img.save(&buf, "PNG");
	return out;
}

class LocalTestHttpServer final : public QObject {
public:
	LocalTestHttpServer()
	: _audio(MakeSilentWav(60))
	, _cover(MakeCoverPng()) {
		connect(&_server, &QTcpServer::newConnection, this, [=] {
			while (auto *sock = _server.nextPendingConnection()) {
				handleSocket(sock);
			}
		});
	}

	bool start() {
		return _server.listen(QHostAddress::LocalHost, 0);
	}

	[[nodiscard]] quint16 port() const {
		return _server.serverPort();
	}
	[[nodiscard]] int64 audioSize() const {
		return _audio.size();
	}
	void setDelayMs(int ms) {
		_delayMs = ms;
	}
	[[nodiscard]] int coverRequests() const {
		return _coverRequests;
	}
	[[nodiscard]] int flakyThumbRequests() const {
		return _flakyThumbRequests;
	}
	[[nodiscard]] int missingThumbRequests() const {
		return _missingThumbRequests;
	}
	[[nodiscard]] int forbiddenSent() const {
		return _forbiddenSent;
	}

private:
	void handleSocket(QTcpSocket *sock) {
		auto buf = std::make_shared<QByteArray>();
		connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
		connect(sock, &QTcpSocket::readyRead, sock, [=] {
			buf->append(sock->readAll());
			const auto sep = buf->indexOf("\r\n\r\n");
			if (sep < 0) {
				return;
			}
			const auto header = QString::fromLatin1(buf->left(sep));
			buf->clear();
			const auto lines = header.split(u"\r\n"_q);
			if (lines.isEmpty()) {
				sock->disconnectFromHost();
				return;
			}
			const auto parts = lines[0].split(' ');
			const auto path = (parts.size() >= 2) ? parts[1] : QString();

			int64 rangeStart = -1;
			int64 rangeEnd = -1;
			static const QRegularExpression re(
				uR"(^Range:\s*bytes=(\d+)-(\d*)$)"_q,
				QRegularExpression::CaseInsensitiveOption);
			for (const auto &line : lines) {
				const auto m = re.match(line.trimmed());
				if (m.hasMatch()) {
					rangeStart = m.captured(1).toLongLong();
					rangeEnd = m.captured(2).isEmpty()
						? (_audio.size() - 1)
						: m.captured(2).toLongLong();
					break;
				}
			}

			const auto respond = [=, weak = QPointer<QTcpSocket>(sock)] {
				if (!weak || weak->state() != QAbstractSocket::ConnectedState) {
					return;
				}
				if (path == u"/audio_drop.wav"_q) {
					weak->abort();
					return;
				}
				if (path == u"/thumb_missing.png"_q) {
					++_missingThumbRequests;
				}
				if (path == u"/thumb_flaky.png"_q
					&& ++_flakyThumbRequests == 1) {
					weak->write("HTTP/1.1 503 Service Unavailable\r\n"
						"Content-Length: 0\r\nConnection: close\r\n\r\n");
					weak->disconnectFromHost();
					return;
				}
				if (path.startsWith(u"/cover.png"_q)
					|| path == u"/thumb_flaky.png"_q) {
					++_coverRequests;
					QByteArray resp;
					resp += "HTTP/1.1 200 OK\r\n";
					resp += "Content-Type: image/png\r\n";
					resp += "Content-Length: " + QByteArray::number(_cover.size()) + "\r\n";
					resp += "Connection: close\r\n\r\n";
					resp += _cover;
					weak->write(resp);
					weak->disconnectFromHost();
					return;
				}
				if (path == u"/audio_403_mid.wav"_q && rangeStart >= 256 * 1024) {
					++_forbiddenSent;
					QByteArray resp;
					resp += "HTTP/1.1 403 Forbidden\r\n";
					resp += "Content-Length: 9\r\n";
					resp += "Connection: close\r\n\r\n";
					resp += "Forbidden";
					weak->write(resp);
					weak->disconnectFromHost();
					return;
				}
				if (path == u"/audio.wav"_q || path == u"/audio_403_mid.wav"_q) {
					const auto total = int64(_audio.size());
					if (rangeStart >= 0 && rangeStart < total) {
						const auto end = std::min(rangeEnd, total - 1);
						const auto len = end - rangeStart + 1;
						QByteArray resp;
						resp += "HTTP/1.1 206 Partial Content\r\n";
						resp += "Content-Type: audio/wav\r\n";
						resp += "Accept-Ranges: bytes\r\n";
						resp += "Content-Range: bytes "
							+ QByteArray::number(rangeStart) + "-"
							+ QByteArray::number(end) + "/"
							+ QByteArray::number(total) + "\r\n";
						resp += "Content-Length: " + QByteArray::number(len) + "\r\n";
						resp += "Connection: close\r\n\r\n";
						resp += _audio.mid(int(rangeStart), int(len));
						weak->write(resp);
						weak->disconnectFromHost();
						return;
					}
					QByteArray resp;
					resp += "HTTP/1.1 200 OK\r\n";
					resp += "Content-Type: audio/wav\r\n";
					resp += "Accept-Ranges: bytes\r\n";
					resp += "Content-Length: " + QByteArray::number(total) + "\r\n";
					resp += "Connection: close\r\n\r\n";
					resp += _audio;
					weak->write(resp);
					weak->disconnectFromHost();
					return;
				}
				weak->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
				weak->disconnectFromHost();
			};

			if (_delayMs > 0 && path != u"/cover.png"_q) {
				QTimer::singleShot(_delayMs, this, respond);
			} else {
				respond();
			}
		});
	}

	QTcpServer _server;
	QByteArray _audio;
	QByteArray _cover;
	int _delayMs = 0;
	int _coverRequests = 0;
	int _forbiddenSent = 0;
	int _flakyThumbRequests = 0;
	int _missingThumbRequests = 0;
};

[[nodiscard]] crl::time CurrentPosMs() {
	const auto st = ::Media::Player::instance()->getState(kSong);
	if (!st.id || st.frequency <= 0 || st.position < 0) {
		return -1;
	}
	return crl::time((st.position * 1000) / st.frequency);
}

[[nodiscard]] bool IsCurrentlyPlaying() {
	const auto st = ::Media::Player::instance()->getState(kSong);
	return st.id && st.state == ::Media::Player::State::Playing;
}

void SetupLocalE2E(not_null<Runner*> runner) {
	struct Ctx {
		std::unique_ptr<LocalTestHttpServer> server;
		QStringList errors;
		rpl::lifetime lifetime;
		crl::time firstPos = -1;
		crl::time afterPos = -1;
		int refreshCount = 0;
		bool secondSeekSent = false;
		bool dropFixed = false;
		bool replayed = false;
		Fn<void()> lateReady;
		crl::time stageStart = 0;
	};
	auto ctx = std::make_shared<Ctx>();

	runner->add({
		.name = u"window"_q,
		.until = [] {
			const auto w = Core::App().activePrimaryWindow();
			return w && w->widget();
		},
		.timeout = kStartupStageTimeout,
	});

	runner->add({
		.name = u"start_local_server_and_play"_q,
		.run = [=] {
			base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(true);
			ctx->server = std::make_unique<LocalTestHttpServer>();
			if (!ctx->server->start()) {
				Fail(u"local_http_server"_q, u"failed to listen on 127.0.0.1"_q);
				return;
			}
			const auto baseUrl = u"http://127.0.0.1:%1"_q.arg(ctx->server->port());
			const auto audioSize = ctx->server->audioSize();

			auto &engine = Engine::Instance();
			YouTubeClient::Instance().attachToEngine();
			engine.errors() | rpl::on_next([=](const QString &err) {
				ctx->errors.push_back(err);
				LOG(("E2E_ENGINE_ERROR: %1").arg(err));
			}, ctx->lifetime);

			engine.setYouTubeLoaderFactory([=](
					const QueueTrack &track,
					Fn<void(std::unique_ptr<::Media::Streaming::Loader>, crl::time)> ready,
					Fn<void(QString)> failed) {
				HttpRangeLoader::Options opts;
				opts.size = audioSize;
				if (track.videoId == u"e2e403track"_q) {
					opts.url = baseUrl + u"/audio_403_mid.wav"_q;
					opts.refresher = [=](Fn<void(QString, int64)> done) {
						++ctx->refreshCount;
						done(baseUrl + u"/audio.wav"_q, audioSize);
					};
				} else if (track.videoId == u"e2edroptrck"_q
					&& !ctx->dropFixed) {
					opts.url = baseUrl + u"/audio_drop.wav"_q;
				} else {
					opts.url = baseUrl + u"/audio.wav"_q;
				}
				ready(std::make_unique<HttpRangeLoader>(std::move(opts)), 60000);
			});

			QueueTrack t;
			t.source = TrackSource::YouTube;
			t.videoId = u"e2emaintrck"_q;
			t.id = MakeYouTubeTrackId(t.videoId);
			t.title = u"Local Stream Track"_q;
			t.artist = u"Test Artist"_q;
			t.durationMs = 60000;
			t.coverUrl = baseUrl + u"/cover.png"_q;
			ctx->firstPos = -1;
			ctx->afterPos = -1;
			engine.playTrack(std::move(t), u"E2E"_q);
		},
		.until = [=] {
			const auto pos = CurrentPosMs();
			if (IsCurrentlyPlaying() && pos > 0) {
				if (ctx->firstPos < 0) {
					ctx->firstPos = pos;
				} else if (pos >= ctx->firstPos + 400 && pos >= 600) {
					ctx->afterPos = pos;
					return true;
				}
			}
			return false;
		},
		.then = [=] {
			LOG(("TEST_RESULT: PASS play_position_grows pos=%1->%2ms errors=%3")
				.arg(ctx->firstPos)
				.arg(ctx->afterPos)
				.arg(ctx->errors.size()));
			if (!ctx->errors.isEmpty()) {
				Fail(u"unexpected_errors_play"_q, ctx->errors.join(u"; "_q));
			}
		},
		.timeout = crl::time(10000),
		.timeoutDetails = [=] {
			const auto st = ::Media::Player::instance()->getState(kSong);
			return u"pos=%1ms firstPos=%2ms state=%3 coverNull=%4 coverReqs=%5 errors=%6"_q
				.arg(CurrentPosMs())
				.arg(ctx->firstPos)
				.arg(int(st.state))
				.arg(Engine::Instance().currentExternalCover().isNull() ? 1 : 0)
				.arg(ctx->server ? ctx->server->coverRequests() : -1)
				.arg(ctx->errors.join(u"|"_q));
		},
	});

	runner->add({
		.name = u"seek_forward"_q,
		.run = [=] {
			ctx->firstPos = -1;
			ctx->afterPos = -1;
			::Media::Player::instance()->finishSeeking(kSong, 35.0 / 60.0, 35000);
		},
		.until = [=] {
			const auto pos = CurrentPosMs();
			if (IsCurrentlyPlaying() && pos >= 33000 && pos <= 45000) {
				if (ctx->firstPos < 0) {
					ctx->firstPos = pos;
				} else if (pos >= ctx->firstPos + 350) {
					ctx->afterPos = pos;
					return true;
				}
			}
			return false;
		},
		.then = [=] {
			LOG(("TEST_RESULT: PASS seek_forward pos=%1->%2ms")
				.arg(ctx->firstPos)
				.arg(ctx->afterPos));
			if (!ctx->errors.isEmpty()) {
				Fail(u"seek_forward_error"_q, ctx->errors.join(u"; "_q));
			}
		},
		.timeout = crl::time(8000),
		.timeoutDetails = [=] {
			return u"pos=%1ms errors=%2"_q.arg(CurrentPosMs()).arg(ctx->errors.join(u"|"_q));
		},
	});

	runner->add({
		.name = u"seek_backward"_q,
		.run = [=] {
			ctx->firstPos = -1;
			ctx->afterPos = -1;
			::Media::Player::instance()->finishSeeking(kSong, 10.0 / 60.0, 10000);
		},
		.until = [=] {
			const auto pos = CurrentPosMs();
			if (IsCurrentlyPlaying() && pos >= 8000 && pos <= 18000) {
				if (ctx->firstPos < 0) {
					ctx->firstPos = pos;
				} else if (pos >= ctx->firstPos + 350) {
					ctx->afterPos = pos;
					return true;
				}
			}
			return false;
		},
		.then = [=] {
			LOG(("TEST_RESULT: PASS seek_backward pos=%1->%2ms")
				.arg(ctx->firstPos)
				.arg(ctx->afterPos));
			if (!ctx->errors.isEmpty()) {
				Fail(u"seek_backward_error"_q, ctx->errors.join(u"; "_q));
			}
		},
		.timeout = crl::time(8000),
		.timeoutDetails = [=] {
			return u"pos=%1ms errors=%2"_q.arg(CurrentPosMs()).arg(ctx->errors.join(u"|"_q));
		},
	});

	runner->add({
		.name = u"double_seek_during_load"_q,
		.run = [=] {
			ctx->firstPos = -1;
			ctx->afterPos = -1;
			ctx->secondSeekSent = false;
			ctx->stageStart = crl::now();
			ctx->server->setDelayMs(250);
			::Media::Player::instance()->finishSeeking(kSong, 48.0 / 60.0, 48000);
		},
		.until = [=] {
			if (!ctx->secondSeekSent && crl::now() - ctx->stageStart >= 40) {
				ctx->secondSeekSent = true;
				::Media::Player::instance()->finishSeeking(kSong, 22.0 / 60.0, 22000);
				return false;
			}
			if (!ctx->secondSeekSent) {
				return false;
			}
			const auto pos = CurrentPosMs();
			if (IsCurrentlyPlaying() && pos >= 20000 && pos <= 30000) {
				if (ctx->firstPos < 0) {
					ctx->firstPos = pos;
				} else if (pos >= ctx->firstPos + 350) {
					ctx->afterPos = pos;
					return true;
				}
			}
			return false;
		},
		.then = [=] {
			ctx->server->setDelayMs(0);
			LOG(("TEST_RESULT: PASS double_seek pos=%1->%2ms errors=%3")
				.arg(ctx->firstPos)
				.arg(ctx->afterPos)
				.arg(ctx->errors.size()));
			if (!ctx->errors.isEmpty()) {
				Fail(u"double_seek_error"_q, ctx->errors.join(u"; "_q));
			}
		},
		.timeout = crl::time(10000),
		.timeoutDetails = [=] {
			return u"pos=%1ms errors=%2"_q.arg(CurrentPosMs()).arg(ctx->errors.join(u"|"_q));
		},
	});

	runner->add({
		.name = u"http_403_refresh"_q,
		.run = [=] {
			ctx->firstPos = -1;
			ctx->afterPos = -1;
			ctx->refreshCount = 0;
			ctx->secondSeekSent = false;
			ctx->errors.clear();
			ctx->server->setDelayMs(40);

			QueueTrack t;
			t.source = TrackSource::YouTube;
			t.videoId = u"e2e403track"_q;
			t.id = MakeYouTubeTrackId(t.videoId);
			t.title = u"Expiring Stream"_q;
			t.artist = u"Test Artist"_q;
			t.durationMs = 60000;
			Engine::Instance().playTrack(std::move(t), u"E2E"_q);
		},
		.until = [=] {
			if (!ctx->secondSeekSent && IsCurrentlyPlaying() && CurrentPosMs() >= 300) {
				ctx->secondSeekSent = true;
				// Seek past 256 KiB -> triggers HTTP 403 while chunks load!
				::Media::Player::instance()->finishSeeking(kSong, 30.0 / 60.0, 30000);
				return false;
			}
			if (!ctx->secondSeekSent) {
				return false;
			}
			const auto pos = CurrentPosMs();
			if (ctx->refreshCount > 0 && IsCurrentlyPlaying() && pos >= 28000 && pos <= 42000) {
				if (ctx->firstPos < 0) {
					ctx->firstPos = pos;
				} else if (pos >= ctx->firstPos + 350) {
					ctx->afterPos = pos;
					return true;
				}
			}
			return false;
		},
		.then = [=] {
			ctx->server->setDelayMs(0);
			LOG(("TEST_RESULT: PASS http_403_refresh refreshes=%1 forbidden=%2 pos=%3->%4ms")
				.arg(ctx->refreshCount)
				.arg(ctx->server->forbiddenSent())
				.arg(ctx->firstPos)
				.arg(ctx->afterPos));
			if (ctx->refreshCount < 1) {
				Fail(u"http_403_no_refresh"_q, u"refresher was not called"_q);
			}
			if (!ctx->errors.isEmpty()) {
				Fail(u"http_403_fired_error"_q, ctx->errors.join(u"; "_q));
			}
		},
		.timeout = crl::time(12000),
		.timeoutDetails = [=] {
			return u"pos=%1ms refreshes=%2 forbidden=%3 errors=%4"_q
				.arg(CurrentPosMs())
				.arg(ctx->refreshCount)
				.arg(ctx->server ? ctx->server->forbiddenSent() : -1)
				.arg(ctx->errors.join(u"|"_q));
		},
	});

	runner->add({
		.name = u"cover_arrives"_q,
		.run = [=] {
			ctx->errors.clear();
			const auto baseUrl = u"http://127.0.0.1:%1"_q.arg(ctx->server->port());
			QueueTrack t;
			t.source = TrackSource::YouTube;
			t.videoId = u"e2ecovertrk"_q;
			t.id = MakeYouTubeTrackId(t.videoId);
			t.title = u"Cover Stream Track"_q;
			t.artist = u"Test Artist"_q;
			t.durationMs = 60000;
			t.coverUrl = baseUrl + u"/cover.png"_q;
			Engine::Instance().playTrack(std::move(t), u"E2E"_q);
		},
		.until = [=] {
			return !Engine::Instance().currentExternalCover().isNull();
		},
		.then = [=] {
			const auto cover = Engine::Instance().currentExternalCover();
			LOG(("TEST_RESULT: PASS cover_arrives cover=%1x%2 reqs=%3")
				.arg(cover.width())
				.arg(cover.height())
				.arg(ctx->server->coverRequests()));
			if (cover.isNull() || cover.width() < 128) {
				Fail(u"cover_too_small"_q, u"unexpected cover size"_q);
			}
		},
		.timeout = crl::time(6000),
		.timeoutDetails = [=] {
			return u"coverNull=%1 coverReqs=%2"_q
				.arg(Engine::Instance().currentExternalCover().isNull() ? 1 : 0)
				.arg(ctx->server ? ctx->server->coverRequests() : -1);
		},
	});

	runner->add({
		.name = u"thumbnail_cache_consent_and_load"_q,
		.run = [=] {
			const auto thumbUrl = u"http://127.0.0.1:%1/cover.png?thumb=1"_q.arg(ctx->server->port());
			const auto beforeReqs = ctx->server->coverRequests();
			// Without YouTube consent: zero requests must be made.
			base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(false);
			const auto denied = YouTubeClient::Instance().thumbnailFor(thumbUrl);
			if (!denied.isNull() || ctx->server->coverRequests() != beforeReqs) {
				Fail(u"thumb_without_consent"_q, u"requested thumbnail while YouTube disabled"_q);
				return;
			}
			// With consent: thumbnail loads, caches, and does not re-request.
			base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(true);
			[[maybe_unused]] const auto pending = YouTubeClient::Instance().thumbnailFor(thumbUrl);
		},
		.until = [=] {
			const auto thumbUrl = u"http://127.0.0.1:%1/cover.png?thumb=1"_q.arg(ctx->server->port());
			return !YouTubeClient::Instance().thumbnailFor(thumbUrl).isNull();
		},
		.then = [=] {
			const auto thumbUrl = u"http://127.0.0.1:%1/cover.png?thumb=1"_q.arg(ctx->server->port());
			const auto reqsBefore = ctx->server->coverRequests();
			const auto cached = YouTubeClient::Instance().thumbnailFor(thumbUrl);
			const auto reqsAfter = ctx->server->coverRequests();
			LOG(("TEST_RESULT: PASS thumbnail_cache size=%1x%2 reqs=%3->%4")
				.arg(cached.width())
				.arg(cached.height())
				.arg(reqsBefore)
				.arg(reqsAfter));
			if (cached.isNull() || cached.width() > 144 || reqsAfter != reqsBefore) {
				Fail(u"thumb_cache_check"_q, u"unexpected cached thumbnail state"_q);
			}
		},
		.timeout = crl::time(6000),
	});

	runner->add({
		.name = u"thumbnail_retry_after_error"_q,
		.until = [=] {
			// Painted again and again, as a visible row is.
			const auto base = u"http://127.0.0.1:%1"_q.arg(ctx->server->port());
			auto &yt = YouTubeClient::Instance();
			[[maybe_unused]] const auto missing = yt.thumbnailFor(
				base + u"/thumb_missing.png"_q);
			return !yt.thumbnailFor(base + u"/thumb_flaky.png"_q).isNull();
		},
		.then = [=] {
			const auto flaky = ctx->server->flakyThumbRequests();
			const auto missing = ctx->server->missingThumbRequests();
			if (flaky != 2 || missing != 1) {
				Fail(u"thumb_retry_count"_q,
					u"flaky=%1 missing=%2"_q.arg(flaky).arg(missing));
				return;
			}
			LOG(("TEST_RESULT: PASS thumbnail_retry_after_error"));
		},
		.timeout = crl::time(12000),
		.timeoutDetails = [=] {
			return u"flaky=%1 missing=%2"_q
				.arg(ctx->server->flakyThumbRequests())
				.arg(ctx->server->missingThumbRequests());
		},
	});

	runner->add({
		.name = u"http_drop_error"_q,
		.run = [=] {
			ctx->errors.clear();
			QueueTrack t;
			t.source = TrackSource::YouTube;
			t.videoId = u"e2edroptrck"_q;
			t.id = MakeYouTubeTrackId(t.videoId);
			t.title = u"Dropped Stream"_q;
			t.artist = u"Test Artist"_q;
			t.durationMs = 60000;
			Engine::Instance().playTrack(std::move(t), u"E2E"_q);
		},
		.until = [=] {
			return !ctx->errors.isEmpty();
		},
		.then = [=] {
			LOG(("TEST_RESULT: PASS http_drop_error msg=%1").arg(ctx->errors.front()));
		},
		.timeout = crl::time(10000),
		.timeoutDetails = [=] {
			return u"no error emitted on dropped HTTP stream"_q;
		},
	});

	runner->add({
		.name = u"play_after_error"_q,
		.run = [=] {
			ctx->dropFixed = true;
			::Media::Player::instance()->play(kSong);
		},
		.until = [=] {
			return IsCurrentlyPlaying() && CurrentPosMs() >= 300;
		},
		.then = [=] {
			LOG(("TEST_RESULT: PASS play_after_error pos=%1ms")
				.arg(CurrentPosMs()));
		},
		.timeout = crl::time(8000),
		.timeoutDetails = [=] {
			return u"Play did nothing after an error, pos=%1ms"_q
				.arg(CurrentPosMs());
		},
	});

	runner->add({
		.name = u"play_after_queue_end"_q,
		.run = [=] {
			ctx->replayed = false;
			::Media::Player::instance()->tracksFinished(
			) | rpl::filter([=](AudioMsgId::Type type) {
				return (type == kSong) && !ctx->replayed;
			}) | rpl::on_next([=] {
				// As a click on the button in the bar, after the end.
				crl::on_main([=] {
					if (!std::exchange(ctx->replayed, true)) {
						::Media::Player::instance()->play(kSong);
					}
				});
			}, ctx->lifetime);
			::Media::Player::instance()->finishSeeking(
				kSong,
				59. / 60.,
				59000);
		},
		.until = [=] {
			const auto pos = CurrentPosMs();
			return ctx->replayed
				&& IsCurrentlyPlaying() && pos >= 300 && pos < 20000;
		},
		.then = [=] {
			LOG(("TEST_RESULT: PASS play_after_queue_end pos=%1ms")
				.arg(CurrentPosMs()));
		},
		.timeout = crl::time(12000),
		.timeoutDetails = [=] {
			return u"ended=%1 pos=%2ms"_q
				.arg(ctx->replayed ? 1 : 0)
				.arg(CurrentPosMs());
		},
	});

	runner->add({
		.name = u"play_once_stops_after_track"_q,
		.run = [=] {
			base::options::lookup<bool>(
				::Media::Player::kOptionDisableAutoplayNext).set(true);
			const auto make = [](const QString &id) {
				auto t = QueueTrack();
				t.source = TrackSource::YouTube;
				t.videoId = id;
				t.id = MakeYouTubeTrackId(id);
				t.title = id;
				t.artist = u"Test Artist"_q;
				t.durationMs = 60000;
				return t;
			};
			ctx->stageStart = 0;
			Engine::Instance().playList(
				{ make(u"e2eonce0001"_q), make(u"e2eonce0002"_q) },
				0,
				u"E2E"_q,
				false);
		},
		.until = [=] {
			if (!ctx->stageStart) {
				if (IsCurrentlyPlaying() && CurrentPosMs() >= 300) {
					::Media::Player::instance()->finishSeeking(
						kSong,
						59. / 60.,
						59000);
					ctx->stageStart = crl::now();
				}
				return false;
			}
			return crl::now() >= ctx->stageStart + 3500;
		},
		.then = [=] {
			base::options::lookup<bool>(
				::Media::Player::kOptionDisableAutoplayNext).set(false);
			const auto index = Engine::Instance().queue().currentIndex();
			if (index != 0 || IsCurrentlyPlaying()) {
				Fail(u"play_once"_q, u"index=%1 playing=%2"_q
					.arg(index)
					.arg(IsCurrentlyPlaying() ? 1 : 0));
				return;
			}
			LOG(("TEST_RESULT: PASS play_once_stops_after_track"));
		},
		.timeout = crl::time(15000),
	});

	runner->add({
		.name = u"close_while_track_is_starting"_q,
		.run = [=] {
			auto &engine = Engine::Instance();
			const auto url = u"http://127.0.0.1:%1/audio.wav"_q.arg(
				ctx->server->port());
			const auto size = ctx->server->audioSize();
			engine.setYouTubeLoaderFactory([=](
					const QueueTrack &track,
					Fn<void(std::unique_ptr<::Media::Streaming::Loader>, crl::time)> ready,
					Fn<void(QString)> failed) {
				ctx->lateReady = [=] {
					HttpRangeLoader::Options opts;
					opts.size = size;
					opts.url = url;
					ready(std::make_unique<HttpRangeLoader>(std::move(opts)), 60000);
				};
			});
			QueueTrack t;
			t.source = TrackSource::YouTube;
			t.videoId = u"e2elatetrck"_q;
			t.id = MakeYouTubeTrackId(t.videoId);
			t.title = u"Late Track"_q;
			t.durationMs = 60000;
			engine.playTrack(std::move(t), u"E2E"_q);
			if (!ctx->lateReady) {
				Fail(u"late_factory"_q, u"loader was not requested"_q);
				return;
			}
			::Media::Player::instance()->stopAndClose();
			base::take(ctx->lateReady)();
			ctx->stageStart = crl::now();
		},
		.until = [=] {
			return crl::now() >= ctx->stageStart + 1000;
		},
		.then = [=] {
			if (IsCurrentlyPlaying()) {
				Fail(u"late_start"_q, u"the track started after closing"_q);
				return;
			}
			LOG(("TEST_RESULT: PASS close_while_track_is_starting"));
		},
		.timeout = crl::time(5000),
	});

	runner->add({
		.name = u"restore_unavailable_queue_lazy_paused"_q,
		.run = [=] {
			auto &engine = Engine::Instance();
			engine.clearQueue();
			const auto baseUrl = u"http://127.0.0.1:%1"_q.arg(ctx->server->port());
			const auto audioSize = ctx->server->audioSize();
			auto ytCalls = std::make_shared<int>(0);
			engine.setYouTubeLoaderFactory([=](
					const QueueTrack &track,
					Fn<void(std::unique_ptr<::Media::Streaming::Loader>, crl::time)> ready,
					Fn<void(QString)> failed) {
				++(*ytCalls);
				HttpRangeLoader::Options opts;
				opts.size = audioSize;
				opts.url = baseUrl + u"/audio.wav"_q;
				ready(std::make_unique<HttpRangeLoader>(std::move(opts)), 60000);
			});

			QueueTrack missingLocal;
			missingLocal.source = TrackSource::Local;
			missingLocal.localPath = u"Z:/definitely_missing_drive/song.flac"_q;
			missingLocal.id = MakeLocalTrackId(missingLocal.localPath);
			missingLocal.title = u"Offline Drive Track"_q;
			missingLocal.durationMs = 120000;

			QueueTrack tgTrack;
			tgTrack.source = TrackSource::Telegram;
			tgTrack.peerId = 999111;
			tgTrack.msgId = 77;
			tgTrack.docId = 88;
			tgTrack.accountUserId = 555001;
			tgTrack.id = MakeTelegramTrackId(tgTrack.peerId, tgTrack.msgId, tgTrack.docId);
			tgTrack.title = u"Unloaded TG Song"_q;
			tgTrack.durationMs = 180000;

			QueueTrack ytTrack;
			ytTrack.source = TrackSource::YouTube;
			ytTrack.videoId = u"e2erestoret"_q;
			ytTrack.id = MakeYouTubeTrackId(ytTrack.videoId);
			ytTrack.title = u"Restored YT Track"_q;
			ytTrack.durationMs = 60000;

			const auto statePath = cWorkingDir() + u"tdata/mzgram_player_queue.json"_q;
			QDir().mkpath(QFileInfo(statePath).absolutePath());

			// Case A: current is missing local file -> must NOT clear queue!
			{
				QueueModel m;
				m.setQueue({ missingLocal, tgTrack, ytTrack }, 0, u"Saved"_q);
				QFile f(statePath);
				if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
					f.write(m.serialize(12500));
					f.close();
				}
				engine.restoreSavedQueueFromDisk();
				if (engine.queue().size() != 3 || !engine.hasPendingRestore()
					|| engine.pendingRestorePositionMs() != 12500 || *ytCalls != 0) {
					Fail(u"restore_missing_local"_q, u"queue cleared or YT touched"_q);
					return;
				}
				engine.saveStateNow();
				QFile check(statePath);
				if (!check.open(QIODevice::ReadOnly)) {
					Fail(u"save_after_restore"_q, u"cannot reopen state file"_q);
					return;
				}
				const auto saved = QueueModel::Deserialize(check.readAll());
				if (!saved || saved->tracks.size() != 3 || saved->positionMs != 12500) {
					Fail(u"save_after_restore"_q, u"saved queue lost on exit"_q);
					return;
				}
			}

			// Case B: current is unloaded Telegram track -> must NOT clear queue!
			{
				QueueModel m;
				m.setQueue({ missingLocal, tgTrack, ytTrack }, 1, u"Saved"_q);
				QFile f(statePath);
				if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
					f.write(m.serialize(24000));
					f.close();
				}
				engine.restoreSavedQueueFromDisk();
				if (engine.queue().size() != 3 || !engine.hasPendingRestore()
					|| engine.queue().currentIndex() != 1 || *ytCalls != 0) {
					Fail(u"restore_unloaded_tg"_q, u"TG queue cleared"_q);
					return;
				}
			}

			// Case C: current is YouTube track -> ZERO YT calls while paused,
			// resumes only when user hits Play!
			{
				QueueModel m;
				m.setQueue({ missingLocal, tgTrack, ytTrack }, 2, u"Saved"_q);
				QFile f(statePath);
				if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
					f.write(m.serialize(15000));
					f.close();
				}
				engine.restoreSavedQueueFromDisk();
				if (engine.queue().size() != 3 || !engine.hasPendingRestore()
					|| *ytCalls != 0) {
					Fail(u"restore_yt_no_network"_q, u"YT requested before Play"_q);
					return;
				}
				if (!engine.resumePendingRestore() || *ytCalls != 1) {
					Fail(u"restore_yt_resume"_q, u"resumePendingRestore did not start YT"_q);
					return;
				}
			}
			LOG(("TEST_RESULT: PASS restore_unavailable_queue_lazy_paused"));
		},
		.until = [=] {
			return IsCurrentlyPlaying() && CurrentPosMs() >= 14000;
		},
		.then = [=] {
			LOG(("TEST_RESULT: PASS restore_yt_resumed_at_pos pos=%1ms")
				.arg(CurrentPosMs()));
		},
		.timeout = crl::time(10000),
		.timeoutDetails = [=] {
			return u"pos=%1ms"_q.arg(CurrentPosMs());
		},
	});

	runner->add({
		.name = u"radio_continuation_and_late_cancel"_q,
		.run = [=] {
			auto &engine = Engine::Instance();
			const auto baseUrl = u"http://127.0.0.1:%1"_q.arg(ctx->server->port());
			const auto audioSize = ctx->server->audioSize();
			engine.setYouTubeLoaderFactory([=](
					const QueueTrack &track,
					Fn<void(std::unique_ptr<::Media::Streaming::Loader>, crl::time)> ready,
					Fn<void(QString)> failed) {
				HttpRangeLoader::Options opts;
				opts.size = audioSize;
				opts.url = baseUrl + u"/audio.wav"_q;
				ready(std::make_unique<HttpRangeLoader>(std::move(opts)), 60000);
			});

			auto mkYt = [](const QString &vid, const QString &title) {
				QueueTrack t;
				t.source = TrackSource::YouTube;
				t.videoId = vid;
				t.id = MakeYouTubeTrackId(vid);
				t.title = title;
				t.artist = u"Radio Artist"_q;
				t.durationMs = 60000;
				return t;
			};

			auto radioCalls = std::make_shared<int>(0);
			auto pendingDone = std::make_shared<Fn<void(std::vector<QueueTrack>)>>();
			engine.setRadioAutoExtend([=](
					const QueueTrack &seed,
					Fn<void(std::vector<QueueTrack>)> done) {
				++(*radioCalls);
				*pendingDone = std::move(done);
			});

			// 1. Regular (non-radio) playlist MUST NOT call radio on end.
			engine.playList({ mkYt(u"regtrack001"_q, u"Regular 1"_q) }, 0, u"Album"_q, false);
			if (engine.next(true) || *radioCalls != 0) {
				Fail(u"radio_on_regular_queue"_q, u"regular queue triggered radio"_q);
				return;
			}

			// 2. Start radio: prefetches immediately; deliver 2 tracks -> size 3.
			engine.startRadio(mkYt(u"radseed0001"_q, u"Seed"_q), u"Radio"_q);
			if (*radioCalls != 1 || !(*pendingDone)) {
				Fail(u"radio_initial_fetch"_q, u"startRadio did not prefetch"_q);
				return;
			}
			(*pendingDone)({
				mkYt(u"radnext0002"_q, u"Radio 2"_q),
				mkYt(u"radnext0003"_q, u"Radio 3"_q),
			});
			*pendingDone = nullptr;
			// Flush queued crl::on_main via QCoreApplication::processEvents.
			QCoreApplication::processEvents();
			if (engine.queue().size() != 3) {
				Fail(u"radio_queue_append"_q, u"size=%1"_q.arg(engine.queue().size()));
				return;
			}

			// 3. Advance to penultimate track (index 1 of 3) -> MUST prefetch ahead!
			if (!engine.next(false) || engine.queue().currentIndex() != 1) {
				Fail(u"radio_penultimate_advance"_q, u"failed to advance to index 1"_q);
				return;
			}
			if (*radioCalls != 2 || !(*pendingDone)) {
				Fail(u"radio_penultimate_prefetch"_q, u"did not prefetch on penultimate track"_q);
				return;
			}
			// Advance to last track (index 2) BEFORE fetch returns, then hit end:
			if (!engine.next(false) || engine.queue().currentIndex() != 2) {
				Fail(u"radio_last_advance"_q, u"failed to advance to index 2"_q);
				return;
			}
			if (engine.next(true)) {
				Fail(u"radio_end_unexpected"_q, u"next should wait for in-flight radio"_q);
				return;
			}
			// Now delayed response arrives AFTER end -> MUST auto-continue to index 3!
			auto lateCb = std::exchange(*pendingDone, nullptr);
			lateCb({ mkYt(u"radnext0004"_q, u"Radio 4"_q) });
			QCoreApplication::processEvents();
			if (engine.queue().size() != 4 || engine.queue().currentIndex() != 3) {
				Fail(u"radio_late_autocontinue"_q,
					u"size=%1 idx=%2"_q.arg(engine.queue().size()).arg(engine.queue().currentIndex()));
				return;
			}

			// 4. Late response after clearQueue / switch MUST NOT append or start!
			// Index 3 is last track -> prefetch #3 is already in flight!
			auto staleCb = std::exchange(*pendingDone, nullptr);
			engine.clearQueue();
			if (staleCb) {
				staleCb({ mkYt(u"radstale005"_q, u"Stale 5"_q) });
				QCoreApplication::processEvents();
			}
			if (engine.hasCustomQueue() || engine.queue().size() != 0) {
				Fail(u"radio_stale_after_clear"_q, u"stale radio response revived queue"_q);
				return;
			}
			LOG(("TEST_RESULT: PASS radio_continuation_and_late_cancel calls=%1").arg(*radioCalls));
		},
		.timeout = crl::time(10000),
	});

	runner->add({
		.name = u"downloads_folder_persists_across_restart"_q,
		.run = [=] {
			const auto customDir = QDir::cleanPath(cWorkingDir() + u"custom_music_dl"_q);
			QDir().mkpath(customDir);
			Library::Instance().setDownloadsFolder(customDir);
			// Simulate restart: tear down Library singleton and read downloadsFolder
			// BEFORE calling ensureLoaded() or rescan().
			Library::Shutdown();
			const auto reloaded = Library::Instance().downloadsFolder();
			if (QDir::cleanPath(reloaded).compare(customDir, Qt::CaseInsensitive) != 0) {
				Fail(
					u"downloads_folder_lost"_q,
					u"expected=%1 actual=%2"_q.arg(customDir, reloaded));
				return;
			}
			LOG(("TEST_RESULT: PASS downloads_folder_persists path=%1").arg(reloaded));
		},
		.timeout = crl::time(5000),
	});

	runner->add({
		.name = u"download_cancel_every_stage_and_error_dedup"_q,
		.run = [=] {
			// 1. Engine error deduplication: identical errors within cooldown emit once.
			ctx->errors.clear();
			Engine::Instance().onExternalStreamingError(u"Duplicate Playback Error"_q);
			Engine::Instance().onExternalStreamingError(u"Duplicate Playback Error"_q);
			if (ctx->errors.size() != 1) {
				Fail(
					u"error_dedup"_q,
					u"expected 1 error, got %1"_q.arg(ctx->errors.size()));
				return;
			}

			// 2. Download cancellation at Resolving, Queued, Downloading, and Tagging.
			base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(true);
			const auto dlDir = QDir::cleanPath(cWorkingDir() + u"e2e_cancel_dl"_q);
			QDir(dlDir).removeRecursively();
			QDir().mkpath(dlDir);
			Library::Instance().setDownloadsFolder(dlDir);

			auto &dm = DownloadManager::Instance();
			auto mkTrack = [](const QString &vid, const QString &title) {
				QueueTrack t;
				t.source = TrackSource::YouTube;
				t.videoId = vid;
				t.id = MakeYouTubeTrackId(vid);
				t.title = title;
				t.artist = u"Cancel Test"_q;
				t.durationMs = 60000;
				return t;
			};
			auto statusOf = [&](const QString &vid) {
				for (const auto &it : dm.items()) {
					if (it.videoId == vid) {
						return it.status;
					}
				}
				return DownloadStatus::Failed;
			};

			const auto baseUrl = u"http://127.0.0.1:%1"_q.arg(ctx->server->port());
			const auto audioSize = ctx->server->audioSize();

			// Stage A: Cancel during Resolving + late success & late failure.
			using ResolveCb = Fn<void(QString, QString, QString, qint64)>;
			using FailCb = Fn<void(QString)>;
			auto heldDone = std::make_shared<base::flat_map<QString, ResolveCb>>();
			auto heldFail = std::make_shared<base::flat_map<QString, FailCb>>();
			dm.setTestStreamResolver([=](
					const QString &vid,
					ResolveCb done,
					FailCb fail) {
				(*heldDone)[vid] = std::move(done);
				(*heldFail)[vid] = std::move(fail);
			});

			dm.enqueue(mkTrack(u"dlCancel001"_q, u"Resolving Late Ok"_q));
			if (statusOf(u"dlCancel001"_q) != DownloadStatus::Resolving) {
				Fail(u"dl_cancel_resolving_state"_q, u"not Resolving"_q);
				return;
			}
			dm.cancel(u"dlCancel001"_q);
			if (statusOf(u"dlCancel001"_q) != DownloadStatus::Canceled) {
				Fail(u"dl_cancel_resolving"_q, u"cancel during Resolving ignored"_q);
				return;
			}
			// Late resolve success MUST NOT revive canceled download!
			(*heldDone)[u"dlCancel001"_q](baseUrl + u"/audio.wav"_q, QString(), u"webm"_q, audioSize);
			if (statusOf(u"dlCancel001"_q) != DownloadStatus::Canceled) {
				Fail(u"dl_cancel_late_resolve_ok"_q, u"late resolve revived canceled item"_q);
				return;
			}

			dm.enqueue(mkTrack(u"dlCancel002"_q, u"Resolving Late Err"_q));
			dm.cancel(u"dlCancel002"_q);
			(*heldFail)[u"dlCancel002"_q](u"Late network error"_q);
			if (statusOf(u"dlCancel002"_q) != DownloadStatus::Canceled) {
				Fail(u"dl_cancel_late_resolve_err"_q, u"late fail overwrote Canceled"_q);
				return;
			}

			// Stage B: Cancel during Queued.
			dm.enqueue(mkTrack(u"dlHold00001"_q, u"Hold 1"_q));
			dm.enqueue(mkTrack(u"dlHold00002"_q, u"Hold 2"_q));
			dm.enqueue(mkTrack(u"dlQueued003"_q, u"Queued 3"_q));
			if (statusOf(u"dlQueued003"_q) != DownloadStatus::Queued) {
				Fail(u"dl_cancel_queued_state"_q, u"3rd item not Queued"_q);
				return;
			}
			dm.cancel(u"dlQueued003"_q);
			dm.cancel(u"dlHold00001"_q);
			dm.cancel(u"dlHold00002"_q);
			if (statusOf(u"dlQueued003"_q) != DownloadStatus::Canceled) {
				Fail(u"dl_cancel_queued"_q, u"Queued item not Canceled"_q);
				return;
			}

			// Stage C: Cancel during Downloading.
			ctx->server->setDelayMs(200);
			dm.setTestStreamResolver([=](
					const QString &vid,
					ResolveCb done,
					FailCb fail) {
				done(baseUrl + u"/audio.wav"_q, QString(), u"webm"_q, audioSize);
			});
			dm.enqueue(mkTrack(u"dlDown00001"_q, u"Downloading Cancel"_q));
			if (statusOf(u"dlDown00001"_q) != DownloadStatus::Downloading) {
				Fail(u"dl_cancel_downloading_state"_q, u"not Downloading"_q);
				return;
			}
			dm.cancel(u"dlDown00001"_q);
			if (statusOf(u"dlDown00001"_q) != DownloadStatus::Canceled) {
				Fail(u"dl_cancel_downloading"_q, u"Downloading not Canceled"_q);
				return;
			}

			// Stage D: Start item that enters Tagging with 300ms delay, then cancel in until().
			ctx->server->setDelayMs(0);
			dm.setTestTagDelayMs(350);
			ctx->stageStart = 0;
			ctx->secondSeekSent = false; // reuse as canceledTagging flag
			dm.enqueue(mkTrack(u"dlTag000001"_q, u"Tagging Cancel"_q));
		},
		.until = [=] {
			auto &dm = DownloadManager::Instance();
			auto st = DownloadStatus::Failed;
			for (const auto &it : dm.items()) {
				if (it.videoId == u"dlTag000001"_q) {
					st = it.status;
					break;
				}
			}
			if (!ctx->secondSeekSent && st == DownloadStatus::Tagging) {
				ctx->secondSeekSent = true;
				ctx->stageStart = crl::now();
				dm.cancel(u"dlTag000001"_q);
				return false;
			}
			if (ctx->secondSeekSent && crl::now() - ctx->stageStart >= 550) {
				return true;
			}
			return false;
		},
		.then = [=] {
			auto &dm = DownloadManager::Instance();
			dm.clearTestHooks();
			const auto dlDir = QDir::cleanPath(cWorkingDir() + u"e2e_cancel_dl"_q);
			auto st = DownloadStatus::Failed;
			for (const auto &it : dm.items()) {
				if (it.videoId == u"dlTag000001"_q) {
					st = it.status;
					break;
				}
			}
			const auto files = QDir(dlDir).entryList(
				QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
			LOG(("TEST_RESULT: PASS download_cancel_every_stage tagStatus=%1 remainingFiles=%2")
				.arg(int(st))
				.arg(files.size()));
			if (st != DownloadStatus::Canceled) {
				Fail(u"dl_cancel_tagging"_q, u"status=%1"_q.arg(int(st)));
			}
			if (!dm.downloadedPath(u"dlTag000001"_q).isEmpty() || !files.isEmpty()) {
				Fail(u"dl_cancel_left_files"_q, files.join(u", "_q));
			}
		},
		.timeout = crl::time(10000),
		.timeoutDetails = [=] {
			return u"canceledTagging=%1"_q.arg(ctx->secondSeekSent ? 1 : 0);
		},
	});

	runner->onFinish([=] {
		Engine::Instance().clearQueue();
		ctx->lifetime.destroy();
		ctx->server.reset();
	});
}

void SetupLiveYouTubeE2E(not_null<Runner*> runner) {
	struct LiveCtx {
		std::vector<QueueTrack> tracks;
		QString searchError;
		bool searchDone = false;
		QStringList errors;
		rpl::lifetime lifetime;
		crl::time playStartWall = 0;
		crl::time firstPos = -1;
		crl::time reachedPos = -1;
		bool soughtMid = false;
		bool soughtEnd = false;
		crl::time midPos = -1;
		crl::time endPos = -1;
		QString dlDir;
	};
	auto ctx = std::make_shared<LiveCtx>();

	runner->add({
		.name = u"window"_q,
		.until = [] {
			const auto w = Core::App().activePrimaryWindow();
			return w && w->widget();
		},
		.timeout = kStartupStageTimeout,
	});

	runner->add({
		.name = u"live_yt_search"_q,
		.run = [=] {
			base::options::lookup<bool>(MZGram::kOptionPlayerYouTube).set(true);
			ctx->dlDir = cWorkingDir() + u"live_yt_downloads"_q;
			QDir().mkpath(ctx->dlDir);
			Library::Instance().setDownloadsFolder(ctx->dlDir);
			YouTubeClient::Instance().attachToEngine();
			Engine::Instance().errors() | rpl::on_next([=](const QString &err) {
				ctx->errors.push_back(err);
				LOG(("LIVE_YT_ERROR: %1").arg(err));
			}, ctx->lifetime);
			YouTubeClient::Instance().search(
				u"NCS Alan Walker Fade"_q,
				SearchKind::Tracks,
				[=](std::vector<SearchItem> items) {
					for (const auto &it : items) {
						if (it.kind == SearchKind::Tracks
							&& it.track.isYouTube()
							&& it.track.durationMs >= 60000
							&& it.track.durationMs <= 420000) {
							ctx->tracks.push_back(it.track);
							if (ctx->tracks.size() >= 3) {
								break;
							}
						}
					}
					ctx->searchDone = true;
				},
				[=](QString err) {
					ctx->searchError = err;
					ctx->searchDone = true;
				});
		},
		.until = [=] { return ctx->searchDone; },
		.then = [=] {
			if (!ctx->searchError.isEmpty() || ctx->tracks.size() < 3) {
				Fail(
					u"live_yt_search"_q,
					u"found=%1 err=%2"_q.arg(ctx->tracks.size()).arg(ctx->searchError));
				return;
			}
			for (auto i = 0; i < 3; ++i) {
				LOG(("LIVE_YT_TRACK_%1: id=%2 title=%3 artist=%4 dur=%5ms")
					.arg(i + 1)
					.arg(ctx->tracks[i].videoId)
					.arg(ctx->tracks[i].title)
					.arg(ctx->tracks[i].artist)
					.arg(ctx->tracks[i].durationMs));
			}
			LOG(("TEST_RESULT: PASS live_yt_search count=%1").arg(ctx->tracks.size()));
		},
		.timeout = crl::time(25000),
	});

	for (auto idx = 0; idx < 3; ++idx) {
		runner->add({
			.name = u"live_yt_play_%1"_q.arg(idx + 1),
			.run = [=] {
				if (idx >= int(ctx->tracks.size())) {
					return;
				}
				ctx->errors.clear();
				ctx->firstPos = -1;
				ctx->reachedPos = -1;
				ctx->soughtMid = false;
				ctx->soughtEnd = false;
				ctx->midPos = -1;
				ctx->endPos = -1;
				ctx->playStartWall = crl::now();
				::Media::Player::instance()->stop(kSong);
				Engine::Instance().playTrack(ctx->tracks[idx], u"LiveE2E"_q);
			},
			.until = [=] {
				if (idx >= int(ctx->tracks.size())) {
					return true;
				}
				const auto &tr = ctx->tracks[idx];
				const auto st = ::Media::Player::instance()->getState(kSong);
				const auto pos = st.position;
				if (!IsCurrentlyPlaying() || pos < 0) {
					return false;
				}
				const auto dur = (st.length > 0) ? st.length : tr.durationMs;
				if (ctx->firstPos < 0) {
					if (pos > 0 && pos < 10000) {
						ctx->firstPos = pos;
					}
					return false;
				}
				if (!ctx->soughtMid) {
					if (pos >= 31000) {
						ctx->reachedPos = pos;
						ctx->soughtMid = true;
						const auto mid = dur / 2;
						::Media::Player::instance()->finishSeeking(
							kSong,
							double(mid) / double(dur),
							mid);
					}
					return false;
				}
				if (!ctx->soughtEnd) {
					const auto mid = dur / 2;
					if (pos >= mid - 5000 && pos <= mid + 15000) {
						if (ctx->midPos < 0) {
							ctx->midPos = pos;
						} else if (pos >= ctx->midPos + 1000) {
							ctx->soughtEnd = true;
							const auto nearEnd = std::max<qint64>(dur - 10000, mid + 5000);
							::Media::Player::instance()->finishSeeking(
								kSong,
								double(nearEnd) / double(dur),
								nearEnd);
						}
					}
					return false;
				}
				const auto nearEnd = std::max<qint64>(dur - 10000, dur / 2 + 5000);
				if (pos >= nearEnd - 5000) {
					if (ctx->endPos < 0) {
						ctx->endPos = pos;
					} else if (pos >= ctx->endPos + 1000) {
						return true;
					}
				}
				return false;
			},
			.then = [=] {
				if (idx >= int(ctx->tracks.size())) {
					return;
				}
				const auto cover = Engine::Instance().currentExternalCover();
				LOG(("TEST_RESULT: PASS live_yt_play_%1 id=%2 first=%3ms played=%4ms mid=%5ms end=%6ms cover=%7x%8 errors=%9")
					.arg(idx + 1)
					.arg(ctx->tracks[idx].videoId)
					.arg(ctx->firstPos)
					.arg(ctx->reachedPos)
					.arg(ctx->midPos)
					.arg(ctx->endPos)
					.arg(cover.width())
					.arg(cover.height())
					.arg(ctx->errors.size()));
				if (!ctx->errors.isEmpty()) {
					Fail(u"live_yt_play_err"_q, ctx->errors.join(u"; "_q));
				}
			},
			.timeout = crl::time(75000),
			.timeoutDetails = [=] {
				return u"track=%1 pos=%2ms soughtMid=%3 soughtEnd=%4 errors=%5"_q
					.arg(idx + 1)
					.arg(CurrentPosMs())
					.arg(ctx->soughtMid ? 1 : 0)
					.arg(ctx->soughtEnd ? 1 : 0)
					.arg(ctx->errors.join(u"|"_q));
			},
		});
	}

	runner->add({
		.name = u"live_yt_downloads"_q,
		.run = [=] {
			Engine::Instance().clearQueue();
			DownloadManager::Instance().enqueueBatch(ctx->tracks);
		},
		.until = [=] {
			const auto &items = DownloadManager::Instance().items();
			auto finished = 0;
			for (const auto &tr : ctx->tracks) {
				for (const auto &it : items) {
					if (it.videoId == tr.videoId
						&& (it.status == DownloadStatus::Done
							|| it.status == DownloadStatus::Failed
							|| it.status == DownloadStatus::Canceled)) {
						++finished;
						break;
					}
				}
			}
			return finished >= int(ctx->tracks.size());
		},
		.then = [=] {
			auto okCount = 0;
			for (const auto &tr : ctx->tracks) {
				const auto path = DownloadManager::Instance().downloadedPath(tr.videoId);
				if (path.isEmpty() || !QFileInfo::exists(path)) {
					Fail(u"live_yt_dl_missing"_q, tr.videoId);
					continue;
				}
				const auto probe = ProbeAudioFile(path, true);
				const auto dec = VerifyAudioDecodeAndSeek(path, 15000);
				LOG(("LIVE_YT_DL: id=%1 file=%2 size=%3 dur=%4ms title=%5 artist=%6 cover=%7B decode=%8 seek=%9")
					.arg(tr.videoId)
					.arg(QFileInfo(path).fileName())
					.arg(QFileInfo(path).size())
					.arg(probe.durationMs)
					.arg(probe.title)
					.arg(probe.artist)
					.arg(probe.coverBytes.size())
					.arg(dec.opened ? 1 : 0)
					.arg(dec.seekSucceeded ? 1 : 0));
				if (!probe.ok || probe.durationMs < 30000 || !dec.opened || !dec.seekSucceeded) {
					Fail(u"live_yt_dl_invalid"_q, tr.videoId);
					continue;
				}
				if (path.endsWith(u".m4a"_q, Qt::CaseInsensitive)
					&& (probe.title.isEmpty() || probe.artist.isEmpty())) {
					Fail(u"live_yt_dl_tags"_q, tr.videoId);
					continue;
				}
				++okCount;
			}
			LOG(("TEST_RESULT: PASS live_yt_downloads ok=%1/%2")
				.arg(okCount)
				.arg(ctx->tracks.size()));
		},
		.timeout = crl::time(120000),
	});

	runner->onFinish([=] {
		Engine::Instance().clearQueue();
		ctx->lifetime.destroy();
	});
}

bool Setup(not_null<Runner*> runner) {
	const auto mode = qEnvironmentVariable("MZGRAM_PLAYER_E2E");
	if (mode.isEmpty()) {
		return false;
	}
	if (mode == u"local"_q) {
		SetupLocalE2E(runner);
		return true;
	}
	if (mode == u"live"_q) {
		SetupLiveYouTubeE2E(runner);
		return true;
	}
	return false;
}

const auto Registered = [] {
	RegisterScenarioProvider(Setup);
	return true;
}();

} // namespace

#endif // _DEBUG || TDESKTOP_RELEASE_TEST_HARNESS
