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
        ClipCursor(nullptr);
        return false;
    }
    // The button can already be up when a queued press or move is handled.
    // Either button may be the primary one when they are swapped.
    const auto held = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    if (!held(VK_LBUTTON) && !held(VK_RBUTTON)) return false;

    // Null on platforms without native monitors, such as offscreen.
    const auto* native = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
    if (!native) return false;
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(native->handle(), &info) || !ClipCursor(&info.rcMonitor)) {
        qWarning() << "CursorConfinement: Could not confine the pointer, error" << GetLastError();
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

void CursorConfinement::confineTo(QScreen* screen)
{
    if (!m_clip || !screen) return;
    m_confined = m_clip(screen) || m_confined;
}

void CursorConfinement::release()
{
    if (!m_confined) return;
    m_confined = false;
    m_clip(nullptr);
}

} // namespace SnapTray
