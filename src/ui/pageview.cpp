// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pageview.h"
#include "overlayitems.h"

#include <QGraphicsDropShadowEffect>
#include <QGraphicsPixmapItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QKeyEvent>
#include <QScrollBar>
#include <QWheelEvent>

#include <poppler-qt6.h>

namespace
{
constexpr qreal PageGap = 16.0;
constexpr qreal SignatureWidth = 144.0; // 2 inches
}

PageView::PageView(QWidget *parent)
    : QGraphicsView(parent)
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

TextOverlayItem *PageView::addText(int page, QPointF pos)
{
    auto *item = new TextOverlayItem(m_textSize, m_pages.at(page));
    // Put the click on the first line's middle, which is where people aim.
    item->setPos(pos - QPointF(0, m_textSize * 0.6));
    connect(item, &TextOverlayItem::changed, this, &PageView::modified);
    connect(item, &TextOverlayItem::emptied, this, [this](TextOverlayItem *empty) {
        empty->deleteLater();
        Q_EMIT modified();
    });
    return item;
}

QList<Overlay> PageView::overlays() const
{
    QList<Overlay> list;
    for (QGraphicsRectItem *page : m_pages) {
        const int index = page->data(0).toInt();
        for (QGraphicsItem *child : page->childItems()) {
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

void PageView::disarm()
{
    m_tool = Tool::Select;
    m_armedImage = QImage();
    m_armedKey.clear();
    viewport()->unsetCursor();
}

void PageView::removeSelected()
{
    const QList<QGraphicsItem *> selected = scene()->selectedItems();
    for (QGraphicsItem *item : selected) {
        if (item->type() == TextOverlayItem::Type || item->type() == ImageOverlayItem::Type) {
            scene()->removeItem(item);
            delete item;
        }
    }
    if (!selected.isEmpty())
        Q_EMIT modified();
}

void PageView::changeSelectedTextSize(qreal delta)
{
    bool any = false;
    for (QGraphicsItem *item : scene()->selectedItems()) {
        if (auto *text = qgraphicsitem_cast<TextOverlayItem *>(item)) {
            text->setFontSize(text->fontSize() + delta);
            m_textSize = text->fontSize();
            any = true;
        }
    }
    if (!any)
        m_textSize = qBound(4.0, m_textSize + delta, 72.0);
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
            } else {
                auto *item = new ImageOverlayItem(m_armedImage, m_armedKey, SignatureWidth, m_pages.at(page));
                // Centre the signature on the click.
                item->setPos(pos - item->boundingRect().center());
                item->setSelected(true);
                connect(item, &ImageOverlayItem::changed, this, &PageView::modified);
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
