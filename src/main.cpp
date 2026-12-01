// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QIcon>

#include <KAboutData>
#include <KLocalizedString>

using namespace Qt::StringLiterals;

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    KLocalizedString::setApplicationDomain("kachet");

    KAboutData about(u"kachet"_s,
                     i18n("Kachet"),
                     QStringLiteral(KACHET_VERSION),
                     i18n("Fill in and sign PDF forms without making them bigger"),
                     KAboutLicense::GPL_V3,
                     i18n("© 2026 David Christensen"));
    about.setDesktopFileName(u"io.github.shorawitz.Kachet"_s);
    KAboutData::setApplicationData(about);
    QApplication::setWindowIcon(QIcon::fromTheme(u"io.github.shorawitz.Kachet"_s, QIcon(u":/icons/kachet.svg"_s)));

    QCommandLineParser parser;
    about.setupCommandLine(&parser);
    parser.addPositionalArgument(u"file"_s, i18n("PDF to open"), u"[file]"_s);
    // Developer aid: render the window off-screen and save it as a PNG, then quit.
    const QCommandLineOption grabOption(u"grab"_s, i18n("Save a screenshot of the window to <file> and quit."), u"file"_s);
    parser.addOption(grabOption);
    parser.process(app);
    about.processCommandLine(&parser);

    auto *window = new MainWindow;
    if (!parser.positionalArguments().isEmpty())
        window->openFile(parser.positionalArguments().constFirst());
    window->show();

    if (parser.isSet(grabOption)) {
        window->resize(1000, 800);
        // Let the layout settle and the pages re-render at the fitted zoom.
        QElapsedTimer settle;
        settle.start();
        while (settle.elapsed() < 400)
            QApplication::processEvents(QEventLoop::AllEvents, 50);
        window->grab().save(parser.value(grabOption));
        return 0;
    }
    return app.exec();
}
