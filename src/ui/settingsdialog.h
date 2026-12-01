// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <KConfigDialog>

class QLabel;
class QLineEdit;
class QListWidget;
class SignatureLibrary;

// Settings > Configure Kachet: Filling In, Signatures and Saving pages.
//
// The options are KachetSettings entries the dialog manages by itself (widgets named
// kcfg_<Entry>). The signature list is managed directly: removing one takes effect at once.
class SettingsDialog : public KConfigDialog
{
    Q_OBJECT

public:
    SettingsDialog(SignatureLibrary &library, QWidget *parent);

Q_SIGNALS:
    // A signature was removed from the library.
    void signaturesChanged();

private:
    QWidget *fillingInPage();
    QWidget *signaturesPage();
    QWidget *savingPage();
    QWidget *signingPage();
    void refreshCertificates();
    void refreshSignatures();

    SignatureLibrary &m_library;
    QListWidget *m_signatures = nullptr;
    QListWidget *m_certificates = nullptr;
};
