// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pageview.h"
#include "overlayitems.h"
#include "undocommands.h"

#include <QGraphicsDropShadowEffect>
#include <QGraphicsPixmapItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QKeyEvent>
#include <QScrollBar>
#include <QUndoStack>
#include <QWheelEvent>

#include <KLocalizedString>

#include <poppler-qt6.h>

namespace
{
constexpr qreal PageGap = 16.0;
constexpr qreal SignatureWidth = 144.0; // 2 inches
}

PageView::PageView(QWidget *parent)
    : QGraphicsView(parent)
    , m_undo(new QUndoStack(this))
{
    setScene(new QGraphicsScene(this));
    setBackgroundBrush(palette().color(QPalette::Window).darker(108));
    setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
    setDragMode(QGraphicsView::NoDrag);
    setAlignment(Qt::AlignHCenter | Qt::AlignTop);

    // Re-rendering every page is the slow part of zooming; wait until it settles.
    m_renderTimer.setSingleShot(true);
    m_renderTimer.setInterval(120);
    connect(&m_renderTimer, &QTimer::timeout, this, &PageView::renderPages);
}

PageView::~PageView() = default;

bool PageView::load(const QByteArray &pdf, QString *error)
{
    std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(pdf);
    if (!doc || doc->isLocked()) {
        if (error)
            *error = doc ? QStringLiteral("The document is password protected.") : QStringLiteral("This file isn't a PDF Kachet can read.");
        return false;
    }
    doc->setRenderHint(Poppler::Document::Antialiasing);
    doc->setRenderHint(Poppler::Document::TextAntialiasing);

    clear();
    m_document = std::move(doc);
    for (int i = 0; i < m_document->numPages(); ++i) {
        std::unique_ptr<Poppler::Page> page = m_document->page(i);
        const QSizeF size = page ? page->pageSizeF() : QSizeF(612, 792);
        auto *item = new QGraphicsRectItem(QRectF(QPointF(0, 0), size));
        item->setBrush(Qt::white);
        item->setPen(Qt::NoPen);
        item->setData(0, i);
        auto *shadow = new QGraphicsDropShadowEffect;
        shadow->setBlurRadius(8);
        shadow->setOffset(0, 1);
        shadow->setColor(QColor(0, 0, 0, 80));
        item->setGraphicsEffect(shadow);
        scene()->addItem(item);
        auto *pixmap = new QGraphicsPixmapItem(item);
        pixmap->setTransformationMode(Qt::SmoothTransformation);
        m_pages.append(item);
    }
    layoutPages();
    renderPages();
    return true;
}

void PageView::clear()
{
    disarm();
    // Commands point at items in the scene; drop them first.
    m_undo->clear();
    m_positionsAtPress.clear();
    m_editing = nullptr;
    scene()->clear();
    m_pages.clear();
    m_document.reset();
}

void PageView::layoutPages()
{
    qreal y = PageGap;
    qreal widest = 0;
    for (QGraphicsRectItem *page : std::as_const(m_pages))
        widest = std::max(widest, page->rect().width());
    for (QGraphicsRectItem *page : std::as_const(m_pages)) {
        page->setPos((widest - page->rect().width()) / 2, y);
        y += page->rect().height() + PageGap;
    }
    scene()->setSceneRect(QRectF(-PageGap, 0, widest + 2 * PageGap, y));
}

void PageView::renderPages()
{
    if (!m_document)
        return;
    const qreal dpr = devicePixelRatioF();
    const qreal dpi = 72.0 * m_zoom * dpr;
    for (QGraphicsRectItem *item : std::as_const(m_pages)) {
        std::unique_ptr<Poppler::Page> page = m_document->page(item->data(0).toInt());
        if (!page)
            continue;
        const QImage image = page->renderToImage(dpi, dpi);
        auto *pixmap = static_cast<QGraphicsPixmapItem *>(item->childItems().constFirst());
        pixmap->setPixmap(QPixmap::fromImage(image));
        pixmap->setScale(1.0 / (m_zoom * dpr));
        pixmap->setZValue(-1);
    }
}

int PageView::pageAt(QPointF scenePos, QPointF *pagePos) const
{
    for (QGraphicsRectItem *page : m_pages) {
        const QPointF p = page->mapFromScene(scenePos);
        if (page->rect().contains(p)) {
            if (pagePos)
                *pagePos = p;
            return page->data(0).toInt();
        }
    }
    return -1;
}

TextOverlayItem *PageView::createText(int page, qreal fontSize, Overlay::Font font)
{
    auto *item = new TextOverlayItem(fontSize, font, m_pages.at(page));
    item->setDefaultTextColor(m_textColor);
    item->setData(0, false);
    connect(item, &TextOverlayItem::changed, this, &PageView::modified);
    connect(item, &TextOverlayItem::editingStarted, this, [this](TextOverlayItem *editing) {
        m_editing = editing;
    });
    connect(item, &TextOverlayItem::editingFinished, this, &PageView::textEditingFinished);
    return item;
}

ImageOverlayItem *PageView::createImage(int page, const QImage &image, const QByteArray &key, qreal width)
{
    auto *item = new ImageOverlayItem(image, key, width, m_pages.at(page));
    connect(item, &ImageOverlayItem::changed, this, &PageView::modified);
    connect(item, &ImageOverlayItem::resized, this, [this](ImageOverlayItem *resized, const QSizeF &before) {
        m_undo->push(new ResizeImageCommand(resized, before));
    });
    return item;
}

TextOverlayItem *PageView::addText(int page, QPointF pos, Overlay::Font font)
{
    TextOverlayItem *item = createText(page, m_textSize, font);
    // Put the click on the first line's middle, which is where people aim.
    item->setPos(pos - QPointF(0, m_textSize * 0.6));
    item->setData(0, true); // new: goes on the undo stack once something is typed
    return item;
}

ImageOverlayItem *PageView::addImage(int page, QPointF centre)
{
    ImageOverlayItem *item = createImage(page, m_armedImage, m_armedKey, SignatureWidth);
    item->setPos(centre - item->boundingRect().center());
    m_undo->push(new AddOverlayCommand(item, i18n("Add Image"), true));
    return item;
}

void PageView::restoreOverlays(const QList<Overlay> &overlays)
{
    for (const Overlay &o : overlays) {
        if (o.page < 0 || o.page >= m_pages.size())
            continue;
        if (o.kind == Overlay::Kind::Image) {
            createImage(o.page, o.image, o.imageKey, o.rect.width())->setPos(o.rect.topLeft());
        } else {
            TextOverlayItem *item = createText(o.page, o.fontSize, o.font);
            item->setContent({o.text, o.color, o.spans});
            // Line the first baseline up with where the saved text's sits, whatever
            // metrics the box was saved with.
            const qreal baseline = o.rect.top() + o.fontSize * o.ascent;
            item->setPos(o.rect.left(), baseline - o.fontSize * item->toOverlay(o.page).ascent);
        }
    }
}

void PageView::textEditingFinished(TextOverlayItem *item, const TextOverlayItem::Content &before)
{
    if (m_editing == item)
        m_editing = nullptr;
    const bool isNew = item->data(0).toBool();
    const TextOverlayItem::Content after = item->content();
    if (isNew) {
        if (after.text.trimmed().isEmpty()) {
            // Placed and left empty: never part of the document, nothing to undo.
            // Hide it now so no selection or drag in progress can pick it up.
            item->setSelected(false);
            item->setVisible(false);
            item->deleteLater();
        } else {
            item->setData(0, false);
            m_undo->push(new AddOverlayCommand(item, i18n("Add Text"), true));
        }
    } else if (after != before) {
        m_undo->push(new EditTextCommand(item, before));
    }
    Q_EMIT modified();
}

QList<QGraphicsItem *> PageView::selectedOverlays() const
{
    QList<QGraphicsItem *> list;
    for (QGraphicsItem *item : scene()->selectedItems())
        if (item->isVisible() && (item->type() == TextOverlayItem::Type || item->type() == ImageOverlayItem::Type))
            list.append(item);
    return list;
}

QList<Overlay> PageView::overlays() const
{
    QList<Overlay> list;
    for (QGraphicsRectItem *page : m_pages) {
        const int index = page->data(0).toInt();
        for (QGraphicsItem *child : page->childItems()) {
            if (!child->isVisible())
                continue; // removed, kept for undo
            if (auto *text = qgraphicsitem_cast<TextOverlayItem *>(child)) {
                if (!text->toPlainText().trimmed().isEmpty())
                    list.append(text->toOverlay(index));
            } else if (auto *image = qgraphicsitem_cast<ImageOverlayItem *>(child)) {
                list.append(image->toOverlay(index));
            }
        }
    }
    return list;
}

bool PageView::hasOverlays() const
{
    return !overlays().isEmpty();
}

void PageView::armText()
{
    m_tool = Tool::Text;
    viewport()->setCursor(Qt::IBeamCursor);
}

void PageView::armImage(const QImage &image, const QByteArray &key)
{
    m_tool = Tool::Image;
    m_armedImage = image;
    m_armedKey = key;
    viewport()->setCursor(Qt::CrossCursor);
}

void PageView::armMark(const QString &glyph, const QString &undoText)
{
    m_tool = Tool::Mark;
    m_armedText = glyph;
    m_armedUndoText = undoText;
    viewport()->setCursor(Qt::CrossCursor);
}

void PageView::armStamp(const QString &text, const QString &undoText)
{
    m_tool = Tool::Stamp;
    m_armedText = text;
    m_armedUndoText = undoText;
    viewport()->setCursor(Qt::IBeamCursor);
}

void PageView::disarm()
{
    m_tool = Tool::Select;
    m_armedImage = QImage();
    m_armedKey.clear();
    m_armedText.clear();
    m_armedUndoText.clear();
    viewport()->unsetCursor();
}

void PageView::removeSelected()
{
    const QList<QGraphicsItem *> selected = selectedOverlays();
    if (selected.isEmpty())
        return;
    m_undo->push(new RemoveOverlaysCommand(selected));
    Q_EMIT modified();
}

void PageView::setTextColor(const QColor &color)
{
    m_textColor = color;
    // Typing in a box: colour the selected words (or what comes next). The change is
    // part of the typing, and undoes with it.
    if (m_editing && m_editing->isEditing() && m_editing->isVisible()) {
        if (!m_editing->isMark())
            m_editing->colorSelection(color);
        return;
    }
    QList<TextOverlayItem *> texts;
    for (QGraphicsItem *item : selectedOverlays())
        if (auto *text = qgraphicsitem_cast<TextOverlayItem *>(item); text && text->defaultTextColor() != color)
            texts.append(text);
    if (!texts.isEmpty()) {
        m_undo->push(new TextColorCommand(texts, color));
        Q_EMIT modified();
    }
}

void PageView::changeSelectedTextSize(qreal delta)
{
    QList<TextOverlayItem *> texts;
    for (QGraphicsItem *item : selectedOverlays())
        if (auto *text = qgraphicsitem_cast<TextOverlayItem *>(item))
            texts.append(text);
    if (texts.isEmpty()) {
        m_textSize = qBound(4.0, m_textSize + delta, 72.0);
        return;
    }
    m_undo->push(new TextSizeCommand(texts, delta));
    m_textSize = texts.constFirst()->fontSize();
}

void PageView::setZoom(qreal zoom)
{
    zoom = qBound(0.25, zoom, 6.0);
    if (qFuzzyCompare(zoom, m_zoom))
        return;
    m_zoom = zoom;
    setTransform(QTransform::fromScale(m_zoom, m_zoom));
    m_renderTimer.start();
    Q_EMIT zoomChanged(m_zoom);
}

void PageView::zoomIn()
{
    setZoom(m_zoom * 1.2);
}

void PageView::zoomOut()
{
    setZoom(m_zoom / 1.2);
}

void PageView::fitWidth()
{
    if (m_pages.isEmpty())
        return;
    const qreal available = viewport()->width() - 2 * PageGap - verticalScrollBar()->sizeHint().width();
    setZoom(available / scene()->sceneRect().width());
}

void PageView::mousePressEvent(QMouseEvent *event)
{
    if (m_tool != Tool::Select && event->button() == Qt::LeftButton) {
        QPointF pos;
        const int page = pageAt(mapToScene(event->position().toPoint()), &pos);
        if (page >= 0) {
            scene()->clearSelection();
            if (m_tool == Tool::Text) {
                TextOverlayItem *item = addText(page, pos);
                item->setSelected(true);
                item->startEditing();
            } else if (m_tool == Tool::Mark || m_tool == Tool::Stamp) {
                const bool mark = m_tool == Tool::Mark;
                TextOverlayItem *item = addText(page, pos, mark ? Overlay::Font::ZapfDingbats : Overlay::Font::Helvetica);
                item->setPlainText(m_armedText);
                item->setData(0, false);
                if (mark) // centre the mark on the click, so it lands in the box clicked
                    item->setPos(pos - item->mapRectToParent(item->boundingRect()).center() + item->pos());
                item->setSelected(true);
                m_undo->push(new AddOverlayCommand(item, m_armedUndoText, true));
            } else {
                addImage(page, pos)->setSelected(true); // centred on the click
            }
            disarm();
            Q_EMIT modified();
            event->accept();
            return;
        }
    }
    if (event->button() == Qt::RightButton || event->button() == Qt::LeftButton)
        disarm();
    QGraphicsView::mousePressEvent(event);
    // Remember where the selection started, so a drag becomes one undoable move.
    m_positionsAtPress.clear();
    if (event->button() == Qt::LeftButton)
        for (QGraphicsItem *item : selectedOverlays())
            m_positionsAtPress.insert(item, item->pos());
}

void PageView::mouseReleaseEvent(QMouseEvent *event)
{
    QGraphicsView::mouseReleaseEvent(event);
    QHash<QGraphicsItem *, QPointF> before;
    QHash<QGraphicsItem *, QPointF> after;
    for (auto it = m_positionsAtPress.constBegin(); it != m_positionsAtPress.constEnd(); ++it) {
        if (it.key()->pos() != it.value()) {
            before.insert(it.key(), it.value());
            after.insert(it.key(), it.key()->pos());
        }
    }
    m_positionsAtPress.clear();
    if (!before.isEmpty())
        m_undo->push(new MoveOverlaysCommand(before, after));
}

void PageView::focusInEvent(QFocusEvent *event)
{
    QGraphicsView::focusInEvent(event);
    // Back from a menu or the colour dialog while typing in a box: the scene doesn't hand
    // the keyboard back to the box by itself, so do it, selection and all.
    if (m_editing && m_editing->isEditing() && scene()->focusItem() != m_editing)
        m_editing->setFocus(event->reason());
}

void PageView::keyPressEvent(QKeyEvent *event)
{
    auto *editing = qgraphicsitem_cast<TextOverlayItem *>(scene()->focusItem());
    const bool typing = editing && editing->textInteractionFlags() != Qt::NoTextInteraction;
    if (!typing && (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace)) {
        removeSelected();
        return;
    }
    if (event->key() == Qt::Key_Escape) {
        disarm();
        if (typing)
            editing->clearFocus();
        return;
    }
    QGraphicsView::keyPressEvent(event);
}

void PageView::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier) {
        event->angleDelta().y() > 0 ? zoomIn() : zoomOut();
        event->accept();
        return;
    }
    QGraphicsView::wheelEvent(event);
}
