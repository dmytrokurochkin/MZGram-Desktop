/*
This file is part of MZGram,
a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QString>

namespace MZGram {

// MZGram leaves Russia out of the country choosers (the phone code picker,
// giveaway countries, the country a typed phone code shows) and the rouble
// out of the wallet currency list. Phone number formatting and the country
// names Telegram shows about an account or a channel stay as they are.

[[nodiscard]] inline bool IsHiddenCountry(const QString &iso2) {
	return !iso2.compare(QLatin1String("RU"), Qt::CaseInsensitive);
}

[[nodiscard]] inline bool IsHiddenCurrency(const QString &code) {
	return !code.compare(QLatin1String("RUB"), Qt::CaseInsensitive);
}

} // namespace MZGram
