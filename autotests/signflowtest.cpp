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
        QProcess::execute(u"gpgconf"_s, {u"--homedir"_s, m_home.path(), u"--kill"_s, u"all"_s});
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
        QCOMPARE(chosen.size(), 1);
        const QRectF box = chosen.at(0).at(1).toRectF();
        QCOMPARE(box.size(), PageView::standardSignatureBox());
        QVERIFY(box.right() <= 612 && box.bottom() <= 792); // kept on the page

        // A drag gives the box dragged.
        view.armSignatureBox();
        QTest::mousePress(view.viewport(), Qt::LeftButton, {}, at(&view, 100, 600));
        QTest::mouseMove(view.viewport(), at(&view, 200, 630));
        QTest::mouseMove(view.viewport(), at(&view, 320, 660));
        QTest::mouseRelease(view.viewport(), Qt::LeftButton, {}, at(&view, 320, 660));
        QCOMPARE(chosen.size(), 2);
        const QRectF dragged = chosen.at(1).at(1).toRectF();
        QVERIFY(qAbs(dragged.left() - 100) < 1 && qAbs(dragged.top() - 600) < 1 && qAbs(dragged.width() - 220) < 1 && qAbs(dragged.height() - 60) < 1);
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
