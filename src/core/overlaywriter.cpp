// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "overlaywriter.h"

#include "incrementalsave.h"
#include "overlaytext.h"
#include "pagegeometry.h"
#include "qpdfbytes.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPainter>
#include <QPdfWriter>
#include <QRegularExpression>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>

#include <algorithm>
#include <exception>
#include <memory>
#include <map>

using namespace Qt::StringLiterals;

namespace
{
QByteArray num(qreal v)
{
    if (qAbs(v) < 0.00005)
        return "0";
    QByteArray s = QByteArray::number(v, 'f', 4);
    while (s.endsWith('0'))
        s.chop(1);
    if (s.endsWith('.'))
        s.chop(1);
    return s;
}

QByteArray matrix(const QTransform &m)
{
    return num(m.m11()) + ' ' + num(m.m12()) + ' ' + num(m.m21()) + ' ' + num(m.m22()) + ' ' + num(m.dx()) + ' ' + num(m.dy());
}

QByteArray imageKey(const Overlay &o)
{
    if (!o.imageKey.isEmpty())
        return o.imageKey;
    const QImage img = o.image.convertToFormat(QImage::Format_ARGB32);
    return QCryptographicHash::hash(QByteArrayView(img.constBits(), img.sizeInBytes()), QCryptographicHash::Sha1);
}

// One image XObject (gray or RGB) plus a soft mask when the image has transparency.
// The data goes in raw; saving compresses it with Flate.
QPDFObjectHandle makeImage(QPDF &pdf, const QImage &source)
{
    const QImage img = source.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width();
    const int h = img.height();

    bool gray = true;
    bool transparent = false;
    for (int y = 0; y < h && (gray || !transparent); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p = line[x];
            if (qRed(p) != qGreen(p) || qGreen(p) != qBlue(p))
                gray = false;
            if (qAlpha(p) != 255)
                transparent = true;
        }
    }

    QByteArray color;
    QByteArray alpha;
    color.reserve(w * h * (gray ? 1 : 3));
    alpha.reserve(transparent ? w * h : 0);
    for (int y = 0; y < h; ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p = line[x];
            if (gray) {
                color.append(char(qRed(p)));
            } else {
                color.append(char(qRed(p)));
                color.append(char(qGreen(p)));
                color.append(char(qBlue(p)));
            }
            if (transparent)
                alpha.append(char(qAlpha(p)));
        }
    }

    auto dictFor = [&](QPDFObjectHandle stream, const char *colorSpace) {
        QPDFObjectHandle d = stream.getDict();
        d.replaceKey("/Type", QPDFObjectHandle::newName("/XObject"));
        d.replaceKey("/Subtype", QPDFObjectHandle::newName("/Image"));
        d.replaceKey("/Width", QPDFObjectHandle::newInteger(w));
        d.replaceKey("/Height", QPDFObjectHandle::newInteger(h));
        d.replaceKey("/ColorSpace", QPDFObjectHandle::newName(colorSpace));
        d.replaceKey("/BitsPerComponent", QPDFObjectHandle::newInteger(8));
        return d;
    };

    QPDFObjectHandle image = pdf.newStream(qpdfString(color));
    QPDFObjectHandle dict = dictFor(image, gray ? "/DeviceGray" : "/DeviceRGB");
    if (transparent) {
        QPDFObjectHandle mask = pdf.newStream(qpdfString(alpha));
        dictFor(mask, "/DeviceGray");
        dict.replaceKey("/SMask", mask);
    }
    return image;
}

QPDFObjectHandle resourcesOf(QPDFPageObjectHelper &page)
{
    // Resources may be shared with other pages or inherited from the page tree. Adding our
    // uniquely named entries to the shared dictionary is harmless and keeps the file small.
    QPDFObjectHandle res = page.getAttribute("/Resources", false);
    if (!res.isDictionary()) {
        res = QPDFObjectHandle::newDictionary();
        page.getObjectHandle().replaceKey("/Resources", res);
    }
    return res;
}

QPDFObjectHandle subDictionary(QPDFObjectHandle res, const char *key)
{
    QPDFObjectHandle d = res.getKey(key);
    if (!d.isDictionary()) {
        d = QPDFObjectHandle::newDictionary();
        res.replaceKey(key, d);
    }
    return d;
}

} // namespace

namespace
{
// WinAnsi matches Latin-1 except for 0x80-0x9F, which hold these characters.
const QHash<char16_t, uchar> &winAnsiExtras()
{
    static const QHash<char16_t, uchar> extra = {
        {u'€', 0x80}, {u'‚', 0x82}, {u'ƒ', 0x83}, {u'„', 0x84}, {u'…', 0x85}, {u'†', 0x86}, {u'‡', 0x87},
        {u'ˆ', 0x88}, {u'‰', 0x89}, {u'Š', 0x8A}, {u'‹', 0x8B}, {u'Œ', 0x8C}, {u'Ž', 0x8E}, {u'‘', 0x91},
        {u'’', 0x92}, {u'“', 0x93}, {u'”', 0x94}, {u'•', 0x95}, {u'–', 0x96}, {u'—', 0x97}, {u'˜', 0x98},
        {u'™', 0x99}, {u'š', 0x9A}, {u'›', 0x9B}, {u'œ', 0x9C}, {u'ž', 0x9E}, {u'Ÿ', 0x9F},
    };
    return extra;
}

// The ZapfDingbats codes for the marks Kachet places.
const QHash<char16_t, char> &dingbatMarks()
{
    static const QHash<char16_t, char> marks = {
        {u'✓', '3'}, {u'✔', '4'}, {u'✕', '5'}, {u'✖', '6'}, {u'✗', '7'}, {u'✘', '8'},
    };
    return marks;
}
// Text Helvetica's built-in encoding can't show: anything past Latin-1 and WinAnsi's
// few extras (Polish, Greek, Cyrillic, Chinese...).
bool needsDrawing(const Overlay &o)
{
    if (o.kind != Overlay::Kind::Text || o.font != Overlay::Font::Helvetica)
        return false;
    QString unsupported;
    for (const QString &line : o.text.split(QLatin1Char('\n')))
        OverlayWriter::encodeWinAnsi(line, &unsupported);
    return !unsupported.isEmpty();
}

// Room around a drawn text box, so nothing that reaches past the box (an accent, an
// italic overhang) is cut off, and so rounding the page to whole points can't either.
qreal paddingOf(const Overlay &o)
{
    return o.fontSize;
}

// What a glyph Qt embedded stands for, as text a reader searches and copies. A font often
// gives one glyph to several characters, and Qt names the first: the tab for the space,
// a Kangxi radical (U+2F47 ⽇) or compatibility ideograph for the everyday character
// (U+65E5 日), the joined form of an Arabic letter (U+FEE3 ﻣ) for the letter (U+0645 م).
// Those are put back to what was typed.
QString everydayCharacters(const QString &meant)
{
    QString out;
    for (const QChar c : meant) {
        const char16_t u = c.unicode();
        if (u == u'\t')
            out += u' ';
        else if ((u >= 0x2E80 && u <= 0x2FDF) || (u >= 0xF900 && u <= 0xFAFF) // CJK radicals, compatibility ideographs
                 || (u >= 0xFB1D && u <= 0xFDFF) || (u >= 0xFE70 && u <= 0xFEFF)) // Hebrew, Arabic presentation forms
            out += QString(c).normalized(QString::NormalizationForm_KC);
        else
            out += c;
    }
    return out;
}

bool hasRightToLeft(const QString &text)
{
    return std::any_of(text.cbegin(), text.cend(), [](QChar c) {
        return c.direction() == QChar::DirR || c.direction() == QChar::DirAL;
    });
}

QByteArray utf16Hex(const QString &text)
{
    QByteArray out;
    for (const QChar c : text)
        out += QByteArray::number(c.unicode(), 16).rightJustified(4, '0').toUpper();
    return out;
}

// Rewrites the targets in a ToUnicode CMap's bfchar and bfrange sections.
QByteArray fixCMap(const QByteArray &cmap)
{
    static const QRegularExpression token(QStringLiteral("<([0-9A-Fa-f]*)>|\\[|\\]|beginbfchar|endbfchar|beginbfrange|endbfrange"));
    const QString text = QString::fromLatin1(cmap);
    QString out;
    qsizetype last = 0;
    enum { None, Char, Range } section = None;
    int position = 0; // of the hex string within its entry
    bool inArray = false;
    for (auto it = token.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        const QString t = m.captured(0);
        out += text.mid(last, m.capturedStart() - last);
        last = m.capturedEnd();
        QString replacement = t;
        if (t == u"beginbfchar"_s) {
            section = Char;
            position = 0;
        } else if (t == u"beginbfrange"_s) {
            section = Range;
            position = 0;
        } else if (t.startsWith(u"end"_s)) {
            section = None;
        } else if (t == u"["_s) {
            inArray = true;
        } else if (t == u"]"_s) {
            inArray = false;
            position = 0;
        } else if (section != None) {
            // bfchar: <code> <text>. bfrange: <first> <last> <text> or [<text> ...].
            const bool target = inArray || (section == Char && position == 1) || (section == Range && position == 2);
            if (target) {
                const QString hex = m.captured(1);
                QString meant;
                for (qsizetype i = 0; i + 4 <= hex.size(); i += 4)
                    meant += QChar(char16_t(hex.mid(i, 4).toUShort(nullptr, 16)));
                replacement = u'<' + QString::fromLatin1(utf16Hex(everydayCharacters(meant))) + u'>';
            }
            if (!inArray)
                position = (position + 1) % (section == Char ? 2 : 3);
        }
        out += replacement;
    }
    out += text.mid(last);
    return out.toLatin1();
}

// Such text boxes drawn by Qt's PDF writer, one page each, with the editor's own layout
// and fonts: Qt embeds just the characters used, as real text, and fonts are shared
// between the pages.
QByteArray drawText(const QList<const Overlay *> &boxes)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QPdfWriter writer(&buffer);
    writer.setResolution(72);
    writer.setPageMargins(QMarginsF(0, 0, 0, 0));
    auto pageFor = [](const Overlay *o) {
        const qreal pad = paddingOf(*o);
        return QPageSize(QSizeF(o->rect.width() + 2 * pad, o->rect.height() + 2 * pad), QPageSize::Point, QString(), QPageSize::ExactMatch);
    };
    writer.setPageSize(pageFor(boxes.first()));
    QPainter painter(&writer);
    for (qsizetype i = 0; i < boxes.size(); ++i) {
        if (i > 0) {
            writer.setPageSize(pageFor(boxes.at(i)));
            writer.newPage();
        }
        painter.save();
        painter.translate(paddingOf(*boxes.at(i)), paddingOf(*boxes.at(i)));
        OverlayText::draw(&painter, *boxes.at(i));
        painter.restore();
    }
    painter.end();
    return bytes;
}
} // namespace

QByteArray OverlayWriter::encodeWinAnsi(const QString &text, QString *unsupported)
{
    QByteArray out;
    out.reserve(text.size());
    for (const QChar c : text) {
        const char16_t u = c.unicode();
        if ((u >= 0x20 && u < 0x7F) || (u >= 0xA0 && u <= 0xFF)) {
            out.append(char(u));
        } else if (const auto it = winAnsiExtras().constFind(u); it != winAnsiExtras().constEnd()) {
            out.append(char(*it));
        } else {
            out.append('?');
            if (unsupported && !unsupported->contains(c))
                unsupported->append(c);
        }
    }
    return out;
}

QString OverlayWriter::decodeWinAnsi(const QByteArray &bytes)
{
    QString out;
    for (const char b : bytes) {
        const auto u = uchar(b);
        const char16_t c = winAnsiExtras().key(u, u >= 0x80 && u < 0xA0 ? u'?' : char16_t(u));
        out.append(QChar(c));
    }
    return out;
}

QByteArray OverlayWriter::encodeDingbats(const QString &text, QString *unsupported)
{
    QByteArray out;
    for (const QChar c : text) {
        if (const auto it = dingbatMarks().constFind(c.unicode()); it != dingbatMarks().constEnd()) {
            out.append(*it);
        } else {
            out.append('?');
            if (unsupported && !unsupported->contains(c))
                unsupported->append(c);
        }
    }
    return out;
}

QString OverlayWriter::decodeDingbats(const QByteArray &bytes)
{
    QString out;
    for (const char b : bytes)
        out.append(QChar(dingbatMarks().key(b, u'?')));
    return out;
}

OverlayWriter::Result OverlayWriter::write(const QByteArray &originalPdf, const QList<Overlay> &overlays)
{
    Result result;
    try {
        QPDF pdf;
        pdf.setSuppressWarnings(true);
        pdf.processMemoryFile("original", originalPdf.constData(), size_t(originalPdf.size()));
        std::vector<QPDFPageObjectHelper> pages = QPDFPageDocumentHelper(pdf).getAllPages();
        // A record left from an earlier save that couldn't be lifted off is stale now.
        pdf.getRoot().removeKey(KachetRecordKey);

        // Pages in order, overlays in the order given: the saved file and its record come
        // out the same every time, and boxes keep their stacking order when reopened.
        QMap<int, QList<const Overlay *>> byPage;
        for (const Overlay &o : overlays) {
            if (o.page < 0 || o.page >= int(pages.size())) {
                result.error = QStringLiteral("An overlay is on page %1, but the document has %2 pages.").arg(o.page + 1).arg(pages.size());
                return result;
            }
            byPage[o.page].append(&o);
        }

        // Text boxes Helvetica can't show, drawn once for the whole document. The drawing
        // stays open until the file is written: its objects are copied from it then.
        QList<const Overlay *> toDraw;
        for (const Overlay &o : overlays)
            if (needsDrawing(o))
                toDraw.append(&o);
        QByteArray drawnBytes;
        auto drawn = std::make_unique<QPDF>();
        std::vector<QPDFPageObjectHelper> drawnPages;
        if (!toDraw.isEmpty()) {
            drawnBytes = drawText(toDraw);
            drawn->setSuppressWarnings(true);
            drawn->processMemoryFile("drawn text", drawnBytes.constData(), size_t(drawnBytes.size()));
            for (QPDFObjectHandle &object : drawn->getAllObjects()) {
                QPDFObjectHandle map = object.isDictionary() ? object.getKey("/ToUnicode") : QPDFObjectHandle();
                if (map.isInitialized() && map.isStream()) {
                    const std::shared_ptr<Buffer> data = map.getStreamData(qpdf_dl_generalized);
                    const QByteArray fixed = fixCMap(QByteArray(reinterpret_cast<const char *>(data->getBuffer()), qsizetype(data->getSize())));
                    map.replaceStreamData(qpdfString(fixed), QPDFObjectHandle::newNull(), QPDFObjectHandle::newNull());
                }
            }
            drawnPages = QPDFPageDocumentHelper(*drawn).getAllPages();
            if (drawnPages.size() != size_t(toDraw.size())) {
                result.error = QStringLiteral("Could not draw the text.");
                return result;
            }
        }

        // Shared by every page: one object per font used, one per distinct image.
        QPDFObjectHandle fonts[2];
        QHash<QByteArray, QPDFObjectHandle> images;

        // The record that lets Kachet lift all this back off when the file is opened again:
        // per page, the streams and resource names added; one entry per overlay.
        QPDFObjectHandle recordPages = QPDFObjectHandle::newArray();
        QPDFObjectHandle recordImages = QPDFObjectHandle::newArray();
        QHash<QByteArray, int> imageIndex;
        QJsonArray recordOverlays;

        for (auto it = byPage.constBegin(); it != byPage.constEnd(); ++it) {
            QPDFPageObjectHelper &page = pages[size_t(it.key())];
            const PageGeometry geometry = geometryOf(page);
            QPDFObjectHandle res = resourcesOf(page);
            int suffix = 0;
            std::map<QByteArray, std::string> namesOnPage; // image key or "font" -> resource name

            QByteArray content = "/Kachet BMC\n";
            const int pageEntry = recordPages.getArrayNItems();
            for (const Overlay *o : it.value()) {
                QJsonObject entry{
                    {u"pageEntry"_s, pageEntry},
                    {u"rect"_s, QJsonArray{o->rect.x(), o->rect.y(), o->rect.width(), o->rect.height()}},
                };
                const QByteArray m = matrix(geometry.overlayMatrix(o->rect));
                if (o->kind == Overlay::Kind::Image) {
                    if (o->image.isNull())
                        continue;
                    const QByteArray key = imageKey(*o);
                    if (!images.contains(key))
                        images.insert(key, makeImage(pdf, o->image));
                    std::string &name = namesOnPage[key];
                    if (name.empty()) {
                        name = res.getUniqueResourceName("/KcIm", suffix);
                        subDictionary(res, "/XObject").replaceKey(name, images.value(key));
                    }
                    content += "q " + m + " cm " + num(o->rect.width()) + " 0 0 " + num(o->rect.height()) + " 0 0 cm " + QByteArray::fromStdString(name) + " Do Q\n";
                    if (!imageIndex.contains(key)) {
                        imageIndex.insert(key, recordImages.getArrayNItems());
                        recordImages.appendItem(images.value(key));
                    }
                    entry.insert(u"kind"_s, u"image"_s);
                    entry.insert(u"image"_s, imageIndex.value(key));
                    entry.insert(u"imageKey"_s, QString::fromLatin1(key.toHex()));
                } else {
                    if (o->text.isEmpty())
                        continue;
                    if (const qsizetype d = toDraw.indexOf(o); d >= 0) {
                        // Drawn: placed like an image, its top left where the box's is.
                        QPDFPageObjectHelper &drawing = drawnPages[size_t(d)];
                        const QPDFObjectHandle form = pdf.copyForeignObject(drawing.getFormXObjectForPage());
                        const std::string name = res.getUniqueResourceName("/KcTx", suffix);
                        subDictionary(res, "/XObject").replaceKey(name, form);
                        namesOnPage["text " + QByteArray::number(d)] = name;
                        const qreal pad = paddingOf(*o);
                        const qreal drawnHeight = drawing.getMediaBox().getArrayAsRectangle().ury;
                        const QByteArray place = "q " + m + " cm 1 0 0 1 " + num(-pad) + ' ' + num(o->rect.height() - drawnHeight + pad) + " cm "
                            + QByteArray::fromStdString(name) + " Do Q";
                        // What was typed, for copying and searching: letters that combine
                        // (Hindi and other Indic scripts) become glyphs readers can't turn
                        // back into text. Not for right-to-left text: readers already put
                        // its glyphs back in reading order, and Poppler would reverse it.
                        if (hasRightToLeft(o->text))
                            content += place + '\n';
                        else
                            content += "/Span <</ActualText <FEFF" + utf16Hex(o->text) + ">>> BDC " + place + " EMC\n";
                    } else {
                        const bool dingbats = o->font == Overlay::Font::ZapfDingbats;
                        QPDFObjectHandle &font = fonts[dingbats ? 1 : 0];
                        if (!font.isInitialized()) {
                            std::map<std::string, QPDFObjectHandle> dict = {
                                {"/Type", QPDFObjectHandle::newName("/Font")},
                                {"/Subtype", QPDFObjectHandle::newName("/Type1")},
                                {"/BaseFont", QPDFObjectHandle::newName(dingbats ? "/ZapfDingbats" : "/Helvetica")},
                            };
                            // ZapfDingbats has its own built-in encoding; giving it one would break it.
                            if (!dingbats)
                                dict["/Encoding"] = QPDFObjectHandle::newName("/WinAnsiEncoding");
                            font = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary(dict));
                        }
                        std::string &name = namesOnPage[dingbats ? "dingbats" : "font"];
                        if (name.empty()) {
                            name = res.getUniqueResourceName("/KcF", suffix);
                            subDictionary(res, "/Font").replaceKey(name, font);
                        }
                        const qreal size = o->fontSize;
                        content += "q " + m + " cm BT " + QByteArray::fromStdString(name) + ' ' + num(size) + " Tf " + num(size * o->lineHeight) + " TL ";
                        auto rg = [](const QColor &c) { return num(c.redF()) + ' ' + num(c.greenF()) + ' ' + num(c.blueF()) + " rg"; };
                        auto colorAt = [o](int index) {
                            for (const ColorSpan &span : o->spans)
                                if (index >= span.start && index < span.start + span.length)
                                    return span.color;
                            return o->color;
                        };
                        content += rg(o->color) + ' ';
                        content += "0 " + num(o->rect.height() - size * o->ascent) + " Td";
                        // Each line in runs of one colour; the colour only changes between runs.
                        QColor current = o->color;
                        int offset = 0;
                        const QStringList lines = o->text.split(QLatin1Char('\n'));
                        for (qsizetype i = 0; i < lines.size(); ++i) {
                            const QString &line = lines.at(i);
                            if (i > 0)
                                content += " T*";
                            if (line.isEmpty())
                                content += " <> Tj";
                            for (qsizetype pos = 0; pos < line.size();) {
                                const QColor color = colorAt(offset + int(pos));
                                qsizetype end = pos + 1;
                                while (end < line.size() && colorAt(offset + int(end)) == color)
                                    ++end;
                                if (color != current) {
                                    content += ' ' + rg(color);
                                    current = color;
                                }
                                const QString run = line.mid(pos, end - pos);
                                const QByteArray encoded = dingbats ? encodeDingbats(run, &result.unsupportedCharacters) : encodeWinAnsi(run, &result.unsupportedCharacters);
                                content += " <" + encoded.toHex() + "> Tj";
                                pos = end;
                            }
                            offset += int(line.size()) + 1;
                        }
                        content += " ET Q\n";
                    }
                    entry.insert(u"kind"_s, u"text"_s);
                    entry.insert(u"text"_s, o->text);
                    entry.insert(u"font"_s, o->font == Overlay::Font::ZapfDingbats ? u"ZapfDingbats"_s : u"Helvetica"_s);
                    entry.insert(u"fontSize"_s, o->fontSize);
                    entry.insert(u"ascent"_s, o->ascent);
                    entry.insert(u"lineHeight"_s, o->lineHeight);
                    entry.insert(u"color"_s, o->color.name());
                    if (!o->spans.isEmpty()) {
                        QJsonArray spans;
                        for (const ColorSpan &span : o->spans)
                            spans.append(QJsonArray{span.start, span.length, span.color.name()});
                        entry.insert(u"spans"_s, spans);
                    }
                }
                recordOverlays.append(entry);
            }
            content += "EMC\n";

            // Wrap the existing page in q ... Q so whatever state it leaves behind
            // can't move or recolor what we add after it.
            const QPDFObjectHandle before = pdf.newStream("q\n");
            const QPDFObjectHandle after = pdf.newStream("Q\n");
            const QPDFObjectHandle added = pdf.newStream(qpdfString(content));
            page.addPageContents(before, true);
            page.addPageContents(after, false);
            page.addPageContents(added, false);

            QPDFObjectHandle xobjectNames = QPDFObjectHandle::newArray();
            QPDFObjectHandle fontNames = QPDFObjectHandle::newArray();
            for (const auto &[key, name] : namesOnPage)
                ((key == "font" || key == "dingbats") ? fontNames : xobjectNames).appendItem(QPDFObjectHandle::newName(name));
            recordPages.appendItem(QPDFObjectHandle::newDictionary({
                {"/Page", page.getObjectHandle()},
                {"/Contents", QPDFObjectHandle::newArray({before, after, added})},
                {"/XObject", xobjectNames},
                {"/Font", fontNames},
            }));
        }

        if (!recordOverlays.isEmpty()) {
            const QByteArray json = QJsonDocument(QJsonObject{{u"overlays"_s, recordOverlays}}).toJson(QJsonDocument::Compact);
            pdf.getRoot().replaceKey(KachetRecordKey,
                                     pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
                                         {"/Version", QPDFObjectHandle::newInteger(1)},
                                         // How long the file was before Kachet added to it: reopening
                                         // goes back to exactly those bytes.
                                         {"/Base", QPDFObjectHandle::newInteger(originalPdf.size())},
                                         {"/Pages", recordPages},
                                         {"/Images", recordImages},
                                         {"/Data", pdf.newStream(qpdfString(json))},
                                     })));
        }

        if (const std::optional<QByteArray> added = IncrementalSave::append(originalPdf, pdf)) {
            result.pdf = *added;
            result.incremental = true;
        } else {
            result.pdf = qpdfBytes(pdf);
        }
        result.ok = true;
    } catch (const std::exception &e) {
        result.error = QString::fromUtf8(e.what());
    }
    return result;
}
