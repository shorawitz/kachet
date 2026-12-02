// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fieldcalc.h"

#include <QLocale>
#include <QRegularExpression>

#include <cmath>
#include <limits>

using namespace Qt::StringLiterals;

namespace FieldCalc
{
namespace
{
// The string literals inside the first AFSimple_Calculate call, in order.
std::optional<QStringList> stringsInSimpleCalculate(const QString &script)
{
    static const QRegularExpression call(u"(?<![\\w.])AFSimple_Calculate\\s*\\("_s);
    const QRegularExpressionMatch m = call.match(script);
    if (!m.hasMatch())
        return std::nullopt;
    QStringList strings;
    QString current;
    QChar quote;
    int depth = 1;
    for (qsizetype i = m.capturedEnd(); i < script.size(); ++i) {
        const QChar c = script.at(i);
        if (!quote.isNull()) {
            if (c == u'\\' && i + 1 < script.size()) {
                current += script.at(++i);
            } else if (c == quote) {
                strings << current;
                current.clear();
                quote = QChar();
            } else {
                current += c;
            }
        } else if (c == u'"' || c == u'\'') {
            quote = c;
        } else if (c == u'(' || c == u'[') {
            ++depth;
        } else if (c == u')' || c == u']') {
            if (--depth == 0)
                return strings;
        }
    }
    return std::nullopt; // not closed
}

// Simplified field notation: + - * / and brackets over field names and numbers. A
// backslash takes the next character as part of a name (for names with spaces or signs).
class Notation
{
public:
    Notation(const QString &text, const std::function<double(const QString &)> &field)
        : m_text(text)
        , m_field(field)
    {
    }

    std::optional<double> value()
    {
        const std::optional<double> v = expression();
        skipSpaces();
        if (!v || m_at != m_text.size())
            return std::nullopt;
        return v;
    }

private:
    void skipSpaces()
    {
        while (m_at < m_text.size() && m_text.at(m_at).isSpace())
            ++m_at;
    }

    bool take(QChar c)
    {
        skipSpaces();
        if (m_at < m_text.size() && m_text.at(m_at) == c) {
            ++m_at;
            return true;
        }
        return false;
    }

    std::optional<double> expression()
    {
        std::optional<double> v = term();
        while (v) {
            if (take(u'+')) {
                const auto r = term();
                v = r ? std::optional(*v + *r) : std::nullopt;
            } else if (take(u'-')) {
                const auto r = term();
                v = r ? std::optional(*v - *r) : std::nullopt;
            } else {
                break;
            }
        }
        return v;
    }

    std::optional<double> term()
    {
        std::optional<double> v = factor();
        while (v) {
            if (take(u'*')) {
                const auto r = factor();
                v = r ? std::optional(*v * *r) : std::nullopt;
            } else if (take(u'/')) {
                const auto r = factor();
                v = r ? std::optional(*v / *r) : std::nullopt;
            } else {
                break;
            }
        }
        return v;
    }

    std::optional<double> factor()
    {
        if (take(u'-')) {
            const auto v = factor();
            return v ? std::optional(-*v) : std::nullopt;
        }
        if (take(u'+'))
            return factor();
        if (take(u'(')) {
            const auto v = expression();
            return v && take(u')') ? v : std::nullopt;
        }
        skipSpaces();
        if (m_at >= m_text.size())
            return std::nullopt;
        // A number...
        static const QRegularExpression number(u"\\G(\\d+\\.?\\d*|\\.\\d+)(?![\\w\\\\])"_s);
        const QRegularExpressionMatch n = number.match(m_text, m_at);
        if (n.hasMatch()) {
            m_at = n.capturedEnd();
            return QLocale::c().toDouble(n.captured(1));
        }
        // ...or a field's name: up to a space, a sign or a bracket.
        QString name;
        while (m_at < m_text.size()) {
            const QChar c = m_text.at(m_at);
            if (c == u'\\' && m_at + 1 < m_text.size()) {
                name += m_text.at(m_at + 1);
                m_at += 2;
                continue;
            }
            if (c.isSpace() || QStringView(u"+-*/()").contains(c))
                break;
            name += c;
            ++m_at;
        }
        if (name.isEmpty())
            return std::nullopt;
        return m_field(name);
    }

    QString m_text;
    std::function<double(const QString &)> m_field;
    qsizetype m_at = 0;
};
} // namespace

Calculation parse(const QString &script)
{
    Calculation c;
    // Simplified field notation keeps the expression in a comment, before the
    // JavaScript Acrobat makes of it.
    static const QRegularExpression notation(u"/\\*\\*\\s*BVCALC(.*)EVCALC\\s*\\*\\*/"_s, QRegularExpression::DotMatchesEverythingOption);
    if (const QRegularExpressionMatch m = notation.match(script); m.hasMatch()) {
        c.expression = m.captured(1).trimmed();
        if (!c.expression.isEmpty() && Notation(c.expression, [](const QString &) { return 0.0; }).value())
            c.kind = Calculation::Kind::Notation;
        return c;
    }
    const std::optional<QStringList> strings = stringsInSimpleCalculate(script);
    if (!strings || strings->size() < 2)
        return c;
    const QString operation = strings->constFirst().toUpper();
    static const QStringList operations = {u"SUM"_s, u"PRD"_s, u"AVG"_s, u"MIN"_s, u"MAX"_s};
    if (!operations.contains(operation))
        return c;
    QStringList fields = strings->mid(1);
    if (fields.size() == 1 && fields.constFirst().contains(u',')) // "a, b, c" in one string
        fields = fields.constFirst().split(u',');
    for (QString &f : fields)
        f = f.trimmed();
    fields.removeAll(QString());
    if (fields.isEmpty())
        return c;
    c.kind = Calculation::Kind::Simple;
    c.operation = operation;
    c.fields = fields;
    return c;
}

std::optional<double> toNumber(const QString &value)
{
    QString s = value.trimmed();
    if (s.isEmpty())
        return std::nullopt;
    bool negative = false;
    if (s.startsWith(u'(') && s.endsWith(u')')) {
        negative = true;
        s = s.mid(1, s.size() - 2);
    }
    // Currency signs and spaces go; what's left must be a number.
    s.remove(QRegularExpression(u"[\\s$€£¥\\x{00a0}]"_s));
    if (s.startsWith(u'-')) {
        negative = !negative;
        s.remove(0, 1);
    }
    const qsizetype dot = s.lastIndexOf(u'.');
    const qsizetype comma = s.lastIndexOf(u',');
    if (dot >= 0 && comma >= 0) { // the later one is the decimal point
        if (comma > dot) {
            s.remove(u'.');
            s.replace(u',', u'.');
        } else {
            s.remove(u',');
        }
    } else if (comma >= 0) {
        // "1,234" groups thousands; "1,5" is a decimal comma.
        static const QRegularExpression grouped(u"^\\d{1,3}(,\\d{3})+$"_s);
        if (grouped.match(s).hasMatch())
            s.remove(u',');
        else if (s.count(u',') == 1)
            s.replace(u',', u'.');
    }
    static const QRegularExpression plainNumber(u"^(\\d+\\.?\\d*|\\.\\d+)$"_s);
    if (!plainNumber.match(s).hasMatch())
        return std::nullopt;
    const double v = QLocale::c().toDouble(s);
    return negative ? -v : v;
}

QString plain(double value)
{
    QString s = QString::number(value, 'f', 10);
    if (s.contains(u'.')) {
        while (s.endsWith(u'0'))
            s.chop(1);
        if (s.endsWith(u'.'))
            s.chop(1);
    }
    return s == u"-0"_s ? u"0"_s : s;
}

std::optional<double> evaluate(const Calculation &calculation, const std::function<QStringList(const QString &name)> &valuesOf)
{
    const auto number = [](const QString &v) { return toNumber(v).value_or(0.0); };
    std::optional<double> result;
    switch (calculation.kind) {
    case Calculation::Kind::None:
        return std::nullopt;
    case Calculation::Kind::Notation: {
        const auto field = [&](const QString &name) {
            const QStringList values = valuesOf(name);
            return values.isEmpty() ? 0.0 : number(values.constFirst());
        };
        result = Notation(calculation.expression, field).value();
        break;
    }
    case Calculation::Kind::Simple: {
        QList<double> numbers;
        for (const QString &name : calculation.fields)
            for (const QString &v : valuesOf(name))
                numbers << number(v);
        const QString &op = calculation.operation;
        double r = op == u"PRD"_s ? 1.0 : 0.0;
        if (op == u"MIN"_s || op == u"MAX"_s)
            r = numbers.isEmpty() ? 0.0 : numbers.constFirst();
        for (const double n : std::as_const(numbers)) {
            if (op == u"SUM"_s || op == u"AVG"_s)
                r += n;
            else if (op == u"PRD"_s)
                r *= n;
            else if (op == u"MIN"_s)
                r = std::min(r, n);
            else if (op == u"MAX"_s)
                r = std::max(r, n);
        }
        if (op == u"AVG"_s)
            r = numbers.isEmpty() ? 0.0 : r / double(numbers.size());
        result = r;
        break;
    }
    }
    if (!result || !std::isfinite(*result))
        return std::nullopt;
    return result;
}
}
