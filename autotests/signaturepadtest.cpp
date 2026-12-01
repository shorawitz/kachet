// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "signaturelibrary.h"
#include "signaturepad.h"

#include <KLocalizedString>

#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QTabletEvent>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

namespace
{
// A wavy line drawn with the mouse, left to right across the pad.
void scribble(QWidget *pad, int y = 120)
{
    QTest::mousePress(pad, Qt::LeftButton, {}, QPoint(80, y));
    for (int x = 90; x <= 500; x += 10)
        QTest::mouseMove(pad, QPoint(x, y + ((x / 10) % 2 ? -20 : 20)));
    QTest::mouseRelease(pad, Qt::LeftButton, {}, QPoint(510, y));
}

int inkPixels(const QImage &img)
{
    int n = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            n += qAlpha(img.pixel(x, y)) > 128;
    return n;
}

void pen(SignaturePad *pad, QEvent::Type type, QPointF pos, qreal pressure)
{
    QTabletEvent e(type, QPointingDevice::primaryPointingDevice(), pos, pad->mapToGlobal(pos), pressure, 0, 0, 0, 0, 0, {},
                   type == QEvent::TabletRelease ? Qt::NoButton : Qt::LeftButton, type == QEvent::TabletRelease ? Qt::NoButton : Qt::LeftButton);
    QCoreApplication::sendEvent(pad, &e);
}

void penLine(SignaturePad *pad, qreal pressure, int y)
{
    pen(pad, QEvent::TabletPress, QPointF(100, y), pressure);
    for (int x = 110; x <= 500; x += 10)
        pen(pad, QEvent::TabletMove, QPointF(x, y), pressure);
    pen(pad, QEvent::TabletRelease, QPointF(500, y), 0);
}
} // namespace

class SignaturePadTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void initTestCase()
    {
        KLocalizedString::setApplicationDomain("kachet");
    }

    void mouseStrokesLandWhereDrawn()
    {
        SignaturePad pad;
        pad.show();
        QVERIFY(QTest::qWaitForWindowExposed(&pad));
        QVERIFY(pad.isEmpty());
        scribble(&pad);
        QCOMPARE(pad.strokeCount(), 1);

        const QImage img = pad.render(Qt::black, 1.0);
        QCOMPARE(img.size(), QSize(600, 200));
        QCOMPARE(qAlpha(img.pixel(5, 5)), 0); // transparent paper
        QCOMPARE(qAlpha(img.pixel(300, 190)), 0);
        // Ink along the line, between the wave's peaks.
        int columnsWithInk = 0;
        for (int x = 100; x < 500; x += 20) {
            bool ink = false;
            for (int y = 90; y < 150 && !ink; ++y)
                ink = qAlpha(img.pixel(x, y)) > 128;
            columnsWithInk += ink;
        }
        QCOMPARE(columnsWithInk, 20);
    }

    void undoAndClear()
    {
        SignaturePad pad;
        pad.show();
        QVERIFY(QTest::qWaitForWindowExposed(&pad));
        scribble(&pad, 80);
        scribble(&pad, 130);
        QCOMPARE(pad.strokeCount(), 2);
        pad.undoStroke();
        QCOMPARE(pad.strokeCount(), 1);
        pad.clear();
        QVERIFY(pad.isEmpty());
        QCOMPARE(inkPixels(pad.render(Qt::black, 1.0)), 0);
    }

    void penPressureMakesThickerLines()
    {
        SignaturePad light;
        SignaturePad firm;
        penLine(&light, 0.1, 100);
        penLine(&firm, 1.0, 100);
        QCOMPARE(light.strokeCount(), 1);
        QCOMPARE(firm.strokeCount(), 1);
        const int thin = inkPixels(light.render(Qt::black, 1.0));
        const int thick = inkPixels(firm.render(Qt::black, 1.0));
        QVERIFY2(thick > thin * 2, qPrintable(u"%1 vs %2"_s.arg(thick).arg(thin)));
    }

    void dialogSavesATrimmedTransparentSignature()
    {
        QTemporaryDir dir;
        SignatureLibrary library(dir.path());
        DrawSignatureDialog dialog(library);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QCOMPARE(dialog.nameEdit()->text(), u"Signature"_s);
        QVERIFY(!dialog.saveButton()->isEnabled()); // nothing drawn yet

        scribble(dialog.pad());
        QVERIFY(dialog.saveButton()->isEnabled());
        dialog.inkChoice()->setCurrentIndex(1); // blue
        dialog.saveButton()->click();
        QCOMPARE(dialog.result(), int(QDialog::Accepted));

        QCOMPARE(library.entries().size(), 1);
        const QImage saved(dialog.savedPath());
        QVERIFY(!saved.isNull());
        QVERIFY(saved.hasAlphaChannel());
        // Trimmed to the ink: the scribble is ~430 x ~60 pad pixels, saved at 3x and capped at 900.
        QVERIFY2(saved.width() <= 900 && saved.width() > 700, qPrintable(u"%1x%2"_s.arg(saved.width()).arg(saved.height())));
        QVERIFY2(saved.height() < saved.width() / 4, qPrintable(u"%1x%2"_s.arg(saved.width()).arg(saved.height())));
        bool blue = false;
        for (int x = 0; x < saved.width() && !blue; ++x)
            for (int y = 0; y < saved.height() && !blue; ++y) {
                const QColor c = saved.pixelColor(x, y);
                blue = c.alpha() == 255 && c.blue() > 120 && c.red() < 60;
            }
        QVERIFY(blue);
        QVERIFY2(QFileInfo(dialog.savedPath()).size() < 40 * 1024, "a drawn signature should stay small");

        // The next one gets a name of its own.
        DrawSignatureDialog second(library);
        QCOMPARE(second.nameEdit()->text(), u"Signature 2"_s);
    }
};

QTEST_MAIN(SignaturePadTest)
#include "signaturepadtest.moc"
