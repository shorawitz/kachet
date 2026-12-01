// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "signaturelibrary.h"

#include <QPainter>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

namespace
{
// A "scan": slightly grey paper with a dark stroke in the middle.
QImage scan()
{
    QImage img(2400, 1200, QImage::Format_RGB32);
    img.fill(QColor(235, 235, 230));
    QPainter p(&img);
    p.setPen(QPen(QColor(20, 30, 90), 12));
    p.drawLine(800, 600, 1600, 650);
    return img;
}
} // namespace

class SignatureLibraryTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void paperBecomesTransparentAndIsTrimmed()
    {
        const QImage out = SignatureLibrary::clean(scan(), 900);
        QVERIFY(!out.isNull());
        QVERIFY(out.hasAlphaChannel());
        QVERIFY(out.width() <= 900);
        // Trimmed to the stroke: much wider than tall.
        QVERIFY2(out.height() < out.width() / 4, qPrintable(u"%1x%2"_s.arg(out.width()).arg(out.height())));
        QCOMPARE(qAlpha(out.pixel(0, 0)), 0);
        const QRgb middle = out.pixel(out.width() / 2, out.height() / 2);
        QCOMPARE(qAlpha(middle), 255);
        QVERIFY(qBlue(middle) > qRed(middle)); // blue ink stays blue
    }

    void transparentPictureKeepsItsInk_data()
    {
        QTest::addColumn<QColor>("ink");
        QTest::addColumn<QRgb>("background");
        QTest::newRow("blue ink, see-through stored as black") << QColor(20, 50, 160) << qRgba(0, 0, 0, 0);
        QTest::newRow("black ink, see-through stored as black") << QColor(Qt::black) << qRgba(0, 0, 0, 0);
        QTest::newRow("red ink, see-through stored as white") << QColor(200, 30, 30) << qRgba(255, 255, 255, 0);
    }

    void transparentPictureKeepsItsInk()
    {
        // Signatures exported as PNGs come on a transparent background already.
        QFETCH(QColor, ink);
        QFETCH(QRgb, background);
        QImage img(600, 200, QImage::Format_ARGB32);
        img.fill(background);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(ink, 6));
        p.drawLine(40, 150, 560, 60);
        p.end();
        const QImage out = SignatureLibrary::clean(img);
        QVERIFY2(!out.isNull(), "the signature was thrown away");
        QVERIFY(out.width() > 500 && out.height() < 120); // trimmed to the stroke
        const QColor middle = out.pixelColor(out.width() / 2, out.height() / 2);
        QCOMPARE(middle.alpha(), 255);
        QCOMPARE(middle.rgb(), ink.rgb()); // the ink keeps its colour
        QCOMPARE(qAlpha(out.pixel(0, 0)), 0);
    }

    void blankPageHasNoSignature()
    {
        QImage blank(400, 200, QImage::Format_RGB32);
        blank.fill(Qt::white);
        QVERIFY(SignatureLibrary::clean(blank).isNull());
    }

    void unusedNames()
    {
        QTemporaryDir dir;
        SignatureLibrary lib(dir.path());
        QCOMPARE(lib.unusedName(u"Signature"_s), u"Signature"_s);
        QVERIFY(!lib.import(scan(), u"Signature"_s).isEmpty());
        QVERIFY(lib.contains(u"Signature"_s));
        QCOMPARE(lib.unusedName(u"Signature"_s), u"Signature 2"_s);
        QVERIFY(!lib.import(scan(), u"Signature 2"_s).isEmpty());
        QCOMPARE(lib.unusedName(u"Signature"_s), u"Signature 3"_s);
    }

    void importAndList()
    {
        QTemporaryDir dir;
        SignatureLibrary lib(dir.path());
        QVERIFY(lib.entries().isEmpty());
        QVERIFY(!lib.import(scan(), u"Initials"_s).isEmpty());
        QCOMPARE(lib.entries().size(), 1);
        QCOMPARE(lib.entries().constFirst().name, u"Initials"_s);
        QVERIFY(lib.remove(u"Initials"_s));
        QVERIFY(lib.entries().isEmpty());
    }
};

QTEST_GUILESS_MAIN(SignatureLibraryTest)
#include "signaturelibrarytest.moc"
