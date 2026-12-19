#include "WindowDetector.h"
#include "WindowDetectorWinFilters.h"
#include "platform/WindowElementProbe_win.h"
#include "utils/CoordinateHelper.h"
#include <QScreen>
#include <QDebug>
#include <QFileInfo>
#include <QMutexLocker>
#include <QFutureWatcher>
#include <QScopeGuard>
#include <QtConcurrent/QtConcurrentRun>

#include <limits>
#include <unordered_set>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <psapi.h>
#include <oleacc.h>
#include <wrl/client.h>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "oleacc.lib")

namespace {

struct EnumWindowsContext {
    std::vector<DetectedElement> *windowCache;
    DWORD currentProcessId;
    DetectionFlags detectionFlags;
    DWORD parentProcessId;  // Set per top-level window before EnumChildWindows
};

// Forward declarations
BOOL CALLBACK enumWindowsProc(HWND hwnd, LPARAM lParam);
BOOL CALLBACK enumChildWindowsProc(HWND hwnd, LPARAM lParam);
int getMinimumSize(ElementType type);

// Workers only touch Win32 and value types. Resolve Qt monitor origins on
// the GUI thread, after rejecting superseded requests.
void resolveLogicalBounds(std::vector<DetectedElement>& snapshot)
{
    for (auto& element : snapshot) {
        const auto hwnd = reinterpret_cast<HWND>(
            static_cast<intptr_t>(static_cast<int32_t>(element.windowId)));
        element.bounds = CoordinateHelper::physicalToQtLogical(*element.nativePhysicalBounds, hwnd);
    }
}

std::vector<DetectedElement> enumerateWindowsSnapshot(DetectionFlags flags)
{
    std::vector<DetectedElement> cache;
    EnumWindowsContext context;
    context.windowCache = &cache;
    context.currentProcessId = GetCurrentProcessId();
    context.detectionFlags = flags;

    // EnumWindows returns windows in z-order (topmost first)
    EnumWindows(enumWindowsProc, reinterpret_cast<LPARAM>(&context));

    // Additionally enumerate menu windows directly if detecting context menus
    if (flags.testFlag(DetectionFlag::ContextMenus)) {
        std::unordered_set<uint32_t> existingIds;
        existingIds.reserve(cache.size());
        for (const auto &elem : cache) {
            existingIds.insert(elem.windowId);
        }

        HWND menuWnd = FindWindowExW(nullptr, nullptr, L"#32768", nullptr);
        while (menuWnd) {
            if (IsWindowVisible(menuWnd)) {
                RECT rect;
                if (GetWindowRect(menuWnd, &rect)) {
                    int width = rect.right - rect.left;
                    int height = rect.bottom - rect.top;
                    int minSize = getMinimumSize(ElementType::ContextMenu);

                    if (width >= minSize && height >= minSize) {
                        uint32_t windowId = reinterpret_cast<uintptr_t>(menuWnd) & 0xFFFFFFFF;
                        if (existingIds.find(windowId) == existingIds.end()) {
                            QRect physicalBounds(rect.left, rect.top, width, height);
                            DetectedElement element;
                            element.nativePhysicalBounds = physicalBounds;
                            element.windowTitle = QString();
                            element.ownerApp = QString();
                            element.windowLayer = 0;
                            element.windowId = windowId;
                            element.elementType = ElementType::ContextMenu;
                            DWORD menuPid = 0;
                            GetWindowThreadProcessId(menuWnd, &menuPid);
                            element.ownerPid = static_cast<qint64>(menuPid);
                            cache.insert(cache.begin(), element);
                            existingIds.insert(windowId);
                        }
                    }
                }
            }
            menuWnd = FindWindowExW(nullptr, menuWnd, L"#32768", nullptr);
        }
    }

    return cache;
}

// Check if element type should be included based on detection flags
bool shouldIncludeElementType(ElementType type, DetectionFlags flags)
{
    switch (type) {
    case ElementType::Window:
        return flags.testFlag(DetectionFlag::Windows);
    case ElementType::ContextMenu:
        return flags.testFlag(DetectionFlag::ContextMenus);
    case ElementType::PopupMenu:
        return flags.testFlag(DetectionFlag::PopupMenus);
    case ElementType::Dialog:
        return flags.testFlag(DetectionFlag::Dialogs);
    case ElementType::StatusBarItem:
        return flags.testFlag(DetectionFlag::StatusBarItems);
    case ElementType::Unknown:
        return false;
    }
    return false;
}

bool shouldPreferTopLevelBoundsForElementType(ElementType elementType)
{
    switch (elementType) {
    case ElementType::ContextMenu:
    case ElementType::PopupMenu:
    case ElementType::StatusBarItem:
        return true;
    case ElementType::Window:
    case ElementType::Dialog:
    case ElementType::Unknown:
        return false;
    }

    return false;
}

DetectionFlags flagsForQueryMode(DetectionFlags baseFlags, WindowDetector::QueryMode queryMode)
{
    if (queryMode == WindowDetector::QueryMode::TopLevelOnly) {
        baseFlags &= ~DetectionFlags(DetectionFlag::ChildControls);
    }
    return baseFlags;
}

// Get minimum size for element type
int getMinimumSize(ElementType type)
{
    switch (type) {
    case ElementType::Window:
        return 50;
    case ElementType::ContextMenu:
    case ElementType::PopupMenu:
    case ElementType::StatusBarItem:
        return 10;  // Reduced from 20 for compact UI elements
    case ElementType::Dialog:
        return 20;  // Reduced from 30 for small dialogs
    case ElementType::Unknown:
        return 50;
    }
    return 50;
}

QString getProcessName(DWORD processId)
{
    QString processName;
    // QueryFullProcessImageNameW needs no access to the process's memory.
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (hProcess) {
        WCHAR path[MAX_PATH];
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(hProcess, 0, path, &size)) {
            QString fullPath = QString::fromWCharArray(path);
            processName = QFileInfo(fullPath).baseName();
        }
        CloseHandle(hProcess);
    }
    return processName;
}

bool isWindowCloaked(HWND hwnd)
{
    BOOL cloaked = FALSE;
    HRESULT hr = DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    return SUCCEEDED(hr) && cloaked;
}

BOOL CALLBACK enumWindowsProc(HWND hwnd, LPARAM lParam)
{
    auto *context = reinterpret_cast<EnumWindowsContext *>(lParam);

    // Skip invisible windows
    if (!IsWindowVisible(hwnd)) {
        return TRUE;
    }

    // Skip cloaked windows (hidden UWP apps, virtual desktops)
    if (isWindowCloaked(hwnd)) {
        return TRUE;
    }

    // Skip our own process windows
    DWORD windowProcessId = 0;
    GetWindowThreadProcessId(hwnd, &windowProcessId);
    if (windowProcessId == context->currentProcessId) {
        return TRUE;
    }

    LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);

    // Skip fully transparent layered windows (invisible overlays)
    if (exStyle & WS_EX_LAYERED) {
        BYTE alpha = 255;
        if (GetLayeredWindowAttributes(hwnd, nullptr, &alpha, nullptr)) {
            if (alpha < 10) {  // Effectively invisible
                return TRUE;
            }
        }
    }

    // Check window class name for special window types
    WCHAR className[256] = {0};
    GetClassNameW(hwnd, className, 256);

    // Skip desktop shell windows — they span the entire virtual desktop
    // and are never useful detection targets on multi-monitor setups
    if (wcscmp(className, L"Progman") == 0 || wcscmp(className, L"WorkerW") == 0) {
        return TRUE;
    }

    const WindowDetectorWinFilters::TopLevelWindowTraits traits{
        className,
        context->detectionFlags.testFlag(DetectionFlag::ModernUI),
        (exStyle & WS_EX_TOOLWINDOW) != 0,
        (style & DS_MODALFRAME) != 0 || (exStyle & WS_EX_DLGMODALFRAME) != 0,
        (exStyle & WS_EX_APPWINDOW) != 0,
        GetWindow(hwnd, GW_OWNER) != nullptr
    };

    ElementType elementType = ElementType::Window;
    switch (WindowDetectorWinFilters::classifyTopLevelWindow(traits)) {
    case WindowDetectorWinFilters::TopLevelWindowKind::ContextMenu:
        elementType = ElementType::ContextMenu;
        break;
    case WindowDetectorWinFilters::TopLevelWindowKind::PopupMenu:
        elementType = ElementType::PopupMenu;
        break;
    case WindowDetectorWinFilters::TopLevelWindowKind::Dialog:
        elementType = ElementType::Dialog;
        break;
    case WindowDetectorWinFilters::TopLevelWindowKind::ToolWindow:
        // Check for tool windows (tooltips, floating toolbars, menus)
        // Tool windows with topmost flag near taskbar might be tray popups
        if (exStyle & WS_EX_TOPMOST) {
            RECT rect;
            if (GetWindowRect(hwnd, &rect)) {
                // Use per-monitor metrics instead of primary monitor only
                HMONITOR hMonitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi = { sizeof(MONITORINFO) };
                if (GetMonitorInfo(hMonitor, &mi)) {
                    int monitorBottom = mi.rcMonitor.bottom;
                    // If near bottom of monitor, likely a system tray popup
                    if (rect.bottom >= monitorBottom - 100) {
                        elementType = ElementType::StatusBarItem;
                    } else {
                        elementType = ElementType::PopupMenu;
                    }
                } else {
                    // Fallback to popup menu if monitor info unavailable
                    elementType = ElementType::PopupMenu;
                }
            } else {
                elementType = ElementType::PopupMenu;
            }
        } else {
            // Skip non-topmost tool windows unless detecting system UI
            if (!(context->detectionFlags & DetectionFlag::AllSystemUI)) {
                return TRUE;
            }
            elementType = ElementType::PopupMenu;
        }
        break;
    case WindowDetectorWinFilters::TopLevelWindowKind::Window:
        break;
    }

    // Check if this element type should be included
    if (!shouldIncludeElementType(elementType, context->detectionFlags)) {
        return TRUE;
    }

    // Get window bounds - prefer extended frame bounds for accurate visible area
    // This excludes hidden borders on maximized windows, drop shadows, etc.
    RECT rect;
    HRESULT hr = DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect));
    if (FAILED(hr)) {
        // Fallback to GetWindowRect if DWM fails
        if (!GetWindowRect(hwnd, &rect)) {
            return TRUE;
        }
    }

    int width = rect.right - rect.left;
    int height = rect.bottom - rect.top;

    // Get minimum size based on element type
    int minSize = getMinimumSize(elementType);
    if (width < minSize || height < minSize) {
        return TRUE;
    }

    // Skip minimized windows using proper Windows API
    if (IsIconic(hwnd)) {
        return TRUE;
    }

    // Additional safety: skip windows with extreme off-screen coordinates
    // (handles edge cases where IsIconic may not catch everything)
    if (rect.left <= -32000 || rect.top <= -32000) {
        return TRUE;
    }

    // Skip expensive API calls for window title and process name
    // These are only used for debug/hint display and not critical for window detection
    // This significantly improves performance, especially on high-DPI screens with many windows
    QString windowTitle;  // Empty - not needed for detection
    QString ownerApp;     // Empty - not needed for detection

    const QRect physicalBounds(rect.left, rect.top, width, height);
    DetectedElement element;
    element.nativePhysicalBounds = physicalBounds;
    element.windowTitle = windowTitle;
    element.ownerApp = ownerApp;
    element.windowLayer = 0;  // Windows doesn't have explicit layers like macOS
    element.windowId = reinterpret_cast<uintptr_t>(hwnd) & 0xFFFFFFFF;
    element.elementType = elementType;
    element.ownerPid = static_cast<qint64>(windowProcessId);

    context->windowCache->push_back(element);

    // If ChildControls flag is set, enumerate child controls within this window
    if (context->detectionFlags.testFlag(DetectionFlag::ChildControls)) {
        context->parentProcessId = windowProcessId;
        EnumChildWindows(hwnd, enumChildWindowsProc, lParam);
    }

    return TRUE;
}

// Callback for enumerating child controls within a window
BOOL CALLBACK enumChildWindowsProc(HWND hwnd, LPARAM lParam)
{
    auto *context = reinterpret_cast<EnumWindowsContext *>(lParam);

    // Skip invisible controls
    if (!IsWindowVisible(hwnd)) {
        return TRUE;
    }

    // Get control bounds
    RECT rect;
    if (!GetWindowRect(hwnd, &rect)) {
        return TRUE;
    }

    int width = rect.right - rect.left;
    int height = rect.bottom - rect.top;

    // Filter out tiny controls (noise) and giant containers
    const int MIN_CONTROL_SIZE = 5;
    const int MAX_REASONABLE_SIZE = 10000;
    if (width < MIN_CONTROL_SIZE || height < MIN_CONTROL_SIZE ||
        width > MAX_REASONABLE_SIZE || height > MAX_REASONABLE_SIZE) {
        return TRUE;
    }

    // Get control class name to identify type
    WCHAR className[256] = {0};
    GetClassNameW(hwnd, className, 256);

    // Skip desktop shell child windows and control types that aren't useful for selection
    if (wcscmp(className, L"WorkerW") == 0 ||
        wcscmp(className, L"msctls_statusbar32") == 0) {
        return TRUE;
    }

    // Classify control type based on class name
    ElementType elementType = ElementType::Window;  // Default

    // Common Win32 control classes
    if (wcscmp(className, L"Button") == 0) {
        elementType = ElementType::PopupMenu;  // Reuse for buttons
    }
    else if (wcscmp(className, L"Edit") == 0 ||
             wcscmp(className, L"RichEdit20W") == 0 ||
             wcscmp(className, L"RichEdit20A") == 0) {
        elementType = ElementType::PopupMenu;  // Reuse for text boxes
    }
    else if (wcscmp(className, L"Static") == 0) {
        elementType = ElementType::PopupMenu;  // Labels
    }
    else if (wcsstr(className, L"Pane") != nullptr ||
             wcsstr(className, L"Panel") != nullptr) {
        elementType = ElementType::Dialog;  // Panels/containers
    }

    const QRect physicalBounds(rect.left, rect.top, width, height);
    DetectedElement element;
    element.nativePhysicalBounds = physicalBounds;
    element.windowLayer = 1;  // Child elements have layer 1 (vs 0 for windows)
    element.windowId = reinterpret_cast<uintptr_t>(hwnd) & 0xFFFFFFFF;
    element.elementType = elementType;
    element.ownerPid = static_cast<qint64>(context->parentProcessId);

    context->windowCache->push_back(element);

    return TRUE;  // Continue enumeration
}

} // anonymous namespace

QRect snaptray::platform::probeWindowElement(quint32 windowId, qint64 ownerPid, QPoint physicalPoint)
{
    // WindowFromPoint would find our own fullscreen overlay. Descend from
    // the captured top-level HWND instead, rejecting recycled handles.
    HWND target = reinterpret_cast<HWND>(static_cast<intptr_t>(static_cast<int32_t>(windowId)));
    DWORD pid = 0;
    if (!target || !GetWindowThreadProcessId(target, &pid) || pid != ownerPid ||
        !IsWindowVisible(target) || IsIconic(target)) {
        return {};
    }
    constexpr int kMaxDepth = 5;
    for (int depth = 0; depth < kMaxDepth; ++depth) {
        POINT client{physicalPoint.x(), physicalPoint.y()};
        if (!ScreenToClient(target, &client)) {
            return {};
        }
        HWND child = ChildWindowFromPointEx(target, client,
            CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT);
        if (!child || child == target) {
            break;
        }
        target = child;
    }

    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(initialized)) {
        return {};
    }
    const auto cleanup = qScopeGuard([] { CoUninitialize(); });
    Microsoft::WRL::ComPtr<IAccessible> accessible;
    if (FAILED(AccessibleObjectFromWindow(target, OBJID_CLIENT, IID_PPV_ARGS(&accessible))) ||
        !accessible) {
        return {};
    }
    for (int depth = 0; depth < kMaxDepth; ++depth) {
        VARIANT hit{};
        const auto clear = qScopeGuard([&hit] { VariantClear(&hit); });
        if (accessible->accHitTest(physicalPoint.x(), physicalPoint.y(), &hit) != S_OK) {
            return {};
        }
        if (hit.vt == VT_DISPATCH && hit.pdispVal) {
            Microsoft::WRL::ComPtr<IAccessible> child;
            if (FAILED(hit.pdispVal->QueryInterface(IID_PPV_ARGS(&child))) || !child) {
                return {};
            }
            accessible = std::move(child);
            continue;
        }
        LONG x = 0, y = 0, width = 0, height = 0;
        if (hit.vt != VT_I4 || accessible->accLocation(&x, &y, &width, &height, hit) != S_OK ||
            width <= 0 || height <= 0) {
            return {};
        }
        const QRect bounds(x, y, width, height);
        return bounds.contains(physicalPoint) ? bounds : QRect();
    }
    return {};
}

WindowDetector::WindowDetector(QObject *parent)
    : QObject(parent)
    , m_currentScreen(nullptr)
    , m_enabled(true)
    , m_detectionFlags(DetectionFlag::All)
{
}

WindowDetector::~WindowDetector()
{
    if (m_refreshFuture.isValid() && m_refreshFuture.isRunning()) {
        m_refreshFuture.waitForFinished();
    }
}

bool WindowDetector::hasAccessibilityPermission(bool /*promptIfMissing*/)
{
    // No special permissions needed on Windows for window enumeration
    return true;
}

void WindowDetector::populateWindowMetadata(DetectedElement &element, bool includeTitle)
{
    // windowId holds the HWND truncated to 32 bits; Windows documents that
    // handles round-trip safely by sign-extending them back.
    HWND hwnd = reinterpret_cast<HWND>(
        static_cast<intptr_t>(static_cast<int32_t>(element.windowId)));
    if (!hwnd || !IsWindow(hwnd)) {
        return;
    }

    if (includeTitle && element.windowTitle.isEmpty()) {
        // Child controls report the title of their top-level window.
        HWND rootHwnd = GetAncestor(hwnd, GA_ROOT);
        if (!rootHwnd) {
            rootHwnd = hwnd;
        }
        constexpr int kMaxTitleLength = 512;
        WCHAR titleBuffer[kMaxTitleLength];
        const int titleLen = GetWindowTextW(rootHwnd, titleBuffer, kMaxTitleLength);
        element.windowTitle = QString::fromWCharArray(titleBuffer, titleLen);
    }

    if (element.ownerApp.isEmpty() && element.ownerPid > 0) {
        element.ownerApp = getProcessName(static_cast<DWORD>(element.ownerPid));
    }
}

void WindowDetector::setScreen(QScreen *screen)
{
    if (m_currentScreen != screen) {
        ++m_refreshRequestId;
        m_refreshComplete = true;
        QMutexLocker locker(&m_cacheMutex);
        m_cacheReady = false;
        m_cacheScreen = nullptr;
        m_currentScreen = screen;
    }
}

void WindowDetector::setEnabled(bool enabled)
{
    m_enabled = enabled;
}

bool WindowDetector::isEnabled() const
{
    return m_enabled;
}

DetectionFlags WindowDetector::detectionFlags() const
{
    return m_detectionFlags;
}

void WindowDetector::refreshWindowList(QueryMode queryMode)
{
    ++m_refreshRequestId;
    m_refreshComplete = false;
    const DetectionFlags flags = flagsForQueryMode(m_detectionFlags, queryMode);

    auto snapshot = enumerateWindowsSnapshot(flags);
    resolveLogicalBounds(snapshot);
    QMutexLocker locker(&m_cacheMutex);
    m_windowCache = std::move(snapshot);
    m_cacheScreen = m_currentScreen.data();
    m_cacheQueryMode = queryMode;
    m_cacheReady = true;

    m_refreshComplete = true;
}

void WindowDetector::refreshWindowListAsync(QueryMode queryMode)
{
    const auto request = ++m_refreshRequestId;
    const auto flags = flagsForQueryMode(m_detectionFlags, queryMode);
    const QPointer<QScreen> screen = m_currentScreen;
    m_refreshComplete = false;
    if (queryMode == QueryMode::TopLevelOnly) {
        // A new capture must not start with a previous capture's hover target.
        QMutexLocker locker(&m_cacheMutex);
        m_cacheReady = false;
        m_cacheScreen = nullptr;
    }

    // The worker never captures the detector. Closing a selector cannot
    // leave it dereferencing a deleted QObject or waiting for a GUI callback.
    using Watcher = QFutureWatcher<std::vector<DetectedElement>>;
    auto* watcher = new Watcher(this);
    connect(watcher, &Watcher::finished, this, [this, watcher, request, screen, queryMode]() {
        watcher->deleteLater();
        if (request != m_refreshRequestId.load()) {
            return;
        }
        if (!screen) {
            m_refreshComplete = true;
            emit windowListReady();
            return;
        }
        auto snapshot = watcher->future().takeResult();
        resolveLogicalBounds(snapshot);
        {
            QMutexLocker locker(&m_cacheMutex);
            mergePreservedTopLevelElements(snapshot, m_windowCache, m_cacheQueryMode,
                                           m_cacheScreen, queryMode, screen.data());
            m_windowCache = std::move(snapshot);
            m_cacheScreen = screen.data();
            m_cacheQueryMode = queryMode;
            m_cacheReady = true;
        }
        m_refreshComplete = true;
        emit windowListReady();
    });
    watcher->setFuture(QtConcurrent::run(enumerateWindowsSnapshot, flags));
}

bool WindowDetector::isRefreshComplete() const
{
    return m_refreshComplete.load();
}

bool WindowDetector::isWindowCacheReady(QueryMode queryMode) const
{
    QMutexLocker locker(&m_cacheMutex);
    return m_cacheReady &&
           m_cacheScreen == m_currentScreen.data() &&
           static_cast<int>(m_cacheQueryMode) >= static_cast<int>(queryMode);
}


std::optional<DetectedElement> WindowDetector::detectChildElementAt(
    const QPoint &screenPos,
    const DetectedElement &topWindow,
    size_t topLevelIndex) const
{
    std::optional<DetectedElement> bestChild;
    qint64 bestChildArea = (std::numeric_limits<qint64>::max)();
    const qint64 windowArea =
        static_cast<qint64>(topWindow.bounds.width()) * topWindow.bounds.height();

    for (size_t j = topLevelIndex + 1; j < m_windowCache.size(); ++j) {
        const auto &child = m_windowCache[j];

        // Stop when we reach the next top-level window
        if (child.windowLayer == 0) {
            break;
        }

        if (!child.bounds.contains(screenPos)) {
            continue;
        }

        // Skip child elements that cover >= 90% of the parent window area
        // (they provide no additional precision over whole-window detection)
        const qint64 childArea =
            static_cast<qint64>(child.bounds.width()) * child.bounds.height();
        if (windowArea > 0 && childArea * 100 / windowArea >= 90) {
            continue;
        }

        if (childArea < bestChildArea) {
            bestChildArea = childArea;
            bestChild = child;
        }
    }

    return bestChild;
}

std::optional<DetectedElement> WindowDetector::detectWindowAt(
    const QPoint &screenPos,
    QueryMode queryMode) const
{
    if (!m_enabled) {
        return std::nullopt;
    }

    // Cache screen geometry once for both the early bail-out and per-element clipping
    const QRect screenGeometry = m_currentScreen ? m_currentScreen->geometry() : QRect();

    if (!screenGeometry.isNull() && !screenGeometry.contains(screenPos)) {
        return std::nullopt;
    }

    // Lock mutex for thread-safe cache access
    QMutexLocker locker(&m_cacheMutex);

    if (!m_cacheReady || m_cacheScreen != m_currentScreen.data()) {
        return std::nullopt;
    }

    const bool detectChildren =
        queryMode == QueryMode::IncludeChildControls &&
        m_cacheQueryMode == QueryMode::IncludeChildControls &&
        m_detectionFlags.testFlag(DetectionFlag::ChildControls);

    // Iterate through cached elements in z-order (topmost first).
    // Layout: [Window A, Child A1, Child A2, Window B, Child B1, ...]
    // Child elements (windowLayer == 1) always follow their parent window
    // (windowLayer == 0) because EnumChildWindows runs inside enumWindowsProc.
    for (size_t i = 0; i < m_windowCache.size(); ++i) {
        const auto &element = m_windowCache[i];

        // Skip child elements at the top of the iteration -- they belong to a
        // window that didn't match the cursor. We only process children after
        // finding a matching parent window below.
        if (element.windowLayer == 1) {
            continue;
        }

        if (!element.bounds.contains(screenPos)) {
            continue;
        }

        // Filter to current screen: only return windows whose on-screen
        // portion actually contains the cursor. This prevents cross-monitor
        // false positives from windows that span the virtual desktop.
        if (!screenGeometry.isNull()) {
            QRect clipped = element.bounds.intersected(screenGeometry);
            if (!clipped.contains(screenPos)) {
                continue;
            }
        }

        // Found the topmost window containing the cursor.
        // Menu-like transient surfaces are more useful as their full top-level
        // bounds than as a single row/control under the cursor.
        if (shouldPreferTopLevelBoundsForElementType(element.elementType)) {
            return element;
        }

        // If child detection is enabled, scan its child elements for a better match.
        if (detectChildren) {
            const auto bestChild = detectChildElementAt(screenPos, element, i);
            if (bestChild.has_value()) {
                return bestChild;
            }
        }

        // No suitable child found; return the window itself.
        return element;
    }

    return std::nullopt;
}
