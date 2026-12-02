// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "overlay.h"

#include <QFont>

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

// Draws the text box with its top left at (0, 0), in points, as the editor shows it.
void draw(QPainter *painter, const Overlay &overlay);
}
