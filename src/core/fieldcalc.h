// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

// Fields whose value is worked out from other fields: a total, a product, an average.
//
// Acrobat writes the two kinds it offers in its field properties as calculation scripts
// Kachet can read without running JavaScript:
//   "Value is the sum (+) of the following fields"  AFSimple_Calculate("SUM", ["a", "b"])
//   "Simplified field notation"                      /** BVCALC Qty * Price EVCALC **/ ...
// Anything else is the form maker's own JavaScript, which Kachet doesn't run.
namespace FieldCalc
{
struct Calculation {
    enum class Kind { None, Simple, Notation };
    Kind kind = Kind::None;
    QString operation;  // Simple: SUM, PRD, AVG, MIN or MAX
    QStringList fields; // Simple: the fields (a group's name stands for all of it)
    QString expression; // Notation: such as "Qty * Price + Shipping"
};

// The calculation in a field's calculate script; Kind::None if it's one Kachet can't do.
Calculation parse(const QString &script);

// The value of a calculation. `valuesOf` gives the values of the fields a name stands
// for: one field, or every field of a group. Empty or not a number counts as 0, as in
// Acrobat. Nothing if the result isn't a number (such as a division by zero).
std::optional<double> evaluate(const Calculation &calculation, const std::function<QStringList(const QString &name)> &valuesOf);

// A field's value as a number, read the forgiving way Acrobat does: "$1,234.50",
// "(20)", "1.234,5" and " 7 " all count; anything else is nothing.
std::optional<double> toNumber(const QString &value);

// How a calculated number is held in the field: plain, such as "1234.5".
QString plain(double value);
}
