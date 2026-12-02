// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldcalc.h"
#include "fieldformat.h"
#include "overlay.h"

#include <QGraphicsView>
#include "overlayitems.h"

#include <QHash>
#include <QSet>
#include <QPointer>
#include <QList>
#include <QTimer>

#include <memory>
#include <vector>

namespace Poppler
{
class Document;
class FormField;
}
class FormFieldItem;
class QGraphicsProxyWidget;
class ImageOverlayItem;
class QGraphicsPixmapItem;
class QGraphicsRectItem;
class QUndoStack;
class TextOverlayItem;

// Shows the PDF's pages one under the other, with the user's overlays on top.
// Scene units are PDF points, so overlay positions need no conversion when saving.
class PageView : public QGraphicsView
{
    Q_OBJECT
public:
    explicit PageView(QWidget *parent = nullptr);
    ~PageView() override;

    bool load(const QByteArray &pdf, QString *error);
    void clear();
    bool isEmpty() const { return m_pages.isEmpty(); }

    int pageCount() const { return int(m_pages.size()); }
    QSizeF pageSize(int page) const;
    // The page at the top part of the window, the one being read.
    int currentPage() const { return m_currentPage; }
    void goToPage(int page);
    // A small picture of the page as it will be saved: the page and everything added to
    // it, without selection outlines. `width` in device pixels.
    QImage thumbnail(int page, int width) const;
    // Pages that currently hold a rendered picture (the rest are blank until scrolled to).
    int renderedPageCount() const;

    // The PDF's own fill-in fields (AcroForm), highlighted and clickable.
    QList<FormFieldItem *> formFields() const { return m_fieldItems; }
    // Starts filling a field in, as a click on it does: text opens an editor over it,
    // a check box or radio button switches, a choice shows its list.
    void activateField(FormFieldItem *field);
    // The open field editor, if any (for tests).
    QWidget *fieldEditor() const;
    // Before saving or signing: keeps what's typed in an open field, if it fits the
    // field's format (false, and the field stays open, if not).
    bool finishFieldEditing();
    // Fields marked required that are still empty.
    QList<FormFieldItem *> emptyRequiredFields() const;
    // Fields worked out from others with the form maker's own JavaScript, which Kachet
    // doesn't run: they keep the value they have.
    int uncalculatedFields() const { return m_uncalculatedFields; }
    // The PDF with the fields' current values written in; `original` if none changed.
    QByteArray pdfWithFieldValues(const QByteArray &original) const;
    // Tab and Shift+Tab: the next or previous field in reading order (page by page, top
    // to bottom, left to right). A text field opens its editor; any other gets an outline,
    // and Space fills it in.
    void moveFieldFocus(bool forward);
    // The check box, radio button or choice Tab is on, if any.
    FormFieldItem *focusedField() const { return m_focusedField; }
    QList<FormFieldItem *> fieldsInTabOrder() const;

    QList<Overlay> overlays() const;
    // Puts back what a saved copy had on it, as editable boxes. Not an undo step: this is
    // the document as it was opened.
    void restoreOverlays(const QList<Overlay> &overlays);
    bool hasOverlays() const;

    // The next click on a page places a text box / this image there.
    void armText();
    void armImage(const QImage &image, const QByteArray &key);
    // A check mark or cross (ZapfDingbats), centred on the click.
    void armMark(const QString &glyph, const QString &undoText);
    // Places an image centred on a point of a page, as one undo step ("Add Image").
    void placeImage(int page, QPointF centre, const QImage &image, const QByteArray &key);
    // Ready-made text such as today's date, placed like a text box but not opened for typing.
    void armStamp(const QString &text, const QString &undoText);
    // The next click or drag on a page places the box a digital signature goes in: drag a
    // box, or click for a standard-size one. Clicking an empty signature field signs that.
    // The box can then be moved and resized; a double-click or Enter on it signs there.
    void armSignatureBox();
    SignatureBoxItem *signatureBox() const { return m_signatureBox; }
    void placeSignatureBox(int page, const QRectF &box);
    // Asks to sign in the placed box (signatureBoxChosen), if there is one.
    void signInBox();
    void removeSignatureBox();
    static QSizeF standardSignatureBox() { return {198, 58}; } // 2.75 x 0.8 inches
    void disarm();

    // Every change to the overlays goes through this stack.
    QUndoStack *undoStack() const { return m_undo; }

    void removeSelected();
    void changeSelectedTextSize(qreal delta);
    qreal textSize() const { return m_textSize; }
    // Size of the next text box (Settings, or Ctrl+] / Ctrl+[ with nothing selected).
    void setTextSize(qreal size) { m_textSize = qBound(4.0, size, 72.0); }
    // Width of a signature or picture when first placed, in points.
    void setSignatureWidth(qreal width) { m_signatureWidth = qBound(36.0, width, 432.0); }
    // Recolours the selected text, dates and marks (one undo step), and is the colour
    // new ones get either way.
    void setTextColor(const QColor &color);
    QColor textColor() const { return m_textColor; }
    // Only the colour of new text, dates and marks; nothing on the page changes.
    void setNewTextColor(const QColor &color) { m_textColor = color; }

    qreal zoom() const { return m_zoom; }
    void setZoom(qreal zoom);
    void zoomIn();
    void zoomOut();
    void fitWidth();

Q_SIGNALS:
    void modified();
    // A box for a digital signature was placed, ready to move or sign.
    void signatureBoxPlaced();
    // Where a digital signature goes: the placed box (points on the page as shown)...
    void signatureBoxChosen(int page, const QRectF &box);
    // ...or one of the form's empty signature fields (clicked, with or without the tool).
    void signatureFieldChosen(FormFieldItem *field);
    // What's typed in a field doesn't fit its format: `problem` says what's wanted.
    // Empty when the field is closed or fits again.
    void fieldProblem(const QString &problem);
    // A PDF was dropped on the view; the window opens it.
    void pdfDropped(const QString &path);
    // A document was loaded or closed: the page list is new.
    void pagesChanged();
    void currentPageChanged(int page);
    void zoomChanged(qreal zoom);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    bool event(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    enum class Tool { Select, Text, Image, Mark, Stamp, SignatureBox };

    void layoutPages();
    // Renders the pages on and near the screen at the current zoom, and frees pictures of
    // pages far away, so long documents stay light.
    void renderPages();
    void updateCurrentPage();
    void createFields();
    void changeFields(const QList<FormFieldItem *> &fields, const QVariantList &after, const QString &text);
    void fieldChanged(int page);
    // Works out the calculated fields again; returns the pages whose fields changed.
    QSet<int> recalculate();
    void openFieldEditor(FormFieldItem *field);
    // Closes the open field editor, keeping what was typed if `keep`. Returns false (and
    // leaves it open) when what was typed doesn't fit the field's format.
    bool closeFieldEditor(bool keep);
    bool editingField() const;
    void setFocusedField(FormFieldItem *field);
    int pageAt(QPointF scenePos, QPointF *pagePos) const;
    TextOverlayItem *createText(int page, qreal fontSize, Overlay::Font font);
    ImageOverlayItem *createImage(int page, const QImage &image, const QByteArray &key, qreal width);
    TextOverlayItem *addText(int page, QPointF pos, Overlay::Font font = Overlay::Font::Helvetica);
    ImageOverlayItem *addImage(int page, QPointF centre);
    void textEditingFinished(TextOverlayItem *item, const TextOverlayItem::Content &before);
    QList<QGraphicsItem *> selectedOverlays() const;

    std::unique_ptr<Poppler::Document> m_document;
    QList<QGraphicsRectItem *> m_pages;
    QList<QGraphicsPixmapItem *> m_pictures; // one per page, under its overlays
    QList<qreal> m_renderedScale;            // per page: device pixels per point, 0 = none
    int m_currentPage = -1;
    std::vector<std::unique_ptr<Poppler::FormField>> m_fieldStore; // owns what the items point at
    QList<FormFieldItem *> m_fieldItems;
    QSet<QString> m_requiredFields; // full names, from the PDF (Poppler doesn't say)
    // Calculated fields (totals...), in the order the form works them out.
    struct FieldCalculation {
        QString target;
        FieldCalc::Calculation calculation;
        FieldFormat::Rule rule; // how the target shows its value
    };
    QList<FieldCalculation> m_calculations;
    QStringList m_calculationOrder; // the form's /CO, full names
    int m_uncalculatedFields = 0;
    // Text and choice fields by full name (one per widget, and the page it's on), and the
    // names in document order.
    QMultiHash<QString, std::pair<Poppler::FormField *, int>> m_fieldsByName;
    QStringList m_fieldNames;
    bool m_fieldsChanged = false;
    QGraphicsProxyWidget *m_fieldEditor = nullptr;
    FormFieldItem *m_editedField = nullptr;
    FormFieldItem *m_focusedField = nullptr;
    mutable QHash<int, QImage> m_thumbnailBase; // page -> rendered page, at m_thumbnailWidth
    mutable int m_thumbnailWidth = 0;
    qreal m_zoom = 1.0;
    qreal m_textSize = 11.0;
    qreal m_signatureWidth = 144.0; // 2 inches
    QColor m_textColor = Qt::black;
    QPointer<TextOverlayItem> m_editing; // the box being typed in, if any
    Tool m_tool = Tool::Select;
    QImage m_armedImage;
    QByteArray m_armedKey;
    QString m_armedText;
    QString m_armedUndoText;
    QTimer m_renderTimer;
    QGraphicsRectItem *m_rubberBand = nullptr; // the box being dragged for a signature
    QPointer<SignatureBoxItem> m_signatureBox;   // placed, waiting to be signed
    int m_rubberPage = -1;
    QPointF m_rubberStart;
    QUndoStack *m_undo;
    QHash<QGraphicsItem *, QPointF> m_positionsAtPress;
};
