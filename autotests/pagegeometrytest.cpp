// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pagegeometry.h"

#include <QTest>

class PageGeometryTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void unrotated()
    {
        const auto g = PageGeometry::fromBox(0, 0, 612, 792, 0);
        QCOMPARE(g.shownSize(), QSizeF(612, 792));
        QCOMPARE(g.toUser({0, 0}), QPointF(0, 792));
        QCOMPARE(g.toUser({612, 792}), QPointF(612, 0));
    }

    void cropBoxOffset()
    {
        const auto g = PageGeometry::fromBox(10, 20, 622, 812, 0);
        QCOMPARE(g.toUser({0, 0}), QPointF(10, 812));
    }

    void rotations_data()
    {
        QTest::addColumn<int>("rotate");
        QTest::addColumn<QPointF>("topLeftInUser");
        QTest::addColumn<QSizeF>("shown");
        QTest::newRow("90") << 90 << QPointF(0, 0) << QSizeF(792, 612);
        QTest::newRow("180") << 180 << QPointF(612, 0) << QSizeF(612, 792);
        QTest::newRow("270") << 270 << QPointF(612, 792) << QSizeF(792, 612);
        QTest::newRow("-90 = 270") << -90 << QPointF(612, 792) << QSizeF(792, 612);
    }

    void rotations()
    {
        QFETCH(int, rotate);
        QFETCH(QPointF, topLeftInUser);
        QFETCH(QSizeF, shown);
        const auto g = PageGeometry::fromBox(0, 0, 612, 792, rotate);
        QCOMPARE(g.shownSize(), shown);
        QCOMPARE(g.toUser({0, 0}), topLeftInUser);
    }

    void fromUserUndoesToUser()
    {
        for (int rotate : {0, 90, 180, 270}) {
            const auto g = PageGeometry::fromBox(10, 20, 622, 812, rotate);
            for (const QPointF shown : {QPointF(0, 0), QPointF(50, 60), QPointF(300, 400)})
                QCOMPARE(g.fromUser(g.toUser(shown)), shown);
        }
    }

    void matrixDrawsUpright()
    {
        for (int rotate : {0, 90, 180, 270}) {
            const auto g = PageGeometry::fromBox(0, 0, 612, 792, rotate);
            const QRectF box(50, 60, 100, 40);
            const QTransform m = g.overlayMatrix(box);
            // Local (0,0) is the box's bottom left; local (w,h) its top right, as shown.
            QCOMPARE(m.map(QPointF(0, 0)), g.toUser(box.bottomLeft()));
            QCOMPARE(m.map(QPointF(100, 40)), g.toUser(box.topRight()));
        }
    }
};

QTEST_GUILESS_MAIN(PageGeometryTest)
#include "pagegeometrytest.moc"
