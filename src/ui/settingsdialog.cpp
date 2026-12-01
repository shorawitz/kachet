// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "settingsdialog.h"
#include "datestamp.h"
#include "kachetsettings.h"
#include "signaturelibrary.h"

#include <KColorButton>
#include <KLocalizedString>
#include <KMessageBox>

#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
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
