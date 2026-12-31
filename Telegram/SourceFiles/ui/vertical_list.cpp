/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/vertical_list.h"

#include "lang/lang_text_entity.h"
#include "mzgram/mzgram_material.h"
#include "ui/widgets/box_content_divider.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/wrap/vertical_layout.h"

#include "styles/style_layers.h"
#include "styles/style_mzgram_material.h"

namespace Ui {

void AddSkip(not_null<Ui::VerticalLayout*> container) {
	AddSkip(container, st::defaultVerticalListSkip);
}

void AddSkip(not_null<Ui::VerticalLayout*> container, int skip) {
	container->add(object_ptr<Ui::FixedHeightWidget>(container, skip));
}

void AddDivider(
		not_null<Ui::VerticalLayout*> container,
		const style::DividerBar &st) {
	// MZGram: Material 3 uses clean vertical spacing between cards.
	if (MZGram::Material::Enabled()) {
		const auto gap = container->add(
			object_ptr<Ui::FixedHeightWidget>(
				container,
				st::mzMaterialSectionGap));
		gap->setProperty("mzMaterialDivider", true);
		return;
	}
	container->add(object_ptr<Ui::BoxContentDivider>(
		container,
		st::boxDividerHeight,
		st));
}

not_null<Ui::FlatLabel*> AddDividerText(
		not_null<Ui::VerticalLayout*> container,
		rpl::producer<QString> text,
		const style::margins &margins,
		const style::DividerLabel &st,
		RectParts parts) {
	return AddDividerText(
		container,
		std::move(text) | rpl::map(tr::marked),
		margins,
		st,
		parts);
}

not_null<Ui::FlatLabel*> AddDividerText(
		not_null<Ui::VerticalLayout*> container,
		rpl::producer<TextWithEntities> text,
		const style::margins &margins,
		const style::DividerLabel &st,
		RectParts parts) {
	auto label = object_ptr<Ui::FlatLabel>(
		container,
		std::move(text),
		st.label);
	const auto result = label.data();
	// MZGram: Material 3 places helper text directly on the tonal page.
	if (MZGram::Material::Enabled()) {
		const auto wrap = container->add(
			object_ptr<Ui::PaddingWrap<Ui::FlatLabel>>(
				container,
				std::move(label),
				MZGram::Material::IsInBox(container)
					? st::defaultBoxDividerLabelPadding
					: st::mzMaterialDividerTextPadding));
		wrap->setProperty("mzMaterialDivider", true);
		return result;
	}
	container->add(object_ptr<Ui::DividerLabel>(
		container,
		std::move(label),
		margins,
		st.bar,
		parts));
	return result;
}

not_null<Ui::FlatLabel*> AddSubsectionTitle(
		not_null<Ui::VerticalLayout*> container,
		rpl::producer<QString> text,
		style::margins addPadding,
		const style::FlatLabel *st) {
	// MZGram: Material 3 section headers sit above cards with card inset.
	const auto padding = (MZGram::Material::Enabled()
			&& !MZGram::Material::IsInBox(container))
		? (st::mzMaterialSubsectionPadding + addPadding)
		: (st::defaultSubsectionTitlePadding + addPadding);
	const auto result = container->add(
		object_ptr<Ui::FlatLabel>(
			container,
			std::move(text),
			st ? *st : st::defaultSubsectionTitle),
		padding);
	if (MZGram::Material::Enabled()) {
		result->setProperty("mzMaterialHeader", true);

		// Settings pages give it a height where a card needs an inner edge.
		AddSkip(container, 0);
	}
	return result;
}

} // namespace Ui
