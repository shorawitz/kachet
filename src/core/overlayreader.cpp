// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "overlayreader.h"
#include "qpdfbytes.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <qpdf/Buffer.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>

#include <exception>
#include <set>

using namespace Qt::StringLiterals;

namespace
{
QByteArray streamData(QPDFObjectHandle stream)
{
    const std::shared_ptr<Buffer> data = stream.getStreamData(qpdf_dl_generalized);
    return QByteArray(reinterpret_cast<const char *>(data->getBuffer()), qsizetype(data->getSize()));
}

// The images OverlayWriter makes: 8-bit gray or RGB, with an optional gray soft mask.
QImage decodeImage(QPDFObjectHandle stream)
{
    QPDFObjectHandle dict = stream.getDict();
    const int w = dict.getKey("/Width").getIntValueAsInt();
    const int h = dict.getKey("/Height").getIntValueAsInt();
    const bool gray = dict.getKey("/ColorSpace").isNameAndEquals("/DeviceGray");
    const QByteArray color = streamData(stream);
    QByteArray alpha;
    if (dict.getKey("/SMask").isStream())
        alpha = streamData(dict.getKey("/SMask"));
    const qsizetype channels = gray ? 1 : 3;
    if (w <= 0 || h <= 0 || color.size() < qsizetype(w) * h * channels || (!alpha.isEmpty() && alpha.size() < qsizetype(w) * h))
        return {};

    QImage img(w, h, QImage::Format_ARGB32);
    const auto *c = reinterpret_cast<const uchar *>(color.constData());
    const auto *a = reinterpret_cast<const uchar *>(alpha.constData());
    for (int y = 0; y < h; ++y) {
        auto *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const qsizetype i = qsizetype(y) * w + x;
            const int r = c[i * channels];
            const int g = gray ? r : c[i * channels + 1];
            const int b = gray ? r : c[i * channels + 2];
            line[x] = qRgba(r, g, b, alpha.isEmpty() ? 255 : a[i]);
        }
    }
    return img;
}

bool sameObject(QPDFObjectHandle a, QPDFObjectHandle b)
{
    return a.isIndirect() && b.isIndirect() && a.getObjGen() == b.getObjGen();
}
} // namespace

OverlayReader::Result OverlayReader::read(const QByteArray &bytes)
{
    Result result;
    try {
        QPDF pdf;
        pdf.setSuppressWarnings(true);
        pdf.processMemoryFile("saved", bytes.constData(), size_t(bytes.size()));
        QPDFObjectHandle root = pdf.getRoot();
        QPDFObjectHandle record = root.getKey(KachetRecordKey);
        if (!record.isDictionary())
            return result; // an ordinary PDF

        auto fail = [&](const QString &why) {
            result.problem = why;
            return result;
        };
        if (record.getKey("/Version").isInteger() && record.getKey("/Version").getIntValue() > 1)
            return fail(u"It was saved by a newer version of Kachet."_s);

        const QPDFObjectHandle pagesRecord = record.getKey("/Pages");
        const QPDFObjectHandle imagesRecord = record.getKey("/Images");
        const QPDFObjectHandle data = record.getKey("/Data");
        if (!pagesRecord.isArray() || !imagesRecord.isArray() || !data.isStream())
            return fail(u"Its Kachet record is damaged."_s);
        const QJsonArray overlays = QJsonDocument::fromJson(streamData(data)).object().value(u"overlays"_s).toArray();

        std::vector<QPDFPageObjectHelper> pages = QPDFPageDocumentHelper(pdf).getAllPages();
        QList<int> pageIndexOfEntry;

        // Check every page first and change nothing until all of them match, so a file
        // another program has edited is left exactly as it is.
        struct Lift {
            QPDFPageObjectHelper *page;
            std::vector<QPDFObjectHandle> keep;
            QPDFObjectHandle entry;
        };
        std::vector<Lift> lifts;
        for (int e = 0; e < pagesRecord.getArrayNItems(); ++e) {
            QPDFObjectHandle entry = pagesRecord.getArrayItem(e);
            const QPDFObjectHandle pageRef = entry.getKey("/Page");
            int index = -1;
            for (size_t i = 0; i < pages.size(); ++i)
                if (sameObject(pages[i].getObjectHandle(), pageRef))
                    index = int(i);
            if (index < 0)
                return fail(u"A page Kachet wrote on is gone."_s);

            const QPDFObjectHandle ours = entry.getKey("/Contents");
            const QPDFObjectHandle contents = pages[size_t(index)].getObjectHandle().getKey("/Contents");
            if (!ours.isArray() || ours.getArrayNItems() != 3 || !contents.isArray())
                return fail(u"Page %1 was changed by another program after Kachet saved it."_s.arg(index + 1));
            // Ours must still be first (the "q"), and second-to-last and last.
            const int n = contents.getArrayNItems();
            if (n < 3 || !sameObject(contents.getArrayItem(0), ours.getArrayItem(0)) || !sameObject(contents.getArrayItem(n - 2), ours.getArrayItem(1))
                || !sameObject(contents.getArrayItem(n - 1), ours.getArrayItem(2)))
                return fail(u"Page %1 was changed by another program after Kachet saved it."_s.arg(index + 1));

            std::vector<QPDFObjectHandle> keep;
            for (int i = 1; i < n - 2; ++i)
                keep.push_back(contents.getArrayItem(i));
            lifts.push_back({&pages[size_t(index)], keep, entry});
            pageIndexOfEntry.append(index);
        }

        for (const QJsonValue &v : overlays) {
            const QJsonObject o = v.toObject();
            const int entry = o.value(u"pageEntry"_s).toInt(-1);
            const QJsonArray r = o.value(u"rect"_s).toArray();
            if (entry < 0 || entry >= pageIndexOfEntry.size() || r.size() != 4)
                return fail(u"Its Kachet record is damaged."_s);
            Overlay overlay;
            overlay.page = pageIndexOfEntry.at(entry);
            overlay.rect = QRectF(r.at(0).toDouble(), r.at(1).toDouble(), r.at(2).toDouble(), r.at(3).toDouble());
            if (o.value(u"kind"_s).toString() == u"image"_s) {
                const int image = o.value(u"image"_s).toInt(-1);
                if (image < 0 || image >= imagesRecord.getArrayNItems())
                    return fail(u"Its Kachet record is damaged."_s);
                overlay.kind = Overlay::Kind::Image;
                overlay.image = decodeImage(imagesRecord.getArrayItem(image));
                overlay.imageKey = QByteArray::fromHex(o.value(u"imageKey"_s).toString().toLatin1());
                if (overlay.image.isNull())
                    return fail(u"Its Kachet record is damaged."_s);
            } else {
                overlay.kind = Overlay::Kind::Text;
                overlay.text = o.value(u"text"_s).toString();
                overlay.font = o.value(u"font"_s).toString() == u"ZapfDingbats"_s ? Overlay::Font::ZapfDingbats : Overlay::Font::Helvetica;
                overlay.fontSize = o.value(u"fontSize"_s).toDouble(11);
                overlay.ascent = o.value(u"ascent"_s).toDouble(overlay.ascent);
                overlay.lineHeight = o.value(u"lineHeight"_s).toDouble(overlay.lineHeight);
                overlay.color = QColor(o.value(u"color"_s).toString(u"#000000"_s));
            }
            result.overlays.append(overlay);
        }

        // All checks passed: take Kachet's streams and resource names back out.
        for (Lift &lift : lifts) {
            QPDFObjectHandle page = lift.page->getObjectHandle();
            if (lift.keep.empty())
                page.removeKey("/Contents"); // the page had no content of its own
            else
                page.replaceKey("/Contents", lift.keep.size() == 1 ? lift.keep.front() : QPDFObjectHandle::newArray(lift.keep));
            QPDFObjectHandle res = lift.page->getAttribute("/Resources", false);
            for (const char *kind : {"/XObject", "/Font"}) {
                const QPDFObjectHandle names = lift.entry.getKey(kind);
                QPDFObjectHandle dict = res.isDictionary() ? res.getKey(kind) : QPDFObjectHandle();
                if (!names.isArray() || !dict.isDictionary())
                    continue;
                for (int i = 0; i < names.getArrayNItems(); ++i)
                    if (names.getArrayItem(i).isName())
                        dict.removeKey(names.getArrayItem(i).getName());
            }
        }
        root.removeKey(KachetRecordKey);
        result.cleanPdf = qpdfBytes(pdf);
        result.found = true;
    } catch (const std::exception &e) {
        result = Result();
        result.problem = QString::fromUtf8(e.what());
    }
    return result;
}
