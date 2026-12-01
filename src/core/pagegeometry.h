// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QTransform>

// Maps between a page as it is shown (rotated, cropped, origin top left, y down) and the
// page's own PDF user space (origin bottom left, y up), where content streams draw.
struct PageGeometry {
    // The CropBox in user space: left, bottom, width, height.
    QRectF cropBox;
    // The page's /Rotate, in degrees clockwise: 0, 90, 180 or 270.
    int rotation = 0;

    static PageGeometry fromBox(qreal llx, qreal lly, qreal urx, qreal ury, int rotate);

    QSizeF shownSize() const;
    QPointF toUser(QPointF shown) const;
    QPointF fromUser(QPointF user) const;

    // The matrix (for a PDF `cm`) that draws upright content into `shownRect`: local
    // coordinates have their origin at the box's bottom left, x to the right, y up, in points.
    QTransform overlayMatrix(const QRectF &shownRect) const;
};
