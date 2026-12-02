// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fieldcalc.h"

#include <QHash>
#include <QTest>

using namespace Qt::StringLiterals;
using FieldCalc::Calculation;

class FieldCalcTest : public QObject
{
    Q_OBJECT

    // Fields by full name; a group's name stands for every field under it.
    QHash<QString, QString> values;

    std::optional<double> run(const QString &script)
    {
        return FieldCalc::evaluate(FieldCalc::parse(script), [this](const QString &name) {
            QStringList found;
            for (auto it = values.cbegin(); it != values.cend(); ++it)
                if (it.key() == name || it.key().startsWith(name + u'.'))
                    found << it.value();
            return found;
        });
    }

private Q_SLOTS:
    void init()
    {
        values = {{u"a"_s, u"2"_s}, {u"b"_s, u"3.5"_s}, {u"c"_s, u""_s}, {u"line.1"_s, u"10"_s}, {u"line.2"_s, u"$1,000.50"_s}, {u"text"_s, u"n/a"_s}};
    }

    void readsTheTwoKindsAcrobatWrites()
    {
        // As Acrobat writes "Value is the sum of", in its two spellings.
        Calculation c = FieldCalc::parse(u"AFSimple_Calculate(\"SUM\", new Array (\"a\", \"b\"));"_s);
        QCOMPARE(c.kind, Calculation::Kind::Simple);
        QCOMPARE(c.operation, u"SUM"_s);
        QCOMPARE(c.fields, QStringList({u"a"_s, u"b"_s}));
        c = FieldCalc::parse(u"AFSimple_Calculate('AVG', [\"a\", 'b']);"_s);
        QCOMPARE(c.operation, u"AVG"_s);
        QCOMPARE(c.fields.size(), 2);
        c = FieldCalc::parse(u"AFSimple_Calculate(\"PRD\", \"a, b\");"_s); // one string, commas between
        QCOMPARE(c.fields, QStringList({u"a"_s, u"b"_s}));

        // Simplified field notation: the expression is kept in a comment.
        c = FieldCalc::parse(u"/** BVCALC a * b + 1 EVCALC **/ event.value = AFMakeNumber(getField(\"a\").value) * AFMakeNumber(getField(\"b\").value) + 1"_s);
        QCOMPARE(c.kind, Calculation::Kind::Notation);
        QCOMPARE(c.expression, u"a * b + 1"_s);

        // The form maker's own JavaScript: not run.
        QCOMPARE(FieldCalc::parse(u"event.value = this.getField(\"a\").value * 2;"_s).kind, Calculation::Kind::None);
        QCOMPARE(FieldCalc::parse(u"AFSimple_Calculate(\"MEDIAN\", [\"a\"]);"_s).kind, Calculation::Kind::None);
        QCOMPARE(FieldCalc::parse(u"/** BVCALC a * EVCALC **/"_s).kind, Calculation::Kind::None); // not a sum Kachet can do
        QCOMPARE(FieldCalc::parse({}).kind, Calculation::Kind::None);
    }

    void simpleCalculations()
    {
        QCOMPARE(run(u"AFSimple_Calculate(\"SUM\", [\"a\", \"b\", \"c\"]);"_s), std::optional(5.5)); // empty counts as 0
        QCOMPARE(run(u"AFSimple_Calculate(\"PRD\", [\"a\", \"b\"]);"_s), std::optional(7.0));
        QCOMPARE(run(u"AFSimple_Calculate(\"AVG\", [\"a\", \"b\", \"c\"]);"_s), std::optional(5.5 / 3));
        QCOMPARE(run(u"AFSimple_Calculate(\"MIN\", [\"a\", \"b\"]);"_s), std::optional(2.0));
        QCOMPARE(run(u"AFSimple_Calculate(\"MAX\", [\"a\", \"b\"]);"_s), std::optional(3.5));
        // A group's name: every field in it, formatted values read as numbers.
        QCOMPARE(run(u"AFSimple_Calculate(\"SUM\", [\"line\"]);"_s), std::optional(1010.5));
        // Text that isn't a number counts as 0.
        QCOMPARE(run(u"AFSimple_Calculate(\"SUM\", [\"a\", \"text\"]);"_s), std::optional(2.0));
    }

    void notation()
    {
        QCOMPARE(run(u"/** BVCALC a * b + 1 EVCALC **/"_s), std::optional(8.0));
        QCOMPARE(run(u"/** BVCALC (a + b) * 2 EVCALC **/"_s), std::optional(11.0));
        QCOMPARE(run(u"/** BVCALC -a + line.1 / 4 EVCALC **/"_s), std::optional(0.5));
        values.insert(u"unit price"_s, u"4"_s);
        QCOMPARE(run(u"/** BVCALC a * unit\\ price EVCALC **/"_s), std::optional(8.0)); // an escaped space
        QCOMPARE(run(u"/** BVCALC a / c EVCALC **/"_s), std::nullopt); // divided by nothing
    }

    void numbersAreReadForgivingly()
    {
        QCOMPARE(FieldCalc::toNumber(u"$1,234.50"_s), std::optional(1234.5));
        QCOMPARE(FieldCalc::toNumber(u"(20)"_s), std::optional(-20.0));
        QCOMPARE(FieldCalc::toNumber(u"1.234,5"_s), std::optional(1234.5));
        QCOMPARE(FieldCalc::toNumber(u"1,5"_s), std::optional(1.5));
        QCOMPARE(FieldCalc::toNumber(u" 7 "_s), std::optional(7.0));
        QCOMPARE(FieldCalc::toNumber(u"seven"_s), std::nullopt);
        QCOMPARE(FieldCalc::toNumber(u""_s), std::nullopt);
        QCOMPARE(FieldCalc::plain(1010.5), u"1010.5"_s);
        QCOMPARE(FieldCalc::plain(3.0), u"3"_s);
        QCOMPARE(FieldCalc::plain(-0.0), u"0"_s);
    }
};

QTEST_GUILESS_MAIN(FieldCalcTest)
#include "fieldcalctest.moc"
