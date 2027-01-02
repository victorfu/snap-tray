#include "platform/CursorConfinement.h"

#include <QDebug>
#include <QScreen>

#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace SnapTray {

namespace {
#ifdef Q_OS_WIN
bool clipToScreen(QScreen* screen)
{
    if (!screen) {
        if (ClipCursor(nullptr)) return false;
        const auto error = GetLastError();
        qWarning() << "CursorConfinement: Could not release the pointer, error" << error;
        return true; // Keep tracking the clip so close or destruction can retry.
    }
    // The button can already be up when a queued press or move is handled.
    // GetAsyncKeyState reports physical buttons even when Windows swaps them.
    constexpr int kKeyDown = 0x8000;
    const int primary = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
    if (!(GetAsyncKeyState(primary) & kKeyDown)) return false;

    // Null on platforms without native monitors, such as offscreen.
    const auto* native = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
    if (!native) return false;
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(native->handle(), &info) || !ClipCursor(&info.rcMonitor)) {
        const auto error = GetLastError();
        qWarning() << "CursorConfinement: Could not confine the pointer, error" << error;
        return false;
    }
    return true;
}
#endif
} // namespace

CursorConfinement::Clip CursorConfinement::platformClip()
{
#ifdef Q_OS_WIN
    return clipToScreen;
#else
    return {};
#endif
}

CursorConfinement::CursorConfinement(Clip clip)
    : m_clip(std::move(clip))
{
}

CursorConfinement::~CursorConfinement()
{
    release();
}

bool CursorConfinement::confineTo(QScreen* screen)
{
    if (!m_clip || !screen || !m_clip(screen)) return false;
    m_confined = true;
    return true;
}

void CursorConfinement::release()
{
    if (!m_confined) return;
    m_confined = m_clip(nullptr);
}

} // namespace SnapTray
