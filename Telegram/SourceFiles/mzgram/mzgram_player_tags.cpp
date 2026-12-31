/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_tags.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>

#include <algorithm>
#include <cstdint>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace MZGram::Player {
namespace {

constexpr auto kRegistryVersion = 1;
constexpr auto kMaxBaseNameChars = 140;

struct Mp4Box {
	QByteArray type;
	qint64 start = 0;
	qint64 contentStart = 0;
	qint64 end = 0;
};

[[nodiscard]] uint32_t ReadU32(const QByteArray &b, qint64 o) {
	const auto p = reinterpret_cast<const unsigned char*>(b.constData() + o);
	return (uint32_t(p[0]) << 24)
		| (uint32_t(p[1]) << 16)
		| (uint32_t(p[2]) << 8)
		| uint32_t(p[3]);
}

[[nodiscard]] uint64_t ReadU64(const QByteArray &b, qint64 o) {
	return (uint64_t(ReadU32(b, o)) << 32) | uint64_t(ReadU32(b, o + 4));
}

void AppendU32(QByteArray &out, uint32_t v) {
	out.append(char((v >> 24) & 0xFF));
	out.append(char((v >> 16) & 0xFF));
	out.append(char((v >> 8) & 0xFF));
	out.append(char(v & 0xFF));
}

void PutU32(QByteArray &b, qint64 o, uint32_t v) {
	b[o] = char((v >> 24) & 0xFF);
	b[o + 1] = char((v >> 16) & 0xFF);
	b[o + 2] = char((v >> 8) & 0xFF);
	b[o + 3] = char(v & 0xFF);
}

void PutU64(QByteArray &b, qint64 o, uint64_t v) {
	PutU32(b, o, uint32_t(v >> 32));
	PutU32(b, o + 4, uint32_t(v & 0xFFFFFFFFULL));
}

[[nodiscard]] uint32_t DecodeSynchsafe(const QByteArray &b, qint64 o) {
	const auto p = reinterpret_cast<const unsigned char*>(b.constData() + o);
	return ((uint32_t(p[0]) & 0x7F) << 21)
		| ((uint32_t(p[1]) & 0x7F) << 14)
		| ((uint32_t(p[2]) & 0x7F) << 7)
		| (uint32_t(p[3]) & 0x7F);
}

void AppendSynchsafe(QByteArray &out, uint32_t v) {
	out.append(char((v >> 21) & 0x7F));
	out.append(char((v >> 14) & 0x7F));
	out.append(char((v >> 7) & 0x7F));
	out.append(char(v & 0x7F));
}

[[nodiscard]] bool IsPngBytes(const QByteArray &bytes) {
	return bytes.size() > 4
		&& static_cast<unsigned char>(bytes[0]) == 0x89
		&& bytes[1] == 'P'
		&& bytes[2] == 'N'
		&& bytes[3] == 'G';
}

[[nodiscard]] std::vector<Mp4Box> ParseMp4Boxes(
		const QByteArray &buf,
		qint64 start,
		qint64 end) {
	auto boxes = std::vector<Mp4Box>();
	auto pos = start;
	while (pos + 8 <= end) {
		auto size = qint64(ReadU32(buf, pos));
		qint64 headerLen = 8;
		if (size == 1) {
			if (pos + 16 > end) {
				break;
			}
			size = qint64(ReadU64(buf, pos + 8));
			headerLen = 16;
		} else if (size == 0) {
			size = end - pos;
		}
		if (size < headerLen || pos + size > end) {
			break;
		}
		boxes.push_back(Mp4Box{
			.type = buf.mid(pos + 4, 4),
			.start = pos,
			.contentStart = pos + headerLen,
			.end = pos + size,
		});
		pos += size;
	}
	return boxes;
}

[[nodiscard]] QByteArray WrapMp4Box(
		const QByteArray &type4,
		const QByteArray &body) {
	auto out = QByteArray();
	out.reserve(8 + body.size());
	AppendU32(out, uint32_t(8 + body.size()));
	out.append(type4.constData(), 4);
	out.append(body);
	return out;
}

[[nodiscard]] QByteArray BuildMp4TextAtom(
		const QByteArray &atomType4,
		const QString &value) {
	const auto utf8 = value.toUtf8();
	auto dataBody = QByteArray();
	dataBody.reserve(8 + utf8.size());
	AppendU32(dataBody, 1); // UTF-8
	AppendU32(dataBody, 0); // locale
	dataBody.append(utf8);
	return WrapMp4Box(atomType4, WrapMp4Box(QByteArrayLiteral("data"), dataBody));
}

[[nodiscard]] QByteArray BuildMp4CoverAtom(const QByteArray &imageBytes) {
	const auto dataType = IsPngBytes(imageBytes) ? 14u : 13u; // 13=JPEG, 14=PNG
	auto dataBody = QByteArray();
	dataBody.reserve(8 + imageBytes.size());
	AppendU32(dataBody, dataType);
	AppendU32(dataBody, 0);
	dataBody.append(imageBytes);
	return WrapMp4Box(
		QByteArrayLiteral("covr"),
		WrapMp4Box(QByteArrayLiteral("data"), dataBody));
}

[[nodiscard]] QByteArray BuildMp4UdtaBox(const AudioTagData &tags) {
	auto ilstBody = QByteArray();
	const auto title = tags.title.trimmed();
	const auto artist = tags.artist.trimmed();
	const auto album = tags.album.trimmed();
	if (!title.isEmpty()) {
		ilstBody.append(BuildMp4TextAtom(QByteArray("\xA9""nam", 4), title));
	}
	if (!artist.isEmpty()) {
		ilstBody.append(BuildMp4TextAtom(QByteArray("\xA9""ART", 4), artist));
	}
	if (!album.isEmpty()) {
		ilstBody.append(BuildMp4TextAtom(QByteArray("\xA9""alb", 4), album));
	}
	if (tags.coverBytes.size() > 16) {
		ilstBody.append(BuildMp4CoverAtom(tags.coverBytes));
	}
	if (ilstBody.isEmpty()) {
		return QByteArray();
	}

	const auto ilst = WrapMp4Box(QByteArrayLiteral("ilst"), ilstBody);

	auto hdlrBody = QByteArray(8, '\0');
	hdlrBody.append("mdir", 4);
	hdlrBody.append("appl", 4);
	hdlrBody.append(QByteArray(9, '\0'));
	const auto hdlr = WrapMp4Box(QByteArrayLiteral("hdlr"), hdlrBody);

	auto metaBody = QByteArray(4, '\0'); // FullBox version+flags
	metaBody.append(hdlr);
	metaBody.append(ilst);
	const auto meta = WrapMp4Box(QByteArrayLiteral("meta"), metaBody);
	return WrapMp4Box(QByteArrayLiteral("udta"), meta);
}

[[nodiscard]] bool IsMp4ContainerBox(const QByteArray &type) {
	return type == "trak"
		|| type == "mdia"
		|| type == "minf"
		|| type == "stbl"
		|| type == "edts";
}

void ShiftMp4ChunkOffsets(
		QByteArray &buf,
		qint64 start,
		qint64 end,
		qint64 delta) {
	auto pos = start;
	while (pos + 8 <= end) {
		auto size = qint64(ReadU32(buf, pos));
		qint64 headerLen = 8;
		if (size == 1) {
			if (pos + 16 > end) {
				break;
			}
			size = qint64(ReadU64(buf, pos + 8));
			headerLen = 16;
		} else if (size == 0) {
			size = end - pos;
		}
		if (size < headerLen || pos + size > end) {
			break;
		}
		const auto type = buf.mid(pos + 4, 4);
		const auto contentStart = pos + headerLen;
		const auto boxEnd = pos + size;
		if (type == "stco") {
			if (contentStart + 8 <= boxEnd) {
				const auto count = ReadU32(buf, contentStart + 4);
				auto entryPos = contentStart + 8;
				for (uint32_t i = 0; i < count && entryPos + 4 <= boxEnd; ++i) {
					const auto shifted = qint64(ReadU32(buf, entryPos)) + delta;
					PutU32(buf, entryPos, uint32_t(shifted));
					entryPos += 4;
				}
			}
		} else if (type == "co64") {
			if (contentStart + 8 <= boxEnd) {
				const auto count = ReadU32(buf, contentStart + 4);
				auto entryPos = contentStart + 8;
				for (uint32_t i = 0; i < count && entryPos + 8 <= boxEnd; ++i) {
					const auto shifted = qint64(ReadU64(buf, entryPos)) + delta;
					PutU64(buf, entryPos, uint64_t(shifted));
					entryPos += 8;
				}
			}
		} else if (IsMp4ContainerBox(type)) {
			ShiftMp4ChunkOffsets(buf, contentStart, boxEnd, delta);
		}
		pos = boxEnd;
	}
}

[[nodiscard]] QByteArray BuildId3TextFrame(
		const QByteArray &id4,
		const QString &text) {
	// UTF-16LE with BOM (encoding = 1, ID3v2.3 standard).
	const auto utf16 = text.utf16();
	const auto len = text.size();
	auto payload = QByteArray();
	payload.reserve(1 + 2 + len * 2);
	payload.append(char(1)); // UTF-16 with BOM
	payload.append(char(0xFF));
	payload.append(char(0xFE));
	for (auto i = 0; i != len; ++i) {
		const auto ch = uint16_t(utf16[i]);
		payload.append(char(ch & 0xFF));
		payload.append(char((ch >> 8) & 0xFF));
	}
	auto frame = QByteArray();
	frame.reserve(10 + payload.size());
	frame.append(id4.constData(), 4);
	AppendU32(frame, uint32_t(payload.size()));
	frame.append(char(0));
	frame.append(char(0));
	frame.append(payload);
	return frame;
}

[[nodiscard]] QByteArray BuildId3ApicFrame(const QByteArray &imageBytes) {
	const auto mime = IsPngBytes(imageBytes)
		? QByteArrayLiteral("image/png")
		: QByteArrayLiteral("image/jpeg");
	const auto payloadLen = 1 + mime.size() + 1 + 1 + 1 + imageBytes.size();
	auto frame = QByteArray();
	frame.reserve(10 + payloadLen);
	frame.append("APIC", 4);
	AppendU32(frame, uint32_t(payloadLen));
	frame.append(char(0));
	frame.append(char(0));
	frame.append(char(0)); // ISO-8859-1 encoding
	frame.append(mime);
	frame.append(char(0)); // null-terminated mime
	frame.append(char(3)); // front cover
	frame.append(char(0)); // empty description
	frame.append(imageBytes);
	return frame;
}

[[nodiscard]] bool AtomicMoveReplace(
		const QString &sourcePath,
		const QString &targetPath) {
#ifdef Q_OS_WIN
	const auto srcW = QDir::toNativeSeparators(sourcePath).toStdWString();
	const auto dstW = QDir::toNativeSeparators(targetPath).toStdWString();
	return MoveFileExW(
		srcW.c_str(),
		dstW.c_str(),
		MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
	if (QFile::exists(targetPath)) {
		QFile::remove(targetPath);
	}
	return QFile::rename(sourcePath, targetPath);
#endif
}

[[nodiscard]] bool AtomicWriteBytes(
		const QString &targetPath,
		const QByteArray &bytes) {
	const auto info = QFileInfo(targetPath);
	const auto tmpPath = info.absolutePath()
		+ QLatin1Char('/')
		+ QLatin1Char('.')
		+ info.fileName()
		+ QLatin1String(".mztagtmp");
	{
		QFile tmp(tmpPath);
		if (!tmp.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			return false;
		}
		const auto written = tmp.write(bytes);
		if (written != bytes.size() || !tmp.flush()) {
			tmp.close();
			QFile::remove(tmpPath);
			return false;
		}
		tmp.close();
	}
	if (QFileInfo(tmpPath).size() != bytes.size()) {
		QFile::remove(tmpPath);
		return false;
	}
	if (!AtomicMoveReplace(tmpPath, targetPath)) {
		QFile::remove(tmpPath);
		return false;
	}
	return true;
}

[[nodiscard]] QString NormalizePathKey(const QString &path) {
	const auto clean = QDir::cleanPath(QDir::fromNativeSeparators(path.trimmed()));
#ifdef Q_OS_WIN
	return clean.toLower();
#else
	return clean;
#endif
}

[[nodiscard]] bool IsWindowsReservedName(const QString &name) {
	const auto dot = name.indexOf(QLatin1Char('.'));
	const auto stem = (dot >= 0 ? name.left(dot) : name).trimmed().toUpper();
	if (stem == QLatin1String("CON")
		|| stem == QLatin1String("PRN")
		|| stem == QLatin1String("AUX")
		|| stem == QLatin1String("NUL")) {
		return true;
	}
	if (stem.size() == 4
		&& (stem.startsWith(QLatin1String("COM"))
			|| stem.startsWith(QLatin1String("LPT")))) {
		const auto digit = stem.at(3);
		return digit >= QLatin1Char('1') && digit <= QLatin1Char('9');
	}
	return false;
}

} // namespace

QByteArray InjectMp4Tags(const QByteArray &data, const AudioTagData &tags) {
	if (data.size() < 16) {
		return QByteArray();
	}
	const auto topBoxes = ParseMp4Boxes(data, 0, data.size());
	auto moovIdx = -1;
	auto mdatIdx = -1;
	for (auto i = 0; i != int(topBoxes.size()); ++i) {
		if (topBoxes[i].type == "moov" && moovIdx < 0) {
			moovIdx = i;
		}
		if (topBoxes[i].type == "mdat" && mdatIdx < 0) {
			mdatIdx = i;
		}
	}
	if (moovIdx < 0) {
		return QByteArray();
	}

	const auto udta = BuildMp4UdtaBox(tags);
	if (udta.isEmpty()) {
		return QByteArray();
	}

	const auto &moov = topBoxes[moovIdx];
	auto moovBody = QByteArray();
	const auto children = ParseMp4Boxes(data, moov.contentStart, moov.end);
	for (const auto &child : children) {
		if (child.type == "udta") {
			continue;
		}
		moovBody.append(data.constData() + child.start, child.end - child.start);
	}
	moovBody.append(udta);
	auto newMoov = WrapMp4Box(QByteArrayLiteral("moov"), moovBody);

	const auto delta = qint64(newMoov.size()) - (moov.end - moov.start);
	if (mdatIdx >= 0 && moovIdx < mdatIdx && delta != 0) {
		ShiftMp4ChunkOffsets(newMoov, 8, newMoov.size(), delta);
	}

	auto out = QByteArray();
	out.reserve(data.size() + std::max<qint64>(0, delta));
	for (auto i = 0; i != int(topBoxes.size()); ++i) {
		if (i == moovIdx) {
			out.append(newMoov);
		} else {
			const auto &box = topBoxes[i];
			out.append(data.constData() + box.start, box.end - box.start);
		}
	}
	return out;
}

QByteArray InjectMp3Tags(const QByteArray &data, const AudioTagData &tags) {
	if (data.size() < 16) {
		return QByteArray();
	}
	const auto replaceTitle = !tags.title.trimmed().isEmpty();
	const auto replaceArtist = !tags.artist.trimmed().isEmpty();
	const auto replaceAlbum = !tags.album.trimmed().isEmpty();
	const auto replaceCover = tags.coverBytes.size() > 16;
	if (!replaceTitle && !replaceArtist && !replaceAlbum && !replaceCover) {
		return QByteArray();
	}

	qint64 audioOffset = 0;
	auto keptFrames = std::vector<QByteArray>();
	if (data.size() >= 10
		&& data[0] == 'I'
		&& data[1] == 'D'
		&& data[2] == '3') {
		const auto version = static_cast<unsigned char>(data[3]);
		const auto flags = static_cast<unsigned char>(data[5]);
		const auto tagSize = qint64(DecodeSynchsafe(data, 6));
		const auto tagEnd = std::min<qint64>(data.size(), 10 + tagSize);
		audioOffset = tagEnd;
		if ((version == 3 || version == 4) && (flags & 0x80) == 0) {
			qint64 pos = 10;
			if ((flags & 0x40) != 0 && pos + 4 <= tagEnd) {
				const auto extSize = (version == 4)
					? qint64(DecodeSynchsafe(data, pos))
					: qint64(ReadU32(data, pos));
				pos += std::max<qint64>(4, extSize);
			}
			while (pos + 10 <= tagEnd) {
				if (data[pos] == '\0') {
					break;
				}
				const auto frameId = data.mid(pos, 4);
				const auto frameSize = (version == 4)
					? qint64(DecodeSynchsafe(data, pos + 4))
					: qint64(ReadU32(data, pos + 4));
				if (frameSize <= 0 || pos + 10 + frameSize > tagEnd) {
					break;
				}
				const auto skip = (replaceTitle && frameId == "TIT2")
					|| (replaceArtist && frameId == "TPE1")
					|| (replaceAlbum && frameId == "TALB")
					|| (replaceCover && frameId == "APIC");
				if (!skip && version == 3) {
					keptFrames.push_back(data.mid(pos, 10 + frameSize));
				}
				pos += 10 + frameSize;
			}
		}
	}

	auto frames = QByteArray();
	for (const auto &kept : keptFrames) {
		frames.append(kept);
	}
	if (replaceTitle) {
		frames.append(BuildId3TextFrame(
			QByteArrayLiteral("TIT2"),
			tags.title.trimmed()));
	}
	if (replaceArtist) {
		frames.append(BuildId3TextFrame(
			QByteArrayLiteral("TPE1"),
			tags.artist.trimmed()));
	}
	if (replaceAlbum) {
		frames.append(BuildId3TextFrame(
			QByteArrayLiteral("TALB"),
			tags.album.trimmed()));
	}
	if (replaceCover) {
		frames.append(BuildId3ApicFrame(tags.coverBytes));
	}

	auto out = QByteArray();
	out.reserve(10 + frames.size() + (data.size() - audioOffset));
	out.append("ID3", 3);
	out.append(char(3)); // ID3v2.3
	out.append(char(0));
	out.append(char(0));
	AppendSynchsafe(out, uint32_t(frames.size()));
	out.append(frames);
	out.append(data.constData() + audioOffset, data.size() - audioOffset);
	return out;
}

bool WriteAudioTagsToFile(const QString &filePath, const AudioTagData &tags) {
	const auto lower = filePath.toLower();
	const auto isMp4 = lower.endsWith(QLatin1String(".m4a"))
		|| lower.endsWith(QLatin1String(".mp4"));
	const auto isMp3 = lower.endsWith(QLatin1String(".mp3"));
	if (!isMp4 && !isMp3) {
		return false;
	}
	QFile f(filePath);
	if (!f.open(QIODevice::ReadOnly)) {
		return false;
	}
	const auto data = f.readAll();
	f.close();
	if (data.size() < 16) {
		return false;
	}
	const auto updated = isMp4
		? InjectMp4Tags(data, tags)
		: InjectMp3Tags(data, tags);
	if (updated.isEmpty()) {
		return false;
	}
	return AtomicWriteBytes(filePath, updated);
}

QString SanitizeDownloadBaseName(
		const QString &artist,
		const QString &title) {
	const auto cleanPart = [](const QString &raw) {
		auto out = QString();
		out.reserve(raw.size());
		for (const auto ch : raw) {
			const auto code = ch.unicode();
			if (code < 0x20 || code == 0x7F) {
				out.append(QLatin1Char(' '));
				continue;
			}
			switch (code) {
			case '<':
			case '>':
			case ':':
			case '"':
			case '/':
			case '\\':
			case '|':
			case '?':
			case '*':
				out.append(QLatin1Char(' '));
				break;
			default:
				out.append(ch);
				break;
			}
		}
		static const auto kSpaces = QRegularExpression(QStringLiteral("\\s+"));
		out = out.trimmed().replace(kSpaces, QStringLiteral(" "));
		return out;
	};

	const auto a = cleanPart(artist);
	const auto t = cleanPart(title);
	auto base = (!a.isEmpty() && !t.isEmpty())
		? (a + QLatin1String(" - ") + t)
		: (!t.isEmpty() ? t : a);
	while (!base.isEmpty()
		&& (base.startsWith(QLatin1Char('.'))
			|| base.startsWith(QLatin1Char(' ')))) {
		base.remove(0, 1);
	}
	while (!base.isEmpty()
		&& (base.endsWith(QLatin1Char('.'))
			|| base.endsWith(QLatin1Char(' ')))) {
		base.chop(1);
	}
	if (base.size() > kMaxBaseNameChars) {
		base = base.left(kMaxBaseNameChars).trimmed();
		while (!base.isEmpty() && base.endsWith(QLatin1Char('.'))) {
			base.chop(1);
		}
	}
	if (base.isEmpty()) {
		base = QStringLiteral("track");
	}
	if (IsWindowsReservedName(base)) {
		base += QLatin1Char('_');
	}
	return base;
}

QString BuildUniqueDownloadPath(
		const QString &folder,
		const QString &artist,
		const QString &title,
		const QString &ext,
		const QString &videoId,
		const std::map<QString, DownloadedRecord> &knownByVideoId) {
	const auto cleanExt = ext.trimmed().toLower().startsWith(QLatin1Char('.'))
		? ext.trimmed().toLower().mid(1)
		: ext.trimmed().toLower();
	const auto safeExt = cleanExt.isEmpty() ? QStringLiteral("m4a") : cleanExt;
	const auto base = SanitizeDownloadBaseName(artist, title);
	const auto dir = QDir::cleanPath(QDir::fromNativeSeparators(folder));

	auto claimedByOther = [&](const QString &candidate) {
		const auto key = NormalizePathKey(candidate);
		for (const auto &[id, rec] : knownByVideoId) {
			if (id != videoId && NormalizePathKey(rec.filePath) == key) {
				return true;
			}
		}
		if (QFileInfo::exists(candidate)) {
			// Check if this exact path belongs to the same videoId.
			const auto it = knownByVideoId.find(videoId);
			if (it == knownByVideoId.end()
				|| NormalizePathKey(it->second.filePath) != key) {
				return true;
			}
		}
		return false;
	};

	const auto first = dir + QLatin1Char('/') + base + QLatin1Char('.') + safeExt;
	if (!claimedByOther(first)) {
		return first;
	}
	for (auto n = 2; n < 1000; ++n) {
		const auto candidate = dir
			+ QLatin1Char('/')
			+ base
			+ QStringLiteral(" (%1).").arg(n)
			+ safeExt;
		if (!claimedByOther(candidate)) {
			return candidate;
		}
	}
	return dir
		+ QLatin1Char('/')
		+ base
		+ QLatin1Char('_')
		+ videoId
		+ QLatin1Char('.')
		+ safeExt;
}

bool FinalizeAtomicDownload(
		const QString &partPath,
		const QString &finalPath,
		qint64 expectedBytes,
		const AudioTagData &tags,
		QString *errorOut) {
	const auto fail = [&](const QString &msg) {
		QFile::remove(partPath);
		if (errorOut) {
			*errorOut = msg;
		}
		return false;
	};

	const auto info = QFileInfo(partPath);
	if (!info.exists() || !info.isFile()) {
		return fail(QStringLiteral("Temporary file is missing"));
	}
	const auto actualSize = info.size();
	if (actualSize <= 0) {
		return fail(QStringLiteral("Downloaded file is empty"));
	}
	if (expectedBytes > 0 && actualSize != expectedBytes) {
		return fail(QStringLiteral("Incomplete download (%1 / %2 bytes)")
			.arg(actualSize)
			.arg(expectedBytes));
	}

	const auto finalLower = finalPath.toLower();
	if (finalLower.endsWith(QLatin1String(".m4a"))
		|| finalLower.endsWith(QLatin1String(".mp4"))
		|| finalLower.endsWith(QLatin1String(".mp3"))) {
		QFile f(partPath);
		if (f.open(QIODevice::ReadOnly)) {
			const auto raw = f.readAll();
			f.close();
			const auto tagged = finalLower.endsWith(QLatin1String(".mp3"))
				? InjectMp3Tags(raw, tags)
				: InjectMp4Tags(raw, tags);
			if (!tagged.isEmpty()) {
				if (!AtomicWriteBytes(partPath, tagged)) {
					return fail(QStringLiteral("Failed to embed tags"));
				}
			}
		}
	}

	const auto parentDir = QFileInfo(finalPath).absolutePath();
	if (!QDir().mkpath(parentDir)) {
		return fail(QStringLiteral("Cannot create target folder"));
	}
	if (!AtomicMoveReplace(partPath, finalPath)) {
		return fail(QStringLiteral("Failed to save final file"));
	}
	return true;
}

void DownloadsRegistry::registerRecord(const DownloadedRecord &record) {
	if (record.videoId.isEmpty() || record.filePath.isEmpty()) {
		return;
	}
	_byVideoId[record.videoId] = record;
}

bool DownloadsRegistry::unregisterVideoId(const QString &videoId) {
	return _byVideoId.erase(videoId) > 0;
}

bool DownloadsRegistry::unregisterFilePath(const QString &filePath) {
	const auto key = NormalizePathKey(filePath);
	for (auto it = _byVideoId.begin(); it != _byVideoId.end(); ++it) {
		if (NormalizePathKey(it->second.filePath) == key) {
			_byVideoId.erase(it);
			return true;
		}
	}
	return false;
}

QString DownloadsRegistry::findPath(
		const QString &videoId,
		bool checkDisk) const {
	const auto it = _byVideoId.find(videoId);
	if (it == _byVideoId.end()) {
		return QString();
	}
	if (checkDisk) {
		const auto info = QFileInfo(it->second.filePath);
		if (!info.exists() || !info.isFile() || info.size() <= 0) {
			return QString();
		}
	}
	return it->second.filePath;
}

QString DownloadsRegistry::findVideoIdByPath(const QString &filePath) const {
	const auto key = NormalizePathKey(filePath);
	for (const auto &[id, rec] : _byVideoId) {
		if (NormalizePathKey(rec.filePath) == key) {
			return id;
		}
	}
	return QString();
}

std::optional<DownloadedRecord> DownloadsRegistry::findRecord(
		const QString &videoId) const {
	const auto it = _byVideoId.find(videoId);
	if (it == _byVideoId.end()) {
		return std::nullopt;
	}
	return it->second;
}

QByteArray DownloadsRegistry::serialize() const {
	auto items = QJsonObject();
	for (const auto &[id, rec] : _byVideoId) {
		auto obj = QJsonObject();
		obj.insert(QStringLiteral("path"), rec.filePath);
		obj.insert(QStringLiteral("title"), rec.title);
		obj.insert(QStringLiteral("artist"), rec.artist);
		obj.insert(QStringLiteral("album"), rec.album);
		obj.insert(QStringLiteral("duration"), rec.durationSec);
		obj.insert(QStringLiteral("addedAt"), double(rec.addedAtMs));
		items.insert(id, obj);
	}
	auto root = QJsonObject();
	root.insert(QStringLiteral("version"), kRegistryVersion);
	root.insert(QStringLiteral("items"), items);
	return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

void DownloadsRegistry::parse(const QByteArray &json) {
	_byVideoId.clear();
	if (json.isEmpty()) {
		return;
	}
	const auto doc = QJsonDocument::fromJson(json);
	if (!doc.isObject()) {
		return;
	}
	const auto items = doc.object().value(QStringLiteral("items")).toObject();
	for (auto it = items.begin(); it != items.end(); ++it) {
		const auto id = it.key().trimmed();
		const auto obj = it.value().toObject();
		const auto path = obj.value(QStringLiteral("path")).toString().trimmed();
		if (id.isEmpty() || path.isEmpty()) {
			continue;
		}
		_byVideoId[id] = DownloadedRecord{
			.videoId = id,
			.filePath = path,
			.title = obj.value(QStringLiteral("title")).toString(),
			.artist = obj.value(QStringLiteral("artist")).toString(),
			.album = obj.value(QStringLiteral("album")).toString(),
			.durationSec = obj.value(QStringLiteral("duration")).toInt(),
			.addedAtMs = qint64(obj.value(QStringLiteral("addedAt")).toDouble()),
		};
	}
}

void DownloadsRegistry::clear() {
	_byVideoId.clear();
}

} // namespace MZGram::Player
