// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"
#include "overlayreader.h"
#include "overlaywriter.h"
#include "pageview.h"
#include "signaturelibrary.h"

#include <KActionCollection>
#include <KActionMenu>
#include <KToolBarPopupAction>
#include <KConfigGroup>
#include <KLocalizedString>
#include <KSharedConfig>

#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QFile>
#include <QMimeData>
#include <QUrl>
#include <QMenu>
#include <QFileInfo>
#include <QGraphicsItem>
#include <QPainter>
#include <QPdfWriter>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFWriter.hh>

using namespace Qt::StringLiterals;

class MainWindowTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain("kachet");
        // Start from the defaults, whatever an earlier run left in the test config.
        KSharedConfig::openConfig()->group(u"General"_s).deleteEntry("TextColor");
        KSharedConfig::openConfig()->sync();
    }

    void ctrlZWhileTypingUndoesTheTyping()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"form.pdf"_s);
        {
            QPdfWriter writer(path);
            QPainter p(&writer);
        }
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(window.openFile(path));
        PageView *view = window.pageView();
        QTest::qWait(50);

        // A signature first, so the stack has something Ctrl+Z could wrongly undo.
        QImage sig(300, 100, QImage::Format_ARGB32);
        sig.fill(Qt::black);
        view->armImage(sig, "sig");
        const QGraphicsItem *page = view->scene()->items(Qt::AscendingOrder).constFirst();
        auto at = [&](qreal x, qreal y) { return view->mapFromScene(page->mapToScene(QPointF(x, y))); };
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(300, 400));
        QCOMPARE(view->undoStack()->count(), 1);

        view->armText();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(100, 100));
        QTest::keyClicks(view->viewport(), u"Jane"_s);
        QTest::keySequence(view->viewport(), QKeySequence::Undo);
        // The typing went back; the signature is still there.
        QCOMPARE(view->overlays().size(), 1);
        QCOMPARE(view->overlays().constFirst().kind, Overlay::Kind::Image);
        QCOMPARE(view->undoStack()->count(), 1);
        QVERIFY(view->undoStack()->canUndo());

        // Not typing: Ctrl+Z undoes the signature.
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(400, 700));
        QTest::keySequence(view->viewport(), QKeySequence::Undo);
        QCOMPARE(view->overlays().size(), 0);
        QVERIFY(window.actionCollection()->action(u"edit_redo"_s)->isEnabled());
    }

    void savedCopyOpensEditableAndSavesBackToItself()
    {
        QTemporaryDir dir;
        const QString form = dir.filePath(u"form.pdf"_s);
        {
            QPdfWriter writer(form);
            QPainter p(&writer);
            p.drawText(QPointF(100, 100), u"Name:"_s);
        }
        QFile f(form);
        QVERIFY(f.open(QIODevice::ReadOnly));
        Overlay name;
        name.text = u"Jane"_s;
        name.rect = QRectF(150, 60, 100, 14);
        Overlay tick;
        tick.text = u"✔"_s;
        tick.font = Overlay::Font::ZapfDingbats;
        tick.rect = QRectF(72, 98, 10, 12);
        const QString filled = dir.filePath(u"form-filled.pdf"_s);
        {
            QFile out(filled);
            QVERIFY(out.open(QIODevice::WriteOnly));
            out.write(OverlayWriter::write(f.readAll(), {name, tick}).pdf);
        }
        const qint64 firstSize = QFileInfo(filled).size();

        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(window.openFile(filled));
        PageView *view = window.pageView();
        QCOMPARE(view->overlays().size(), 2);
        QCOMPARE(view->overlays().at(0).text, u"Jane"_s);
        QCOMPARE(view->overlays().at(1).font, Overlay::Font::ZapfDingbats);
        QVERIFY(!window.isWindowModified());
        QCOMPARE(view->undoStack()->count(), 0);

        // Move the name and save: no dialog, it goes back into the same file.
        const QGraphicsItem *page = view->scene()->items(Qt::AscendingOrder).constFirst();
        auto at = [&](qreal x, qreal y) { return view->mapFromScene(page->mapToScene(QPointF(x, y))); };
        const QRectF box = view->overlays().at(0).rect;
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, at(box.center().x(), box.center().y()));
        QTest::mouseMove(view->viewport(), at(box.center().x() + 20, box.center().y() + 10));
        QTest::mouseMove(view->viewport(), at(box.center().x() + 40, box.center().y() + 20));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, at(box.center().x() + 40, box.center().y() + 20));
        QVERIFY(window.isWindowModified());
        window.actionCollection()->action(u"file_save"_s)->trigger();
        QVERIFY(!window.isWindowModified());
        QVERIFY(!QFileInfo::exists(dir.filePath(u"form-filled-filled.pdf"_s)));

        // Reopen: the moved name, still editable, and the file hasn't grown.
        QFile again(filled);
        QVERIFY(again.open(QIODevice::ReadOnly));
        const OverlayReader::Result r = OverlayReader::read(again.readAll());
        QVERIFY2(r.found, qPrintable(r.problem));
        QCOMPARE(r.overlays.size(), 2);
        QCOMPARE(r.overlays.at(0).rect.topLeft(), box.topLeft() + QPointF(40, 20));
        QVERIFY2(qAbs(QFileInfo(filled).size() - firstSize) < 64, "saving again shouldn't grow the file");
    }

    void colourOneWordFromTheRealMenu()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"form.pdf"_s);
        {
            QPdfWriter writer(path);
            QPainter p(&writer);
        }
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(window.openFile(path));
        PageView *view = window.pageView();
        const QGraphicsItem *page = view->scene()->items(Qt::AscendingOrder).constFirst();
        auto at = [&](qreal x, qreal y) { return view->mapFromScene(page->mapToScene(QPointF(x, y))); };

        view->armText();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(100, 100));
        QTest::keyClicks(view->viewport(), u"Jane Doe"_s);
        QTest::keyClick(view->viewport(), Qt::Key_Home);
        for (int i = 0; i < 4; ++i)
            QTest::keyClick(view->viewport(), Qt::Key_Right, Qt::ShiftModifier); // select "Jane"

        // Open Text Colour's menu for real and pick Blue with the keyboard.
        auto *colour = qobject_cast<KActionMenu *>(window.actionCollection()->action(u"text_color"_s));
        QMenu *menu = colour->menu();
        menu->popup(window.mapToGlobal(QPoint(200, 60)));
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        QTest::keyClick(menu, Qt::Key_Down);
        QTest::keyClick(menu, Qt::Key_Down);
        QTest::keyClick(menu, Qt::Key_Return);
        QTRY_VERIFY(!menu->isVisible());

        const QColor blue(0x1a, 0x3d, 0x9c);
        QList<Overlay> shown = view->overlays();
        QCOMPARE(shown.size(), 1);
        QCOMPARE(shown.at(0).text, u"Jane Doe"_s);
        QCOMPARE(shown.at(0).color, QColor(Qt::black));
        QCOMPARE(shown.at(0).spans, QList<ColorSpan>({{0, 4, blue}}));

        // Still typing, selection intact: typing replaces "Jane" (in blue).
        QTest::keyClicks(view->viewport(), u"Ann"_s);
        QCOMPARE(view->overlays().at(0).text, u"Ann Doe"_s);
        QCOMPARE(view->overlays().at(0).spans, QList<ColorSpan>({{0, 3, blue}}));

        colour->menu()->actions().at(0)->trigger(); // back to black for the other tests
    }

    void textColourIsRemembered()
    {
        {
            MainWindow window;
            QCOMPARE(window.pageView()->textColor(), QColor(Qt::black));
            auto *menu = qobject_cast<KActionMenu *>(window.actionCollection()->action(u"text_color"_s));
            QVERIFY(menu);
            QAction *blue = menu->menu()->actions().at(1);
            QCOMPARE(blue->text().remove(u'&'), u"Blue"_s);
            blue->trigger();
            QCOMPARE(window.pageView()->textColor(), QColor(0x1a, 0x3d, 0x9c));
            QVERIFY(blue->isChecked());
        }
        MainWindow again;
        QCOMPARE(again.pageView()->textColor(), QColor(0x1a, 0x3d, 0x9c));
        auto *menu = qobject_cast<KActionMenu *>(again.actionCollection()->action(u"text_color"_s));
        QVERIFY(menu->menu()->actions().at(1)->isChecked());
        menu->menu()->actions().at(0)->trigger(); // back to black for the other tests
        QCOMPARE(again.pageView()->textColor(), QColor(Qt::black));
    }

    void olderCopyOpensEditable()
    {
        // A copy saved before Kachet kept a record of what it added.
        QTemporaryDir dir;
        const QString form = dir.filePath(u"form.pdf"_s);
        {
            QPdfWriter writer(form);
            QPainter p(&writer);
            p.drawText(QPointF(100, 100), u"Date:"_s);
        }
        QFile f(form);
        QVERIFY(f.open(QIODevice::ReadOnly));
        Overlay date;
        date.text = u"12/01/2026"_s;
        date.rect = QRectF(150, 60, 0, 15.18);
        date.ascent = 1.08;
        date.lineHeight = 1.38;
        QPDF pdf;
        const QByteArray withRecord = OverlayWriter::write(f.readAll(), {date}).pdf;
        pdf.processMemoryFile("saved", withRecord.constData(), size_t(withRecord.size()));
        pdf.getRoot().removeKey("/KachetOverlays");
        QPDFWriter w(pdf, dir.filePath(u"older.pdf"_s).toLocal8Bit().constData());
        w.write();

        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(window.openFile(dir.filePath(u"older.pdf"_s)));
        const QList<Overlay> shown = window.pageView()->overlays();
        QCOMPARE(shown.size(), 1);
        QCOMPARE(shown.at(0).text, u"12/01/2026"_s);
        // The editor's box sits so its baseline is where the saved text's was.
        const qreal savedBaseline = 60 + 11 * 1.08;
        QVERIFY2(qAbs(shown.at(0).rect.top() + 11 * shown.at(0).ascent - savedBaseline) < 0.01, "baseline moved");
        QCOMPARE(shown.at(0).rect.left(), 150.0);
        QVERIFY(!window.isWindowModified());
    }

    void f9ShowsAndHidesThePagesPanel()
    {
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QAction *toggle = window.actionCollection()->action(u"show_pages"_s);
        QVERIFY(toggle);
        QCOMPARE(toggle->shortcut(), QKeySequence(Qt::Key_F9));
        auto *dock = window.findChild<QDockWidget *>(u"pagesPanel"_s);
        QVERIFY(dock);
        const bool shown = dock->isVisible();
        toggle->trigger();
        QCOMPARE(dock->isVisible(), !shown);
        toggle->trigger();
        QCOMPARE(dock->isVisible(), shown);
    }

    void droppingAPdfOnTheWindowOpensIt()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"dropped.pdf"_s);
        {
            QPdfWriter writer(path);
            QPainter p(&writer);
        }
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(window.acceptDrops());
        auto *mime = new QMimeData;
        mime->setUrls({QUrl::fromLocalFile(path)});
        QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, mime, Qt::LeftButton, {});
        QApplication::sendEvent(&window, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPoint(10, 10), Qt::CopyAction, mime, Qt::LeftButton, {});
        QApplication::sendEvent(&window, &drop);
        QCOMPARE(window.pageView()->pageCount(), 1);
        QVERIFY(window.windowTitle().contains(u"dropped.pdf"_s));
        delete mime;
    }

    void addSignatureArrowPicksAnotherOrMakesANewOne()
    {
        // Two signatures in the (test) library: a wide black one and a narrow blue one.
        QDir(SignatureLibrary::defaultDirectory()).removeRecursively();
        SignatureLibrary library;
        QImage wide(600, 200, QImage::Format_ARGB32);
        wide.fill(Qt::transparent);
        QPainter(&wide).fillRect(20, 90, 560, 14, Qt::black);
        QImage narrow(300, 200, QImage::Format_ARGB32);
        narrow.fill(Qt::transparent);
        QPainter(&narrow).fillRect(20, 60, 260, 60, Qt::blue);
        QVERIFY(!library.store(wide, u"DC Sig"_s).isEmpty());
        QVERIFY(!library.store(narrow, u"Initials"_s).isEmpty());

        QTemporaryDir dir;
        const QString path = dir.filePath(u"form.pdf"_s);
        {
            QPdfWriter writer(path);
            QPainter p(&writer);
        }
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(window.openFile(path));
        auto *sign = qobject_cast<KToolBarPopupAction *>(window.actionCollection()->action(u"add_signature"_s));
        QVERIFY(sign);
        Q_EMIT sign->popupMenu()->aboutToShow();
        QStringList items;
        for (QAction *a : sign->popupMenu()->actions())
            if (!a->isSeparator())
                items << a->text().remove(u'&');
        QCOMPARE(items, QStringList({u"DC Sig"_s, u"Initials"_s, u"Draw New Signature…"_s, u"New Signature from Image…"_s}));

        // Pick "Initials" and place it: the narrow one lands, the wide one didn't.
        sign->popupMenu()->actions().at(1)->trigger();
        PageView *view = window.pageView();
        const QGraphicsItem *page = view->scene()->items(Qt::AscendingOrder).constFirst();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(page->mapToScene(QPointF(200, 300))));
        QCOMPARE(view->overlays().size(), 1);
        const QSizeF placed = view->overlays().constFirst().rect.size();
        // Trimmed on storing: Initials is about 268 x 68 (a quarter as tall as wide), DC Sig
        // about 568 x 22.
        QVERIFY2(placed.height() > placed.width() * 0.15, "the narrow Initials should have been placed");
        // And it's now the one the button places.
        Q_EMIT sign->popupMenu()->aboutToShow();
        QVERIFY(sign->popupMenu()->actions().at(1)->isChecked());
        QDir(SignatureLibrary::defaultDirectory()).removeRecursively();
    }
};

QTEST_MAIN(MainWindowTest)
#include "mainwindowtest.moc"
