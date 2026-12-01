// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "overlayreader.h"
#include "overlaywriter.h"

#include <QBuffer>
#include <QPainter>
#include <QPdfWriter>
#include <QTest>

#include <poppler-qt6.h>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFWriter.hh>

using namespace Qt::StringLiterals;

namespace
{
QByteArray makeForm(int pages = 2, int rotate = 0)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    {
        QPdfWriter writer(&buffer);
        writer.setPageSize(QPageSize(QPageSize::Letter));
        writer.setResolution(72);
        writer.setPageMargins(QMarginsF(0, 0, 0, 0));
        QPainter p(&writer);
        for (int i = 0; i < pages; ++i) {
            if (i)
                writer.newPage();
            p.drawText(QPointF(72, 72), u"Name: ____________   Page %1"_s.arg(i + 1));
            p.drawRect(QRectF(72, 100, 10, 10));
        }
    }
    QPDF pdf;
    pdf.processMemoryFile("form", bytes.constData(), size_t(bytes.size()));
    for (auto &page : QPDFPageDocumentHelper(pdf).getAllPages())
        if (rotate)
            page.getObjectHandle().replaceKey("/Rotate", QPDFObjectHandle::newInteger(rotate));
    // Write it the way Kachet does, so "clean" output can be compared byte for byte.
    QPDFWriter w(pdf);
    w.setOutputMemory();
    w.setObjectStreamMode(qpdf_o_generate);
    w.write();
    auto buf = w.getBufferSharedPointer();
    return QByteArray(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));
}

QImage signature()
{
    QImage img(300, 100, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setPen(QPen(QColor(20, 40, 120), 6));
    p.drawLine(10, 80, 290, 20);
    return img;
}

QList<Overlay> sample()
{
    Overlay name;
    name.page = 0;
    name.text = u"Jane Q. Example\nSecond line"_s;
    name.rect = QRectF(150, 60, 200, 28);
    name.fontSize = 10.5;
    name.color = QColor(0x1d, 0x4e, 0x89);
    name.spans = {{5, 2, QColor(Qt::red)}, {16, 6, QColor(Qt::darkGreen)}};
    Overlay tick;
    tick.page = 0;
    tick.text = u"✔"_s;
    tick.font = Overlay::Font::ZapfDingbats;
    tick.rect = QRectF(72, 98, 10, 12);
    Overlay sig;
    sig.kind = Overlay::Kind::Image;
    sig.image = signature();
    sig.imageKey = "signature-file-hash";
    sig.rect = QRectF(300, 600, 144, 48);
    Overlay sig2 = sig;
    sig2.page = 1;
    return {name, tick, sig, sig2};
}

QImage render(const QByteArray &pdf, int page)
{
    std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(pdf);
    return doc ? doc->page(page)->renderToImage(72, 72) : QImage();
}

int countImages(const QByteArray &bytes)
{
    QPDF pdf;
    pdf.processMemoryFile("out", bytes.constData(), size_t(bytes.size()));
    int n = 0;
    for (auto &obj : pdf.getAllObjects())
        if (obj.isStream() && obj.getDict().getKey("/Subtype").isNameAndEquals("/Image"))
            ++n;
    return n;
}
} // namespace

class OverlayReaderTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void plainPdfHasNothingToLift()
    {
        const OverlayReader::Result r = OverlayReader::read(makeForm());
        QVERIFY(!r.found);
        QVERIFY(r.problem.isEmpty());
    }

    void roundTrip_data()
    {
        QTest::addColumn<int>("rotate");
        QTest::newRow("upright") << 0;
        QTest::newRow("rotated 90") << 90;
    }

    void roundTrip()
    {
        QFETCH(int, rotate);
        const QByteArray form = makeForm(2, rotate);
        const OverlayWriter::Result saved = OverlayWriter::write(form, sample());
        QVERIFY2(saved.ok, qPrintable(saved.error));

        const OverlayReader::Result r = OverlayReader::read(saved.pdf);
        QVERIFY2(r.found, qPrintable(r.problem));
        QCOMPARE(r.overlays.size(), 4);

        const Overlay &name = r.overlays.at(0);
        QCOMPARE(name.kind, Overlay::Kind::Text);
        QCOMPARE(name.page, 0);
        QCOMPARE(name.text, u"Jane Q. Example\nSecond line"_s);
        QCOMPARE(name.rect, QRectF(150, 60, 200, 28));
        QCOMPARE(name.fontSize, 10.5);
        QCOMPARE(name.color, QColor(0x1d, 0x4e, 0x89));
        QCOMPARE(name.spans, QList<ColorSpan>({{5, 2, QColor(Qt::red)}, {16, 6, QColor(Qt::darkGreen)}}));
        QCOMPARE(r.overlays.at(1).font, Overlay::Font::ZapfDingbats);
        QCOMPARE(r.overlays.at(1).text, u"✔"_s);

        const Overlay &sig = r.overlays.at(2);
        QCOMPARE(sig.kind, Overlay::Kind::Image);
        QCOMPARE(sig.imageKey, QByteArray("signature-file-hash"));
        QCOMPARE(sig.image.convertToFormat(QImage::Format_ARGB32), signature().convertToFormat(QImage::Format_ARGB32));
        QCOMPARE(r.overlays.at(3).page, 1);

        // The pages come back exactly as the blank form drew them.
        QCOMPARE(countImages(r.cleanPdf), 0);
        QVERIFY(!r.cleanPdf.contains("KachetOverlays"));
        for (int page = 0; page < 2; ++page)
            QVERIFY2(render(r.cleanPdf, page) == render(form, page), "the lifted page should look like the blank form");
    }

    void sameInputSameFile()
    {
        // Byte-identical output for the same input, in this run and (via the fixed page
        // order) in every run: overlays come back in the order they were given.
        const QByteArray form = makeForm();
        QList<Overlay> overlays = sample();
        std::swap(overlays[0], overlays[3]); // page 2 first in the list
        const QByteArray a = OverlayWriter::write(form, overlays).pdf;
        QCOMPARE(OverlayWriter::write(form, overlays).pdf, a);
        const OverlayReader::Result r = OverlayReader::read(a);
        QVERIFY2(r.found, qPrintable(r.problem));
        QList<int> pages;
        for (const Overlay &o : r.overlays)
            pages << o.page;
        QCOMPARE(pages, QList<int>({0, 0, 0, 1})); // grouped by page, in page order
    }

    void olderCopyWithoutRecord_data()
    {
        QTest::addColumn<int>("rotate");
        QTest::newRow("upright") << 0;
        QTest::newRow("rotated 90") << 90;
        QTest::newRow("rotated 270") << 270;
    }

    void olderCopyWithoutRecord()
    {
        // Kachet 0.1 wrote the same page streams but no record: drop the record from a
        // fresh save to get exactly that file.
        QFETCH(int, rotate);
        const QByteArray form = makeForm(2, rotate);
        const QList<Overlay> overlays = sample();
        const QByteArray withRecord = OverlayWriter::write(form, overlays).pdf;
        QPDF pdf;
        pdf.processMemoryFile("saved", withRecord.constData(), size_t(withRecord.size()));
        pdf.getRoot().removeKey("/KachetOverlays");
        QPDFWriter w(pdf);
        w.setOutputMemory();
        w.write();
        auto buf = w.getBufferSharedPointer();
        const QByteArray older(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));

        const OverlayReader::Result r = OverlayReader::read(older);
        QVERIFY2(r.found, qPrintable(r.problem));
        QCOMPARE(r.overlays.size(), overlays.size());
        for (qsizetype i = 0; i < overlays.size(); ++i) {
            const Overlay &want = overlays.at(i);
            const Overlay &got = r.overlays.at(i);
            QCOMPARE(got.kind, want.kind);
            QCOMPARE(got.page, want.page);
            auto near = [](qreal a, qreal b) { return qAbs(a - b) < 0.01; };
            QVERIFY2(near(got.rect.left(), want.rect.left()) && near(got.rect.top() + got.fontSize * got.ascent, want.rect.top() + want.fontSize * want.ascent),
                     qPrintable(u"item %1 moved"_s.arg(i)));
            if (want.kind == Overlay::Kind::Image) {
                QVERIFY(near(got.rect.width(), want.rect.width()) && near(got.rect.height(), want.rect.height()));
                QCOMPARE(got.image.convertToFormat(QImage::Format_ARGB32), want.image.convertToFormat(QImage::Format_ARGB32));
            } else {
                QCOMPARE(got.text, want.text);
                QCOMPARE(got.font, want.font);
                QCOMPARE(got.fontSize, want.fontSize);
                QVERIFY(near(got.lineHeight, want.lineHeight));
                QCOMPARE(got.color.name(), want.color.name());
                QCOMPARE(got.spans.size(), want.spans.size());
                for (qsizetype k = 0; k < want.spans.size(); ++k) {
                    QCOMPARE(got.spans.at(k).start, want.spans.at(k).start);
                    QCOMPARE(got.spans.at(k).length, want.spans.at(k).length);
                    QCOMPARE(got.spans.at(k).color.name(), want.spans.at(k).color.name());
                }
            }
        }
        QCOMPARE(countImages(r.cleanPdf), 0);
        for (int page = 0; page < 2; ++page)
            QVERIFY2(render(r.cleanPdf, page) == render(form, page), "the lifted page should look like the blank form");

        // Saving it again gives a copy with a record, like any new save.
        const QByteArray resaved = OverlayWriter::write(r.cleanPdf, r.overlays).pdf;
        QVERIFY(resaved.contains("KachetOverlays") || OverlayReader::read(resaved).found);
    }

    void olderCopyEditedElsewhereIsLeftAlone()
    {
        const QByteArray withRecord = OverlayWriter::write(makeForm(), sample()).pdf;
        QPDF pdf;
        pdf.processMemoryFile("saved", withRecord.constData(), size_t(withRecord.size()));
        pdf.getRoot().removeKey("/KachetOverlays");
        // Another program appends its own stream after Kachet's on page 2.
        QPDFPageObjectHelper page = QPDFPageDocumentHelper(pdf).getAllPages().at(1);
        page.addPageContents(pdf.newStream("0 0 m 10 10 l S\n"), false);
        QPDFWriter w(pdf);
        w.setOutputMemory();
        w.write();
        auto buf = w.getBufferSharedPointer();
        const OverlayReader::Result r = OverlayReader::read(QByteArray(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize())));
        // Page 2's Kachet stream is no longer last, so it can't be safely taken off, and
        // nothing is lifted from page 1 either: the file opens exactly as it is.
        QVERIFY(!r.found);
        QVERIFY(r.overlays.isEmpty());
        QVERIFY2(r.problem.contains(u"Page 2"_s), qPrintable(r.problem));
    }

    void savingAgainDoesNotGrow()
    {
        const QByteArray form = makeForm();
        QByteArray file = OverlayWriter::write(form, sample()).pdf;
        const qsizetype first = file.size();
        for (int i = 0; i < 3; ++i) {
            const OverlayReader::Result r = OverlayReader::read(file);
            QVERIFY2(r.found, qPrintable(r.problem));
            file = OverlayWriter::write(r.cleanPdf, r.overlays).pdf;
        }
        qInfo() << "first save" << first << "after three more" << file.size();
        QVERIFY2(qAbs(file.size() - first) < 64, qPrintable(u"%1 -> %2"_s.arg(first).arg(file.size())));
        QCOMPARE(countImages(file), 2); // still one signature and its mask
    }

    void editedByAnotherProgramIsLeftAlone()
    {
        const QByteArray saved = OverlayWriter::write(makeForm(), sample()).pdf;
        // Another program merges page 1's content streams into one.
        QPDF pdf;
        pdf.processMemoryFile("saved", saved.constData(), size_t(saved.size()));
        QPDFPageObjectHelper page = QPDFPageDocumentHelper(pdf).getAllPages().front();
        page.coalesceContentStreams();
        QPDFWriter w(pdf);
        w.setOutputMemory();
        w.write();
        auto buf = w.getBufferSharedPointer();
        const QByteArray edited(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));

        const OverlayReader::Result r = OverlayReader::read(edited);
        QVERIFY(!r.found);
        QVERIFY2(r.problem.contains(u"Page 1"_s), qPrintable(r.problem));
        QVERIFY(r.overlays.isEmpty());
    }

    void blankPageWithNoContent()
    {
        // A page with no /Contents at all.
        QPDF pdf;
        pdf.emptyPDF();
        QPDFObjectHandle page = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
            {"/Type", QPDFObjectHandle::newName("/Page")},
            {"/MediaBox", QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(0, 0, 612, 792))},
        }));
        QPDFPageDocumentHelper(pdf).addPage(QPDFPageObjectHelper(page), false);
        QPDFWriter w(pdf);
        w.setOutputMemory();
        w.write();
        auto buf = w.getBufferSharedPointer();
        const QByteArray blank(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));

        Overlay o;
        o.text = u"Hello"_s;
        o.rect = QRectF(100, 100, 100, 14);
        const OverlayReader::Result r = OverlayReader::read(OverlayWriter::write(blank, {o}).pdf);
        QVERIFY2(r.found, qPrintable(r.problem));
        QCOMPARE(r.overlays.size(), 1);
    }
};

QTEST_MAIN(OverlayReaderTest)
#include "overlayreadertest.moc"
