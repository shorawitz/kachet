// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "datestamp.h"

#include <QRegularExpression>

QString DateStamp::format(Style style, const QDate &date, const QLocale &locale)
{
    switch (style) {
    case Style::Iso:
        return date.toString(Qt::ISODate);
    case Style::Long: {
        QString f = locale.dateFormat(QLocale::LongFormat);
        // Drop the weekday ("dddd, " in English, "dddd " or ", dddd" elsewhere).
        static const QRegularExpression weekday(QStringLiteral("\\s*dddd[,.]?\\s*|,\\s*dddd"));
        f.remove(weekday);
        return locale.toString(date, f.trimmed());
    }
    case Style::Numeric:
        break;
    }
    QString f = locale.dateFormat(QLocale::ShortFormat);
    static const QRegularExpression year(QStringLiteral("y+"));
    static const QRegularExpression day(QStringLiteral("(?<!d)d(?!d)"));
    static const QRegularExpression month(QStringLiteral("(?<!M)M(?!M)"));
    f.replace(year, QStringLiteral("yyyy"));
    f.replace(day, QStringLiteral("dd"));
    f.replace(month, QStringLiteral("MM"));
    return locale.toString(date, f);
}
