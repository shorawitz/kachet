// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "overlay.h"

#include <QFont>
#include <QHash>
#include <QList>
#include <QRawFont>
#include <QString>

class QPainter;

// How a text box is laid out and drawn: shared by the editor and by saving, so text
// that has to be drawn into the PDF (anything Helvetica's built-in encoding can't show)
// comes out exactly as it was shown.
namespace OverlayText
{
// The font is laid out at this many pixels and scaled, so any point size (10.5,
// 11.25...) shows exactly; QFont pixel sizes are whole numbers.
inline constexpr qreal BaseSize = 100.0;

// The saved PDF uses the built-in Helvetica, which PDF readers on Linux draw with URW's
// clone: Nimbus Sans, or TeX Gyre Heros where that is what's installed (as in the
// Flatpak runtime). Liberation Sans has the same widths, but not quite the same shapes.
// Characters none of these have come from whatever font the system offers for them.
QFont font(Overlay::Font font);

// The glyphs drawn, font by font (by PostScript name), in the order each was first
// drawn: Qt's PDF writer numbers a font's glyphs in that order. Names() then works out
// which characters each one stands for.
struct Glyphs {
    struct Glyph {
        quint32 index = 0;
        QString characters; // empty when nothing could be worked out
    };
    struct Font {
        QRawFont raw;
        QString text; // the text drawn in it, for working out its glyphs
        QList<Glyph> glyphs;
    };
    QHash<QString, Font> byFont;

    // Fills in Glyph::characters by shaping each character in the font on its own and in
    // its joined forms (and each neighbouring pair, for ligatures): whatever single glyph
    // that gives is that character's. Qt's own report of where each glyph came from isn't
    // reliable for right-to-left text.
    void name();
};

// Draws the text box with its top left at (0, 0), in points, as the editor shows it.
// `glyphs`, if given, collects what was drawn (across calls, in drawing order).
void draw(QPainter *painter, const Overlay &overlay, Glyphs *glyphs = nullptr);

// A font's PostScript name, from its 'name' table: how PDF files name it.
QString postScriptName(const QRawFont &font);
}
