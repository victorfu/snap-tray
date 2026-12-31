// Copyright (c) 2026 Victor Fu. All rights reserved.
// Use of this source code is governed by an MIT-style license that can be
// found in the LICENSE file.

#include "WindowLevel.h"
#include "platform/WindowInput.h"
#include "platform/CaptureExclusionPolicy.h"
#include <QDateTime>
#include <QDebug>
#include <QGuiApplication>
#include <QScreen>
#include <QSet>
#include <QQuickView>
#include <QQuickItem>
#include <QPointer>
#include <QTimer>
#include <QVariant>

#ifdef Q_OS_WIN
#include <Windows.h>
#include <dwmapi.h>
#include <windowsx.h>

namespace {
constexpr auto kNativeDragAnchorProperty = "_snapTray_nativeDragAnchor";
constexpr int kDpiSettleMs = 100;

struct NativeWindowDrag : QObject {
    explicit NativeWindowDrag(QWidget* widget) : QObject(widget)
    {
        settleTimer.setSingleShot(true);
    }

    QSize logicalSize;
    QSize nativeSize;
    QTimer settleTimer;
};

NativeWindowDrag* nativeDragAnchor(QWidget* widget)
{
    return static_cast<NativeWindowDrag*>(widget->property(kNativeDragAnchorProperty).value<QObject*>());
}

QScreen* screenAtNativePosition(const POINT& position)
{
    const HMONITOR monitor = MonitorFromPoint(position, MONITOR_DEFAULTTONULL);
    MONITORINFO info{sizeof(MONITORINFO)};
    if (!monitor || !GetMonitorInfoW(monitor, &info))
        return nullptr;

    // Qt's Windows screen geometry scales the size but keeps the origin in
    // desktop pixels. Monitor names can be either friendly names or device IDs.
    const QPoint origin(info.rcMonitor.left, info.rcMonitor.top);
    for (auto* screen : QGuiApplication::screens()) {
        if (screen->geometry().topLeft() == origin)
            return screen;
    }
    return nullptr;
}
}

void preserveMinimumViewSizeOnScreenChange(QQuickView* view)
{
    // During a DPI change Windows can clamp the suggested client size to
    // the old monitor's physical minimum. The root still has the previous
    // logical size until Qt delivers the resize. Restore only axes that
    // were at their minimum, once the new frame margins have settled.
    QObject::connect(view, &QWindow::screenChanged, view, [view](QScreen* screen) {
        if (!screen || !view->isVisible() || !view->rootObject() ||
            view->windowState() != Qt::WindowNoState)
            return;
        const QSize previous = view->rootObject()->size().toSize();
        const QSize minimum = view->minimumSize();
        if (previous.width() != minimum.width() && previous.height() != minimum.height())
            return;
        QTimer::singleShot(0, view, [view, previous, minimum, target = QPointer<QScreen>(screen)] {
            if (!target || view->screen() != target || !view->isVisible() ||
                view->windowState() != Qt::WindowNoState)
                return;
            QSize size = view->size();
            if (previous.width() == minimum.width())
                size.setWidth(minimum.width());
            if (previous.height() == minimum.height())
                size.setHeight(minimum.height());
            if (size != view->size())
                view->resize(size);
        });
    });
}

std::optional<SnapTray::NativeMouseRelease> SnapTray::nativeLeftButtonRelease(
    const QByteArray& eventType, void* message)
{
    if (eventType != "windows_generic_MSG")
        return std::nullopt;

    const auto* msg = static_cast<const MSG*>(message);
    if (msg->message != WM_LBUTTONUP)
        return std::nullopt;

    // Qt can dispatch a move before the release handler, changing the origin.
    POINT position{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
    if (!ClientToScreen(msg->hwnd, &position))
        return std::nullopt;
    return NativeMouseRelease{QPoint(position.x, position.y), quint32(msg->time)};
}

bool SnapTray::handleNativeDragDpiChange(QWidget* widget, const QByteArray& eventType,
                                         void* message, qintptr* result)
{
    if (eventType != "windows_generic_MSG")
        return false;

    const auto* msg = static_cast<const MSG*>(message);
    if (msg->message != WM_DPICHANGED && msg->message != WM_GETDPISCALEDSIZE)
        return false;
    const auto* drag = nativeDragAnchor(widget);
    if (!drag || !drag->settleTimer.isActive())
        return false;

    if (msg->message == WM_GETDPISCALEDSIZE) {
        auto* size = reinterpret_cast<SIZE*>(msg->lParam);
        *size = {drag->nativeSize.width(), drag->nativeSize.height()};
        *result = TRUE;
        return true;
    }

    // Dragging sets the screen and the native bounds together. A suggested
    // rectangle based on window overlap can undo that placement at the seam.
    *result = 0;
    return true;
}

void SnapTray::clearNativeDragAnchor(QWidget* widget)
{
    if (auto* drag = nativeDragAnchor(widget))
        drag->settleTimer.stop();
}

bool SnapTray::moveFramelessWindowWithNativeCursor(QWidget* widget, const QPointF& grabOffset,
                                                  std::optional<QPoint> nativePosition)
{
    auto* window = widget->windowHandle();
    if (!window)
        return false;

    POINT cursor;
    if (nativePosition) {
        cursor = {nativePosition->x(), nativePosition->y()};
    } else if (!GetCursorPos(&cursor)) {
        return false;
    }

    // Keep both positions in the continuous native desktop coordinate space.
    // Qt's logical screen geometries can have gaps with mixed Windows scaling.
    auto* drag = nativeDragAnchor(widget);
    if (!drag) {
        drag = new NativeWindowDrag(widget);
        widget->setProperty(kNativeDragAnchorProperty, QVariant::fromValue<QObject*>(drag));
    }
    if (!drag->settleTimer.isActive())
        drag->logicalSize = widget->size();
    QScreen* target = screenAtNativePosition(cursor);
    if (!target)
        target = window->screen();
    const qreal scale = target ? target->devicePixelRatio() : widget->devicePixelRatioF();
    drag->nativeSize = drag->logicalSize * scale;
    // Windows can dispatch a second DPI change after SetWindowPos returns.
    drag->settleTimer.start(kDpiSettleMs);
    window->setScreen(target);
    const QPoint position = QPoint(cursor.x, cursor.y) - (grabOffset * scale).toPoint();
    const auto hwnd = reinterpret_cast<HWND>(widget->winId());
    if (SetWindowPos(hwnd, nullptr, position.x(), position.y(), drag->nativeSize.width(),
                     drag->nativeSize.height(), SWP_NOACTIVATE | SWP_NOZORDER)) {
        window->setScreen(target);
        return true;
    }
    drag->settleTimer.stop();
    return false;
}

namespace {
// Windows 10 can reject per-pixel-alpha surfaces with error 8: translucent
// QWidgets and transparent Qt Quick windows (software scene graph). Establish
// affinity without the layered surface, then restore the original style.
// Keep this workaround specific to the reproduced failure; other errors retain
// the normal diagnostic path. Toggling WS_EX_LAYERED invalidates the contents,
// so repaint() runs whether or not the retry succeeded.
template <typename Repaint>
bool setLayeredCaptureAffinity(HWND hwnd, DWORD affinity, DWORD& error,
                               const char *className, Repaint repaint)
{
    // Callers repeat the request on every show. Toggling the layered style
    // again would drop the surface each time, so keep what is already set.
    DWORD current = 0;
    if (GetWindowDisplayAffinity(hwnd, &current) && current == affinity) {
        return true;
    }
    if (SetWindowDisplayAffinity(hwnd, affinity)) {
        return true;
    }
    error = GetLastError();
    if (error != ERROR_NOT_ENOUGH_MEMORY) {
        return false;
    }
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (!(exStyle & WS_EX_LAYERED)) {
        return false;
    }
    // A window layered through SetLayeredWindowAttributes loses those
    // attributes with the style; restore them as well.
    COLORREF key = 0;
    BYTE alpha = 255;
    DWORD layeredFlags = 0;
    const bool hasAttributes = GetLayeredWindowAttributes(hwnd, &key, &alpha, &layeredFlags)
        && layeredFlags != 0;

    SetLastError(ERROR_SUCCESS);
    if (!SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle & ~WS_EX_LAYERED)) {
        const DWORD styleError = GetLastError();
        if (styleError != ERROR_SUCCESS) {
            error = styleError;
            return false;
        }
    }

    const BOOL applied = SetWindowDisplayAffinity(hwnd, affinity);
    const DWORD affinityError = applied ? ERROR_SUCCESS : GetLastError();
    SetLastError(ERROR_SUCCESS);
    const LONG_PTR previousStyle = SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);
    DWORD restoreError = previousStyle ? ERROR_SUCCESS : GetLastError();
    if (restoreError == ERROR_SUCCESS && hasAttributes
        && !SetLayeredWindowAttributes(hwnd, key, alpha, layeredFlags)) {
        restoreError = GetLastError();
    }

    repaint();
    error = restoreError != ERROR_SUCCESS ? restoreError : affinityError;
    if (!applied || error != ERROR_SUCCESS) {
        return false;
    }
    qDebug() << "Window capture affinity applied after layered-window retry:" << className;
    return true;
}

bool setWidgetCaptureAffinity(QWidget *widget, HWND hwnd, DWORD affinity, DWORD& error)
{
    if (!widget->testAttribute(Qt::WA_TranslucentBackground)) {
        if (SetWindowDisplayAffinity(hwnd, affinity)) {
            return true;
        }
        error = GetLastError();
        return false;
    }
    return setLayeredCaptureAffinity(hwnd, affinity, error, widget->metaObject()->className(),
                                     [widget] { widget->update(); });
}

void logCaptureAffinityFailure(const QObject *object, HWND hwnd, bool excluded,
                               DWORD affinity, DWORD error, bool visible,
                               bool topLevel, Qt::WindowFlags flags, const QRect& geometry)
{
    // The caller saves GetLastError before any Qt or Win32 diagnostics run.
    LPWSTR messageBuffer = nullptr;
    const DWORD messageLength = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, 0, reinterpret_cast<LPWSTR>(&messageBuffer), 0, nullptr);
    const QString errorMessage = messageLength
        ? QString::fromWCharArray(messageBuffer, static_cast<int>(messageLength)).simplified()
        : QStringLiteral("System error description unavailable");
    if (messageBuffer) {
        LocalFree(messageBuffer);
    }

    const auto hex = [](quint64 value) {
        return QStringLiteral("0x%1").arg(value, 0, 16);
    };
    const auto style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
    const auto exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
    DWORD processId = 0;
    const DWORD threadId = GetWindowThreadProcessId(hwnd, &processId);
    DWORD currentAffinity = 0;
    const BOOL affinityReadable = GetWindowDisplayAffinity(hwnd, &currentAffinity);
    const DWORD affinityReadError = affinityReadable ? ERROR_SUCCESS : GetLastError();
    const auto version = QOperatingSystemVersion::current();

    qWarning().nospace()
        << "Failed to set window capture affinity: " << error
        << " message=" << errorMessage
        << " timestamp=" << QDateTime::currentDateTime().toString(Qt::ISODateWithMs)
        << " class=" << object->metaObject()->className()
        << " objectName=" << object->objectName()
        << " parentClass=" << (object->parent() ? object->parent()->metaObject()->className() : "<none>")
        << " hwnd=" << hex(reinterpret_cast<quintptr>(hwnd))
        << " excluded=" << excluded << " requestedAffinity=" << hex(affinity)
        << " affinityReadable=" << bool(affinityReadable)
        << " currentAffinity=" << (affinityReadable ? hex(currentAffinity) : QStringLiteral("unavailable"))
        << " affinityReadError=" << affinityReadError
        << " qtVisible=" << visible << " qtTopLevel=" << topLevel
        << " qtFlags=" << hex(static_cast<quint64>(flags.toInt()))
        << " geometry=" << geometry
        << " nativeValid=" << bool(IsWindow(hwnd))
        << " nativeVisible=" << bool(IsWindowVisible(hwnd))
        << " nativeTopLevel=" << (GetAncestor(hwnd, GA_ROOT) == hwnd)
        << " ownerHwnd=" << hex(reinterpret_cast<quintptr>(GetWindow(hwnd, GW_OWNER)))
        << " style=" << hex(style) << " exStyle=" << hex(exStyle)
        << " layered=" << bool(exStyle & WS_EX_LAYERED)
        << " transparent=" << bool(exStyle & WS_EX_TRANSPARENT)
        << " noRedirectionBitmap=" << bool(exStyle & WS_EX_NOREDIRECTIONBITMAP)
        << " windowProcessId=" << processId << " currentProcessId=" << GetCurrentProcessId()
        << " windowThreadId=" << threadId << " currentThreadId=" << GetCurrentThreadId()
        << " windowsVersion=" << version.majorVersion() << '.' << version.minorVersion()
        << '.' << version.microVersion() << " qtVersion=" << qVersion();
}
} // namespace
#endif

void raiseWindowAboveMenuBar(QWidget *)
{
    // Windows does not need special handling for window level
}

void raiseWindowAboveMenuBar(QWindow *)
{
    // Windows does not need special handling for window level
}

void raiseWithoutActivating(QWindow *window)
{
    if (window) window->raise();
}

void enableHoverWhileInactive(QWindow*)
{
}

bool SnapTray::windowAcceptsPointerInput(QWindow* window)
{
    if (!window || window->flags().testFlag(Qt::WindowTransparentForInput)) return false;
#ifdef Q_OS_WIN
    const HWND handle = reinterpret_cast<HWND>(window->winId());
    const LONG_PTR flags = handle ? GetWindowLongPtr(handle, GWL_EXSTYLE) : 0;
    constexpr LONG_PTR clickThrough = WS_EX_TRANSPARENT | WS_EX_LAYERED;
    return (flags & clickThrough) != clickThrough;
#else
    return true;
#endif
}

QRegion SnapTray::windowPointerInputRegion(QWindow* window)
{
    if (!window || !window->isVisible() || !windowAcceptsPointerInput(window)) return {};
#ifdef Q_OS_WIN
    const HWND native = reinterpret_cast<HWND>(window->winId());
    RECT target{};
    if (IsIconic(native) || !GetWindowRect(native, &target)) return {};
    DWORD targetCloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(native, DWMWA_CLOAKED, &targetCloaked, sizeof(targetCloaked)))
        && targetCloaked) return {};
    QRegion exposed(window->frameGeometry());
    const QPoint logicalOrigin = window->frameGeometry().topLeft();
    const qreal scale = window->devicePixelRatio();
    QSet<HWND> visited{native};
    for (HWND above = GetWindow(native, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
        // The native stack can change while it is being read.
        if (visited.contains(above)) return {};
        visited.insert(above);
        if (!IsWindowVisible(above) || IsIconic(above)) continue;
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(above, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))
            && cloaked) continue;
        constexpr LONG_PTR clickThrough = WS_EX_TRANSPARENT | WS_EX_LAYERED;
        if ((GetWindowLongPtr(above, GWL_EXSTYLE) & clickThrough) == clickThrough) continue;
        bool acceptsInput = true;
        for (QWindow* own : QGuiApplication::topLevelWindows()) {
            if (own->isVisible() && reinterpret_cast<HWND>(own->winId()) == above) {
                acceptsInput = windowAcceptsPointerInput(own);
                break;
            }
        }
        if (!acceptsInput) continue;
        RECT bounds{};
        if (!GetWindowRect(above, &bounds)) continue;
        exposed -= QRect(logicalOrigin + QPoint(qRound((bounds.left - target.left) / scale),
                                                 qRound((bounds.top - target.top) / scale)),
                         QSize(qRound((bounds.right - bounds.left) / scale),
                               qRound((bounds.bottom - bounds.top) / scale)));
        if (exposed.isEmpty()) break;
    }
    return exposed;
#else
    return {};
#endif
}

void setWindowClickThrough(QWidget *widget, bool enabled)
{
#ifdef Q_OS_WIN
    if (!widget) {
        return;
    }
    HWND hwnd = reinterpret_cast<HWND>(widget->winId());
    if (hwnd) {
        LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
        if (enabled) {
            exStyle |= WS_EX_TRANSPARENT | WS_EX_LAYERED;
        } else {
            // Only remove WS_EX_TRANSPARENT, keep WS_EX_LAYERED for transparency support
            exStyle &= ~WS_EX_TRANSPARENT;
        }
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, exStyle);
    }
#else
    Q_UNUSED(widget)
    Q_UNUSED(enabled)
#endif
}

void setWindowFloatingWithoutFocus(QWidget *widget)
{
#ifdef Q_OS_WIN
    if (!widget) {
        return;
    }
    HWND hwnd = reinterpret_cast<HWND>(widget->winId());
    if (hwnd) {
        // Add WS_EX_NOACTIVATE to prevent focus stealing
        LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
        exStyle |= WS_EX_NOACTIVATE | WS_EX_TOPMOST;
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, exStyle);
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
#else
    Q_UNUSED(widget)
#endif
}

void paintShownWindowNow(QWidget *widget)
{
#ifdef Q_OS_WIN
    if (!widget) {
        return;
    }
    HWND hwnd = reinterpret_cast<HWND>(widget->winId());
    if (hwnd) {
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    }
#else
    Q_UNUSED(widget)
#endif
}

void setWindowExcludedFromCapture(QWidget *widget, bool excluded)
{
#ifdef Q_OS_WIN
    if (!widget) {
        return;
    }
    HWND hwnd = reinterpret_cast<HWND>(widget->winId());
    if (hwnd) {
        const DWORD affinity = SnapTray::windowsCaptureAffinity(excluded, QOperatingSystemVersion::current());
        DWORD error = ERROR_SUCCESS;
        if (!setWidgetCaptureAffinity(widget, hwnd, affinity, error)) {
            logCaptureAffinityFailure(widget, hwnd, excluded, affinity, error,
                                      widget->isVisible(), widget->isWindow(),
                                      widget->windowFlags(), widget->geometry());
        }
    }
#else
    Q_UNUSED(widget)
    Q_UNUSED(excluded)
#endif
}

void setWindowExcludedFromCapture(QWindow *window, bool excluded)
{
#ifdef Q_OS_WIN
    if (!window) {
        return;
    }

    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (hwnd) {
        const DWORD affinity = SnapTray::windowsCaptureAffinity(excluded, QOperatingSystemVersion::current());
        DWORD error = ERROR_SUCCESS;
        if (!setLayeredCaptureAffinity(hwnd, affinity, error, window->metaObject()->className(),
                                       [window] {
            // QQuickWindow::update() is a slot; plain QWindows repaint on request.
            if (!QMetaObject::invokeMethod(window, "update")) window->requestUpdate();
        })) {
            logCaptureAffinityFailure(window, hwnd, excluded, affinity, error,
                                      window->isVisible(), window->isTopLevel(),
                                      window->flags(), window->geometry());
        }
    }
#else
    Q_UNUSED(window)
    Q_UNUSED(excluded)
#endif
}

void setWindowVisibleOnAllWorkspaces(QWidget *widget, bool enabled)
{
#ifdef Q_OS_WIN
    if (!widget) {
        return;
    }
    HWND hwnd = reinterpret_cast<HWND>(widget->winId());
    if (hwnd) {
        LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
        if (enabled) {
            exStyle |= WS_EX_TOOLWINDOW;
        } else {
            exStyle &= ~WS_EX_TOOLWINDOW;
        }
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, exStyle);
    }
#else
    Q_UNUSED(widget)
    Q_UNUSED(enabled)
#endif
}

void preventWindowHideOnDeactivate(QWidget *widget)
{
    Q_UNUSED(widget)
}

void forceNativeCursor(const QCursor&, QWidget *)
{
    // Windows doesn't need separate native reassertion here.
}

void raiseWindowAboveOverlays(QWidget *)
{
    // Windows doesn't need special handling when dialogs are properly managed
    // (dialogs are destroyed on hide and recreated on show to avoid z-order corruption)
}

void keepWindowAboveOwnWindows(QWidget *widget)
{
#ifdef Q_OS_WIN
    // winId() would create the native window of a widget that has none yet.
    if (!widget || !widget->isVisible() || !widget->testAttribute(Qt::WA_WState_Created)) {
        return;
    }
    const HWND hwnd = reinterpret_cast<HWND>(widget->winId());
    if (!hwnd) {
        return;
    }
    // Other applications' top-most windows may sit above without limit, and
    // the native stack can change while it is being read.
    constexpr int kMaxWindowsAbove = 256;
    const DWORD ownProcess = GetCurrentProcessId();
    int remaining = kMaxWindowsAbove;
    for (HWND above = GetWindow(hwnd, GW_HWNDPREV); above && remaining > 0;
         above = GetWindow(above, GW_HWNDPREV), --remaining) {
        DWORD process = 0;
        GetWindowThreadProcessId(above, &process);
        if (process == ownProcess && IsWindowVisible(above)) {
            SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            return;
        }
    }
#else
    Q_UNUSED(widget)
#endif
}

void raiseTransientWindowAboveParent(QWindow *, QWidget *)
{
    // Windows doesn't need special handling for transient popup z-order here.
}

void reinforceFramelessToolWindow(QWindow *window)
{
#ifdef Q_OS_WIN
    if (!window) {
        return;
    }

    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd) {
        return;
    }

    LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
    const LONG_PTR cleanedStyle = (style | WS_POPUP)
        & ~(WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
    if (cleanedStyle != style) {
        SetWindowLongPtr(hwnd, GWL_STYLE, cleanedStyle);
    }

    LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    LONG_PTR cleanedExStyle = (exStyle | WS_EX_TOOLWINDOW) & ~WS_EX_APPWINDOW;
    if (window->flags().testFlag(Qt::WindowDoesNotAcceptFocus)) {
        cleanedExStyle |= WS_EX_NOACTIVATE;
    }
    if (cleanedExStyle != exStyle) {
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, cleanedExStyle);
    }

    const HWND insertAfter = window->flags().testFlag(Qt::WindowStaysOnTopHint)
        ? HWND_TOPMOST
        : nullptr;
    UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_NOOWNERZORDER;
    if (!insertAfter) {
        flags |= SWP_NOZORDER;
    }
    SetWindowPos(hwnd, insertAfter, 0, 0, 0, 0, flags);
#else
    Q_UNUSED(window)
#endif
}

void hideNativeWindowTitleBarIcon(QWindow *window)
{
#ifdef Q_OS_WIN
    if (!window) {
        return;
    }

    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd) {
        return;
    }

    const LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    const LONG_PTR cleanedExStyle = exStyle | WS_EX_DLGMODALFRAME;
    if (cleanedExStyle != exStyle) {
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, cleanedExStyle);
    }

    SendMessageW(hwnd, WM_SETICON, ICON_SMALL, 0);
    SendMessageW(hwnd, WM_SETICON, ICON_BIG, 0);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                 SWP_NOACTIVATE | SWP_FRAMECHANGED);
#else
    Q_UNUSED(window)
#endif
}

void hideNativeWindowTitleBarIcon(QWidget *widget)
{
    if (!widget) {
        return;
    }

    QWindow *window = widget->window()->windowHandle();
    if (!window) {
        widget->winId();
        window = widget->window()->windowHandle();
    }

    hideNativeWindowTitleBarIcon(window);
}
