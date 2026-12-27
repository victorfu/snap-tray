#pragma once

#include <QRect>

namespace snaptray::scrollcapture {
class ScrollArea;

bool canControlScrollWindow(quint32 pid);
bool matchesScrollHit(const ScrollArea& area, quintptr window);
QRect bindArticleColumn(ScrollArea& area);
QRect bindReadingColumn(ScrollArea& area, QRect viewport);
QRect bindPaneFilter(ScrollArea& area);
} // namespace snaptray::scrollcapture
