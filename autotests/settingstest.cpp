// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "kachetsettings.h"
#include "mainwindow.h"
#include "pageview.h"
#include "quietgnupg.h"
#include "settingsdialog.h"
#include "signaturelibrary.h"

#include <KActionCollection>
#include <KColorButton>
#include <KLocalizedString>
#include <KSelectAction>

#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPdfWriter>
#include <QPushButton>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUndoStack>

using namespace Qt::StringLiterals;

namespace
{
template<typename T>
T *field(QWidget *dialog, const char *entry)
{
    return dialog->findChild<T *>(QString::fromLatin1("kcfg_") + QLatin1String(entry));
}

void clickOk(KConfigDialog *dialog)
{
    dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
}

// Answers the next message box with its accepting button (Continue, Yes or OK, whichever
// it uses), checking until it appears.
void confirmNextMessageBox()
{
    auto *timer = new QTimer;
    timer->setInterval(10);
    QObject::connect(timer, &QTimer::timeout, timer, [timer] {
        auto *box = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        auto *buttons = box ? box->findChild<QDialogButtonBox *>() : nullptr;
        if (!buttons)
            return;
        for (QAbstractButton *b : buttons->buttons()) {
            const QDialogButtonBox::ButtonRole role = buttons->buttonRole(b);
            if (role == QDialogButtonBox::AcceptRole || role == QDialogButtonBox::YesRole) {
                timer->deleteLater();
                b->click();
                return;
            }
        }
    });
    timer->start();
}

QString blankPdf(const QTemporaryDir &dir)
{
    const QString path = dir.filePath(u"form.pdf"_s);
    QPdfWriter writer(path);
    QPainter p(&writer);
    return path;
}
} // namespace

class SettingsTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_home;

private Q_SLOTS:
    void initTestCase()
    {
        // The settings dialog lists the signing certificates: from a throwaway store,
        // never the user's.
        useQuietGnupgHome(m_home.path());
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain("kachet");
    }

    void cleanupTestCase()
    {
        stopQuietGnupgHome(m_home.path());
    }

    void init()
    {
        KachetSettings::self()->setDefaults();
        KachetSettings::self()->save();
    }

    void dialogChangesWhatNewThingsLookLike()
    {
        QTemporaryDir dir;
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(window.openFile(blankPdf(dir)));
        QCOMPARE(window.suggestedSavePath(), dir.filePath(u"form-filled.pdf"_s));

        window.actionCollection()->action(u"options_configure"_s)->trigger();
        auto *dialog = window.findChild<SettingsDialog *>();
        QVERIFY(dialog);
        QCOMPARE(field<QDoubleSpinBox>(dialog, "TextSize")->value(), 11.0);
        field<QDoubleSpinBox>(dialog, "TextSize")->setValue(14);
        field<QDoubleSpinBox>(dialog, "SignatureWidth")->setValue(1.5);
        field<QComboBox>(dialog, "DateFormat")->setCurrentIndex(2);
        field<KColorButton>(dialog, "TextColor")->setColor(Qt::darkRed);
        field<QLineEdit>(dialog, "CopySuffix")->setText(u"-signed"_s);
        clickOk(dialog);

        QCOMPARE(KachetSettings::textSize(), 14.0);
        QCOMPARE(window.pageView()->textSize(), 14.0);
        QCOMPARE(window.pageView()->textColor(), QColor(Qt::darkRed));
        QCOMPARE(qobject_cast<KSelectAction *>(window.actionCollection()->action(u"date_format"_s))->currentItem(), 2);
        QCOMPARE(window.suggestedSavePath(), dir.filePath(u"form-signed.pdf"_s));

        // A signature placed now is 1.5 inches wide.
        PageView *view = window.pageView();
        QImage sig(300, 100, QImage::Format_ARGB32);
        sig.fill(Qt::black);
        view->armImage(sig, "sig");
        const QGraphicsItem *page = view->scene()->items(Qt::AscendingOrder).constFirst();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(page->mapToScene(QPointF(200, 300))));
        QCOMPARE(view->overlays().constFirst().rect.width(), 108.0);
    }

    void applyingSettingsWhileTypingLeavesTheWordsAlone()
    {
        QTemporaryDir dir;
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(window.openFile(blankPdf(dir)));
        PageView *view = window.pageView();
        const QGraphicsItem *page = view->scene()->items(Qt::AscendingOrder).constFirst();
        view->armText();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->mapFromScene(page->mapToScene(QPointF(100, 100))));
        QTest::keyClicks(view->viewport(), u"Jane"_s);
        QTest::keyClick(view->viewport(), Qt::Key_Home);
        QTest::keyClick(view->viewport(), Qt::Key_End, Qt::ShiftModifier); // "Jane" selected

        window.actionCollection()->action(u"options_configure"_s)->trigger();
        auto *dialog = window.findChild<SettingsDialog *>();
        field<KColorButton>(dialog, "TextColor")->setColor(Qt::red);
        clickOk(dialog);

        QCOMPARE(view->textColor(), QColor(Qt::red)); // for new text
        const Overlay jane = view->overlays().constFirst();
        QCOMPARE(jane.color, QColor(Qt::black)); // what's there is untouched
        QVERIFY(jane.spans.isEmpty());
    }

    void theMenusAndTheDialogAgree()
    {
        MainWindow window;
        auto *dateFormat = qobject_cast<KSelectAction *>(window.actionCollection()->action(u"date_format"_s));
        dateFormat->setCurrentItem(1);
        Q_EMIT dateFormat->indexTriggered(1);
        QCOMPARE(KachetSettings::dateFormat(), 1);
        window.actionCollection()->action(u"options_configure"_s)->trigger();
        auto *dialog = window.findChild<SettingsDialog *>();
        QCOMPARE(field<QComboBox>(dialog, "DateFormat")->currentIndex(), 1);
    }

    void removingASignature()
    {
        QTemporaryDir dir;
        SignatureLibrary library(dir.path());
        QImage ink(300, 100, QImage::Format_ARGB32);
        ink.fill(Qt::transparent);
        QPainter(&ink).fillRect(20, 40, 260, 10, Qt::black);
        QVERIFY(!library.store(ink, u"Initials"_s).isEmpty());
        QVERIFY(!library.store(ink, u"Signature"_s).isEmpty());

        SettingsDialog dialog(library, nullptr);
        QSignalSpy changed(&dialog, &SettingsDialog::signaturesChanged);
        auto *list = dialog.findChild<QListWidget *>();
        QCOMPARE(list->count(), 2);
        list->setCurrentRow(0); // Initials (sorted by name)
        QPushButton *remove = nullptr;
        for (QPushButton *b : dialog.findChildren<QPushButton *>())
            if (b->text().remove(u'&') == u"Remove"_s)
                remove = b;
        QVERIFY(remove && remove->isEnabled());
        confirmNextMessageBox();
        remove->click();
        QCOMPARE(changed.size(), 1);
        QCOMPARE(list->count(), 1);
        QCOMPARE(library.entries().size(), 1);
        QCOMPARE(library.entries().constFirst().name, u"Signature"_s);
    }
};

QTEST_MAIN(SettingsTest)
#include "settingstest.moc"
