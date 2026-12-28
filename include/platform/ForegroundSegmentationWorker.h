#pragma once

#include "pinwindow/ForegroundCutout.h"
#include <QStringList>
#include <atomic>

namespace SnapTray::SegmentationWorker {

inline constexpr int kDeadlineMs = 30000;
inline constexpr auto kArgument = "--internal-foreground-mask";

// Private child process. Only dimensions travel on the command line.
int execute(const QStringList& arguments, const ForegroundCutout::MaskProvider& provider);
ForegroundCutout::MaskResult request(const QImage& source, const std::atomic_bool& cancelled,
                                     int timeoutMs = kDeadlineMs);

} // namespace SnapTray::SegmentationWorker
