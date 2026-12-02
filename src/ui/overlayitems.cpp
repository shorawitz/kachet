// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "overlayitems.h"

#include <algorithm>
#include <utility>

#include <QCursor>
#include <QFontMetricsF>
#include <QGraphicsRectItem>
#include <QGraphicsSceneMouseEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QStyleOptionGraphicsItem>
#include <QTextCursor>
#include <QTextBlock>
#include <QTextDocument>

#include <KLocalizedString>

namespace
{
// The saved PDF uses the built-in Helvetica, which PDF readers on Linux draw with URW's
// clone: Nimbus Sans, or TeX Gyre Heros where that is what's installed (as in the
// Flatpak runtime). Liberation Sans has the same widths, but not quite the same shapes.
QFont editorFont(Overlay::Font font)
{
    QFont f;
    if (font == Overlay::Font::ZapfDingbats) {
        // URW's ZapfDingbats clone, which PDF readers on Linux use for the built-in font.
        f.setFamilies({QStringLiteral("D050000L"), QStringLiteral("Dingbats"), QStringLiteral("ZapfDingbats")});
    } else {
        f.setFamilies({QStringLiteral("Nimbus Sans"), QStringLiteral("TeX Gyre Heros"), QStringLiteral("Liberation Sans"), QStringLiteral("Arimo"), QStringLiteral("Helvetica"), QStringLiteral("Arial")});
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

TextOverlayItem::Content TextOverlayItem::content() const
{
    Content c{toPlainText(), defaultTextColor(), {}};
    // Fragments with their own colour; plain-text offsets match document positions,
    // with each paragraph break counting as the '\n' toPlainText() gives it.
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            const QTextCharFormat format = fragment.charFormat();
            if (!format.hasProperty(QTextFormat::ForegroundBrush))
                continue;
            const QColor color = format.foreground().color();
            if (color == c.color)
                continue;
            if (!c.spans.isEmpty() && c.spans.last().color == color && c.spans.last().start + c.spans.last().length == fragment.position())
                c.spans.last().length += fragment.length();
            else
                c.spans.append({fragment.position(), fragment.length(), color});
        }
    }
    return c;
}

void TextOverlayItem::setContent(const Content &c)
{
    setPlainText(c.text);
    setDefaultTextColor(c.color);
    QTextCursor cursor(document());
    for (const ColorSpan &span : c.spans) {
        cursor.setPosition(span.start);
        cursor.setPosition(span.start + span.length, QTextCursor::KeepAnchor);
        QTextCharFormat format;
        format.setForeground(span.color);
        cursor.mergeCharFormat(format);
    }
}

void TextOverlayItem::colorSelection(const QColor &color)
{
    QTextCursor cursor = textCursor();
    QTextCharFormat format;
    format.setForeground(color);
    cursor.mergeCharFormat(format);
    setTextCursor(cursor);
}

void TextOverlayItem::startEditing()
{
    m_beforeEdit = content();
    setTextInteractionFlags(Qt::TextEditorInteraction);
    setCursor(Qt::IBeamCursor);
    Q_EMIT editingStarted(this);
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
    o.spans = content().spans;
    return o;
}

void TextOverlayItem::focusOutEvent(QFocusEvent *event)
{
    QGraphicsTextItem::focusOutEvent(event);
    if (!isEditing())
        return;
    // A menu, the colour dialog or another window took the keyboard for a moment:
    // still editing, selection kept, so Text Colour can colour just the selected words.
    if (event->reason() == Qt::PopupFocusReason || event->reason() == Qt::ActiveWindowFocusReason)
        return;
    setTextInteractionFlags(Qt::NoTextInteraction);
    setCursor(Qt::SizeAllCursor);
    QTextCursor c = textCursor();
    c.clearSelection();
    setTextCursor(c);
    Q_EMIT editingFinished(this, m_beforeEdit);
}

bool TextOverlayItem::sceneEvent(QEvent *event)
{
    // A tab character can't be shown in the PDF's built-in font: Tab types nothing.
    // (QGraphicsTextItem hands Tab to its editor here, before keyPressEvent.)
    if (event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(event)->key();
        if (key == Qt::Key_Tab || key == Qt::Key_Backtab) {
            event->accept();
            return true;
        }
    }
    return QGraphicsTextItem::sceneEvent(event);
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

namespace
{
const QColor SignatureOrange(0xf6, 0x74, 0x00);
}

SignatureBoxItem::SignatureBoxItem(const QRectF &box, QGraphicsItem *parent)
    : QGraphicsObject(parent)
    , m_size(box.size())
{
    setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges | ItemIsFocusable);
    setAcceptHoverEvents(true);
    setZValue(20); // over everything added, as the signature will be
    setPos(box.topLeft());
}

QRectF SignatureBoxItem::pageRect() const
{
    if (const auto *page = qgraphicsitem_cast<const QGraphicsRectItem *>(parentItem()))
        return page->rect();
    return QRectF(QPointF(), QSizeF(1e6, 1e6));
}

void SignatureBoxItem::setSize(const QSizeF &size)
{
    // Not smaller than the label needs, nor past the page's edge.
    const QRectF page = pageRect();
    const QSizeF sized(std::clamp(size.width(), minimumSize().width(), std::max(minimumSize().width(), page.right() - pos().x())),
                       std::clamp(size.height(), minimumSize().height(), std::max(minimumSize().height(), page.bottom() - pos().y())));
    if (sized == m_size)
        return;
    prepareGeometryChange();
    m_size = sized;
    update();
}

QRectF SignatureBoxItem::boundingRect() const
{
    return QRectF(QPointF(0, 0), m_size);
}

QRectF SignatureBoxItem::handleRect() const
{
    const qreal s = std::max(6.0, std::min(m_size.width(), m_size.height()) * 0.15);
    return QRectF(m_size.width() - s, m_size.height() - s, s, s);
}

void SignatureBoxItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *)
{
    const QRectF rect = boundingRect();
    painter->fillRect(rect, QColor(SignatureOrange.red(), SignatureOrange.green(), SignatureOrange.blue(), 30));
    QPen pen(SignatureOrange, 1.5, (option->state & QStyle::State_Selected) ? Qt::SolidLine : Qt::DashLine);
    pen.setCosmetic(true);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(rect);

    QFont font = painter->font();
    font.setPointSizeF(std::clamp(m_size.height() * 0.22, 5.0, 11.0));
    painter->setFont(font);
    painter->setPen(SignatureOrange.darker(130));
    const QRectF label = rect.adjusted(4, 2, -4, -2);
    const QString text = i18nc("@info on the box where a digital signature goes", "Digital signature\nDouble-click to sign");
    painter->drawText(label, Qt::AlignCenter | Qt::TextWordWrap, text);

    if (option->state & QStyle::State_Selected)
        painter->fillRect(handleRect(), SignatureOrange);
}

void SignatureBoxItem::mousePressEvent(QGraphicsSceneMouseEvent *event)
{
    m_resizing = isSelected() && handleRect().contains(event->pos());
    if (m_resizing) {
        m_grabOffset = boundingRect().bottomRight() - event->pos();
        event->accept();
        return;
    }
    QGraphicsObject::mousePressEvent(event);
}

void SignatureBoxItem::mouseMoveEvent(QGraphicsSceneMouseEvent *event)
{
    if (!m_resizing) {
        QGraphicsObject::mouseMoveEvent(event);
        return;
    }
    // Any shape: signature fields come in all sizes.
    const QPointF corner = event->pos() + m_grabOffset;
    setSize(QSizeF(corner.x(), corner.y()));
}

void SignatureBoxItem::mouseReleaseEvent(QGraphicsSceneMouseEvent *event)
{
    m_resizing = false;
    QGraphicsObject::mouseReleaseEvent(event);
    if (std::exchange(m_signOnRelease, false)) {
        // Only once the click is over: the signing dialog opening mid-click would leave
        // the box holding the mouse, stuck, after the dialog closes.
        ungrabMouse();
        QMetaObject::invokeMethod(this, &SignatureBoxItem::signRequested, Qt::QueuedConnection);
    }
}

void SignatureBoxItem::mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event)
{
    event->accept();
    m_signOnRelease = true;
}

void SignatureBoxItem::hoverMoveEvent(QGraphicsSceneHoverEvent *event)
{
    setCursor(isSelected() && handleRect().contains(event->pos()) ? Qt::SizeFDiagCursor : Qt::SizeAllCursor);
    QGraphicsObject::hoverMoveEvent(event);
}

QVariant SignatureBoxItem::itemChange(GraphicsItemChange change, const QVariant &value)
{
    if (change == ItemPositionChange) {
        // Kept whole on the page.
        const QRectF page = pageRect();
        const QPointF p = value.toPointF();
        return QPointF(std::clamp(p.x(), page.left(), std::max(page.left(), page.right() - m_size.width())),
                       std::clamp(p.y(), page.top(), std::max(page.top(), page.bottom() - m_size.height())));
    }
    return QGraphicsObject::itemChange(change, value);
}
