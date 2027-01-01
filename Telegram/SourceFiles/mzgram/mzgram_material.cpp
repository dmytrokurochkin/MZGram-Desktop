/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mzgram/mzgram_material.h"

#include "base/options.h"
#include "ui/effects/animations.h"
#include "ui/layers/box_content.h"
#include "ui/painter.h"
#include "ui/power_saving.h"
#include "ui/style/style_core.h"
#include "ui/ui_utility.h"
#include "ui/widgets/fields/input_field.h"

#include "styles/palette.h"
#include "styles/style_edit_peer_members.h"
#include "styles/style_boxes.h"
#include "styles/style_giveaway.h"
#include "styles/style_info.h"
#include "styles/style_intro.h"
#include "styles/style_layers.h"
#include "styles/style_mzgram_material.h"
#include "styles/style_premium.h"
#include "styles/style_widgets.h"
#include "styles/style_window_lock_widgets.h"

#include <QtGui/QPainter>
#include <QtGui/QPen>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLineEdit>

namespace MZGram::Material {
namespace {

base::options::toggle OptionMaterialDesign({
	.id = kOptionMaterialDesign,
	.name = "MZGram: Material 3 design",
	.description = "Use Material 3 tonal surfaces, cards and controls.",
	.defaultValue = true,
	.restartRequired = true,
});

struct Cache {
	Palette palette;
	bool valid = false;
	rpl::lifetime lifetime;
};

[[nodiscard]] Argb FromQColor(const QColor &c) {
	return (Argb(c.alpha()) << 24)
		| (Argb(c.red()) << 16)
		| (Argb(c.green()) << 8)
		| Argb(c.blue());
}

[[nodiscard]] Palette ComputeFromCurrentTheme() {
	return DerivePalette(
		FromQColor(st::windowBg->c),
		FromQColor(st::windowFg->c),
		FromQColor(st::windowSubTextFg->c),
		FromQColor(st::windowBgActive->c));
}

} // namespace

const char kOptionMaterialDesign[] = "mzgram-material-design";

bool Enabled() {
	static const auto kLatched = OptionMaterialDesign.value();
	return kLatched;
}

bool OptionEnabled() {
	return OptionMaterialDesign.value();
}

void SetOptionEnabled(bool enabled) {
	OptionMaterialDesign.set(enabled);
}

const Palette &Colors() {
	static auto cache = Cache();
	if (!cache.valid) {
		cache.palette = ComputeFromCurrentTheme();
		cache.valid = true;
		style::PaletteChanged(
		) | rpl::on_next([] {
			cache.palette = ComputeFromCurrentTheme();
		}, cache.lifetime);
	}
	return cache.palette;
}

QColor Color(Argb color) {
	return QColor(
		int((color >> 16) & 0xFFU),
		int((color >> 8) & 0xFFU),
		int(color & 0xFFU),
		int((color >> 24) & 0xFFU));
}

void ApplyControlTones() {
	static auto applied = false;
	if (!Enabled() || applied) {
		return;
	}
	applied = true;

	// The references are const, the styles behind them are plain variables.
	static const auto kPrimary = style::complex_color([] {
		return Color(Colors().primary);
	});
	const_cast<style::Check&>(st::defaultCheck).toggledFg
		= kPrimary.color();
	const_cast<style::Radio&>(st::defaultRadio).toggledFg
		= kPrimary.color();
	const_cast<style::Toggle&>(st::rightsToggle).toggledFg
		= kPrimary.color();
	auto &rights = const_cast<style::SettingsButton&>(st::rightsButton);
	rights.toggle.toggledFg = kPrimary.color();
	rights.toggleOver.toggledFg = kPrimary.color();
}

const style::color &SectionBarBg(bool inBox) {
	return !Enabled()
		? st::searchedBarBg
		: inBox
		? st::boxBg
		: st::dialogsBg;
}

const style::color &SectionBarFg() {
	static const auto kTone = style::complex_color([] {
		return Color(Colors().onSurfaceVariant);
	});
	return Enabled() ? kTone.color() : st::searchedBarFg;
}

const style::color &DividerBg() {
	return Enabled() ? st::boxBg : st::boxDividerBg;
}

bool SearchPill(const style::MultiSelect &st) {
	return Enabled() && (&st == &st::defaultMultiSelect);
}

void PaintSearchPill(QPainter &p, QSize size) {
	// The dialogs leave this place to the field, nothing is painted below.
	p.fillRect(QRect(QPoint(), size), st::boxBg);
	const auto rect = QRect(QPoint(), size).marginsRemoved(
		st::mzMaterialSearchPillMargin);
	const auto radius = std::min(
		st::mzMaterialSearchPillRadius,
		rect.height() / 2);
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.setBrush(Color(Colors().surfaceContainer));
	p.drawRoundedRect(rect, radius, radius);
}

namespace {

void ApplyFieldShape() {
	const auto fill = [](
			const style::InputField &st,
			const style::margins &margins) {
		auto &field = const_cast<style::InputField&>(st);
		field.textBg = st::transparent;
		field.textBgActive = st::transparent;
		field.border = field.borderActive = 0;
		field.heightMin = st::mzMaterialFieldHeight;
		field.textMargins = margins;
	};
	const auto label = [&](const style::InputField &st) {
		fill(st, st::mzMaterialFieldLabelMargins);
		auto &field = const_cast<style::InputField&>(st);
		field.placeholderMargins.setTop(st::mzMaterialFieldLabelTop);
		field.placeholderShift = st::mzMaterialFieldLabelShift;
	};
	fill(st::introCountry, st::mzMaterialFieldMargins);
	fill(st::introPhone, st::mzMaterialFieldMargins);
	fill(st::introCountryCode, st::mzMaterialFieldCodeMargins);
	label(st::introName);
	label(st::introPassword);
	label(st::passcodeInput);
	const_cast<QPoint&>(st::introCountryIconPosition) = QPoint(
		st::mzMaterialFieldMargins.left(),
		(st::mzMaterialFieldHeight - st::introCountryIcon.height()) / 2);
}

} // namespace

void ApplyDialogShape() {
	if (!Enabled()) {
		return;
	}
	const auto pill = [](const style::RoundButton &st) {
		const_cast<style::RoundButton&>(st).radius = st.height / 2;
	};
	pill(st::defaultActiveButton);
	pill(st::defaultLightButton);
	pill(st::introNextButton);
	pill(st::introFragmentButton);
	pill(st::passcodeSubmit);
	pill(st::changePhoneButton);
	pill(st::proxyApplyBoxButton);
	pill(st::requestsAcceptButton);
	pill(st::requestsRejectButton);
	pill(st::aiComposeBoxButton);
	const_cast<style::margins&>(st::defaultMultiSelect.padding)
		= st::mzMaterialSearchPillPadding;

	// Groups of a dialog are told apart by space, not by grey strips.
	const auto clear = [](const style::DividerBar &st) {
		auto &bar = const_cast<style::DividerBar&>(st);
		bar.bg = st::transparent;
		bar.top = st::mzMaterialNoDividerTop;
		bar.bottom = st::mzMaterialNoDividerBottom;
	};
	clear(st::defaultDividerBar);
	clear(st::defaultDividerLabel.bar);
	const_cast<style::PremiumCover&>(st::startGiveawayCover).bg = st::boxBg;
	ApplyFieldShape();
	const auto radius = st::mzMaterialDialogRadius;
	const_cast<int&>(st::boxRadius) = radius;
	const_cast<style::Shadow&>(st::boxRoundShadow)
		= st::mzMaterialDialogShadow;
	const_cast<style::InfoTopBar&>(st::infoLayerTopBar).radius = radius;
	const_cast<style::ShortInfoCover&>(st::shortInfoCover).radius = radius;
}

namespace {

void PaintRing(
		QPainter &p,
		const QRectF &rect,
		float64 radius,
		const QColor &color) {
	auto hq = PainterHighQualityEnabler(p);
	const auto width = float64(st::mzMaterialFocusWidth);
	const auto half = width / 2.;
	p.setPen(QPen(color, width));
	p.setBrush(Qt::NoBrush);
	p.drawRoundedRect(
		rect.marginsRemoved({ half, half, half, half }),
		std::max(0., radius - half),
		std::max(0., radius - half));
}

constexpr auto kFieldError = "mzMaterialFieldError";

class FieldBackdrop final : public Ui::RpWidget {
public:
	explicit FieldBackdrop(not_null<QWidget*> field);

protected:
	bool eventFilter(QObject *o, QEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	void follow();
	void clearError();

	const not_null<QWidget*> _field;

};

FieldBackdrop::FieldBackdrop(not_null<QWidget*> field)
: RpWidget(field->parentWidget())
, _field(field) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	_field->installEventFilter(this);
	connect(_field, &QObject::destroyed, this, &QObject::deleteLater);
	connect(qApp, &QApplication::focusChanged, this, [=] { update(); });
	const auto raw = _field.get();
	if (const auto line = qobject_cast<QLineEdit*>(raw)) {
		connect(line, &QLineEdit::textChanged, this, [=] { clearError(); });
	} else if (const auto input = dynamic_cast<Ui::InputField*>(raw)) {
		input->changes(
		) | rpl::on_next([=] {
			clearError();
		}, lifetime());
	}
	style::PaletteChanged(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
	follow();
}

void FieldBackdrop::follow() {
	setGeometry(_field->geometry());
	setVisible(!_field->isHidden());
	stackUnder(_field);
}

void FieldBackdrop::clearError() {
	if (_field->property(kFieldError).toBool()) {
		_field->setProperty(kFieldError, false);
	}
}

bool FieldBackdrop::eventFilter(QObject *o, QEvent *e) {
	const auto type = e->type();
	if (type == QEvent::Move
		|| type == QEvent::Resize
		|| type == QEvent::ShowToParent
		|| type == QEvent::HideToParent
		|| type == QEvent::ZOrderChange) {
		follow();
	} else if (type == QEvent::DynamicPropertyChange) {
		update();
	}
	return false;
}

void FieldBackdrop::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto radius = st::mzMaterialFieldRadius;
	{
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(Color(Colors().surfaceContainer));
		p.drawRoundedRect(rect(), radius, radius);
	}
	const auto focused = QApplication::focusWidget();
	if (_field->property(kFieldError).toBool()) {
		PaintRing(p, rect(), radius, st::activeLineFgError->c);
	} else if (focused
		&& (focused == _field || _field->isAncestorOf(focused))) {
		PaintFocusRing(p, rect(), radius);
	}
}

} // namespace

void FillField(not_null<QWidget*> field) {
	if (Enabled()) {
		new FieldBackdrop(field); // Owned by the parent of the field.
	}
}

void FillFieldError(not_null<QWidget*> field, bool shown) {
	if (Enabled()) {
		field->setProperty(kFieldError, shown);
	}
}

void KeepDialogCorners(not_null<QObject*> polished) {
	if (!Enabled() || !polished->isWidgetType()) {
		return;
	}
	const auto box = dynamic_cast<Ui::BoxContent*>(polished.get());
	if (!box) {
		return;
	}
	box->geometryValue(
	) | rpl::on_next([=](QRect geometry) {
		const auto dialog = box->parentWidget();
		const auto below = dialog
			? (dialog->height() - geometry.y() - geometry.height())
			: 0;
		if (geometry.y() < st::boxRadius || below < st::boxRadius) {
			box->setAttribute(Qt::WA_OpaquePaintEvent, false);
		}
	}, box->lifetime());
}

bool IsInBox(const QWidget *widget) {
	for (auto p = widget; p != nullptr; p = p->parentWidget()) {
		if (dynamic_cast<const Ui::BoxContent*>(p)) {
			return true;
		}
	}
	return false;
}

bool AnimationsEnabled() {
	return !anim::Disabled()
		&& !PowerSaving::On(PowerSaving::kAnimations);
}

crl::time Duration(int ms) {
	return AnimationsEnabled() ? crl::time(ms) : crl::time(0);
}

void PaintFocusRing(QPainter &p, const QRectF &rect, float64 radius) {
	PaintRing(p, rect, radius, Color(Colors().focusRing));
}

} // namespace MZGram::Material
