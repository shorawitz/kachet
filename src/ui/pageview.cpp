// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pageview.h"
#include "formfields.h"
#include "overlayitems.h"
#include "undocommands.h"
#include "fieldcalc.h"
#include "fieldformat.h"
#include "pdfinspector.h"

// Qt tells the kinds of item apart by these numbers (qgraphicsitem_cast): each must differ.
static_assert([] {
    constexpr int types[] = {TextOverlayItem::Type, ImageOverlayItem::Type, FormFieldItem::Type, SignatureBoxItem::Type};
    for (int i = 0; i < 4; ++i)
        for (int j = i + 1; j < 4; ++j)
            if (types[i] == types[j])
                return false;
    return true;
}());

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

#include <QBuffer>
#include <QCursor>
#include <QGraphicsProxyWidget>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>

#include <poppler-form.h>
#include <poppler-qt6.h>

using namespace Qt::StringLiterals;

namespace
{
constexpr qreal PageGap = 16.0;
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
    const PdfInfo info = inspectPdf(pdf);
    m_requiredFields = QSet<QString>(info.requiredFields.cbegin(), info.requiredFields.cend());
    m_calculationOrder = info.calculationOrder;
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
    createFields();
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
    closeFieldEditor(false);
    m_focusedField = nullptr;
    m_fieldItems.clear();
    scene()->clear();
    m_fieldsByName.clear();
    m_fieldNames.clear();
    m_calculations.clear();
    m_uncalculatedFields = 0;
    m_fieldStore.clear(); // after the items that point at them are gone
    m_fieldsChanged = false;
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
    ImageOverlayItem *item = createImage(page, m_armedImage, m_armedKey, m_signatureWidth);
    item->setPos(centre - item->boundingRect().center());
    m_undo->push(new AddOverlayCommand(item, i18n("Add Image"), true));
    return item;
}

void PageView::placeImage(int page, QPointF centre, const QImage &image, const QByteArray &key)
{
    if (page < 0 || page >= m_pages.size() || image.isNull())
        return;
    scene()->clearSelection();
    ImageOverlayItem *item = createImage(page, image, key, m_signatureWidth);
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

void PageView::armSignatureBox()
{
    m_tool = Tool::SignatureBox;
    viewport()->setCursor(Qt::CrossCursor);
}

void PageView::placeSignatureBox(int page, const QRectF &box)
{
    removeSignatureBox(); // one at a time: a signed copy holds one new signature
    scene()->clearSelection();
    m_signatureBox = new SignatureBoxItem(box, m_pages.at(page));
    connect(m_signatureBox, &SignatureBoxItem::signRequested, this, &PageView::signInBox);
    m_signatureBox->setSelected(true);
    m_signatureBox->setFocus();
    Q_EMIT signatureBoxPlaced();
}

void PageView::signInBox()
{
    if (!m_signatureBox)
        return;
    const int page = m_pages.indexOf(m_signatureBox->parentItem());
    if (page >= 0)
        Q_EMIT signatureBoxChosen(page, m_signatureBox->box());
}

void PageView::removeSignatureBox()
{
    delete m_signatureBox.data();
}

void PageView::disarm()
{
    m_tool = Tool::Select;
    m_armedImage = QImage();
    m_armedKey.clear();
    m_armedText.clear();
    m_armedUndoText.clear();
    delete std::exchange(m_rubberBand, nullptr);
    viewport()->unsetCursor();
}

void PageView::removeSelected()
{
    if (m_signatureBox && m_signatureBox->isSelected())
        removeSignatureBox(); // only a guide: nothing to undo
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
    setFocusedField(nullptr);
    if (m_tool == Tool::SignatureBox && event->button() == Qt::LeftButton) {
        QPointF pos;
        const int page = pageAt(mapToScene(event->position().toPoint()), &pos);
        if (page >= 0) {
            // On an empty signature field: that field.
            for (QGraphicsItem *item : items(event->position().toPoint())) {
                if (auto *field = qgraphicsitem_cast<FormFieldItem *>(item); field && field->kind() == FormFieldItem::Kind::Signature) {
                    disarm();
                    Q_EMIT signatureFieldChosen(field);
                    event->accept();
                    return;
                }
            }
            m_rubberPage = page;
            m_rubberStart = pos;
            m_rubberBand = new QGraphicsRectItem(QRectF(pos, QSizeF()), m_pages.at(page));
            QPen pen(QColor(0xf6, 0x74, 0x00), 1.5, Qt::DashLine);
            pen.setCosmetic(true);
            m_rubberBand->setPen(pen);
            m_rubberBand->setBrush(QColor(0xf6, 0x74, 0x00, 30));
            m_rubberBand->setZValue(20);
        }
        event->accept();
        return;
    }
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

void PageView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_rubberBand) {
        const QPointF pos = m_pages.at(m_rubberPage)->mapFromScene(mapToScene(event->position().toPoint()));
        const QRectF page = m_pages.at(m_rubberPage)->rect();
        const QPointF clamped(std::clamp(pos.x(), 0.0, page.width()), std::clamp(pos.y(), 0.0, page.height()));
        m_rubberBand->setRect(QRectF(m_rubberStart, clamped).normalized());
        event->accept();
        return;
    }
    QGraphicsView::mouseMoveEvent(event);
}

void PageView::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_rubberBand && event->button() == Qt::LeftButton) {
        QRectF box = m_rubberBand->rect();
        const int page = m_rubberPage;
        const QRectF area = m_pages.at(page)->rect();
        if (box.width() < 20 || box.height() < 10) {
            // A click, not a drag: a standard-size box centred there, kept on the page.
            box = QRectF(QPointF(), standardSignatureBox());
            box.moveCenter(m_rubberStart);
            box.moveLeft(std::clamp(box.left(), 0.0, area.width() - box.width()));
            box.moveTop(std::clamp(box.top(), 0.0, area.height() - box.height()));
        }
        disarm();
        placeSignatureBox(page, box);
        event->accept();
        return;
    }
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

namespace
{
QString scriptOf(const Poppler::FormField *field, Poppler::FormField::AdditionalActionType type)
{
    const std::unique_ptr<Poppler::Link> link = field->additionalAction(type);
    return link && link->linkType() == Poppler::Link::JavaScript ? static_cast<Poppler::LinkJavaScript *>(link.get())->script() : QString();
}

FieldFormat::Rule ruleOf(const Poppler::FormField *field)
{
    return FieldFormat::parse(scriptOf(field, Poppler::FormField::FieldModified), scriptOf(field, Poppler::FormField::FormatField),
                              scriptOf(field, Poppler::FormField::ValidateField));
}

// A field's value as a calculation reads it: the text, or a choice's chosen entry.
QString calculationValue(const Poppler::FormField *field)
{
    if (field->type() == Poppler::FormField::FormText)
        return static_cast<const Poppler::FormFieldText *>(field)->text();
    const auto *choice = static_cast<const Poppler::FormFieldChoice *>(field);
    if (choice->isEditable() && !choice->editChoice().isEmpty())
        return choice->editChoice();
    const QList<int> chosen = choice->currentChoices();
    return chosen.isEmpty() ? QString() : choice->choices().value(chosen.constFirst());
}
} // namespace

void PageView::createFields()
{
    QHash<QString, FieldCalculation> calculations; // by the field they fill in
    QStringList calculatedInOrder;
    QSet<QString> uncalculated;
    for (int i = 0; i < m_pages.size(); ++i) {
        std::unique_ptr<Poppler::Page> page = m_document->page(i);
        if (!page)
            continue;
        const QSizeF size = m_pages.at(i)->rect().size();
        for (std::unique_ptr<Poppler::FormField> &owned : page->formFields()) {
            // Every field is kept: calculations read and fill in locked and hidden ones too.
            m_fieldStore.push_back(std::move(owned));
            Poppler::FormField *field = m_fieldStore.back().get();
            const QString fullName = field->fullyQualifiedName();
            if (field->type() == Poppler::FormField::FormText || field->type() == Poppler::FormField::FormChoice) {
                if (!m_fieldsByName.contains(fullName))
                    m_fieldNames << fullName;
                m_fieldsByName.insert(fullName, {field, i});
            }
            if (field->type() == Poppler::FormField::FormText && !calculations.contains(fullName) && !uncalculated.contains(fullName)) {
                const QString script = scriptOf(field, Poppler::FormField::CalculateField);
                if (!script.trimmed().isEmpty()) {
                    const FieldCalc::Calculation calculation = FieldCalc::parse(script);
                    if (calculation.kind == FieldCalc::Calculation::Kind::None) {
                        uncalculated.insert(fullName);
                    } else {
                        calculations.insert(fullName, {fullName, calculation, ruleOf(field)});
                        calculatedInOrder << fullName;
                    }
                }
            }

            if (!field->isVisible() || field->isReadOnly())
                continue;
            FormFieldItem::Kind kind;
            switch (field->type()) {
            case Poppler::FormField::FormText: {
                auto *text = static_cast<Poppler::FormFieldText *>(field);
                if (text->textType() == Poppler::FormFieldText::FileSelect)
                    continue;
                kind = text->isPassword() ? FormFieldItem::Kind::Password
                    : text->textType() == Poppler::FormFieldText::Multiline ? FormFieldItem::Kind::MultilineText
                                                                             : FormFieldItem::Kind::Text;
                break;
            }
            case Poppler::FormField::FormButton: {
                const auto type = static_cast<Poppler::FormFieldButton *>(field)->buttonType();
                if (type == Poppler::FormFieldButton::Push)
                    continue;
                kind = type == Poppler::FormFieldButton::Radio ? FormFieldItem::Kind::Radio : FormFieldItem::Kind::CheckBox;
                break;
            }
            case Poppler::FormField::FormChoice:
                kind = FormFieldItem::Kind::Choice;
                break;
            case Poppler::FormField::FormSignature:
                // Only empty ones: a signed field is part of the page now.
                if (static_cast<Poppler::FormFieldSignature *>(field)->signatureType() != Poppler::FormFieldSignature::UnsignedSignature)
                    continue;
                kind = FormFieldItem::Kind::Signature;
                break;
            default:
                continue;
            }
            // Poppler gives the field's place as a fraction of the page as shown.
            const QRectF r = field->rect().normalized();
            const QRectF rect(r.x() * size.width(), r.y() * size.height(), r.width() * size.width(), r.height() * size.height());
            auto *item = new FormFieldItem(field, kind, i, rect, m_pages.at(i));
            item->setZValue(-0.5); // over the page picture, under anything added
            item->setRequired(m_requiredFields.contains(fullName));
            if (item->isTextKind() && kind != FormFieldItem::Kind::Password)
                item->setRule(ruleOf(field));
            connect(item, &FormFieldItem::activated, this, &PageView::activateField);
            m_fieldItems.append(item);
        }
    }
    // In the form's calculation order (/CO), then any it leaves out, as they come.
    std::stable_sort(calculatedInOrder.begin(), calculatedInOrder.end(), [this](const QString &a, const QString &b) {
        const qsizetype ia = m_calculationOrder.indexOf(a), ib = m_calculationOrder.indexOf(b);
        return (ia < 0 ? std::numeric_limits<qsizetype>::max() : ia) < (ib < 0 ? std::numeric_limits<qsizetype>::max() : ib);
    });
    for (const QString &name : std::as_const(calculatedInOrder))
        m_calculations << calculations.value(name);
    m_uncalculatedFields = int(uncalculated.size());
}

QSet<int> PageView::recalculate()
{
    QSet<int> pages;
    const auto valuesOf = [this](const QString &name) {
        // One field, or every field of a group ("line" for line.1, line.2...).
        QStringList values;
        for (const QString &n : std::as_const(m_fieldNames))
            if (n == name || (n.startsWith(name) && n.at(name.size()) == u'.'))
                values << calculationValue(m_fieldsByName.value(n).first);
        return values;
    };
    for (const FieldCalculation &c : std::as_const(m_calculations)) {
        const std::optional<double> result = FieldCalc::evaluate(c.calculation, valuesOf);
        const QString value = result ? FieldCalc::plain(*result) : QString();
        const QString shown = FieldFormat::shown(c.rule, value);
        for (const auto &[field, page] : m_fieldsByName.values(c.target)) {
            auto *text = static_cast<Poppler::FormFieldText *>(field);
            if (text->text() == value)
                continue;
            text->setText(value);
            if (shown != value)
                text->setAppearanceText(shown);
            pages.insert(page);
        }
    }
    return pages;
}

QList<FormFieldItem *> PageView::fieldsInTabOrder() const
{
    QList<FormFieldItem *> order;
    for (FormFieldItem *f : m_fieldItems)
        if (f->kind() != FormFieldItem::Kind::Signature) // signed with Sign Digitally, not typed
            order << f;
    std::stable_sort(order.begin(), order.end(), [](const FormFieldItem *a, const FormFieldItem *b) {
        if (a->page() != b->page())
            return a->page() < b->page();
        // Same row if their tops are within half the shorter field's height of each other.
        const qreal tolerance = std::min(a->boundingRect().height(), b->boundingRect().height()) / 2;
        if (std::abs(a->pos().y() - b->pos().y()) > tolerance)
            return a->pos().y() < b->pos().y();
        return a->pos().x() < b->pos().x();
    });
    return order;
}

void PageView::setFocusedField(FormFieldItem *field)
{
    if (m_focusedField == field)
        return;
    if (m_focusedField)
        m_focusedField->setFocusRing(false);
    m_focusedField = field;
    if (field)
        field->setFocusRing(true);
}

void PageView::moveFieldFocus(bool forward)
{
    const QList<FormFieldItem *> order = fieldsInTabOrder();
    if (order.isEmpty())
        return;
    FormFieldItem *current = m_editedField ? m_editedField : m_focusedField;
    if (!closeFieldEditor(true)) // keep what was typed in the field being left...
        return;                  // ...unless it doesn't fit: then stay there
    qsizetype index = current ? order.indexOf(current) : -1;
    if (index < 0)
        index = forward ? -1 : 0;
    const qsizetype n = order.size();
    FormFieldItem *next = order.at(((index + (forward ? 1 : -1)) % n + n) % n);
    ensureVisible(next, 40, 60);
    if (next->isTextKind()) {
        setFocusedField(nullptr);
        openFieldEditor(next);
    } else {
        setFocusedField(next);
        setFocus();
    }
}

bool PageView::event(QEvent *event)
{
    // Tab moves between the form's fields; it's caught here, before Qt uses it to move
    // the keyboard focus to another widget.
    if (event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        const bool tab = key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab;
        const auto *editing = qgraphicsitem_cast<TextOverlayItem *>(scene()->focusItem());
        const bool typingOverlay = editing && editing->isEditing();
        if (tab && !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier)) && !m_fieldItems.isEmpty() && !typingOverlay) {
            moveFieldFocus(key->key() == Qt::Key_Tab && !(key->modifiers() & Qt::ShiftModifier));
            return true;
        }
    }
    return QGraphicsView::event(event);
}

QWidget *PageView::fieldEditor() const
{
    return m_fieldEditor ? m_fieldEditor->widget() : nullptr;
}

bool PageView::editingField() const
{
    return m_fieldEditor && scene()->focusItem() == m_fieldEditor;
}

void PageView::fieldChanged(int page)
{
    m_fieldsChanged = true;
    // Totals and the like follow (and follow undo too, as it comes through here).
    QSet<int> pages = recalculate();
    pages.insert(page);
    for (const int p : std::as_const(pages)) {
        if (p >= 0 && p < m_renderedScale.size())
            m_renderedScale[p] = 0; // Poppler draws the new value: render the page again
        m_thumbnailBase.remove(p);
    }
    renderPages();
    Q_EMIT modified();
}

void PageView::changeFields(const QList<FormFieldItem *> &fields, const QVariantList &after, const QString &text)
{
    QVariantList before;
    for (FormFieldItem *f : fields)
        before << f->value();
    if (before == after)
        return;
    m_undo->push(new FieldValueCommand(fields, before, after, text, [this](int page) {
        fieldChanged(page);
    }));
}

void PageView::activateField(FormFieldItem *field)
{
    if (!field)
        return;
    const QString what = i18nc("@action undo text; %1 is the field's name", "Fill In “%1”", field->name());
    switch (field->kind()) {
    case FormFieldItem::Kind::Signature:
        Q_EMIT signatureFieldChosen(field);
        break;
    case FormFieldItem::Kind::Text:
    case FormFieldItem::Kind::MultilineText:
    case FormFieldItem::Kind::Password:
        openFieldEditor(field);
        break;
    case FormFieldItem::Kind::CheckBox:
        changeFields({field}, {!field->value().toBool()}, what);
        break;
    case FormFieldItem::Kind::Radio: {
        if (field->value().toBool())
            return; // already chosen
        // The buttons of one group share a name; choosing one switches the rest off.
        QList<FormFieldItem *> group;
        QVariantList after;
        for (FormFieldItem *f : std::as_const(m_fieldItems)) {
            if (f->kind() == FormFieldItem::Kind::Radio && f->page() == field->page() && f->field()->fullyQualifiedName() == field->field()->fullyQualifiedName()) {
                group << f;
                after << (f == field);
            }
        }
        changeFields(group, after, what);
        break;
    }
    case FormFieldItem::Kind::Choice: {
        auto *choice = static_cast<Poppler::FormFieldChoice *>(field->field());
        const QList<int> current = choice->currentChoices();
        QMenu menu(this);
        const QStringList choices = choice->choices();
        for (int i = 0; i < choices.size(); ++i) {
            QAction *a = menu.addAction(choices.at(i));
            a->setCheckable(true);
            a->setChecked(current.contains(i));
            a->setData(i);
        }
        QAction *other = nullptr;
        if (choice->isEditable()) {
            menu.addSeparator();
            other = menu.addAction(i18n("Other…"));
        }
        const QPoint at = mapToGlobal(mapFromScene(field->mapToScene(field->boundingRect().bottomLeft())));
        QAction *picked = menu.exec(at);
        if (!picked)
            return;
        if (picked == other) {
            bool ok = false;
            const QString text = QInputDialog::getText(this, field->name(), i18n("Value:"), QLineEdit::Normal, choice->editChoice(), &ok);
            if (ok)
                changeFields({field}, {QVariant(QVariantList{QVariantList(), text})}, what);
        } else {
            // Wrapped in a QVariant on purpose: {list} would copy the list instead of
            // making a one-value list holding it.
            changeFields({field}, {QVariant(QVariantList{QVariant(QVariantList{picked->data()}), QString()})}, what);
        }
        break;
    }
    }
}

void PageView::openFieldEditor(FormFieldItem *field)
{
    if (!closeFieldEditor(true))
        return; // what's typed in the open one doesn't fit: that one stays open
    const QSizeF size = field->boundingRect().size();
    const QString text = field->value().toString();
    QWidget *editor;
    if (field->kind() == FormFieldItem::Kind::MultilineText) {
        auto *edit = new QPlainTextEdit;
        edit->setPlainText(text);
        edit->moveCursor(QTextCursor::End);
        edit->setFrameShape(QFrame::NoFrame);
        QFont f = edit->font();
        f.setPixelSize(10);
        edit->setFont(f);
        editor = edit;
    } else {
        auto *edit = new QLineEdit(text);
        edit->setFrame(false);
        if (field->kind() == FormFieldItem::Kind::Password)
            edit->setEchoMode(QLineEdit::Password);
        const int max = static_cast<Poppler::FormFieldText *>(field->field())->maximumLength();
        if (max > 0)
            edit->setMaxLength(max);
        // Text about as tall as the field allows, the way form fields auto-size.
        QFont f = edit->font();
        f.setPixelSize(std::clamp(int(size.height() * 0.62), 6, 14));
        edit->setFont(f);
        edit->setTextMargins(1, 0, 1, 0);
        connect(edit, &QLineEdit::returnPressed, this, [this] {
            closeFieldEditor(true);
        });
        editor = edit;
    }
    editor->setStyleSheet(u"QLineEdit, QPlainTextEdit { background: white; border: 1px solid #3daee9; }"_s);
    editor->installEventFilter(this);
    m_editedField = field;
    m_fieldEditor = new QGraphicsProxyWidget(m_pages.at(field->page()));
    m_fieldEditor->setWidget(editor);
    m_fieldEditor->setGeometry(QRectF(field->pos(), size));
    m_fieldEditor->setZValue(10);
    m_fieldEditor->setFocus(Qt::MouseFocusReason);
    editor->setFocus(Qt::MouseFocusReason);
}

bool PageView::closeFieldEditor(bool keep)
{
    if (!m_fieldEditor)
        return true;
    QWidget *editor = m_fieldEditor->widget();
    QString text;
    if (auto *line = qobject_cast<QLineEdit *>(editor))
        text = line->text();
    else if (auto *plain = qobject_cast<QPlainTextEdit *>(editor))
        text = plain->toPlainText();
    FieldFormat::Checked checked;
    checked.value = text;
    if (keep && m_editedField) {
        checked = FieldFormat::check(m_editedField->rule(), text);
        if (!checked.ok) {
            // Not what the form asks for: say so and stay in the field (Esc gives up).
            editor->setStyleSheet(u"QLineEdit, QPlainTextEdit { background: #fdecee; border: 1px solid #da4453; }"_s);
            if (auto *line = qobject_cast<QLineEdit *>(editor))
                line->selectAll();
            m_fieldEditor->setFocus(Qt::OtherFocusReason);
            editor->setFocus(Qt::OtherFocusReason);
            Q_EMIT fieldProblem(checked.problem);
            return false;
        }
    }
    QGraphicsProxyWidget *proxy = std::exchange(m_fieldEditor, nullptr);
    FormFieldItem *field = std::exchange(m_editedField, nullptr);
    editor->removeEventFilter(this);
    proxy->hide();
    proxy->deleteLater();
    Q_EMIT fieldProblem(QString());
    if (keep && field && checked.value != field->value().toString())
        changeFields({field}, {checked.value}, i18nc("@action undo text; %1 is the field's name", "Fill In “%1”", field->name()));
    setFocus();
    return true;
}

bool PageView::finishFieldEditing()
{
    return closeFieldEditor(true);
}

QList<FormFieldItem *> PageView::emptyRequiredFields() const
{
    QList<FormFieldItem *> empty;
    for (FormFieldItem *f : m_fieldItems)
        if (f->isRequired() && f->isEmpty())
            empty << f;
    return empty;
}

bool PageView::eventFilter(QObject *watched, QEvent *event)
{
    if (m_fieldEditor && watched == m_fieldEditor->widget()) {
        if (event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Escape) {
                closeFieldEditor(false);
                return true;
            }
            if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && (key->modifiers() & Qt::ControlModifier)) {
                closeFieldEditor(true);
                return true;
            }
        } else if (event->type() == QEvent::FocusOut) {
            const auto reason = static_cast<QFocusEvent *>(event)->reason();
            // A menu or another window for a moment: keep editing.
            if (reason != Qt::PopupFocusReason && reason != Qt::ActiveWindowFocusReason)
                QTimer::singleShot(0, this, [this] {
                    closeFieldEditor(true);
                });
        }
    }
    return QGraphicsView::eventFilter(watched, event);
}

QByteArray PageView::pdfWithFieldValues(const QByteArray &original) const
{
    if (!m_fieldsChanged || !m_document)
        return original;
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    std::unique_ptr<Poppler::PDFConverter> converter = m_document->pdfConverter();
    converter->setOutputDevice(&buffer);
    converter->setPDFOptions(Poppler::PDFConverter::WithChanges);
    return converter->convert() ? out : QByteArray();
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
    if (editingField()) {
        QGraphicsView::keyPressEvent(event); // the field editor gets every key
        return;
    }
    if (m_focusedField) {
        // Space ticks a check box or picks a radio button; Space or Enter opens a choice.
        const bool space = event->key() == Qt::Key_Space;
        const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
        if (space || (enter && m_focusedField->kind() == FormFieldItem::Kind::Choice)) {
            activateField(m_focusedField);
            return;
        }
        if (event->key() == Qt::Key_Escape) {
            setFocusedField(nullptr);
            return;
        }
    }
    if (m_signatureBox && m_signatureBox->isSelected() && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        signInBox();
        return;
    }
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
