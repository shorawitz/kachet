// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fieldformat.h"

#include <KLocalizedString>

#include <QTest>

using namespace Qt::StringLiterals;
using FieldFormat::Rule;

class FieldFormatTest : public QObject
{
    Q_OBJECT

    static FieldFormat::Checked check(const Rule &rule, const QString &typed)
    {
        return FieldFormat::check(rule, typed, QDate(2026, 3, 15));
    }

private Q_SLOTS:
    void initTestCase()
    {
        KLocalizedString::setApplicationDomain("kachet");
    }

    void readsAcrobatsCalls()
    {
        // As forms carry them: often both a format and a keystroke script.
        Rule r = FieldFormat::parse(u"AFNumber_Keystroke(2, 0, 0, 0, \"$\", true);"_s, u"AFNumber_Format(2, 0, 0, 0, \"$\", true);"_s, {});
        QCOMPARE(r.kind, Rule::Kind::Number);
        QCOMPARE(r.decimals, 2);
        QCOMPARE(r.currency, u"$"_s);
        QVERIFY(r.currencyFirst);

        r = FieldFormat::parse({}, u"AFDate_FormatEx(\"mm/dd/yyyy\");"_s, {});
        QCOMPARE(r.kind, Rule::Kind::Date);
        QCOMPARE(r.pattern, u"mm/dd/yyyy"_s);

        r = FieldFormat::parse(u"AFDate_Keystroke(2);"_s, {}, {}); // numbered: "mm/dd/yy"
        QCOMPARE(r.pattern, u"mm/dd/yy"_s);

        r = FieldFormat::parse(u"AFSpecial_Keystroke(3);"_s, u"AFSpecial_Format(3);"_s, {});
        QCOMPARE(r.kind, Rule::Kind::Special);
        QCOMPARE(r.special, 3);

        r = FieldFormat::parse(u"AFSpecial_KeystrokeEx('AA-9999');"_s, {}, {});
        QCOMPARE(r.kind, Rule::Kind::Mask);
        QCOMPARE(r.mask, u"AA-9999"_s);

        r = FieldFormat::parse({}, {}, u"AFRange_Validate(true, 0, true, 100);"_s);
        QCOMPARE(r.kind, Rule::Kind::None);
        QCOMPARE(r.minimum, std::optional(0.0));
        QCOMPARE(r.maximum, std::optional(100.0));

        // Other JavaScript is left alone; so is a name that only ends like a call.
        QVERIFY(FieldFormat::parse(u"event.value = event.value.toUpperCase();"_s, {}, {}).isEmpty());
        QVERIFY(FieldFormat::parse(u"MyAFNumber_Format(2, 0, 0, 0, \"\", true);"_s, {}, {}).isEmpty());
        QVERIFY(FieldFormat::parse({}, {}, {}).isEmpty());
    }

    void numbers()
    {
        const Rule money = FieldFormat::parse({}, u"AFNumber_Format(2, 0, 2, 0, \"$\", true);"_s, {});
        auto c = check(money, u"1234.5"_s);
        QVERIFY(c.ok);
        QCOMPARE(c.value, u"1234.5"_s);
        QCOMPARE(c.shown, u"$1,234.50"_s);
        QCOMPARE(check(money, u" $1,234.50 "_s).value, u"1234.5"_s); // typed the way it's shown
        QCOMPARE(check(money, u"-20"_s).shown, u"($20.00)"_s);
        QCOMPARE(check(money, u"(20)"_s).value, u"-20"_s);
        QCOMPARE(check(money, u"0.004"_s).shown, u"$0.00"_s);
        c = check(money, u"twelve"_s);
        QVERIFY(!c.ok);
        QVERIFY2(c.problem.contains(u"$1,234.50"_s), qPrintable(c.problem));
        QVERIFY(!check(money, u"1.2.3"_s).ok);

        const Rule european = FieldFormat::parse({}, u"AFNumber_Format(2, 2, 0, 0, \" €\", false);"_s, {});
        c = check(european, u"1.234,5"_s);
        QCOMPARE(c.value, u"1234.5"_s);
        QCOMPARE(c.shown, u"1.234,50 €"_s);
        QCOMPARE(FieldFormat::shown(european, u"1234.5"_s), u"1.234,50 €"_s); // a held value, shown

        const Rule whole = FieldFormat::parse(u"AFNumber_Keystroke(0, 1, 0, 0, \"\", true);"_s, {}, {});
        QCOMPARE(check(whole, u"1234.6"_s).shown, u"1235"_s);
        QCOMPARE(check(whole, u"-3"_s).shown, u"-3"_s);
    }

    void percentages()
    {
        const Rule pct = FieldFormat::parse({}, u"AFPercent_Format(1, 0);"_s, {});
        // As in Acrobat, the field holds a fraction; "%" typed means "of a hundred".
        QCOMPARE(check(pct, u"12.5%"_s).value, u"0.125"_s);
        QCOMPARE(check(pct, u"12.5%"_s).shown, u"12.5%"_s);
        QCOMPARE(check(pct, u"0.5"_s).shown, u"50.0%"_s);
        QVERIFY(!check(pct, u"half"_s).ok);
    }

    void ranges()
    {
        const Rule range = FieldFormat::parse(u"AFNumber_Keystroke(0, 1, 0, 0, \"\", true);"_s, {}, u"AFRange_Validate(true, 1, true, 10);"_s);
        QVERIFY(check(range, u"10"_s).ok);
        auto c = check(range, u"11"_s);
        QVERIFY(!c.ok);
        QVERIFY2(c.problem.contains(u"1"_s) && c.problem.contains(u"10"_s), qPrintable(c.problem));
        QVERIFY(!check(range, u"0"_s).ok);

        // A range on its own: plain numbers.
        const Rule only = FieldFormat::parse({}, {}, u"AFRange_Validate(true, 18, false, 0);"_s);
        QVERIFY(check(only, u"42"_s).ok);
        QCOMPARE(check(only, u"42"_s).shown, u"42"_s);
        QVERIFY(!check(only, u"17"_s).ok);
        QVERIFY(!check(only, u"old"_s).ok);
    }

    void dates()
    {
        const Rule us = FieldFormat::parse({}, u"AFDate_FormatEx(\"mm/dd/yyyy\");"_s, {});
        QCOMPARE(check(us, u"3/5/2026"_s).value, u"03/05/2026"_s);
        QCOMPARE(check(us, u"3-5-26"_s).value, u"03/05/2026"_s);
        QCOMPARE(check(us, u"3/5"_s).value, u"03/05/2026"_s); // this year
        QCOMPARE(check(us, u"2026-03-05"_s).value, u"03/05/2026"_s); // ISO
        QCOMPARE(check(us, u"March 5 2026"_s).value, u"03/05/2026"_s);
        QCOMPARE(check(us, u"12/31/99"_s).value, u"12/31/1999"_s);
        auto c = check(us, u"13/45/2026"_s);
        QVERIFY(!c.ok);
        QVERIFY2(c.problem.contains(u"03/15/2026"_s) && c.problem.contains(u"mm/dd/yyyy"_s), qPrintable(c.problem));
        QVERIFY(!check(us, u"soon"_s).ok);
        QVERIFY(!check(us, u"2/30/2026"_s).ok);

        const Rule day = FieldFormat::parse({}, u"AFDate_FormatEx(\"dd-mmm-yyyy\");"_s, {});
        QCOMPARE(check(day, u"5 mar 2026"_s).value, u"05-Mar-2026"_s);
        QCOMPARE(check(day, u"5/3/2026"_s).value, u"05-Mar-2026"_s); // day first, as the pattern

        const Rule longDate = FieldFormat::parse({}, u"AFDate_Format(11);"_s, {}); // "mmmm d, yyyy"
        QCOMPARE(check(longDate, u"3/5/2026"_s).value, u"March 5, 2026"_s);

        const Rule monthYear = FieldFormat::parse({}, u"AFDate_FormatEx(\"mm/yy\");"_s, {});
        QCOMPARE(check(monthYear, u"4/27"_s).value, u"04/27"_s);
    }

    void times()
    {
        const Rule t = FieldFormat::parse({}, u"AFTime_Format(1);"_s, {}); // "h:MM tt"
        QCOMPARE(check(t, u"14:05"_s).value, u"2:05 pm"_s);
        QCOMPARE(check(t, u"9:30 am"_s).value, u"9:30 am"_s);
        QCOMPARE(check(t, u"12 pm"_s).value, u"12:00 pm"_s);
        QVERIFY(!check(t, u"25:00"_s).ok);
        QVERIFY(!check(t, u"13 pm"_s).ok);
    }

    void specialFormats()
    {
        Rule r = FieldFormat::parse({}, u"AFSpecial_Format(0);"_s, {});
        QCOMPARE(check(r, u"12345"_s).shown, u"12345"_s);
        QVERIFY(!check(r, u"1234"_s).ok);

        r.special = 1;
        QCOMPARE(check(r, u"12345 6789"_s).shown, u"12345-6789"_s);
        QCOMPARE(check(r, u"12345 6789"_s).value, u"123456789"_s);

        r.special = 2;
        QCOMPARE(check(r, u"555.123.4567"_s).shown, u"(555) 123-4567"_s);
        QCOMPARE(check(r, u"123-4567"_s).shown, u"123-4567"_s);
        QVERIFY(!check(r, u"555-CALL-NOW"_s).ok);

        r.special = 3;
        QCOMPARE(check(r, u"123456789"_s).shown, u"123-45-6789"_s);
        QCOMPARE(FieldFormat::shown(r, u"123456789"_s), u"123-45-6789"_s);
        QVERIFY(!check(r, u"12345678"_s).ok);
    }

    void masks()
    {
        const Rule r = FieldFormat::parse(u"AFSpecial_KeystrokeEx(\"AA-9999\");"_s, {}, {});
        QCOMPARE(check(r, u"ab-1234"_s).value, u"ab-1234"_s);
        QCOMPARE(check(r, u"ab1234"_s).value, u"ab-1234"_s); // the dash put in
        auto c = check(r, u"a1-1234"_s);
        QVERIFY(!c.ok);
        QVERIFY2(c.problem.contains(u"AA-9999"_s), qPrintable(c.problem));
        QVERIFY(!check(r, u"ab-12345"_s).ok);
    }

    void emptyIsAlwaysFine()
    {
        const Rule r = FieldFormat::parse({}, u"AFDate_FormatEx(\"mm/dd/yyyy\");"_s, {});
        QVERIFY(check(r, u"  "_s).ok);
        QCOMPARE(check(r, u"  "_s).value, QString());
        // No rule: kept exactly as typed.
        QCOMPARE(check(Rule(), u" as typed "_s).value, u" as typed "_s);
    }
};

QTEST_GUILESS_MAIN(FieldFormatTest)
#include "fieldformattest.moc"
