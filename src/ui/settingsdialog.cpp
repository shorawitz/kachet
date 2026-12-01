// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "settingsdialog.h"
#include "datestamp.h"
#include "digitalsigning.h"
#include "signdialog.h"
#include "kachetsettings.h"
#include "signaturelibrary.h"

#include <KColorButton>
#include <KLocalizedString>
#include <KMessageBox>

#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

SettingsDialog::SettingsDialog(SignatureLibrary &library, QWidget *parent)
    : KConfigDialog(parent, u"settings"_s, KachetSettings::self())
    , m_library(library)
{
    setFaceType(KPageDialog::List);
    addPage(fillingInPage(), i18n("Filling In"), u"insert-text"_s, i18n("New text, marks and dates"));
    addPage(signaturesPage(), i18n("Signatures"), u"document-sign"_s, i18n("Your signatures and how they are placed"));
    addPage(savingPage(), i18n("Saving"), u"document-save"_s, i18n("Filled-in copies"));
    addPage(signingPage(), i18n("Digital Signatures"), u"view-certificate-sign"_s, i18n("Certificates for signing digitally"));
}

QWidget *SettingsDialog::fillingInPage()
{
    auto *page = new QWidget(this);
    auto *form = new QFormLayout(page);

    auto *size = new QDoubleSpinBox(page);
    size->setObjectName(u"kcfg_TextSize"_s);
    size->setRange(4, 72);
    size->setSingleStep(0.5);
    size->setDecimals(1);
    size->setSuffix(i18nc("unit: points", " pt"));
    size->setToolTip(i18n("Most forms are printed in 10 to 12 point text"));
    form->addRow(i18n("Text size:"), size);

    auto *color = new KColorButton(page);
    color->setObjectName(u"kcfg_TextColor"_s);
    color->setToolTip(i18n("Also on the toolbar, as Text Colour"));
    form->addRow(i18n("Text colour:"), color);

    auto *date = new QComboBox(page);
    date->setObjectName(u"kcfg_DateFormat"_s);
    date->addItems({DateStamp::format(DateStamp::Style::Numeric), DateStamp::format(DateStamp::Style::Long), DateStamp::format(DateStamp::Style::Iso)});
    date->setToolTip(i18n("Today's date in each style; also under Insert > Date Format"));
    form->addRow(i18n("Today's date:"), date);
    return page;
}

QWidget *SettingsDialog::signaturesPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    auto *form = new QFormLayout;
    auto *width = new QDoubleSpinBox(page);
    width->setObjectName(u"kcfg_SignatureWidth"_s);
    width->setRange(0.5, 6);
    width->setSingleStep(0.25);
    width->setDecimals(2);
    width->setSuffix(i18nc("unit: inches", " in"));
    width->setToolTip(i18n("Drag a signature's corner to change its size on the page"));
    form->addRow(i18n("Width when placed:"), width);
    layout->addLayout(form);

    layout->addWidget(new QLabel(i18n("Your signatures:"), page));
    m_signatures = new QListWidget(page);
    m_signatures->setIconSize(QSize(180, 60));
    m_signatures->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(m_signatures);

    auto *buttons = new QHBoxLayout;
    auto *remove = new QPushButton(QIcon::fromTheme(u"edit-delete"_s), i18n("&Remove"), page);
    auto *folder = new QPushButton(QIcon::fromTheme(u"folder-open"_s), i18n("&Open Folder"), page);
    remove->setEnabled(false);
    buttons->addWidget(remove);
    buttons->addStretch();
    buttons->addWidget(folder);
    layout->addLayout(buttons);

    connect(m_signatures, &QListWidget::currentRowChanged, remove, [remove](int row) {
        remove->setEnabled(row >= 0);
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        QListWidgetItem *item = m_signatures->currentItem();
        if (!item)
            return;
        const QString name = item->text();
        if (KMessageBox::warningContinueCancel(this, i18n("Remove the signature “%1”? PDFs you already signed keep it.", name), i18n("Remove Signature"),
                                               KStandardGuiItem::remove())
            != KMessageBox::Continue)
            return;
        m_library.remove(name);
        refreshSignatures();
        Q_EMIT signaturesChanged();
    });
    connect(folder, &QPushButton::clicked, this, [this] {
        QDir().mkpath(m_library.directory());
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_library.directory()));
    });
    refreshSignatures();
    return page;
}

void SettingsDialog::refreshSignatures()
{
    m_signatures->clear();
    for (const SignatureLibrary::Entry &e : m_library.entries())
        new QListWidgetItem(QIcon(e.path), e.name, m_signatures);
}

QWidget *SettingsDialog::signingPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);

    layout->addWidget(new QLabel(i18n("Certificates you can sign with:"), page));
    m_certificates = new QListWidget(page);
    m_certificates->setSelectionMode(QAbstractItemView::NoSelection);
    layout->addWidget(m_certificates);
    auto *buttons = new QHBoxLayout;
    auto *create = new QPushButton(QIcon::fromTheme(u"view-certificate-add"_s), i18n("&Create Personal Certificate…"), page);
    create->setToolTip(i18n("A certificate for signing on this computer, stored with GnuPG"));
    connect(create, &QPushButton::clicked, this, [this] {
        if (!createPersonalCertificate(this).isEmpty())
            refreshCertificates();
    });
    auto *refresh = new QPushButton(QIcon::fromTheme(u"view-refresh"_s), i18n("&Refresh"), page);
    connect(refresh, &QPushButton::clicked, this, &SettingsDialog::refreshCertificates);
    buttons->addWidget(create);
    buttons->addStretch();
    buttons->addWidget(refresh);
    layout->addLayout(buttons);

    auto *form = new QFormLayout;
    auto *nss = new QLineEdit(page);
    nss->setObjectName(u"kcfg_NssDirectory"_s);
    nss->setPlaceholderText(QDir::homePath() + u"/.pki/nssdb"_s);
    auto *nssRow = new QHBoxLayout;
    nssRow->addWidget(nss);
    // Firefox keeps its own NSS store; certificates imported there can sign here too.
    QString firefox;
    const QStringList roots{QDir::homePath() + u"/.mozilla/firefox"_s, QDir::homePath() + u"/snap/firefox/common/.mozilla/firefox"_s};
    for (const QString &root : roots) {
        for (const QFileInfo &profile : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (firefox.isEmpty() && QFileInfo::exists(profile.filePath() + u"/cert9.db"_s))
                firefox = profile.filePath();
    }
    if (!firefox.isEmpty()) {
        auto *useFirefox = new QPushButton(QIcon::fromTheme(u"firefox"_s), i18n("Use Firefox's"), page);
        connect(useFirefox, &QPushButton::clicked, nss, [nss, firefox] {
            nss->setText(firefox);
        });
        nssRow->addWidget(useFirefox);
    }
    form->addRow(i18n("NSS certificate store:"), nssRow);
    layout->addLayout(form);
    auto *note = new QLabel(i18n("Certificates come from GnuPG (gpgsm) and from the NSS store above, which Okular and Firefox use too. A "
                                 "different NSS store is used after Kachet restarts."),
                            page);
    note->setWordWrap(true);
    layout->addWidget(note);
    refreshCertificates();
    return page;
}

void SettingsDialog::refreshCertificates()
{
    m_certificates->clear();
    const QList<DigitalSigning::Certificate> certificates = DigitalSigning::certificates();
    for (const DigitalSigning::Certificate &c : certificates) {
        const QString store = c.store == DigitalSigning::Store::NSS ? i18nc("certificate store", "NSS") : i18nc("certificate store", "GnuPG");
        new QListWidgetItem(QIcon::fromTheme(u"view-certificate"_s),
                            i18nc("certificate, its store, how long it's valid", "%1 (%2, valid until %3)", c.label(), store,
                                  QLocale().toString(c.validUntil.date(), QLocale::ShortFormat)),
                            m_certificates);
    }
    if (certificates.isEmpty())
        new QListWidgetItem(i18n("None yet. Create a personal certificate, or import one into GnuPG or the NSS store."), m_certificates);
}

QWidget *SettingsDialog::savingPage()
{
    auto *page = new QWidget(this);
    auto *form = new QFormLayout(page);
    auto *suffix = new QLineEdit(page);
    suffix->setObjectName(u"kcfg_CopySuffix"_s);
    form->addRow(i18n("Name filled-in copies:"), suffix);
    auto *example = new QLabel(page);
    example->setTextFormat(Qt::PlainText);
    auto update = [example](const QString &text) {
        example->setText(i18nc("example of a copy's file name", "form.pdf becomes form%1.pdf", text.trimmed()));
    };
    connect(suffix, &QLineEdit::textChanged, example, update);
    update(KachetSettings::copySuffix());
    form->addRow(QString(), example);
    return page;
}
