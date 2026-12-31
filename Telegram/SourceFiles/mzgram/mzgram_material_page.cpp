/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_material_page.h"

#include "mzgram/mzgram_material.h"
#include "mzgram/mzgram_material_settings.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/widgets/box_content_divider.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"

#include "styles/palette.h"
#include "styles/style_mzgram_material.h"

#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <algorithm>
#include <typeinfo>

namespace MZGram::Material {
namespace {

constexpr auto kStockHeightProp = "mzMaterialStockHeight";

enum class Kind {
	Gap, // Empty space, its height is ours to choose.
	Divider, // The same, but it ends the card.
	Header,
	Text, // An explanation lying on the page under a card.
	Row, // Has its own card surface.
	Content, // Checkboxes, sliders, pictures: no surface of their own.
};

struct Leaf {
	QWidget *widget = nullptr;
	Kind kind = Kind::Content;
};

[[nodiscard]] bool IsOverlay(const QWidget *widget) {
	return widget->testAttribute(Qt::WA_TransparentForMouseEvents);
}

[[nodiscard]] bool HasChildWidgets(const QWidget *widget) {
	for (const auto child : widget->children()) {
		if (const auto w = qobject_cast<QWidget*>(child)) {
			if (!IsOverlay(w)) {
				return true;
			}
		}
	}
	return false;
}

// The only child of a wrapper (slide, padding, margins override).
[[nodiscard]] QWidget *WrappedChild(const QWidget *widget) {
	if (dynamic_cast<const Ui::AbstractButton*>(widget)) {
		return nullptr;
	}
	auto result = (QWidget*)nullptr;
	for (const auto child : widget->children()) {
		const auto w = qobject_cast<QWidget*>(child);
		if (!w || IsOverlay(w)) {
			continue;
		} else if (result) {
			return nullptr;
		}
		result = w;
	}
	return result;
}

[[nodiscard]] int StockHeight(not_null<QWidget*> gap) {
	const auto stock = gap->property(kStockHeightProp);
	if (stock.isValid()) {
		return stock.toInt();
	}
	const auto result = gap->height();
	gap->setProperty(kStockHeightProp, result);
	return result;
}

void Collect(QWidget *widget, std::vector<Leaf> &to) {
	if (!widget || widget->isHidden() || IsOverlay(widget)) {
		return;
	}
	const auto add = [&](Kind kind) {
		to.push_back({ widget, kind });
	};
	const auto divider = widget->property("mzMaterialDivider").toBool();
	if (widget->property("mzMaterialHeader").toBool()) {
		add(Kind::Header);
	} else if (widget->property(kOwnCardProp).toBool()) {
		add(Kind::Content);
	} else if (widget->property("mzMaterialCardRow").toBool()
			&& !widget->height()) {
		return; // An empty list.
	} else if (widget->property("mzMaterialCardRow").toBool()
		|| dynamic_cast<Ui::SettingsButton*>(widget)) {
		add(Kind::Row);
	} else if (dynamic_cast<Ui::BoxContentDivider*>(widget)) {
		add(HasChildWidgets(widget) ? Kind::Text : Kind::Divider);
	} else if (dynamic_cast<Ui::FixedHeightWidget*>(widget)
		&& !HasChildWidgets(widget)) {
		const auto limit = st::mzMaterialSectionGap;
		const auto stock = StockHeight(widget);
		if (divider || stock == limit) {
			add(Kind::Divider);
		} else if (stock < 2 * limit) {
			add(Kind::Gap);
		} else {
			add(Kind::Content);
		}
	} else if (divider || dynamic_cast<Ui::DividerLabel*>(widget)) {
		add(Kind::Text);
	} else if (const auto layout = dynamic_cast<Ui::VerticalLayout*>(
			widget)) {
		for (auto i = 0; i != layout->count(); ++i) {
			Collect(layout->widgetAt(i).get(), to);
		}
	} else if (const auto wrapped = WrappedChild(widget)) {
		Collect(wrapped, to);
	} else {
		add(Kind::Content);
	}
}

[[nodiscard]] Ui::VerticalLayout *FindLayout(QWidget *widget) {
	if (const auto layout = dynamic_cast<Ui::VerticalLayout*>(widget)) {
		return layout;
	}
	for (const auto child : widget->children()) {
		if (const auto w = qobject_cast<QWidget*>(child)) {
			if (const auto result = IsOverlay(w) ? nullptr : FindLayout(w)) {
				return result;
			}
		}
	}
	return nullptr;
}

// Lists and big buttons paint themselves, a card behind them is no use.
[[nodiscard]] bool CanLieOnCard(const QWidget *widget) {
	return !dynamic_cast<const Ui::RoundButton*>(widget)
		&& !QByteArray(typeid(*widget).name()).contains("PeerList");
}

void SetFlag(QWidget *widget, const char *name, bool value) {
	if (widget->property(name).toBool() != value) {
		widget->setProperty(name, value);
		widget->update();
	}
}

[[nodiscard]] QRect GeometryIn(const QWidget *widget, const QWidget *parent) {
	return QRect(widget->mapTo(parent, QPoint()), widget->size());
}

} // namespace

// Lies under the whole page and paints the cards of the content that has
// no surface of its own, always by its current position.
class PageLayout::Backdrop final : public Ui::RpWidget {
public:
	struct Card {
		QPointer<QWidget> before;
		QPointer<QWidget> first;
		QPointer<QWidget> last;
		QPointer<QWidget> after;
		bool joinAbove = false;
		bool joinBelow = false;
	};

	explicit Backdrop(not_null<QWidget*> layout) : RpWidget(layout) {
		setAttribute(Qt::WA_TransparentForMouseEvents);
		setGeometry(layout->rect());
		show();
		lower();
	}

	void setCards(std::vector<Card> cards) {
		_cards = std::move(cards);
		setGeometry(parentWidget()->rect());
		lower();
		update();
	}

protected:
	void paintEvent(QPaintEvent *e) override;

private:
	[[nodiscard]] QRectF cardRect(const Card &card) const;

	std::vector<Card> _cards;

};

QRectF PageLayout::Backdrop::cardRect(const Card &card) const {
	const auto parent = parentWidget();
	const auto side = st::mzMaterialCardMargin.left();
	const auto pad = st::mzMaterialContentPadding;
	const auto halfGap = st::mzMaterialRowGap / 2.;
	const auto first = GeometryIn(card.first, parent);
	const auto last = GeometryIn(card.last, parent);
	auto top = float64(first.y() - pad);
	if (card.before) {
		const auto before = GeometryIn(card.before, parent);
		const auto edge = before.y() + before.height();
		top = card.joinAbove
			? (edge + halfGap)
			: (edge + st::mzMaterialSubsectionPadding.bottom());
	}
	auto bottom = float64(last.y() + last.height() + pad);
	if (card.after && card.joinBelow) {
		bottom = GeometryIn(card.after, parent).y() - halfGap;
	}
	return QRectF(side, top, width() - 2. * side, bottom - top);
}

void PageLayout::Backdrop::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(Color(Colors().surface));
	const auto outer = float64(st::mzMaterialCardRadius);
	const auto inner = float64(st::mzMaterialInnerCornerRadius);
	for (const auto &card : _cards) {
		if (!card.first || !card.last) {
			continue;
		}
		const auto rect = cardRect(card);
		if (rect.width() <= 0. || rect.height() <= 0.) {
			continue;
		}
		const auto half = rect.height() / 2.;
		p.drawPath(CardRowPath(
			rect,
			std::min(card.joinAbove ? inner : outer, half),
			std::min(card.joinBelow ? inner : outer, half)));
	}
}

PageLayout::PageLayout(QWidget *inner) : _inner(inner) {
}

void PageLayout::apply() {
	const auto layout = _inner ? FindLayout(_inner) : nullptr;
	if (!layout) {
		return;
	}
	auto leaves = std::vector<Leaf>();
	for (auto i = 0; i != layout->count(); ++i) {
		Collect(layout->widgetAt(i).get(), leaves);
	}

	const auto section = st::mzMaterialSectionGap;
	const auto pad = st::mzMaterialContentPadding;
	const auto afterText = st::mzMaterialTextToCard;
	auto cards = std::vector<Backdrop::Card>();
	auto gaps = std::vector<QWidget*>();
	auto stock = 0;
	auto divided = false;
	auto previous = (const Leaf*)nullptr;
	auto previousOnCard = false;
	auto anchored = false; // There is a card to continue.

	const auto setGap = [&](int height) {
		for (const auto gap : gaps) {
			if (gap->height() != height) {
				gap->resize(gap->width(), height);
			}
			height = 0; // The first one takes it all.
		}
		gaps.clear();
		stock = 0;
		divided = false;
	};

	for (const auto &leaf : leaves) {
		const auto widget = leaf.widget;
		if (leaf.kind == Kind::Gap || leaf.kind == Kind::Divider) {
			gaps.push_back(widget);
			stock += StockHeight(widget);
			divided |= (leaf.kind == Kind::Divider);
			continue;
		}
		const auto was = previous ? previous->kind : Kind::Gap;
		const auto afterHeader = (was == Kind::Header);
		if (divided || was == Kind::Text) {
			anchored = false;
		}
		const auto row = (leaf.kind == Kind::Row);
		const auto content = (leaf.kind == Kind::Content);
		const auto ownCard = content
			&& widget->property(kOwnCardProp).toBool();
		const auto onCard = content
			&& (anchored || afterHeader || ownCard)
			&& CanLieOnCard(widget);
		const auto joinRow = (was == Kind::Row) && anchored;
		if (row) {
			SetFlag(widget, kJoinAboveProp, previousOnCard && !divided);
			SetFlag(widget, kJoinBelowProp, false);
		} else if (content) {
			SetFlag(widget, kOnCardProp, onCard);
		}
		if (onCard) {
			if (previousOnCard && !divided) {
				cards.back().last = widget;
			} else {
				cards.push_back({
					.before = (anchored || afterHeader)
						? previous->widget
						: nullptr,
					.first = widget,
					.last = widget,
					.joinAbove = joinRow,
				});
				if (joinRow) {
					SetFlag(previous->widget, kJoinBelowProp, true);
				}
			}
		} else if (row && previousOnCard && !divided) {
			cards.back().after = widget;
			cards.back().joinBelow = true;
		}

		const auto tail = previousOnCard ? pad : 0;
		setGap([&] {
			if (!previous) {
				return (leaf.kind == Kind::Header) ? 0 : stock;
			} else if (leaf.kind == Kind::Header) {
				return tail;
			} else if (leaf.kind == Kind::Text) {
				return (was == Kind::Content && !previousOnCard)
					? stock
					: tail;
			} else if (was == Kind::Text) {
				return afterText + (onCard ? pad : 0);
			} else if (divided) {
				return tail + section + (onCard ? pad : 0);
			} else if (afterHeader) {
				return onCard ? pad : 0;
			} else if (row && was == Kind::Row) {
				return 0;
			} else if ((row && previousOnCard) || (onCard && joinRow)) {
				return pad;
			}
			return stock;
		}());

		anchored = (row || onCard || leaf.kind == Kind::Header);
		previous = &leaf;
		previousOnCard = onCard;
	}
	setGap(previous ? ((previousOnCard ? pad : 0) + section) : stock);

	if (!_backdrop && !cards.empty()) {
		_backdrop = Ui::CreateChild<Backdrop>(
			static_cast<QWidget*>(layout));
	}
	if (_backdrop) {
		_backdrop->setCards(std::move(cards));
	}
}

} // namespace MZGram::Material
