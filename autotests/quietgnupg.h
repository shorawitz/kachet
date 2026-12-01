// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// A throwaway GnuPG home for tests that can never put a dialog on the user's screen:
// the agent's passphrase/trust dialog (pinentry) is replaced by one that just fails,
// it may not ask to trust certificates, and the test process doesn't pass the display
// on. The test certificates have no passphrase, so nothing needs a dialog anyway; this
// makes sure a surprise prompt fails the test instead of grabbing the keyboard.

#include <QByteArray>
#include <QFile>
#include <QString>

inline void useQuietGnupgHome(const QString &home)
{
    QFile::setPermissions(home, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QFile agent(home + QStringLiteral("/gpg-agent.conf"));
    if (agent.open(QIODevice::WriteOnly))
        agent.write("pinentry-program /bin/false\nno-allow-mark-trusted\nallow-loopback-pinentry\n");
    QFile gpgsm(home + QStringLiteral("/gpgsm.conf"));
    if (gpgsm.open(QIODevice::WriteOnly))
        gpgsm.write("disable-crl-checks\n");
    qputenv("GNUPGHOME", home.toLocal8Bit());
    qunsetenv("DISPLAY");
    qunsetenv("WAYLAND_DISPLAY");
    qunsetenv("GPG_TTY");
}
