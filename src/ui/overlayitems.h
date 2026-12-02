// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "overlay.h"

#include <QGraphicsItem>
#include <QGraphicsTextItem>

// Both kinds of overlay are children of a page item; their positions are in page points.

class TextOverlayItem : public QGraphicsTextItem
{
    Q_OBJECT
public:
    enum { Type = UserType + 1 };
    int type() const override { return Type; }

    explicit TextOverlayItem(qreal fontSize, Overlay::Font font = Overlay::Font::Helvetica, QGraphicsItem *parent = nullptr);

    // A check mark or cross: drawn in ZapfDingbats and not typed into.
    bool isMark() const { return m_pdfFont == Overlay::Font::ZapfDingbats; }

    // Everything that undo has to put back after typing or recolouring.
    struct Content {
        QString text;
        QColor color;
        QList<ColorSpan> spans;
        bool operator==(const Content &other) const = default;
    };
    Content content() const;
    void setContent(const Content &content);

    // While typing: colour the selected words, or what is typed next if nothing is selected.
    void colorSelection(const QColor &color);

    qreal fontSize() const { return m_fontSize; }
    void setFontSize(qreal size);
    void startEditing();
    bool isEditing() const { return textInteractionFlags() != Qt::NoTextInteraction; }
    Overlay toOverlay(int page) const;

Q_SIGNALS:
    void changed();
    // Editing ended; `before` is what it had when editing started. The view records
    // the change for undo (or removes a new box that was left empty).
    void editingStarted(TextOverlayItem *item);
    void editingFinished(TextOverlayItem *item, const TextOverlayItem::Content &before);

protected:
    void focusOutEvent(QFocusEvent *event) override;
    bool sceneEvent(QEvent *event) override;
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event) override;
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;

private:
    // The font is laid out at 100 px and the item scaled, so any point size (10.5, 11.25...)
    // shows exactly; QFont pixel sizes are whole numbers.
    static constexpr qreal BaseSize = 100.0;
    qreal m_fontSize;
    Overlay::Font m_pdfFont;
    Content m_beforeEdit;
};

class ImageOverlayItem : public QGraphicsObject
{
    Q_OBJECT
public:
    enum { Type = UserType + 2 };
    int type() const override { return Type; }

    ImageOverlayItem(const QImage &image, const QByteArray &key, qreal width, QGraphicsItem *parent = nullptr);

    QSizeF size() const { return m_size; }
    void setSize(const QSizeF &size);

    QRectF boundingRect() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;
    Overlay toOverlay(int page) const;

Q_SIGNALS:
    void changed();
    // A drag on the corner handle ended; `before` is the size it started from.
    void resized(ImageOverlayItem *item, const QSizeF &before);

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override;
    void hoverMoveEvent(QGraphicsSceneHoverEvent *event) override;
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;

private:
    QRectF handleRect() const;

    QImage m_image;
    QByteArray m_key;
    QSizeF m_size;
    bool m_resizing = false;
    QSizeF m_sizeAtPress;
};

// Where a digital signature will go. Sign Digitally places it; it moves and resizes like a
// picture, and a double-click (or Enter) signs there. It is only a guide: never saved.
class SignatureBoxItem : public QGraphicsObject
{
    Q_OBJECT
public:
    enum { Type = UserType + 3 };
    int type() const override { return Type; }

    // `parent` is the page; `box` is in its points.
    SignatureBoxItem(const QRectF &box, QGraphicsItem *parent);

    // Where it is on the page, in points.
    QRectF box() const { return mapRectToParent(boundingRect()); }
    void setSize(const QSizeF &size);
    static QSizeF minimumSize() { return {54, 18}; }

    QRectF boundingRect() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

Q_SIGNALS:
    void signRequested();

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event) override;
    void hoverMoveEvent(QGraphicsSceneHoverEvent *event) override;
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;

private:
    QRectF handleRect() const;
    QRectF pageRect() const;

    QSizeF m_size;
    bool m_resizing = false;
    bool m_signOnRelease = false;
    QPointF m_grabOffset; // from where the corner was grabbed to the corner itself
};
