#include "platform/PreviousAppFocus.h"

#include <QGuiApplication>

#import <AppKit/AppKit.h>

#include <utility>

namespace SnapTray {

// Notices when the user leaves SnapTray, or clicks or types in a window that was
// open before the capture. A slow save can keep focus pending while they do.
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
                                                 | NSEventMaskKeyDown
                                         handler:^NSEvent*(NSEvent* event) {
                                             if (windows.contains(event.windowNumber)) {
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

void PreviousAppFocus::giveBack()
{
    const qint64 processId = std::exchange(m_processId, 0);
    const QList<qint64> windowsBefore = std::exchange(m_windowsBefore, {});
    const bool userChoseWindow = m_watch && m_watch->userChoseWindow;
    m_watch.reset();
    if (processId == 0) {
        return;
    }
    @autoreleasepool {
        NSWindow* key = NSApp.keyWindow;
        const qint64 keyWindow = key.isVisible ? key.windowNumber : kNoWindow;
        if (NSApp.modalWindow || !mayGiveBack(NSApp.isActive, keyWindow, windowsBefore, userChoseWindow)) {
            return;
        }
        NSRunningApplication* previous = [NSRunningApplication
            runningApplicationWithProcessIdentifier:static_cast<pid_t>(processId)];
        if (!previous || previous.isTerminated) {
            return;
        }
        [NSApp yieldActivationToApplication:previous];
        [previous activateFromApplication:NSRunningApplication.currentApplication options:0];
    }
}

} // namespace SnapTray
