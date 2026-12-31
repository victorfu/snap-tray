#pragma once

#include <QList>
#include <QtGlobal>
#include <qwindowdefs.h>

#include <memory>

namespace SnapTray {

// Remembers which app was in front before a SnapTray window takes the keyboard,
// and hands focus back when that window is gone. macOS keeps an accessory app
// active after its last window closes, so key presses would otherwise go nowhere.
// Other platforms refocus the previous window themselves. Use on the GUI thread.
class PreviousAppFocus
{
public:
#ifdef Q_OS_MACOS
    PreviousAppFocus();
    ~PreviousAppFocus();
    void remember();
    // `ownWindows` opened as part of the task, so having the keyboard does not
    // mean the user chose them.
    void giveBack(const QList<WId>& ownWindows = {});
    // The user asked for a SnapTray window that may already be open.
    void noteUserChoice();
    // The user is back in the capture, so earlier choices no longer count.
    void clearUserChoice();

    // For a window that can open while SnapTray is already in front, such as the
    // Library during a capture. Call the first at startup, and the second once
    // the window closed: focus moves only if no SnapTray window has it.
    static void trackLastUsedApp();
    static void returnToLastUsedApp();
#else
    void remember() {}
    void giveBack(const QList<WId>& = {}) {}
    void noteUserChoice() {}
    void clearUserChoice() {}
    static void trackLastUsedApp() {}
    static void returnToLastUsedApp() {}
#endif

    // Focus stays put when the user already left, or when a window that was not
    // there before (a new pin or result window) now has the keyboard. An older
    // window loses it only if macOS picked that window, not the user.
    static bool mayGiveBack(bool appActive, qint64 keyWindow, const QList<qint64>& windowsBefore,
                            bool userChoseWindow)
    {
        return appActive
            && (keyWindow == kNoWindow || (!userChoseWindow && windowsBefore.contains(keyWindow)));
    }

    static constexpr qint64 kNoWindow = 0;

private:
#ifdef Q_OS_MACOS
    struct UserChoiceWatch;
    std::unique_ptr<UserChoiceWatch> m_watch;
#endif
    qint64 m_processId = 0;
    QList<qint64> m_windowsBefore;
};

} // namespace SnapTray
