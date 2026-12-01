// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QListWidget>
#include <QTimer>

class PageView;

// The Pages panel: a thumbnail of every page, with what was added to it. Click one to
// go to that page; the page being read stays highlighted. Thumbnails are drawn only as
// they scroll into sight, and redrawn shortly after the overlays change.
class ThumbnailPanel : public QListWidget
{
    Q_OBJECT
public:
    static constexpr int ThumbnailWidth = 120;

    explicit ThumbnailPanel(PageView *view, QWidget *parent = nullptr);

    // Thumbnails drawn so far (for tests: the rest wait until they're scrolled to).
    int drawnCount() const;

    QSize sizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    void rebuild();
    void drawVisible();
    void invalidate();

    PageView *m_view;
    QList<bool> m_drawn;
    QTimer m_drawTimer;
    QTimer m_staleTimer;
};
