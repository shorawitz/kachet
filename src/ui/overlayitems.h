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

    explicit TextOverlayItem(qreal fontSize, QGraphicsItem *parent = nullptr);

    qreal fontSize() const { return m_fontSize; }
    void setFontSize(qreal size);
    void startEditing();
    Overlay toOverlay(int page) const;

Q_SIGNALS:
    void changed();
    // Editing ended with nothing typed; the view removes the item.
    void emptied(TextOverlayItem *item);

protected:
    void focusOutEvent(QFocusEvent *event) override;
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event) override;
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;

private:
    // The font is laid out at 100 px and the item scaled, so any point size (10.5, 11.25...)
    // shows exactly; QFont pixel sizes are whole numbers.
    static constexpr qreal BaseSize = 100.0;
    qreal m_fontSize;
};

class ImageOverlayItem : public QGraphicsObject
{
    Q_OBJECT
public:
    enum { Type = UserType + 2 };
    int type() const override { return Type; }

    ImageOverlayItem(const QImage &image, const QByteArray &key, qreal width, QGraphicsItem *parent = nullptr);

    QRectF boundingRect() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;
    Overlay toOverlay(int page) const;

Q_SIGNALS:
    void changed();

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
};
