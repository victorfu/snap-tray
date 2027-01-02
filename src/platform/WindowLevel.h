// Copyright (c) 2026 Victor Fu. All rights reserved.
// Use of this source code is governed by an MIT-style license that can be
// found in the LICENSE file.

#ifndef WINDOWLEVEL_H
#define WINDOWLEVEL_H

#include <QCursor>
#include <QWindow>
#include <QWidget>

// Sets the window level above the menu bar (macOS) or does nothing (Windows)
void raiseWindowAboveMenuBar(QWidget *widget);
void raiseWindowAboveMenuBar(QWindow *window);

// QWindow::raise() also activates the app on macOS. Use this for windows that
// appear on hover, so they do not take the keyboard from another app.
void raiseWithoutActivating(QWindow *window);

// Lets a window react to the pointer while another app is in front. Qt drops
// enter, move and leave events of an inactive app on macOS. Call it after the
// native window exists; repeated calls are harmless. No-op elsewhere.
void enableHoverWhileInactive(QWindow *window);

// Sets click-through mode for a window (mouse events pass through to windows underneath)
void setWindowClickThrough(QWidget *widget, bool enabled);

// Sets window to float above other windows without stealing focus
// On macOS: Uses NSPanel with non-activating style
// On Windows: Uses WS_EX_NOACTIVATE
void setWindowFloatingWithoutFocus(QWidget *widget);

// Paints an opaque window that was just shown before returning, instead of on
// the next event loop pass. Qt only paints once a window is reported exposed.
// On Windows: delivers WM_PAINT. Qt answers by delivering all queued window
// events except user input, so windows shown just before it paint as well. That
// includes translucent ones, which never receive WM_PAINT themselves.
// Elsewhere: no-op, the window paints on the next event loop pass.
void paintShownWindowNow(QWidget *widget);

// Excludes a window from screen capture
// On Windows: Uses SetWindowDisplayAffinity with WDA_EXCLUDEFROMCAPTURE (Windows 10 2004+)
//   - Older Windows keeps the window visible instead of producing a blank capture placeholder.
// On macOS: Uses NSWindow.sharingType = NSWindowSharingNone
//   - Works with QScreen::grabWindow() and legacy CGWindowList APIs (macOS 10.5+)
//   - Does NOT affect ScreenCaptureKit on macOS 15+ (use SCContentFilter's
//     excludingWindows parameter for SCK exclusion)
void setWindowExcludedFromCapture(QWidget *widget, bool excluded);
void setWindowExcludedFromCapture(QWindow *window, bool excluded);

// Sets window to be visible on all virtual desktops/workspaces
// On macOS: Uses NSWindowCollectionBehaviorCanJoinAllSpaces
// On Windows: Uses WS_EX_TOOLWINDOW style
void setWindowVisibleOnAllWorkspaces(QWidget *widget, bool enabled);

// Prevents a native window from hiding automatically when the app deactivates.
// On macOS: Sets NSWindow.hidesOnDeactivate = NO after the native window exists.
// On Windows: No-op.
void preventWindowHideOnDeactivate(QWidget *widget);

// Reasserts a Qt cursor at the native platform layer.
// On macOS: maps system shapes or uploads custom pixmap cursors.
// On Windows: currently no-op (policy is still unified at the Qt layer).
void forceNativeCursor(const QCursor& cursor, QWidget *widget = nullptr);

// Raises window above overlay windows and their floating toolbars.
// On macOS: Sets NSWindow level to kCGScreenSaverWindowLevel + 2
// On Windows: No-op (Qt::WindowStaysOnTopHint is sufficient)
void raiseWindowAboveOverlays(QWidget *widget);

// Moves a visible window back above this process's other visible windows, if
// any of them has been stacked above it since it was shown.
// On Windows: top-most windows share one band, so a floating toolbar shown or
//   raised later, or an owner activated by a click, lands above the window.
// Elsewhere: no-op (macOS orders by window level, Linux paints in the host).
void keepWindowAboveOwnWindows(QWidget *widget);

// Raises a transient QWindow above its parent widget's native window level.
// On macOS: Sets NSWindow level to max(NSFloatingWindowLevel, parent + 1)
// On Windows: No-op (Qt::WindowStaysOnTopHint is sufficient)
void raiseTransientWindowAboveParent(QWindow *window, QWidget *parentWidget);

// Reapplies native frameless-tool-window styles to an overlay QWindow.
// On Windows: strips caption/control-box bits that can resurface after owner/transient changes.
// On macOS: no-op.
void reinforceFramelessToolWindow(QWindow *window);

#ifdef Q_OS_WIN
class QQuickView;
// For utility windows using QQuickView::SizeRootObjectToView.
void preserveMinimumViewSizeOnScreenChange(QQuickView* view);
#endif

#ifdef Q_OS_MACOS
// Submit pending layer and window changes on the GUI thread after Qt has
// finished drawing or showing a window. This does not wait for presentation.
void flushPendingWindowChanges();

// Recover a Qt-visible tool window that lost native focus or was ordered out.
void restoreNativeToolWindow(QWidget *widget);

// Undo the move Qt makes when it recreates the native window of a fixed-size
// widget, e.g. for the first embedded QQuickWidget. macOS reports such a window
// as zoomed while Qt's state for the new window is still normal, so Qt zooms it
// back while showing it. Pass the position from before the recreation. Later
// hides and shows keep the position too.
void restoreRecreatedWindowPosition(QWidget *widget, const QPoint &position);
#endif

#ifdef Q_OS_LINUX
// Requests native keyboard focus for unmanaged/bypass top-level windows.
// On Linux/X11: uses XSetInputFocus because Qt activation alone does not focus
// override-redirect windows. No declaration is exposed on other platforms.
void requestNativeWindowFocus(QWidget *widget);

// Sets only the X11 input shape, leaving the visible bounding shape unchanged.
// Region coordinates are widget-local logical pixels. Returns false if unavailable.
bool setWindowInputRegion(QWidget* widget, const QRegion& region);
#endif

// Hides the native title-bar icon for standard top-level QWindows.
// On Windows: removes the caption icon while preserving the normal title bar/buttons.
// On macOS: no-op.
void hideNativeWindowTitleBarIcon(QWindow *window);

// Hides the native title-bar icon for standard top-level QWidgets.
// Delegates to the backing QWindow after the native handle exists.
void hideNativeWindowTitleBarIcon(QWidget *widget);

#endif // WINDOWLEVEL_H
