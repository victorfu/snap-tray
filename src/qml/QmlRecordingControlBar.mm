#include "platform/WindowLevel.h"
#include "qml/QmlRecordingControlBar.h"
#include "cursor/CursorSurfaceSupport.h"
#include "qml/QmlOverlayManager.h"

#include <QCoreApplication>
#include <QEvent>
#include <QQuickView>
#include <QQuickItem>
#include <QShortcut>
#include <QCursor>
#include <QScreen>
#include <QGuiApplication>
#include <QTimer>
#include <QScopedValueRollback>
#include <QVariantMap>
#include <QtMath>

#ifdef Q_OS_MACOS
#import <Cocoa/Cocoa.h>
#elif defined(Q_OS_WIN)
#include <windows.h>
#endif

namespace SnapTray {

namespace {

constexpr auto kRecordingControlBarContext = "RecordingControlBar";
const char* const kFpsText =
    QT_TRANSLATE_NOOP("RecordingControlBar", "%1 fps");
const char* const kResumeRecordingText =
    QT_TRANSLATE_NOOP("RecordingControlBar", "Resume Recording");
const char* const kPauseRecordingText =
    QT_TRANSLATE_NOOP("RecordingControlBar", "Pause Recording");
const char* const kStopRecordingText =
    QT_TRANSLATE_NOOP("RecordingControlBar", "Stop Recording");
const char* const kStopAndReviewText =
    QT_TRANSLATE_NOOP("RecordingControlBar", "Stop and Review");
const char* const kTooltipWithHotkeyText =
    QT_TRANSLATE_NOOP("RecordingControlBar", "%1 (%2)");

enum ControlBarButton {
    kStopButton = 0,
    kPauseResumeButton = 1,
    kPreparingLabel = 2,
    kAudioLabel = 3,
    kCaptureLabel = 4,
};

constexpr int kScreenInset = 10;
constexpr int kRegionGap = 15;
constexpr int kFullScreenOffset = 60;

QPoint boundedPosition(QPoint pos, const QSize& size, QRect bounds)
{
    if (bounds.width() >= size.width() + 2 * kScreenInset)
        bounds.adjust(kScreenInset, 0, -kScreenInset, 0);
    if (bounds.height() >= size.height() + 2 * kScreenInset)
        bounds.adjust(0, kScreenInset, 0, -kScreenInset);
    return {qBound(bounds.left(), pos.x(), qMax(bounds.left(), bounds.right() + 1 - size.width())),
            qBound(bounds.top(), pos.y(), qMax(bounds.top(), bounds.bottom() + 1 - size.height()))};
}

QString translateRecordingControlBar(const char* sourceText)
{
    return QCoreApplication::translate(kRecordingControlBarContext, sourceText);
}

} // namespace

QmlRecordingControlBar::QmlRecordingControlBar(QObject* parent, LoadMode mode)
    : QObject(parent)
{
    if (mode == LoadMode::Immediate) ensureView();
}

QmlRecordingControlBar::~QmlRecordingControlBar()
{
    if (m_tooltipView) {
        m_tooltipView->close();
        m_tooltipView->deleteLater();
        m_tooltipView = nullptr;
        m_tooltipRootItem = nullptr;
    }

    delete m_escShortcut;
    m_escShortcut = nullptr;

    if (m_view) {
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        m_view->close();
        m_view->deleteLater();
        m_view = nullptr;
        m_rootItem = nullptr;
    }
}

void QmlRecordingControlBar::ensureView()
{
    if (m_view)
        return;

    m_view = QmlOverlayManager::instance().createScreenOverlay(
        QUrl(QStringLiteral("qrc:/SnapTrayQml/recording/RecordingControlBar.qml")));
    m_rootItem = m_view->rootObject();
    bindView();
}

void QmlRecordingControlBar::loadAsync()
{
    if (m_view) return;
    m_view = QmlOverlayManager::instance().createScreenOverlay(
        QUrl(QStringLiteral("qrc:/SnapTrayQml/recording/RecordingControlBarLoader.qml")));
    auto* loader = m_view->rootObject();
    if (!loader) {
        emit loadFinished(false);
        return;
    }
    connect(loader, SIGNAL(loadFinished(bool)), this, SLOT(onLoadFinished(bool)));
    loader->setProperty("active", true);
}

void QmlRecordingControlBar::onLoadFinished(bool success)
{
    if (!m_view || sender() != m_view->rootObject()) return;
    m_rootItem = qobject_cast<QQuickItem*>(m_view->rootObject()->property("item").value<QObject*>());
    if (success && m_rootItem) {
        bindView();
        // A hidden standby bar must not handle Escape in another window.
        m_escShortcut->setEnabled(false);
    }
    emit loadFinished(success && m_rootItem);
}

void QmlRecordingControlBar::bindView()
{
    m_view->installEventFilter(this);
    m_cursorSurfaceId = CursorSurfaceSupport::registerManagedSurface(
        m_view, QStringLiteral("QmlRecordingControlBar"));
    m_cursorOwnerId = CursorSurfaceSupport::defaultOwnerId(QStringLiteral("QmlRecordingControlBar"));

    if (m_view->status() == QQuickView::Error) {
        for (const auto& error : m_view->errors())
            qWarning() << "RecordingControlBar QML error:" << error.toString();
    }

    if (m_rootItem) {
        setupConnections();
        m_rootItem->setProperty("isPreparing", m_preparing);
        m_rootItem->setProperty("preparingStatus", m_preparingStatus);
        m_rootItem->setProperty("isPaused", m_isPaused);
        updateDuration(m_elapsedMs);
        updateRegionSize(m_regionSize.width(), m_regionSize.height());
        updateFps(m_fps);
        setStopOpensPreview(m_stopOpensPreview);
        syncAudio();
        connect(m_view, &QWindow::screenChanged, this, [this](QScreen* screen) {
            if (!m_view || sender() != m_view || !screen) return;
            constrainToScreen(screen);
        });
        constrainToScreen(m_view->screen());
    }

    // ESC shortcut — global application shortcut, managed in C++ (not tied to QML focus)
    m_escShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), m_view);
    m_escShortcut->setContext(Qt::ApplicationShortcut);
    m_escShortcut->setAutoRepeat(false);
    connect(m_escShortcut, &QShortcut::activated, this, &QmlRecordingControlBar::stopRequested);

    // SizeViewToRootObject handles view ↔ root sizing automatically
}

void QmlRecordingControlBar::ensureTooltipView()
{
    if (m_tooltipView)
        return;

    m_tooltipView = QmlOverlayManager::instance().createScreenOverlay(
        QUrl(QStringLiteral("qrc:/SnapTrayQml/components/RecordingTooltip.qml")));
    m_tooltipView->setResizeMode(QQuickView::SizeRootObjectToView);
    m_tooltipView->setFlag(Qt::WindowTransparentForInput, true);

    if (m_tooltipView->status() == QQuickView::Error) {
        for (const auto& error : m_tooltipView->errors())
            qWarning() << "RecordingTooltip QML error:" << error.toString();
    }

    m_tooltipRootItem = m_tooltipView->rootObject();
}

void QmlRecordingControlBar::setupConnections()
{
    if (!m_rootItem)
        return;

    auto connectOrWarn = [this](const char* signal, const char* slot, const char* description) {
        if (!connect(m_rootItem, signal, this, slot))
            qWarning() << "QmlRecordingControlBar: failed to connect" << description;
    };

    // QML signals → C++ signals
    connectOrWarn(SIGNAL(stopRequested()), SIGNAL(stopRequested()), "stopRequested");
    connectOrWarn(SIGNAL(cancelRequested()), SIGNAL(cancelRequested()), "cancelRequested");
    connectOrWarn(SIGNAL(pauseRequested()), SIGNAL(pauseRequested()), "pauseRequested");
    connectOrWarn(SIGNAL(resumeRequested()), SIGNAL(resumeRequested()), "resumeRequested");

    // Tooltip signals
    connectOrWarn(SIGNAL(buttonHovered(int,double,double,double,double)),
                  SLOT(onButtonHovered(int,double,double,double,double)),
                  "buttonHovered");
    connectOrWarn(SIGNAL(buttonUnhovered()),
                  SLOT(onButtonUnhovered()),
                  "buttonUnhovered");

    // Drag signals
    connectOrWarn(SIGNAL(dragStarted()), SLOT(onDragStarted()), "dragStarted");
    connectOrWarn(SIGNAL(dragFinished()), SLOT(onDragFinished()), "dragFinished");
    connectOrWarn(SIGNAL(dragMoved(double,double)),
                  SLOT(onDragMoved(double,double)),
                  "dragMoved");

    // Width change signal
    connectOrWarn(SIGNAL(contentWidthChanged()), SLOT(onWidthChanged()), "contentWidthChanged");
}

void QmlRecordingControlBar::applyPlatformWindowFlags()
{
#ifdef Q_OS_MACOS
    if (!m_view)
        return;

    NSView* view = reinterpret_cast<NSView*>(m_view->winId());
    if (!view)
        return;

    NSWindow* window = [view window];
    if (!window)
        return;

    // Raise above menu bar
    [window setLevel:kCGScreenSaverWindowLevel]; // level 1000

    // Keep visible when app deactivates (LSUIElement apps hide windows)
    [window setHidesOnDeactivate:NO];

    // A click must leave the keyboard with the app being recorded. Qt creates
    // the panel without NSWindowStyleMaskNonactivatingPanel, and AppKit ignores
    // that style for activation when it is added later, so set it directly.
    const SEL preventActivation = NSSelectorFromString(@"_setPreventsActivation:");
    if ([window respondsToSelector:preventActivation]) {
        using Setter = void (*)(id, SEL, BOOL);
        reinterpret_cast<Setter>([window methodForSelector:preventActivation])(window, preventActivation, YES);
    } else {
        qWarning() << "RecordingControlBar: clicks will activate SnapTray on this macOS version";
    }
    if ([window isKindOfClass:[NSPanel class]]) {
        [(NSPanel*)window setBecomesKeyOnlyIfNeeded:YES];
    }

    // Remove resizable style mask to hide macOS resize grip
    NSUInteger mask = [window styleMask];
    mask &= ~NSWindowStyleMaskResizable;
    [window setStyleMask:mask];

    // Do NOT call setIgnoresMouseEvents — this window needs mouse interaction
#endif
}

void QmlRecordingControlBar::applyTooltipWindowFlags()
{
#ifdef Q_OS_MACOS
    if (!m_tooltipView)
        return;

    NSView* view = reinterpret_cast<NSView*>(m_tooltipView->winId());
    if (!view)
        return;

    NSWindow* window = [view window];
    if (!window)
        return;

    [window setLevel:kCGScreenSaverWindowLevel];
    [window setHidesOnDeactivate:NO];
    [window setIgnoresMouseEvents:YES];
    [window setHasShadow:m_tooltipRootItem && m_tooltipRootItem->isVisible()];
    [window setSharingType:NSWindowSharingNone];
#elif defined(Q_OS_WIN)
    setWindowExcludedFromCapture(m_tooltipView, true);
#endif
}

void QmlRecordingControlBar::show()
{
    ensureView();
    if (m_escShortcut) m_escShortcut->setEnabled(true);
    syncAudio();
    m_view->show();
    applyPlatformWindowFlags();
    raiseWithoutActivating(m_view);
    enableHoverWhileInactive(m_view);
    syncCursorSurface();
}

void QmlRecordingControlBar::hide()
{
    if (m_escShortcut) m_escShortcut->setEnabled(false);
    hideTooltip();
    if (m_view) {
        m_view->hide();
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
    }
}

void QmlRecordingControlBar::close()
{
    hideTooltip();
    m_captureExclusionsPrepared = false;
    disconnect(m_screenConnection);
    m_audioStatus.reset();
    m_elapsedMs = 0;
    m_regionSize = {};
    m_fps = 0;
    m_isPaused = m_preparing = m_isDragging = false;
    m_stopOpensPreview = false;
    m_pauseResumeHotkey.clear();
    m_stopHotkey.clear();
    m_preparingStatus.clear();
    if (m_rootItem) disconnect(m_rootItem, nullptr, this, nullptr);

    if (m_view) {
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        m_view->close();
        m_view->deleteLater();
        m_view = nullptr;
        m_rootItem = nullptr;
    }

    if (m_tooltipView) {
        m_tooltipView->close();
        m_tooltipView->deleteLater();
        m_tooltipView = nullptr;
        m_tooltipRootItem = nullptr;
    }

    delete m_escShortcut;
    m_escShortcut = nullptr;
}

WId QmlRecordingControlBar::winId() const
{
    if (m_view)
        return m_view->winId();
    return 0;
}

QList<quintptr> QmlRecordingControlBar::prepareCaptureExclusions()
{
    ensureView();
#ifdef Q_OS_WIN
    // Display affinity belongs to each HWND. The tooltip can be created on
    // first hover and excluded before it becomes visible.
    const WId id = winId();
    return m_rootItem && id ? QList<quintptr>{id} : QList<quintptr>{};
#else
    ensureTooltipView();
    if (!m_rootItem || !m_tooltipRootItem) return {};
    if (!m_captureExclusionsPrepared) {
        hideTooltip();
        m_captureExclusionsPrepared = true;
        // Keep a transparent, input-transparent native window registered with
        // WindowServer, so SCK can exclude it before the first tooltip hover.
        m_tooltipRootItem->setVisible(false);
        m_tooltipView->setPosition(m_view->position());
        m_tooltipView->show();
        applyTooltipWindowFlags();
    }
    QList<quintptr> ids;
    for (QQuickView* view : {m_view, m_tooltipView}) {
#ifdef Q_OS_MACOS
        NSView* nativeView = reinterpret_cast<NSView*>(view->winId());
        NSWindow* window = [nativeView window];
        const NSInteger number = window ? [window windowNumber] : 0;
        if (number <= 0) return {};
        ids.append(static_cast<quintptr>(number));
#else
        const WId id = view->winId();
        if (!id) return {};
        ids.append(id);
#endif
    }
    return ids;
#endif
}

void QmlRecordingControlBar::raiseAboveMenuBar()
{
#ifdef Q_OS_MACOS
    if (!m_view)
        return;

    NSView* view = reinterpret_cast<NSView*>(m_view->winId());
    if (view) {
        NSWindow* window = [view window];
        [window setLevel:kCGScreenSaverWindowLevel];
    }
#endif
}

void QmlRecordingControlBar::setExcludedFromCapture(bool excluded)
{
#ifdef Q_OS_MACOS
    if (!m_view)
        return;

    NSView* view = reinterpret_cast<NSView*>(m_view->winId());
    if (view) {
        NSWindow* window = [view window];
        if (window) {
            [window setSharingType:excluded ? NSWindowSharingNone : NSWindowSharingReadOnly];
        }
    }
#elif defined(Q_OS_WIN)
    setWindowExcludedFromCapture(m_view, excluded);
#else
    Q_UNUSED(excluded)
#endif
}

// ── Positioning (exact replica of Widget version) ──

void QmlRecordingControlBar::constrainToScreen(QScreen* screen)
{
    if (!m_rootItem || !screen || m_sizing) return;
    QScopedValueRollback<bool> sizing(m_sizing, true);
    disconnect(m_screenConnection);
    m_screenConnection = connect(screen, &QScreen::availableGeometryChanged, this, [this, screen] {
        constrainToScreen(screen);
    });
    const QRect bounds = screen->availableGeometry();
    // A larger desktop can afford capture details without displacing the audio label.
    constexpr int kWideScreen = 1600;
    constexpr int kWideBar = 734;
    constexpr int kNormalBar = 560;
    m_rootItem->setProperty("maximumWidth", qMax(1, bounds.width() - 2 * kScreenInset));
    m_rootItem->setProperty("preferredWidth", bounds.width() >= kWideScreen ? kWideBar : kNormalBar);
    m_view->resize(m_rootItem->size().toSize());
    if (m_view->isVisible() && !m_isDragging)
        m_view->setPosition(boundedPosition(m_view->position(), m_view->size(), bounds));
}

void QmlRecordingControlBar::positionNear(const QRect& recordingRegion)
{
    if (!m_view) return;
    m_recordingRegion = recordingRegion;
    QScreen* screen = QGuiApplication::screenAt(recordingRegion.center());
    if (!screen) screen = m_view->screen();
    if (!screen) return;
    constrainToScreen(screen);
    const auto bounds = screen->availableGeometry();
    const auto size = m_view->size();
    int y = recordingRegion.bottom() + 1 + kRegionGap;
    if (recordingRegion.contains(bounds)) {
        y = bounds.bottom() + 1 - size.height() - kFullScreenOffset;
    } else if (y + size.height() > bounds.bottom() + 1 - kScreenInset) {
        y = recordingRegion.top() - size.height() - kRegionGap;
        if (y < bounds.top() + kScreenInset) y = recordingRegion.top() + kScreenInset;
    }
    m_view->setPosition(boundedPosition({recordingRegion.center().x() - size.width() / 2, y}, size, bounds));
}

// ── Data update methods ──

void QmlRecordingControlBar::updateDuration(qint64 elapsedMs)
{
    m_elapsedMs = elapsedMs;
    if (m_rootItem) m_rootItem->setProperty("duration", formatDuration(elapsedMs));
}

QString QmlRecordingControlBar::formatDuration(qint64 ms) const
{
    const qint64 hours = ms / 3600000;
    int minutes = (ms % 3600000) / 60000;
    int seconds = (ms % 60000) / 1000;

    return QStringLiteral("%1:%2:%3")
        .arg(hours, 2, 10, QChar('0'))
        .arg(minutes, 2, 10, QChar('0'))
        .arg(seconds, 2, 10, QChar('0'));
}

void QmlRecordingControlBar::setStopOpensPreview(bool opensPreview)
{
    m_stopOpensPreview = opensPreview;
    if (m_rootItem) m_rootItem->setProperty("stopOpensPreview", opensPreview);
}

void QmlRecordingControlBar::setShortcutHints(const QString& pauseResumeHotkey,
                                              const QString& stopHotkey)
{
    m_pauseResumeHotkey = pauseResumeHotkey;
    m_stopHotkey = stopHotkey;
}

void QmlRecordingControlBar::setPaused(bool paused)
{
    m_isPaused = paused;
    if (m_rootItem)
        m_rootItem->setProperty("isPaused", paused);
}

void QmlRecordingControlBar::setPreparing(bool preparing)
{
    if (preparing && !m_preparing) {
        setPaused(false);
        updateDuration(0);
    }
    m_preparing = preparing;
    if (m_rootItem) m_rootItem->setProperty("isPreparing", preparing);
}

void QmlRecordingControlBar::setPreparingStatus(const QString& status)
{
    m_preparingStatus = status;
    if (m_rootItem) m_rootItem->setProperty("preparingStatus", status);
}

void QmlRecordingControlBar::updateRegionSize(int width, int height)
{
    m_regionSize = QSize(width, height);
    if (m_rootItem) m_rootItem->setProperty("regionSize", m_regionSize.isEmpty() ? QString()
        : QStringLiteral("%1×%2").arg(width).arg(height));
}

void QmlRecordingControlBar::updateFps(double fps)
{
    m_fps = fps;
    if (m_rootItem) m_rootItem->setProperty("fpsText",
        fps > 0 ? translateRecordingControlBar(kFpsText).arg(qRound(fps)) : QString());
}

void QmlRecordingControlBar::setAudioStatus(const RecordingAudioStatus& status)
{
    m_audioStatus = status;
    syncAudio();
}

void QmlRecordingControlBar::syncAudio()
{
    if (!m_rootItem || !m_audioStatus) return;
    const auto status = *m_audioStatus;
    const auto mic = QCoreApplication::translate("RecordingAudioStatus", "Microphone");
    const auto system = QCoreApplication::translate("RecordingAudioStatus", "System audio");
    const auto pair = QStringLiteral("%1 · %2");
    const auto details = status.anyRequested() ? describeRecordingAudioStatus(status)
        : pair.arg(mic + QStringLiteral(": ") + audioSourceStateText(status.microphone),
                   system + QStringLiteral(": ") + audioSourceStateText(status.systemAudio));
    using State = AudioSourceState;
    QString kind, label;
    switch (summarizeRecordingAudio(status)) {
    case AudioSummary::Off:
        kind = QStringLiteral("off");
        label = translateRecordingControlBar(QT_TRANSLATE_NOOP("RecordingControlBar", "Audio off"));
        break;
    case AudioSummary::Starting:
        kind = QStringLiteral("starting");
        label = translateRecordingControlBar(QT_TRANSLATE_NOOP("RecordingControlBar", "Starting audio…"));
        break;
    case AudioSummary::Active:
        kind = QStringLiteral("active");
        label = status.microphone != State::Active ? system
            : status.systemAudio != State::Active ? mic : pair.arg(mic, system);
        break;
    case AudioSummary::Partial: {
        kind = QStringLiteral("partial");
        const bool micAvailable = status.microphone == State::Active || status.microphone == State::Starting;
        const bool starting = (micAvailable ? status.microphone : status.systemAudio) == State::Starting;
        const auto remaining = micAvailable ? mic : system;
        label = pair.arg(remaining + (starting ? QStringLiteral(" …") : QStringLiteral(" ✓")),
                         (micAvailable ? system : mic) + QStringLiteral(" ×"));
        break;
    }
    case AudioSummary::Failed:
        kind = QStringLiteral("failed");
        label = translateRecordingControlBar(QT_TRANSLATE_NOOP("RecordingControlBar", "Audio failed"));
        break;
    case AudioSummary::SilentFormat:
        kind = QStringLiteral("format");
        label = audioSourceStateText(State::UnsupportedFormat);
        break;
    }
    m_rootItem->setProperty("audio", QVariantMap{{"kind", kind}, {"label", label}, {"details", details},
        {"pending", status.microphone == State::Starting || status.systemAudio == State::Starting},
        {"both", status.microphone == State::Active && status.systemAudio == State::Active},
        {"micOnly", status.microphone == State::Active && status.systemAudio != State::Active},
        {"systemOnly", status.systemAudio == State::Active && status.microphone == State::Off}});
}

// ── Tooltip management ──

void QmlRecordingControlBar::onButtonHovered(int buttonId, double anchorX, double anchorY,
                                             double anchorW, double anchorH)
{
    QString tip = tooltipForButton(buttonId);
    if (tip.isEmpty()) {
        hideTooltip();
        return;
    }

    // Convert QML-local coordinates to global screen coordinates
    if (!m_view)
        return;

    QPoint globalPos(m_view->x() + qRound(anchorX),
                     m_view->y() + qRound(anchorY));
    QRect anchorRect(globalPos, QSize(qRound(anchorW), qRound(anchorH)));

    showTooltip(tip, anchorRect);
}

void QmlRecordingControlBar::onButtonUnhovered()
{
    hideTooltip();
}

QString QmlRecordingControlBar::tooltipForButton(int buttonId) const
{
    QString label;
    QString hotkey;
    switch (buttonId) {
    case kAudioLabel:
        return m_rootItem ? m_rootItem->property("audioDescription").toString() : QString();
    case kCaptureLabel:
        return m_rootItem ? m_rootItem->property("captureDescription").toString() : QString();
    case kPreparingLabel:
        return m_rootItem ? m_rootItem->property("preparingStatus").toString() : QString();
    case kStopButton:
        label = translateRecordingControlBar(m_stopOpensPreview ? kStopAndReviewText : kStopRecordingText);
        hotkey = m_stopHotkey;
        break;
    case kPauseResumeButton:
        label = translateRecordingControlBar(m_isPaused ? kResumeRecordingText : kPauseRecordingText);
        hotkey = m_pauseResumeHotkey;
        break;
    default:
        return QString();
    }
    return hotkey.isEmpty()
        ? label
        : translateRecordingControlBar(kTooltipWithHotkeyText).arg(label, hotkey);
}

void QmlRecordingControlBar::showTooltip(const QString& text, const QRect& anchorRect)
{
    if (!m_view || !m_view->isVisible() || m_isDragging) return;
    ensureTooltipView();
    if (!m_tooltipView || !m_tooltipRootItem)
        return;

    const quint64 requestId = ++m_tooltipRequestId;
    if (auto* screen = QGuiApplication::screenAt(anchorRect.center()))
        m_tooltipRootItem->setProperty("maximumWidth", qMax(1, screen->availableGeometry().width() - 2 * kScreenInset));
    m_tooltipRootItem->setProperty("tooltipText", text);
    m_tooltipRootItem->polish();

    // Defer geometry reads until QML has applied the new text binding.
    QTimer::singleShot(0, this, [this, requestId, anchorRect]() {
        if (requestId != m_tooltipRequestId || !m_tooltipView || !m_tooltipRootItem
            || !m_view || !m_view->isVisible())
            return;

        const int tipWidth = qMax(1, qCeil(m_tooltipRootItem->implicitWidth()));
        const int tipHeight = qMax(1, qCeil(m_tooltipRootItem->implicitHeight()));
        const QPoint anchorCenter = anchorRect.center();

        // Use the full control bar bounds as anchor (not the button bounds)
        // so the tooltip has enough visual gap from the bar edge.
        const int barBottom = m_view->y() + m_view->height();
        const int barTop = m_view->y();

        auto positionTooltip = [this, tipWidth, tipHeight](const QPoint& anchorEdge, bool above) {
            int x = anchorEdge.x() - tipWidth / 2;
            int y = above ? anchorEdge.y() - tipHeight - 6 : anchorEdge.y() + 6;

            if (QScreen* screen = QGuiApplication::screenAt(anchorEdge)) {
                const QRect bounds = screen->availableGeometry();
                x = qBound(bounds.left() + 5, x, qMax(bounds.left() + 5, bounds.right() - tipWidth - 5));
            }

            m_tooltipView->setGeometry(x, y, tipWidth, tipHeight);
        };

        positionTooltip(QPoint(anchorCenter.x(), barBottom), false);
        m_tooltipRootItem->setVisible(true);
#ifdef Q_OS_WIN
        applyTooltipWindowFlags();
#endif
        m_tooltipView->show();
#ifndef Q_OS_WIN
        applyTooltipWindowFlags();
#endif
        raiseWithoutActivating(m_tooltipView);

        // Fallback: if tooltip goes off screen, flip to above the control bar
        QScreen* screen = QGuiApplication::screenAt(anchorCenter);
        if (!screen)
            screen = QGuiApplication::primaryScreen();
        if (screen) {
            const QRect bounds = screen->availableGeometry();
            const QRect tipGeom = m_tooltipView->geometry();
            if (tipGeom.bottom() > bounds.bottom() - 5)
                positionTooltip(QPoint(anchorCenter.x(), barTop), true);

            // Final safety clamp
            const QRect finalGeom = m_tooltipView->geometry();
            if (finalGeom.bottom() > bounds.bottom() - 5)
                m_tooltipView->setPosition(finalGeom.x(), bounds.bottom() - finalGeom.height() - 5);
        }
    });
}

void QmlRecordingControlBar::hideTooltip()
{
    ++m_tooltipRequestId;
    if (m_captureExclusionsPrepared && m_tooltipRootItem) {
        m_tooltipRootItem->setVisible(false);
        applyTooltipWindowFlags();
    } else if (m_tooltipView) {
        m_tooltipView->hide();
    }
}

// ── Drag handling ──

void QmlRecordingControlBar::onDragStarted()
{
    m_isDragging = true;
    if (m_view)
        m_dragStartViewPos = m_view->position();
    m_dragStartCursorPos = QCursor::pos();
    hideTooltip();
    syncCursorSurface();
}

void QmlRecordingControlBar::onDragFinished()
{
    m_isDragging = false;
    if (m_view) constrainToScreen(m_view->screen());
    syncCursorSurface();
}

void QmlRecordingControlBar::onDragMoved(double deltaX, double deltaY)
{
    Q_UNUSED(deltaX)
    Q_UNUSED(deltaY)

    if (!m_view || !m_isDragging)
        return;

    QPoint newPos = m_dragStartViewPos + (QCursor::pos() - m_dragStartCursorPos);

    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) screen = m_view->screen();
    if (screen) {
        if (screen != m_view->screen()) constrainToScreen(screen);
        newPos = boundedPosition(newPos, m_view->size(), screen->availableGeometry());
    }
    m_view->setPosition(newPos);
    hideTooltip();
}

void QmlRecordingControlBar::onWidthChanged()
{
    if (!m_view || !m_rootItem || m_isDragging || m_sizing || !m_view->screen()) return;
    const auto size = m_rootItem->size().toSize();
    const QPoint pos = m_view->position() + QPoint((m_view->width() - size.width()) / 2, 0);
    m_view->setPosition(boundedPosition(pos, size, m_view->screen()->availableGeometry()));
    hideTooltip();
    syncCursorSurface();
}

bool QmlRecordingControlBar::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_view && event) {
        if (event->type() == QEvent::LanguageChange) {
            syncAudio();
            updateFps(m_fps);
        }
        if (event->type() == QEvent::Hide || event->type() == QEvent::Close) {
            CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        } else if (CursorSurfaceSupport::isPointerRefreshEvent(event->type())) {
            syncCursorSurface();
        }
    }

    return QObject::eventFilter(watched, event);
}

void QmlRecordingControlBar::syncCursorSurface()
{
    if (!m_view || m_cursorSurfaceId.isEmpty() || m_cursorOwnerId.isEmpty()) {
        return;
    }

    if (!m_view->isVisible()) {
        CursorSurfaceSupport::clearWindowSurface(m_cursorSurfaceId, m_cursorOwnerId);
        return;
    }

    CursorSurfaceSupport::syncWindowSurface(
        m_view, m_cursorSurfaceId, m_cursorOwnerId, CursorRequestSource::Overlay);
}

} // namespace SnapTray
