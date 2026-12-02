// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "overlaytext.h"

#include <QGlyphRun>
#include <QPainter>
#include <QRawFont>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextLayout>

#include <algorithm>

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

QString OverlayText::postScriptName(const QRawFont &font)
{
    // The 'name' table: format, count, string offset, then 12-byte records.
    const QByteArray table = font.fontTable("name");
    auto u16 = [&table](qsizetype at) {
        return at + 2 <= table.size() ? quint16((uchar(table.at(at)) << 8) | uchar(table.at(at + 1))) : quint16(0);
    };
    const int count = u16(2);
    const int strings = u16(4);
    QString mac;
    for (int i = 0; i < count; ++i) {
        const qsizetype record = 6 + qsizetype(i) * 12;
        if (u16(record + 6) != 6) // PostScript name
            continue;
        const int platform = u16(record);
        const qsizetype length = u16(record + 8);
        const qsizetype at = strings + u16(record + 10);
        if (at + length > table.size())
            continue;
        if (platform == 3 || platform == 0) { // UTF-16 big-endian
            QString name;
            for (qsizetype c = 0; c + 1 < length; c += 2)
                name += QChar(u16(at + c));
            return name;
        }
        if (platform == 1)
            mac = QString::fromLatin1(table.mid(at, length));
    }
    return mac;
}

void OverlayText::draw(QPainter *painter, const Overlay &overlay, Glyphs *glyphs)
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
    document.documentLayout(); // lays it out

    painter->save();
    painter->scale(overlay.fontSize / BaseSize, overlay.fontSize / BaseSize);
    // Glyph by glyph rather than through the document's own drawing: the same glyphs in
    // the same places, but this way it's known which characters each glyph stands for.
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        QTextLayout *layout = block.layout();
        const QString text = block.text();
        for (int l = 0; l < layout->lineCount(); ++l) {
            const QTextLine line = layout->lineAt(l);
            // One stretch per colour, in order.
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QTextFragment fragment = it.fragment();
                const int from = std::max(fragment.position() - block.position(), line.textStart());
                const int to = std::min(fragment.position() - block.position() + fragment.length(), line.textStart() + line.textLength());
                if (from >= to)
                    continue;
                const QTextCharFormat format = fragment.charFormat();
                const QColor color = format.hasProperty(QTextFormat::ForegroundBrush) ? format.foreground().color() : overlay.color;
                const QList<QGlyphRun> runs = line.glyphRuns(from, to - from, QTextLayout::RetrieveGlyphIndexes | QTextLayout::RetrieveGlyphPositions);
                painter->setPen(color);
                for (const QGlyphRun &run : runs) {
                    painter->drawGlyphRun(layout->position(), run);
                    if (!glyphs)
                        continue;
                    Glyphs::Font &font = glyphs->byFont[postScriptName(run.rawFont())];
                    if (!font.raw.isValid())
                        font.raw = run.rawFont();
                    font.text += text.mid(from, to - from) + u' ';
                    for (const quint32 index : run.glyphIndexes())
                        if (std::none_of(font.glyphs.cbegin(), font.glyphs.cend(), [index](const Glyphs::Glyph &g) {
                                return g.index == index;
                            }))
                            font.glyphs.append(Glyphs::Glyph{index, QString()});
                }
            }
        }
    }
    painter->restore();
}

namespace
{
// The glyphs `text` is shaped into in `font`, without those of `filler` (the joining
// stroke used to put a letter in its joined forms).
QList<quint32> shaped(const QRawFont &font, const QString &text, const QList<quint32> &filler)
{
    QFont f(font.familyName());
    f.setStyleName(font.styleName());
    f.setPixelSize(int(OverlayText::BaseSize));
    QTextLayout layout(text, f);
    layout.beginLayout();
    QTextLine line = layout.createLine();
    layout.endLayout();
    QList<quint32> out;
    for (const QGlyphRun &run : line.glyphRuns(-1, -1, QTextLayout::RetrieveGlyphIndexes)) {
        if (run.rawFont().familyName() != font.familyName() || run.rawFont().styleName() != font.styleName())
            return {}; // drawn in another font: says nothing about this one
        for (const quint32 g : run.glyphIndexes())
            if (!filler.contains(g))
                out.append(g);
    }
    return out;
}
} // namespace

void OverlayText::Glyphs::name()
{
    static const QChar tatweel(0x0640); // joins a letter on either side without a letter of its own
    for (Font &font : byFont) {
        QHash<quint32, QString> named;
        const QList<quint32> filler = shaped(font.raw, QString(tatweel), {});
        auto learn = [&](const QString &probe, const QString &meaning) {
            const QList<quint32> g = shaped(font.raw, probe, filler);
            if (g.size() == 1 && !named.contains(g.first()))
                named.insert(g.first(), meaning);
        };
        const QString &text = font.text;
        for (qsizetype i = 0; i < text.size(); ++i) {
            const QString c = text.at(i).isHighSurrogate() && i + 1 < text.size() ? text.mid(i, 2) : QString(text.at(i));
            learn(c, c);
            learn(c + tatweel, c);
            learn(tatweel + c + tatweel, c);
            learn(tatweel + c, c);
            if (i + c.size() < text.size()) { // ligatures of two
                const QString pair = c + text.at(i + c.size());
                learn(pair, pair);
                learn(tatweel + pair, pair);
                learn(pair + tatweel, pair);
                learn(tatweel + pair + tatweel, pair);
            }
            i += c.size() - 1;
        }
        for (Glyph &g : font.glyphs)
            g.characters = named.value(g.index);
    }
}
