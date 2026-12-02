// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDate>
#include <QString>

#include <optional>

// The format and validation rules a form's maker put on a text field, and checking what
// is typed against them.
//
// Forms carry these rules as JavaScript calls to Acrobat's standard form functions
// (AFNumber_Format, AFDate_FormatEx, AFSpecial_Format, AFRange_Validate...), in the
// field's keystroke, format and validate actions. Kachet runs no JavaScript: it
// recognises those calls by name and does what they do. Anything else is left alone.
namespace FieldFormat
{
struct Rule {
    enum class Kind { None, Number, Percent, Date, Time, Special, Mask };
    Kind kind = Kind::None;

    // Number and Percent
    int decimals = 2;
    int separatorStyle = 0; // 0: 1,234.56  1: 1234.56  2: 1.234,56  3: 1234,56
    int negativeStyle = 0;  // 0 and 1: -1,234.56  2 and 3: (1,234.56)
    QString currency;
    bool currencyFirst = true;

    // Date and Time: Acrobat's pattern, such as "mm/dd/yyyy" or "h:MM tt".
    QString pattern;

    // Special: 0 ZIP code, 1 ZIP+4, 2 phone number, 3 social security number.
    int special = -1;
    // Mask (AFSpecial_KeystrokeEx): 9 a digit, A a letter, O a letter or digit,
    // X any character; anything else as it is.
    QString mask;

    // AFRange_Validate
    std::optional<double> minimum;
    std::optional<double> maximum;

    bool isEmpty() const { return kind == Kind::None && !minimum && !maximum; }
};

// The rule in a field's keystroke, format and validate scripts (any of them may be empty).
Rule parse(const QString &keystroke, const QString &format, const QString &validate);

struct Checked {
    bool ok = true;
    QString value;   // what the field holds
    QString shown;   // what the page shows (formatted)
    QString problem; // when not ok: what's wrong, for the person filling in
};

// Checks what was typed. Empty is always fine here (required fields are checked when
// saving). `today` fills in a missing year for dates.
Checked check(const Rule &rule, const QString &typed, const QDate &today = QDate::currentDate());

// How the value looks on the page, or the value itself if it doesn't fit the rule.
QString shown(const Rule &rule, const QString &value);
}
