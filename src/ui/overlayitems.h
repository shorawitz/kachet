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

    qreal fontSize() const { return m_fontSize; }
    void setFontSize(qreal size);
    void startEditing();
    bool isEditing() const { return textInteractionFlags() != Qt::NoTextInteraction; }
    Overlay toOverlay(int page) const;

Q_SIGNALS:
    void changed();
    // Editing ended; `before` is the text it had when editing started. The view records
    // the change for undo (or removes a new box that was left empty).
    void editingFinished(TextOverlayItem *item, const QString &before);

protected:
    void focusOutEvent(QFocusEvent *event) override;
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event) override;
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;

private:
    // The font is laid out at 100 px and the item scaled, so any point size (10.5, 11.25...)
    // shows exactly; QFont pixel sizes are whole numbers.
    static constexpr qreal BaseSize = 100.0;
    qreal m_fontSize;
    Overlay::Font m_pdfFont;
    QString m_textBeforeEdit;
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
