// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fieldformat.h"

#include <KLocalizedString>

#include <QLocale>
#include <QRegularExpression>
#include <QStringList>
#include <QTime>

#include <cmath>

using namespace Qt::StringLiterals;

namespace FieldFormat
{
namespace
{
// The arguments of the first call to `function` in `script`, or nothing if there's none.
// Strings lose their quotes (their spaces are kept); JavaScript escapes in them are undone.
std::optional<QStringList> callArguments(const QString &script, const QString &function)
{
    static const QString separators = u"(\\s;{}=!&|+-*/,"_s;
    qsizetype at = 0;
    while ((at = script.indexOf(function, at)) >= 0) {
        const bool wordStart = at == 0 || separators.contains(script.at(at - 1));
        qsizetype i = at + function.size();
        at = i;
        while (i < script.size() && script.at(i).isSpace())
            ++i;
        if (!wordStart || i >= script.size() || script.at(i) != u'(')
            continue;
        QStringList args;
        QString current;
        QChar quote;
        int depth = 0;
        for (++i; i < script.size(); ++i) {
            const QChar c = script.at(i);
            if (!quote.isNull()) {
                if (c == u'\\' && i + 1 < script.size()) {
                    current += script.at(++i);
                } else if (c == quote) {
                    quote = QChar();
                } else {
                    current += c;
                }
            } else if (c.isSpace()) {
                continue; // between tokens; spaces inside strings are kept
            } else if (c == u'"' || c == u'\'') {
                quote = c;
            } else if (c == u'(') {
                ++depth;
                current += c;
            } else if (c == u')' && depth > 0) {
                --depth;
                current += c;
            } else if (c == u')' || (c == u',' && depth == 0)) {
                if (c == u',' || !current.isEmpty() || !args.isEmpty())
                    args << current;
                current.clear();
                if (c == u')')
                    return args;
            } else {
                current += c;
            }
        }
        return std::nullopt; // unbalanced: not a call Kachet can read
    }
    return std::nullopt;
}

int toInt(const QStringList &args, int index, int fallback)
{
    bool ok = false;
    const int n = args.value(index).toInt(&ok);
    return ok ? n : fallback;
}

bool toBool(const QStringList &args, int index, bool fallback)
{
    const QString s = args.value(index).trimmed();
    if (s == u"true"_s || s == u"1"_s)
        return true;
    if (s == u"false"_s || s == u"0"_s)
        return false;
    return fallback;
}

// Acrobat's numbered formats (AFDate_Format, AFTime_Format).
const QStringList DateFormats = {u"m/d"_s,         u"m/d/yy"_s,         u"mm/dd/yy"_s,     u"mm/yy"_s,         u"d-mmm"_s,
                                 u"d-mmm-yy"_s,    u"dd-mmm-yy"_s,      u"yy-mm-dd"_s,     u"mmm-yy"_s,        u"mmmm-yy"_s,
                                 u"mmm d, yyyy"_s, u"mmmm d, yyyy"_s,   u"m/d/yy h:MM tt"_s, u"m/d/yy HH:MM"_s};
const QStringList TimeFormats = {u"HH:MM"_s, u"h:MM tt"_s, u"HH:MM:ss"_s, u"h:MM:ss tt"_s};

const QLocale English(QLocale::English, QLocale::UnitedStates);

// --- numbers ---

QString groupDigits(const QString &digits, QChar separator)
{
    QString out;
    const qsizetype n = digits.size();
    for (qsizetype i = 0; i < n; ++i) {
        if (i > 0 && (n - i) % 3 == 0)
            out += separator;
        out += digits.at(i);
    }
    return out;
}

QString formatNumber(const Rule &rule, double value)
{
    const bool percent = rule.kind == Rule::Kind::Percent;
    const double shownValue = percent ? value * 100 : value;
    const int decimals = std::clamp(rule.decimals, 0, 10);
    const QString fixed = QString::number(std::fabs(shownValue), 'f', decimals); // "1234.50"
    const qsizetype dot = fixed.indexOf(u'.');
    const QString whole = dot < 0 ? fixed : fixed.left(dot);
    const QString fraction = dot < 0 ? QString() : fixed.mid(dot + 1);
    const bool commaDecimal = rule.separatorStyle == 2 || rule.separatorStyle == 3;
    QString number = rule.separatorStyle == 0 ? groupDigits(whole, u',') : rule.separatorStyle == 2 ? groupDigits(whole, u'.') : whole;
    if (!fraction.isEmpty())
        number += (commaDecimal ? u',' : u'.') + fraction;
    if (percent)
        number += u'%';
    else if (!rule.currency.isEmpty())
        number = rule.currencyFirst ? QString(rule.currency + number) : QString(number + rule.currency);
    // Rounded to nothing: no minus sign on a zero.
    const bool negative = shownValue < 0 && QString(fixed).remove(u'0').remove(u'.') != QString();
    if (!negative)
        return number;
    return rule.negativeStyle >= 2 ? QString(u'(' + number + u')') : QString(u'-' + number);
}

// Reads a number typed the way the rule writes them (or plainly), or nothing.
std::optional<double> readNumber(const Rule &rule, QString s, bool *hadPercent)
{
    s = s.trimmed();
    if (!rule.currency.trimmed().isEmpty())
        s.remove(rule.currency.trimmed());
    s.remove(u' ');
    s.remove(QChar(0x00a0));
    *hadPercent = s.endsWith(u'%');
    if (*hadPercent)
        s.chop(1);
    bool negative = false;
    if (s.startsWith(u'(') && s.endsWith(u')')) {
        negative = true;
        s = s.mid(1, s.size() - 2);
    }
    if (s.startsWith(u'-')) {
        negative = !negative;
        s.remove(0, 1);
    }
    switch (rule.separatorStyle) {
    case 2: // 1.234,56
        s.remove(u'.');
        s.replace(u',', u'.');
        break;
    case 3: // 1234,56 (a point is taken as the decimal too)
        s.replace(u',', u'.');
        break;
    default: // 1,234.56 or 1234.56
        s.remove(u',');
        break;
    }
    static const QRegularExpression plain(u"^(\\d+\\.?\\d*|\\.\\d+)$"_s);
    if (!plain.match(s).hasMatch())
        return std::nullopt;
    const double v = QLocale::c().toDouble(s);
    return negative ? -v : v;
}

QString canonical(double v)
{
    QString s = QString::number(v, 'f', 10);
    if (s.contains(u'.')) {
        while (s.endsWith(u'0'))
            s.chop(1);
        if (s.endsWith(u'.'))
            s.chop(1);
    }
    return s == u"-0"_s ? u"0"_s : s;
}

// --- dates and times ---

QString formatDateTime(const QString &pattern, const QDate &date, const QTime &time)
{
    QString out;
    for (qsizetype i = 0; i < pattern.size();) {
        const QChar c = pattern.at(i);
        qsizetype n = 1;
        while (i + n < pattern.size() && pattern.at(i + n) == c)
            ++n;
        const auto two = [](int v) { return QString::number(v).rightJustified(2, u'0'); };
        switch (c.unicode()) {
        case 'd':
            out += n == 1 ? QString::number(date.day()) : n == 2 ? two(date.day()) : English.dayName(date.dayOfWeek(), n == 3 ? QLocale::ShortFormat : QLocale::LongFormat);
            break;
        case 'm':
            out += n == 1 ? QString::number(date.month()) : n == 2 ? two(date.month()) : English.monthName(date.month(), n == 3 ? QLocale::ShortFormat : QLocale::LongFormat);
            break;
        case 'y':
            out += n <= 2 ? two(date.year() % 100) : QString::number(date.year());
            break;
        case 'H':
            out += n == 1 ? QString::number(time.hour()) : two(time.hour());
            break;
        case 'h': {
            const int h = time.hour() % 12 == 0 ? 12 : time.hour() % 12;
            out += n == 1 ? QString::number(h) : two(h);
            break;
        }
        case 'M':
            out += n == 1 ? QString::number(time.minute()) : two(time.minute());
            break;
        case 's':
            out += n == 1 ? QString::number(time.second()) : two(time.second());
            break;
        case 't':
            out += (time.hour() < 12 ? u"am"_s : u"pm"_s).left(n).toLower();
            break;
        default:
            out += QString(n, c);
            break;
        }
        i += n;
    }
    return out;
}

int monthFromWord(const QString &word)
{
    if (word.size() < 3)
        return 0;
    for (int m = 1; m <= 12; ++m)
        if (English.monthName(m, QLocale::LongFormat).startsWith(word, Qt::CaseInsensitive))
            return m;
    return 0;
}

struct Pieces {
    QList<int> numbers;
    QList<int> numberLengths;
    int month = 0; // from a month name
    int meridiem = 0; // 1 am, 2 pm
};

Pieces split(const QString &typed)
{
    Pieces p;
    static const QRegularExpression token(u"(\\d+)|([A-Za-z]+)"_s);
    for (const QRegularExpressionMatch &m : token.globalMatch(typed)) {
        if (m.capturedLength(1)) {
            p.numbers << m.captured(1).toInt();
            p.numberLengths << int(m.capturedLength(1));
        } else {
            const QString word = m.captured(2).toLower();
            if (word == u"am"_s || word == u"a"_s)
                p.meridiem = 1;
            else if (word == u"pm"_s || word == u"p"_s)
                p.meridiem = 2;
            else if (const int month = monthFromWord(word))
                p.month = month;
        }
    }
    return p;
}

int fullYear(int year, int digits)
{
    if (digits > 2)
        return year;
    return year < 50 ? 2000 + year : 1900 + year;
}

std::optional<QTime> readTime(QList<int> numbers, int meridiem)
{
    if (numbers.isEmpty() || numbers.size() > 3)
        return std::nullopt;
    int h = numbers.value(0), m = numbers.value(1), s = numbers.value(2);
    if (numbers.size() == 1 && h >= 100) { // "930" or "1430"
        m = h % 100;
        h /= 100;
    }
    if (meridiem) {
        if (h < 1 || h > 12)
            return std::nullopt;
        h = h % 12 + (meridiem == 2 ? 12 : 0);
    }
    const QTime t(h, m, s);
    return t.isValid() ? std::optional(t) : std::nullopt;
}

// The order of year, month and day in a date pattern, such as "mdy".
QString dateOrder(const QString &pattern)
{
    QString order;
    for (const QChar c : pattern)
        if ((c == u'y' || c == u'm' || c == u'd') && !order.contains(c))
            order += c;
    return order;
}

std::optional<QDateTime> readDate(const QString &pattern, const QString &typed, const QDate &today)
{
    Pieces p = split(typed);
    QString order = dateOrder(pattern);
    const bool hasTime = pattern.contains(u'H') || pattern.contains(u'h');
    // Typed the ISO way (2026-03-15): year first, whatever the pattern.
    if (p.month == 0 && p.numbers.size() >= 3 && p.numberLengths.value(0) == 4)
        order = u"ymd"_s;
    if (p.month)
        order.remove(u'm');
    QDate date;
    int year = today.year(), month = p.month, day = 1;
    int used = 0;
    const int wanted = int(order.size());
    // The year may be left out: this year.
    const int typedDateNumbers = std::min<int>(int(p.numbers.size()), hasTime ? wanted : int(p.numbers.size()));
    const bool yearMissing = order.contains(u'y') && typedDateNumbers == wanted - 1;
    for (const QChar part : std::as_const(order)) {
        if (part == u'y' && yearMissing)
            continue;
        if (used >= p.numbers.size())
            return std::nullopt;
        const int n = p.numbers.at(used);
        const int digits = p.numberLengths.at(used);
        ++used;
        if (part == u'y')
            year = fullYear(n, digits);
        else if (part == u'm')
            month = n;
        else
            day = n;
    }
    date = QDate(year, month, day);
    if (!date.isValid())
        return std::nullopt;
    QTime time(0, 0);
    if (hasTime) {
        const QList<int> rest = p.numbers.mid(used);
        if (!rest.isEmpty()) {
            const std::optional<QTime> t = readTime(rest, p.meridiem);
            if (!t)
                return std::nullopt;
            time = *t;
        }
    } else if (used != p.numbers.size()) {
        return std::nullopt; // numbers left over: not a date in this form
    }
    return QDateTime(date, time);
}

// --- special formats and masks ---

QString digitsOnly(const QString &s)
{
    QString d;
    for (const QChar c : s)
        if (c.isDigit())
            d += c;
    return d;
}

QString specialShown(int special, const QString &digits)
{
    switch (special) {
    case 0:
        return digits.size() == 5 ? digits : QString();
    case 1:
        return digits.size() == 9 ? digits.left(5) + u'-' + digits.mid(5) : QString();
    case 2:
        if (digits.size() == 10)
            return u'(' + digits.left(3) + u") "_s + digits.mid(3, 3) + u'-' + digits.mid(6);
        if (digits.size() == 7)
            return digits.left(3) + u'-' + digits.mid(3);
        return QString();
    case 3:
        return digits.size() == 9 ? digits.left(3) + u'-' + digits.mid(3, 2) + u'-' + digits.mid(5) : QString();
    }
    return QString();
}

bool isSlot(QChar c)
{
    return c == u'9' || c == u'A' || c == u'O' || c == u'X';
}

bool fitsSlot(QChar slot, QChar c)
{
    switch (slot.unicode()) {
    case '9':
        return c.isDigit();
    case 'A':
        return c.isLetter();
    case 'O':
        return c.isLetterOrNumber();
    default:
        return true; // X: any character
    }
}

QString maskHint(const QString &mask)
{
    QStringList legend;
    if (mask.contains(u'9'))
        legend << i18nc("@info explains a character in a pattern such as 999-99-9999", "9 is a digit");
    if (mask.contains(u'A'))
        legend << i18nc("@info explains a character in a pattern such as AA-9999", "A is a letter");
    if (mask.contains(u'O'))
        legend << i18nc("@info explains a character in a pattern", "O is a letter or digit");
    if (mask.contains(u'X'))
        legend << i18nc("@info explains a character in a pattern", "X is any character");
    return i18nc("@info %1 is a pattern such as 999-99-9999, %2 what its letters mean", "Enter it in the form %1 (%2).", mask, legend.join(u", "_s));
}

QString rangeProblem(const Rule &rule, const QString &low, const QString &high)
{
    if (rule.minimum && rule.maximum)
        return i18nc("@info", "Enter a number from %1 to %2.", low, high);
    if (rule.minimum)
        return i18nc("@info", "Enter a number of at least %1.", low);
    return i18nc("@info", "Enter a number of at most %1.", high);
}
} // namespace

Rule parse(const QString &keystroke, const QString &format, const QString &validate)
{
    Rule rule;
    // The format script says how the value looks; the keystroke script, what may be typed.
    // Either may be the only one there.
    const QString scripts[] = {format, keystroke};
    for (const QString &script : scripts) {
        if (rule.kind != Rule::Kind::None)
            break;
        if (const auto a = callArguments(script, u"AFNumber_Format"_s).value_or(callArguments(script, u"AFNumber_Keystroke"_s).value_or(QStringList()));
            !a.isEmpty()) {
            rule.kind = Rule::Kind::Number;
            rule.decimals = toInt(a, 0, 2);
            rule.separatorStyle = toInt(a, 1, 0);
            rule.negativeStyle = toInt(a, 2, 0);
            rule.currency = a.value(4);
            rule.currencyFirst = toBool(a, 5, true);
        } else if (const auto p = callArguments(script, u"AFPercent_Format"_s).value_or(callArguments(script, u"AFPercent_Keystroke"_s).value_or(QStringList()));
                   !p.isEmpty()) {
            rule.kind = Rule::Kind::Percent;
            rule.decimals = toInt(p, 0, 2);
            rule.separatorStyle = toInt(p, 1, 0);
        } else if (const auto d = callArguments(script, u"AFDate_FormatEx"_s).value_or(callArguments(script, u"AFDate_KeystrokeEx"_s).value_or(QStringList()));
                   !d.isEmpty() && !d.at(0).isEmpty()) {
            rule.kind = Rule::Kind::Date;
            rule.pattern = d.at(0);
        } else if (const auto n = callArguments(script, u"AFDate_Format"_s).value_or(callArguments(script, u"AFDate_Keystroke"_s).value_or(QStringList()));
                   !n.isEmpty()) {
            rule.kind = Rule::Kind::Date;
            rule.pattern = DateFormats.value(toInt(n, 0, 0), DateFormats.at(0));
        } else if (const auto t = callArguments(script, u"AFTime_FormatEx"_s).value_or(callArguments(script, u"AFTime_KeystrokeEx"_s).value_or(QStringList()));
                   !t.isEmpty() && !t.at(0).isEmpty()) {
            rule.kind = Rule::Kind::Time;
            rule.pattern = t.at(0);
        } else if (const auto tn = callArguments(script, u"AFTime_Format"_s).value_or(callArguments(script, u"AFTime_Keystroke"_s).value_or(QStringList()));
                   !tn.isEmpty()) {
            rule.kind = Rule::Kind::Time;
            rule.pattern = TimeFormats.value(toInt(tn, 0, 0), TimeFormats.at(0));
        } else if (const auto m = callArguments(script, u"AFSpecial_KeystrokeEx"_s); m && !m->value(0).isEmpty()) {
            rule.kind = Rule::Kind::Mask;
            rule.mask = m->at(0);
        } else if (const auto s = callArguments(script, u"AFSpecial_Format"_s).value_or(callArguments(script, u"AFSpecial_Keystroke"_s).value_or(QStringList()));
                   !s.isEmpty()) {
            const int special = toInt(s, 0, -1);
            if (special >= 0 && special <= 3) {
                rule.kind = Rule::Kind::Special;
                rule.special = special;
            }
        }
    }
    if (const auto r = callArguments(validate, u"AFRange_Validate"_s)) {
        bool ok = false;
        const double low = r->value(1).toDouble(&ok);
        if (toBool(*r, 0, false) && ok)
            rule.minimum = low;
        const double high = r->value(3).toDouble(&ok);
        if (toBool(*r, 2, false) && ok)
            rule.maximum = high;
    }
    return rule;
}

Checked check(const Rule &rule, const QString &typed, const QDate &today)
{
    Checked c;
    const QString text = typed.trimmed();
    if (text.isEmpty() || rule.isEmpty()) {
        c.value = rule.isEmpty() ? typed : QString();
        c.shown = c.value;
        return c;
    }
    switch (rule.kind) {
    case Rule::Kind::None:
    case Rule::Kind::Number:
    case Rule::Kind::Percent: {
        Rule numberRule = rule;
        if (numberRule.kind == Rule::Kind::None) // only a range: plain numbers
            numberRule.kind = Rule::Kind::Number, numberRule.separatorStyle = 1, numberRule.decimals = 0;
        bool hadPercent = false;
        std::optional<double> v = readNumber(numberRule, text, &hadPercent);
        if (!v || (hadPercent && rule.kind == Rule::Kind::Number)) {
            c.ok = false;
            c.problem = rule.kind == Rule::Kind::Percent ? i18nc("@info %1 is an example", "Enter a percentage, like %1.", formatNumber(rule, 0.125))
                        : rule.kind == Rule::Kind::None  ? i18nc("@info", "Enter a number.")
                                                          : i18nc("@info %1 is an example", "Enter a number, like %1.", formatNumber(rule, 1234.5));
            return c;
        }
        if (hadPercent) // "12.5%" in a percentage field is 0.125
            *v /= 100;
        const double compared = *v;
        if ((rule.minimum && compared < *rule.minimum) || (rule.maximum && compared > *rule.maximum)) {
            c.ok = false;
            c.problem = rangeProblem(rule, rule.minimum ? QLocale().toString(*rule.minimum) : QString(), rule.maximum ? QLocale().toString(*rule.maximum) : QString());
            return c;
        }
        c.value = canonical(*v);
        c.shown = rule.kind == Rule::Kind::None ? c.value : formatNumber(rule, *v);
        return c;
    }
    case Rule::Kind::Date: {
        const std::optional<QDateTime> when = readDate(rule.pattern, text, today);
        if (!when) {
            c.ok = false;
            c.problem = i18nc("@info %1 is today's date in the field's format, %2 the format", "Enter a date like %1 (%2).",
                              formatDateTime(rule.pattern, today, QTime(9, 30)), rule.pattern);
            return c;
        }
        c.value = c.shown = formatDateTime(rule.pattern, when->date(), when->time());
        return c;
    }
    case Rule::Kind::Time: {
        const Pieces p = split(text);
        const std::optional<QTime> t = readTime(p.numbers, p.meridiem);
        if (!t) {
            c.ok = false;
            c.problem = i18nc("@info %1 is an example time in the field's format", "Enter a time like %1.", formatDateTime(rule.pattern, today, QTime(9, 30)));
            return c;
        }
        c.value = c.shown = formatDateTime(rule.pattern, today, *t);
        return c;
    }
    case Rule::Kind::Special: {
        static const QRegularExpression allowed(u"^[0-9 ()\\-.+]+$"_s);
        const QString digits = digitsOnly(text);
        const QString formatted = allowed.match(text).hasMatch() ? specialShown(rule.special, digits) : QString();
        if (formatted.isEmpty()) {
            c.ok = false;
            switch (rule.special) {
            case 0:
                c.problem = i18nc("@info", "Enter a 5-digit ZIP code.");
                break;
            case 1:
                c.problem = i18nc("@info", "Enter a ZIP+4 code, like 12345-6789.");
                break;
            case 2:
                c.problem = i18nc("@info", "Enter a phone number, like (555) 123-4567.");
                break;
            default:
                c.problem = i18nc("@info", "Enter a social security number, like 123-45-6789.");
                break;
            }
            return c;
        }
        c.value = digits;
        c.shown = formatted;
        return c;
    }
    case Rule::Kind::Mask: {
        // What was typed, less the pattern's own separators, fills its slots in order.
        QString literals;
        for (const QChar m : rule.mask)
            if (!isSlot(m) && !literals.contains(m))
                literals += m;
        QString chars;
        for (const QChar ch : text)
            if (!literals.contains(ch))
                chars += ch;
        QString out;
        qsizetype next = 0;
        bool fits = true;
        for (const QChar m : rule.mask) {
            if (!isSlot(m)) {
                out += m;
                continue;
            }
            if (next >= chars.size() || !fitsSlot(m, chars.at(next))) {
                fits = false;
                break;
            }
            out += chars.at(next++);
        }
        if (!fits || next != chars.size()) {
            c.ok = false;
            c.problem = maskHint(rule.mask);
            return c;
        }
        c.value = c.shown = out;
        return c;
    }
    }
    return c;
}

QString shown(const Rule &rule, const QString &value)
{
    if (value.isEmpty() || rule.isEmpty())
        return value;
    switch (rule.kind) {
    case Rule::Kind::Number:
    case Rule::Kind::Percent: {
        // Held plainly ("1234.5"); a comma as the decimal point, from another program, too.
        QString plain = value.trimmed();
        if (!plain.contains(u'.') && plain.count(u',') == 1)
            plain.replace(u',', u'.');
        bool ok = false;
        const double v = QLocale::c().toDouble(plain, &ok);
        return ok ? formatNumber(rule, v) : value;
    }
    case Rule::Kind::Special: {
        const QString formatted = specialShown(rule.special, digitsOnly(value));
        return formatted.isEmpty() ? value : formatted;
    }
    default:
        return value; // dates, times and masks are held as shown
    }
}
}
