// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// What you see while editing is what lands in the PDF: the same text box drawn by the
// editor and by Poppler from the saved file must cover the same pixels (within a point).

#include "overlayitems.h"
#include "overlaywriter.h"

#include <QBuffer>
#include <QFontDatabase>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QPainter>
#include <QPdfWriter>
#include <QTest>

#include <poppler-qt6.h>

using namespace Qt::StringLiterals;

namespace
{
QByteArray blankLetter()
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QPdfWriter writer(&buffer);
    writer.setPageSize(QPageSize(QPageSize::Letter));
    writer.setPageMargins(QMarginsF(0, 0, 0, 0));
    QPainter p(&writer);
    p.end();
    return bytes;
}

QRect ink(const QImage &img)
{
    QRect box;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            if (qGray(img.pixel(x, y)) < 128)
                box |= QRect(x, y, 1, 1);
    return box;
}
} // namespace

class WysiwygTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void textLandsWhereShown_data()
    {
        QTest::addColumn<qreal>("size");
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("dingbats");
        QTest::newRow("11pt one line") << 11.0 << u"Jane Q. Example  2026-12-01"_s << false;
        QTest::newRow("11pt single spaces") << 11.0 << u"Jane Q. Example 2026-12-01"_s << false;
        QTest::newRow("11pt digits") << 11.0 << u"2026-12-01"_s << false;
        QTest::newRow("10.5pt two lines") << 10.5 << u"123 Main Street\nSpringfield, UT 84000"_s << false;
        QTest::newRow("18pt") << 18.0 << u"HELLO world"_s << false;
        QTest::newRow("Polish") << 11.0 << u"Zażółć gęślą jaźń"_s << false;
        QTest::newRow("Russian two lines") << 11.0 << u"Иван Петров\nул. Ленина, 5"_s << false;
        QTest::newRow("Greek 14pt") << 14.0 << u"Καλημέρα κόσμε"_s << false;
        QTest::newRow("Japanese") << 12.0 << u"日本語のテキスト"_s << false;
        QTest::newRow("Hebrew") << 12.0 << u"שלום עולם"_s << false;
        QTest::newRow("Arabic") << 12.0 << u"مرحبا بالعالم"_s << false;
        QTest::newRow("Hindi") << 12.0 << u"नमस्ते दुनिया"_s << false;
        QTest::newRow("check mark") << 11.0 << u"✔"_s << true;
        QTest::newRow("X mark 16pt") << 16.0 << u"✘"_s << true;
    }

    void textLandsWhereShown()
    {
        QFETCH(qreal, size);
        QFETCH(QString, text);
        QFETCH(bool, dingbats);
        if (QByteArrayView(QTest::currentDataTag()) == "Japanese" && QFontDatabase::families(QFontDatabase::Japanese).isEmpty())
            QSKIP("no Japanese font installed");
        const int scale = 4; // compare at 288 dpi so a point is 4 pixels

        QGraphicsScene scene;
        auto *page = new QGraphicsRectItem(0, 0, 612, 792);
        page->setBrush(Qt::white);
        page->setPen(Qt::NoPen);
        scene.addItem(page);
        auto *item = new TextOverlayItem(size, dingbats ? Overlay::Font::ZapfDingbats : Overlay::Font::Helvetica, page);
        item->setPlainText(text);
        item->setPos(100, 150);

        QImage shown(612 * scale, 792 * scale, QImage::Format_RGB32);
        shown.fill(Qt::white);
        {
            QPainter p(&shown);
            p.setRenderHint(QPainter::TextAntialiasing);
            scene.render(&p, QRectF(0, 0, shown.width(), shown.height()), QRectF(0, 0, 612, 792));
        }

        const OverlayWriter::Result r = OverlayWriter::write(blankLetter(), {item->toOverlay(0)});
        QVERIFY2(r.ok, qPrintable(r.error));
        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(r.pdf);
        doc->setRenderHint(Poppler::Document::TextAntialiasing);
        const QImage saved = doc->page(0)->renderToImage(72.0 * scale, 72.0 * scale);

        const QRect a = ink(shown);
        const QRect b = ink(saved);
        qInfo() << "editor" << a << "pdf" << b;
        const int tolerance = scale; // one point
        QVERIFY(!a.isEmpty() && !b.isEmpty());
        QVERIFY2(qAbs(a.left() - b.left()) <= tolerance, "left edges differ");
        QVERIFY2(qAbs(a.top() - b.top()) <= tolerance, "tops differ");
        QVERIFY2(qAbs(a.right() - b.right()) <= tolerance, "right edges differ");
        QVERIFY2(qAbs(a.bottom() - b.bottom()) <= tolerance, "bottoms differ");
    }
};

QTEST_MAIN(WysiwygTest)
#include "wysiwygtest.moc"
