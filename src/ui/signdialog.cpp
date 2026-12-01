// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "signdialog.h"
#include "kachetsettings.h"
#include "signaturelibrary.h"

#include <KLocalizedString>
#include <KMessageBox>
#include <KUser>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>

using namespace Qt::StringLiterals;

SignDialog::SignDialog(const QList<DigitalSigning::Certificate> &certificates, SignatureLibrary &library, const QSizeF &box, const QString &suggestedPath,
                       QWidget *parent)
    : QDialog(parent)
    , m_certificates(certificates)
    , m_box(box)
    , m_certificate(new QComboBox(this))
    , m_password(new QLineEdit(this))
    , m_passwordLabel(new QLabel(i18n("Store password:"), this))
    , m_reason(new QComboBox(this))
    , m_location(new QLineEdit(this))
    , m_handwriting(new QComboBox(this))
    , m_preview(new QLabel(this))
    , m_output(new QLineEdit(suggestedPath, this))
    , m_buttons(new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this))
{
    setWindowTitle(i18n("Sign Digitally"));
    for (const DigitalSigning::Certificate &c : certificates) {
        const QString store = c.store == DigitalSigning::Store::NSS ? i18nc("certificate store", "NSS") : i18nc("certificate store", "GnuPG");
        m_certificate->addItem(QIcon::fromTheme(u"view-certificate"_s),
                               i18nc("certificate, its store, how long it's valid", "%1 (%2, valid until %3)", c.label(), store,
                                     QLocale().toString(c.validUntil.date(), QLocale::ShortFormat)));
    }
    m_password->setEchoMode(QLineEdit::Password);
    m_password->setToolTip(i18n("Only if your NSS certificate store has a password. GnuPG asks for its passphrase itself."));

    m_reason->setEditable(true);
    m_reason->addItems({QString(), i18n("I agree to this document"), i18n("I am the author of this document"), i18n("I have reviewed this document")});
    m_reason->setCurrentText(KachetSettings::signingReason());
    m_location->setText(KachetSettings::signingLocation());
    m_location->setPlaceholderText(i18n("Optional, for example a city"));

    m_handwriting->addItem(i18n("My name"), QString());
    for (const SignatureLibrary::Entry &e : library.entries())
        m_handwriting->addItem(QIcon(e.path), e.name, e.path);
    // The last choice ("name" for My name); the first time, a handwritten signature if
    // there is one.
    const QString remembered = KachetSettings::signingHandwriting();
    const int index = remembered == u"name"_s ? 0 : m_handwriting->findData(remembered);
    m_handwriting->setCurrentIndex(index > 0 || remembered == u"name"_s ? index : (m_handwriting->count() > 1 ? 1 : 0));

    m_preview->setFrameShape(QFrame::StyledPanel);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setMinimumHeight(90);
    m_preview->setStyleSheet(u"QLabel { background: white; }"_s);

    auto *browse = new QToolButton(this);
    browse->setIcon(QIcon::fromTheme(u"document-save-as"_s));
    browse->setToolTip(i18n("Choose where the signed copy goes"));
    connect(browse, &QToolButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, i18n("Save Signed Copy"), m_output->text(), i18n("PDF documents (*.pdf)"));
        if (!path.isEmpty())
            m_output->setText(path);
    });
    auto *outputRow = new QHBoxLayout;
    outputRow->addWidget(m_output);
    outputRow->addWidget(browse);

    signButton()->setText(i18n("&Sign"));
    signButton()->setIcon(QIcon::fromTheme(u"view-certificate-sign"_s));
    connect(m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *form = new QFormLayout;
    form->addRow(i18n("Certificate:"), m_certificate);
    form->addRow(m_passwordLabel, m_password);
    form->addRow(i18n("Reason:"), m_reason);
    form->addRow(i18n("Location:"), m_location);
    form->addRow(i18n("Show in the box:"), m_handwriting);
    form->addRow(m_preview);
    form->addRow(i18n("Save signed copy as:"), outputRow);
    auto *note = new QLabel(i18n("The signature covers the copy exactly as it is now. Any change to it later shows as a broken signature."), this);
    note->setWordWrap(true);
    QFont small = note->font();
    small.setPointSizeF(small.pointSizeF() * 0.9);
    note->setFont(small);
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(note);
    layout->addWidget(m_buttons);

    auto refresh = [this] {
        const bool nss = certificate().store == DigitalSigning::Store::NSS;
        m_password->setVisible(nss);
        m_passwordLabel->setVisible(nss);
        updatePreview();
    };
    connect(m_certificate, &QComboBox::currentIndexChanged, this, refresh);
    connect(m_handwriting, &QComboBox::currentIndexChanged, this, &SignDialog::updatePreview);
    connect(m_reason, &QComboBox::currentTextChanged, this, &SignDialog::updatePreview);
    connect(m_location, &QLineEdit::textChanged, this, &SignDialog::updatePreview);
    connect(m_output, &QLineEdit::textChanged, this, [this](const QString &path) {
        signButton()->setEnabled(!path.trimmed().isEmpty() && !m_certificates.isEmpty());
    });
    refresh();
    signButton()->setEnabled(!m_output->text().isEmpty() && !m_certificates.isEmpty());
    resize(520, sizeHint().height());
}

DigitalSigning::Certificate SignDialog::certificate() const
{
    return m_certificates.value(m_certificate->currentIndex());
}

QString SignDialog::password() const
{
    return m_password->text();
}

QString SignDialog::reason() const
{
    return m_reason->currentText().trimmed();
}

QString SignDialog::location() const
{
    return m_location->text().trimmed();
}

QString SignDialog::outputPath() const
{
    return m_output->text().trimmed();
}

QString SignDialog::handwritingPath() const
{
    return m_handwriting->currentData().toString();
}

QPushButton *SignDialog::signButton() const
{
    return m_buttons->button(QDialogButtonBox::Ok);
}

QImage SignDialog::appearance() const
{
    const QImage handwritten = handwritingPath().isEmpty() ? QImage() : QImage(handwritingPath());
    return DigitalSigning::appearance(handwritten, certificate().name, QDateTime::currentDateTime(), reason(), location(), m_box);
}

void SignDialog::updatePreview()
{
    const qreal scale = std::min(460.0 / m_box.width(), 120.0 / m_box.height());
    QPixmap shown = QPixmap::fromImage(appearance().scaled((m_box * scale).toSize() * devicePixelRatioF(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    shown.setDevicePixelRatio(devicePixelRatioF());
    m_preview->setPixmap(shown);
}

void SignDialog::accept()
{
    const QString path = outputPath();
    if (QFileInfo::exists(path)
        && KMessageBox::warningContinueCancel(this, i18n("“%1” already exists. Replace it with the signed copy?", QFileInfo(path).fileName()), QString(),
                                               KStandardGuiItem::overwrite())
            != KMessageBox::Continue)
        return;
    KachetSettings::setSigningReason(reason());
    KachetSettings::setSigningLocation(location());
    KachetSettings::setSigningHandwriting(handwritingPath().isEmpty() ? u"name"_s : handwritingPath());
    KachetSettings::self()->save();
    QDialog::accept();
}

QString createPersonalCertificate(QWidget *parent)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(i18n("Create Personal Certificate"));
    auto *name = new QLineEdit(KUser().property(KUser::FullName).toString(), &dialog);
    auto *email = new QLineEdit(&dialog);
    auto *organisation = new QLineEdit(&dialog);
    organisation->setPlaceholderText(i18n("Optional"));
    auto *protect = new QCheckBox(i18n("Protect it with a passphrase (asked for each time you sign)"), &dialog);
    protect->setChecked(true);
    auto *about = new QLabel(i18n("This makes a certificate for signing on this computer, stored with GnuPG. Signatures made with it are "
                                  "valid: anyone can see whether a document changed after you signed it. Other people's PDF readers show "
                                  "your identity as not verified, unless they choose to trust your certificate. For a verified identity, "
                                  "get a certificate from a certificate authority and import it."),
                             &dialog);
    about->setWordWrap(true);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(i18n("&Create"));
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto enable = [&] {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!name->text().trimmed().isEmpty() && email->text().contains(u'@'));
    };
    QObject::connect(name, &QLineEdit::textChanged, &dialog, enable);
    QObject::connect(email, &QLineEdit::textChanged, &dialog, enable);
    enable();
    auto *form = new QFormLayout;
    form->addRow(i18n("Name:"), name);
    form->addRow(i18n("Email:"), email);
    form->addRow(i18n("Organisation:"), organisation);
    form->addRow(QString(), protect);
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(about);
    layout->addLayout(form);
    layout->addWidget(buttons);
    dialog.resize(480, dialog.sizeHint().height());
    if (dialog.exec() != QDialog::Accepted)
        return {};

    QApplication::setOverrideCursor(Qt::WaitCursor);
    const DigitalSigning::Result made = DigitalSigning::createPersonalCertificate({name->text().trimmed(), email->text().trimmed(), organisation->text().trimmed(), protect->isChecked()});
    QApplication::restoreOverrideCursor();
    if (!made.ok) {
        KMessageBox::error(parent, i18n("Could not create the certificate: %1", made.error));
        return {};
    }
    return name->text().trimmed();
}
