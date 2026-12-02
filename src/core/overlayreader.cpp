// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "overlayreader.h"

#include "incrementalsave.h"
#include "overlaywriter.h"
#include "qpdfbytes.h"

#include <KLocalizedString>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <qpdf/Buffer.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>

#include <exception>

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
    if (!stream.isStream())
        return {};
    QPDFObjectHandle dict = stream.getDict();
    const int w = dict.getKey("/Width").isInteger() ? dict.getKey("/Width").getIntValueAsInt() : 0;
    const int h = dict.getKey("/Height").isInteger() ? dict.getKey("/Height").getIntValueAsInt() : 0;
    const bool gray = dict.getKey("/ColorSpace").isNameAndEquals("/DeviceGray");
    if (w <= 0 || h <= 0)
        return {};
    const QByteArray color = streamData(stream);
    QByteArray alpha;
    if (dict.getKey("/SMask").isStream())
        alpha = streamData(dict.getKey("/SMask"));
    const qsizetype channels = gray ? 1 : 3;
    if (color.size() < qsizetype(w) * h * channels || (!alpha.isEmpty() && alpha.size() < qsizetype(w) * h))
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

// What to take off one page: the content streams to keep, and the resource names
// Kachet added.
struct Lift {
    QPDFPageObjectHelper *page = nullptr;
    std::vector<QPDFObjectHandle> keep;
    std::vector<std::string> xobjects;
    std::vector<std::string> fonts;
};

void applyLift(const Lift &lift)
{
    QPDFObjectHandle page = lift.page->getObjectHandle();
    if (lift.keep.empty())
        page.removeKey("/Contents"); // the page had no content of its own
    else
        page.replaceKey("/Contents", lift.keep.size() == 1 ? lift.keep.front() : QPDFObjectHandle::newArray(lift.keep));
    QPDFObjectHandle res = lift.page->getAttribute("/Resources", false);
    if (!res.isDictionary())
        return;
    for (const auto &[kind, names] : {std::pair{"/XObject", &lift.xobjects}, std::pair{"/Font", &lift.fonts}}) {
        QPDFObjectHandle dict = res.getKey(kind);
        if (dict.isDictionary())
            for (const std::string &name : *names)
                dict.removeKey(name);
    }
}

// Pages Kachet wrote on carry its streams in a fixed place: a "q" first, then "Q" and
// Kachet's marked stream last. Returns the streams in between, or false if the page
// doesn't have that shape any more.
bool splitContents(QPDFObjectHandle contents, std::vector<QPDFObjectHandle> *keep, QPDFObjectHandle *ours)
{
    if (!contents.isArray() || contents.getArrayNItems() < 3)
        return false;
    const int n = contents.getArrayNItems();
    for (int i = 1; i < n - 2; ++i)
        keep->push_back(contents.getArrayItem(i));
    if (ours)
        *ours = contents.getArrayItem(n - 1);
    return true;
}

// The pieces of Kachet's own drawing operators, as OverlayWriter writes them.
const QString Num = u"(-?[0-9.]+)"_s;
const QRegularExpression &imageLine()
{
    static const QRegularExpression re(u"^q %1 %1 %1 %1 %1 %1 cm %1 0 0 %1 0 0 cm /(\\S+) Do Q$"_s.arg(Num));
    return re;
}
const QRegularExpression &textLine()
{
    static const QRegularExpression re(u"^q %1 %1 %1 %1 %1 %1 cm BT /(\\S+) %1 Tf %1 TL %1 %1 %1 rg 0 %1 Td (.*) ET Q$"_s.arg(Num));
    return re;
}
const QRegularExpression &textToken()
{
    static const QRegularExpression re(u"<([0-9a-fA-F]*)> Tj|T\\*|%1 %1 %1 rg"_s.arg(u"(-?[0-9.]+)"_s));
    return re;
}

// Copies saved before Kachet kept a record: rebuild the overlays from Kachet's own
// marked stream on each page. Changes nothing unless every page reads cleanly.
OverlayReader::Result readUnrecorded(QPDF &pdf)
{
    OverlayReader::Result result;
    std::vector<QPDFPageObjectHelper> pages = QPDFPageDocumentHelper(pdf).getAllPages();
    std::vector<Lift> lifts;
    auto fail = [&](int page) {
        result = OverlayReader::Result();
        result.problem = i18n("Page %1 was changed by another program after Kachet saved it.", page + 1);
        return result;
    };

    for (size_t p = 0; p < pages.size(); ++p) {
        QPDFPageObjectHelper &page = pages[p];
        const QPDFObjectHandle contents = page.getObjectHandle().getKey("/Contents");
        if (!contents.isArray() || contents.getArrayNItems() < 3)
            continue;
        const int n = contents.getArrayNItems();
        const QPDFObjectHandle last = contents.getArrayItem(n - 1);
        if (!last.isStream())
            continue;
        const QByteArray marked = streamData(last);
        if (!marked.startsWith("/Kachet BMC\n")) {
            // Kachet's stream anywhere but last means another program added after it.
            for (int i = 0; i < n - 1; ++i)
                if (contents.getArrayItem(i).isStream() && streamData(contents.getArrayItem(i)).startsWith("/Kachet BMC\n"))
                    return fail(int(p));
            continue; // Kachet never wrote on this page
        }

        if (!contents.getArrayItem(0).isStream() || streamData(contents.getArrayItem(0)) != "q\n" || !contents.getArrayItem(n - 2).isStream()
            || streamData(contents.getArrayItem(n - 2)) != "Q\n" || !marked.endsWith("EMC\n"))
            return fail(int(p));

        Lift lift;
        lift.page = &page;
        splitContents(contents, &lift.keep, nullptr);
        const PageGeometry geometry = geometryOf(page);
        const QPDFObjectHandle res = page.getAttribute("/Resources", false);
        auto resource = [&](const char *kind, const std::string &name) {
            const QPDFObjectHandle dict = res.isDictionary() ? res.getKey(kind) : QPDFObjectHandle();
            return dict.isDictionary() ? dict.getKey(name) : QPDFObjectHandle();
        };

        const QList<QByteArray> lines = marked.split('\n');
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const QString line = QString::fromLatin1(lines.at(i));
            if (line.isEmpty() || line == u"EMC"_s)
                continue;
            Overlay o;
            o.page = int(p);
            if (const QRegularExpressionMatch m = imageLine().match(line); m.hasMatch()) {
                const QPointF bottomLeft = geometry.fromUser({m.captured(5).toDouble(), m.captured(6).toDouble()});
                const qreal w = m.captured(7).toDouble();
                const qreal h = m.captured(8).toDouble();
                const std::string name = "/" + m.captured(9).toStdString();
                o.kind = Overlay::Kind::Image;
                o.rect = QRectF(bottomLeft.x(), bottomLeft.y() - h, w, h);
                o.image = decodeImage(resource("/XObject", name));
                if (o.image.isNull())
                    return fail(int(p));
                lift.xobjects.push_back(name);
            } else if (const QRegularExpressionMatch m = textLine().match(line); m.hasMatch()) {
                const QPointF bottomLeft = geometry.fromUser({m.captured(5).toDouble(), m.captured(6).toDouble()});
                const std::string name = "/" + m.captured(7).toStdString();
                const QPDFObjectHandle font = resource("/Font", name);
                if (!font.isDictionary())
                    return fail(int(p));
                o.font = font.getKey("/BaseFont").isNameAndEquals("/ZapfDingbats") ? Overlay::Font::ZapfDingbats : Overlay::Font::Helvetica;
                o.fontSize = m.captured(8).toDouble();
                const qreal leading = m.captured(9).toDouble();
                o.color = QColor::fromRgbF(float(m.captured(10).toDouble()), float(m.captured(11).toDouble()), float(m.captured(12).toDouble()));
                const qreal firstBaseline = m.captured(13).toDouble(); // above the box's bottom
                // The rest is lines separated by T*, each one or more "<hex> Tj" runs, with a
                // colour change ("r g b rg") before any run in a different colour.
                QStringList text{QString()};
                QColor current = o.color;
                int offset = 0;
                for (auto it = textToken().globalMatch(m.captured(14)); it.hasNext();) {
                    const QRegularExpressionMatch t = it.next();
                    if (t.captured(0) == u"T*"_s) {
                        offset += int(text.last().size()) + 1;
                        text.append(QString());
                    } else if (!t.captured(2).isEmpty()) {
                        current = QColor::fromRgbF(float(t.captured(2).toDouble()), float(t.captured(3).toDouble()), float(t.captured(4).toDouble()));
                    } else {
                        const QByteArray bytes = QByteArray::fromHex(t.captured(1).toLatin1());
                        const QString run = o.font == Overlay::Font::ZapfDingbats ? OverlayWriter::decodeDingbats(bytes) : OverlayWriter::decodeWinAnsi(bytes);
                        if (current != o.color && !run.isEmpty())
                            o.spans.append({offset + int(text.last().size()), int(run.size()), current});
                        text.last() += run;
                    }
                }
                if (text.isEmpty() || o.fontSize <= 0)
                    return fail(int(p));
                // The editor's box is one line spacing tall per line, so the box height,
                // and from it where the first baseline sits, follow exactly.
                const qreal h = leading * text.size();
                o.text = text.join(u'\n');
                o.lineHeight = leading / o.fontSize;
                o.ascent = (h - firstBaseline) / o.fontSize;
                o.rect = QRectF(bottomLeft.x(), bottomLeft.y() - h, 0, h);
                if (std::find(lift.fonts.begin(), lift.fonts.end(), name) == lift.fonts.end())
                    lift.fonts.push_back(name);
            } else {
                return fail(int(p));
            }
            result.overlays.append(o);
        }
        lifts.push_back(std::move(lift));
    }
    if (lifts.empty())
        return OverlayReader::Result(); // an ordinary PDF

    for (const Lift &lift : lifts)
        applyLift(lift);
    result.cleanPdf = qpdfBytes(pdf);
    result.found = true;
    return result;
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
            return readUnrecorded(pdf);

        auto fail = [&](const QString &why) {
            result.problem = why;
            return result;
        };
        if (record.getKey("/Version").isInteger() && record.getKey("/Version").getIntValue() > 1)
            return fail(i18n("It was saved by a newer version of Kachet."));

        const QPDFObjectHandle pagesRecord = record.getKey("/Pages");
        const QPDFObjectHandle imagesRecord = record.getKey("/Images");
        const QPDFObjectHandle data = record.getKey("/Data");
        if (!pagesRecord.isArray() || !imagesRecord.isArray() || !data.isStream())
            return fail(i18n("Its Kachet record is damaged."));
        const QJsonArray overlays = QJsonDocument::fromJson(streamData(data)).object().value(u"overlays"_s).toArray();

        std::vector<QPDFPageObjectHelper> pages = QPDFPageDocumentHelper(pdf).getAllPages();
        QList<int> pageIndexOfEntry;

        // Check every page first and change nothing until all of them match, so a file
        // another program has edited is left exactly as it is.
        std::vector<Lift> lifts;
        for (int e = 0; e < pagesRecord.getArrayNItems(); ++e) {
            QPDFObjectHandle entry = pagesRecord.getArrayItem(e);
            const QPDFObjectHandle pageRef = entry.getKey("/Page");
            int index = -1;
            for (size_t i = 0; i < pages.size(); ++i)
                if (sameObject(pages[i].getObjectHandle(), pageRef))
                    index = int(i);
            if (index < 0)
                return fail(i18n("A page Kachet wrote on is gone."));

            const QPDFObjectHandle ours = entry.getKey("/Contents");
            const QPDFObjectHandle contents = pages[size_t(index)].getObjectHandle().getKey("/Contents");
            const QString changed = i18n("Page %1 was changed by another program after Kachet saved it.", index + 1);
            if (!ours.isArray() || ours.getArrayNItems() != 3 || !contents.isArray() || contents.getArrayNItems() < 3)
                return fail(changed);
            // Ours must still be first (the "q"), and second-to-last and last.
            const int n = contents.getArrayNItems();
            if (!sameObject(contents.getArrayItem(0), ours.getArrayItem(0)) || !sameObject(contents.getArrayItem(n - 2), ours.getArrayItem(1))
                || !sameObject(contents.getArrayItem(n - 1), ours.getArrayItem(2)))
                return fail(changed);

            Lift lift;
            lift.page = &pages[size_t(index)];
            splitContents(contents, &lift.keep, nullptr);
            for (const auto &[kind, names] : {std::pair{"/XObject", &lift.xobjects}, std::pair{"/Font", &lift.fonts}}) {
                const QPDFObjectHandle list = entry.getKey(kind);
                for (int i = 0; list.isArray() && i < list.getArrayNItems(); ++i)
                    if (list.getArrayItem(i).isName())
                        names->push_back(list.getArrayItem(i).getName());
            }
            lifts.push_back(std::move(lift));
            pageIndexOfEntry.append(index);
        }

        for (const QJsonValue &v : overlays) {
            const QJsonObject o = v.toObject();
            const int entry = o.value(u"pageEntry"_s).toInt(-1);
            const QJsonArray r = o.value(u"rect"_s).toArray();
            if (entry < 0 || entry >= pageIndexOfEntry.size() || r.size() != 4)
                return fail(i18n("Its Kachet record is damaged."));
            Overlay overlay;
            overlay.page = pageIndexOfEntry.at(entry);
            overlay.rect = QRectF(r.at(0).toDouble(), r.at(1).toDouble(), r.at(2).toDouble(), r.at(3).toDouble());
            if (o.value(u"kind"_s).toString() == u"image"_s) {
                const int image = o.value(u"image"_s).toInt(-1);
                if (image < 0 || image >= imagesRecord.getArrayNItems())
                    return fail(i18n("Its Kachet record is damaged."));
                overlay.kind = Overlay::Kind::Image;
                overlay.image = decodeImage(imagesRecord.getArrayItem(image));
                overlay.imageKey = QByteArray::fromHex(o.value(u"imageKey"_s).toString().toLatin1());
                if (overlay.image.isNull())
                    return fail(i18n("Its Kachet record is damaged."));
            } else {
                overlay.kind = Overlay::Kind::Text;
                overlay.text = o.value(u"text"_s).toString();
                overlay.font = o.value(u"font"_s).toString() == u"ZapfDingbats"_s ? Overlay::Font::ZapfDingbats : Overlay::Font::Helvetica;
                overlay.fontSize = o.value(u"fontSize"_s).toDouble(11);
                overlay.ascent = o.value(u"ascent"_s).toDouble(overlay.ascent);
                overlay.lineHeight = o.value(u"lineHeight"_s).toDouble(overlay.lineHeight);
                overlay.color = QColor(o.value(u"color"_s).toString(u"#000000"_s));
                for (const QJsonValue &span : o.value(u"spans"_s).toArray()) {
                    const QJsonArray a = span.toArray();
                    if (a.size() == 3 && a.at(1).toInt() > 0)
                        overlay.spans.append({a.at(0).toInt(), a.at(1).toInt(), QColor(a.at(2).toString())});
                }
            }
            result.overlays.append(overlay);
        }

        // All checks passed. Kachet added to the end of the file: the form as it was is
        // the bytes before that, exactly. Otherwise (a copy saved by an older Kachet, or
        // one rewritten since), take Kachet's streams and resource names back out.
        const QPDFObjectHandle base = record.getKey("/Base");
        const std::optional<QByteArray> before = base.isInteger() ? IncrementalSave::beforeLastUpdate(bytes, base.getIntValue()) : std::nullopt;
        if (before) {
            result.cleanPdf = *before;
        } else {
            for (const Lift &lift : lifts)
                applyLift(lift);
            root.removeKey(KachetRecordKey);
            result.cleanPdf = qpdfBytes(pdf);
        }
        result.found = true;
    } catch (const std::exception &e) {
        result = Result();
        result.problem = QString::fromUtf8(e.what());
    }
    return result;
}
