#pragma once

#include "WindowScrollBackend.h"
#include "RegionalSequence.h"
#include "ManualScrollReplay.h"
#include "scrollcapture/ScrollCaptureSession.h"
#include "scrollcapture/ScrollContentAssembler.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QSet>
#include <QTimer>
#include <functional>

class PinWindowManager;
class tst_MainApplicationTrayMenu;
class QQuickView;
class QScreen;

namespace SnapTray {

// Only the visible pixels of a zoomed preview are painted. Very tall
// screenshots can exceed the GPU's maximum texture dimension.
class ScrollRaster : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(QImage image MEMBER m_image NOTIFY imageChanged)
    Q_PROPERTY(QRectF region MEMBER m_region NOTIFY regionChanged)
public:
    ScrollRaster();
    void paint(QPainter* painter) override;
signals:
    void imageChanged();
    void regionChanged();
private:
    QImage m_image;
    QRectF m_region;
};

class WindowScrollCapture final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QRect highlight READ highlight NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString coverage READ coverage NOTIFY changed)
    Q_PROPERTY(bool complete READ complete NOTIFY changed)
    Q_PROPERTY(QString notice READ notice NOTIFY changed)
    Q_PROPERTY(QString clippingWarning READ clippingWarning NOTIFY changed)
    Q_PROPERTY(bool canFinish READ canFinish NOTIFY changed)
    Q_PROPERTY(bool delivering READ delivering NOTIFY changed)
    Q_PROPERTY(bool saveFailed READ saveFailed NOTIFY changed)
    Q_PROPERTY(QSize dimensions READ dimensions NOTIFY changed)
    Q_PROPERTY(bool manual READ manual NOTIFY changed)
    Q_PROPERTY(bool recovering READ recovering NOTIFY changed)
    Q_PROPERTY(bool hasSegment READ hasSegment NOTIFY changed)
    Q_PROPERTY(bool upward READ upward NOTIFY changed)
    Q_PROPERTY(int pixels READ pixels NOTIFY changed)
    Q_PROPERTY(QImage image READ image NOTIFY changed)
    Q_PROPERTY(int toolbarHeight READ toolbarHeight CONSTANT)
    Q_PROPERTY(bool canExpand READ canExpand NOTIFY changed)
    Q_PROPERTY(QSize thumbnailSize READ thumbnailSize NOTIFY changed)
    Q_PROPERTY(QImage thumbnail READ thumbnail NOTIFY changed)
public:
    explicit WindowScrollCapture(PinWindowManager* pins, QObject* parent = nullptr);
    ~WindowScrollCapture() override;
    void start(QScreen* screen);
    bool active() const { return m_phase != Idle; }
    QString status() const;
    QRect highlight() const;
    QString message() const { return m_message; }
    // Why and at which edge a previewed segment deserves a closer look.
    QString coverage() const { return m_coverage; }
    bool complete() const { return m_complete; }
    QString notice() const { return m_notice; }
    QString clippingWarning() const { return m_clippingWarning; }
    bool canFinish() const;
    bool delivering() const { return m_delivering; }
    bool saveFailed() const { return m_saveFailed; }
    QSize dimensions() const { return m_result.size(); }
    bool manual() const { return bool(m_manual); }
    bool recovering() const { return m_recovering; }
    bool hasSegment() const { return m_rows > m_previous.height(); }
    bool upward() const { return m_upward; }
    int pixels() const { return m_sequence.active() ? m_sequence.height() : m_rows; }
    QImage image() const { return m_result; }
    int toolbarHeight() const;
    bool canExpand() const { return m_dock.height() > toolbarHeight(); }
    QSize thumbnailSize() const { return m_thumb.size(); }
    Q_INVOKABLE void toggleThumbnail();
    QImage thumbnail() const { return m_upward ? m_thumb.flipped(Qt::Vertical) : m_thumb; }

    Q_INVOKABLE void hover(QPoint local);
    Q_INVOKABLE void select(QPoint local, bool upward, bool manualMode);
    Q_INVOKABLE void openPermissions();
    Q_INVOKABLE void finish();
    Q_INVOKABLE void reviewSegment();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void requestClose();
    Q_INVOKABLE void retry();
    Q_INVOKABLE void copy();
    Q_INVOKABLE void save();
    Q_INVOKABLE void saveAs();
    Q_INVOKABLE void pin();

    static QRect placeControls(const QRect& available, const QRect& region);
    // Stationary rows in capture order (upward frames are flipped).
    // A bar can shade the rows next to it. Those rows change with the
    // content beneath and are left out of every comparison.
    struct FixedBands {
        int leading = 0;
        int trailing = 0;
        int leadingShade = 0;
        int trailingShade = 0;
        // Set by the caller. A band may then change after the first join,
        // an edge that fails the strict test may still become a band, and
        // a bar that arrives later narrows the body.
        bool relaxed = false;
        bool any() const { return leading || trailing; }
        int start() const { return leading + leadingShade; }
        int end() const { return trailing + trailingShade; }
    };
    static QString append(snaptray::scrollcapture::ScrollContentStream& stream,
                          const QImage& previous, const QImage& frame, int& shift,
                          FixedBands* bands = nullptr,
                          ScrollCorners corners = {});
signals:
    void confirmDiscard();
    void activeChanged();
    void changed();
private:
    enum Phase { Idle, Selecting, Permission, Attaching, Arming, Capturing, Checking, Preview, Failed };
    friend class ::tst_MainApplicationTrayMenu;
    using Session = snaptray::scrollcapture::ScrollCaptureSession;
    using Stream = snaptray::scrollcapture::ScrollContentStream;
    void setPhase(Phase phase, const QString& message = {});
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeView();
    bool showView(QQuickView* view, const QString& file, const QRect& bounds);
    void fail(const QString& reason);
    void discard(const QString& reason);
    void resetFrames();
    QImage grab() const;
    std::function<QImage()> m_sampleFrame = [this] { return grab(); };
    bool matchesLastFrame(const QImage& frame);
    // Identical, or different only in small areas that fit the backend's
    // limits. Those areas join `spots`.
    bool sameAtRest(const QImage& frame, const QImage& reference, QVector<QRect>& spots);
    bool verifiesFullRange() const;
    void poll();
    void pollManual();
    void manualWarning();
    void observe(QImage frame);
    void attach();
    void dispatch(const QImage& frame);
    static int remainingRows(int width, int rows);
    void finalize(const QString& reason = {});
    void stopAtBoundary();
    void acceptFrame(QImage frame);
    // How far a failed join may be explained by animated spots.
    enum class Repair {
        Off,
        // Freeze the spots already seen changing at rest.
        Known,
        // As Known, and ask for a probe of a small unknown difference.
        Probe,
    };
    // Checks one settled frame of a pending step against the verified ones.
    void judge(QImage frame, Session::Step step, Repair repair);
    // Watches a small join difference while the page rests.
    void probe(const QImage& now);
    static QImage uncoverHeader(const QImage& previous, const QImage& frame,
                                const QImage& rawPrevious, int& pinnedRows);
    void deliverResult(const QString& text);
    void saveImage(bool chooseDestination);
    void layoutControls(bool expanded);

    PinWindowManager* m_pins;
    QPointer<QQuickView> m_view;
    QPointer<QScreen> m_screen;
    QRect m_dock;
    QRect m_screenRect;
    qreal m_scale = 1;
    QRect m_region;
    ScrollTarget m_target;
    std::unique_ptr<WindowScrollBackend> m_backend;
    using Position = snaptray::scrollcapture::ScrollPosition;
    void processManualFrame(const std::optional<Position>& before, QImage frame, bool finalSample);
    Position m_before;
    Position m_start;
    std::optional<Position> m_verified = std::nullopt;
    // The witness is settled and position-checked but never published.
    // m_previous and m_verified stay at the last committed checkpoint.
    struct Sample {
        QImage frame;
        Position position;
        int step = 0;
        QString reason;
    } m_witness;
    RegionalSequence m_sequence;
    QPoint m_hit;
    QImage m_rawPrevious;
    std::optional<Position> m_rejectedPosition = std::nullopt;
    bool m_rasterAdjusted = false;
    int m_requestedRows = 0;
    bool regionalReady() const;
    void retryRegional(QImage frame, const Position& position);
    void assessRegional(QImage frame, const Position& position, const QString& reason);
    using Manual = snaptray::scrollcapture::ManualScrollReplay;
    std::shared_ptr<Manual> m_manual;
    bool m_reviewPending = false;
    bool m_recovering = false;
    bool m_upward = false;
    bool m_finishRequested = false;
    bool m_sent = false;
    QTimer m_timer;
    QElapsedTimer m_unsettled;
    QElapsedTimer m_stable;
    QElapsedTimer m_browserRepaintWait;
    QElapsedTimer m_inputClock;
    qint64 m_firstStableMs = 0;
    qint64 m_confirmedMs = 0;
    QImage m_candidate, m_previous, m_rejected, m_thumb, m_result;
    // Used only for retry timing, never as evidence for a repair.
    QVector<QRect> m_rejectedSpots;
    // Areas of m_previous and of m_candidate that were seen to change while
    // the page was at rest, in frame pixels.
    QVector<QRect> m_spots, m_candidateSpots;
    QVector<snaptray::scrollcapture::SpotSample> m_beforeInputSpots;
    // One per candidate spot. A change in a new place is a spot only when
    // the place still changes after the probe time: a transition has ended
    // by then.
    struct SpotWatch {
        QElapsedTimer seen;
        bool confirmed = false;
    };
    QVector<SpotWatch> m_spotWatch;
    // Whether a spot of the previous frame lies in a fixed band, where the
    // next frame shows it at the same place.
    bool staysInPlace(const QRect& spot) const;
    // Spots tracked since the capture began.
    int m_spotCount = 0;
    // A settled frame whose join failed only in small unknown areas. The
    // step stays pending while those areas are watched for a change.
    struct Probe {
        QImage frame;
        QVector<QRect> rects;
        QSet<QPoint> pending;
        QElapsedTimer clock;
        Position position;
        std::optional<Session::Step> step = std::nullopt;
        // Where spots known before the step may change meanwhile.
        QVector<QRect> ignored;
        QVector<QPoint> unexplained;
    } m_probe;
    // A step gets one probe. Its coordinates apply only at the measured shift.
    bool m_probed = false;
    int m_probeShift = 0;
    QVector<QRect> m_probeSpots;
    // Keep the actual screen for pre-input checks, even when a newly
    // pinned header covers rows already present in the verified stream.
    QImage m_uncovered;
    int m_pinnedRows = 0;
    ScrollCorners m_corners;
    QImage m_prefix;
    // The leading band and its shaded rows, from the first frame.
    QImage m_head;
    // Body rows closed before a later bar narrowed the body.
    QImage m_kept;
    // Columns kept from each frame once fixed side columns are found.
    int m_columnStart = 0;
    int m_columnCount = 0;
    int m_rows = 0;
    FixedBands m_bands;
    bool m_busy = false;
    bool m_delivering = false;
    bool m_delivered = false;
    bool m_saveFailed = false;
    QString m_message;
    QString m_notice;
    QString m_clippingWarning;
    QString m_coverage;
    bool m_complete = false;
    Phase m_phase = Idle;
    Session m_session;
    Session::Attempt m_attempt;
    std::shared_ptr<Stream> m_stream;
};
} // namespace SnapTray
