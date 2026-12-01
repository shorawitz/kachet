// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pageview.h"
#include "thumbnailpanel.h"

#include <KLocalizedString>

#include <QBuffer>
#include <QPainter>
#include <QPdfWriter>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>
#include <QUndoStack>

using namespace Qt::StringLiterals;

namespace
{
QByteArray document(int pages)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QPdfWriter writer(&buffer);
    writer.setPageSize(QPageSize(QPageSize::Letter));
    writer.setResolution(72);
    QPainter p(&writer);
    QFont f = p.font();
    f.setPixelSize(60);
    p.setFont(f);
    for (int i = 0; i < pages; ++i) {
        if (i)
            writer.newPage();
        p.drawText(QPointF(100, 200), u"Page %1"_s.arg(i + 1));
    }
    p.end();
    return bytes;
}

int darkPixels(const QImage &img, const QRect &area)
{
    int n = 0;
    for (int y = area.top(); y <= area.bottom(); ++y)
        for (int x = area.left(); x <= area.right(); ++x)
            n += qGray(img.pixel(x, y)) < 80;
    return n;
}
} // namespace

class ThumbnailTest : public QObject
{
    Q_OBJECT
private:
    std::unique_ptr<PageView> view;

    QPoint at(int page, qreal x, qreal y) const
    {
        const QGraphicsItem *item = nullptr;
        for (QGraphicsItem *i : view->scene()->items(Qt::AscendingOrder))
            if (!i->parentItem() && i->data(0).toInt() == page)
                item = i;
        return view->mapFromScene(item->mapToScene(QPointF(x, y)));
    }

private Q_SLOTS:
    void initTestCase()
    {
        KLocalizedString::setApplicationDomain("kachet");
    }

    void init()
    {
        view = std::make_unique<PageView>();
        view->resize(800, 700);
        view->show();
        QVERIFY(QTest::qWaitForWindowExposed(view.get()));
        QString error;
        QVERIFY2(view->load(document(30), &error), qPrintable(error));
        view->setZoom(1.0);
        QTest::qWait(200); // let the zoom's render settle
    }

    void onlyPagesNearTheScreenAreRendered()
    {
        QCOMPARE(view->pageCount(), 30);
        QCOMPARE(view->currentPage(), 0);
        QVERIFY2(view->renderedPageCount() <= 4, qPrintable(QString::number(view->renderedPageCount())));
        view->goToPage(29);
        QCOMPARE(view->currentPage(), 29);
        QTest::qWait(100);
        QVERIFY2(view->renderedPageCount() <= 8, qPrintable(QString::number(view->renderedPageCount())));
    }

    void scrollingFollowsTheCurrentPage()
    {
        QSignalSpy spy(view.get(), &PageView::currentPageChanged);
        view->goToPage(12);
        QCOMPARE(view->currentPage(), 12);
        QCOMPARE(spy.last().at(0).toInt(), 12);
        // Scroll down a little under one page: still page 13 being read...
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->value() + 300);
        QCOMPARE(view->currentPage(), 12);
        // ...and past it: page 14.
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->value() + 600);
        QCOMPARE(view->currentPage(), 13);
    }

    void thumbnailShowsWhatWasAddedWithoutSelection()
    {
        view->goToPage(1);
        const QImage before = view->thumbnail(1, 200);
        QCOMPARE(before.width(), 200);
        // A black block "signature" near the bottom right of page 2, left selected.
        QImage block(300, 100, QImage::Format_ARGB32);
        block.fill(Qt::black);
        view->armImage(block, "sig");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(1, 400, 300));
        QCOMPARE(view->overlays().size(), 1);
        const QImage selected = view->thumbnail(1, 200);
        const qreal s = 200.0 / 612;
        const QRect where = QRectF(400 * s - 20, 300 * s - 5, 40, 10).toRect();
        QCOMPARE(darkPixels(before, where), 0);
        QVERIFY(darkPixels(selected, where) > 300);
        // Same picture whether or not it's selected: no outline or handle in thumbnails.
        view->scene()->clearSelection();
        QCOMPARE(view->thumbnail(1, 200), selected);
        // Other pages don't get it.
        QCOMPARE(darkPixels(view->thumbnail(2, 200), where), 0);
    }

    void panelListsPagesAndGoesWhereClicked()
    {
        ThumbnailPanel panel(view.get());
        panel.resize(170, 500);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QCOMPARE(panel.count(), 30);
        QCOMPARE(panel.currentRow(), 0);
        QTRY_VERIFY(panel.drawnCount() > 0);
        QVERIFY2(panel.drawnCount() < 10, "only thumbnails in sight are drawn");

        // Click a thumbnail: the view goes there.
        panel.scrollToItem(panel.item(9));
        QTest::mouseClick(panel.viewport(), Qt::LeftButton, {}, panel.visualItemRect(panel.item(9)).center());
        QCOMPARE(view->currentPage(), 9);

        // Scroll the view: the panel follows.
        view->goToPage(21);
        QCOMPARE(panel.currentRow(), 21);
    }

    void panelRedrawsAfterAnEdit()
    {
        ThumbnailPanel panel(view.get());
        panel.resize(170, 500);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QTRY_VERIFY(panel.drawnCount() > 0);
        const QImage before = panel.item(0)->icon().pixmap(ThumbnailPanel::ThumbnailWidth, 200).toImage();

        QImage block(300, 100, QImage::Format_ARGB32);
        block.fill(Qt::black);
        view->armImage(block, "sig");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(0, 300, 500));
        QTRY_VERIFY_WITH_TIMEOUT(panel.item(0)->icon().pixmap(ThumbnailPanel::ThumbnailWidth, 200).toImage() != before, 2000);

        // Undo is an edit too.
        const QImage after = panel.item(0)->icon().pixmap(ThumbnailPanel::ThumbnailWidth, 200).toImage();
        view->undoStack()->undo();
        QTRY_VERIFY_WITH_TIMEOUT(panel.item(0)->icon().pixmap(ThumbnailPanel::ThumbnailWidth, 200).toImage() != after, 2000);
    }

    void closingEmptiesThePanel()
    {
        ThumbnailPanel panel(view.get());
        QCOMPARE(panel.count(), 30);
        view->clear();
        QCOMPARE(panel.count(), 0);
    }
};

QTEST_MAIN(ThumbnailTest)
#include "thumbnailtest.moc"
