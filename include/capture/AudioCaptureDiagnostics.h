#pragma once
#include <QMetaType>
#include <array>
#include <optional>
namespace SnapTray {
struct AudioSourceDiagnostics {
    qint64 gapCount = 0, gapFrames = 0, maxGapFrames = 0;
    qint64 trimCount = 0, trimFrames = 0;
    qint64 timestampErrors = 0, timestampRealignments = 0;
};
struct AudioCaptureDiagnostics {
    std::array<AudioSourceDiagnostics, 2> sources{}; // microphone, system
    // Cumulative for this capture. Unset for engines without source tracking.
    std::optional<bool> receivedSourcePcm;
};
}
Q_DECLARE_METATYPE(SnapTray::AudioCaptureDiagnostics)
