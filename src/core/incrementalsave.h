// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>

#include <optional>

class QPDF;

// Saving by adding to the end of a PDF instead of rewriting it: the PDF's own
// "incremental update". The original bytes stay exactly as they were, and only the
// objects that changed or are new are written after them, with an index pointing back
// at the original's. A digital signature covers the bytes up to where it was made, so
// it stays valid for what was signed; readers show that more was added afterwards.
namespace IncrementalSave
{
// `base` with an update holding every object of `changed` that isn't the same in
// `base`. `changed` must have been read from `base` and then edited. Nothing if the
// file can't be added to safely (encrypted, damaged, or its index can't be found); the
// caller then rewrites it. With nothing changed, `base` itself.
std::optional<QByteArray> append(const QByteArray &base, QPDF &changed);

// The bytes before the last update, when `pdf` is `base` plus exactly one update made by
// append(): `base` is how long the original was. Nothing if the file isn't that (another
// update came after, or it was rewritten).
std::optional<QByteArray> beforeLastUpdate(const QByteArray &pdf, qint64 base);
}
