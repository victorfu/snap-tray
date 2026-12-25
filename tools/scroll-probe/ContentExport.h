#pragma once

#include "scrollcapture/FrameSettleDetector.h"
#include "scrollcapture/RowHashShiftEstimator.h"
#include "scrollcapture/ScrollContentAssembler.h"
#include "scrollcapture/ScrollAreaLocator.h"

#include <QJsonObject>
#include <optional>

namespace snaptray::scrollcapture::probe {

struct ContentRepeat {
    std::optional<ScrollContentPair> pair;
    QString error;
    bool noMotion = false;
};

// Negative evidence only. A matching fraction never supplies a pixel offset.
QString webPositionConflict(const ScrollAreaSnapshot& before, const ScrollAreaSnapshot& after,
                            const ShiftEstimate& visual);

QJsonObject webPositionEvidence(const ScrollAreaSnapshot& before, const ScrollAreaSnapshot& after,
                                const ShiftEstimate& visual, double scale);

// Explicit Safari experiment only. Do not change platform-reported offsets.
ScrollAreaSnapshot safariCandidate(ScrollAreaSnapshot area);

// Input planning only. No inferred geometry is used to approve an export.
std::optional<int> safariOverlayStepLimit(const ScrollAreaSnapshot& first, int maxSteps);

ScrollAreaSnapshot chromeDocumentCandidate(ScrollAreaSnapshot area, const ScrollAreaSnapshot* previous,
                                           const QJsonObject& sample);
ScrollAreaSnapshot visibleChromeCandidate(ScrollAreaSnapshot area, const ScrollAreaSnapshot* previous);
ScrollAreaSnapshot structuralCandidate(ScrollAreaSnapshot area);
QString anchorConflict(const ScrollAreaSnapshot& before, const ScrollAreaSnapshot& after,
                       const ShiftEstimate& visual, double scale);

QJsonObject textAnchorEvidence(const ScrollAreaSnapshot& before, const ScrollAreaSnapshot& after,
                               const ShiftEstimate& visual, double scale);
bool sameRestartDocument(const ScrollAreaSnapshot& changed, const ScrollAreaSnapshot& current);

bool positionSupportsShift(double offsetDeltaPx, int measuredShiftPx, int tolerancePx);

QString positionSyncUnavailableReason(bool settled, bool hasOffsetBefore, bool hasOffsetAfter,
                                      const ShiftEstimate& visual);

// Called only after successful capture/injection. Even an unchanged frame must
// pass settle, geometry and position checks before it can end a segment.
ContentRepeat validateContentRepeat(const QImage& before, const QImage& after,
                                    FrameSettleDetector::Outcome settle,
                                    const QString& positionSync, bool sameBounds,
                                    const ShiftEstimate& dominant,
                                    const QString& syncUnavailableReason = {});

// Checks the parent by opening a temporary sibling, without touching an existing
// destination. Runtime save errors still matter if the filesystem changes later.
QString contentOutputPathError(const QString& path);

struct ContentSaveResult {
    QString stage;
    QString detail;
    bool ok() const { return stage.isEmpty(); }
};
ContentSaveResult saveContentImage(const QImage& image, const QString& path,
                                   const std::function<bool()>& cancelled = {},
                                   const std::function<bool()>& beginCommit = {});

// Probe-only downward session. A successful segment is never enough to
// authorize a complete export. Check the live endpoint again before saving.
class AutoScrollSession
{
public:
    explicit AutoScrollSession(bool safariExperiment = false, bool chromeDocument = false)
        : m_safari(safariExperiment), m_chrome(chromeDocument) {}
    int nextAmount(const ScrollAreaSnapshot& before, bool adaptive = false);
    void accept(const ContentRepeat& repeat, const ScrollAreaSnapshot& after, double scale);
    bool stopped() const { return !m_error.isEmpty() || m_bottom; }
    QJsonObject finish(const QString& path, const std::function<bool()>& cancelled,
                       const std::function<ScrollAreaSnapshot()>& snapshot,
                       const std::function<QImage(const QRect&)>& capture,
                       const std::function<bool()>& beginCommit = {});

private:
    QString checkTarget(const ScrollAreaSnapshot& area) const;
    bool m_safari;
    bool m_chrome;
    QRect m_webMovingColumns;
    ScrollContentStream m_stream;
    ScrollAreaSnapshot m_start;
    ScrollAreaSnapshot m_last;
    double m_scale = 0;
    qint64 m_shift = 0;
    bool m_bottom = false;
    QString m_error;
};

class ContentExportSession
{
public:
    explicit ContentExportSession(qint64 maxPixels = kDefaultMaxScrollContentPixels, bool anchored = false)
        : m_maxPixels(maxPixels) { if (anchored) m_stream.emplace(maxPixels); }
    bool failed() const { return !m_error.isEmpty(); }
    void add(int repeatIndex, const ContentRepeat& repeat);
    QJsonObject finish(const QString& path, bool interrupted = false,
                       const std::function<bool()>& beginCommit = {},
                       const std::function<bool(const ScrollContentResult&)>& verifyEnd = {},
                       const std::function<bool()>& cancelled = {}) const;

private:
    qint64 m_maxPixels;
    std::optional<ScrollContentStream> m_stream;
    QRect m_movingColumns;
    qint64 m_retainedPixels = 0;
    QVector<ScrollContentPair> m_pairs;
    QString m_error;
    std::optional<int> m_failedRepeat;
    std::optional<int> m_endedAtRepeat;
};

} // namespace snaptray::scrollcapture::probe
