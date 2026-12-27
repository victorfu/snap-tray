#pragma once

#include <QRect>
#include <optional>

namespace snaptray::scrollcapture {
class ScrollArea;
struct ArticleBounds {
    QRect article;
    QRect main;
};

bool canControlScrollWindow(quint32 pid);
bool matchesScrollHit(const ScrollArea& area, quintptr window);
QRect bindArticleColumn(ScrollArea& area);
QRect bindReadingColumn(ScrollArea& area, QRect viewport);
std::optional<int> readingRoom(const ScrollArea& area, bool upward);
std::optional<QRect> headedBodyBounds(const ScrollArea& area);
std::optional<ArticleBounds> readingArticleBounds(const ScrollArea& area);
QRect bindPaneFilter(ScrollArea& area);
} // namespace snaptray::scrollcapture
