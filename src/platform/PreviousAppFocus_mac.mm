#include "platform/PreviousAppFocus.h"

#include <QGuiApplication>

#import <AppKit/AppKit.h>

#include <utility>

namespace SnapTray {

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
    }
}

void PreviousAppFocus::giveBack()
{
    const qint64 processId = std::exchange(m_processId, 0);
    const QList<qint64> windowsBefore = std::exchange(m_windowsBefore, {});
    if (processId == 0) {
        return;
    }
    @autoreleasepool {
        NSWindow* key = NSApp.keyWindow;
        const qint64 keyWindow = key.isVisible ? key.windowNumber : kNoWindow;
        if (NSApp.modalWindow || !mayGiveBack(NSApp.isActive, keyWindow, windowsBefore)) {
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
