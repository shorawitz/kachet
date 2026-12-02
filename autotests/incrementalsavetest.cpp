// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "incrementalsave.h"
#include "overlayreader.h"
#include "overlaywriter.h"
#include "qpdfbytes.h"

#include <QBuffer>
#include <QPainter>
#include <QPdfWriter>
#include <QTest>

#include <poppler-qt6.h>

#include <qpdf/QPDF.hh>

using namespace Qt::StringLiterals;

namespace
{
// A Letter-size form as Qt writes it: a classic "xref" table.
QByteArray tableForm()
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QPdfWriter writer(&buffer);
    writer.setPageSize(QPageSize(QPageSize::Letter));
    writer.setResolution(72);
    QPainter p(&writer);
    p.drawText(QPointF(72, 72), u"Name: ____________"_s);
    p.end();
    return bytes;
}

// The same form with its objects packed into object streams and a cross-reference
// stream for an index, as most PDF tools write today.
QByteArray streamForm()
{
    QPDF pdf;
    const QByteArray table = tableForm();
    pdf.processMemoryFile("form", table.constData(), size_t(table.size()));
    return qpdfBytes(pdf);
}

Overlay name()
{
    Overlay o;
    o.kind = Overlay::Kind::Text;
    o.text = u"Jane Example"_s;
    o.fontSize = 12;
    o.rect = QRectF(150, 60, 120, 16);
    return o;
}

// The bytes after the last "startxref": what kind of index the newest one is.
QByteArray newestIndex(const QByteArray &pdf)
{
    const qsizetype at = pdf.lastIndexOf("startxref");
    const qint64 offset = pdf.mid(at + 9).trimmed().split('\n').value(0).toLongLong();
    return pdf.mid(offset, 4);
}

bool readsCleanly(const QByteArray &pdf)
{
    QPDF check;
    check.setSuppressWarnings(true);
    check.processMemoryFile("check", pdf.constData(), size_t(pdf.size()));
    check.getAllObjects();
    return !check.anyWarnings();
}

int inkPixels(const QByteArray &pdf)
{
    std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(pdf);
    if (!doc || doc->numPages() != 1)
        return -1;
    const QImage page = doc->page(0)->renderToImage(72, 72).convertToFormat(QImage::Format_Grayscale8);
    int ink = 0;
    for (int y = 55; y < 80; ++y)
        for (int x = 150; x < 270; ++x)
            ink += qGray(page.pixel(x, y)) < 128;
    return ink;
}
} // namespace

class IncrementalSaveTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void theOriginalIsKeptByteForByte_data()
    {
        QTest::addColumn<QByteArray>("form");
        QTest::addColumn<QByteArray>("index");
        QTest::newRow("xref table") << tableForm() << QByteArray("xref");
        QTest::newRow("cross-reference stream") << streamForm() << QByteArray(); // an object, not "xref"
    }

    void theOriginalIsKeptByteForByte()
    {
        QFETCH(QByteArray, form);
        QFETCH(QByteArray, index);
        const OverlayWriter::Result r = OverlayWriter::write(form, {name()});
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(r.incremental);
        QVERIFY(r.pdf.startsWith(form));
        // The update's index is the same kind as the original's.
        if (index.isEmpty())
            QVERIFY2(newestIndex(r.pdf) != "xref", newestIndex(r.pdf).constData());
        else
            QCOMPARE(newestIndex(r.pdf), index);
        QVERIFY(readsCleanly(r.pdf));
        QVERIFY2(inkPixels(r.pdf) > 30, "the name should be drawn");
        qInfo() << "original" << form.size() << "bytes, with a name" << r.pdf.size();
        QVERIFY(r.pdf.size() - form.size() < 4096);

        // Reopening takes it back to exactly the original, plus the name to edit.
        const OverlayReader::Result again = OverlayReader::read(r.pdf);
        QVERIFY2(again.found, qPrintable(again.problem));
        QCOMPARE(again.overlays.size(), 1);
        QCOMPARE(again.overlays.at(0).text, u"Jane Example"_s);
        QCOMPARE(again.cleanPdf, form);
    }

    void nothingAddedLeavesTheFileAsItIs()
    {
        const QByteArray form = tableForm();
        const OverlayWriter::Result r = OverlayWriter::write(form, {});
        QVERIFY(r.ok);
        QCOMPARE(r.pdf, form);
    }

    void aDamagedFileIsRewritten()
    {
        // The index's offset points nowhere: qpdf can still read the file by rebuilding
        // the index, but there is nothing sound to add to, so it's saved whole.
        QByteArray form = tableForm();
        const qsizetype at = form.lastIndexOf("startxref");
        form = form.left(at) + "startxref\n12\n%%EOF\n";
        const OverlayWriter::Result r = OverlayWriter::write(form, {name()});
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(!r.incremental);
        QVERIFY(readsCleanly(r.pdf));
        QVERIFY(inkPixels(r.pdf) > 30);
    }

    void anotherProgramsLaterChangesAreKept()
    {
        // A copy Kachet saved, then changed again by something else (its own update at the
        // end): reopening must not cut that off.
        const QByteArray form = tableForm();
        const OverlayWriter::Result r = OverlayWriter::write(form, {name()});
        QVERIFY(r.incremental);
        QPDF later;
        later.processMemoryFile("later", r.pdf.constData(), size_t(r.pdf.size()));
        later.getRoot().replaceKey("/PageMode", QPDFObjectHandle::newName("/UseNone"));
        const std::optional<QByteArray> changed = IncrementalSave::append(r.pdf, later);
        QVERIFY(changed && changed->size() > r.pdf.size());
        const OverlayReader::Result again = OverlayReader::read(*changed);
        QVERIFY2(again.found, qPrintable(again.problem));
        QVERIFY(again.cleanPdf != form);
        QVERIFY(readsCleanly(again.cleanPdf));
    }
};

QTEST_MAIN(IncrementalSaveTest)
#include "incrementalsavetest.moc"
