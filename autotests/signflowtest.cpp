// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Sign Digitally in the real window, with a certificate made for the test in a throwaway
// GnuPG home (the user's own keys are never touched).

#include "digitalsigning.h"
#include "formfields.h"
#include "formfixture.h"
#include "quietgnupg.h"
#include "kachetsettings.h"
#include "mainwindow.h"
#include "pageview.h"
#include "signdialog.h"

#include <KActionCollection>
#include <KLocalizedString>
#include <KMessageWidget>

#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QGraphicsScene>
#include <QLineEdit>
#include <QPainter>
#include <QPdfWriter>
#include <QProcess>
#include <QPushButton>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUndoStack>

#include <poppler-form.h>
#include <poppler-qt6.h>

using namespace Qt::StringLiterals;

namespace
{
QByteArray read(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

void write(const QString &path, const QByteArray &bytes)
{
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write(bytes);
}

QString letter(const QTemporaryDir &dir)
{
    const QString path = dir.filePath(u"agreement.pdf"_s);
    QPdfWriter writer(path);
    writer.setPageSize(QPageSize(QPageSize::Letter));
    writer.setResolution(72);
    QPainter p(&writer);
    p.drawText(QPointF(72, 72), u"Agreement"_s);
    return path;
}

// When the Sign Digitally dialog comes up: show the name in the box, save to `out`, sign.
void answerSignDialog(const QString &out)
{
    auto *timer = new QTimer;
    timer->setInterval(20);
    QObject::connect(timer, &QTimer::timeout, timer, [timer, out] {
        auto *dialog = qobject_cast<SignDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        timer->deleteLater();
        dialog->handwritingChoice()->setCurrentIndex(0); // "My name"
        dialog->outputEdit()->setText(out);
        dialog->signButton()->click();
    });
    timer->start();
}
} // namespace

class SignFlowTest : public QObject
{
    Q_OBJECT
private:
    QTemporaryDir m_home{QDir::tempPath() + u"/kachet-gnupg-XXXXXX"_s};

    static QPoint at(PageView *view, qreal x, qreal y)
    {
        const QGraphicsItem *page = view->scene()->items(Qt::AscendingOrder).constFirst();
        return view->mapFromScene(page->mapToScene(QPointF(x, y)));
    }

private Q_SLOTS:
    void initTestCase()
    {
        useQuietGnupgHome(m_home.path()); // never a dialog on the user's screen
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain("kachet");
        KachetSettings::self()->setDefaults();
        KachetSettings::self()->save();
        if (QStandardPaths::findExecutable(u"gpgsm"_s).isEmpty())
            QSKIP("gpgsm is not installed");
        const DigitalSigning::Result made = DigitalSigning::createPersonalCertificate({u"Kachet Test Signer"_s, u"signer@example.invalid"_s, {}, false});
        QVERIFY2(made.ok, qPrintable(made.error));
    }

    void cleanupTestCase()
    {
        stopQuietGnupgHome(m_home.path());
    }

    void clickGivesAStandardBoxOnThePage()
    {
        QTemporaryDir dir;
        PageView view;
        view.resize(800, 900);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QString error;
        QVERIFY(view.load(read(letter(dir)), &error));
        view.setZoom(1.0);
        QSignalSpy chosen(&view, &PageView::signatureBoxChosen);
        view.armSignatureBox();
        QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, at(&view, 600, 780)); // near the bottom right corner
        QCOMPARE(chosen.size(), 0); // placed, not signed yet
        QVERIFY(view.signatureBox());
        const QRectF box = view.signatureBox()->box();
        QCOMPARE(box.size(), PageView::standardSignatureBox());
        QVERIFY(box.right() <= 612 && box.bottom() <= 792); // kept on the page

        // A drag gives the box dragged, in place of the first.
        view.armSignatureBox();
        QTest::mousePress(view.viewport(), Qt::LeftButton, {}, at(&view, 100, 600));
        QTest::mouseMove(view.viewport(), at(&view, 200, 630));
        QTest::mouseMove(view.viewport(), at(&view, 320, 660));
        QTest::mouseRelease(view.viewport(), Qt::LeftButton, {}, at(&view, 320, 660));
        QCOMPARE(chosen.size(), 0);
        const QList<QGraphicsItem *> items = view.scene()->items();
        QCOMPARE(std::count_if(items.cbegin(), items.cend(), [](QGraphicsItem *i) { return i->type() == SignatureBoxItem::Type; }), 1);
        const QRectF dragged = view.signatureBox()->box();
        QVERIFY(qAbs(dragged.left() - 100) < 1 && qAbs(dragged.top() - 600) < 1 && qAbs(dragged.width() - 220) < 1 && qAbs(dragged.height() - 60) < 1);
        QVERIFY(view.overlays().isEmpty()); // a guide, not something saved
    }

    void theBoxMovesResizesAndSignsOnDoubleClick()
    {
        QTemporaryDir dir;
        PageView view;
        view.resize(800, 900);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QString error;
        QVERIFY(view.load(read(letter(dir)), &error));
        view.setZoom(1.0);
        QSignalSpy chosen(&view, &PageView::signatureBoxChosen);
        view.placeSignatureBox(0, QRectF(100, 600, 200, 60));
        const int undoSteps = view.undoStack()->count();

        // Dragged from the middle: it moves.
        QTest::mousePress(view.viewport(), Qt::LeftButton, {}, at(&view, 200, 630));
        QTest::mouseMove(view.viewport(), at(&view, 230, 610));
        QTest::mouseMove(view.viewport(), at(&view, 250, 590));
        QTest::mouseRelease(view.viewport(), Qt::LeftButton, {}, at(&view, 250, 590));
        QRectF box = view.signatureBox()->box();
        QVERIFY2(qAbs(box.left() - 150) < 1 && qAbs(box.top() - 560) < 1, qPrintable(u"%1,%2"_s.arg(box.left()).arg(box.top())));

        // Dragged by the corner: it resizes, to any shape.
        const QPointF corner = box.bottomRight() - QPointF(2, 2);
        QTest::mousePress(view.viewport(), Qt::LeftButton, {}, at(&view, corner.x(), corner.y()));
        QTest::mouseMove(view.viewport(), at(&view, corner.x() + 20, corner.y() + 10));
        QTest::mouseMove(view.viewport(), at(&view, corner.x() + 40, corner.y() + 30));
        QTest::mouseRelease(view.viewport(), Qt::LeftButton, {}, at(&view, corner.x() + 40, corner.y() + 30));
        box = view.signatureBox()->box();
        QCOMPARE(box.topLeft(), QPointF(150, 560));
        QVERIFY2(qAbs(box.width() - 240) < 1 && qAbs(box.height() - 90) < 1, qPrintable(u"%1x%2"_s.arg(box.width()).arg(box.height())));

        // Never off the page.
        view.signatureBox()->setPos(900, 900);
        QVERIFY(view.signatureBox()->box().right() <= 612 && view.signatureBox()->box().bottom() <= 792);
        view.signatureBox()->setPos(150, 560);
        QCOMPARE(view.undoStack()->count(), undoSteps); // nothing to undo: it isn't part of the document

        // A double-click signs there; the box stays until the signed copy opens.
        QTest::mouseDClick(view.viewport(), Qt::LeftButton, {}, at(&view, 200, 600));
        QTest::mouseRelease(view.viewport(), Qt::LeftButton, {}, at(&view, 200, 600)); // as a real double-click ends
        QTRY_COMPARE(chosen.size(), 1);
        QCOMPARE(chosen.at(0).at(0).toInt(), 0);
        QCOMPARE(chosen.at(0).at(1).toRectF(), view.signatureBox()->box());

        // After clicking elsewhere it still moves, and Delete still takes it away.
        QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, at(&view, 400, 200));
        QVERIFY(!view.signatureBox()->isSelected());
        QTest::mousePress(view.viewport(), Qt::LeftButton, {}, at(&view, 200, 600));
        QTest::mouseMove(view.viewport(), at(&view, 210, 600));
        QTest::mouseMove(view.viewport(), at(&view, 220, 600));
        QTest::mouseRelease(view.viewport(), Qt::LeftButton, {}, at(&view, 220, 600));
        QVERIFY2(qAbs(view.signatureBox()->box().left() - 170) < 1, qPrintable(QString::number(view.signatureBox()->box().left())));
        QVERIFY(view.signatureBox()->isSelected());
        view.signatureBox()->setPos(150, 560);

        // Arming again and clicking on the box: a new box, not mistaken for a form field.
        QVERIFY(!qgraphicsitem_cast<FormFieldItem *>(view.signatureBox()));
        QSignalSpy fieldChosen(&view, &PageView::signatureFieldChosen);
        view.armSignatureBox();
        QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, at(&view, 200, 600));
        QCOMPARE(fieldChosen.size(), 0);
        QVERIFY(view.signatureBox());
        view.signatureBox()->setPos(150, 560);
        view.signatureBox()->setSize(QSizeF(240, 90));

        // Enter does too; Delete takes it away.
        view.signatureBox()->setSelected(true);
        QTest::keyClick(view.viewport(), Qt::Key_Return);
        QCOMPARE(chosen.size(), 2);
        QTest::keyClick(view.viewport(), Qt::Key_Delete);
        QVERIFY(!view.signatureBox());
    }

    void signInABoxAndOpenTheSignedCopy()
    {
        QTemporaryDir dir;
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(window.openFile(letter(dir)));
        PageView *view = window.pageView();
        view->setZoom(1.0);

        // Something added first: it goes into the signed copy.
        view->armText();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(view, 100, 200));
        QTest::keyClicks(view->viewport(), u"Jane Example"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(view, 400, 400));

        const QString out = dir.filePath(u"agreement-signed.pdf"_s);
        answerSignDialog(out);
        window.actionCollection()->action(u"sign_digitally"_s)->trigger();
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, at(view, 72, 650));
        QTest::mouseMove(view->viewport(), at(view, 200, 680));
        QTest::mouseMove(view->viewport(), at(view, 270, 708));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, at(view, 270, 708));
        QVERIFY2(!QFile::exists(out), "placing the box shouldn't sign yet");
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, at(view, 150, 680));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, at(view, 150, 680)); // as a real double-click ends
        QTRY_VERIFY2(window.windowTitle().contains(u"agreement-signed.pdf"_s), "a double-click on the box signs there");

        // The window now shows the signed copy, checked.
        QVERIFY2(QFile::exists(out), "the signed copy should be written");
        QVERIFY(window.windowTitle().contains(u"agreement-signed.pdf"_s));
        auto *notice = window.findChild<KMessageWidget *>();
        QVERIFY2(notice->text().contains(u"Signed by Kachet Test Signer"_s) && notice->text().contains(u"valid"_s), qPrintable(notice->text()));
        QCOMPARE(notice->messageType(), KMessageWidget::Positive);
        QVERIFY(!window.isWindowModified());
        QVERIFY(window.pageView()->overlays().isEmpty()); // not lifted off: that would break it

        const QByteArray signedPdf = read(out);
        const QList<DigitalSigning::Signature> found = DigitalSigning::verify(signedPdf);
        QCOMPARE(found.size(), 1);
        QVERIFY(found.at(0).valid && found.at(0).wholeDocument);
        QVERIFY(Poppler::Document::loadFromData(signedPdf)->page(0)->text(QRectF()).contains(u"Jane Example"_s));
    }

    void cancellingLeavesTheBoxMovable()
    {
        QTemporaryDir dir;
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(window.openFile(letter(dir)));
        PageView *view = window.pageView();
        view->setZoom(1.0);
        window.actionCollection()->action(u"sign_digitally"_s)->trigger();
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, at(view, 72, 650));
        QTest::mouseMove(view->viewport(), at(view, 200, 680));
        QTest::mouseMove(view->viewport(), at(view, 270, 708));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, at(view, 270, 708));
        QVERIFY(view->signatureBox());

        // Double-click the box, then cancel the dialog.
        bool cancelled = false;
        auto *timer = new QTimer;
        timer->setInterval(20);
        QObject::connect(timer, &QTimer::timeout, timer, [timer, &cancelled] {
            if (auto *dialog = qobject_cast<SignDialog *>(QApplication::activeModalWidget())) {
                timer->deleteLater();
                dialog->reject();
                cancelled = true;
            }
        });
        timer->start();
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, at(view, 150, 680));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, at(view, 150, 680)); // as a real double-click ends
        QTRY_VERIFY(cancelled);
        QVERIFY(!view->scene()->mouseGrabberItem());
        QTRY_COMPARE(window.focusWidget(), view); // the page has the keyboard again

        // Clicking elsewhere lets go of it; it still moves, and Delete removes it.
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(view, 400, 200));
        QVERIFY(!view->signatureBox()->isSelected());
        QTest::mousePress(view->viewport(), Qt::LeftButton, {}, at(view, 150, 680));
        QTest::mouseMove(view->viewport(), at(view, 160, 680));
        QTest::mouseMove(view->viewport(), at(view, 170, 680));
        QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, at(view, 170, 680));
        // Moved right (the view may have re-fitted after the dialog, so not exactly 20 points).
        QVERIFY2(view->signatureBox()->box().left() > 85 && qAbs(view->signatureBox()->box().top() - 650) < 0.5, qPrintable(QString::number(view->signatureBox()->box().left())));
        QVERIFY(view->signatureBox()->isSelected());
        QTest::keyClick(window.focusWidget(), Qt::Key_Delete);
        QVERIFY(!view->signatureBox());
    }

    void signAFormsSignatureField()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"form.pdf"_s);
        write(path, makeFormPdf(0, true));
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(window.openFile(path));
        PageView *view = window.pageView();
        FormFieldItem *field = nullptr;
        for (FormFieldItem *f : view->formFields())
            if (f->kind() == FormFieldItem::Kind::Signature)
                field = f;
        QVERIFY(field);
        QVERIFY(!view->fieldsInTabOrder().contains(field)); // signed, not typed: not in the Tab order
        QVERIFY(window.findChild<KMessageWidget *>()->text().contains(u"Signature fields (in yellow)"_s));

        const QString out = dir.filePath(u"form-signed.pdf"_s);
        answerSignDialog(out);
        view->activateField(field); // a click on it does this
        const QList<DigitalSigning::Signature> found = DigitalSigning::verify(read(out));
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.at(0).field, u"signature"_s);
        QVERIFY(found.at(0).valid && found.at(0).wholeDocument);
        // The signed field is no longer offered for signing.
        for (FormFieldItem *f : window.pageView()->formFields())
            QVERIFY(f->kind() != FormFieldItem::Kind::Signature);
    }

    void savingChangesToASignedCopyKeepsItsSignature()
    {
        QTemporaryDir dir;
        DigitalSigning::Certificate cert;
        for (const DigitalSigning::Certificate &c : DigitalSigning::certificates())
            if (c.name == u"Kachet Test Signer"_s)
                cert = c;
        DigitalSigning::Request request;
        request.certificate = cert;
        request.box = QRectF(72, 650, 198, 58);
        request.pageSize = QSizeF(612, 792);
        const QString signedCopy = dir.filePath(u"signed.pdf"_s);
        QVERIFY(DigitalSigning::sign(read(letter(dir)), signedCopy, request).ok);

        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(window.openFile(signedCopy));
        auto *notice = window.findChild<KMessageWidget *>();
        QVERIFY2(notice->text().contains(u"stay valid"_s), qPrintable(notice->text()));
        PageView *view = window.pageView();
        view->setZoom(1.0);
        view->armText();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(view, 100, 200));
        QTest::keyClicks(view->viewport(), u"Received"_s);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at(view, 400, 400));
        QCOMPARE(view->overlays().size(), 1);

        // Saving asks nothing: nothing is going to break.
        bool asked = false;
        QTimer watch;
        connect(&watch, &QTimer::timeout, this, [&asked] {
            if (QWidget *dialog = QApplication::activeModalWidget()) {
                asked = true;
                dialog->close();
            }
        });
        watch.start(50);
        const QString saved = dir.filePath(u"signed-received.pdf"_s);
        QVERIFY(window.saveTo(saved));
        watch.stop();
        QVERIFY2(!asked, "saving a signed copy shouldn't need a warning");

        const QByteArray bytes = read(saved);
        QVERIFY(bytes.startsWith(read(signedCopy)));
        const QList<DigitalSigning::Signature> found = DigitalSigning::verify(bytes);
        QCOMPARE(found.size(), 1);
        QVERIFY(found.at(0).valid && !found.at(0).changed && !found.at(0).wholeDocument);
        QVERIFY(Poppler::Document::loadFromData(bytes)->page(0)->text(QRectF()).contains(u"Received"_s));

        // Opened again: valid for what was signed, with more added since.
        MainWindow again;
        QVERIFY(again.openFile(saved));
        auto *againNotice = again.findChild<KMessageWidget *>();
        QCOMPARE(againNotice->messageType(), KMessageWidget::Warning);
        QVERIFY2(againNotice->text().contains(u"more was added"_s), qPrintable(againNotice->text()));
    }

    void aChangedSignedFileSaysSo()
    {
        QTemporaryDir dir;
        DigitalSigning::Certificate cert;
        for (const DigitalSigning::Certificate &c : DigitalSigning::certificates())
            if (c.name == u"Kachet Test Signer"_s)
                cert = c;
        DigitalSigning::Request request;
        request.certificate = cert;
        request.box = QRectF(72, 650, 198, 58);
        request.pageSize = QSizeF(612, 792);
        const QString good = dir.filePath(u"good.pdf"_s);
        QVERIFY(DigitalSigning::sign(read(letter(dir)), good, request).ok);
        QByteArray bytes = read(good);
        bytes[7] = bytes[7] == '4' ? '3' : '4';
        const QString changed = dir.filePath(u"changed.pdf"_s);
        write(changed, bytes);

        MainWindow window;
        QVERIFY(window.openFile(changed));
        auto *notice = window.findChild<KMessageWidget *>();
        QCOMPARE(notice->messageType(), KMessageWidget::Error);
        QVERIFY2(notice->text().contains(u"broken"_s), qPrintable(notice->text()));
    }
};

QTEST_MAIN(SignFlowTest)
#include "signflowtest.moc"
