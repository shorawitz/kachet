// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDate>
#include <QLocale>
#include <QString>

// Today's date the way forms ask for it.
namespace DateStamp
{
enum class Style {
    Numeric, // 12/01/2026 (the locale's order, always two-digit day and month, four-digit year)
    Long,    // December 1, 2026 (the locale's long date without the weekday)
    Iso,     // 2026-12-01
};

QString format(Style style, const QDate &date = QDate::currentDate(), const QLocale &locale = QLocale::system());
}
