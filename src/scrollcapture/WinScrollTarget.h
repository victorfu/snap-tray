#pragma once

#include <QJsonArray>
#include <QRect>
#include <optional>

namespace snaptray::scrollcapture {
class ScrollArea;

// UIA reports the hit leaf first. A label or icon inside a control
// inherits its hover risk even when the scroll target is a nested pane.
inline bool hasBrowserOverlayHit(const QJsonArray& path)
{
    return path.contains(QStringLiteral("Button")) || path.contains(QStringLiteral("ToolTip"))
        || path.contains(QStringLiteral("Menu")) || path.contains(QStringLiteral("ScrollBar"));
}

struct ArticleBounds {
    QRect article;
    QRect main;
};

bool canControlScrollWindow(quint32 pid);
bool matchesScrollHit(const ScrollArea& area, quintptr window);
QRect enclosingDocumentBounds(const ScrollArea& area);
QRect bindDocumentColumn(ScrollArea& area, double total, qreal scale);
QRect bindArticleColumn(ScrollArea& area);
QRect bindReadingColumn(ScrollArea& area, QRect viewport);
QRect alignReadingArticle125(ScrollArea& area, QRect pixels, double travel);
std::optional<int> readingRoom(const ScrollArea& area, bool upward);
std::optional<QRect> headedBodyBounds(const ScrollArea& area);
std::optional<ArticleBounds> readingArticleBounds(const ScrollArea& area);
QRect bindPaneFilter(ScrollArea& area);
} // namespace snaptray::scrollcapture
