#pragma once

#include <QtGlobal>

namespace snaptray::scrollcapture {
class ScrollArea;

bool canControlScrollWindow(quint32 pid);
bool matchesScrollHit(const ScrollArea& area, quintptr window);
} // namespace snaptray::scrollcapture
