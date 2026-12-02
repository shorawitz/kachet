// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "overlaywriter.h"

#include "incrementalsave.h"
#include "pagegeometry.h"
#include "qpdfbytes.h"

#include <QCryptographicHash>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>

#include <exception>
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
                    entry.insert(u"kind"_s, u"text"_s);
                    entry.insert(u"text"_s, o->text);
                    entry.insert(u"font"_s, dingbats ? u"ZapfDingbats"_s : u"Helvetica"_s);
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
