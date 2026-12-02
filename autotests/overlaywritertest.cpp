// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "overlayreader.h"
#include "overlaywriter.h"
#include "pdfinspector.h"

#include <QBuffer>
#include <QFontDatabase>
#include <QPainter>
#include <QRegularExpression>
#include <QPdfWriter>
#include <QTest>

#include <poppler-qt6.h>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFWriter.hh>

using namespace Qt::StringLiterals;

namespace
{
// A Letter-size form with a little text on each page, optionally rotated.
QByteArray makeForm(int pages = 1, int rotate = 0)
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
            p.drawText(QPointF(72, 72), u"Name: ____________"_s);
        }
    }
    if (rotate == 0)
        return bytes;

    QPDF pdf;
    pdf.processMemoryFile("form", bytes.constData(), size_t(bytes.size()));
    for (auto &page : QPDFPageDocumentHelper(pdf).getAllPages())
        page.getObjectHandle().replaceKey("/Rotate", QPDFObjectHandle::newInteger(rotate));
    QPDFWriter w(pdf);
    w.setOutputMemory();
    w.write();
    auto buf = w.getBufferSharedPointer();
    return QByteArray(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));
}

// What a scanned signature looks like after SignatureLibrary::clean: ink strokes on transparency.
QImage fakeSignature()
{
    QImage img(900, 300, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(Qt::black, 8));
    for (int i = 0; i < 6; ++i)
        p.drawEllipse(QRectF(40 + i * 130, 60 + (i % 2) * 40, 160, 140));
    return img;
}

int countEmbeddedFonts(const QByteArray &bytes)
{
    QPDF pdf;
    pdf.processMemoryFile("out", bytes.constData(), size_t(bytes.size()));
    int n = 0;
    for (auto &obj : pdf.getAllObjects())
        if (obj.isDictionary() && obj.getKey("/Type").isNameAndEquals("/FontDescriptor"))
            ++n;
    return n;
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

QImage render(const QByteArray &bytes, int page = 0)
{
    std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(bytes);
    if (!doc)
        return {};
    return doc->page(page)->renderToImage(72, 72);
}
} // namespace

class OverlayWriterTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void signatureAddsKilobytesNotMegabytes()
    {
        const QByteArray form = makeForm(2);
        Overlay sig;
        sig.kind = Overlay::Kind::Image;
        sig.image = fakeSignature();
        sig.imageKey = "my-signature";
        sig.rect = QRectF(300, 600, 144, 48);
        QList<Overlay> overlays;
        for (int page : {0, 0, 1}) { // initials twice on page 1, signature on page 2
            sig.page = page;
            overlays.append(sig);
        }
        Overlay text;
        text.text = u"Jane Q. Example"_s;
        text.rect = QRectF(120, 60, 200, 14);
        overlays.append(text);

        const OverlayWriter::Result r = OverlayWriter::write(form, overlays);
        QVERIFY2(r.ok, qPrintable(r.error));
        const qsizetype added = r.pdf.size() - form.size();
        qInfo() << "original" << form.size() << "bytes, filled" << r.pdf.size() << "bytes, added" << added;
        QVERIFY2(added < 40 * 1024, qPrintable(u"added %1 bytes"_s.arg(added)));
        // One image and its transparency mask, however many times it was placed.
        QCOMPARE(countImages(r.pdf), 2);
        QCOMPARE(inspectPdf(r.pdf).pageCount, 2);
    }

    void textStaysText()
    {
        Overlay text;
        text.page = 0;
        text.text = u"Jane Q. Example\n123 Main St."_s;
        text.rect = QRectF(120, 200, 200, 30);
        const OverlayWriter::Result r = OverlayWriter::write(makeForm(), {text});
        QVERIFY2(r.ok, qPrintable(r.error));
        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(r.pdf);
        const QString pageText = doc->page(0)->text(QRectF());
        QVERIFY2(pageText.contains(u"Jane Q. Example"_s), qPrintable(pageText));
        QVERIFY2(pageText.contains(u"123 Main St."_s), qPrintable(pageText));
        QCOMPARE(countImages(r.pdf), 0);
    }

    void textBeyondLatin1StaysText_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("needsCjkFont");
        QTest::newRow("Polish") << u"Zażółć gęślą jaźń"_s << false;
        QTest::newRow("Greek") << u"Καλημέρα κόσμε"_s << false;
        QTest::newRow("Russian, two lines") << u"Иван Петров\nул. Ленина, 5"_s << false;
        QTest::newRow("Japanese") << u"日本語のテキスト"_s << true;
        QTest::newRow("Hebrew, right to left") << u"שלום עולם"_s << false;
        QTest::newRow("Arabic, right to left and joined") << u"مرحبا بالعالم"_s << false;
        QTest::newRow("Hindi, combined letters") << u"नमस्ते दुनिया"_s << false;
        QTest::newRow("Hebrew with Latin and digits") << u"שלום Alex 2026"_s << false;
    }

    void textBeyondLatin1StaysText()
    {
        QFETCH(QString, text);
        QFETCH(bool, needsCjkFont);
        if (needsCjkFont && QFontDatabase::families(QFontDatabase::Japanese).isEmpty())
            QSKIP("no Japanese font installed");
        const QByteArray form = makeForm();
        Overlay box;
        box.text = text;
        box.fontSize = 12;
        box.rect = QRectF(120, 200, 220, 34);
        const OverlayWriter::Result r = OverlayWriter::write(form, {box});
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY2(r.unsupportedCharacters.isEmpty(), qPrintable(r.unsupportedCharacters)); // nothing became '?'
        QVERIFY(r.incremental);

        // Real text: a reader finds exactly what was typed (日, not the look-alike radical ⽇
        // the font also has; م, not its joined form ﻣ; spaces, not tabs; Hindi's combined
        // letters whole; right-to-left text in reading order).
        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(r.pdf);
        QString pageText = doc->page(0)->text(QRectF());
        static const QRegularExpression directionMarks(u"[\u200E\u200F\u202A-\u202E]"_s); // Poppler marks right-to-left runs
        pageText.remove(directionMarks);
        QVERIFY2(!pageText.contains(u'\t'), qPrintable(pageText));
        const bool rightToLeft = std::any_of(text.cbegin(), text.cend(), [](QChar c) {
            return c.direction() == QChar::DirR || c.direction() == QChar::DirAL;
        });
        const bool leftToRight = std::any_of(text.cbegin(), text.cend(), [](QChar c) {
            return c.direction() == QChar::DirL;
        });
        for (const QString &line : text.split(u'\n')) {
            if (rightToLeft && leftToRight) {
                // Readers order the words of a line that mixes directions differently:
                // each word must come out whole.
                for (const QString &word : line.split(u' '))
                    QVERIFY2(pageText.contains(word), qPrintable(pageText));
            } else {
                QVERIFY2(pageText.contains(line), qPrintable(pageText));
            }
        }
        QCOMPARE(countImages(r.pdf), 0);
        QVERIFY(countEmbeddedFonts(r.pdf) >= 1); // just the characters used, embedded
        const qsizetype added = r.pdf.size() - form.size();
        qInfo() << "added" << added << "bytes";
        QVERIFY2(added < 40 * 1024, qPrintable(u"added %1 bytes"_s.arg(added)));

        // Reopened: the text comes back to edit, the form as it was.
        const OverlayReader::Result again = OverlayReader::read(r.pdf);
        QVERIFY2(again.found, qPrintable(again.problem));
        QCOMPARE(again.overlays.size(), 1);
        QCOMPARE(again.overlays.at(0).text, text);
        QCOMPARE(again.cleanPdf, form);
    }

    void drawnTextSharesItsFonts()
    {
        Overlay first;
        first.text = u"Иван Петров"_s;
        first.rect = QRectF(120, 200, 160, 16);
        Overlay second = first;
        second.text = u"Мария Иванова"_s;
        second.rect = QRectF(120, 300, 160, 16);
        const QByteArray form = makeForm();
        const int one = countEmbeddedFonts(OverlayWriter::write(form, {first}).pdf);
        const OverlayWriter::Result both = OverlayWriter::write(form, {first, second});
        QVERIFY(both.ok);
        QCOMPARE(countEmbeddedFonts(both.pdf), one);
        const QString pageText = Poppler::Document::loadFromData(both.pdf)->page(0)->text(QRectF());
        QVERIFY(pageText.contains(u"Иван Петров"_s) && pageText.contains(u"Мария Иванова"_s));
    }

    void drawnWhereShown_data()
    {
        QTest::addColumn<int>("rotate");
        QTest::newRow("0") << 0;
        QTest::newRow("90") << 90;
        QTest::newRow("180") << 180;
        QTest::newRow("270") << 270;
    }

    void drawnWhereShown()
    {
        QFETCH(int, rotate);
        QImage block(40, 20, QImage::Format_ARGB32);
        block.fill(Qt::black);
        Overlay o;
        o.kind = Overlay::Kind::Image;
        o.image = block;
        o.rect = QRectF(50, 60, 100, 50); // near the top left of the page as shown

        const OverlayWriter::Result r = OverlayWriter::write(makeForm(1, rotate), {o});
        QVERIFY2(r.ok, qPrintable(r.error));
        const QImage shown = render(r.pdf);
        QVERIFY(!shown.isNull());
        QCOMPARE(shown.size(), rotate % 180 ? QSize(792, 612) : QSize(612, 792));
        QVERIFY2(qGray(shown.pixel(100, 85)) < 40, "the block's centre should be black");
        QVERIFY2(qGray(shown.pixel(55, 65)) < 40, "its top left corner should be black");
        QVERIFY2(qGray(shown.pixel(160, 85)) > 200, "right of it should be white");
        QVERIFY2(qGray(shown.pixel(100, 120)) > 200, "below it should be white");
    }

    void textIsDrawnInItsColour()
    {
        Overlay text;
        text.text = u"MMMMM"_s;
        text.fontSize = 30;
        text.color = QColor(0x1a, 0x3d, 0x9c);
        text.rect = QRectF(100, 100, 200, 40);
        const OverlayWriter::Result r = OverlayWriter::write(makeForm(), {text});
        QVERIFY2(r.ok, qPrintable(r.error));
        const QImage shown = render(r.pdf);
        int blue = 0;
        for (int y = 100; y < 140; ++y)
            for (int x = 100; x < 300; ++x) {
                const QColor c = shown.pixelColor(x, y);
                if (c.blue() > 120 && c.red() < 60 && c.green() < 90)
                    ++blue;
            }
        QVERIFY2(blue > 200, qPrintable(u"%1 blue pixels"_s.arg(blue)));
    }

    void colouredWordsAreDrawnInTheirColour()
    {
        Overlay text;
        text.text = u"MMMM MMMM"_s;
        text.fontSize = 30;
        text.color = Qt::black;
        text.spans = {{0, 4, QColor(0x1a, 0x3d, 0x9c)}};
        text.rect = QRectF(100, 100, 400, 40);
        const OverlayWriter::Result r = OverlayWriter::write(makeForm(), {text});
        QVERIFY2(r.ok, qPrintable(r.error));
        const QImage shown = render(r.pdf);
        auto count = [&](int x0, int x1, bool wantBlue) {
            int n = 0;
            for (int y = 100; y < 140; ++y)
                for (int x = x0; x < x1; ++x) {
                    const QColor c = shown.pixelColor(x, y);
                    const bool isBlue = c.blue() > 120 && c.red() < 60 && c.green() < 90;
                    const bool isBlack = c.red() < 40 && c.green() < 40 && c.blue() < 40;
                    n += wantBlue ? isBlue : isBlack;
                }
            return n;
        };
        // "MMMM " is about 125 pt wide at 30 pt.
        QVERIFY(count(100, 200, true) > 200);
        QCOMPARE(count(100, 200, false), 0);
        QVERIFY(count(240, 340, false) > 200);
        QCOMPARE(count(240, 340, true), 0);
    }

    void winAnsiCoversCommonPunctuation()
    {
        QString unsupported;
        QCOMPARE(OverlayWriter::encodeWinAnsi(u"€’é—"_s, &unsupported), QByteArray("\x80\x92\xE9\x97"));
        QVERIFY(unsupported.isEmpty());
        QCOMPARE(OverlayWriter::encodeWinAnsi(u"a✓"_s, &unsupported), QByteArray("a?"));
        QCOMPARE(unsupported, u"✓"_s);
    }

    void marksUseBuiltInZapfDingbats()
    {
        QString unsupported;
        QCOMPARE(OverlayWriter::encodeDingbats(u"✔✘✓✗"_s, &unsupported), QByteArray("4837"));
        QVERIFY(unsupported.isEmpty());

        Overlay check;
        check.text = u"✔"_s;
        check.font = Overlay::Font::ZapfDingbats;
        check.fontSize = 24;
        check.rect = QRectF(100, 100, 30, 30);
        Overlay name;
        name.text = u"Jane"_s;
        name.rect = QRectF(100, 200, 100, 14);
        const OverlayWriter::Result r = OverlayWriter::write(makeForm(), {check, name});
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(r.unsupportedCharacters.isEmpty());

        // Two fonts, neither embedded; ZapfDingbats without an /Encoding.
        QPDF pdf;
        pdf.processMemoryFile("out", r.pdf.constData(), size_t(r.pdf.size()));
        QStringList ours;
        for (auto &obj : pdf.getAllObjects()) {
            if (!obj.isDictionary() || !obj.getKey("/Type").isNameAndEquals("/Font"))
                continue;
            const std::string base = obj.getKey("/BaseFont").getName();
            if (base == "/ZapfDingbats") {
                QVERIFY(!obj.hasKey("/Encoding"));
                QVERIFY(!obj.hasKey("/FontDescriptor"));
                ours << u"ZapfDingbats"_s;
            } else if (base == "/Helvetica") {
                ours << u"Helvetica"_s;
            }
        }
        ours.sort();
        QCOMPARE(ours, QStringList({u"Helvetica"_s, u"ZapfDingbats"_s}));

        // And the mark is drawn: ink in the middle of its box.
        const QImage shown = render(r.pdf);
        bool ink = false;
        for (int y = 100; y < 130 && !ink; ++y)
            for (int x = 100; x < 130 && !ink; ++x)
                ink = qGray(shown.pixel(x, y)) < 60;
        QVERIFY(ink);
    }

    void decodingUndoesEncoding()
    {
        const QString text = u"Jane Q. Example — “quoted” café €12 ‘x’ 2026-12-01"_s;
        QCOMPARE(OverlayWriter::decodeWinAnsi(OverlayWriter::encodeWinAnsi(text)), text);
        QCOMPARE(OverlayWriter::decodeDingbats(OverlayWriter::encodeDingbats(u"✔✘✓✗"_s)), u"✔✘✓✗"_s);
    }

    void badPageIsAnError()
    {
        Overlay o;
        o.page = 3;
        o.text = u"x"_s;
        const OverlayWriter::Result r = OverlayWriter::write(makeForm(), {o});
        QVERIFY(!r.ok);
        QVERIFY(r.error.contains(u"page 4"_s));
    }
};

QTEST_MAIN(OverlayWriterTest)
#include "overlaywritertest.moc"
