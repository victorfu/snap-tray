#pragma once

#include <QPoint>
#include <QRect>
#include <QtGlobal>

namespace snaptray::platform {

// Call on a worker thread. Both the point and the returned rectangle are
// native desktop pixels. An empty rectangle keeps the cached window target.
QRect probeWindowElement(quint32 windowId, qint64 ownerPid, QPoint physicalPoint);

} // namespace snaptray::platform
