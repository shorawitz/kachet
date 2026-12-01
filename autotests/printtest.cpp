// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "overlaywriter.h"
#include "printing.h"

#include <QBuffer>
#include <QFile>
#include <QPainter>
#include <QPdfWriter>
#include <QPrinter>
#include <QTemporaryDir>
#include <QTest>

#include <poppler-qt6.h>

using namespace Qt::StringLiterals;

namespace
{
QByteArray form(int pages, bool landscape = false)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QPdfWriter writer(&buffer);
    writer.setPageSize(QPageSize(QPageSize::Letter));
    writer.setPageOrientation(landscape ? QPageLayout::Landscape : QPageLayout::Portrait);
    writer.setResolution(72);
    QPainter p(&writer);
    for (int i = 0; i < pages; ++i) {
        if (i)
            writer.newPage();
        if (landscape)
            p.fillRect(QRectF(0, 0, 792, 40), Qt::black); // a band along the top edge
        else
            p.fillRect(QRectF(72, 100 + 80 * i, 300, 30), Qt::black); // each page's bar at its own height
    }
    p.end();
    return bytes;
}

// Prints to a PDF file and loads it back, the way a print-to-file would.
std::unique_ptr<Poppler::Document> printed(const QByteArray &pdf, int from, int to, int *count)
{
    static QTemporaryDir dir;
    const QString out = dir.filePath(u"printed-%1-%2.pdf"_s.arg(from).arg(to));
    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(out);
    printer.setPageSize(QPageSize(QPageSize::Letter));
    printer.setPageOrientation(QPageLayout::Portrait);
    printer.setPageMargins(QMarginsF(0, 0, 0, 0)); // one to one, so positions can be checked
    *count = printPdf(&printer, pdf, from, to, 150);
    QFile f(out);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return Poppler::Document::loadFromData(f.readAll());
}

int dark(const QImage &img, const QRect &area)
{
    int n = 0;
    for (int y = area.top(); y <= area.bottom(); ++y)
        for (int x = area.left(); x <= area.right(); ++x)
            n += qGray(img.pixel(x, y)) < 80;
    return n;
}
// Which source page a printed page is, from the height of its bar (letter paper at 72 dpi).
int sourcePage(const QImage &img)
{
    for (int i = 0; i < 8; ++i)
        if (dark(img, QRect(150, 105 + 80 * i, 100, 15)) > 500)
            return i + 1;
    return 0;
}
} // namespace

class PrintTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void printsWhatWouldBeSaved()
    {
        // A black block "signature" on page 2.
        QImage block(300, 100, QImage::Format_ARGB32);
        block.fill(Qt::black);
        Overlay sig;
        sig.kind = Overlay::Kind::Image;
        sig.image = block;
        sig.page = 1;
        sig.rect = QRectF(300, 600, 144, 48);
        const OverlayWriter::Result filled = OverlayWriter::write(form(3), {sig});
        QVERIFY2(filled.ok, qPrintable(filled.error));

        int count = 0;
        const auto doc = printed(filled.pdf, 0, 0, &count);
        QVERIFY(doc);
        QCOMPARE(count, 3);
        QCOMPARE(doc->numPages(), 3);
        const QImage page2 = doc->page(1)->renderToImage(72, 72);
        const QImage page1 = doc->page(0)->renderToImage(72, 72);
        const QRect where(QPoint(305, 605), QPoint(438, 642)); // inside the 144 x 48 block
        QVERIFY2(dark(page2, where) > where.width() * where.height() * 9 / 10, qPrintable(QString::number(dark(page2, where))));
        QCOMPARE(dark(page1, where), 0);
    }

    void pageRange()
    {
        int count = 0;
        const auto doc = printed(form(5), 2, 3, &count);
        QCOMPARE(count, 2);
        QCOMPARE(doc->numPages(), 2);
        QCOMPARE(sourcePage(doc->page(0)->renderToImage(72, 72)), 2);
        QCOMPARE(sourcePage(doc->page(1)->renderToImage(72, 72)), 3);
        // Out of range is clamped, not an error.
        const auto clamped = printed(form(2), 2, 9, &count);
        QCOMPARE(count, 1);
        QCOMPARE(sourcePage(clamped->page(0)->renderToImage(72, 72)), 2);
    }

    void landscapePageIsTurnedToFitPortraitPaper()
    {
        int count = 0;
        const auto doc = printed(form(1, true), 0, 0, &count);
        QCOMPARE(count, 1);
        const QImage page = doc->page(0)->renderToImage(72, 72);
        QVERIFY(page.height() > page.width()); // portrait paper
        // Turned a quarter clockwise, the landscape page's top band runs down the right
        // side of the paper, most of its height...
        const int w = page.width();
        const int h = page.height();
        QVERIFY2(dark(page, QRect(w - 80, h / 6, 60, h * 2 / 3)) > 1000, "no band down the right side");
        // ...and not across the top, as it would if the page had only been shrunk.
        QCOMPARE(dark(page, QRect(w / 4, 0, w / 2, h / 6)), 0);
    }
};

QTEST_MAIN(PrintTest)
#include "printtest.moc"
