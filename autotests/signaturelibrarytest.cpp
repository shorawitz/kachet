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

    void blankPageHasNoSignature()
    {
        QImage blank(400, 200, QImage::Format_RGB32);
        blank.fill(Qt::white);
        QVERIFY(SignatureLibrary::clean(blank).isNull());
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
