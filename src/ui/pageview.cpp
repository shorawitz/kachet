// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pageview.h"
#include "overlayitems.h"
#include "undocommands.h"

#include <QGraphicsDropShadowEffect>
#include <QGraphicsPixmapItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QCryptographicHash>
#include <QDragEnterEvent>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QScrollBar>
#include <QStyleOptionGraphicsItem>
#include <QUndoStack>
#include <QWheelEvent>

#include <KLocalizedString>

#include <poppler-qt6.h>

using namespace Qt::StringLiterals;

namespace
{
constexpr qreal PageGap = 16.0;
constexpr qreal SignatureWidth = 144.0; // 2 inches
// Nothing on a form needs more than ~300 dpi at 4 inches wide.
constexpr int MaxImageWidth = 1200;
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
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        updateCurrentPage();
        if (!m_renderTimer.isActive())
            m_renderTimer.start(40);
    });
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
        pixmap->setZValue(-1);
        m_pages.append(item);
        m_pictures.append(pixmap);
        m_renderedScale.append(0);
    }
    layoutPages();
    renderPages();
    m_currentPage = -1;
    updateCurrentPage();
    Q_EMIT pagesChanged();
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
    m_pictures.clear();
    m_renderedScale.clear();
    m_thumbnailBase.clear();
    m_document.reset();
    m_currentPage = -1;
    Q_EMIT pagesChanged();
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
    const qreal scale = m_zoom * devicePixelRatioF();
    const QRectF shown = mapToScene(viewport()->rect()).boundingRect();
    const qreal screen = shown.height();
    const QRectF near = shown.adjusted(0, -screen, 0, screen);       // render these
    const QRectF far = shown.adjusted(0, -3 * screen, 0, 3 * screen); // keep these
    for (qsizetype i = 0; i < m_pages.size(); ++i) {
        const QRectF area = m_pages.at(i)->sceneBoundingRect();
        QGraphicsPixmapItem *picture = m_pictures.at(i);
        if (area.intersects(near)) {
            if (qFuzzyCompare(m_renderedScale.at(i), scale))
                continue;
            std::unique_ptr<Poppler::Page> page = m_document->page(int(i));
            if (!page)
                continue;
            picture->setPixmap(QPixmap::fromImage(page->renderToImage(72.0 * scale, 72.0 * scale)));
            picture->setScale(1.0 / scale);
            m_renderedScale[i] = scale;
        } else if (!area.intersects(far) && m_renderedScale.at(i) > 0) {
            picture->setPixmap(QPixmap());
            m_renderedScale[i] = 0;
        }
    }
}

int PageView::renderedPageCount() const
{
    return int(std::count_if(m_renderedScale.cbegin(), m_renderedScale.cend(), [](qreal s) {
        return s > 0;
    }));
}

QSizeF PageView::pageSize(int page) const
{
    return page >= 0 && page < m_pages.size() ? m_pages.at(page)->rect().size() : QSizeF();
}

void PageView::updateCurrentPage()
{
    if (m_pages.isEmpty())
        return;
    // The page under a point a third of the way down the window; between pages, the next.
    const QPointF probe = mapToScene(QPoint(viewport()->width() / 2, viewport()->height() / 3));
    int page = int(m_pages.size()) - 1;
    for (qsizetype i = 0; i < m_pages.size(); ++i) {
        if (probe.y() < m_pages.at(i)->sceneBoundingRect().bottom()) {
            page = int(i);
            break;
        }
    }
    if (page != m_currentPage) {
        m_currentPage = page;
        Q_EMIT currentPageChanged(page);
    }
}

void PageView::goToPage(int page)
{
    if (page < 0 || page >= m_pages.size())
        return;
    // Put the page's top edge (and a little of the gap above it) at the top of the window.
    const QPoint top = mapFromScene(m_pages.at(page)->scenePos() - QPointF(0, PageGap / 2));
    verticalScrollBar()->setValue(verticalScrollBar()->value() + top.y());
    renderPages();
    if (page != m_currentPage) {
        m_currentPage = page;
        Q_EMIT currentPageChanged(page);
    }
}

QImage PageView::thumbnail(int page, int width) const
{
    if (!m_document || page < 0 || page >= m_pages.size() || width <= 0)
        return {};
    if (width != m_thumbnailWidth) {
        m_thumbnailBase.clear();
        m_thumbnailWidth = width;
    }
    const QRectF area = m_pages.at(page)->rect();
    const qreal scale = width / area.width();
    QImage base = m_thumbnailBase.value(page);
    if (base.isNull()) {
        std::unique_ptr<Poppler::Page> p = m_document->page(page);
        if (!p)
            return {};
        base = p->renderToImage(72.0 * scale, 72.0 * scale).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        m_thumbnailBase.insert(page, base);
    }

    // What was added, painted straight from the items with no selection or focus shown.
    QImage image = base.copy();
    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
    const QStyleOptionGraphicsItem plain;
    for (QGraphicsItem *child : m_pages.at(page)->childItems()) {
        if (!child->isVisible() || (child->type() != TextOverlayItem::Type && child->type() != ImageOverlayItem::Type))
            continue;
        painter.setTransform(child->itemTransform(m_pages.at(page)) * QTransform::fromScale(scale, scale));
        child->paint(&painter, &plain, nullptr);
    }
    return image;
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

void PageView::placeImage(int page, QPointF centre, const QImage &image, const QByteArray &key)
{
    if (page < 0 || page >= m_pages.size() || image.isNull())
        return;
    scene()->clearSelection();
    ImageOverlayItem *item = createImage(page, image, key, SignatureWidth);
    item->setPos(centre - item->boundingRect().center());
    item->setSelected(true);
    m_undo->push(new AddOverlayCommand(item, i18n("Add Image"), true));
    Q_EMIT modified();
}

namespace
{
// What a drag carries that Kachet can use: the first PDF, and image files.
struct Dropped {
    QString pdf;
    QStringList images;
};

Dropped dropped(const QMimeData *mime)
{
    Dropped d;
    if (!mime || !mime->hasUrls())
        return d;
    const QList<QByteArray> formats = QImageReader::supportedImageFormats();
    for (const QUrl &url : mime->urls()) {
        if (!url.isLocalFile())
            continue;
        const QString path = url.toLocalFile();
        const QString suffix = QFileInfo(path).suffix().toLower();
        if (suffix == u"pdf"_s) {
            if (d.pdf.isEmpty())
                d.pdf = path;
        } else if (formats.contains(suffix.toLatin1())) {
            d.images << path;
        }
    }
    return d;
}
} // namespace

void PageView::dragEnterEvent(QDragEnterEvent *event)
{
    const Dropped d = dropped(event->mimeData());
    if (!d.pdf.isEmpty() || (!d.images.isEmpty() && !m_pages.isEmpty()))
        event->acceptProposedAction();
    else
        event->ignore();
}

void PageView::dragMoveEvent(QDragMoveEvent *event)
{
    const Dropped d = dropped(event->mimeData());
    // Images only land on a page; a PDF can be dropped anywhere.
    const bool onPage = pageAt(mapToScene(event->position().toPoint()), nullptr) >= 0;
    if (!d.pdf.isEmpty() || (!d.images.isEmpty() && onPage))
        event->acceptProposedAction();
    else
        event->ignore();
}

void PageView::dropEvent(QDropEvent *event)
{
    const Dropped d = dropped(event->mimeData());
    if (!d.pdf.isEmpty()) {
        event->acceptProposedAction();
        Q_EMIT pdfDropped(d.pdf);
        return;
    }
    QPointF pos;
    const int page = pageAt(mapToScene(event->position().toPoint()), &pos);
    if (page < 0 || d.images.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    // Several images: a little cascade, so they don't hide each other.
    for (qsizetype i = 0; i < d.images.size(); ++i) {
        QImageReader reader(d.images.at(i));
        reader.setAutoTransform(true); // phone photos carry their rotation in EXIF
        QImage image = reader.read();
        if (image.isNull())
            continue;
        if (image.width() > MaxImageWidth)
            image = image.scaledToWidth(MaxImageWidth, Qt::SmoothTransformation);
        QFile file(d.images.at(i));
        const QByteArray key = file.open(QIODevice::ReadOnly) ? QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha1) : QByteArray();
        placeImage(page, pos + QPointF(12, 12) * qreal(i), image, key);
    }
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
    m_renderTimer.start(120);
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

void PageView::resizeEvent(QResizeEvent *event)
{
    QGraphicsView::resizeEvent(event);
    updateCurrentPage();
    m_renderTimer.start(120);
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
