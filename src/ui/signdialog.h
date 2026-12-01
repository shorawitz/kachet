// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "digitalsigning.h"

#include <QDialog>

class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class SignatureLibrary;

// Sign Digitally: the certificate, reason, location, what the box shows, and where the
// signed copy goes.
class SignDialog : public QDialog
{
    Q_OBJECT
public:
    SignDialog(const QList<DigitalSigning::Certificate> &certificates, SignatureLibrary &library, const QSizeF &box, const QString &suggestedPath,
               QWidget *parent = nullptr);

    DigitalSigning::Certificate certificate() const;
    QString password() const;
    QString reason() const;
    QString location() const;
    QString outputPath() const;
    // The handwritten signature chosen to show in the box; empty: show the name.
    QString handwritingPath() const;
    // What the box will look like.
    QImage appearance() const;

    QComboBox *certificateChoice() const { return m_certificate; }
    QComboBox *handwritingChoice() const { return m_handwriting; }
    QLineEdit *outputEdit() const { return m_output; }
    QPushButton *signButton() const;

    void accept() override;

private:
    void updatePreview();

    QList<DigitalSigning::Certificate> m_certificates;
    QSizeF m_box;
    QComboBox *m_certificate;
    QLineEdit *m_password;
    QLabel *m_passwordLabel;
    QComboBox *m_reason;
    QLineEdit *m_location;
    QComboBox *m_handwriting;
    QLabel *m_preview;
    QLineEdit *m_output;
    QDialogButtonBox *m_buttons;
};

// Create Personal Certificate: name, email, organisation, and whether to protect the key
// with a passphrase. Returns the new certificate's name on success, empty otherwise.
QString createPersonalCertificate(QWidget *parent);
