// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "overlayitems.h"

#include <QCursor>
#include <QFontMetricsF>
#include <QGraphicsSceneMouseEvent>
#include <QPainter>
#include <QStyleOptionGraphicsItem>
#include <QTextCursor>
#include <QTextDocument>

namespace
{
// Liberation Sans has the same widths as Helvetica, which the saved PDF uses.
QFont editorFont(Overlay::Font font)
{
    QFont f;
    if (font == Overlay::Font::ZapfDingbats) {
        // URW's ZapfDingbats clone, which PDF readers on Linux use for the built-in font.
        f.setFamilies({QStringLiteral("D050000L"), QStringLiteral("Dingbats"), QStringLiteral("ZapfDingbats")});
    } else {
        f.setFamilies({QStringLiteral("Nimbus Sans"), QStringLiteral("Liberation Sans"), QStringLiteral("Arimo"), QStringLiteral("Helvetica"), QStringLiteral("Arial")});
    }
    f.setPixelSize(100);
    f.setHintingPreference(QFont::PreferNoHinting);
    f.setKerning(false); // the PDF text isn't kerned either
    return f;
}

void drawSelection(QPainter *painter, const QRectF &rect, qreal scale)
{
    QPen pen(QColor(0x3d, 0xae, 0xe9), 1.0 / scale, Qt::DashLine);
    pen.setCosmetic(true);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(rect);
}
} // namespace

TextOverlayItem::TextOverlayItem(qreal fontSize, Overlay::Font font, QGraphicsItem *parent)
    : QGraphicsTextItem(parent)
    , m_fontSize(fontSize)
    , m_pdfFont(font)
{
    setFont(editorFont(font));
    document()->setDocumentMargin(0);
    setDefaultTextColor(Qt::black);
    setFlags(ItemIsMovable | ItemIsSelectable | ItemIsFocusable | ItemSendsGeometryChanges);
    setScale(m_fontSize / BaseSize);
    // Four-way arrow: the box can be dragged. While typing, an I-beam instead.
    setCursor(Qt::SizeAllCursor);
    setAcceptHoverEvents(true);
    connect(document(), &QTextDocument::contentsChanged, this, &TextOverlayItem::changed);
}

void TextOverlayItem::setFontSize(qreal size)
{
    m_fontSize = qBound(4.0, size, 72.0);
    setScale(m_fontSize / BaseSize);
    Q_EMIT changed();
}

void TextOverlayItem::startEditing()
{
    m_textBeforeEdit = toPlainText();
    setTextInteractionFlags(Qt::TextEditorInteraction);
    setCursor(Qt::IBeamCursor);
    setFocus(Qt::MouseFocusReason);
    QTextCursor c = textCursor();
    c.movePosition(QTextCursor::End);
    setTextCursor(c);
}

Overlay TextOverlayItem::toOverlay(int page) const
{
    const QFontMetricsF fm(font());
    Overlay o;
    o.kind = Overlay::Kind::Text;
    o.page = page;
    o.rect = mapRectToParent(boundingRect());
    o.text = toPlainText();
    o.font = m_pdfFont;
    o.fontSize = m_fontSize;
    o.ascent = fm.ascent() / BaseSize;
    o.lineHeight = fm.height() / BaseSize;
    o.color = defaultTextColor();
    return o;
}

void TextOverlayItem::focusOutEvent(QFocusEvent *event)
{
    QGraphicsTextItem::focusOutEvent(event);
    if (!isEditing())
        return;
    setTextInteractionFlags(Qt::NoTextInteraction);
    setCursor(Qt::SizeAllCursor);
    QTextCursor c = textCursor();
    c.clearSelection();
    setTextCursor(c);
    Q_EMIT editingFinished(this, m_textBeforeEdit);
}

void TextOverlayItem::mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event)
{
    if (!isMark() && !isEditing())
        startEditing();
    QGraphicsTextItem::mouseDoubleClickEvent(event);
}

QVariant TextOverlayItem::itemChange(GraphicsItemChange change, const QVariant &value)
{
    if (change == ItemPositionHasChanged)
        Q_EMIT changed();
    return QGraphicsTextItem::itemChange(change, value);
}

ImageOverlayItem::ImageOverlayItem(const QImage &image, const QByteArray &key, qreal width, QGraphicsItem *parent)
    : QGraphicsObject(parent)
    , m_image(image)
    , m_key(key)
    , m_size(width, image.isNull() ? width : width * image.height() / image.width())
{
    setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
    setAcceptHoverEvents(true);
}

void ImageOverlayItem::setSize(const QSizeF &size)
{
    prepareGeometryChange();
    m_size = size;
    update();
    Q_EMIT changed();
}

QRectF ImageOverlayItem::boundingRect() const
{
    return QRectF(QPointF(0, 0), m_size);
}

QRectF ImageOverlayItem::handleRect() const
{
    const qreal s = std::max(6.0, std::min(m_size.width(), m_size.height()) * 0.15);
    return QRectF(m_size.width() - s, m_size.height() - s, s, s);
}

void ImageOverlayItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *)
{
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawImage(boundingRect(), m_image);
    if (option->state & QStyle::State_Selected) {
        const qreal scale = painter->worldTransform().m11();
        drawSelection(painter, boundingRect(), scale);
        painter->fillRect(handleRect(), QColor(0x3d, 0xae, 0xe9));
    }
}

Overlay ImageOverlayItem::toOverlay(int page) const
{
    Overlay o;
    o.kind = Overlay::Kind::Image;
    o.page = page;
    o.rect = mapRectToParent(boundingRect());
    o.image = m_image;
    o.imageKey = m_key;
    return o;
}

void ImageOverlayItem::mousePressEvent(QGraphicsSceneMouseEvent *event)
{
    m_resizing = isSelected() && handleRect().contains(event->pos());
    if (m_resizing) {
        m_sizeAtPress = m_size;
        event->accept();
        return;
    }
    QGraphicsObject::mousePressEvent(event);
}

void ImageOverlayItem::mouseMoveEvent(QGraphicsSceneMouseEvent *event)
{
    if (!m_resizing) {
        QGraphicsObject::mouseMoveEvent(event);
        return;
    }
    // Resize from the bottom right corner, keeping the image's proportions.
    const qreal ratio = m_size.height() / m_size.width();
    const qreal width = std::max(12.0, event->pos().x());
    setSize(QSizeF(width, width * ratio));
}

void ImageOverlayItem::mouseReleaseEvent(QGraphicsSceneMouseEvent *event)
{
    if (m_resizing && m_size != m_sizeAtPress)
        Q_EMIT resized(this, m_sizeAtPress);
    m_resizing = false;
    QGraphicsObject::mouseReleaseEvent(event);
}

void ImageOverlayItem::hoverMoveEvent(QGraphicsSceneHoverEvent *event)
{
    setCursor(isSelected() && handleRect().contains(event->pos()) ? Qt::SizeFDiagCursor : Qt::SizeAllCursor);
    QGraphicsObject::hoverMoveEvent(event);
}

QVariant ImageOverlayItem::itemChange(GraphicsItemChange change, const QVariant &value)
{
    if (change == ItemPositionHasChanged)
        Q_EMIT changed();
    return QGraphicsObject::itemChange(change, value);
}
