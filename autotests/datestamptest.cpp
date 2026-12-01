// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "datestamp.h"

#include <QTest>

using namespace Qt::StringLiterals;
using DateStamp::Style;

class DateStampTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void formats_data()
    {
        QTest::addColumn<QString>("locale");
        QTest::addColumn<int>("style");
        QTest::addColumn<QDate>("date");
        QTest::addColumn<QString>("expected");
        const QDate dec1(2026, 12, 1);
        QTest::newRow("US numeric") << u"en_US"_s << int(Style::Numeric) << dec1 << u"12/01/2026"_s;
        QTest::newRow("US long") << u"en_US"_s << int(Style::Long) << dec1 << u"December 1, 2026"_s;
        QTest::newRow("ISO") << u"en_US"_s << int(Style::Iso) << dec1 << u"2026-12-01"_s;
        QTest::newRow("UK numeric") << u"en_GB"_s << int(Style::Numeric) << dec1 << u"01/12/2026"_s;
        QTest::newRow("UK long") << u"en_GB"_s << int(Style::Long) << dec1 << u"1 December 2026"_s;
        QTest::newRow("German numeric") << u"de_DE"_s << int(Style::Numeric) << dec1 << u"01.12.2026"_s;
        QTest::newRow("German long") << u"de_DE"_s << int(Style::Long) << dec1 << u"1. Dezember 2026"_s;
        QTest::newRow("two-digit days stay") << u"en_US"_s << int(Style::Numeric) << QDate(2026, 11, 23) << u"11/23/2026"_s;
    }

    void formats()
    {
        QFETCH(QString, locale);
        QFETCH(int, style);
        QFETCH(QDate, date);
        QFETCH(QString, expected);
        QCOMPARE(DateStamp::format(Style(style), date, QLocale(locale)), expected);
    }
};

QTEST_GUILESS_MAIN(DateStampTest)
#include "datestamptest.moc"
