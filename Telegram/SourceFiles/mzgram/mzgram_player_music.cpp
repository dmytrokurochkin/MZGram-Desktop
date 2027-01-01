/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_player_music.h"

#include "core/application.h"
#include "core/file_utilities.h"
#include "data/data_chat.h"
#include "data/data_document.h"
#include "data/data_download_manager.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_search_controller.h"
#include "data/data_session.h"
#include "data/data_sparse_ids.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "info/profile/info_profile_values.h"
#include "main/main_session.h"
#include "media/player/media_player_instance.h"
#include "mzgram/mzgram_lang.h"
#include "mzgram/mzgram_material.h"
#include "mzgram/mzgram_options.h"
#include "mzgram/mzgram_player_controls.h"
#include "mzgram/mzgram_player_downloads.h"
#include "mzgram/mzgram_player_engine.h"
#include "mzgram/mzgram_player_ffmpeg.h"
#include "mzgram/mzgram_player_library.h"
#include "mzgram/mzgram_player_stats.h"
#include "mzgram/mzgram_player_widgets.h"
#include "mzgram/mzgram_player_youtube.h"
#include "storage/storage_shared_media.h"
#include "ui/boxes/confirm_box.h"
#include "ui/effects/ripple_animation.h"
#include "ui/empty_userpic.h"
#include "ui/painter.h"
#include "ui/text/text_options.h"
#include "ui/ui_utility.h"
#include "ui/userpic_view.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/scroll_area.h"
#include "ui/widgets/tooltip.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_media_player.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_mzgram_material.h"
#include "styles/style_mzgram_player.h"
#include "styles/style_widgets.h"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QMimeData>
#include <QtCore/QStandardPaths>
#include <QtCore/QUrl>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtWidgets/QFileDialog>

namespace MZGram::Player {
namespace {

constexpr auto kSearchPlaceholderOpacity = 0.68;
constexpr auto kMusic = Storage::SharedMediaType::MusicFile;
constexpr auto kSearchTimeout = crl::time(220);
constexpr auto kPeersLimit = 12;
constexpr auto kPeersFromPages = 3;

[[nodiscard]] AudioMsgId TrackFromItem(HistoryItem *item) {
	const auto media = item ? item->media() : nullptr;
	const auto document = media ? media->document() : nullptr;
	return (document && document->isSong() && !media->ttlSeconds())
		? AudioMsgId(document, item->fullId())
		: AudioMsgId();
}

[[nodiscard]] QString SortLabel(LibrarySort sort) {
	switch (sort) {
	case LibrarySort::Title: return TrNow("player_sort_title");
	case LibrarySort::Artist: return TrNow("player_sort_artist");
	case LibrarySort::Album: return TrNow("player_sort_album");
	case LibrarySort::Newest: return TrNow("player_sort_newest");
	case LibrarySort::Duration: return TrNow("player_sort_duration");
	}
	return TrNow("player_sort_title");
}

[[nodiscard]] QString SearchSourceLabel(SearchSource source) {
	switch (source) {
	case SearchSource::All: return TrNow("player_source_all");
	case SearchSource::Local: return TrNow("player_source_local");
	case SearchSource::Telegram: return TrNow("player_source_telegram");
	case SearchSource::YouTube: return TrNow("player_source_youtube");
	}
	return TrNow("player_source_all");
}

[[nodiscard]] QString FormatSummaryLine(int count, qint64 totalMs) {
	const auto countText = TrNow("player_tracks_count").arg(count);
	const auto totalSec = totalMs / 1000;
	if (totalSec <= 0) {
		return countText;
	}
	const auto mins = std::max<qint64>(1, (totalSec + 30) / 60);
	const auto timeText = (mins >= 60)
		? TrNow("player_duration_hm").arg(mins / 60).arg(mins % 60)
		: TrNow("player_duration_m").arg(mins);
	return JoinWithDot(countText, timeText);
}

[[nodiscard]] QColor SearchFieldBg() {
	return Material::Enabled()
		? Material::Color(Material::Colors().surfaceHigh)
		: st::windowBgOver->c;
}

} // namespace

// Tonal M3 pill / circular icon button used in Music action bar, sub-tabs, and top actions.
class Music::ActionPill final : public Ui::RippleButton {
public:
	enum class Tone {
		Accent,
		Primary,
		Tonal,
		Surface,
		Subtle,
	};

	ActionPill(
		QWidget *parent,
		const QString &text,
		const style::icon *icon = nullptr,
		Tone tone = Tone::Tonal)
	: RippleButton(parent, st::defaultRippleAnimation)
	, _text(text)
	, _icon(icon)
	, _tone(tone) {
		setAccessibleName(text);
		updateSize();
	}

	ActionPill(
		QWidget *parent,
		const QString &text,
		Glyph glyph,
		Tone tone = Tone::Tonal)
	: RippleButton(parent, st::defaultRippleAnimation)
	, _text(text)
	, _glyph(glyph)
	, _tone(tone) {
		setAccessibleName(text);
		updateSize();
	}

	void setText(const QString &text) {
		if (_text != text) {
			_text = text;
			setAccessibleName(text);
			updateSize();
			update();
		}
	}
	void setSelected(bool selected) {
		if (_selected != selected) {
			_selected = selected;
			update();
		}
	}
	void setTone(Tone tone) {
		if (_tone != tone) {
			_tone = tone;
			update();
		}
	}

private:
	void updateSize() {
		const auto h = st::mzMusicSearchHeight - st::mzPlayerControlsSkip;
		const auto hasGraphic = (_icon != nullptr) || _glyph.has_value();
		if (_text.isEmpty()) {
			resize(h, h);
			return;
		}
		const auto padX = st::mzPlayerSegmentPadding;
		const auto iconW = _icon
			? _icon->width()
			: _glyph
			? style::ConvertScale(18)
			: 0;
		const auto gap = (hasGraphic && !_text.isEmpty())
			? st::mzPlayerSegmentSkip
			: 0;
		const auto textW = st::semiboldFont->width(_text);
		resize(std::max(h, padX * 2 + iconW + gap + textW), h);
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto radius = height() / 2.;
		const auto active = (_tone == Tone::Primary) || _selected;
		QColor bg;
		QColor fg;
		if (Material::Enabled()) {
			const auto &c = Material::Colors();
			if (_tone == Tone::Accent) {
				bg = Material::Color(c.primary);
				fg = Material::Color(c.onPrimary);
			} else if (active) {
				bg = Material::Color(c.primaryContainer);
				fg = Material::Color(c.onPrimaryContainer);
			} else if (_tone == Tone::Tonal) {
				bg = Material::Color(c.secondaryContainer);
				fg = Material::Color(c.onSecondaryContainer);
			} else if (_tone == Tone::Surface) {
				bg = Material::Color(c.surfaceContainer);
				fg = Material::Color(c.onSurfaceVariant);
			} else {
				bg = isOver()
					? Material::Color(c.surfaceHigh)
					: Qt::transparent;
				fg = Material::Color(c.onSurfaceVariant);
			}
			if (isOver() && bg.alpha() > 0) {
				bg = anim::color(bg, fg, 0.08);
			}
		} else {
			if (_tone == Tone::Accent || active) {
				bg = isOver() ? st::activeButtonBgOver->c : st::activeButtonBg->c;
				fg = st::activeButtonFg->c;
			} else if (_tone == Tone::Tonal || _tone == Tone::Surface) {
				bg = isOver() ? st::lightButtonBgOver->c : st::windowBgOver->c;
				fg = st::windowFg->c;
			} else {
				bg = isOver() ? st::windowBgOver->c : Qt::transparent;
				fg = st::windowSubTextFg->c;
			}
		}
		if (bg.alpha() > 0) {
			p.setPen(Qt::NoPen);
			p.setBrush(bg);
			p.drawRoundedRect(rect(), radius, radius);
		}
		paintRipple(p, 0, 0);

		const auto glyphSide = style::ConvertScale(18);
		const auto iconW = _icon
			? _icon->width()
			: _glyph
			? glyphSide
			: 0;
		const auto gap = (iconW > 0 && !_text.isEmpty())
			? st::mzPlayerSegmentSkip
			: 0;
		const auto textW = _text.isEmpty()
			? 0
			: st::semiboldFont->width(_text);
		const auto totalW = iconW + gap + textW;
		auto x = (width() - totalW) / 2;
		if (_icon) {
			_icon->paint(
				p,
				x,
				(height() - _icon->height()) / 2,
				width(),
				fg);
			x += iconW + gap;
		} else if (_glyph) {
			PaintGlyph(
				p,
				*_glyph,
				QRectF(x, (height() - glyphSide) / 2., glyphSide, glyphSide),
				fg);
			x += iconW + gap;
		}
		if (!_text.isEmpty()) {
			p.setFont(st::semiboldFont);
			p.setPen(fg);
			p.drawText(
				QRect(x, 0, textW + 2, height()),
				_text,
				style::al_left | Qt::AlignVCenter);
		}
	}

	QImage prepareRippleMask() const override {
		return Ui::RippleAnimation::RoundRectMask(size(), height() / 2);
	}

	QString _text;
	const style::icon *_icon = nullptr;
	std::optional<Glyph> _glyph;
	Tone _tone = Tone::Tonal;
	bool _selected = false;

};

// Left rail navigation item.
class Music::RailButton final : public Ui::RippleButton {
public:
	RailButton(
		QWidget *parent,
		const style::icon &icon,
		const char *key,
		bool accent)
	: RippleButton(parent, st::defaultRippleAnimation)
	, _icon(icon)
	, _text(TrNow(key))
	, _accent(accent) {
		setAccessibleName(_text);
		Ui::InstallTooltip(this, [=] {
			return _compact ? _text : QString();
		});
	}

	void setSelected(bool selected) {
		if (_selected != selected) {
			_selected = selected;
			update();
		}
	}
	void setCompact(bool compact) {
		if (_compact != compact) {
			_compact = compact;
			update();
		}
	}

private:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		if (_selected || isOver()) {
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			if (Material::Enabled()) {
				const auto &c = Material::Colors();
				p.setBrush(_selected
					? Material::Color(c.secondaryContainer)
					: Material::Color(c.surfaceHigh));
			} else {
				p.setBrush(_selected
					? st::lightButtonBgOver
					: st::windowBgOver);
			}
			p.drawRoundedRect(
				rect(),
				st::mzPlayerRadius,
				st::mzPlayerRadius);
		}
		paintRipple(p, 0, 0);
		if (_compact) {
			_icon.paintInCenter(p, rect());
			return;
		}
		const auto left = st::mzMusicRailIconLeft;
		_icon.paint(p, left, (height() - _icon.height()) / 2, width());
		const auto &font = _selected ? st::semiboldFont : st::normalFont;
		const auto textLeft = left
			+ _icon.width()
			+ st::mzMusicRailIconSkip;
		const auto available = width() - textLeft - left;
		p.setFont(font);
		p.setPen(_accent ? st::windowActiveTextFg : st::windowFg);
		p.drawText(
			style::rtlrect(textLeft, 0, available, height(), width()),
			font->elided(_text, available),
			style::RightToLeft()
				? (Qt::AlignRight | Qt::AlignVCenter)
				: (Qt::AlignLeft | Qt::AlignVCenter));
	}
	QImage prepareRippleMask() const override {
		return Ui::RippleAnimation::RoundRectMask(
			size(),
			st::mzPlayerRadius);
	}

	const style::icon &_icon;
	const QString _text;
	const bool _accent = false;
	bool _selected = false;
	bool _compact = false;

};

// Responsive grid of album cards with cover art, title and artist below.
class Music::AlbumGrid final : public Ui::RpWidget {
public:
	AlbumGrid(QWidget *parent, Fn<void(const MusicGroup&)> open)
	: RpWidget(parent)
	, _open(std::move(open))
	, _covers([=] { update(); }) {
		setMouseTracking(true);
	}

	void setAlbums(std::vector<MusicGroup> albums) {
		_albums = std::move(albums);
		_hovered = -1;
		_pressed = -1;
		if (width() > 0) {
			resizeToWidth(width());
		}
		update();
	}

protected:
	int resizeGetHeight(int newWidth) override {
		const auto skip = st::mzPlayerRowSkip;
		_columns = GridColumns(newWidth, st::mzMusicCellWidth - 20, skip);
		_cellWidth = std::max(
			(newWidth - (_columns - 1) * skip) / _columns,
			1);
		_coverSide = std::max(_cellWidth - 2 * st::mzPlayerRowPadding, 48);
		_cellHeight = st::mzPlayerRowPadding
			+ _coverSide
			+ st::mzPlayerRowPadding
			+ st::semiboldFont->height
			+ st::mzPlayerSmallFont->height
			+ st::mzPlayerRowPadding;
		const auto rows = GridRows(int(_albums.size()), _columns);
		return rows ? (rows * (_cellHeight + skip) - skip) : 0;
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		const auto pad = st::mzPlayerRowPadding;
		for (auto i = 0; i < int(_albums.size()); ++i) {
			const auto rect = cellRect(i);
			if (!rect.intersects(e->rect())) {
				continue;
			}
			const auto &album = _albums[i];
			{
				auto hq = PainterHighQualityEnabler(p);
				p.setPen(Qt::NoPen);
				if (Material::Enabled()) {
					const auto &c = Material::Colors();
					p.setBrush((i == _hovered)
						? Material::Color(c.surfaceHigh)
						: Material::Color(c.surfaceContainer));
				} else {
					p.setBrush((i == _hovered)
						? st::windowBgOver->c
						: st::windowBg->c);
				}
				p.drawRoundedRect(rect, st::mzMaterialRadiusLg, st::mzMaterialRadiusLg);
			}
			const auto coverRect = QRect(
				rect.x() + pad,
				rect.y() + pad,
				_coverSide,
				_coverSide);
			if (!album.coverTrackId.isEmpty()) {
				_covers.paintLocalCover(
					p,
					album.coverTrackId,
					coverRect,
					st::mzPlayerRowCoverRadius);
			} else if (!album.coverUrl.isEmpty()) {
				_covers.paintRemoteCover(
					p,
					album.coverUrl,
					coverRect,
					st::mzPlayerRowCoverRadius);
			} else {
				_covers.paintLocalCover(
					p,
					QString(),
					coverRect,
					st::mzPlayerRowCoverRadius);
			}
			const auto textTop = coverRect.bottom() + pad;
			const auto textW = rect.width() - 2 * pad;
			p.setFont(st::semiboldFont);
			p.setPen(st::windowFg);
			p.drawText(
				QRect(rect.x() + pad, textTop, textW, st::semiboldFont->height),
				st::semiboldFont->elided(album.title, textW),
				style::al_left | Qt::AlignVCenter);
			const auto sub = JoinWithDot(
				album.subtitle,
				TrNow("player_tracks_count").arg(int(album.tracks.size())));
			p.setFont(st::mzPlayerSmallFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRect(
					rect.x() + pad,
					textTop + st::semiboldFont->height,
					textW,
					st::mzPlayerSmallFont->height),
				st::mzPlayerSmallFont->elided(sub, textW),
				style::al_left | Qt::AlignVCenter);
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto idx = indexAt(e->pos());
		if (_hovered != idx) {
			_hovered = idx;
			setCursor((idx >= 0) ? style::cur_pointer : style::cur_default);
			update();
		}
	}
	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton) {
			_pressed = indexAt(e->pos());
		}
	}
	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		const auto pressed = std::exchange(_pressed, -1);
		const auto idx = indexAt(e->pos());
		if (idx >= 0 && idx == pressed && idx < int(_albums.size())) {
			_open(_albums[idx]);
		}
	}
	void leaveEventHook(QEvent *e) override {
		if (_hovered >= 0) {
			_hovered = -1;
			update();
		}
		RpWidget::leaveEventHook(e);
	}

private:
	[[nodiscard]] QRect cellRect(int index) const {
		const auto skip = st::mzPlayerRowSkip;
		const auto col = index % std::max(_columns, 1);
		const auto row = index / std::max(_columns, 1);
		return QRect(
			col * (_cellWidth + skip),
			row * (_cellHeight + skip),
			_cellWidth,
			_cellHeight);
	}
	[[nodiscard]] int indexAt(QPoint pos) const {
		for (auto i = 0; i < int(_albums.size()); ++i) {
			if (cellRect(i).contains(pos)) {
				return i;
			}
		}
		return -1;
	}

	const Fn<void(const MusicGroup&)> _open;
	CoverCache _covers;
	std::vector<MusicGroup> _albums;
	int _columns = 1;
	int _cellWidth = 180;
	int _cellHeight = 220;
	int _coverSide = 160;
	int _hovered = -1;
	int _pressed = -1;

};

// Virtualized row list for Playlists, Artists, and Folders.
class Music::GroupList final : public Ui::RpWidget {
public:
	struct Entry {
		QString key;
		QString title;
		QString subtitle;
		QString trailing;
		QString coverTrackId;
		QString coverUrl;
		const style::icon *icon = nullptr;
		bool removableFolder = false;
		bool customPlaylist = false;
	};

	GroupList(
		QWidget *parent,
		Fn<void(const Entry&)> open,
		Fn<void(const Entry&, QPoint)> contextMenu)
	: RpWidget(parent)
	, _open(std::move(open))
	, _contextMenu(std::move(contextMenu))
	, _covers([=] { update(); }) {
		setMouseTracking(true);
	}

	void setEntries(std::vector<Entry> entries) {
		_entries = std::move(entries);
		_hovered = _pressed = -1;
		if (width() > 0) {
			resizeToWidth(width());
		}
		update();
	}

protected:
	int resizeGetHeight(int newWidth) override {
		return int(_entries.size()) * st::mzPlayerRowHeight;
	}

	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		const auto rowH = st::mzPlayerRowHeight;
		const auto shown = VisibleRows(
			e->rect().top(),
			e->rect().bottom() + 1,
			rowH,
			int(_entries.size()));
		const auto pad = st::mzPlayerRowPadding;
		const auto cover = st::mzPlayerRowCover;
		const auto skip = st::mzPlayerRowSkip;
		const auto outerw = width();
		for (auto i = shown.from; i != shown.till; ++i) {
			const auto &entry = _entries[i];
			const auto y = i * rowH;
			if (i == _hovered) {
				auto hq = PainterHighQualityEnabler(p);
				p.setPen(Qt::NoPen);
				p.setBrush(st::windowBgOver);
				p.drawRoundedRect(
					QRect(0, y, outerw, rowH),
					st::mzPlayerRadius,
					st::mzPlayerRadius);
			}
			const auto iconRect = style::rtlrect(
				pad,
				y + (rowH - cover) / 2,
				cover,
				cover,
				outerw);
			if (!entry.coverTrackId.isEmpty()) {
				_covers.paintLocalCover(
					p,
					entry.coverTrackId,
					iconRect,
					st::mzPlayerCoverRadius);
			} else if (!entry.coverUrl.isEmpty()) {
				_covers.paintRemoteCover(
					p,
					entry.coverUrl,
					iconRect,
					st::mzPlayerCoverRadius);
			} else {
				auto hq = PainterHighQualityEnabler(p);
				p.setPen(Qt::NoPen);
				p.setBrush(Material::Enabled()
					? QBrush(Material::Color(Material::Colors().secondaryContainer))
					: st::lightButtonBgOver->b);
				p.drawRoundedRect(
					iconRect,
					st::mzPlayerCoverRadius,
					st::mzPlayerCoverRadius);
				if (entry.icon) {
					entry.icon->paintInCenter(
						p,
						iconRect,
						Material::Enabled()
							? Material::Color(Material::Colors().onSecondaryContainer)
							: st::windowActiveTextFg->c);
				}
			}

			const auto &subFont = st::mzPlayerSmallFont;
			const auto trailingW = entry.trailing.isEmpty()
				? 0
				: subFont->width(entry.trailing);
			if (trailingW > 0) {
				p.setFont(subFont);
				p.setPen(st::windowSubTextFg);
				p.drawText(
					style::RightToLeft() ? pad : (outerw - pad - trailingW),
					y + (rowH - subFont->height) / 2 + subFont->ascent,
					entry.trailing);
			}
			const auto left = pad + cover + skip;
			const auto avail = outerw - left - pad - (trailingW ? (trailingW + skip) : 0);
			if (avail > 0) {
				const auto titleH = st::semiboldFont->height;
				const auto subH = entry.subtitle.isEmpty() ? 0 : subFont->height;
				const auto top = y + (rowH - titleH - subH) / 2;
				p.setFont(st::semiboldFont);
				p.setPen(st::windowFg);
				p.drawText(
					style::rtlrect(left, top, avail, titleH, outerw),
					st::semiboldFont->elided(entry.title, avail),
					style::RightToLeft() ? style::al_right : style::al_left);
				if (subH > 0) {
					p.setFont(subFont);
					p.setPen(st::windowSubTextFg);
					p.drawText(
						style::rtlrect(left, top + titleH, avail, subH, outerw),
						subFont->elided(entry.subtitle, avail),
						style::RightToLeft() ? style::al_right : style::al_left);
				}
			}
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto idx = indexAt(e->pos());
		if (_hovered != idx) {
			_hovered = idx;
			setCursor((idx >= 0) ? style::cur_pointer : style::cur_default);
			update();
		}
	}
	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton) {
			_pressed = indexAt(e->pos());
		}
	}
	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		const auto pressed = std::exchange(_pressed, -1);
		const auto idx = indexAt(e->pos());
		if (idx >= 0 && idx == pressed && idx < int(_entries.size())) {
			_open(_entries[idx]);
		}
	}
	void contextMenuEvent(QContextMenuEvent *e) override {
		const auto idx = indexAt(e->pos());
		if (idx >= 0 && idx < int(_entries.size()) && _contextMenu) {
			_contextMenu(_entries[idx], e->globalPos());
		}
	}
	void leaveEventHook(QEvent *e) override {
		if (_hovered >= 0) {
			_hovered = -1;
			update();
		}
		RpWidget::leaveEventHook(e);
	}

private:
	[[nodiscard]] int indexAt(QPoint pos) const {
		const auto idx = pos.y() / st::mzPlayerRowHeight;
		return (rect().contains(pos) && idx >= 0 && idx < int(_entries.size()))
			? idx
			: -1;
	}

	const Fn<void(const Entry&)> _open;
	const Fn<void(const Entry&, QPoint)> _contextMenu;
	CoverCache _covers;
	std::vector<Entry> _entries;
	int _hovered = -1;
	int _pressed = -1;

};

// The chats with music, as many in a row as fit.
class Music::PeerGrid final : public Ui::RpWidget {
public:
	PeerGrid(QWidget *parent, Fn<void(not_null<PeerData*>)> open)
	: RpWidget(parent)
	, _open(std::move(open)) {
	}

	void setPeers(const std::vector<not_null<PeerData*>> &peers);

protected:
	int resizeGetHeight(int newWidth) override;

private:
	class Cell;

	const Fn<void(not_null<PeerData*>)> _open;
	base::flat_map<not_null<PeerData*>, not_null<Cell*>> _cells;
	std::vector<not_null<Cell*>> _order;

};

class Music::PeerGrid::Cell final : public Ui::RippleButton {
public:
	Cell(QWidget *parent, not_null<PeerData*> peer)
	: RippleButton(parent, st::defaultRippleAnimation)
	, _peer(peer) {
		_name.setText(
			st::semiboldTextStyle,
			PeerTitle(peer),
			Ui::NameTextOptions());
		setAccessibleName(PeerTitle(peer));
		peer->loadUserpic();
		peer->session().downloaderTaskFinished(
		) | rpl::filter([=] {
			return Ui::PeerUserpicLoading(_userpic);
		}) | rpl::on_next([=] {
			update();
		}, lifetime());
		Info::Profile::SharedMediaCountValue(
			peer,
			MsgId(0),
			PeerId(0),
			peer->migrateFrom(),
			kMusic
		) | rpl::on_next([=](int count) {
			_count = (count > 0)
				? TrNow("player_tracks_count").arg(count)
				: QString();
			update();
		}, lifetime());
	}

private:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		if (isOver()) {
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgOver);
			p.drawRoundedRect(
				rect(),
				st::mzPlayerRadius,
				st::mzPlayerRadius);
		}
		paintRipple(p, 0, 0);

		const auto photo = st::mzMusicCellPhoto;
		const auto padding = st::mzMusicCellPadding;
		const auto photoTop = (height() - photo) / 2;
		if (_peer->isSelf()) {
			Ui::EmptyUserpic::PaintSavedMessages(
				p,
				padding.x(),
				photoTop,
				width(),
				photo);
		} else {
			_peer->paintUserpicLeft(
				p,
				_userpic,
				padding.x(),
				photoTop,
				width(),
				photo);
		}
		const auto left = padding.x() + photo + st::mzPlayerRowSkip;
		const auto available = width() - left - padding.x();
		if (available <= 0) {
			return;
		}
		const auto &font = st::mzPlayerSmallFont;
		const auto nameHeight = st::semiboldTextStyle.font->height;
		const auto top = (height()
			- nameHeight
			- (_count.isEmpty() ? 0 : font->height)) / 2;
		p.setPen(st::windowFg);
		_name.drawLeftElided(p, left, top, available, width());
		if (!_count.isEmpty()) {
			p.setFont(font);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				style::rtlrect(
					left,
					top + nameHeight,
					available,
					font->height,
					width()),
				font->elided(_count, available),
				style::RightToLeft() ? style::al_right : style::al_left);
		}
	}
	QImage prepareRippleMask() const override {
		return Ui::RippleAnimation::RoundRectMask(
			size(),
			st::mzPlayerRadius);
	}

	const not_null<PeerData*> _peer;
	Ui::PeerUserpicView _userpic;
	Ui::Text::String _name;
	QString _count;

};

void Music::PeerGrid::setPeers(
		const std::vector<not_null<PeerData*>> &peers) {
	_order.clear();
	for (const auto &peer : peers) {
		const auto i = _cells.find(peer);
		if (i != end(_cells)) {
			_order.push_back(i->second);
			continue;
		}
		const auto cell = Ui::CreateChild<Cell>(this, peer);
		cell->setClickedCallback([=] {
			_open(peer);
		});
		cell->show();
		_cells.emplace(peer, cell);
		_order.push_back(cell);
	}
	if (width() > 0) {
		resizeToWidth(width());
	}
}

int Music::PeerGrid::resizeGetHeight(int newWidth) {
	const auto skip = st::mzMusicCellSkip;
	const auto columns = GridColumns(newWidth, st::mzMusicCellWidth, skip);
	const auto cellWidth = (newWidth - (columns - 1) * skip) / columns;
	const auto cellHeight = st::mzMusicCellHeight;
	auto index = 0;
	for (const auto &cell : _order) {
		cell->resize(cellWidth, cellHeight);
		cell->moveToLeft(
			(index % columns) * (cellWidth + skip),
			(index / columns) * (cellHeight + skip),
			newWidth);
		++index;
	}
	const auto rows = GridRows(int(_order.size()), columns);
	return rows ? (rows * (cellHeight + skip) - skip) : 0;
}

class Music::DownloadsQueueCard final : public Ui::RpWidget {
public:
	DownloadsQueueCard(
		QWidget *parent,
		Fn<void(QString)> onCancel,
		Fn<void(QString)> onRetry,
		Fn<void(QString)> onOpenFolder,
		Fn<void()> onClearFinished)
	: RpWidget(parent)
	, _onCancel(std::move(onCancel))
	, _onRetry(std::move(onRetry))
	, _onOpenFolder(std::move(onOpenFolder))
	, _onClearFinished(std::move(onClearFinished)) {
		setMouseTracking(true);
	}

	void setItems(std::vector<DownloadItem> items) {
		_items = std::move(items);
		_hoveredBtn = -1;
		_clearHovered = false;
		if (width() > 0) {
			resizeToWidth(width());
		}
		update();
	}

protected:
	int resizeGetHeight(int newWidth) override {
		if (_items.empty()) {
			return 0;
		}
		const auto headerH = style::ConvertScale(36);
		const auto rowH = style::ConvertScale(52);
		const auto pad = style::ConvertScale(12);
		const auto shown = std::min(int(_items.size()), 6);
		return pad + headerH + shown * rowH + pad;
	}

	void paintEvent(QPaintEvent *e) override {
		if (_items.empty()) {
			return;
		}
		auto p = QPainter(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto w = width();
		const auto pad = style::ConvertScale(14);
		const auto radius = st::mzMaterialRadiusLg;
		const auto mat = Material::Enabled();
		p.setPen(Qt::NoPen);
		p.setBrush(mat
			? Material::Color(Material::Colors().surfaceContainer)
			: st::windowBgOver->c);
		p.drawRoundedRect(rect(), radius, radius);

		// Header.
		const auto headerH = style::ConvertScale(36);
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(pad, pad, w - 2 * pad, headerH),
			TrNow("player_download_queue"),
			style::al_left);

		// Clear button if any finished/failed/canceled item exists.
		auto hasFinished = false;
		for (const auto &it : _items) {
			if (it.status == DownloadStatus::Done
				|| it.status == DownloadStatus::Failed
				|| it.status == DownloadStatus::Canceled) {
				hasFinished = true;
				break;
			}
		}
		_clearRect = QRect();
		if (hasFinished) {
			const auto clearText = TrNow("player_clear_finished");
			const auto cw = st::mzPlayerSmallFont->width(clearText)
				+ style::ConvertScale(16);
			const auto ch = style::ConvertScale(26);
			_clearRect = QRect(w - pad - cw, pad + (headerH - ch) / 2 - style::ConvertScale(4), cw, ch);
			if (_clearHovered) {
				p.setBrush(st::windowBgRipple);
				p.drawRoundedRect(_clearRect, ch / 2., ch / 2.);
			}
			p.setFont(st::mzPlayerSmallFont);
			p.setPen(st::windowActiveTextFg);
			p.drawText(_clearRect, clearText, style::al_center);
		}

		const auto rowH = style::ConvertScale(52);
		const auto shown = std::min(int(_items.size()), 6);
		_actionRects.assign(shown, QRect());
		auto y = pad + headerH;
		for (auto i = 0; i != shown; ++i) {
			const auto &it = _items[i];
			const auto btnW = style::ConvertScale(84);
			const auto btnH = style::ConvertScale(28);
			const auto btnRect = QRect(w - pad - btnW, y + (rowH - btnH) / 2, btnW, btnH);
			_actionRects[i] = btnRect;

			const auto textW = std::max(btnRect.left() - pad - style::ConvertScale(12), 1);
			p.setFont(st::semiboldFont);
			p.setPen(st::windowFg);
			const auto label = it.artist.isEmpty()
				? it.title
				: (it.artist + u" - "_q + it.title);
			p.drawText(
				QRect(pad, y + style::ConvertScale(2), textW, st::semiboldFont->height),
				st::semiboldFont->elided(label, textW),
				style::al_left);

			auto statusText = QString();
			auto showProgress = false;
			switch (it.status) {
			case DownloadStatus::Queued:
				statusText = TrNow("player_download_queued");
				break;
			case DownloadStatus::Resolving:
				statusText = TrNow("player_loading");
				break;
			case DownloadStatus::Downloading:
				statusText = QStringLiteral("%1%").arg(it.progress);
				showProgress = true;
				break;
			case DownloadStatus::Tagging:
				statusText = QStringLiteral("99%");
				showProgress = true;
				break;
			case DownloadStatus::Done:
				statusText = TrNow("player_downloaded_badge");
				break;
			case DownloadStatus::Failed:
				statusText = it.error.isEmpty()
					? TrNow("player_download_failed")
					: it.error;
				break;
			case DownloadStatus::Canceled:
				statusText = TrNow("player_download_canceled");
				break;
			}
			const auto subY = y + st::semiboldFont->height + style::ConvertScale(4);
			p.setFont(st::mzPlayerSmallFont);
			p.setPen((it.status == DownloadStatus::Failed)
				? st::attentionButtonFg
				: st::windowSubTextFg);
			p.drawText(
				QRect(pad, subY, textW, st::mzPlayerSmallFont->height),
				st::mzPlayerSmallFont->elided(statusText, textW),
				style::al_left);

			if (showProgress) {
				const auto barY = y + rowH - style::ConvertScale(8);
				const auto barH = style::ConvertScale(4);
				p.setPen(Qt::NoPen);
				p.setBrush(st::windowBgRipple);
				p.drawRoundedRect(QRect(pad, barY, textW, barH), barH / 2., barH / 2.);
				const auto fillW = std::max(
					style::ConvertScale(4),
					(textW * std::clamp(it.progress, 0, 100)) / 100);
				p.setBrush(st::windowActiveTextFg);
				p.drawRoundedRect(QRect(pad, barY, fillW, barH), barH / 2., barH / 2.);
			}

			// Row action button.
			auto btnText = QString();
			if (it.status == DownloadStatus::Queued
				|| it.status == DownloadStatus::Resolving
				|| it.status == DownloadStatus::Downloading) {
				btnText = TrNow("button_cancel");
			} else if (it.status == DownloadStatus::Failed
				|| it.status == DownloadStatus::Canceled) {
				btnText = TrNow("player_download_retry");
			} else if (it.status == DownloadStatus::Done && !it.savedPath.isEmpty()) {
				btnText = TrNow("player_folder_open");
			}
			if (!btnText.isEmpty()) {
				p.setPen(Qt::NoPen);
				p.setBrush((_hoveredBtn == i)
					? st::lightButtonBgOver
					: st::windowBg);
				p.drawRoundedRect(btnRect, btnH / 2., btnH / 2.);
				p.setFont(st::mzPlayerSmallFont);
				p.setPen(st::windowFg);
				p.drawText(btnRect, btnText, style::al_center);
			}
			y += rowH;
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto pos = e->pos();
		const auto overClear = _clearRect.contains(pos);
		auto overBtn = -1;
		for (auto i = 0; i != int(_actionRects.size()); ++i) {
			if (_actionRects[i].contains(pos)) {
				overBtn = i;
				break;
			}
		}
		if (overClear != _clearHovered || overBtn != _hoveredBtn) {
			_clearHovered = overClear;
			_hoveredBtn = overBtn;
			update();
		}
		setCursor((overClear || overBtn >= 0) ? style::cur_pointer : style::cur_default);
	}

	void leaveEventHook(QEvent *e) override {
		_clearHovered = false;
		_hoveredBtn = -1;
		update();
		RpWidget::leaveEventHook(e);
	}

	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		const auto pos = e->pos();
		if (_clearRect.contains(pos)) {
			if (_onClearFinished) {
				_onClearFinished();
			}
			return;
		}
		for (auto i = 0; i != int(_actionRects.size()) && i < int(_items.size()); ++i) {
			if (!_actionRects[i].contains(pos)) {
				continue;
			}
			const auto &it = _items[i];
			if (it.status == DownloadStatus::Queued
				|| it.status == DownloadStatus::Resolving
				|| it.status == DownloadStatus::Downloading) {
				if (_onCancel) _onCancel(it.videoId);
			} else if (it.status == DownloadStatus::Failed
				|| it.status == DownloadStatus::Canceled) {
				if (_onRetry) _onRetry(it.videoId);
			} else if (it.status == DownloadStatus::Done && !it.savedPath.isEmpty()) {
				if (_onOpenFolder) _onOpenFolder(it.savedPath);
			}
			return;
		}
	}

private:
	Fn<void(QString)> _onCancel;
	Fn<void(QString)> _onRetry;
	Fn<void(QString)> _onOpenFolder;
	Fn<void()> _onClearFinished;
	std::vector<DownloadItem> _items;
	std::vector<QRect> _actionRects;
	QRect _clearRect;
	int _hoveredBtn = -1;
	bool _clearHovered = false;

};

class Music::RecapCard final : public Ui::RpWidget {
public:
	explicit RecapCard(QWidget *parent) : RpWidget(parent) {
	}

	void setReport(RecapReport report) {
		_report = std::move(report);
		if (width() > 0) {
			resizeToWidth(width());
		}
		update();
	}

	[[nodiscard]] const RecapReport &report() const {
		return _report;
	}

protected:
	int resizeGetHeight(int newWidth) override {
		if (_report.empty()) {
			return 0;
		}
		const auto narrow = (newWidth < style::ConvertScale(560));
		const auto gap = style::ConvertScale(12);
		const auto tileH = style::ConvertScale(78);
		const auto kpiH = narrow ? (2 * tileH + gap) : tileH;
		const auto cardHeight = [&](int count) {
			if (count <= 0) {
				return 0;
			}
			const auto pad = style::ConvertScale(14);
			const auto head = style::ConvertScale(28);
			const auto rowH = style::ConvertScale(36);
			return pad + head + count * rowH + pad;
		};
		auto total = kpiH;
		const auto aH = cardHeight(int(_report.topArtists.size()));
		const auto tH = cardHeight(int(_report.topTracks.size()));
		const auto alH = cardHeight(int(_report.topAlbums.size()));
		if (narrow) {
			if (aH > 0) total += gap + aH;
			if (tH > 0) total += gap + tH;
		} else if (aH > 0 || tH > 0) {
			total += gap + std::max(aH, tH);
		}
		if (alH > 0) {
			total += gap + alH;
		}
		return total + gap;
	}

	void paintEvent(QPaintEvent *e) override {
		if (_report.empty()) {
			return;
		}
		auto p = QPainter(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto w = width();
		const auto narrow = (w < style::ConvertScale(560));
		const auto gap = style::ConvertScale(12);
		const auto radius = st::mzMaterialRadiusLg;
		const auto mat = Material::Enabled();
		const auto surface = mat
			? Material::Color(Material::Colors().surfaceContainer)
			: st::windowBgOver->c;
		const auto tonal = mat
			? Material::Color(Material::Colors().primaryContainer)
			: st::lightButtonBgOver->c;
		const auto onTonal = mat
			? Material::Color(Material::Colors().onPrimaryContainer)
			: st::windowActiveTextFg->c;

		// 4 KPI tiles (4-in-row on wide, 2x2 on narrow).
		struct Tile {
			QString value;
			QString label;
		};
		const std::array<Tile, 4> tiles = {{
			{ FormatListeningTime(_report.totalSeconds), TrNow("player_recap_time") },
			{ QString::number(_report.totalPlays), TrNow("player_recap_plays") },
			{ QString::number(_report.uniqueDays), TrNow("player_recap_days") },
			{ QString::number(_report.uniqueArtists), TrNow("player_tab_artists") },
		}};
		const auto cols = narrow ? 2 : 4;
		const auto tileW = (w - (cols - 1) * gap) / cols;
		const auto tileH = style::ConvertScale(78);
		for (auto i = 0; i != 4; ++i) {
			const auto col = i % cols;
			const auto row = i / cols;
			const auto r = QRect(
				col * (tileW + gap),
				row * (tileH + gap),
				tileW,
				tileH);
			p.setPen(Qt::NoPen);
			p.setBrush((i == 0) ? tonal : surface);
			p.drawRoundedRect(r, radius, radius);
			const auto pad = style::ConvertScale(14);
			p.setFont(st::mzMusicHeading.style.font);
			p.setPen((i == 0) ? onTonal : st::windowFg->c);
			p.drawText(
				QRect(r.left() + pad, r.top() + style::ConvertScale(12), r.width() - 2 * pad, style::ConvertScale(28)),
				st::mzMusicHeading.style.font->elided(tiles[i].value, r.width() - 2 * pad),
				style::al_left);
			p.setFont(st::mzPlayerSmallFont);
			p.setPen((i == 0) ? onTonal : st::windowSubTextFg->c);
			p.drawText(
				QRect(r.left() + pad, r.top() + style::ConvertScale(46), r.width() - 2 * pad, style::ConvertScale(22)),
				st::mzPlayerSmallFont->elided(tiles[i].label, r.width() - 2 * pad),
				style::al_left);
		}
		auto y = (narrow ? (2 * tileH + gap) : tileH) + gap;

		const auto drawListCard = [&](
				QRect rect,
				const QString &heading,
				const std::vector<RankedStatItem> &items) {
			if (items.empty() || rect.isEmpty()) {
				return;
			}
			p.setPen(Qt::NoPen);
			p.setBrush(surface);
			p.drawRoundedRect(rect, radius, radius);
			const auto pad = style::ConvertScale(14);
			p.setFont(st::semiboldFont);
			p.setPen(st::windowActiveTextFg);
			p.drawText(
				QRect(rect.left() + pad, rect.top() + pad, rect.width() - 2 * pad, style::ConvertScale(24)),
				heading,
				style::al_left);
			auto ry = rect.top() + pad + style::ConvertScale(28);
			const auto rowH = style::ConvertScale(36);
			for (auto i = 0; i != int(items.size()); ++i) {
				const auto &it = items[i];
				const auto rightText = QStringLiteral("%1 · %2")
					.arg(it.plays)
					.arg(FormatListeningTime(it.seconds));
				const auto rw = st::mzPlayerSmallFont->width(rightText);
				const auto titleW = std::max(rect.width() - 2 * pad - rw - style::ConvertScale(12), 1);
				const auto label = it.subtitle.isEmpty()
					? QStringLiteral("%1. %2").arg(i + 1).arg(it.title)
					: QStringLiteral("%1. %2 - %3").arg(i + 1).arg(it.title, it.subtitle);
				p.setFont(st::semiboldFont);
				p.setPen(st::windowFg);
				p.drawText(
					QRect(rect.left() + pad, ry + (rowH - st::semiboldFont->height) / 2, titleW, st::semiboldFont->height),
					st::semiboldFont->elided(label, titleW),
					style::al_left);
				p.setFont(st::mzPlayerSmallFont);
				p.setPen(st::windowSubTextFg);
				p.drawText(
					QRect(rect.right() - pad - rw, ry + (rowH - st::mzPlayerSmallFont->height) / 2, rw, st::mzPlayerSmallFont->height),
					rightText,
					style::al_right);
				ry += rowH;
			}
		};

		const auto cardHeight = [&](int count) {
			if (count <= 0) return 0;
			return style::ConvertScale(28) + style::ConvertScale(28) + count * style::ConvertScale(36);
		};
		const auto aH = cardHeight(int(_report.topArtists.size()));
		const auto tH = cardHeight(int(_report.topTracks.size()));
		if (narrow) {
			if (aH > 0) {
				drawListCard(QRect(0, y, w, aH), TrNow("player_recap_top_artists"), _report.topArtists);
				y += aH + gap;
			}
			if (tH > 0) {
				drawListCard(QRect(0, y, w, tH), TrNow("player_recap_top_tracks"), _report.topTracks);
				y += tH + gap;
			}
		} else if (aH > 0 || tH > 0) {
			const auto half = (w - gap) / 2;
			const auto rowMaxH = std::max(aH, tH);
			if (aH > 0) {
				drawListCard(QRect(0, y, half, rowMaxH), TrNow("player_recap_top_artists"), _report.topArtists);
			}
			if (tH > 0) {
				drawListCard(QRect(half + gap, y, w - half - gap, rowMaxH), TrNow("player_recap_top_tracks"), _report.topTracks);
			}
			y += rowMaxH + gap;
		}
		const auto alH = cardHeight(int(_report.topAlbums.size()));
		if (alH > 0) {
			drawListCard(QRect(0, y, w, alH), TrNow("player_recap_top_albums"), _report.topAlbums);
		}
	}

private:
	RecapReport _report;

};

class Music::QuickPicksGrid final : public Ui::RpWidget {
public:
	QuickPicksGrid(
		QWidget *parent,
		Fn<void(int)> play,
		Fn<void(int, QPoint)> contextMenu)
	: RpWidget(parent)
	, _play(std::move(play))
	, _contextMenu(std::move(contextMenu))
	, _covers([=] { update(); }) {
		setMouseTracking(true);
	}

	void setTracks(std::vector<QueueTrack> tracks, const QString &subtitle) {
		_tracks = std::move(tracks);
		_subtitle = subtitle;
		_page = 0;
		_hovered = -1;
		_pressed = -1;
		_hoveredDot = -1;
		if (width() > 0) {
			resizeToWidth(width());
		}
		update();
	}

	[[nodiscard]] const std::vector<QueueTrack> &tracks() const {
		return _tracks;
	}

protected:
	int resizeGetHeight(int newWidth) override {
		if (_tracks.empty()) {
			return 0;
		}
		const auto subH = _subtitle.isEmpty()
			? 0
			: (st::mzPlayerSmallFont->height + style::ConvertScale(12));
		const auto gap = style::ConvertScale(12);
		const auto gridW = std::min(newWidth, st::mzMusicSearchWidth);
		_cols = 3;
		_cellW = std::max((gridW - (_cols - 1) * gap) / _cols, 60);
		_coverSide = _cellW;
		_textGap = style::ConvertScale(6);
		_cellH = _coverSide
			+ _textGap
			+ st::semiboldFont->height
			+ st::mzPlayerSmallFont->height
			+ style::ConvertScale(4);
		_gridTop = subH;
		const auto shown = std::min(9, int(_tracks.size()) - _page * 9);
		const auto rows = std::max(1, (shown + _cols - 1) / _cols);
		const auto gridH = rows * _cellH + (rows - 1) * gap;
		const auto pages = pageCount();
		_dotsTop = _gridTop + gridH + style::ConvertScale(12);
		const auto dotsH = (pages > 1) ? style::ConvertScale(16) : 0;
		return _gridTop + gridH + ((pages > 1) ? (style::ConvertScale(12) + dotsH) : 0);
	}

	void paintEvent(QPaintEvent *e) override {
		if (_tracks.empty()) {
			return;
		}
		auto p = QPainter(this);
		const auto gap = style::ConvertScale(12);
		if (!_subtitle.isEmpty()) {
			p.setFont(st::mzPlayerSmallFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRect(0, 0, width(), st::mzPlayerSmallFont->height),
				st::mzPlayerSmallFont->elided(_subtitle, width()),
				style::al_left | Qt::AlignVCenter);
		}
		const auto start = _page * 9;
		const auto end = std::min(start + 9, int(_tracks.size()));
		for (auto i = start; i != end; ++i) {
			const auto local = i - start;
			const auto r = cellRect(local);
			if (!r.intersects(e->rect())) {
				continue;
			}
			const auto coverRect = QRect(r.x(), r.y(), _coverSide, _coverSide);
			_covers.paintQueueTrack(
				p,
				_tracks[i],
				coverRect,
				st::mzPlayerRowCoverRadius);
			if (local == _hovered) {
				auto hq = PainterHighQualityEnabler(p);
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(255, 255, 255, 28));
				p.drawRoundedRect(
					coverRect,
					st::mzPlayerRowCoverRadius,
					st::mzPlayerRowCoverRadius);
			}
			const auto textTop = coverRect.bottom() + 1 + _textGap;
			p.setFont(st::semiboldFont);
			p.setPen(st::windowFg);
			p.drawText(
				QRect(r.x(), textTop, _cellW, st::semiboldFont->height),
				st::semiboldFont->elided(_tracks[i].displayTitle(), _cellW),
				style::al_left | Qt::AlignVCenter);
			p.setFont(st::mzPlayerSmallFont);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRect(
					r.x(),
					textTop + st::semiboldFont->height,
					_cellW,
					st::mzPlayerSmallFont->height),
				st::mzPlayerSmallFont->elided(_tracks[i].displayArtist(), _cellW),
				style::al_left | Qt::AlignVCenter);
		}

		// Page indicator dots (centered under the 3x3 grid, like music_online.png).
		const auto pages = pageCount();
		_dotRects.clear();
		if (pages > 1) {
			auto hq = PainterHighQualityEnabler(p);
			const auto gridW = _cols * _cellW + (_cols - 1) * gap;
			const auto activeW = style::ConvertScale(20);
			const auto dotW = style::ConvertScale(6);
			const auto dotH = style::ConvertScale(6);
			const auto dotGap = style::ConvertScale(6);
			const auto totalW = activeW + (pages - 1) * dotW + (pages - 1) * dotGap;
			auto dx = std::max(0, (gridW - totalW) / 2);
			const auto dy = _dotsTop + style::ConvertScale(4);
			const auto mat = Material::Enabled();
			const auto activeColor = mat
				? Material::Color(Material::Colors().primary)
				: st::activeButtonBg->c;
			const auto idleColor = mat
				? Material::Color(Material::Colors().outlineVariant)
				: st::windowSubTextFg->c;
			p.setPen(Qt::NoPen);
			for (auto pg = 0; pg != pages; ++pg) {
				const auto w = (pg == _page) ? activeW : dotW;
				const auto dr = QRect(dx, dy, w, dotH);
				_dotRects.push_back(dr.adjusted(-4, -6, 4, 6));
				p.setBrush((pg == _page) ? activeColor : idleColor);
				p.drawRoundedRect(dr, dotH / 2., dotH / 2.);
				dx += w + dotGap;
			}
		}
	}

	void mouseMoveEvent(QMouseEvent *e) override {
		const auto idx = indexAt(e->pos());
		const auto dot = dotAt(e->pos());
		if (_hovered != idx || _hoveredDot != dot) {
			_hovered = idx;
			_hoveredDot = dot;
			setCursor((idx >= 0 || dot >= 0)
				? style::cur_pointer
				: style::cur_default);
			update();
		}
	}
	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton) {
			_pressed = indexAt(e->pos());
		}
	}
	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		if (const auto dot = dotAt(e->pos()); dot >= 0 && dot != _page) {
			_page = dot;
			_hovered = -1;
			_pressed = -1;
			resizeToWidth(width());
			update();
			return;
		}
		const auto pressed = std::exchange(_pressed, -1);
		const auto idx = indexAt(e->pos());
		const auto absIdx = _page * 9 + idx;
		if (idx >= 0 && idx == pressed && absIdx < int(_tracks.size())) {
			_play(absIdx);
		}
	}
	void contextMenuEvent(QContextMenuEvent *e) override {
		const auto idx = indexAt(e->pos());
		const auto absIdx = _page * 9 + idx;
		if (idx >= 0 && absIdx < int(_tracks.size()) && _contextMenu) {
			_contextMenu(absIdx, e->globalPos());
		}
	}
	void leaveEventHook(QEvent *e) override {
		if (_hovered >= 0 || _hoveredDot >= 0) {
			_hovered = -1;
			_hoveredDot = -1;
			update();
		}
		RpWidget::leaveEventHook(e);
	}

private:
	[[nodiscard]] int pageCount() const {
		return _tracks.empty() ? 0 : std::min(3, (int(_tracks.size()) + 8) / 9);
	}
	[[nodiscard]] QRect cellRect(int localIndex) const {
		const auto gap = style::ConvertScale(12);
		const auto col = localIndex % _cols;
		const auto row = localIndex / _cols;
		return QRect(
			col * (_cellW + gap),
			_gridTop + row * (_cellH + gap),
			_cellW,
			_cellH);
	}
	[[nodiscard]] int indexAt(QPoint pos) const {
		const auto shown = std::min(9, int(_tracks.size()) - _page * 9);
		for (auto i = 0; i < shown; ++i) {
			if (cellRect(i).contains(pos)) {
				return i;
			}
		}
		return -1;
	}
	[[nodiscard]] int dotAt(QPoint pos) const {
		for (auto i = 0; i != int(_dotRects.size()); ++i) {
			if (_dotRects[i].contains(pos)) {
				return i;
			}
		}
		return -1;
	}

	const Fn<void(int)> _play;
	const Fn<void(int, QPoint)> _contextMenu;
	CoverCache _covers;
	std::vector<QueueTrack> _tracks;
	QString _subtitle;
	std::vector<QRect> _dotRects;
	int _page = 0;
	int _cols = 3;
	int _cellW = 180;
	int _cellH = 220;
	int _coverSide = 180;
	int _textGap = 6;
	int _gridTop = 0;
	int _dotsTop = 0;
	int _hovered = -1;
	int _pressed = -1;
	int _hoveredDot = -1;

};

// The gray of the theme for a placeholder is too faint on this field.
struct Music::SearchStyle {
	SearchStyle()
	: placeholder([] {
		return anim::color(
			SearchFieldBg(),
			st::windowFg->c,
			kSearchPlaceholderOpacity);
	})
	, field(st::mzMusicSearch) {
		field.placeholderFg = placeholder.color();
		field.placeholderFgActive = placeholder.color();
	}

	style::complex_color placeholder;
	style::InputField field;
};

Music::Music(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _session(&controller->session())
, _api(&_session->mtp())
, _searchStyle(std::make_unique<SearchStyle>())
, _search(this, _searchStyle->field, Tr("player_search_all"))
, _scroll(Ui::CreateChild<Ui::ScrollArea>(this, st::mzPlayerScroll))
, _queryTimer([=] { applyQuery(); }) {
	setAcceptDrops(true);
	Library::Instance().ensureLoaded();
	DownloadManager::Instance().ensureLoaded();
	YouTubeClient::Instance().attachToEngine();
	setupRail();
	setupSearch();
	setupContent();
	setupUpdates();
	restartTelegram();
	refreshView();
}

Music::~Music() = default;

void Music::setInnerFocus() {
	_search->setFocusFast();
}

void Music::selectSection(Section section) {
	openSection(section);
}

void Music::setSearchQuery(const QString &query) {
	_search->setText(query);
	applyQuery();
}

void Music::setDemoYouTubeHome(
		std::vector<SearchItem> items,
		bool loading,
		const QString &error) {
	_section = Section::Online;
	_onlineSub = OnlineSub::YouTube;
	_detailKind = DetailKind::None;
	_detailKey.clear();
	_detailTitle.clear();
	_browseStack.clear();
	_ytHomeItems = std::move(items);
	_ytHomeLoading = loading;
	_ytHomeLoaded = !loading && error.isEmpty();
	_ytHomeError = error;
	_browseLoading = false;
	_browseError.clear();
	refreshView();
}

void Music::setDemoYouTubeBrowse(
		YouTubeBrowsePage page,
		bool loading,
		const QString &error) {
	_section = Section::Online;
	_onlineSub = OnlineSub::YouTube;
	_detailKind = DetailKind::YouTubeBrowse;
	_detailKey = page.browseId;
	_detailTitle = page.title;
	_browseStack.clear();
	if (page.ok && !loading && error.isEmpty()) {
		_browseStack.push_back(std::move(page));
	}
	_browseLoading = loading;
	_browseError = error;
	_ytHomeLoading = false;
	_ytHomeError.clear();
	refreshView();
}

void Music::setDemoUnifiedSearch(
		const QString &query,
		std::vector<SearchItem> localItems,
		std::vector<SearchItem> telegramItems,
		std::vector<SearchItem> youtubeItems) {
	_queryTimer.cancel();
	_query = query;
	_search->setText(query);
	const auto gen = _searchCoord.startSearch(
		query,
		SearchSource::All,
		SearchKind::All);
	_searchCoord.acceptResults(gen, TrackSource::Local, std::move(localItems), false);
	_searchCoord.acceptResults(gen, TrackSource::Telegram, std::move(telegramItems), false);
	_searchCoord.acceptResults(gen, TrackSource::YouTube, std::move(youtubeItems), false);
	refreshView();
}

void Music::setDemoMultiSelect(std::vector<int> indices) {
	if (!_list) {
		return;
	}
	_list->clearSelection();
	if (!indices.empty()) {
		_list->setSelectionMode(true);
		for (const auto idx : indices) {
			_list->toggleChecked(idx);
		}
	}
	refreshMultiSelectBar();
}

void Music::clearDemoStates() {
	if (_list) {
		_list->clearSelection();
	}
	_section = Section::Tracks;
	_onlineSub = OnlineSub::YouTube;
	_ytConsentDismissed = false;
	_ytHomeItems.clear();
	_ytHomeLoading = false;
	_ytHomeLoaded = false;
	_ytHomeError.clear();
	_browseStack.clear();
	_browseLoading = false;
	_browseError.clear();
	_detailKind = DetailKind::None;
	_detailKey.clear();
	_detailTitle.clear();
	_query.clear();
	_search->clear();
	refreshView();
}

void Music::setupRail() {
	const auto add = [&](
			const style::icon &icon,
			const char *key,
			Fn<void()> callback,
			bool accent = false) {
		const auto button = Ui::CreateChild<RailButton>(
			this,
			icon,
			key,
			accent);
		button->setClickedCallback(std::move(callback));
		button->show();
		_rail.push_back(button);
	};
	add(st::mzMusicBackIcon, "player_chats", [=] {
		_closeRequests.fire({});
	}, true);
	add(st::menuIconSoundOn, "player_tab_tracks", [=] {
		openSection(Section::Tracks);
	});
	add(st::menuIconLinks, "player_tab_online", [=] {
		openSection(Section::Online);
	});
	add(st::menuIconSoundAdd, "player_tab_playlists", [=] {
		openSection(Section::Playlists);
	});
	add(st::mzMusicOverviewIcon, "player_tab_albums", [=] {
		openSection(Section::Albums);
	});
	add(st::menuIconProfile, "player_tab_artists", [=] {
		openSection(Section::Artists);
	});
	add(st::menuIconShowInFolder, "player_tab_folders", [=] {
		openSection(Section::Folders);
	});
	add(st::menuIconStats, "player_recap", [=] {
		openSection(Section::Recap);
	});
}

void Music::setupSearch() {
	_search->show();
	_search->customUpDown(true);
	_search->changes(
	) | rpl::on_next([=] {
		queryChanged();
	}, _search->lifetime());
	_search->submits(
	) | rpl::on_next([=] {
		applyQuery();
	}, _search->lifetime());
	_search->cancelled(
	) | rpl::on_next([=] {
		if (!_search->getLastText().isEmpty()) {
			_search->clear();
			applyQuery();
		} else if (_detailKind != DetailKind::None) {
			closeDetail();
		} else {
			_closeRequests.fire({});
		}
	}, _search->lifetime());

	_refreshBtn = Ui::CreateChild<ActionPill>(
		this,
		QString(),
		Glyph::Refresh,
		ActionPill::Tone::Subtle);
	Ui::InstallTooltip(_refreshBtn, [] { return TrNow("player_refresh"); });
	_refreshBtn->setClickedCallback([=] { triggerRefresh(); });
	_refreshBtn->show();
}

void Music::setupContent() {
	_scroll->show();
	const auto content = _scroll->setOwnedWidget(
		object_ptr<Ui::VerticalLayout>(_scroll)).data();
	_content = content;
	const auto &padding = st::mzMusicPadding;
	const auto left = padding.left();
	const auto right = padding.right();
	const auto heading = st::mzMusicHeadingSkip;
	const auto rowLeft = left - st::mzPlayerRowPadding;
	const auto rowRight = right - st::mzPlayerRowPadding;

	const auto pad12 = style::ConvertScale(12);
	const auto pad8 = style::ConvertScale(8);
	const auto pad16 = style::ConvertScale(16);
	const auto pad20 = style::ConvertScale(20);

	// Online sub-navigation pills (YouTube / Telegram Chats / Saved / Downloads).
	_onlineBarWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::RpWidget>>(
			content,
			object_ptr<Ui::RpWidget>(content),
			style::margins(left, 0, right, pad12)));
	const auto onlineBar = _onlineBarWrap->entity();
	onlineBar->resize(100, st::mzMusicSearchHeight);
	_onlineYouTubeBtn = Ui::CreateChild<ActionPill>(
		onlineBar,
		TrNow("player_source_youtube"),
		Glyph::Play,
		ActionPill::Tone::Tonal);
	_onlineOverviewBtn = Ui::CreateChild<ActionPill>(
		onlineBar,
		TrNow("player_overview"),
		&st::mzMusicOverviewIcon,
		ActionPill::Tone::Tonal);
	_onlineSavedBtn = Ui::CreateChild<ActionPill>(
		onlineBar,
		TrNow("player_saved"),
		&st::mzMusicSavedIcon,
		ActionPill::Tone::Tonal);
	_onlineDownloadsBtn = Ui::CreateChild<ActionPill>(
		onlineBar,
		TrNow("player_downloads"),
		&st::mzMusicDownloadsIcon,
		ActionPill::Tone::Tonal);
	_onlineYouTubeBtn->setClickedCallback([=] {
		openOnlineSub(OnlineSub::YouTube);
	});
	_onlineOverviewBtn->setClickedCallback([=] {
		openOnlineSub(OnlineSub::Overview);
	});
	_onlineSavedBtn->setClickedCallback([=] {
		openOnlineSub(OnlineSub::Saved);
	});
	_onlineDownloadsBtn->setClickedCallback([=] {
		openOnlineSub(OnlineSub::Downloads);
	});
	onlineBar->widthValue() | rpl::on_next([=](int w) {
		auto x = 0;
		const auto gap = pad8;
		for (auto *btn : { _onlineYouTubeBtn, _onlineOverviewBtn, _onlineSavedBtn, _onlineDownloadsBtn }) {
			btn->moveToLeft(x, 0, w);
			x += btn->width() + gap;
		}
	}, onlineBar->lifetime());
	_onlineBarWrap->hide(anim::type::instant);

	// Honest YouTube Music consent card (shown on Online tab until consented).
	_ytConsentWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::RpWidget>>(
			content,
			object_ptr<Ui::RpWidget>(content),
			style::margins(left, 0, right, pad12)));
	const auto consentCard = _ytConsentWrap->entity();
	const auto consentTitle = Ui::CreateChild<Ui::FlatLabel>(
		consentCard,
		TrNow("player_yt_consent_title"),
		st::mzMusicHeading);
	const auto consentBody = Ui::CreateChild<Ui::FlatLabel>(
		consentCard,
		TrNow("player_yt_consent_body"),
		st::mzMusicEmpty);
	_ytAllowBtn = Ui::CreateChild<ActionPill>(
		consentCard,
		TrNow("player_yt_allow"),
		nullptr,
		ActionPill::Tone::Accent);
	_ytTelegramOnlyBtn = Ui::CreateChild<ActionPill>(
		consentCard,
		TrNow("player_yt_telegram_only"),
		nullptr,
		ActionPill::Tone::Tonal);
	_ytAllowBtn->setClickedCallback([=] {
		SetPlayerYouTube(true);
		_ytConsentDismissed = false;
		_onlineSub = OnlineSub::YouTube;
		loadYouTubeHome(false);
		refreshView();
	});
	_ytTelegramOnlyBtn->setClickedCallback([=] {
		_ytConsentDismissed = true;
		_onlineSub = OnlineSub::Overview;
		refreshView();
	});
	consentCard->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(consentCard);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(Material::Enabled()
			? QBrush(Material::Color(Material::Colors().surfaceContainer))
			: st::windowBgOver->b);
		p.drawRoundedRect(
			consentCard->rect(),
			st::mzMaterialRadiusLg,
			st::mzMaterialRadiusLg);
	}, consentCard->lifetime());
	consentCard->widthValue() | rpl::on_next([=](int w) {
		const auto pad = st::mzPlayerSegmentPadding;
		const auto innerW = std::max(w - 2 * pad, 60);
		consentTitle->resizeToWidth(innerW);
		consentTitle->moveToLeft(pad, pad, w);
		consentBody->resizeToWidth(innerW);
		consentBody->moveToLeft(
			pad,
			consentTitle->y() + consentTitle->height() + style::ConvertScale(6),
			w);
		const auto btnY = consentBody->y() + consentBody->height() + pad12;
		_ytAllowBtn->moveToLeft(pad, btnY, w);
		_ytTelegramOnlyBtn->moveToLeft(
			pad + _ytAllowBtn->width() + pad8,
			btnY,
			w);
		consentCard->resize(w, btnY + _ytAllowBtn->height() + pad);
	}, consentCard->lifetime());
	_ytConsentWrap->hide(anim::type::instant);

	// Unified search filter row (shown only when a search query is active).
	_searchFilterWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::RpWidget>>(
			content,
			object_ptr<Ui::RpWidget>(content),
			style::margins(left, 0, right, pad12)));
	const auto filterBar = _searchFilterWrap->entity();
	filterBar->resize(100, st::mzMusicSearchHeight);
	_kindAllBtn = Ui::CreateChild<ActionPill>(
		filterBar,
		TrNow("player_filter_all"),
		nullptr,
		ActionPill::Tone::Tonal);
	_kindTracksBtn = Ui::CreateChild<ActionPill>(
		filterBar,
		TrNow("player_tab_tracks"),
		nullptr,
		ActionPill::Tone::Tonal);
	_kindAlbumsBtn = Ui::CreateChild<ActionPill>(
		filterBar,
		TrNow("player_tab_albums"),
		nullptr,
		ActionPill::Tone::Tonal);
	_kindArtistsBtn = Ui::CreateChild<ActionPill>(
		filterBar,
		TrNow("player_tab_artists"),
		nullptr,
		ActionPill::Tone::Tonal);
	_sourceBtn = Ui::CreateChild<ActionPill>(
		filterBar,
		SearchSourceLabel(SearchSource::All),
		&st::menuIconTagFilter,
		ActionPill::Tone::Tonal);
	_kindAllBtn->setClickedCallback([=] { setSearchKind(SearchKind::All); });
	_kindTracksBtn->setClickedCallback([=] { setSearchKind(SearchKind::Tracks); });
	_kindAlbumsBtn->setClickedCallback([=] { setSearchKind(SearchKind::Albums); });
	_kindArtistsBtn->setClickedCallback([=] { setSearchKind(SearchKind::Artists); });
	_sourceBtn->setClickedCallback([=] { showSearchSourceMenu(); });
	filterBar->widthValue() | rpl::on_next([=](int w) {
		auto x = 0;
		const auto gap = pad8;
		for (auto *btn : { _kindAllBtn, _kindTracksBtn, _kindAlbumsBtn, _kindArtistsBtn }) {
			btn->moveToLeft(x, 0, w);
			x += btn->width() + gap;
		}
		_sourceBtn->moveToRight(0, 0, w);
	}, filterBar->lifetime());
	_searchFilterWrap->hide(anim::type::instant);

	_searchNoticeWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::FlatLabel>>(
			content,
			object_ptr<Ui::FlatLabel>(content, st::mzMusicEmpty),
			style::margins(left, 0, right, pad12)));
	_searchNoticeWrap->hide(anim::type::instant);

	// Background YouTube downloads queue card.
	_downloadsCardWrap = content->add(
		object_ptr<Ui::SlideWrap<DownloadsQueueCard>>(
			content,
			object_ptr<DownloadsQueueCard>(
				content,
				[](QString videoId) {
					DownloadManager::Instance().cancel(videoId);
				},
				[](QString videoId) {
					DownloadManager::Instance().retry(videoId);
				},
				[](QString savedPath) {
					File::ShowInFolder(savedPath);
				},
				[] {
					DownloadManager::Instance().clearFinished();
				}),
			style::margins(left, 0, right, pad16)));
	_downloadsCard = _downloadsCardWrap->entity();
	_downloadsCardWrap->hide(anim::type::instant);

	// Multi-select bulk actions bar.
	_multiSelectWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::RpWidget>>(
			content,
			object_ptr<Ui::RpWidget>(content),
			style::margins(left, 0, right, pad12)));
	const auto msBar = _multiSelectWrap->entity();
	msBar->resize(100, st::mzMusicSearchHeight);
	_multiSelectCount = Ui::CreateChild<Ui::FlatLabel>(msBar, st::defaultFlatLabel);
	_msPlayNextBtn = Ui::CreateChild<ActionPill>(
		msBar,
		TrNow("player_play_next"),
		&st::menuIconForward,
		ActionPill::Tone::Accent);
	_msAddQueueBtn = Ui::CreateChild<ActionPill>(
		msBar,
		TrNow("player_add_to_queue"),
		&st::menuIconAddToFolder,
		ActionPill::Tone::Tonal);
	_msAddPlaylistBtn = Ui::CreateChild<ActionPill>(
		msBar,
		TrNow("player_add_to_playlist"),
		&st::menuIconSoundAdd,
		ActionPill::Tone::Tonal);
	_msDownloadBtn = Ui::CreateChild<ActionPill>(
		msBar,
		TrNow("player_download"),
		&st::menuIconDownload,
		ActionPill::Tone::Tonal);
	_msCancelBtn = Ui::CreateChild<ActionPill>(
		msBar,
		TrNow("button_cancel"),
		nullptr,
		ActionPill::Tone::Subtle);
	_msPlayNextBtn->setClickedCallback([=] {
		const auto tracks = collectSelectedTracks();
		for (auto i = int(tracks.size()) - 1; i >= 0; --i) {
			Engine::Instance().playNext(tracks[i]);
		}
		_list->clearSelection();
	});
	_msAddQueueBtn->setClickedCallback([=] {
		for (const auto &t : collectSelectedTracks()) {
			Engine::Instance().addToQueue(t);
		}
		_list->clearSelection();
	});
	_msAddPlaylistBtn->setClickedCallback([=] {
		showAddSelectedToPlaylistMenu();
	});
	_msDownloadBtn->setClickedCallback([=] {
		TriggerDownloadTracks(_controller, collectSelectedTracks());
		_list->clearSelection();
	});
	_msCancelBtn->setClickedCallback([=] {
		_list->clearSelection();
	});
	msBar->widthValue() | rpl::on_next([=](int) {
		refreshMultiSelectBar();
	}, msBar->lifetime());
	_multiSelectWrap->hide(anim::type::instant);

	// Telegram chats with music grid (shown inside Online -> Overview).
	_peersWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			content,
			object_ptr<Ui::VerticalLayout>(content)));
	const auto inside = _peersWrap->entity();
	inside->add(
		object_ptr<Ui::FlatLabel>(
			inside,
			TrNow("player_chats_with_music"),
			st::mzMusicHeading),
		{ left, 0, right, heading });
	_peers = inside->add(
		object_ptr<PeerGrid>(inside, [=](not_null<PeerData*> peer) {
			openPeer(peer);
		}),
		{ rowLeft, 0, rowRight, st::mzMusicHeadingTop });
	_peersWrap->hide(anim::type::instant);

	_headingWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::FlatLabel>>(
			content,
			object_ptr<Ui::FlatLabel>(content, st::mzMusicHeading),
			style::margins(left, 0, right, pad8)));
	_heading = _headingWrap->entity();

	// Single-row action bar matching Android: left summary, right Play pill + Shuffle/Sort circles.
	_actionBarWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::RpWidget>>(
			content,
			object_ptr<Ui::RpWidget>(content),
			style::margins(left, 0, right, pad12)));
	const auto actionBar = _actionBarWrap->entity();
	actionBar->resize(100, st::mzMusicSearchHeight);
	_summary = Ui::CreateChild<Ui::FlatLabel>(actionBar, st::mzMusicEmpty);
	_backDetailBtn = Ui::CreateChild<ActionPill>(
		actionBar,
		TrNow("player_back"),
		Glyph::Back,
		ActionPill::Tone::Subtle);
	_playAllBtn = Ui::CreateChild<ActionPill>(
		actionBar,
		TrNow("player_play"),
		Glyph::Play,
		ActionPill::Tone::Accent);
	_shuffleBtn = Ui::CreateChild<ActionPill>(
		actionBar,
		QString(),
		Glyph::Shuffle,
		ActionPill::Tone::Tonal);
	Ui::InstallTooltip(_shuffleBtn, [] { return TrNow("player_shuffle"); });
	_downloadAllBtn = Ui::CreateChild<ActionPill>(
		actionBar,
		TrNow("player_download"),
		&st::menuIconDownload,
		ActionPill::Tone::Tonal);
	_sortBtn = Ui::CreateChild<ActionPill>(
		actionBar,
		QString(),
		Glyph::Sort,
		ActionPill::Tone::Surface);
	Ui::InstallTooltip(_sortBtn, [] { return SortLabel(Library::Instance().sort()); });
	_newPlaylistBtn = Ui::CreateChild<ActionPill>(
		actionBar,
		TrNow("player_playlist_new"),
		&st::menuIconAdd,
		ActionPill::Tone::Accent);
	_renamePlaylistBtn = Ui::CreateChild<ActionPill>(
		actionBar,
		TrNow("player_playlist_rename"),
		&st::menuIconEdit,
		ActionPill::Tone::Tonal);
	_deletePlaylistBtn = Ui::CreateChild<ActionPill>(
		actionBar,
		TrNow("player_playlist_delete"),
		&st::menuIconDelete,
		ActionPill::Tone::Subtle);
	_addFolderBtn = Ui::CreateChild<ActionPill>(
		actionBar,
		TrNow("player_add_folder"),
		&st::menuIconAdd,
		ActionPill::Tone::Accent);

	_backDetailBtn->setClickedCallback([=] { closeDetail(); });
	_playAllBtn->setClickedCallback([=] { playDisplayedTracks(false); });
	_shuffleBtn->setClickedCallback([=] { playDisplayedTracks(true); });
	_downloadAllBtn->setClickedCallback([=] {
		TriggerDownloadTracks(_controller, _displayedLocalTracks);
	});
	_sortBtn->setClickedCallback([=] { showSortMenu(); });
	_newPlaylistBtn->setClickedCallback([=] {
		ShowCreatePlaylistBox(_controller);
	});
	_renamePlaylistBtn->setClickedCallback([=] {
		if (_detailKind == DetailKind::Playlist) {
			ShowRenamePlaylistBox(_controller, _detailKey, [=] {
				if (const auto *p = Library::Instance().playlists().find(_detailKey)) {
					_detailTitle = p->name;
				}
				refreshView();
			});
		}
	});
	_deletePlaylistBtn->setClickedCallback([=] {
		if (_detailKind == DetailKind::Playlist) {
			ShowDeletePlaylistBox(_controller, _detailKey, [=] {
				closeDetail();
			});
		}
	});
	_addFolderBtn->setClickedCallback([=] { pickAndAddFolder(); });

	actionBar->widthValue() | rpl::on_next([=](int) {
		refreshActionRow();
	}, actionBar->lifetime());

	// Listening stats & Recap period chips + card.
	_recapBarWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::RpWidget>>(
			content,
			object_ptr<Ui::RpWidget>(content),
			style::margins(left, 0, right, pad12)));
	const auto recapBar = _recapBarWrap->entity();
	recapBar->resize(100, st::mzMusicSearchHeight);
	const std::array<std::pair<ListeningPeriod, const char*>, 5> periods = {{
		{ ListeningPeriod::Day, "player_recap_day" },
		{ ListeningPeriod::Week, "player_recap_week" },
		{ ListeningPeriod::Month, "player_recap_month" },
		{ ListeningPeriod::Season, "player_recap_season" },
		{ ListeningPeriod::Year, "player_recap_year" },
	}};
	for (auto i = 0; i != 5; ++i) {
		const auto period = periods[i].first;
		_recapPeriodBtns[i] = Ui::CreateChild<ActionPill>(
			recapBar,
			TrNow(periods[i].second),
			nullptr,
			ActionPill::Tone::Subtle);
		_recapPeriodBtns[i]->setClickedCallback([=] {
			setRecapPeriod(period);
		});
	}
	_recapSaveBtn = Ui::CreateChild<ActionPill>(
		recapBar,
		TrNow("player_recap_save_png"),
		&st::menuIconDownload,
		ActionPill::Tone::Accent);
	_recapClearBtn = Ui::CreateChild<ActionPill>(
		recapBar,
		TrNow("player_clear_finished"),
		&st::menuIconDelete,
		ActionPill::Tone::Subtle);
	_recapSaveBtn->setClickedCallback([=] { saveRecapPng(); });
	_recapClearBtn->setClickedCallback([=] { confirmClearRecap(); });
	recapBar->widthValue() | rpl::on_next([=](int) {
		if (_section == Section::Recap) {
			refreshRecap();
		}
	}, recapBar->lifetime());
	_recapBarWrap->hide(anim::type::instant);

	_recapCardWrap = content->add(
		object_ptr<Ui::SlideWrap<RecapCard>>(
			content,
			object_ptr<RecapCard>(content),
			style::margins(left, 0, right, padding.bottom())));
	_recapCard = _recapCardWrap->entity();
	_recapCardWrap->hide(anim::type::instant);

	// Albums grid.
	_albumsWrap = content->add(
		object_ptr<Ui::SlideWrap<AlbumGrid>>(
			content,
			object_ptr<AlbumGrid>(content, [=](const MusicGroup &album) {
				openDetail(DetailKind::Album, album.key, album.title);
			}),
			style::margins(left, 0, right, padding.bottom())));
	_albums = _albumsWrap->entity();
	_albumsWrap->hide(anim::type::instant);

	// Playlists / Artists / Folders list.
	_groupsWrap = content->add(
		object_ptr<Ui::SlideWrap<GroupList>>(
			content,
			object_ptr<GroupList>(
				content,
				[=](const GroupList::Entry &entry) {
					if (!_query.isEmpty() || _section == Section::Online) {
						for (const auto &item : _displayedSearchGroups) {
							if (item.id == entry.key) {
								if (item.source == TrackSource::YouTube
									&& !item.browseId.isEmpty()) {
									openYouTubeBrowse(item.browseId, item.title);
								} else if (item.source == TrackSource::Local) {
									if (item.kind == SearchKind::Albums) {
										openDetail(DetailKind::Album, item.browseId, item.title);
									} else if (item.kind == SearchKind::Artists) {
										openDetail(DetailKind::Artist, item.browseId, item.title);
									}
								}
								break;
							}
						}
						return;
					}
					if (_section == Section::Playlists) {
						if (entry.key == u"__favorites__"_q) {
							openDetail(
								DetailKind::Favorites,
								entry.key,
								TrNow("player_favorites"));
						} else {
							openDetail(
								DetailKind::Playlist,
								entry.key,
								entry.title);
						}
					} else if (_section == Section::Artists) {
						openDetail(DetailKind::Artist, entry.key, entry.title);
					} else if (_section == Section::Folders) {
						openDetail(DetailKind::Folder, entry.key, entry.title);
					}
				},
				[=](const GroupList::Entry &entry, QPoint pos) {
					_menu = base::make_unique_q<Ui::PopupMenu>(
						this,
						st::popupMenuWithIcons);
					if (entry.customPlaylist) {
						const auto pid = entry.key;
						_menu->addAction(
							TrNow("player_playlist_rename"),
							[=] { ShowRenamePlaylistBox(_controller, pid); },
							&st::menuIconEdit);
						_menu->addAction(
							TrNow("player_playlist_delete"),
							[=] { ShowDeletePlaylistBox(_controller, pid); },
							&st::menuIconDelete);
					} else if (_section == Section::Folders) {
						const auto folderPath = entry.key;
						_menu->addAction(
							TrNow("player_show_in_folder"),
							[=] { File::ShowInFolder(folderPath); },
							&st::menuIconShowInFolder);
						if (entry.removableFolder) {
							_menu->addAction(
								TrNow("player_remove_folder"),
								[=] {
									Library::Instance().removeFolder(folderPath);
								},
								&st::menuIconDelete);
						}
					}
					if (!_menu->empty()) {
						_menu->popup(pos);
					} else {
						_menu = nullptr;
					}
				}),
			style::margins(rowLeft, 0, rowRight, pad12)));
	_groups = _groupsWrap->entity();
	_groupsWrap->hide(anim::type::instant);

	// Quick Picks 3x3 square card grid (Online -> YouTube home, like music_online.png).
	_quickPicksWrap = content->add(
		object_ptr<Ui::SlideWrap<QuickPicksGrid>>(
			content,
			object_ptr<QuickPicksGrid>(
				content,
				[=](int index) {
					const auto &tracks = _quickPicks->tracks();
					if (index >= 0 && index < int(tracks.size())) {
						Engine::Instance().playList(
							tracks,
							index,
							TrNow("player_quick_picks"),
							false);
					}
				},
				[=](int index, QPoint pos) {
					const auto &tracks = _quickPicks->tracks();
					if (index < 0 || index >= int(tracks.size())) {
						return;
					}
					const auto track = tracks[index];
					_menu = base::make_unique_q<Ui::PopupMenu>(
						this,
						st::popupMenuWithIcons);
					FillQueueTrackMenu(_menu.get(), _controller, track);
					if (track.isYouTube() && PlayerYouTube()) {
						_menu->addAction(
							TrNow("player_start_radio"),
							[=] { startYouTubeRadio(track); },
							&st::menuIconSoundSelect);
						if (!track.browseId.isEmpty()) {
							const auto bid = track.browseId;
							const auto artist = track.displayArtist();
							_menu->addAction(
								artist.isEmpty() ? TrNow("player_tab_artists") : artist,
								[=] { openYouTubeBrowse(bid, artist); },
								&st::menuIconProfile);
						}
					}
					if (!_menu->empty()) {
						_menu->popup(pos);
					} else {
						_menu = nullptr;
					}
				}),
			style::margins(left, 0, right, pad20)));
	_quickPicks = _quickPicksWrap->entity();
	_quickPicksWrap->hide(anim::type::instant);

	_recHeadingWrap = content->add(
		object_ptr<Ui::SlideWrap<Ui::FlatLabel>>(
			content,
			object_ptr<Ui::FlatLabel>(
				content,
				TrNow("player_recommended"),
				st::mzMusicHeading),
			style::margins(left, 0, right, pad8)));
	_recHeadingWrap->hide(anim::type::instant);

	// Track list (supports both Telegram AudioMsgId and unified QueueTrack).
	_listWrap = content->add(
		object_ptr<Ui::SlideWrap<TrackList>>(
			content,
			object_ptr<TrackList>(content, TrackList::Descriptor{
				.controller = _controller,
				.chats = true,
				.queueMode = true,
				.play = [](AudioMsgId track) {
					::Media::Player::instance()->playPause(track);
				},
				.playIndex = [=](int index) {
					if (index >= 0 && index < int(_displayedLocalTracks.size())) {
						const auto sourceName = !_detailTitle.isEmpty()
							? _detailTitle
							: TrNow("player_tab_tracks");
						Engine::Instance().playList(
							_displayedLocalTracks,
							index,
							sourceName,
							false);
					}
				},
				.moveRow = [=](int from, int to) {
					if (_detailKind == DetailKind::Playlist) {
						Library::Instance().moveTrackInPlaylist(
							_detailKey,
							from,
							to);
					}
				},
				.fillMenu = [=](not_null<Ui::PopupMenu*> menu, int index) {
					fillLocalTrackMenu(menu, index);
				},
			}),
			style::margins(rowLeft, 0, rowRight, padding.bottom())));
	_list = _listWrap->entity();

	_ytErrorWrap = content->add(object_ptr<Ui::SlideWrap<Ui::RpWidget>>(
		content,
		object_ptr<Ui::RpWidget>(content),
		style::margins(left, 0, right, padding.bottom())));
	const auto ytErrBox = _ytErrorWrap->entity();
	_ytErrorLabel = Ui::CreateChild<Ui::FlatLabel>(
		ytErrBox,
		st::mzMusicEmpty);
	_ytRetryBtn = Ui::CreateChild<ActionPill>(
		ytErrBox,
		TrNow("player_download_retry"),
		nullptr,
		ActionPill::Tone::Tonal);
	_ytRetryBtn->setClickedCallback([=] {
		if (_detailKind == DetailKind::YouTubeBrowse && !_detailKey.isEmpty()) {
			openYouTubeBrowse(_detailKey, _detailTitle);
		} else {
			loadYouTubeHome(true);
		}
	});
	ytErrBox->widthValue() | rpl::on_next([=](int w) {
		const auto innerW = std::max(w, 60);
		_ytErrorLabel->resizeToWidth(innerW);
		_ytErrorLabel->moveToLeft(0, 0, w);
		const auto btnY = _ytErrorLabel->height() + st::mzPlayerRowSkip;
		_ytRetryBtn->moveToLeft(0, btnY, w);
		ytErrBox->resize(w, btnY + _ytRetryBtn->height());
	}, ytErrBox->lifetime());
	_ytErrorWrap->hide(anim::type::instant);

	_empty = content->add(object_ptr<Ui::SlideWrap<Ui::FlatLabel>>(
		content,
		object_ptr<Ui::FlatLabel>(content, st::mzMusicEmpty),
		style::margins(left, 0, right, padding.bottom())));
	_empty->hide(anim::type::instant);

	_list->edgeReached(
	) | rpl::on_next([=] {
		if (_section != Section::Online && _query.isEmpty()) {
			return;
		}
		if (!_query.isEmpty()
			&& _searchCoord.sourceFilter() != SearchSource::All
			&& _searchCoord.sourceFilter() != SearchSource::Telegram) {
			return;
		}
		if (_loaded || _requestId || std::exchange(_loadScheduled, true)) {
			return;
		}
		InvokeQueued(this, [=] {
			_loadScheduled = false;
			loadMoreTelegram();
		});
	}, _list->lifetime());
	_list->rowSelected(
	) | rpl::on_next([=](int index) {
		const auto top = _listWrap->y() + _list->rowTop(index);
		_scroll->scrollToY(ScrollToShow(
			_scroll->scrollTop(),
			_scroll->height(),
			top,
			top + _list->rowHeight()));
	}, _list->lifetime());
	_list->selectionChanges(
	) | rpl::on_next([=] {
		refreshMultiSelectBar();
	}, _list->lifetime());
}

void Music::setupUpdates() {
	auto &lib = Library::Instance();
	rpl::merge(
		lib.libraryChanges(),
		lib.playlistsChanges()
	) | rpl::on_next([=] {
		scheduleRefresh();
	}, lifetime());

	DownloadManager::Instance().changes(
	) | rpl::on_next([=] {
		refreshDownloadsCard();
		_list->update();
	}, lifetime());
	ListeningStats::Instance().changes(
	) | rpl::on_next([=] {
		if (_section == Section::Recap) {
			refreshView();
		}
	}, lifetime());
	refreshDownloadsCard();

	_session->data().itemRemoved(
	) | rpl::on_next([=](not_null<const HistoryItem*> item) {
		const auto id = item->fullId();
		if (_knownSet.remove(id)) {
			_known.erase(ranges::remove(_known, id), end(_known));
		}
		if (_resultsSet.remove(id)) {
			_results.erase(ranges::remove(_results, id), end(_results));
			scheduleRefresh();
		}
	}, lifetime());

	auto &manager = Core::App().downloadManager();
	rpl::merge(
		manager.loadedAdded() | rpl::to_empty,
		manager.loadedRemoved() | rpl::to_empty,
		manager.loadedResolveDone()
	) | rpl::filter([=] {
		return (_section == Section::Online)
			&& (_onlineSub == OnlineSub::Downloads);
	}) | rpl::on_next([=] {
		scheduleRefresh();
	}, lifetime());
}

void Music::openSection(Section section) {
	if (!_query.isEmpty()) {
		_queryTimer.cancel();
		_query.clear();
		_search->clear();
		_searchCoord.clear();
	}
	_section = section;
	_detailKind = DetailKind::None;
	_detailKey.clear();
	_detailTitle.clear();
	_browseStack.clear();
	_peer = nullptr;
	_scroll->scrollToY(0);
	if (_section == Section::Online) {
		if (PlayerYouTube() && _onlineSub == OnlineSub::YouTube) {
			loadYouTubeHome(false);
		} else if (_results.empty() && !_requestId) {
			restartTelegram();
		}
	}
	refreshView();
}

void Music::openOnlineSub(OnlineSub sub) {
	_section = Section::Online;
	_onlineSub = sub;
	_detailKind = DetailKind::None;
	_detailKey.clear();
	_detailTitle.clear();
	_browseStack.clear();
	_peer = nullptr;
	_scroll->scrollToY(0);
	if (sub == OnlineSub::YouTube) {
		if (PlayerYouTube()) {
			loadYouTubeHome(false);
		}
	} else {
		restartTelegram();
	}
	refreshView();
}

void Music::openYouTubeBrowse(const QString &browseId, const QString &title) {
	if (!PlayerYouTube() || browseId.isEmpty()) {
		return;
	}
	_section = Section::Online;
	_detailKind = DetailKind::YouTubeBrowse;
	_detailKey = browseId;
	_detailTitle = title;
	_browseLoading = true;
	_browseError.clear();
	_scroll->scrollToY(0);
	refreshView();

	const auto guard = base::make_weak(this);
	YouTubeClient::Instance().fetchBrowse(
		browseId,
		[=](YouTubeBrowsePage page) {
			if (!guard || _detailKey != browseId) return;
			_browseLoading = false;
			_detailTitle = page.title.isEmpty() ? title : page.title;
			_browseStack.push_back(std::move(page));
			refreshView();
		},
		[=](QString err) {
			if (!guard || _detailKey != browseId) return;
			_browseLoading = false;
			_browseError = err;
			refreshView();
		});
}

void Music::startYouTubeRadio(const QueueTrack &seed) {
	if (!PlayerYouTube() || seed.videoId.isEmpty()) {
		return;
	}
	Engine::Instance().startRadio(seed, TrNow("player_start_radio"));
}

void Music::loadYouTubeHome(bool forceRefresh) {
	if (!PlayerYouTube()) {
		return;
	}
	if (_ytHomeLoading && !forceRefresh) {
		return;
	}
	if (!_ytHomeLoaded && !forceRefresh) {
		auto cached = YouTubeClient::Instance().loadCachedHome();
		if (!cached.empty()) {
			_ytHomeItems = std::move(cached);
			_ytHomeLoaded = true;
		}
	}
	_ytHomeLoading = true;
	_ytHomeError.clear();
	refreshView();
	const auto guard = base::make_weak(this);
	YouTubeClient::Instance().fetchHome(
		[=](std::vector<SearchItem> items) {
			if (!guard) return;
			_ytHomeLoading = false;
			_ytHomeLoaded = true;
			if (!items.empty()) {
				_ytHomeItems = std::move(items);
			}
			refreshView();
		},
		[=](QString err) {
			if (!guard) return;
			_ytHomeLoading = false;
			_ytHomeError = err;
			refreshView();
		},
		forceRefresh);
}

void Music::openPeer(not_null<PeerData*> peer) {
	if (peer->isSelf()) {
		openOnlineSub(OnlineSub::Saved);
		return;
	}
	_section = Section::Online;
	_onlineSub = OnlineSub::Overview;
	_detailKind = DetailKind::TelegramPeer;
	_detailTitle = PeerTitle(peer);
	_peer = peer;
	_scroll->scrollToY(0);
	restartTelegram();
	refreshView();
}

void Music::openDetail(
		DetailKind kind,
		const QString &key,
		const QString &title) {
	_detailKind = kind;
	_detailKey = key;
	_detailTitle = title;
	_scroll->scrollToY(0);
	refreshView();
}

void Music::openArtist(const QueueTrack &track) {
	const auto artist = track.displayArtist().trimmed();
	if (artist.isEmpty()) {
		return;
	}
	for (const auto &group : GroupArtists(
			Library::Instance().tracks(),
			QString())) {
		if (!group.title.compare(artist, Qt::CaseInsensitive)) {
			openSection(Section::Artists);
			openDetail(DetailKind::Artist, group.key, group.title);
			return;
		}
	}
	if (track.isYouTube() && PlayerYouTube() && !track.browseId.isEmpty()) {
		openSection(Section::Online);
		openYouTubeBrowse(track.browseId, artist);
		return;
	}
	openSection(Section::Online);
	setSearchQuery(artist);
}

void Music::closeDetail() {
	if (_detailKind == DetailKind::YouTubeBrowse && _browseStack.size() > 1) {
		_browseStack.pop_back();
		const auto &top = _browseStack.back();
		_detailKey = top.browseId;
		_detailTitle = top.title;
		_scroll->scrollToY(0);
		refreshView();
		return;
	}
	_browseStack.clear();
	_detailKind = DetailKind::None;
	_detailKey.clear();
	_detailTitle.clear();
	if (_peer) {
		_peer = nullptr;
		restartTelegram();
	}
	_scroll->scrollToY(0);
	refreshView();
}

void Music::queryChanged() {
	if (_search->getLastText().trimmed().isEmpty()) {
		applyQuery();
	} else {
		_queryTimer.callOnce(kSearchTimeout);
	}
}

void Music::applyQuery() {
	_queryTimer.cancel();
	const auto query = _search->getLastText().trimmed();
	if (_query != query) {
		_query = query;
		_scroll->scrollToY(0);
		if (_query.isEmpty()) {
			_searchCoord.clear();
			if (_section == Section::Online) {
				restartTelegram();
			}
		} else {
			runUnifiedSearch();
		}
		refreshView();
	}
}

void Music::setSearchKind(SearchKind kind) {
	if (_searchCoord.kindFilter() == kind) {
		return;
	}
	_searchCoord.setFilter(_searchCoord.sourceFilter(), kind);
	refreshView();
}

void Music::setSearchSource(SearchSource source) {
	if (_searchCoord.sourceFilter() == source) {
		return;
	}
	_searchCoord.setFilter(source, _searchCoord.kindFilter());
	_sourceBtn->setText(SearchSourceLabel(source));
	if (!_query.isEmpty()) {
		runUnifiedSearch();
	}
	refreshView();
}

void Music::showSearchSourceMenu() {
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	const auto cur = _searchCoord.sourceFilter();
	const auto add = [&](SearchSource src) {
		_menu->addAction(
			SearchSourceLabel(src),
			[=] { setSearchSource(src); },
			(src == cur) ? &st::mediaPlayerMenuCheck : nullptr);
	};
	add(SearchSource::All);
	add(SearchSource::Local);
	add(SearchSource::Telegram);
	add(SearchSource::YouTube);
	_menu->popup(QCursor::pos());
}

void Music::runUnifiedSearch() {
	const auto src = _searchCoord.sourceFilter();
	const auto kind = _searchCoord.kindFilter();
	const auto gen = _searchCoord.startSearch(_query, src, kind);
	_telegramSearchGen = gen;

	// 1. Instant local results (tracks, albums, artists).
	if (src == SearchSource::All || src == SearchSource::Local) {
		const auto &lib = Library::Instance();
		std::vector<SearchItem> localItems;
		for (const auto &a : GroupArtists(lib.tracks(), _query)) {
			SearchItem it;
			it.kind = SearchKind::Artists;
			it.source = TrackSource::Local;
			it.id = u"local_artist:"_q + a.key;
			it.browseId = a.key;
			it.title = a.title;
			it.track.id = a.coverTrackId;
			it.sourceLabel = TrNow("player_source_local");
			localItems.push_back(std::move(it));
		}
		for (const auto &al : GroupAlbums(lib.tracks(), _query)) {
			SearchItem it;
			it.kind = SearchKind::Albums;
			it.source = TrackSource::Local;
			it.id = u"local_album:"_q + al.key;
			it.browseId = al.key;
			it.title = al.title;
			it.artist = al.subtitle;
			it.track.id = al.coverTrackId;
			it.sourceLabel = TrNow("player_source_local");
			localItems.push_back(std::move(it));
		}
		for (const auto &t : SelectLibraryTracks(lib.tracks(), lib.sort(), _query)) {
			SearchItem it;
			it.kind = SearchKind::Tracks;
			it.source = TrackSource::Local;
			it.id = t.id;
			it.title = t.displayTitle();
			it.artist = t.displayArtist();
			it.album = t.album;
			it.durationMs = t.durationMs;
			it.sourceLabel = TrNow("player_source_local");
			it.track = t.toQueueTrack();
			localItems.push_back(std::move(it));
		}
		_searchCoord.acceptResults(gen, TrackSource::Local, std::move(localItems), false);
	}

	// 2. Cached Telegram matches immediately + async global search with pagination.
	if (src == SearchSource::All || src == SearchSource::Telegram) {
		std::vector<SearchItem> cachedTg;
		auto &owner = _session->data();
		for (const auto &id : _known) {
			const auto track = TrackFromItem(owner.message(id));
			if (track && matchesTelegram(track)) {
				auto qt = Engine::Instance().trackFromTelegram(track);
				SearchItem it;
				it.kind = SearchKind::Tracks;
				it.source = TrackSource::Telegram;
				it.id = qt.id;
				it.title = qt.displayTitle();
				it.artist = qt.displayArtist();
				it.durationMs = qt.durationMs;
				it.sourceLabel = qt.sourceLabel.isEmpty()
					? TrNow("player_source_telegram")
					: qt.sourceLabel;
				it.track = std::move(qt);
				cachedTg.push_back(std::move(it));
			}
		}
		if (!cachedTg.empty()) {
			_searchCoord.acceptResults(gen, TrackSource::Telegram, std::move(cachedTg), false);
		}
		_searchCoord.markLoading(gen, TrackSource::Telegram, true);
		restartTelegram();
	} else {
		_api.request(base::take(_requestId)).cancel();
	}

	// 3. YouTube Music search (only when user consented!).
	if (PlayerYouTube()
		&& (src == SearchSource::All || src == SearchSource::YouTube)) {
		_searchCoord.markLoading(gen, TrackSource::YouTube, true);
		const auto guard = base::make_weak(this);
		YouTubeClient::Instance().search(
			_query,
			kind,
			[=](std::vector<SearchItem> items) {
				if (!guard) return;
				if (_searchCoord.acceptResults(gen, TrackSource::YouTube, std::move(items), false)) {
					refreshView();
				}
			},
			[=](QString) {
				if (!guard) return;
				if (_searchCoord.markError(gen, TrackSource::YouTube, TrNow("player_source_youtube"))) {
					refreshView();
				}
			});
	}
}

void Music::pickAndAddFolder() {
	const auto start = QStandardPaths::writableLocation(
		QStandardPaths::MusicLocation);
	const auto chosen = QFileDialog::getExistingDirectory(
		this,
		TrNow("player_add_folder"),
		start.isEmpty() ? QDir::homePath() : start);
	if (chosen.isEmpty()) {
		return;
	}
	if (Library::Instance().addFolder(chosen)) {
		_controller->showToast(TrNow("player_folder_added"));
	}
}

void Music::showSortMenu() {
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	const auto current = Library::Instance().sort();
	const auto add = [&](LibrarySort sort) {
		_menu->addAction(
			SortLabel(sort),
			[=] { Library::Instance().setSort(sort); },
			(sort == current) ? &st::mediaPlayerMenuCheck : nullptr);
	};
	add(LibrarySort::Title);
	add(LibrarySort::Artist);
	add(LibrarySort::Album);
	add(LibrarySort::Newest);
	add(LibrarySort::Duration);
	_menu->popup(QCursor::pos());
}

void Music::playDisplayedTracks(bool shuffle) {
	if (!_list->usesQueueTracks()) {
		const auto tgTracks = collectTelegramTracks();
		if (tgTracks.empty()) {
			return;
		}
		std::vector<QueueTrack> unified;
		unified.reserve(tgTracks.size());
		for (const auto &id : tgTracks) {
			unified.push_back(Engine::Instance().trackFromTelegram(id));
		}
		Engine::Instance().playList(
			std::move(unified),
			0,
			_detailTitle.isEmpty() ? TrNow("player_tab_online") : _detailTitle,
			shuffle);
		return;
	}
	if (_displayedLocalTracks.empty()) {
		return;
	}
	Engine::Instance().playList(
		_displayedLocalTracks,
		0,
		_detailTitle.isEmpty() ? TrNow("player_tab_tracks") : _detailTitle,
		shuffle);
}

void Music::triggerRefresh() {
	Library::Instance().rescan();
	if (_section == Section::Online) {
		if (_onlineSub == OnlineSub::YouTube && PlayerYouTube()) {
			loadYouTubeHome(true);
		} else {
			restartTelegram();
		}
	}
}

PeerData *Music::searchPeer() const {
	return (_section == Section::Online && _onlineSub == OnlineSub::Saved)
		? _session->user().get()
		: _peer;
}

void Music::restartTelegram() {
	_api.request(base::take(_requestId)).cancel();
	_results.clear();
	_resultsSet.clear();
	_offsetRate = 0;
	_offsetPosition = {};
	_offsetId = ServerMaxMsgId - 1;
	_pages = 0;
	_loaded = (_onlineSub == OnlineSub::Downloads);
	loadMoreTelegram();
}

void Music::loadMoreTelegram() {
	if (_loaded || _requestId) {
		return;
	} else if (const auto peer = searchPeer()) {
		requestInPeer(peer);
	} else {
		requestGlobal();
	}
}

void Music::requestGlobal() {
	auto request = Api::PrepareGlobalMediaRequest(
		_session,
		_offsetRate,
		_offsetPosition,
		kMusic,
		_query);
	if (!request) {
		_loaded = true;
		return;
	}
	_requestId = _api.request(
		std::move(*request)
	).done([=](const MTPmessages_Messages &data) {
		const auto result = Api::ParseGlobalMediaResult(
			_session,
			data,
			false);
		if (!result.offsetPosition
			|| (result.offsetPosition == _offsetPosition)) {
			_loaded = true;
		} else {
			_offsetPosition = result.offsetPosition;
			_offsetRate = result.offsetRate;
		}
		auto ids = std::vector<FullMsgId>();
		ids.reserve(result.messageIds.size());
		for (const auto &position : result.messageIds) {
			ids.push_back(position.fullId);
		}
		addReceived(ids);
		received();
	}).fail([=] {
		failed();
	}).send();
}

void Music::requestInPeer(not_null<PeerData*> peer) {
	auto request = Api::PrepareSearchRequest(
		peer,
		MsgId(0),
		PeerId(0),
		kMusic,
		_query,
		_offsetId,
		Data::LoadDirection::Before);
	if (!request) {
		_loaded = true;
		return;
	}
	const auto offsetId = _offsetId;
	_requestId = _api.request(
		std::move(*request)
	).done([=](const Api::SearchRequestResult &data) {
		const auto result = Api::ParseSearchResult(
			peer,
			kMusic,
			offsetId,
			Data::LoadDirection::Before,
			data);
		auto ids = std::vector<FullMsgId>();
		ids.reserve(result.messageIds.size());
		for (const auto &id : result.messageIds) {
			ids.push_back(FullMsgId(peer->id, id));
			_offsetId = std::min(_offsetId, id);
		}
		ranges::sort(ids, std::greater<>(), &FullMsgId::msg);
		if (_offsetId >= offsetId) {
			_loaded = true;
		}
		addReceived(ids);
		received();
	}).fail([=] {
		failed();
	}).send();
}

void Music::addReceived(const std::vector<FullMsgId> &ids) {
	const auto peers = !searchPeer()
		&& _query.isEmpty()
		&& (_pages < kPeersFromPages);
	auto &owner = _session->data();
	for (const auto &id : ids) {
		const auto item = owner.message(id);
		if (!TrackFromItem(item)) {
			continue;
		}
		if (_resultsSet.emplace(id).second) {
			_results.push_back(id);
		}
		if (_knownSet.emplace(id).second) {
			_known.push_back(id);
		}
		const auto peer = item->history()->peer;
		if (peers
			&& (int(_withMusic.size()) < kPeersLimit)
			&& !ranges::contains(_withMusic, peer)) {
			_withMusic.push_back(peer);
		}
	}
	++_pages;
}

void Music::received() {
	_requestId = 0;
	if (!_query.isEmpty() && _telegramSearchGen == _searchCoord.generation()) {
		std::vector<SearchItem> tgItems;
		auto &owner = _session->data();
		for (const auto &id : _results) {
			if (const auto track = TrackFromItem(owner.message(id))) {
				auto qt = Engine::Instance().trackFromTelegram(track);
				SearchItem it;
				it.kind = SearchKind::Tracks;
				it.source = TrackSource::Telegram;
				it.id = qt.id;
				it.title = qt.displayTitle();
				it.artist = qt.displayArtist();
				it.durationMs = qt.durationMs;
				it.sourceLabel = qt.sourceLabel.isEmpty()
					? TrNow("player_source_telegram")
					: qt.sourceLabel;
				it.track = std::move(qt);
				tgItems.push_back(std::move(it));
			}
		}
		_searchCoord.acceptResults(
			_telegramSearchGen,
			TrackSource::Telegram,
			std::move(tgItems),
			false);
		refreshView();
		return;
	}
	if (_section == Section::Online) {
		refreshView();
		if (_results.empty()) {
			loadMoreTelegram();
		}
	}
}

void Music::failed() {
	_requestId = 0;
	_loaded = true;
	if (!_query.isEmpty() && _telegramSearchGen == _searchCoord.generation()) {
		_searchCoord.markError(
			_telegramSearchGen,
			TrackSource::Telegram,
			TrNow("player_source_telegram"));
		refreshView();
		return;
	}
	if (_section == Section::Online) {
		refreshView();
	}
}

void Music::scheduleRefresh() {
	if (std::exchange(_refreshScheduled, true)) {
		return;
	}
	InvokeQueued(this, [=] {
		_refreshScheduled = false;
		refreshView();
	});
}

bool Music::matchesTelegram(const AudioMsgId &track) const {
	const auto peer = TrackPeer(track);
	return MatchesQuery({
		TrackTitle(track),
		TrackArtist(track),
		peer ? PeerTitle(peer) : QString(),
	}, _query);
}

std::vector<AudioMsgId> Music::collectTelegramDownloads() const {
	auto result = std::vector<AudioMsgId>();
	for (const auto id : Core::App().downloadManager().loadedList()) {
		if (!id->object) {
			continue;
		}
		const auto item = id->object->item;
		const auto document = id->object->document;
		if (!document
			|| !document->isSong()
			|| (&document->session() != _session)) {
			continue;
		}
		const auto track = AudioMsgId(document, item->fullId());
		if (_query.isEmpty() || matchesTelegram(track)) {
			result.push_back(track);
		}
	}
	ranges::reverse(result);
	return result;
}

std::vector<AudioMsgId> Music::collectTelegramTracks() const {
	if (_onlineSub == OnlineSub::Downloads) {
		return collectTelegramDownloads();
	}
	auto &owner = _session->data();
	auto result = std::vector<AudioMsgId>();
	auto added = base::flat_set<FullMsgId>();
	if (!_query.isEmpty()) {
		const auto peer = searchPeer();
		for (const auto &id : _known) {
			if (peer && (id.peer != peer->id)) {
				continue;
			}
			const auto track = TrackFromItem(owner.message(id));
			if (track && matchesTelegram(track)) {
				added.emplace(id);
				result.push_back(track);
			}
		}
	}
	for (const auto &id : _results) {
		if (added.contains(id)) {
			continue;
		} else if (const auto track = TrackFromItem(owner.message(id))) {
			result.push_back(track);
		}
	}
	return result;
}

std::vector<QueueTrack> Music::collectDisplayedLocalTracks() const {
	const auto &lib = Library::Instance();
	std::vector<QueueTrack> result;
	if (_detailKind == DetailKind::Favorites) {
		return lib.playlists().resolve(
			lib.playlists().favorites(),
			lib.tracks(),
			_query);
	}
	if (_detailKind == DetailKind::Playlist) {
		if (const auto *pl = lib.playlists().find(_detailKey)) {
			return lib.playlists().resolve(pl->trackIds, lib.tracks(), _query);
		}
		return result;
	}
	if (_detailKind == DetailKind::Album) {
		for (const auto &g : GroupAlbums(lib.tracks())) {
			if (g.key == _detailKey) {
				const auto filtered = SelectLibraryTracks(
					g.tracks,
					LibrarySort::Album,
					_query);
				for (const auto &t : filtered) {
					result.push_back(t.toQueueTrack());
				}
				break;
			}
		}
		return result;
	}
	if (_detailKind == DetailKind::Artist) {
		for (const auto &g : GroupArtists(lib.tracks())) {
			if (g.key == _detailKey) {
				const auto filtered = SelectLibraryTracks(
					g.tracks,
					LibrarySort::Artist,
					_query);
				for (const auto &t : filtered) {
					result.push_back(t.toQueueTrack());
				}
				break;
			}
		}
		return result;
	}
	if (_detailKind == DetailKind::Folder) {
		const auto home = QDir::homePath();
		const auto music = QStandardPaths::writableLocation(
			QStandardPaths::MusicLocation);
		for (const auto &g : GroupFolders(lib.tracks(), home, music)) {
			if (g.key == _detailKey) {
				const auto filtered = SelectLibraryTracks(
					g.tracks,
					LibrarySort::Title,
					_query);
				for (const auto &t : filtered) {
					result.push_back(t.toQueueTrack());
				}
				break;
			}
		}
		return result;
	}
	// Root Tracks tab.
	const auto sorted = SelectLibraryTracks(lib.tracks(), lib.sort(), _query);
	result.reserve(sorted.size());
	for (const auto &t : sorted) {
		result.push_back(t.toQueueTrack());
	}
	return result;
}

void Music::fillLocalTrackMenu(not_null<Ui::PopupMenu*> menu, int index) {
	if (_section == Section::Online
		&& _onlineSub != OnlineSub::YouTube
		&& _detailKind != DetailKind::YouTubeBrowse
		&& _query.isEmpty()) {
		const auto &tg = _list->tracks();
		if (index >= 0 && index < int(tg.size())) {
			FillTrackMenu(menu, _controller, tg[index]);
		}
		return;
	}
	if (index < 0 || index >= int(_displayedLocalTracks.size())) {
		return;
	}
	const auto track = _displayedLocalTracks[index];
	menu->addAction(
		TrNow("player_select_tracks"),
		[=] {
			_list->setSelectionMode(true);
			_list->toggleChecked(index);
		},
		&st::menuIconSelect);
	FillQueueTrackMenu(menu, _controller, track);
	if (track.isYouTube() && PlayerYouTube()) {
		menu->addAction(
			TrNow("player_start_radio"),
			[=] { startYouTubeRadio(track); },
			&st::menuIconSoundSelect);
		if (!track.browseId.isEmpty()) {
			const auto bid = track.browseId;
			const auto artist = track.displayArtist();
			menu->addAction(
				artist.isEmpty() ? TrNow("player_tab_artists") : artist,
				[=] { openYouTubeBrowse(bid, artist); },
				&st::menuIconProfile);
		}
	}
	if (_detailKind == DetailKind::Playlist) {
		const auto pid = _detailKey;
		const auto tid = track.id;
		if (index > 0) {
			menu->addAction(
				TrNow("player_move_up"),
				[=] { Library::Instance().moveTrackInPlaylist(pid, index, index - 1); },
				&st::menuIconOrderNumber);
		}
		if (index + 1 < int(_displayedLocalTracks.size())) {
			menu->addAction(
				TrNow("player_move_down"),
				[=] { Library::Instance().moveTrackInPlaylist(pid, index, index + 1); },
				&st::menuIconOrderNumber);
		}
		menu->addAction(
			TrNow("player_remove_from_playlist"),
			[=] { Library::Instance().removeTrackFromPlaylist(pid, tid); },
			&st::menuIconDelete);
	}
}

void Music::refreshRailSelection() {
	const auto selected = (!_query.isEmpty() && _detailKind == DetailKind::None)
		? -1
		: [&] {
			switch (_section) {
			case Section::Tracks: return 1;
			case Section::Online: return 2;
			case Section::Playlists: return 3;
			case Section::Albums: return 4;
			case Section::Artists: return 5;
			case Section::Folders: return 6;
			case Section::Recap: return 7;
			}
			return 1;
		}();
	for (auto i = 0, count = int(_rail.size()); i != count; ++i) {
		_rail[i]->setSelected(i == selected);
	}
}

void Music::refreshActionRow() {
	if (!_actionBarWrap || !_list) {
		return;
	}
	const auto inDetail = (_detailKind != DetailKind::None);
	const auto searching = !_query.isEmpty() && !inDetail;
	const auto isYtHome = !searching
		&& (_section == Section::Online)
		&& !inDetail
		&& (_onlineSub == OnlineSub::YouTube);
	const auto showTrackActions = !isYtHome
		&& ((_section == Section::Tracks)
			|| inDetail
			|| (_section == Section::Online)
			|| searching);
	const auto hasTracks = _list->usesQueueTracks()
		? !_displayedLocalTracks.empty()
		: !_list->tracks().empty();

	_backDetailBtn->setVisible(inDetail);
	_playAllBtn->setVisible(showTrackActions && hasTracks);
	_shuffleBtn->setVisible(showTrackActions && hasTracks);
	auto hasYouTubeInList = false;
	for (const auto &t : _displayedLocalTracks) {
		if (t.isYouTube()) {
			hasYouTubeInList = true;
			break;
		}
	}
	_downloadAllBtn->setVisible(
		hasYouTubeInList
		&& PlayerYouTube()
		&& (_detailKind == DetailKind::YouTubeBrowse
			|| _detailKind == DetailKind::Playlist
			|| _detailKind == DetailKind::Favorites));
	_sortBtn->setVisible(_section == Section::Tracks && !inDetail && !searching && hasTracks);
	_newPlaylistBtn->setVisible(!searching && _section == Section::Playlists && !inDetail);
	_renamePlaylistBtn->setVisible(_detailKind == DetailKind::Playlist);
	_deletePlaylistBtn->setVisible(_detailKind == DetailKind::Playlist);
	_addFolderBtn->setVisible(
		!searching
		&& ((_section == Section::Folders && !inDetail)
			|| (_section == Section::Tracks && !inDetail && !hasTracks)));

	const auto bar = _actionBarWrap->entity();
	const auto w = bar->width();
	const auto h = bar->height();
	const auto gap = style::ConvertScale(8);
	const auto showSummary = showTrackActions && hasTracks && _hasSummary;

	// Right-aligned group: [optional Download / Rename / Delete] [Play pill] [Shuffle circle] [Sort circle]
	std::vector<ActionPill*> rightBtns;
	for (auto *btn : {
		_downloadAllBtn,
		_renamePlaylistBtn,
		_deletePlaylistBtn,
		_playAllBtn,
		_shuffleBtn,
		_sortBtn,
	}) {
		if (!btn->isHidden()) {
			rightBtns.push_back(btn);
		}
	}
	auto rightTotalW = 0;
	for (auto i = 0; i != int(rightBtns.size()); ++i) {
		rightTotalW += rightBtns[i]->width() + (i ? gap : 0);
	}
	auto rx = w;
	for (auto i = int(rightBtns.size()) - 1; i >= 0; --i) {
		auto *btn = rightBtns[i];
		rx -= btn->width();
		btn->moveToLeft(std::max(rx, 0), (h - btn->height()) / 2, w);
		rx -= gap;
	}

	// Left-aligned group: Back, standalone action (New playlist / Add folder), or Summary label.
	auto lx = 0;
	auto anyShown = !rightBtns.empty();
	for (auto *btn : { _backDetailBtn, _newPlaylistBtn, _addFolderBtn }) {
		if (!btn->isHidden()) {
			btn->moveToLeft(lx, (h - btn->height()) / 2, w);
			lx += btn->width() + gap;
			anyShown = true;
		}
	}
	if (showSummary) {
		const auto availW = rightBtns.empty()
			? (w - lx)
			: (w - lx - rightTotalW - style::ConvertScale(12));
		if (availW >= style::ConvertScale(60)) {
			_summary->resizeToNaturalWidth(availW);
			_summary->moveToLeft(lx, (h - _summary->height()) / 2, w);
			_summary->show();
			anyShown = true;
		} else {
			_summary->hide();
		}
	} else {
		_summary->hide();
	}
	_actionBarWrap->toggle(anyShown, anim::type::instant);
}

void Music::refreshDownloadsCard() {
	if (!_downloadsCard || !_downloadsCardWrap) {
		return;
	}
	const auto &items = DownloadManager::Instance().items();
	_downloadsCard->setItems(items);
	_downloadsCardWrap->toggle(!items.empty(), anim::type::instant);
	if (_content && _content->width() > 0) {
		_content->resizeToWidth(_content->width());
	}
}

std::vector<QueueTrack> Music::collectSelectedTracks() const {
	auto out = std::vector<QueueTrack>();
	if (!_list) {
		return out;
	}
	const auto indices = _list->selectedIndices();
	out.reserve(indices.size());
	if (_list->usesQueueTracks()) {
		for (const auto idx : indices) {
			if (idx >= 0 && idx < int(_displayedLocalTracks.size())) {
				out.push_back(_displayedLocalTracks[idx]);
			}
		}
	} else {
		const auto &tg = _list->tracks();
		for (const auto idx : indices) {
			if (idx >= 0 && idx < int(tg.size())) {
				out.push_back(Engine::Instance().trackFromTelegram(tg[idx]));
			}
		}
	}
	return out;
}

void Music::showAddSelectedToPlaylistMenu() {
	const auto tracks = collectSelectedTracks();
	if (tracks.empty()) {
		return;
	}
	_menu = base::make_unique_q<Ui::PopupMenu>(this, st::popupMenuWithIcons);
	_menu->addAction(
		TrNow("player_playlist_new"),
		[=] {
			ShowCreatePlaylistBox(_controller, std::nullopt, [=](QString pid) {
				for (const auto &t : tracks) {
					Library::Instance().addTrackToPlaylist(pid, t);
				}
				_list->clearSelection();
			});
		},
		&st::menuIconAdd);
	for (const auto &pl : Library::Instance().playlists().playlists()) {
		const auto pid = pl.id;
		_menu->addAction(
			pl.name,
			[=] {
				for (const auto &t : tracks) {
					Library::Instance().addTrackToPlaylist(pid, t);
				}
				_list->clearSelection();
			},
			&st::menuIconSoundAdd);
	}
	_menu->popup(QCursor::pos());
}

void Music::refreshMultiSelectBar() {
	if (!_multiSelectWrap || !_list) {
		return;
	}
	const auto tracks = collectSelectedTracks();
	const auto shown = !tracks.empty();
	if (!shown) {
		_multiSelectWrap->toggle(false, anim::type::instant);
		return;
	}
	_multiSelectCount->setText(
		TrNow("player_selected_count").arg(int(tracks.size())));
	_multiSelectCount->resizeToNaturalWidth(style::ConvertScale(140));
	auto hasYt = false;
	for (const auto &t : tracks) {
		if (t.isYouTube()) {
			hasYt = true;
			break;
		}
	}
	_msDownloadBtn->setVisible(hasYt && PlayerYouTube());
	const auto bar = _multiSelectWrap->entity();
	const auto w = bar->width();
	const auto gap = style::ConvertScale(8);
	const auto rowH = st::mzMusicSearchHeight;
	auto x = 0;
	auto y = 0;
	_multiSelectCount->moveToLeft(
		x,
		y + (rowH - _multiSelectCount->height()) / 2,
		w);
	x += _multiSelectCount->width() + gap;
	for (auto *btn : {
		_msPlayNextBtn,
		_msAddQueueBtn,
		_msAddPlaylistBtn,
		_msDownloadBtn,
		_msCancelBtn,
	}) {
		if (!btn->isHidden()) {
			if (x > 0 && w > 0 && (x + btn->width() > w)) {
				x = 0;
				y += rowH + gap;
			}
			btn->moveToLeft(x, y + (rowH - btn->height()) / 2, w);
			x += btn->width() + gap;
		}
	}
	const auto neededH = y + rowH;
	if (bar->height() != neededH) {
		bar->resize(w, neededH);
	}
	_multiSelectWrap->toggle(true, anim::type::instant);
}

void Music::setRecapPeriod(ListeningPeriod period) {
	if (_recapPeriod == period) {
		return;
	}
	_recapPeriod = period;
	refreshView();
}

void Music::refreshRecap() {
	if (!_recapBarWrap || !_recapCardWrap || !_recapCard) {
		return;
	}
	const auto shown = (_section == Section::Recap) && _query.isEmpty();
	_recapBarWrap->toggle(shown, anim::type::instant);
	if (!shown) {
		_recapCardWrap->toggle(false, anim::type::instant);
		return;
	}
	const std::array<ListeningPeriod, 5> periods = {
		ListeningPeriod::Day,
		ListeningPeriod::Week,
		ListeningPeriod::Month,
		ListeningPeriod::Season,
		ListeningPeriod::Year,
	};
	const auto bar = _recapBarWrap->entity();
	const auto w = bar->width();
	const auto gap = st::mzPlayerRowSkip;
	auto x = 0;
	for (auto i = 0; i != 5; ++i) {
		_recapPeriodBtns[i]->setSelected(periods[i] == _recapPeriod);
		_recapPeriodBtns[i]->moveToLeft(x, 0, w);
		x += _recapPeriodBtns[i]->width() + gap;
	}
	const auto report = ListeningStats::Instance().buildRecap(_recapPeriod);
	const auto hasData = !report.empty();
	_recapSaveBtn->setVisible(hasData);
	_recapClearBtn->setVisible(hasData);
	if (hasData) {
		const auto rightW = _recapSaveBtn->width() + gap + _recapClearBtn->width();
		if (x + rightW <= w) {
			_recapClearBtn->moveToRight(0, 0, w);
			_recapSaveBtn->moveToRight(_recapClearBtn->width() + gap, 0, w);
		} else {
			_recapSaveBtn->moveToLeft(x, 0, w);
			_recapClearBtn->moveToLeft(x + _recapSaveBtn->width() + gap, 0, w);
		}
	}
	_recapCard->setReport(report);
	_recapCardWrap->toggle(hasData, anim::type::instant);
}

void Music::saveRecapPng() {
	if (!_recapCard || _recapCard->report().empty()) {
		return;
	}
	const auto periodKey = [&] {
		switch (_recapPeriod) {
		case ListeningPeriod::Day: return "player_recap_day";
		case ListeningPeriod::Week: return "player_recap_week";
		case ListeningPeriod::Month: return "player_recap_month";
		case ListeningPeriod::Season: return "player_recap_season";
		case ListeningPeriod::Year: return "player_recap_year";
		}
		return "player_recap_season";
	}();
	const auto defaultDir = QStandardPaths::writableLocation(
		QStandardPaths::PicturesLocation);
	const auto defaultName = (defaultDir.isEmpty() ? QDir::homePath() : defaultDir)
		+ u"/MZGram_Recap.png"_q;
	const auto path = QFileDialog::getSaveFileName(
		this,
		TrNow("player_recap_save_png"),
		defaultName,
		u"PNG (*.png)"_q);
	if (path.isEmpty()) {
		return;
	}
	const auto dark = (st::windowBg->c.lightness() < 128);
	const auto img = ListeningStats::RenderRecapImage(
		_recapCard->report(),
		TrNow("player_recap"),
		TrNow(periodKey),
		TrNow("player_recap_time"),
		TrNow("player_recap_plays"),
		TrNow("player_recap_top_artists"),
		TrNow("player_recap_top_tracks"),
		dark);
	if (img.save(path, "PNG")) {
		_controller->showToast(TrNow("player_recap_saved"));
	}
}

void Music::confirmClearRecap() {
	_controller->show(Ui::MakeConfirmBox({
		.text = TrNow("player_stats_clear_confirm"),
		.confirmed = [=](Fn<void()> close) {
			ListeningStats::Instance().reset();
			close();
			_controller->showToast(TrNow("player_stats_cleared"));
		},
		.confirmText = Tr("player_stats_clear"),
		.cancelText = Tr("button_cancel"),
		.confirmStyle = &st::attentionBoxButton,
	}));
}

void Music::refreshView() {
	refreshRailSelection();

	const auto searching = !_query.isEmpty() && (_detailKind == DetailKind::None);
	_searchFilterWrap->toggle(searching, anim::type::instant);
	if (searching) {
		const auto kind = _searchCoord.kindFilter();
		_kindAllBtn->setSelected(kind == SearchKind::All);
		_kindTracksBtn->setSelected(kind == SearchKind::Tracks);
		_kindAlbumsBtn->setSelected(kind == SearchKind::Albums);
		_kindArtistsBtn->setSelected(kind == SearchKind::Artists);
		_sourceBtn->setText(SearchSourceLabel(_searchCoord.sourceFilter()));
		_sourceBtn->moveToRight(0, 0, _searchFilterWrap->entity()->width());
	}

	const auto isOnline = !searching && (_section == Section::Online);
	_onlineBarWrap->toggle(isOnline && (_detailKind != DetailKind::YouTubeBrowse), anim::type::instant);
	const auto showYtConsent = isOnline
		&& !PlayerYouTube()
		&& (!_ytConsentDismissed || _onlineSub == OnlineSub::YouTube);
	_ytConsentWrap->toggle(showYtConsent, anim::type::instant);
	if (isOnline) {
		_onlineYouTubeBtn->setSelected(_onlineSub == OnlineSub::YouTube);
		_onlineOverviewBtn->setSelected(
			_onlineSub == OnlineSub::Overview && !_peer);
		_onlineSavedBtn->setSelected(_onlineSub == OnlineSub::Saved);
		_onlineDownloadsBtn->setSelected(_onlineSub == OnlineSub::Downloads);
	}

	_displayedLocalTracks.clear();
	_displayedSearchGroups.clear();
	const auto inDetail = (_detailKind != DetailKind::None);
	const auto &lib = Library::Instance();
	const auto home = QDir::homePath();
	const auto musicDir = QStandardPaths::writableLocation(
		QStandardPaths::MusicLocation);

	auto showAlbums = false;
	auto showGroups = false;
	auto showQuickPicks = false;
	auto showRecHeading = false;
	auto showList = false;
	auto emptyNow = false;
	qint64 totalMs = 0;
	int countForSummary = 0;

	if (searching) {
		const auto merged = _searchCoord.mergedResults();
		const auto mixedSources = (_searchCoord.sourceFilter() == SearchSource::All);
		std::vector<GroupList::Entry> groupEntries;
		for (const auto &item : merged) {
			if (item.kind == SearchKind::Tracks) {
				auto qt = item.track;
				if (mixedSources) {
					qt.sourceLabel = (item.source == TrackSource::Local)
						? TrNow("player_source_local")
						: (item.source == TrackSource::Telegram)
						? TrNow("player_source_telegram")
						: TrNow("player_source_youtube");
				}
				totalMs += std::max<qint64>(0, qt.durationMs);
				_displayedLocalTracks.push_back(std::move(qt));
			} else {
				_displayedSearchGroups.push_back(item);
				groupEntries.push_back({
					.key = item.id,
					.title = item.title,
					.subtitle = JoinWithDot(
						item.artist,
						(item.kind == SearchKind::Albums)
							? TrNow("player_tab_albums")
							: TrNow("player_tab_artists")),
					.trailing = mixedSources ? item.sourceLabel : QString(),
					.coverTrackId = (item.source == TrackSource::Local)
						? item.track.id
						: QString(),
					.coverUrl = item.coverUrl,
					.icon = (item.kind == SearchKind::Albums)
						? &st::menuIconSoundOn
						: &st::menuIconProfile,
				});
			}
		}
		if (!groupEntries.empty()) {
			_groups->setEntries(std::move(groupEntries));
			showGroups = true;
		}
		if (!_displayedLocalTracks.empty()) {
			_list->setQueueTracks(_displayedLocalTracks, -1);
			showList = true;
		}
		countForSummary = int(_displayedLocalTracks.size());
		emptyNow = !showGroups && !showList;

		QStringList failedSources;
		for (const auto src : { TrackSource::Local, TrackSource::Telegram, TrackSource::YouTube }) {
			if (const auto err = _searchCoord.errorFor(src); !err.isEmpty()) {
				failedSources.push_back(err);
			}
		}
		if (!failedSources.isEmpty()) {
			_searchNoticeWrap->entity()->setText(
				TrNow("player_search_partial_error").arg(failedSources.join(u", "_q)));
			_searchNoticeWrap->show(anim::type::instant);
		} else {
			_searchNoticeWrap->hide(anim::type::instant);
		}
	} else {
		_searchNoticeWrap->hide(anim::type::instant);
	}

	if (searching) {
		// Already populated above.
	} else if (isOnline && _detailKind == DetailKind::YouTubeBrowse) {
		const auto hasPage = !_browseStack.empty()
			&& (_detailKey.isEmpty() || _browseStack.back().browseId == _detailKey);
		if (hasPage) {
			const auto &page = _browseStack.back();
			std::vector<GroupList::Entry> groupEntries;
			const auto addGroups = [&](const std::vector<SearchItem> &src, const QString &label) {
				for (const auto &it : src) {
					_displayedSearchGroups.push_back(it);
					groupEntries.push_back({
						.key = it.id,
						.title = it.title,
						.subtitle = JoinWithDot(it.artist, label),
						.coverUrl = it.coverUrl,
						.icon = (it.kind == SearchKind::Artists)
							? &st::menuIconProfile
							: &st::menuIconSoundOn,
					});
				}
			};
			if (!page.artistBrowseId.isEmpty() && !page.isArtist) {
				SearchItem art;
				art.kind = SearchKind::Artists;
				art.source = TrackSource::YouTube;
				art.id = u"yt:artist:"_q + page.artistBrowseId;
				art.browseId = page.artistBrowseId;
				art.title = page.artistName;
				addGroups({ art }, TrNow("player_tab_artists"));
			}
			addGroups(page.albums, TrNow("player_tab_albums"));
			addGroups(page.singles, TrNow("player_yt_singles"));
			addGroups(page.similarArtists, TrNow("player_yt_similar"));
			if (!groupEntries.empty()) {
				_groups->setEntries(std::move(groupEntries));
				showGroups = true;
			}
			for (const auto &tr : page.tracks) {
				if (tr.track.valid()) {
					totalMs += std::max<qint64>(0, tr.track.durationMs);
					_displayedLocalTracks.push_back(tr.track);
				}
			}
			if (!_displayedLocalTracks.empty()) {
				_list->setQueueTracks(_displayedLocalTracks, -1);
				showList = true;
			}
			countForSummary = int(_displayedLocalTracks.size());
			emptyNow = !showGroups && !showList;
		} else {
			emptyNow = true;
		}
	} else if (isOnline && _onlineSub == OnlineSub::YouTube) {
		if (PlayerYouTube()) {
			std::vector<GroupList::Entry> groupEntries;
			std::vector<QueueTrack> ytTracks;
			for (const auto &it : _ytHomeItems) {
				if (it.kind == SearchKind::Tracks && it.track.valid()) {
					totalMs += std::max<qint64>(0, it.track.durationMs);
					ytTracks.push_back(it.track);
				} else if (!it.browseId.isEmpty()) {
					_displayedSearchGroups.push_back(it);
					groupEntries.push_back({
						.key = it.id,
						.title = it.title,
						.subtitle = it.artist,
						.coverUrl = it.coverUrl,
						.icon = (it.kind == SearchKind::Artists)
							? &st::menuIconProfile
							: &st::menuIconSoundOn,
					});
				}
			}
			if (!groupEntries.empty()) {
				_groups->setEntries(std::move(groupEntries));
				showGroups = true;
			}
			if (!ytTracks.empty()) {
				const auto total = int(ytTracks.size());
				const auto quickPages = (total >= 28) ? 3 : (total >= 19) ? 2 : 1;
				const auto quickCount = std::min(total, quickPages * 9);
				std::vector<QueueTrack> quickTracks(
					ytTracks.begin(),
					ytTracks.begin() + quickCount);
				const auto seedArtist = quickTracks.front().displayArtist();
				const auto sub = seedArtist.isEmpty()
					? TrNow("player_quick_picks_sub")
					: JoinWithDot(TrNow("player_quick_picks_sub"), seedArtist);
				_quickPicks->setTracks(std::move(quickTracks), sub);
				showQuickPicks = true;
				if (total > quickCount) {
					_displayedLocalTracks.assign(
						ytTracks.begin() + quickCount,
						ytTracks.end());
					_list->setQueueTracks(_displayedLocalTracks, -1);
					showRecHeading = true;
					showList = true;
				}
			}
			countForSummary = int(ytTracks.size());
			emptyNow = !showGroups && !showQuickPicks && !showList;
		} else {
			emptyNow = false; // Consent card already shown.
		}
	} else if (isOnline) {
		const auto tg = collectTelegramTracks();
		countForSummary = int(tg.size());
		for (const auto &t : tg) {
			if (const auto d = t.audio()) {
				totalMs += std::max<qint64>(0, d->duration());
			}
		}
		_list->setTracks(tg);
		showList = !tg.empty();
		emptyNow = tg.empty();
	} else if (_section == Section::Tracks || inDetail) {
		_displayedLocalTracks = collectDisplayedLocalTracks();
		countForSummary = int(_displayedLocalTracks.size());
		for (const auto &t : _displayedLocalTracks) {
			totalMs += std::max<qint64>(0, t.durationMs);
		}
		const auto activeCur = Engine::Instance().currentTrack();
		auto activeIdx = -1;
		if (activeCur) {
			for (auto i = 0; i < int(_displayedLocalTracks.size()); ++i) {
				if (_displayedLocalTracks[i].id == activeCur->id) {
					activeIdx = i;
					break;
				}
			}
		}
		_list->setQueueTracks(_displayedLocalTracks, activeIdx);
		showList = !_displayedLocalTracks.empty();
		emptyNow = _displayedLocalTracks.empty();
	} else if (_section == Section::Playlists) {
		std::vector<GroupList::Entry> entries;
		const auto favTracks = lib.playlists().resolve(
			lib.playlists().favorites(),
			lib.tracks(),
			_query);
		if (_query.isEmpty() || !favTracks.empty()) {
			entries.push_back({
				.key = u"__favorites__"_q,
				.title = TrNow("player_favorites"),
				.subtitle = TrNow("player_tracks_count").arg(int(favTracks.size())),
				.icon = &st::menuIconFave,
			});
		}
		for (const auto &pl : lib.playlists().playlists()) {
			const auto resolved = lib.playlists().resolve(
				pl.trackIds,
				lib.tracks());
			if (!_query.isEmpty()
				&& !MatchesQuery({ pl.name }, _query)) {
				continue;
			}
			entries.push_back({
				.key = pl.id,
				.title = pl.name,
				.subtitle = TrNow("player_tracks_count").arg(int(resolved.size())),
				.icon = &st::menuIconSoundAdd,
				.customPlaylist = true,
			});
		}
		countForSummary = int(entries.size());
		_groups->setEntries(std::move(entries));
		showGroups = (countForSummary > 0);
		emptyNow = !showGroups;
	} else if (_section == Section::Albums) {
		auto albums = GroupAlbums(lib.tracks(), _query);
		countForSummary = int(albums.size());
		_albums->setAlbums(std::move(albums));
		showAlbums = (countForSummary > 0);
		emptyNow = !showAlbums;
	} else if (_section == Section::Artists) {
		const auto artists = GroupArtists(lib.tracks(), _query);
		std::vector<GroupList::Entry> entries;
		entries.reserve(artists.size());
		for (const auto &a : artists) {
			entries.push_back({
				.key = a.key,
				.title = a.title,
				.subtitle = FormatSummaryLine(
					int(a.tracks.size()),
					a.totalDurationMs),
				.coverTrackId = a.coverTrackId,
				.icon = &st::menuIconProfile,
			});
		}
		countForSummary = int(entries.size());
		_groups->setEntries(std::move(entries));
		showGroups = (countForSummary > 0);
		emptyNow = !showGroups;
	} else if (_section == Section::Folders) {
		const auto groups = GroupFolders(lib.tracks(), home, musicDir, _query);
		const auto dlFolder = lib.downloadsFolder();
		std::vector<GroupList::Entry> entries;
		entries.reserve(groups.size());
		for (const auto &g : groups) {
			const auto isDownload = (QDir::cleanPath(g.key).compare(
				QDir::cleanPath(dlFolder),
				Qt::CaseInsensitive) == 0);
			entries.push_back({
				.key = g.key,
				.title = g.title,
				.subtitle = g.subtitle,
				.trailing = TrNow("player_tracks_count").arg(int(g.tracks.size())),
				.icon = &st::menuIconShowInFolder,
				.removableFolder = !isDownload,
			});
		}
		countForSummary = int(entries.size());
		_groups->setEntries(std::move(entries));
		showGroups = (countForSummary > 0);
		emptyNow = !showGroups;
	} else if (_section == Section::Recap) {
		refreshRecap();
		emptyNow = _recapCard && _recapCard->report().empty();
	}

	if (_section != Section::Recap) {
		refreshRecap();
	}
	_albumsWrap->toggle(showAlbums, anim::type::instant);
	_groupsWrap->toggle(showGroups, anim::type::instant);
	_quickPicksWrap->toggle(showQuickPicks, anim::type::instant);
	_recHeadingWrap->toggle(showRecHeading, anim::type::instant);
	_listWrap->toggle(showList, anim::type::instant);
	refreshPeers();
	refreshTexts();

	const auto isYtBrowse = isOnline && (_detailKind == DetailKind::YouTubeBrowse);
	const auto isYtHome = isOnline
		&& (_detailKind == DetailKind::None)
		&& (_onlineSub == OnlineSub::YouTube)
		&& PlayerYouTube();
	const auto showHeading = !showYtConsent
		&& !(_section == Section::Tracks && !inDetail && !searching && showList);
	_headingWrap->toggle(showHeading, anim::type::instant);

	_hasSummary = (showList && !isYtHome);
	if (_hasSummary) {
		_summary->setText(FormatSummaryLine(countForSummary, totalMs));
	}
	refreshActionRow();

	QString ytPageError;
	if (!searching && isYtBrowse && !showList && !showGroups && !_browseError.isEmpty()) {
		ytPageError = _browseError;
	} else if (!searching && isYtHome && !showQuickPicks && !showList && !showGroups && !_ytHomeError.isEmpty()) {
		ytPageError = _ytHomeError;
	}
	if (!ytPageError.isEmpty()) {
		_ytErrorLabel->setText(ytPageError);
		if (const auto w = _ytErrorWrap->entity()->width(); w > 0) {
			_ytErrorLabel->resizeToWidth(w);
			const auto btnY = _ytErrorLabel->height() + st::mzPlayerRowSkip;
			_ytRetryBtn->moveToLeft(0, btnY, w);
			_ytErrorWrap->entity()->resize(w, btnY + _ytRetryBtn->height());
		}
		_ytErrorWrap->show(anim::type::instant);
		emptyNow = false;
	} else {
		_ytErrorWrap->hide(anim::type::instant);
	}
	if (emptyNow) {
		if (_section == Section::Recap) {
			_empty->entity()->setText(PlayerStats()
				? TrNow("player_recap_empty")
				: TrNow("player_stats_disabled_note"));
		} else if (!searching && isYtBrowse) {
			_empty->entity()->setText(_browseLoading
				? TrNow("player_loading")
				: TrNow("player_nothing_found"));
		} else if (!searching && isYtHome) {
			_empty->entity()->setText(_ytHomeLoading
				? TrNow("player_loading")
				: TrNow("player_no_music"));
		} else if (isOnline) {
			_empty->entity()->setText(!_loaded
				? TrNow("player_loading")
				: _query.isEmpty()
				? TrNow("player_no_music")
				: TrNow("player_nothing_found"));
		} else if (lib.scanning()) {
			_empty->entity()->setText(TrNow("player_scanning"));
		} else if (!_query.isEmpty()) {
			_empty->entity()->setText(TrNow("player_nothing_found"));
		} else if (_detailKind == DetailKind::Favorites) {
			_empty->entity()->setText(TrNow("player_favorites_empty"));
		} else if (_detailKind == DetailKind::Playlist) {
			_empty->entity()->setText(TrNow("player_playlist_empty"));
		} else {
			_empty->entity()->setText(TrNow("player_local_empty"));
		}
	}
	_empty->toggle(emptyNow, anim::type::instant);
	if (_content->width() > 0) {
		_content->resizeToWidth(_content->width());
	}
}

void Music::refreshPeers() {
	const auto shown = (_section == Section::Online)
		&& (_onlineSub == OnlineSub::Overview)
		&& !_peer
		&& _query.isEmpty()
		&& !_withMusic.empty();
	if (shown) {
		_peers->setPeers(_withMusic);
	}
	_peersWrap->toggle(shown, anim::type::instant);
}

void Music::refreshTexts() {
	if (_detailKind != DetailKind::None && !_detailTitle.isEmpty()) {
		_heading->setText(_detailTitle);
		return;
	}
	if (!_query.isEmpty()) {
		_heading->setText(TrNow("player_found"));
		return;
	}
	switch (_section) {
	case Section::Tracks:
		_heading->setText(TrNow("player_tab_tracks"));
		break;
	case Section::Online:
		_heading->setText((_onlineSub == OnlineSub::YouTube)
			? TrNow("player_quick_picks")
			: (_onlineSub == OnlineSub::Saved)
			? TrNow("player_saved")
			: (_onlineSub == OnlineSub::Downloads)
			? TrNow("player_downloads")
			: TrNow("player_recent"));
		break;
	case Section::Playlists:
		_heading->setText(TrNow("player_tab_playlists"));
		break;
	case Section::Albums:
		_heading->setText(TrNow("player_tab_albums"));
		break;
	case Section::Artists:
		_heading->setText(TrNow("player_tab_artists"));
		break;
	case Section::Folders:
		_heading->setText(TrNow("player_tab_folders"));
		break;
	case Section::Recap:
		_heading->setText(TrNow("player_recap"));
		break;
	}
}

void Music::dragEnterEvent(QDragEnterEvent *e) {
	if (e->mimeData() && e->mimeData()->hasUrls()) {
		for (const auto &url : e->mimeData()->urls()) {
			if (url.isLocalFile()) {
				const auto path = url.toLocalFile();
				if (QFileInfo(path).isDir() || IsSupportedAudioFile(path)) {
					e->acceptProposedAction();
					return;
				}
			}
		}
	}
	e->ignore();
}

void Music::dropEvent(QDropEvent *e) {
	if (!e->mimeData() || !e->mimeData()->hasUrls()) {
		return;
	}
	auto addedFolders = 0;
	std::vector<QueueTrack> droppedFiles;
	for (const auto &url : e->mimeData()->urls()) {
		if (!url.isLocalFile()) {
			continue;
		}
		const auto path = url.toLocalFile();
		const auto fi = QFileInfo(path);
		if (fi.isDir()) {
			if (Library::Instance().addFolder(path)) {
				++addedFolders;
			}
		} else if (fi.isFile() && IsSupportedAudioFile(path)) {
			QueueTrack t;
			t.source = TrackSource::Local;
			t.id = MakeLocalTrackId(path);
			t.localPath = path;
			t.folderPath = fi.absolutePath();
			t.sourceLabel = QFileInfo(t.folderPath).fileName();
			t.format = AudioFormat(fi.fileName(), QString());
			t.fileSize = fi.size();
			droppedFiles.push_back(std::move(t));
		}
	}
	if (addedFolders > 0) {
		_controller->showToast(TrNow("player_folder_added"));
	}
	if (!droppedFiles.empty()) {
		Engine::Instance().playList(
			std::move(droppedFiles),
			0,
			TrNow("player_source_local"),
			false);
	}
	e->acceptProposedAction();
}

void Music::keyPressEvent(QKeyEvent *e) {
	if ((e->modifiers() & Qt::ControlModifier) && e->key() == Qt::Key_F) {
		_search->setFocusFast();
		return;
	}
	if (e->key() == Qt::Key_Space && !_search->hasFocus()) {
		if (const auto current = ::Media::Player::instance()->current(AudioMsgId::Type::Song)) {
			::Media::Player::instance()->playPause(current);
			return;
		}
	}
	if (e->key() == Qt::Key_Escape) {
		if (_list && _list->selectionMode()) {
			_list->clearSelection();
		} else if (!_query.isEmpty()) {
			_search->clear();
			applyQuery();
		} else if (_detailKind != DetailKind::None) {
			closeDetail();
		} else {
			_closeRequests.fire({});
		}
		return;
	}
	if (e->key() == Qt::Key_Down && _listWrap->toggled() && _list->itemCount() > 0) {
		_list->setFocus();
	} else {
		e->ignore();
	}
}

void Music::resizeEvent(QResizeEvent *e) {
	updateLayout();
	update();
}

void Music::updateLayout() {
	const auto outer = width();
	if (outer <= 0 || height() <= 0) {
		return;
	}
	_width = ClassifyWidth(
		outer,
		st::mzPlayerNarrowBelow,
		st::mzPlayerWideFrom);
	const auto narrow = (_width == WidthClass::Narrow);
	const auto compact = (_width != WidthClass::Wide);
	auto left = 0;
	auto top = 0;
	if (narrow) {
		const auto &rail = st::mzMusicRailNarrowPadding;
		const auto size = st::mzMusicRailButton;
		auto x = rail.left();
		for (const auto &button : _rail) {
			button->setCompact(true);
			button->resize(size);
			button->moveToLeft(x, rail.top(), outer);
			x += size.width() + st::mzMusicRailRowSkip;
		}
		top = rail.top() + size.height() + rail.bottom();
		_railRect = QRect(0, 0, outer, top);
	} else {
		const auto &rail = st::mzMusicRailPadding;
		left = compact ? st::mzMusicRailWidthMedium : st::mzMusicRailWidth;
		auto y = rail.top();
		for (const auto &button : _rail) {
			button->setCompact(compact);
			button->resize(
				left - rail.left() - rail.right(),
				st::mzMusicRailRowHeight);
			button->moveToLeft(rail.left(), y, outer);
			y += button->height() + ((button == _rail.front())
				? st::mzMusicRailBackSkip
				: st::mzMusicRailRowSkip);
		}
		_railRect = style::rtlrect(0, 0, left, height(), outer);
	}

	const auto &padding = narrow
		? st::mzMusicPaddingNarrow
		: st::mzMusicPadding;
	const auto inner = std::max(
		outer - left - padding.left() - padding.right(),
		1);
	const auto rightBtnsW = (_refreshBtn ? _refreshBtn->width() : 0)
		+ st::mzPlayerRowSkip;
	const auto searchWidth = std::min(
		std::max(inner - rightBtnsW, 120),
		st::mzMusicSearchWidth);
	const auto searchTop = top + padding.top();
	_searchRect = style::rtlrect(
		left + padding.left(),
		searchTop,
		searchWidth,
		st::mzMusicSearchHeight,
		outer);
	_search->resizeToWidth(std::max(
		searchWidth - st::mzMusicSearchLeft - st::mzMusicSearchRight,
		1));
	_search->moveToLeft(
		left + padding.left() + st::mzMusicSearchLeft,
		searchTop + (st::mzMusicSearchHeight - _search->height()) / 2,
		outer);

	auto rx = outer - padding.right();
	if (_refreshBtn) {
		rx -= _refreshBtn->width();
		_refreshBtn->moveToLeft(
			rx,
			searchTop + (st::mzMusicSearchHeight - _refreshBtn->height()) / 2,
			outer);
	}

	const auto scrollTop = searchTop
		+ st::mzMusicSearchHeight
		+ st::mzMusicSearchBottom;
	_scroll->setGeometry(style::rtlrect(
		left,
		scrollTop,
		outer - left,
		std::max(height() - scrollTop, 0),
		outer));

	_list->setChatsShown(!narrow);
	_content->resizeToWidth(outer - left);
	refreshActionRow();
}

void Music::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	p.fillRect(e->rect(), st::windowBg);
	p.fillRect(
		_railRect.intersected(e->rect()),
		Material::Enabled()
			? QBrush(Material::Color(Material::Colors().surfaceContainer))
			: st::windowBgOver->b);

	auto hq = PainterHighQualityEnabler(p);
	p.setBrush(SearchFieldBg());
	p.setPen(Qt::NoPen);
	p.drawRoundedRect(
		_searchRect,
		st::mzMusicSearchRadius,
		st::mzMusicSearchRadius);
	const auto &icon = st::mzMusicSearchIcon;
	const auto place = st::mzMusicSearchLeft;
	icon.paintInCenter(p, QRect(
		(style::RightToLeft()
			? (_searchRect.x() + _searchRect.width() - place)
			: _searchRect.x()),
		_searchRect.y(),
		place,
		_searchRect.height()));
}

} // namespace MZGram::Player
