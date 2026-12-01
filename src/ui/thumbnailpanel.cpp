// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "thumbnailpanel.h"
#include "pageview.h"

#include <KLocalizedString>

#include <QPainter>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QUndoStack>

ThumbnailPanel::ThumbnailPanel(PageView *view, QWidget *parent)
    : QListWidget(parent)
    , m_view(view)
{
    setViewMode(QListView::IconMode);
    setFlow(QListView::TopToBottom);
    setWrapping(false);
    setMovement(QListView::Static);
    setResizeMode(QListView::Adjust);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setUniformItemSizes(false);
    setSpacing(6);
    setIconSize(QSize(ThumbnailWidth, ThumbnailWidth * 3 / 2));
    setMinimumWidth(ThumbnailWidth + 40);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    m_drawTimer.setSingleShot(true);
    m_drawTimer.setInterval(30);
    connect(&m_drawTimer, &QTimer::timeout, this, &ThumbnailPanel::drawVisible);
    // After an edit, redraw a moment later rather than on every keystroke.
    m_staleTimer.setSingleShot(true);
    m_staleTimer.setInterval(300);
    connect(&m_staleTimer, &QTimer::timeout, this, &ThumbnailPanel::invalidate);

    connect(view, &PageView::pagesChanged, this, &ThumbnailPanel::rebuild);
    connect(view, &PageView::modified, &m_staleTimer, qOverload<>(&QTimer::start));
    connect(view->undoStack(), &QUndoStack::indexChanged, &m_staleTimer, qOverload<>(&QTimer::start));
    connect(view, &PageView::currentPageChanged, this, [this](int page) {
        const QSignalBlocker block(this);
        setCurrentRow(page);
        if (QListWidgetItem *it = item(page))
            scrollToItem(it);
    });
    connect(this, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row != m_view->currentPage())
            m_view->goToPage(row);
    });
    rebuild();
}

QSize ThumbnailPanel::sizeHint() const
{
    // Just wide enough for a thumbnail, its margins and the scroll bar.
    return {ThumbnailWidth + 2 * spacing() + 2 * frameWidth() + verticalScrollBar()->sizeHint().width() + 8, 400};
}

int ThumbnailPanel::drawnCount() const
{
    return int(std::count(m_drawn.cbegin(), m_drawn.cend(), true));
}

void ThumbnailPanel::rebuild()
{
    clear();
    m_drawn.clear();
    for (int i = 0; i < m_view->pageCount(); ++i) {
        // A blank page of the right shape until the real thumbnail is drawn.
        const QSizeF page = m_view->pageSize(i);
        const int h = qRound(ThumbnailWidth * page.height() / page.width());
        QPixmap blank(ThumbnailWidth, h);
        blank.fill(Qt::white);
        auto *row = new QListWidgetItem(QIcon(blank), QString::number(i + 1), this);
        row->setTextAlignment(Qt::AlignHCenter);
        row->setToolTip(i18n("Page %1", i + 1));
        m_drawn.append(false);
    }
    if (m_view->currentPage() >= 0) {
        const QSignalBlocker block(this);
        setCurrentRow(m_view->currentPage());
    }
    m_drawTimer.start();
}

void ThumbnailPanel::invalidate()
{
    std::fill(m_drawn.begin(), m_drawn.end(), false);
    drawVisible();
}

void ThumbnailPanel::drawVisible()
{
    const qreal dpr = devicePixelRatioF();
    const QRect shown = viewport()->rect();
    for (int i = 0; i < count() && i < m_drawn.size(); ++i) {
        if (m_drawn.at(i) || !visualItemRect(item(i)).intersects(shown))
            continue;
        QImage image = m_view->thumbnail(i, qRound(ThumbnailWidth * dpr));
        if (image.isNull())
            continue;
        // A hairline border so white pages stand out from the panel.
        {
            QPainter p(&image);
            p.setPen(QPen(QColor(0, 0, 0, 60), 1));
            p.drawRect(image.rect().adjusted(0, 0, -1, -1));
        }
        QPixmap pixmap = QPixmap::fromImage(image);
        pixmap.setDevicePixelRatio(dpr);
        item(i)->setIcon(QIcon(pixmap));
        m_drawn[i] = true;
    }
}

void ThumbnailPanel::resizeEvent(QResizeEvent *event)
{
    QListWidget::resizeEvent(event);
    m_drawTimer.start();
}

void ThumbnailPanel::scrollContentsBy(int dx, int dy)
{
    QListWidget::scrollContentsBy(dx, dy);
    m_drawTimer.start();
}
