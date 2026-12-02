// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "digitalsigning.h"
#include "overlaywriter.h"
#include "signaturelibrary.h"

#include <KXmlGuiWindow>

#include <QByteArray>
#include <QUrl>

class KMessageWidget;
class KActionMenu;
class KRecentFilesAction;
class KSelectAction;
class PageView;
class QAction;
class QLabel;

class MainWindow : public KXmlGuiWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

    bool openFile(const QString &path);
    PageView *pageView() const { return m_view; }
    // The file as Save would write it: the form's fields filled in and everything added
    // on top. Empty on failure, after telling the user why. Print uses it too.
    // As Save writes it. When signing, asks first if that would break existing signatures.
    QByteArray filledPdf(bool signing = false);
    bool keepsSignatures(const QByteArray &withFields, const OverlayWriter::Result &result, const QString &doing, const QString &icon);
    // Saves the filled-in copy to `path`, which Save then keeps using (Save As, once a
    // place is chosen). False if it wasn't saved, after saying why or asking.
    bool saveTo(const QString &path);
    // What Save As offers: the opened file's name with the copy suffix (or the copy itself).
    QString suggestedSavePath() const;

protected:
    bool queryClose() override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void setupActions();
    void open();
    bool save();
    bool saveAs();
    bool writeTo(const QString &path);
    // Before saving or signing: the open field's value kept, and an OK to go ahead if
    // required fields are empty. `doing` labels the go-ahead button.
    bool fieldsReady(const QString &doing);
    void print();
    void printPreview();
    void closeDocument();
    bool confirmDiscard();
    void setModified(bool modified);
    void updateTitle();
    void updateActions();

    void addDate();
    // From the Text Colour menu: recolours the selection (or selected words) too.
    void setTextColor(const QColor &color);
    void showTextColor(const QColor &color); // the menu's swatch and tick
    void showSettings();
    // Sign Digitally: choose where (a box, or an empty signature field), then sign a copy.
    void signDigitally();
    void signAt(int page, const QRectF &box, const QString &field);
    // The certificates to sign with; offers to create one when there are none.
    QList<DigitalSigning::Certificate> certificatesOrCreate();
    void showSignatureStatus(const QByteArray &pdf);
    void applySettings();
    void addSignature();
    void importSignature();
    void drawSignature();
    void addImage();
    void refreshSignatureList();
    void placeSignature(const QString &path);

    PageView *m_view = nullptr;
    KMessageWidget *m_notice = nullptr;
    KMessageWidget *m_fieldNotice = nullptr;
    QLabel *m_zoomLabel = nullptr;
    KRecentFilesAction *m_recent = nullptr;
    KSelectAction *m_dateFormat = nullptr;
    KActionMenu *m_textColor = nullptr;
    QList<QAction *> m_colorChoices; // black, blue, other
    QList<QAction *> m_signatureActions;
    SignatureLibrary m_signatures;
    QString m_lastSignature;

    QString m_path;      // the file that was opened; never written unless the user picks it
    QString m_savePath;  // where Save writes; empty until the first Save As
    QByteArray m_original;
    bool m_modified = false;
    bool m_signed = false; // the open file carries digital signatures
};
