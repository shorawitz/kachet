// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QList>
#include <QRectF>
#include <QString>

// A stretch of a text box in its own colour; offsets count characters of Overlay::text,
// with each '\n' counting as one.
struct ColorSpan {
    int start = 0;
    int length = 0;
    QColor color;
    bool operator==(const ColorSpan &other) const = default;
};

// Something the user put on a page: a text box or an image (usually a signature).
// Positions are in PDF points on the page as it is shown, origin at the top left,
// after the page's /Rotate and CropBox are applied (the same space Poppler draws in).
struct Overlay {
    enum class Kind { Text, Image };
    // Both are built into every PDF reader, so neither is stored in the file.
    enum class Font { Helvetica, ZapfDingbats };

    Kind kind = Kind::Text;
    int page = 0; // 0-based
    QRectF rect;

    // Text: plain text, one line per '\n', drawn in Helvetica (built into every PDF reader,
    // so no font is stored in the file). Text Helvetica's encoding can't show is drawn
    // with the fonts the editor shows it in, with just the characters used embedded.
    QString text;
    Font font = Font::Helvetica; // ZapfDingbats: check marks (✓ ✔) and crosses (✗ ✘)
    qreal fontSize = 11.0;
    // Where the first baseline sits below the top of the box, and the distance between
    // baselines, both as multiples of fontSize. The editor passes its own font metrics
    // so the saved text lands where it was shown.
    qreal ascent = 0.905;
    qreal lineHeight = 1.149;
    QColor color = Qt::black; // the box's colour
    QList<ColorSpan> spans;   // words coloured differently, in order, not overlapping

    // Image: stored once in the file however many times it is placed.
    QImage image;
    QByteArray imageKey; // same key = same image; empty = derived from the pixels
};
