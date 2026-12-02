// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"

#include <KAboutData>
#include <KLocalizedString>

#include <QAction>
#include <QFile>
#include <QMenuBar>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <clocale>

using namespace Qt::StringLiterals;

// A made-up translation, compiled the way the build compiles po/<language>/kachet.po,
// proves Kachet picks one up: text from the code, and a menu title from kachetui.rc.
class TranslationTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

private Q_SLOTS:
    void initTestCase()
    {
        if (QStandardPaths::findExecutable(u"msgfmt"_s).isEmpty())
            QSKIP("msgfmt is not installed");
        // GNU gettext turns translations off in the C locale, for every program.
        const QByteArray messagesLocale = setlocale(LC_MESSAGES, nullptr);
        if (messagesLocale == "C" || messagesLocale.startsWith("C.") || messagesLocale == "POSIX")
            QSKIP("translations are off in the C locale: run with a real one, such as en_US.UTF-8");
        QStandardPaths::setTestModeEnabled(true);

        // Esperanto, with two strings "translated" so they're easy to spot.
        const QString po = m_dir.filePath(u"kachet.po"_s);
        QFile file(po);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("msgid \"\"\n"
                   "msgstr \"\"\n"
                   "\"Content-Type: text/plain; charset=UTF-8\\n\"\n"
                   "\"Plural-Forms: nplurals=2; plural=n != 1;\\n\"\n"
                   "\n"
                   "msgid \"Add &Text\"\n"
                   "msgstr \"Aldoni &Tekston\"\n"
                   "\n"
                   "msgid \"&Insert\"\n"
                   "msgstr \"&Enmeti\"\n");
        file.close();
        const QString messages = m_dir.filePath(u"locale/eo/LC_MESSAGES"_s);
        QVERIFY(QDir().mkpath(messages));
        QCOMPARE(QProcess::execute(u"msgfmt"_s, {u"-o"_s, messages + u"/kachet.mo"_s, po}), 0);

        KLocalizedString::addDomainLocaleDir("kachet", m_dir.filePath(u"locale"_s));
        KLocalizedString::setLanguages({u"eo"_s});
        KLocalizedString::setApplicationDomain("kachet");
        KAboutData about(u"kachet"_s, u"Kachet"_s, u"0"_s);
        KAboutData::setApplicationData(about);
    }

    void textFromTheCode()
    {
        QCOMPARE(i18n("Add &Text"), u"Aldoni &Tekston"_s);
        // Strings without a translation stay as written.
        QCOMPARE(i18n("Add &Today's Date"), u"Add &Today's Date"_s);
    }

    void menuTitleFromTheMenuFile()
    {
        MainWindow window;
        QStringList titles;
        for (const QAction *menu : window.menuBar()->actions())
            titles << menu->text();
        QVERIFY2(titles.contains(u"&Enmeti"_s), qPrintable(titles.join(u", "_s)));
    }
};

QTEST_MAIN(TranslationTest)
#include "translationtest.moc"
