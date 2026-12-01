// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pagegeometry.h"

#include <QtMath>

#include <algorithm>

PageGeometry PageGeometry::fromBox(qreal llx, qreal lly, qreal urx, qreal ury, int rotate)
{
    PageGeometry g;
    g.cropBox = QRectF(std::min(llx, urx), std::min(lly, ury), std::abs(urx - llx), std::abs(ury - lly));
    // /Rotate must be a multiple of 90; anything else is treated as the nearest one.
    const int quarter = qRound(rotate / 90.0);
    g.rotation = ((quarter % 4) + 4) % 4 * 90;
    return g;
}

QSizeF PageGeometry::shownSize() const
{
    return (rotation == 90 || rotation == 270) ? cropBox.size().transposed() : cropBox.size();
}

QPointF PageGeometry::toUser(QPointF shown) const
{
    const qreal w = cropBox.width();
    const qreal h = cropBox.height();
    // First undo the rotation, giving a point on the unrotated page (origin top left, y down).
    qreal px = shown.x();
    qreal py = shown.y();
    switch (rotation) {
    case 90:
        px = shown.y();
        py = h - shown.x();
        break;
    case 180:
        px = w - shown.x();
        py = h - shown.y();
        break;
    case 270:
        px = w - shown.y();
        py = shown.x();
        break;
    default:
        break;
    }
    return {cropBox.left() + px, cropBox.top() + h - py};
}

QPointF PageGeometry::fromUser(QPointF user) const
{
    const qreal w = cropBox.width();
    const qreal h = cropBox.height();
    // Point on the unrotated page (origin top left, y down), then apply the rotation.
    const qreal px = user.x() - cropBox.left();
    const qreal py = cropBox.top() + h - user.y();
    switch (rotation) {
    case 90:
        return {h - py, px};
    case 180:
        return {w - px, h - py};
    case 270:
        return {py, w - px};
    default:
        return {px, py};
    }
}

QTransform PageGeometry::overlayMatrix(const QRectF &shownRect) const
{
    const QPointF origin = toUser(shownRect.bottomLeft());
    const QPointF right = toUser(shownRect.bottomLeft() + QPointF(1, 0)) - origin;
    const QPointF up = toUser(shownRect.bottomLeft() - QPointF(0, 1)) - origin;
    return QTransform(right.x(), right.y(), up.x(), up.y(), origin.x(), origin.y());
}
