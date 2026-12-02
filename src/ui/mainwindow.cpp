// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"
#include "datestamp.h"
#include "kachetsettings.h"
#include "overlayreader.h"
#include "overlaywriter.h"
#include "pageview.h"
#include "pdfinspector.h"
#include "formfields.h"
#include "settingsdialog.h"
#include "signdialog.h"
#include "printing.h"
#include "signaturepad.h"
#include "thumbnailpanel.h"

#include <algorithm>

#include <KActionCollection>
#include <KActionMenu>
#include <KConfigGroup>
#include <KFormat>
#include <KLocalizedString>
#include <KMessageBox>
#include <KMessageWidget>
#include <KRecentFilesAction>
#include <KSelectAction>
#include <KToolBarPopupAction>
#include <KSharedConfig>
#include <KStandardAction>

#include <poppler-form.h>

#include <QActionGroup>
#include <QApplication>
#include <QColorDialog>
#include <QCryptographicHash>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPrintDialog>
#include <QPrintPreviewDialog>
#include <QPrinter>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QInputDialog>
#include <QLabel>
#include <QSaveFile>
#include <QScrollBar>
#include <QStatusBar>
#include <QTimer>
#include <QUndoStack>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace
{
QString imageFilter()
{
    return i18n("Images (*.png *.jpg *.jpeg *.webp *.bmp *.tif *.tiff)");
}

// Ballpoint blue: reads as signed in ink, and prints dark enough on any printer.
const QColor InkBlue(0x1a, 0x3d, 0x9c);

QIcon swatch(const QColor &color)
{
    QIcon icon;
    for (int size : {16, 22, 32}) {
        QPixmap pm(size, size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(0, 0, 0, 90), 1));
        p.setBrush(color);
        const qreal m = size * 0.15;
        p.drawRoundedRect(QRectF(m, m, size - 2 * m, size - 2 * m), size * 0.15, size * 0.15);
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

QByteArray keyFor(const QString &path)
{
    // Same file content = same key, so a signature placed five times is stored once.
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha1);
}
} // namespace

MainWindow::MainWindow(QWidget *parent)
    : KXmlGuiWindow(parent)
{
    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_notice = new KMessageWidget(central);
    m_notice->setWordWrap(true);
    m_notice->setCloseButtonVisible(true);
    m_notice->hide();
    layout->addWidget(m_notice);
    // What a form field wants, while what's typed in it doesn't fit.
    m_fieldNotice = new KMessageWidget(central);
    m_fieldNotice->setMessageType(KMessageWidget::Error);
    m_fieldNotice->setWordWrap(true);
    m_fieldNotice->setCloseButtonVisible(false);
    m_fieldNotice->hide();
    layout->addWidget(m_fieldNotice);
    m_view = new PageView(central);
    layout->addWidget(m_view);
    setCentralWidget(central);

    // The Pages panel, on the left like a file manager's places; F9 shows and hides it.
    auto *pages = new QDockWidget(i18n("Pages"), this);
    pages->setObjectName(u"pagesPanel"_s);
    pages->setWidget(new ThumbnailPanel(m_view, pages));
    pages->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
    addDockWidget(Qt::LeftDockWidgetArea, pages);
    QAction *showPages = pages->toggleViewAction();
    showPages->setText(i18n("Show &Pages Panel"));
    showPages->setIcon(QIcon::fromTheme(u"view-preview"_s));
    actionCollection()->addAction(u"show_pages"_s, showPages);
    actionCollection()->setDefaultShortcut(showPages, QKeySequence(Qt::Key_F9));

    m_zoomLabel = new QLabel(this);
    statusBar()->addPermanentWidget(m_zoomLabel);
    connect(m_view, &PageView::modified, this, [this] {
        setModified(true);
        updateActions();
    });
    connect(m_view, &PageView::fieldProblem, this, [this](const QString &problem) {
        if (problem.isEmpty()) {
            m_fieldNotice->hide();
            return;
        }
        m_fieldNotice->setText(problem + u' ' + i18n("Esc puts back what was there."));
        m_fieldNotice->show();
    });
    connect(m_view, &PageView::signatureBoxPlaced, this, [this] {
        statusBar()->showMessage(i18n("Move or resize the box, then double-click it (or press Enter) to sign. Delete removes it."), 15000);
    });
    connect(m_view, &PageView::signatureBoxChosen, this, [this](int page, const QRectF &box) {
        signAt(page, box, QString());
    });
    connect(m_view, &PageView::signatureFieldChosen, this, [this](FormFieldItem *field) {
        signAt(field->page(), field->mapRectToParent(field->boundingRect()), field->field()->fullyQualifiedName());
    });
    connect(m_view, &PageView::pdfDropped, this, [this](const QString &path) {
        openFile(path);
    });
    // A PDF dropped on the toolbar, the Pages panel or the empty window opens too.
    setAcceptDrops(true);
    connect(m_view, &PageView::zoomChanged, this, [this](qreal zoom) {
        m_zoomLabel->setText(i18nc("@info:status zoom level", "%1%", qRound(zoom * 100)));
    });
    m_zoomLabel->setText(i18nc("@info:status zoom level", "%1%", 100));

    setupActions();
    setupGUI(Default, u"kachetui.rc"_s);
    DigitalSigning::setNssDirectory(KachetSettings::nssDirectory());
    applySettings();
    refreshSignatureList();
    updateActions();
    updateTitle();
}

void MainWindow::setupActions()
{
    KActionCollection *ac = actionCollection();
    KStandardAction::open(this, &MainWindow::open, ac);
    m_recent = KStandardAction::openRecent(this, [this](const QUrl &url) { openFile(url.toLocalFile()); }, ac);
    m_recent->loadEntries(KSharedConfig::openConfig()->group(u"RecentFiles"_s));
    KStandardAction::save(this, &MainWindow::save, ac);
    KStandardAction::saveAs(this, &MainWindow::saveAs, ac);
    KStandardAction::print(this, &MainWindow::print, ac);
    KStandardAction::printPreview(this, &MainWindow::printPreview, ac);
    KStandardAction::close(this, &MainWindow::closeDocument, ac);
    KStandardAction::quit(this, &QWidget::close, ac);
    QUndoStack *undo = m_view->undoStack();
    QAction *undoAction = KStandardAction::undo(undo, &QUndoStack::undo, ac);
    QAction *redoAction = KStandardAction::redo(undo, &QUndoStack::redo, ac);
    undoAction->setEnabled(false);
    redoAction->setEnabled(false);
    connect(undo, &QUndoStack::canUndoChanged, undoAction, &QAction::setEnabled);
    connect(undo, &QUndoStack::canRedoChanged, redoAction, &QAction::setEnabled);
    // "Undo Move", "Redo Add Signature": say what will happen.
    connect(undo, &QUndoStack::undoTextChanged, undoAction, [undoAction](const QString &what) {
        undoAction->setText(what.isEmpty() ? i18n("&Undo") : i18nc("@action %1 is what gets undone", "&Undo %1", what));
    });
    connect(undo, &QUndoStack::redoTextChanged, redoAction, [redoAction](const QString &what) {
        redoAction->setText(what.isEmpty() ? i18n("Re&do") : i18nc("@action %1 is what gets redone", "Re&do %1", what));
    });
    // Undoing back to the last save means nothing is left to save.
    connect(undo, &QUndoStack::cleanChanged, this, [this](bool clean) {
        if (clean)
            setModified(false);
    });
    KStandardAction::preferences(this, &MainWindow::showSettings, ac);
    KStandardAction::zoomIn(m_view, &PageView::zoomIn, ac);
    KStandardAction::zoomOut(m_view, &PageView::zoomOut, ac);
    KStandardAction::fitToWidth(m_view, &PageView::fitWidth, ac);

    QAction *a = ac->addAction(u"add_text"_s);
    a->setText(i18n("Add &Text"));
    a->setIcon(QIcon::fromTheme(u"insert-text"_s));
    a->setToolTip(i18n("Click on the page to type there"));
    ac->setDefaultShortcut(a, QKeySequence(Qt::CTRL | Qt::Key_T));
    connect(a, &QAction::triggered, m_view, &PageView::armText);

    // On the toolbar a split button: click to place the current signature, or open the
    // arrow to pick another one or make a new one.
    auto *sign = new KToolBarPopupAction(QIcon::fromTheme(u"document-sign"_s), i18n("Add &Signature"), this);
    sign->setPopupMode(KToolBarPopupAction::MenuButtonPopup);
    sign->setToolTip(i18n("Click on the page to place your signature; the arrow picks another or makes a new one"));
    ac->addAction(u"add_signature"_s, sign);
    ac->setDefaultShortcut(sign, QKeySequence(Qt::CTRL | Qt::Key_G));
    connect(sign, &QAction::triggered, this, &MainWindow::addSignature);
    connect(sign->popupMenu(), &QMenu::aboutToShow, this, [this, sign] {
        QMenu *menu = sign->popupMenu();
        menu->clear();
        for (const SignatureLibrary::Entry &e : m_signatures.entries()) {
            QAction *pick = menu->addAction(QIcon(e.path), e.name);
            pick->setCheckable(true);
            pick->setChecked(e.path == m_lastSignature);
            const QString path = e.path;
            connect(pick, &QAction::triggered, this, [this, path] {
                placeSignature(path);
            });
        }
        if (!menu->isEmpty())
            menu->addSeparator();
        menu->addAction(actionCollection()->action(u"draw_signature"_s));
        menu->addAction(actionCollection()->action(u"import_signature"_s));
    });

    a = ac->addAction(u"add_check"_s);
    a->setText(i18n("Add &Check Mark"));
    a->setIcon(QIcon::fromTheme(u"checkmark"_s));
    a->setToolTip(i18n("Click a box on the form to tick it"));
    ac->setDefaultShortcut(a, QKeySequence(Qt::CTRL | Qt::Key_K));
    connect(a, &QAction::triggered, this, [this] {
        m_view->armMark(u"✔"_s, i18n("Add Check Mark"));
    });

    a = ac->addAction(u"add_cross"_s);
    a->setText(i18n("Add &X Mark"));
    a->setIcon(QIcon::fromTheme(u"dialog-close"_s));
    a->setToolTip(i18n("Click a box on the form to cross it"));
    ac->setDefaultShortcut(a, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_K));
    connect(a, &QAction::triggered, this, [this] {
        m_view->armMark(u"✘"_s, i18n("Add X Mark"));
    });

    a = ac->addAction(u"add_date"_s);
    a->setText(i18n("Add &Today's Date"));
    a->setIcon(QIcon::fromTheme(u"view-calendar-day"_s));
    a->setToolTip(i18n("Click where today's date goes"));
    ac->setDefaultShortcut(a, QKeySequence(Qt::CTRL | Qt::Key_D));
    connect(a, &QAction::triggered, this, &MainWindow::addDate);

    // The choices show today's date in each style, so the menu is its own preview.
    m_dateFormat = new KSelectAction(i18n("Date &Format"), this);
    ac->addAction(u"date_format"_s, m_dateFormat);
    m_dateFormat->setItems({DateStamp::format(DateStamp::Style::Numeric),
                            DateStamp::format(DateStamp::Style::Long),
                            DateStamp::format(DateStamp::Style::Iso)});
    connect(m_dateFormat, &KSelectAction::indexTriggered, this, [](int index) {
        KachetSettings::setDateFormat(index);
        KachetSettings::self()->save();
    });

    a = ac->addAction(u"sign_digitally"_s);
    a->setText(i18n("Sign &Digitally…"));
    a->setIcon(QIcon::fromTheme(u"view-certificate-sign"_s));
    a->setToolTip(i18n("Sign a copy with your certificate, so anyone can check it wasn't changed afterwards"));
    connect(a, &QAction::triggered, this, &MainWindow::signDigitally);

    a = ac->addAction(u"draw_signature"_s);
    a->setText(i18n("&Draw New Signature…"));
    a->setIcon(QIcon::fromTheme(u"draw-freehand"_s));
    a->setToolTip(i18n("Sign with the mouse or a pen tablet"));
    connect(a, &QAction::triggered, this, &MainWindow::drawSignature);

    a = ac->addAction(u"import_signature"_s);
    a->setText(i18n("&New Signature from Image…"));
    a->setIcon(QIcon::fromTheme(u"document-import"_s));
    connect(a, &QAction::triggered, this, &MainWindow::importSignature);

    a = ac->addAction(u"add_image"_s);
    a->setText(i18n("Add &Image…"));
    a->setIcon(QIcon::fromTheme(u"insert-image"_s));
    connect(a, &QAction::triggered, this, &MainWindow::addImage);

    a = ac->addAction(u"remove_overlay"_s);
    a->setText(i18n("&Remove Selected"));
    a->setIcon(QIcon::fromTheme(u"edit-delete"_s));
    a->setToolTip(i18n("Remove the selected text or image (Delete)"));
    connect(a, &QAction::triggered, m_view, &PageView::removeSelected);

    // Text Colour: black, ballpoint blue, or any colour; the menu's icon shows the current one.
    m_textColor = new KActionMenu(i18n("Text &Colour"), this);
    m_textColor->setPopupMode(QToolButton::InstantPopup);
    m_textColor->setToolTip(i18n("Colour of the selected text and marks, and of new ones"));
    ac->addAction(u"text_color"_s, m_textColor);
    auto *colors = new QActionGroup(this);
    for (const auto &[label, color] : {std::pair{i18n("&Black"), QColor(Qt::black)}, std::pair{i18n("B&lue"), InkBlue}}) {
        QAction *choice = new QAction(swatch(color), label, colors);
        choice->setCheckable(true);
        choice->setData(color);
        const QColor c = color;
        connect(choice, &QAction::triggered, this, [this, c] { setTextColor(c); });
        m_textColor->addAction(choice);
        m_colorChoices.append(choice);
    }
    QAction *other = new QAction(i18n("&Other Colour…"), colors);
    other->setCheckable(true);
    connect(other, &QAction::triggered, this, [this] {
        const QColor picked = QColorDialog::getColor(m_view->textColor(), this, i18n("Text Colour"));
        if (picked.isValid())
            setTextColor(picked);
        else
            showTextColor(m_view->textColor()); // put the tick back where it was
    });
    m_textColor->addSeparator();
    m_textColor->addAction(other);
    m_colorChoices.append(other);

    a = ac->addAction(u"text_bigger"_s);
    a->setText(i18n("&Bigger Text"));
    a->setIcon(QIcon::fromTheme(u"format-font-size-more"_s));
    ac->setDefaultShortcut(a, QKeySequence(Qt::CTRL | Qt::Key_BracketRight));
    connect(a, &QAction::triggered, this, [this] { m_view->changeSelectedTextSize(1); });

    a = ac->addAction(u"text_smaller"_s);
    a->setText(i18n("S&maller Text"));
    a->setIcon(QIcon::fromTheme(u"format-font-size-less"_s));
    ac->setDefaultShortcut(a, QKeySequence(Qt::CTRL | Qt::Key_BracketLeft));
    connect(a, &QAction::triggered, this, [this] { m_view->changeSelectedTextSize(-1); });
}

bool MainWindow::openFile(const QString &path)
{
    if (!confirmDiscard())
        return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        KMessageBox::error(this, i18n("Could not open %1: %2", path, file.errorString()));
        return false;
    }
    const QByteArray bytes = file.readAll();
    const PdfInfo info = inspectPdf(bytes);
    QString error = info.error;
    // A copy Kachet saved: take what it added back off, to edit it again.
    // Not from a signed file: taking Kachet's additions off would break the signature.
    const OverlayReader::Result saved = info.valid && !info.hasDigitalSignatures ? OverlayReader::read(bytes) : OverlayReader::Result();
    const QByteArray pages = saved.found ? saved.cleanPdf : bytes;
    if (!info.valid || !m_view->load(pages, &error)) {
        KMessageBox::error(this, i18n("Could not open %1: %2", QFileInfo(path).fileName(), error));
        return false;
    }
    m_view->restoreOverlays(saved.overlays);

    m_path = QFileInfo(path).absoluteFilePath();
    // Saving a copy Kachet made goes back to that copy; anything else is saved as a new one.
    m_savePath = saved.found ? m_path : QString();
    m_original = pages;
    m_signed = info.hasDigitalSignatures;
    setModified(false);
    // After the window has its real size (it may not be shown yet).
    QTimer::singleShot(0, m_view, [this] {
        m_view->fitWidth();
        m_view->verticalScrollBar()->setValue(0); // start at the top of page 1
    });
    m_recent->addUrl(QUrl::fromLocalFile(m_path));
    m_recent->saveEntries(KSharedConfig::openConfig()->group(u"RecentFiles"_s));

    if (saved.found) {
        m_notice->setMessageType(KMessageWidget::Positive);
        m_notice->setText(i18np("The item Kachet added to this copy can be moved and edited again.",
                                "The %1 items Kachet added to this copy can be moved and edited again.",
                                saved.overlays.size()));
        m_notice->animatedShow();
    } else if (!saved.problem.isEmpty()) {
        m_notice->setMessageType(KMessageWidget::Warning);
        m_notice->setText(i18n("What Kachet added to this copy earlier is now part of the page and can't be edited: %1", saved.problem));
        m_notice->animatedShow();
    } else if (info.hasDigitalSignatures) {
        showSignatureStatus(bytes);
    } else if (info.hasFormFields) {
        int fillable = 0;
        for (FormFieldItem *f : m_view->formFields())
            fillable += f->kind() != FormFieldItem::Kind::Signature;
        QStringList parts;
        if (info.fillInFields > 0 && fillable == 0) {
            // Every field locked by whoever made the file (often a finished record).
            parts << i18n("This form's fields are locked by whoever made it, so they can't be changed.");
        } else if (fillable > 0) {
            parts << (info.lockedFields > 0 ? i18np("This form has fill-in fields, shown in blue: click one, or press Tab, to fill it in (1 more is locked by whoever made it).",
                                                    "This form has fill-in fields, shown in blue: click one, or press Tab, to fill it in (%1 more are locked by whoever made it).",
                                                    info.lockedFields)
                                            : i18n("This form has its own fill-in fields, shown in blue: click one, or press Tab, to fill it in."));
        }
        if (info.emptySignatureFields > 0)
            parts << i18n("Signature fields (in yellow) are signed with Sign Digitally.");
        if (const int uncalculated = m_view->uncalculatedFields(); uncalculated > 0 && fillable > 0)
            parts << i18np("1 field is worked out by a script Kachet doesn't run: check it before saving.",
                           "%1 fields are worked out by scripts Kachet doesn't run: check them before saving.", uncalculated);
        parts << i18n("You can still add text, marks and signatures on top.");
        m_notice->setMessageType(KMessageWidget::Information);
        m_notice->setText(parts.join(u' '));
        m_notice->animatedShow();
    } else {
        m_notice->animatedHide();
    }
    updateTitle();
    updateActions();
    return true;
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    for (const QUrl &url : event->mimeData()->urls()) {
        if (url.isLocalFile() && url.toLocalFile().endsWith(u".pdf"_s, Qt::CaseInsensitive)) {
            event->acceptProposedAction();
            return;
        }
    }
    event->ignore();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    for (const QUrl &url : event->mimeData()->urls()) {
        if (url.isLocalFile() && url.toLocalFile().endsWith(u".pdf"_s, Qt::CaseInsensitive)) {
            event->acceptProposedAction();
            openFile(url.toLocalFile());
            return;
        }
    }
}

void MainWindow::open()
{
    const QString path = QFileDialog::getOpenFileName(this, i18n("Open PDF"), QFileInfo(m_path).absolutePath(), i18n("PDF documents (*.pdf)"));
    if (!path.isEmpty())
        openFile(path);
}

bool MainWindow::save()
{
    if (m_savePath.isEmpty())
        return saveAs();
    return writeTo(m_savePath);
}

QString MainWindow::suggestedSavePath() const
{
    if (!m_savePath.isEmpty())
        return m_savePath;
    const QFileInfo fi(m_path);
    return fi.absolutePath() + u'/' + fi.completeBaseName() + KachetSettings::copySuffix().trimmed() + u".pdf"_s;
}

bool MainWindow::saveAs()
{
    if (m_original.isEmpty())
        return false;
    // Suggest a new name so the blank form stays as it was.
    const QString suggested = suggestedSavePath();
    const QString path = QFileDialog::getSaveFileName(this, i18n("Save Filled-In Copy"), suggested, i18n("PDF documents (*.pdf)"));
    if (path.isEmpty())
        return false;
    return saveTo(path);
}

bool MainWindow::saveTo(const QString &path)
{
    if (m_original.isEmpty() || !writeTo(path))
        return false;
    m_savePath = path;
    updateTitle();
    return true;
}

bool MainWindow::fieldsReady(const QString &doing)
{
    if (!m_view->finishFieldEditing())
        return false; // the field says what it needs
    const QList<FormFieldItem *> empty = m_view->emptyRequiredFields();
    if (empty.isEmpty())
        return true;
    QStringList names;
    for (FormFieldItem *f : empty)
        names << f->name();
    return KMessageBox::warningContinueCancelList(this,
                                                  i18np("A field the form marks as required is still empty (outlined in red).",
                                                        "%1 fields the form marks as required are still empty (outlined in red).", empty.size()),
                                                  names, i18n("Required Fields"), KGuiItem(doing))
        == KMessageBox::Continue;
}

bool MainWindow::writeTo(const QString &path)
{
    if (!fieldsReady(i18nc("@action:button", "Save Anyway")))
        return false;
    // Always original + current overlays, so saving twice never stacks a second copy.
    // The PDF's own fields with what was filled in, then everything added on top.
    const QByteArray withFields = m_view->pdfWithFieldValues(m_original);
    if (withFields.isEmpty()) {
        KMessageBox::error(this, i18n("Could not save the values filled into the form's fields."));
        return false;
    }
    const OverlayWriter::Result result = OverlayWriter::write(withFields, m_view->overlays());
    if (!result.ok) {
        KMessageBox::error(this, i18n("Could not save: %1", result.error));
        return false;
    }
    if (!keepsSignatures(withFields, result, i18n("Save Anyway"), u"document-save"_s))
        return false;
    if (!result.unsupportedCharacters.isEmpty()) {
        const auto answer = KMessageBox::warningContinueCancel(this,
                                                               i18n("These characters can't be shown in the built-in PDF font and will appear as “?”: %1",
                                                                    result.unsupportedCharacters));
        if (answer != KMessageBox::Continue)
            return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(result.pdf) != result.pdf.size() || !file.commit()) {
        KMessageBox::error(this, i18n("Could not save %1: %2", path, file.errorString()));
        return false;
    }
    setModified(false);
    m_view->undoStack()->setClean();
    const KFormat format;
    statusBar()->showMessage(i18n("Saved %1: %2 (the original is %3)",
                                  QFileInfo(path).fileName(),
                                  format.formatByteSize(double(result.pdf.size())),
                                  format.formatByteSize(double(m_original.size()))),
                             10000);
    return true;
}

QByteArray MainWindow::filledPdf(bool signing)
{
    if (m_original.isEmpty() || !m_view->finishFieldEditing()) // a field that doesn't fit says so
        return {};
    // As Save writes it: the form's own fields filled in, then everything added on top.
    const QByteArray withFields = m_view->pdfWithFieldValues(m_original);
    if (withFields.isEmpty()) {
        KMessageBox::error(this, i18n("Could not prepare the values filled into the form's fields."));
        return {};
    }
    const OverlayWriter::Result result = OverlayWriter::write(withFields, m_view->overlays());
    if (!result.ok) {
        KMessageBox::error(this, i18n("Could not prepare the document: %1", result.error));
        return {};
    }
    if (signing && !keepsSignatures(withFields, result, i18n("Sign Anyway"), u"document-sign"_s))
        return {};
    return result.pdf;
}

bool MainWindow::keepsSignatures(const QByteArray &withFields, const OverlayWriter::Result &result, const QString &doing, const QString &icon)
{
    // Changes go after the signed bytes, so the signatures stay valid for what was signed.
    // Only a file that couldn't be added to is rewritten, and that breaks them.
    if (!m_signed || (result.incremental && withFields.startsWith(m_original)))
        return true;
    return KMessageBox::warningContinueCancel(this,
                                              i18n("This PDF is digitally signed, but Kachet can't add your changes after the signatures "
                                                   "(the file is encrypted or damaged). A copy with your changes will show its signatures as broken."),
                                              i18n("Signed Document"), KGuiItem(doing, icon))
        == KMessageBox::Continue;
}

void MainWindow::print()
{
    const QByteArray pdf = filledPdf();
    if (pdf.isEmpty())
        return;
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(QFileInfo(m_savePath.isEmpty() ? m_path : m_savePath).completeBaseName());
    QPrintDialog dialog(&printer, this);
    dialog.setMinMax(1, m_view->pageCount());
    dialog.setOption(QAbstractPrintDialog::PrintCurrentPage);
    if (dialog.exec() != QDialog::Accepted)
        return;
    int from = 0, to = 0;
    if (printer.printRange() == QPrinter::PageRange) {
        from = printer.fromPage();
        to = printer.toPage();
    } else if (printer.printRange() == QPrinter::CurrentPage) {
        from = to = m_view->currentPage() + 1;
    }
    const int printed = printPdf(&printer, pdf, from, to);
    statusBar()->showMessage(i18np("Sent 1 page to the printer.", "Sent %1 pages to the printer.", printed), 6000);
}

void MainWindow::printPreview()
{
    const QByteArray pdf = filledPdf();
    if (pdf.isEmpty())
        return;
    QPrinter printer(QPrinter::HighResolution);
    QPrintPreviewDialog preview(&printer, this);
    // The preview draws on screen: 150 dpi is plenty and keeps it quick.
    connect(&preview, &QPrintPreviewDialog::paintRequested, this, [&pdf](QPrinter *p) {
        printPdf(p, pdf, 0, 0, 150);
    });
    preview.resize(900, 800);
    preview.exec();
}

void MainWindow::closeDocument()
{
    if (!confirmDiscard())
        return;
    m_view->clear();
    m_path.clear();
    m_savePath.clear();
    m_original.clear();
    m_notice->animatedHide();
    setModified(false);
    updateTitle();
    updateActions();
}

bool MainWindow::confirmDiscard()
{
    if (!m_modified)
        return true;
    const auto answer = KMessageBox::warningTwoActionsCancel(this,
                                                             i18n("Save what you added to “%1” before closing it?", QFileInfo(m_path).fileName()),
                                                             i18n("Unsaved Changes"),
                                                             KStandardGuiItem::save(),
                                                             KStandardGuiItem::discard());
    if (answer == KMessageBox::PrimaryAction)
        return save();
    return answer == KMessageBox::SecondaryAction;
}

bool MainWindow::queryClose()
{
    return confirmDiscard();
}

void MainWindow::setModified(bool modified)
{
    m_modified = modified;
    setWindowModified(modified);
}

void MainWindow::updateTitle()
{
    if (m_path.isEmpty()) {
        setCaption(QString());
        return;
    }
    const QString shown = QFileInfo(m_savePath.isEmpty() ? m_path : m_savePath).fileName();
    setCaption(shown, m_modified);
}

void MainWindow::updateActions()
{
    const bool open = !m_original.isEmpty();
    for (const char *name : {"file_save", "file_save_as", "file_close", "file_print", "file_print_preview", "add_text", "add_signature", "add_image", "add_check", "add_cross", "add_date", "sign_digitally", "remove_overlay", "text_color",
                             "text_bigger", "text_smaller", "view_zoom_in", "view_zoom_out", "view_fit_to_width"}) {
        if (QAction *a = actionCollection()->action(QLatin1String(name)))
            a->setEnabled(open);
    }
    for (QAction *a : std::as_const(m_signatureActions))
        a->setEnabled(open);
}

void MainWindow::refreshSignatureList()
{
    unplugActionList(u"signature_list"_s);
    qDeleteAll(m_signatureActions);
    m_signatureActions.clear();
    for (const SignatureLibrary::Entry &e : m_signatures.entries()) {
        auto *a = new QAction(QIcon(e.path), e.name, this);
        const QString path = e.path;
        connect(a, &QAction::triggered, this, [this, path] { placeSignature(path); });
        m_signatureActions.append(a);
    }
    plugActionList(u"signature_list"_s, m_signatureActions);
    if (m_lastSignature.isEmpty() && !m_signatureActions.isEmpty())
        m_lastSignature = m_signatures.entries().constFirst().path;
}

void MainWindow::setTextColor(const QColor &color)
{
    const QColor c = color.isValid() ? color : QColor(Qt::black);
    m_view->setTextColor(c);
    showTextColor(c);
    if (KachetSettings::textColor() != c) {
        KachetSettings::setTextColor(c);
        KachetSettings::self()->save();
    }
}

void MainWindow::showTextColor(const QColor &c)
{
    m_textColor->setIcon(swatch(c));
    QAction *match = m_colorChoices.constLast(); // "Other" unless it's a preset
    for (QAction *choice : std::as_const(m_colorChoices))
        if (choice->data().value<QColor>() == c)
            match = choice;
    match->setChecked(true);
}

void MainWindow::applySettings()
{
    m_view->setTextSize(KachetSettings::textSize());
    m_view->setSignatureWidth(KachetSettings::signatureWidth() * 72);
    m_dateFormat->setCurrentItem(KachetSettings::dateFormat());
    // Settings only decide what new text looks like; nothing already on the page changes,
    // even if a box is selected or being typed in.
    const QColor color = KachetSettings::textColor().isValid() ? KachetSettings::textColor() : QColor(Qt::black);
    m_view->setNewTextColor(color);
    showTextColor(color);
}

QList<DigitalSigning::Certificate> MainWindow::certificatesOrCreate()
{
    QList<DigitalSigning::Certificate> certificates = DigitalSigning::certificates();
    if (!certificates.isEmpty())
        return certificates;
    const auto answer = KMessageBox::questionTwoActionsCancel(
        this,
        i18n("You don't have a certificate to sign with yet. Create a personal one now, or set up where your certificates are in Settings?"),
        i18n("Sign Digitally"),
        KGuiItem(i18n("Create Personal Certificate…"), u"view-certificate-add"_s),
        KGuiItem(i18n("Settings…"), u"configure"_s));
    if (answer == KMessageBox::PrimaryAction) {
        if (!createPersonalCertificate(this).isEmpty())
            certificates = DigitalSigning::certificates();
    } else if (answer == KMessageBox::SecondaryAction) {
        showSettings();
    }
    return certificates;
}

void MainWindow::signDigitally()
{
    if (m_original.isEmpty() || certificatesOrCreate().isEmpty())
        return;
    if (m_view->signatureBox()) { // already placed: sign there
        m_view->signInBox();
        return;
    }
    m_view->armSignatureBox();
    bool emptyFields = false;
    for (FormFieldItem *f : m_view->formFields())
        emptyFields |= f->kind() == FormFieldItem::Kind::Signature;
    statusBar()->showMessage(emptyFields ? i18n("Click a signature field (in yellow), or drag a box where the signature goes. Esc cancels.")
                                         : i18n("Drag a box where the signature goes, or click for a standard size. Esc cancels."),
                             15000);
}

void MainWindow::signAt(int page, const QRectF &box, const QString &field)
{
    if (!fieldsReady(i18nc("@action:button", "Sign Anyway")))
        return;
    const QList<DigitalSigning::Certificate> certificates = certificatesOrCreate();
    if (certificates.isEmpty())
        return;
    const QFileInfo fi(m_savePath.isEmpty() ? m_path : m_savePath);
    const QString suggested = fi.absolutePath() + u'/' + fi.completeBaseName() + i18nc("suffix added to a signed copy's file name", "-signed") + u".pdf"_s;
    SignDialog dialog(certificates, m_signatures, box.size(), suggested, this);
    const int answer = dialog.exec();
    m_view->setFocus(); // back to the page, so Delete and Enter reach the box again
    if (answer != QDialog::Accepted)
        return;

    // The copy as Save would write it (fields filled in, everything added), then signed.
    const QByteArray pdf = filledPdf(true);
    if (pdf.isEmpty())
        return;
    DigitalSigning::Request request;
    request.certificate = dialog.certificate();
    request.password = dialog.password();
    request.field = field;
    request.page = page;
    request.box = box;
    request.pageSize = m_view->pageSize(page);
    request.reason = dialog.reason();
    request.location = dialog.location();
    request.appearance = dialog.appearance();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const DigitalSigning::Result result = DigitalSigning::sign(pdf, dialog.outputPath(), request);
    QApplication::restoreOverrideCursor();
    if (!result.ok) {
        KMessageBox::error(this, result.error, i18n("Sign Digitally"));
        return;
    }
    // Everything on screen is in the signed copy now: open that, nothing to save.
    setModified(false);
    m_view->undoStack()->setClean();
    openFile(dialog.outputPath());
}

void MainWindow::showSignatureStatus(const QByteArray &pdf)
{
    const QList<DigitalSigning::Signature> signatures = DigitalSigning::verify(pdf);
    QStringList lines;
    bool broken = false;
    bool changed = false; // couldn't be checked: a warning, not known to be bad
    bool addedAfter = false;
    for (const DigitalSigning::Signature &s : signatures) {
        const QString who = s.signer.isEmpty() ? i18n("an unknown signer") : s.signer;
        const QString when = QLocale().toString(s.signedAt, QLocale::ShortFormat);
        if (s.changed) {
            broken = true;
            lines << i18n("The signature by %1 is broken: the signed document was changed.", who);
        } else if (!s.valid) {
            changed = true; // a warning: not known to be bad
            lines << i18n("The signature by %1 couldn't be checked on this computer.", who);
        } else if (!s.wholeDocument) {
            addedAfter = true;
            lines << i18n("Signed by %1 on %2. The signature is valid for what was signed; more was added to the document afterwards.", who, when);
        } else {
            lines << i18n("Signed by %1 on %2. The signature is valid: nothing changed since.", who, when)
                    + (s.trusted ? QString() : u' ' + i18n("The signer's identity isn't verified on this computer."));
        }
    }
    if (lines.isEmpty())
        lines << i18n("This PDF is digitally signed.");
    // Changes added after a signature are expected when a later signature covers them
    // (each signer signs everything before them); otherwise nobody signed what came last.
    const bool lastSigned = std::any_of(signatures.cbegin(), signatures.cend(), [](const DigitalSigning::Signature &s) {
        return s.valid && s.wholeDocument;
    });
    if (addedAfter && !lastSigned)
        changed = true;
    m_notice->setMessageType(broken ? KMessageWidget::Error : changed ? KMessageWidget::Warning : KMessageWidget::Positive);
    m_notice->setText(lines.join(u'\n') + u'\n'
                      + i18n("Changes you save or sign are added after the signatures, which stay valid for what they signed."));
    m_notice->animatedShow();
}

void MainWindow::showSettings()
{
    if (KConfigDialog::showDialog(u"settings"_s))
        return;
    auto *dialog = new SettingsDialog(m_signatures, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &KConfigDialog::settingsChanged, this, &MainWindow::applySettings);
    connect(dialog, &SettingsDialog::signaturesChanged, this, [this] {
        if (!QFileInfo::exists(m_lastSignature))
            m_lastSignature.clear();
        refreshSignatureList();
    });
    dialog->show();
}

void MainWindow::addDate()
{
    const auto style = static_cast<DateStamp::Style>(std::max(0, m_dateFormat->currentItem()));
    m_view->armStamp(DateStamp::format(style), i18n("Add Date"));
    statusBar()->showMessage(i18n("Click where the date goes. Double-click it later to change it."), 6000);
}

void MainWindow::addSignature()
{
    if (m_lastSignature.isEmpty() || !QFileInfo::exists(m_lastSignature)) {
        // No signature yet: draw one, or use a scan or photo of one.
        const auto answer = KMessageBox::questionTwoActionsCancel(this,
                                                                  i18n("You don't have a signature yet. Draw one with the mouse or a pen, or use a picture of it?"),
                                                                  i18n("Add Signature"),
                                                                  KGuiItem(i18n("Draw It"), u"draw-freehand"_s),
                                                                  KGuiItem(i18n("Use a Picture…"), u"document-import"_s));
        if (answer == KMessageBox::PrimaryAction)
            drawSignature();
        else if (answer == KMessageBox::SecondaryAction)
            importSignature();
        return;
    }
    placeSignature(m_lastSignature);
}

void MainWindow::placeSignature(const QString &path)
{
    const QImage image(path);
    if (image.isNull())
        return;
    m_lastSignature = path;
    m_view->armImage(image, keyFor(path));
    statusBar()->showMessage(i18n("Click where the signature goes. Drag its corner to resize it."), 6000);
}

void MainWindow::drawSignature()
{
    DrawSignatureDialog dialog(m_signatures, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    refreshSignatureList();
    if (!m_original.isEmpty())
        placeSignature(dialog.savedPath());
}

void MainWindow::importSignature()
{
    const QString source = QFileDialog::getOpenFileName(this, i18n("Signature Image (a scan or photo of it on white paper)"), QString(), imageFilter());
    if (source.isEmpty())
        return;
    QImageReader reader(source);
    reader.setAutoTransform(true); // phone photos carry their rotation in EXIF
    const QImage image = reader.read();
    if (image.isNull()) {
        KMessageBox::error(this, i18n("Could not read %1 as a picture.", QFileInfo(source).fileName()));
        return;
    }
    bool ok = false;
    const QString name = QInputDialog::getText(this, i18n("New Signature"), i18n("Name:"), QLineEdit::Normal, m_signatures.unusedName(i18n("Signature")), &ok).trimmed();
    if (!ok || name.isEmpty())
        return;
    if (m_signatures.contains(name)
        && KMessageBox::warningContinueCancel(this, i18n("A signature called “%1” already exists. Replace it?", name), QString(), KStandardGuiItem::overwrite())
            != KMessageBox::Continue)
        return;
    const QString stored = m_signatures.import(image, name);
    if (stored.isEmpty()) {
        KMessageBox::error(this,
                           i18n("Could not find a signature in that picture. Use dark ink on light paper, cropped close, or a picture with a transparent "
                                "background."));
        return;
    }
    refreshSignatureList();
    if (!m_original.isEmpty())
        placeSignature(stored);
}

void MainWindow::addImage()
{
    const QString path = QFileDialog::getOpenFileName(this, i18n("Add Image"), QString(), imageFilter());
    if (path.isEmpty())
        return;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage image = reader.read();
    if (image.isNull())
        return;
    // Keep it small: nothing on a form needs more than ~300 dpi at 4 inches wide.
    if (image.width() > 1200)
        image = image.scaledToWidth(1200, Qt::SmoothTransformation);
    m_view->armImage(image, keyFor(path));
    statusBar()->showMessage(i18n("Click where the image goes."), 6000);
}
