// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Drives the page view with real mouse and key events and checks that every change
// can be undone and redone.

#include "overlayitems.h"
#include "pageview.h"

#include <KLocalizedString>

#include <QApplication>
#include <QBuffer>
#include <QFile>
#include <QMimeData>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QPainter>
#include <QPdfWriter>
#include <QTest>
#include <QUndoStack>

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
    QPainter p(&writer);
    p.end();
    return bytes;
}

QImage signature()
{
    QImage img(300, 100, QImage::Format_ARGB32);
    img.fill(Qt::black);
    return img;
}
} // namespace

class UndoTest : public QObject
{
    Q_OBJECT
private:
    std::unique_ptr<PageView> view;

    // A point on page 1, in points from its top left, as a viewport position.
    QPoint at(qreal x, qreal y) const
    {
        const QGraphicsItem *page = view->scene()->items(Qt::AscendingOrder).constFirst();
        return view->mapFromScene(page->mapToScene(QPointF(x, y)));
    }

    void drag(QPoint from, QPoint to)
    {
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, from);
        QTest::mouseMove(view->viewport(), (from + to) / 2);
        QTest::mouseMove(view->viewport(), to);
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, to);
    }

    QUndoStack *undo() const { return view->undoStack(); }

private Q_SLOTS:
    void initTestCase()
    {
        KLocalizedString::setApplicationDomain("kachet");
    }

    void init()
    {
        view = std::make_unique<PageView>();
        view->resize(800, 900);
        view->show();
        QVERIFY(QTest::qWaitForWindowExposed(view.get()));
        QString error;
        QVERIFY2(view->load(blankLetter(), &error), qPrintable(error));
        view->setZoom(1.0);
        view->activateWindow();
        view->setFocus();
    }

    void placeSignatureUndoRedo()
    {
        view->armImage(signature(), "sig");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(200, 300));
        QCOMPARE(view->overlays().size(), 1);
        QCOMPARE(undo()->count(), 1);
        undo()->undo();
        QCOMPARE(view->overlays().size(), 0);
        undo()->redo();
        QCOMPARE(view->overlays().size(), 1);
    }

    void dragIsOneUndoableMove()
    {
        view->armImage(signature(), "sig");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(200, 300));
        const QRectF start = view->overlays().constFirst().rect;
        drag(at(200, 300), at(260, 340));
        const QRectF moved = view->overlays().constFirst().rect;
        QVERIFY2(moved.topLeft() != start.topLeft(), "the drag should move the signature");
        QCOMPARE(undo()->count(), 2);
        QCOMPARE(undo()->undoText(), u"Move"_s);
        undo()->undo();
        QCOMPARE(view->overlays().constFirst().rect, start);
        undo()->redo();
        QCOMPARE(view->overlays().constFirst().rect, moved);
    }

    void resizeFromCorner()
    {
        view->armImage(signature(), "sig");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(200, 300));
        const QRectF start = view->overlays().constFirst().rect; // 144 x 48, selected
        drag(at(start.right() - 2, start.bottom() - 2), at(start.right() + 70, start.bottom() + 20));
        const QRectF bigger = view->overlays().constFirst().rect;
        QVERIFY2(bigger.width() > start.width() + 50, "the corner drag should resize");
        QCOMPARE(bigger.topLeft(), start.topLeft());
        QCOMPARE(undo()->undoText(), u"Resize"_s);
        undo()->undo();
        QCOMPARE(view->overlays().constFirst().rect, start);
    }

    void typedTextUndoesAsOneStep()
    {
        view->armText();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(100, 100));
        QTest::keyClicks(view->viewport(), u"Jane"_s);
        QCOMPARE(undo()->count(), 0); // still typing
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(400, 600)); // click away
        QCOMPARE(view->overlays().size(), 1);
        QCOMPARE(view->overlays().constFirst().text, u"Jane"_s);
        QCOMPARE(undo()->count(), 1);
        QCOMPARE(undo()->undoText(), u"Add Text"_s);
        undo()->undo();
        QCOMPARE(view->overlays().size(), 0);
        undo()->redo();
        QCOMPARE(view->overlays().constFirst().text, u"Jane"_s);
    }

    void emptyTextBoxLeavesNoUndoStep()
    {
        view->armText();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(100, 100));
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(400, 600));
        QCOMPARE(view->overlays().size(), 0);
        QCOMPARE(undo()->count(), 0);
    }

    void editingTextIsUndoable()
    {
        view->armText();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(100, 100));
        QTest::keyClicks(view->viewport(), u"Jane"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(400, 600));
        // Double-click to edit again, add a surname.
        const QRectF box = view->overlays().constFirst().rect;
        const QPoint centre = at(box.center().x(), box.center().y());
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, centre);
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, centre); // a real double-click ends with a release
        QTest::keyClick(view->viewport(), Qt::Key_End);
        QTest::keyClicks(view->viewport(), u" Doe"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(400, 600));
        QCOMPARE(view->overlays().constFirst().text, u"Jane Doe"_s);
        QCOMPARE(undo()->undoText(), u"Edit Text"_s);
        undo()->undo();
        QCOMPARE(view->overlays().constFirst().text, u"Jane"_s);
        undo()->redo();
        QCOMPARE(view->overlays().constFirst().text, u"Jane Doe"_s);
    }

    void removeAndUndo()
    {
        view->armImage(signature(), "sig");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(200, 300));
        QTest::keyClick(view->viewport(), Qt::Key_Delete);
        QCOMPARE(view->overlays().size(), 0);
        undo()->undo();
        QCOMPARE(view->overlays().size(), 1);
        undo()->redo();
        QCOMPARE(view->overlays().size(), 0);
    }

    void textSizeStepsMerge()
    {
        view->armText();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(100, 100));
        QTest::keyClicks(view->viewport(), u"Big"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(400, 600));
        const QRectF box = view->overlays().constFirst().rect;
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(box.center().x(), box.center().y())); // select
        view->changeSelectedTextSize(1);
        view->changeSelectedTextSize(1);
        view->changeSelectedTextSize(1);
        QCOMPARE(view->overlays().constFirst().fontSize, 14.0);
        QCOMPARE(undo()->count(), 2); // add text + one merged size change
        undo()->undo();
        QCOMPARE(view->overlays().constFirst().fontSize, 11.0);
    }

    void checkMarkLandsCentredAndUndoes()
    {
        view->armMark(u"✔"_s, u"Add Check Mark"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(150, 250));
        QCOMPARE(view->overlays().size(), 1);
        const Overlay mark = view->overlays().constFirst();
        QCOMPARE(mark.font, Overlay::Font::ZapfDingbats);
        QCOMPARE(mark.text, u"✔"_s);
        QVERIFY2(QLineF(mark.rect.center(), QPointF(150, 250)).length() < 1.5, "the mark should be centred on the click");
        QCOMPARE(undo()->undoText(), u"Add Check Mark"_s);
        undo()->undo();
        QCOMPARE(view->overlays().size(), 0);
    }

    void marksAreNotTypedInto()
    {
        view->armMark(u"✘"_s, u"Add X Mark"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(150, 250));
        const QPoint centre = at(150, 250);
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, centre);
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, centre);
        QTest::keyClicks(view->viewport(), u"abc"_s);
        QCOMPARE(view->overlays().constFirst().text, u"✘"_s);
    }

    void dateIsPlacedReadyAndEditable()
    {
        view->armStamp(u"12/01/2026"_s, u"Add Date"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(300, 400));
        QCOMPARE(view->overlays().size(), 1);
        const Overlay date = view->overlays().constFirst();
        QCOMPARE(date.text, u"12/01/2026"_s);
        QCOMPARE(date.font, Overlay::Font::Helvetica);
        QCOMPARE(undo()->undoText(), u"Add Date"_s);
        QCOMPARE(undo()->count(), 1);
        // Typing right after placing doesn't go into the date.
        QTest::keyClicks(view->viewport(), u"x"_s);
        QCOMPARE(view->overlays().constFirst().text, u"12/01/2026"_s);
        // Double-click to change it, like any text.
        const QPoint centre = at(date.rect.center().x(), date.rect.center().y());
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, centre);
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, centre);
        QTest::keyClick(view->viewport(), Qt::Key_End);
        QTest::keyClicks(view->viewport(), u" (signed)"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(400, 700));
        QCOMPARE(view->overlays().constFirst().text, u"12/01/2026 (signed)"_s);
        QCOMPARE(undo()->undoText(), u"Edit Text"_s);
    }

    void pointerShowsWhatYouCanDo()
    {
        auto pointerAt = [this](qreal x, qreal y) {
            QTest::mouseMove(view->viewport(), at(x, y));
            return view->viewport()->cursor().shape();
        };
        view->armStamp(u"12/01/2026"_s, u"Add Date"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(300, 400));
        view->armMark(u"✔"_s, u"Add Check Mark"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(150, 250));
        view->armImage(signature(), "sig");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(300, 600));
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(500, 100)); // deselect

        QRectF date, mark;
        for (const Overlay &o : view->overlays()) {
            if (o.kind == Overlay::Kind::Text)
                (o.font == Overlay::Font::ZapfDingbats ? mark : date) = o.rect;
        }
        QCOMPARE(pointerAt(date.center().x(), date.center().y()), Qt::SizeAllCursor);
        QCOMPARE(pointerAt(mark.center().x(), mark.center().y()), Qt::SizeAllCursor);
        QCOMPARE(pointerAt(300, 600), Qt::SizeAllCursor); // signature
        QCOMPARE(pointerAt(500, 700), Qt::ArrowCursor); // empty page

        // Double-click the date to edit it: an I-beam while typing, the move arrow after.
        const QPoint centre = at(date.center().x(), date.center().y());
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, centre);
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, centre);
        QCOMPARE(pointerAt(date.center().x(), date.center().y()), Qt::IBeamCursor);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(500, 700));
        QCOMPARE(pointerAt(date.center().x(), date.center().y()), Qt::SizeAllCursor);
    }

    void textColourRecolourSelectionAndNewBoxes()
    {
        const QColor blue(0x1a, 0x3d, 0x9c);
        view->armStamp(u"12/01/2026"_s, u"Add Date"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(300, 400)); // placed and selected
        view->armMark(u"✔"_s, u"Add Check Mark"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(150, 250)); // now the mark is selected
        QCOMPARE(view->overlays().at(0).color, QColor(Qt::black));

        view->setTextColor(blue); // recolours the selected mark only
        QCOMPARE(view->overlays().at(0).color, QColor(Qt::black)); // date
        QCOMPARE(view->overlays().at(1).color, blue); // mark
        QCOMPARE(undo()->undoText(), u"Change Text Colour"_s);
        undo()->undo();
        QCOMPARE(view->overlays().at(1).color, QColor(Qt::black));
        undo()->redo();
        QCOMPARE(view->overlays().at(1).color, blue);

        // New boxes come out in the current colour.
        view->armText();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(100, 100));
        QTest::keyClicks(view->viewport(), u"Jane"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(500, 700));
        QCOMPARE(view->overlays().at(2).color, blue);

        // Picking a colour with nothing selected adds no undo step.
        const int steps = undo()->count();
        view->setTextColor(Qt::black);
        QCOMPARE(undo()->count(), steps);
    }

    void oneWordColourUndoesWithTheEdit()
    {
        const QColor blue(0x1a, 0x3d, 0x9c);
        view->armText();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(100, 100));
        QTest::keyClicks(view->viewport(), u"Jane Doe"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(500, 700));

        // Edit again, select "Doe", let a menu take the keyboard, pick blue.
        const QRectF box = view->overlays().constFirst().rect;
        const QPoint centre = at(box.center().x(), box.center().y());
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, centre);
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, centre);
        QTest::keyClick(view->viewport(), Qt::Key_End);
        for (int i = 0; i < 3; ++i)
            QTest::keyClick(view->viewport(), Qt::Key_Left, Qt::ShiftModifier);
        QFocusEvent out(QEvent::FocusOut, Qt::PopupFocusReason);
        QApplication::sendEvent(view.get(), &out);
        view->setTextColor(blue);
        QFocusEvent in(QEvent::FocusIn, Qt::PopupFocusReason);
        QApplication::sendEvent(view.get(), &in);
        QCOMPARE(view->overlays().at(0).spans, QList<ColorSpan>({{5, 3, blue}}));

        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(500, 700)); // done editing
        QCOMPARE(undo()->undoText(), u"Edit Text"_s);
        undo()->undo();
        QVERIFY(view->overlays().at(0).spans.isEmpty());
        undo()->redo();
        QCOMPARE(view->overlays().at(0).spans, QList<ColorSpan>({{5, 3, blue}}));

        // Recolouring the whole box (selected, not typing) takes the words with it...
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, centre);
        view->setTextColor(Qt::darkGreen);
        QCOMPARE(view->overlays().at(0).color, QColor(Qt::darkGreen));
        QVERIFY(view->overlays().at(0).spans.isEmpty());
        // ...and undo brings the blue word back.
        undo()->undo();
        QCOMPARE(view->overlays().at(0).color, QColor(Qt::black));
        QCOMPARE(view->overlays().at(0).spans, QList<ColorSpan>({{5, 3, blue}}));
        view->setTextColor(Qt::black);
    }

    void droppedImagesLandWhereDropped()
    {
        QTemporaryDir dir;
        QImage photo(2400, 800, QImage::Format_RGB32); // bigger than any form needs
        photo.fill(Qt::darkBlue);
        const QString a = dir.filePath(u"a.png"_s);
        const QString b = dir.filePath(u"b.jpg"_s);
        QVERIFY(photo.save(a));
        QVERIFY(photo.save(b));

        auto drag = [&](const QStringList &files, QPoint where) {
            auto *mime = new QMimeData;
            QList<QUrl> urls;
            for (const QString &f : files)
                urls << QUrl::fromLocalFile(f);
            mime->setUrls(urls);
            QDragEnterEvent enter(where, Qt::CopyAction, mime, Qt::LeftButton, {});
            QApplication::sendEvent(view->viewport(), &enter);
            QDragMoveEvent move(where, Qt::CopyAction, mime, Qt::LeftButton, {});
            QApplication::sendEvent(view->viewport(), &move);
            const bool accepted = move.isAccepted();
            QDropEvent drop(where, Qt::CopyAction, mime, Qt::LeftButton, {});
            if (accepted)
                QApplication::sendEvent(view->viewport(), &drop);
            delete mime;
            return accepted;
        };

        QVERIFY(drag({a}, at(300, 400)));
        QCOMPARE(view->overlays().size(), 1);
        const Overlay placed = view->overlays().constFirst();
        QCOMPARE(placed.kind, Overlay::Kind::Image);
        QVERIFY(QLineF(placed.rect.center(), QPointF(300, 400)).length() < 1.5);
        QCOMPARE(placed.image.width(), 1200); // scaled down, like Add Image
        QCOMPARE(undo()->undoText(), u"Add Image"_s);
        undo()->undo();
        QCOMPARE(view->overlays().size(), 0);

        // Off the page: refused.
        QVERIFY(!drag({a}, QPoint(2, 2)));
        QCOMPARE(view->overlays().size(), 0);

        // Two at once: both, slightly cascaded.
        QVERIFY(drag({a, b}, at(300, 400)));
        QCOMPARE(view->overlays().size(), 2);
        QVERIFY(view->overlays().at(1).rect.topLeft() != view->overlays().at(0).rect.topLeft());

        // Something that isn't an image or PDF: refused.
        const QString text = dir.filePath(u"notes.txt"_s);
        QFile f(text);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("hello");
        f.close();
        QVERIFY(!drag({text}, at(300, 400)));
    }

    void droppedPdfAsksToBeOpened()
    {
        QSignalSpy spy(view.get(), &PageView::pdfDropped);
        auto *mime = new QMimeData;
        mime->setUrls({QUrl::fromLocalFile(u"/tmp/other form.pdf"_s)});
        QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, mime, Qt::LeftButton, {});
        QApplication::sendEvent(view->viewport(), &enter);
        QVERIFY(enter.isAccepted());
        QDragMoveEvent move(QPoint(5, 5), Qt::CopyAction, mime, Qt::LeftButton, {}); // off the page: fine for a PDF
        QApplication::sendEvent(view->viewport(), &move);
        QVERIFY(move.isAccepted());
        QDropEvent drop(QPoint(5, 5), Qt::CopyAction, mime, Qt::LeftButton, {});
        QApplication::sendEvent(view->viewport(), &drop);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), u"/tmp/other form.pdf"_s);
        QCOMPARE(view->overlays().size(), 0);
        delete mime;
    }

    void closingClearsHistory()
    {
        view->armImage(signature(), "sig");
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(200, 300));
        view->clear();
        QCOMPARE(undo()->count(), 0);
    }
};

QTEST_MAIN(UndoTest)
#include "undotest.moc"
