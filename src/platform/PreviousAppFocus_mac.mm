#include "platform/PreviousAppFocus.h"

#include <QGuiApplication>

#import <AppKit/AppKit.h>

#include <utility>

namespace {

pid_t lastUsedApp = 0;

void noteUsedApp(NSRunningApplication* app)
{
    if (app && ![app isEqual:NSRunningApplication.currentApplication]) {
        lastUsedApp = app.processIdentifier;
    }
}

void activateApp(pid_t processId)
{
    NSRunningApplication* app = [NSRunningApplication runningApplicationWithProcessIdentifier:processId];
    if (!app || app.isTerminated) {
        return;
    }
    [NSApp yieldActivationToApplication:app];
    [app activateFromApplication:NSRunningApplication.currentApplication options:0];
}

} // namespace

namespace SnapTray {

// Notices when the user leaves SnapTray, or clicks, types or scrolls in a window
// that was open before the capture. A slow save can keep focus pending while they do.
struct PreviousAppFocus::UserChoiceWatch
{
    explicit UserChoiceWatch(const QList<qint64>& windowsBefore)
    {
        // The watch outlives both callbacks: its destructor removes them.
        bool* const chosen = &userChoseWindow;
        resignObserver = [NSNotificationCenter.defaultCenter
            addObserverForName:NSApplicationDidResignActiveNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification*) { *chosen = true; }];
        const QList<qint64> windows = windowsBefore;
        eventMonitor = [NSEvent
            addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown
                                                 | NSEventMaskKeyDown | NSEventMaskScrollWheel
                                         handler:^NSEvent*(NSEvent* event) {
                                             if (windows.contains(event.windowNumber) && !isPassiveScroll(event)) {
                                                 *chosen = true;
                                             }
                                             return event;
                                         }];
    }

    ~UserChoiceWatch()
    {
        [NSNotificationCenter.defaultCenter removeObserver:resignObserver];
        if (eventMonitor) {
            [NSEvent removeMonitor:eventMonitor];
        }
    }

    // macOS scrolls a window under the pointer without focusing it, and keeps
    // sending momentum after the fingers have left the trackpad.
    static bool isPassiveScroll(NSEvent* event)
    {
        return event.type == NSEventTypeScrollWheel
            && (!event.window.isKeyWindow || event.momentumPhase != NSEventPhaseNone);
    }

    UserChoiceWatch(const UserChoiceWatch&) = delete;
    UserChoiceWatch& operator=(const UserChoiceWatch&) = delete;

    bool userChoseWindow = false;
    id resignObserver = nil;
    id eventMonitor = nil;
};

PreviousAppFocus::PreviousAppFocus() = default;
PreviousAppFocus::~PreviousAppFocus() = default;

void PreviousAppFocus::remember()
{
    if (QGuiApplication::platformName() != QStringLiteral("cocoa")) {
        return;
    }
    @autoreleasepool {
        NSRunningApplication* front = NSWorkspace.sharedWorkspace.frontmostApplication;
        if (!front || [front isEqual:NSRunningApplication.currentApplication]) {
            // Already in front, so there is nothing new to return to.
            return;
        }
        m_processId = front.processIdentifier;
        m_windowsBefore.clear();
        for (NSWindow* window in NSApp.windows) {
            if (window.isVisible) {
                m_windowsBefore.append(window.windowNumber);
            }
        }
        m_watch = std::make_unique<UserChoiceWatch>(m_windowsBefore);
    }
}

void PreviousAppFocus::noteUserChoice()
{
    if (m_watch) {
        m_watch->userChoseWindow = true;
    }
}

void PreviousAppFocus::clearUserChoice()
{
    if (m_watch) {
        m_watch->userChoseWindow = false;
    }
}

void PreviousAppFocus::giveBack(const QList<WId>& ownWindows)
{
    const qint64 processId = std::exchange(m_processId, 0);
    QList<qint64> windowsBefore = std::exchange(m_windowsBefore, {});
    const bool userChoseWindow = m_watch && m_watch->userChoseWindow;
    m_watch.reset();
    if (processId == 0) {
        // The task started from a SnapTray window, such as the Library.
        returnToLastUsedApp();
        return;
    }
    @autoreleasepool {
        for (const WId id : ownWindows) {
            if (NSWindow* window = [reinterpret_cast<NSView*>(id) window]) {
                windowsBefore.append(window.windowNumber);
            }
        }
        NSWindow* key = NSApp.keyWindow;
        const qint64 keyWindow = key.isVisible ? key.windowNumber : kNoWindow;
        if (NSApp.modalWindow || !mayGiveBack(NSApp.isActive, keyWindow, windowsBefore, userChoseWindow)) {
            return;
        }
        activateApp(static_cast<pid_t>(processId));
    }
}

void PreviousAppFocus::trackLastUsedApp()
{
    static bool tracking = false;
    if (tracking || QGuiApplication::platformName() != QStringLiteral("cocoa")) {
        return;
    }
    tracking = true;
    @autoreleasepool {
        noteUsedApp(NSWorkspace.sharedWorkspace.frontmostApplication);
        [NSWorkspace.sharedWorkspace.notificationCenter
            addObserverForName:NSWorkspaceDidActivateApplicationNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification* note) {
                        noteUsedApp(note.userInfo[NSWorkspaceApplicationKey]);
                    }];
    }
}

void PreviousAppFocus::returnToLastUsedApp()
{
    if (lastUsedApp == 0) {
        return;
    }
    @autoreleasepool {
        if (NSApp.isActive && !NSApp.modalWindow && !NSApp.keyWindow.isVisible) {
            activateApp(lastUsedApp);
        }
    }
}

} // namespace SnapTray
