// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"
#include "pageview.h"

#include <KActionCollection>
#include <KLocalizedString>

#include <QGraphicsItem>
#include <QPainter>
#include <QPdfWriter>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

using namespace Qt::StringLiterals;

class MainWindowTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain("kachet");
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
};

QTEST_MAIN(MainWindowTest)
#include "mainwindowtest.moc"
