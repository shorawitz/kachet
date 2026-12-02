// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "overlaytext.h"

#include <QAbstractTextDocumentLayout>
#include <QPainter>
#include <QTextCursor>
#include <QTextDocument>

QFont OverlayText::font(Overlay::Font font)
{
    QFont f;
    if (font == Overlay::Font::ZapfDingbats) {
        // URW's ZapfDingbats clone, which PDF readers on Linux use for the built-in font.
        f.setFamilies({QStringLiteral("D050000L"), QStringLiteral("Dingbats"), QStringLiteral("ZapfDingbats")});
    } else {
        f.setFamilies({QStringLiteral("Nimbus Sans"), QStringLiteral("TeX Gyre Heros"), QStringLiteral("Liberation Sans"), QStringLiteral("Arimo"),
                       QStringLiteral("Helvetica"), QStringLiteral("Arial")});
    }
    f.setPixelSize(int(BaseSize));
    f.setHintingPreference(QFont::PreferNoHinting);
    f.setKerning(false); // the PDF text isn't kerned either
    return f;
}

void OverlayText::draw(QPainter *painter, const Overlay &overlay)
{
    // The same document the editor's text item has: same font, no margin, the words
    // coloured the same way.
    QTextDocument document;
    document.setDefaultFont(font(overlay.font));
    document.setDocumentMargin(0);
    document.setPlainText(overlay.text);
    QTextCursor cursor(&document);
    for (const ColorSpan &span : overlay.spans) {
        cursor.setPosition(span.start);
        cursor.setPosition(span.start + span.length, QTextCursor::KeepAnchor);
        QTextCharFormat format;
        format.setForeground(span.color);
        cursor.mergeCharFormat(format);
    }
    painter->save();
    painter->scale(overlay.fontSize / BaseSize, overlay.fontSize / BaseSize);
    QAbstractTextDocumentLayout::PaintContext context;
    context.palette.setColor(QPalette::Text, overlay.color);
    document.documentLayout()->draw(painter, context);
    painter->restore();
}
