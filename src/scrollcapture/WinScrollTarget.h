#pragma once

#include <QRect>

namespace snaptray::scrollcapture {
class ScrollArea;

bool canControlScrollWindow(quint32 pid);
bool matchesScrollHit(const ScrollArea& area, quintptr window);
QRect bindArticleColumn(ScrollArea& area);
QRect bindPaneFilter(ScrollArea& area);
} // namespace snaptray::scrollcapture
