#pragma once

#include <QList>
#include <QtGlobal>

namespace SnapTray {

// Remembers which app was in front before a SnapTray window takes the keyboard,
// and hands focus back when that window is gone. macOS keeps an accessory app
// active after its last window closes, so key presses would otherwise go nowhere.
// Other platforms refocus the previous window themselves. Use on the GUI thread.
class PreviousAppFocus
{
public:
#ifdef Q_OS_MACOS
    void remember();
    void giveBack();
#else
    void remember() {}
    void giveBack() {}
#endif

    // Focus stays put when the user already left, or when a window that was not
    // there before (a new pin or result window) now has the keyboard.
    static bool mayGiveBack(bool appActive, qint64 keyWindow, const QList<qint64>& windowsBefore)
    {
        return appActive && (keyWindow == kNoWindow || windowsBefore.contains(keyWindow));
    }

    static constexpr qint64 kNoWindow = 0;

private:
    qint64 m_processId = 0;
    QList<qint64> m_windowsBefore;
};

} // namespace SnapTray
