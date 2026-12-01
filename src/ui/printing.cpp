// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "printing.h"

#include <QPainter>
#include <QPrinter>

#include <poppler-qt6.h>

#include <algorithm>

int printPdf(QPrinter *printer, const QByteArray &pdf, int fromPage, int toPage, int maxDpi)
{
    std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(pdf);
    if (!doc || doc->isLocked() || doc->numPages() == 0)
        return 0;
    doc->setRenderHint(Poppler::Document::Antialiasing);
    doc->setRenderHint(Poppler::Document::TextAntialiasing);

    const int first = fromPage > 0 ? std::clamp(fromPage, 1, doc->numPages()) : 1;
    const int last = toPage > 0 ? std::clamp(toPage, first, doc->numPages()) : doc->numPages();
    const int dpi = std::min(printer->resolution(), maxDpi);

    QPainter painter;
    if (!painter.begin(printer))
        return 0;
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    int printed = 0;
    for (int number = first; number <= last; ++number) {
        std::unique_ptr<Poppler::Page> page = doc->page(number - 1);
        if (!page)
            continue;
        if (printed > 0)
            printer->newPage();

        const QRectF paper = printer->pageLayout().paintRectPixels(printer->resolution());
        QSizeF size = page->pageSizeF(); // points, as shown (rotation applied)
        // Landscape page on portrait paper (or the other way round): turn it a quarter.
        const bool turn = (size.width() > size.height()) != (paper.width() > paper.height());
        if (turn)
            size.transpose();
        const qreal scale = std::min(paper.width() / size.width(), paper.height() / size.height());
        const QSizeF fitted = size * scale;
        const QRectF target(QPointF((paper.width() - fitted.width()) / 2, (paper.height() - fitted.height()) / 2), fitted);

        const QImage image = page->renderToImage(dpi, dpi, -1, -1, -1, -1, turn ? Poppler::Page::Rotate90 : Poppler::Page::Rotate0);
        painter.drawImage(target, image);
        ++printed;
    }
    painter.end();
    return printed;
}
