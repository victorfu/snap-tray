// Scroll area detection (Accessibility API) and scroll injection (CGEvent)
// for macOS. Compiled with ARC; Core Foundation objects are released by hand.
#include "scrollcapture/ScrollAreaLocator.h"
#include "scrollcapture/ScrollInjector.h"

#include "platform/MacAXElement.h"
#include "scrollcapture/ScrollTargetPoints.h"
#include "scrollcapture/MacScrollPosition.h"

#include <QJsonArray>
#include <QThread>

#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <unistd.h>
#include <utility>
#include <vector>

#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>

namespace snaptray::scrollcapture {

namespace {

using snaptray::platform::mac::copyAXBooleanAttribute;
using snaptray::platform::mac::copyAXElementAttribute;
using snaptray::platform::mac::copyAXNumberAttribute;
using snaptray::platform::mac::getAXElementFrame;
using snaptray::platform::mac::getAXElementRole;

constexpr float kAXMessagingTimeoutSeconds = 0.1f;
constexpr int kMaxAncestorWalk = 48;

const CFStringRef kManualAccessibilityAttribute = CFSTR("AXManualAccessibility");
const CFStringRef kEnhancedUserInterfaceAttribute = CFSTR("AXEnhancedUserInterface");
const QString kScrollAreaRole = QStringLiteral("AXScrollArea");
const QString kValueIndicatorRole = QStringLiteral("AXValueIndicator");
const QStringList kWalkStopRoles = {
    QStringLiteral("AXWindow"),
    QStringLiteral("AXApplication"),
    QStringLiteral("AXSystemWide"),
};

// Releases a Core Foundation reference when it goes out of scope.
template <typename T>
class ScopedCF
{
public:
    explicit ScopedCF(T ref = nullptr) : m_ref(ref) {}
    ~ScopedCF() { reset(); }
    ScopedCF(const ScopedCF&) = delete;
    ScopedCF& operator=(const ScopedCF&) = delete;
    ScopedCF(ScopedCF&& other) noexcept : m_ref(other.release()) {}
    ScopedCF& operator=(ScopedCF&& other) noexcept
    {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    T get() const { return m_ref; }
    explicit operator bool() const { return m_ref != nullptr; }
    void reset(T ref = nullptr)
    {
        if (m_ref) {
            CFRelease(m_ref);
        }
        m_ref = ref;
    }
    T release()
    {
        T ref = m_ref;
        m_ref = nullptr;
        return ref;
    }

private:
    T m_ref;
};

QJsonObject frameToJson(const CGRect& frame)
{
    return QJsonObject{
        {QStringLiteral("x"), frame.origin.x},
        {QStringLiteral("y"), frame.origin.y},
        {QStringLiteral("width"), frame.size.width},
        {QStringLiteral("height"), frame.size.height},
    };
}

QRect frameToRect(const CGRect& frame)
{
    return QRect(qRound(frame.origin.x), qRound(frame.origin.y),
                 qRound(frame.size.width), qRound(frame.size.height));
}

// First element of an array-valued attribute such as AXContents, retained.
AXUIElementRef copyFirstElementOfArray(AXUIElementRef element, CFStringRef attribute,
                                       const QString& requiredRole = QString())
{
    CFTypeRef valueRef = nullptr;
    if (AXUIElementCopyAttributeValue(element, attribute, &valueRef) != kAXErrorSuccess || !valueRef) {
        return nullptr;
    }
    ScopedCF<CFTypeRef> value(valueRef);
    if (CFGetTypeID(valueRef) != CFArrayGetTypeID()) {
        return nullptr;
    }

    const auto array = static_cast<CFArrayRef>(valueRef);
    for (CFIndex i = 0; i < CFArrayGetCount(array); ++i) {
        const void* item = CFArrayGetValueAtIndex(array, i);
        if (!item || CFGetTypeID(item) != AXUIElementGetTypeID()) {
            continue;
        }
        const auto child = static_cast<AXUIElementRef>(item);
        if (!requiredRole.isEmpty() && getAXElementRole(child) != requiredRole) {
            continue;
        }
        CFRetain(child);
        return child;
    }
    return nullptr;
}

struct WindowHit {
    pid_t processId = 0;
    QRect bounds;
    QString ownerName;
    int layer = 0;
};

// Front-most application window under the point that belongs to another
// process, so the probe's own overlay is never hit-tested.
std::optional<WindowHit> windowUnderPoint(const QPoint& point)
{
    ScopedCF<CFArrayRef> list(CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    if (!list) {
        return std::nullopt;
    }

    const pid_t ownProcessId = getpid();
    // Normal application windows; the Dock, menus and overlays sit higher.
    const int maxApplicationWindowLayer = CGWindowLevelForKey(kCGDockWindowLevelKey) - 1;
    for (CFIndex i = 0; i < CFArrayGetCount(list.get()); ++i) {
        const auto info = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(list.get(), i));
        int processId = 0;
        int layer = 0;
        double alpha = 1.0;
        const auto pidRef = static_cast<CFNumberRef>(CFDictionaryGetValue(info, kCGWindowOwnerPID));
        const auto layerRef = static_cast<CFNumberRef>(CFDictionaryGetValue(info, kCGWindowLayer));
        const auto alphaRef = static_cast<CFNumberRef>(CFDictionaryGetValue(info, kCGWindowAlpha));
        if (!pidRef || !CFNumberGetValue(pidRef, kCFNumberIntType, &processId) || processId == ownProcessId) {
            continue;
        }
        if (layerRef) {
            CFNumberGetValue(layerRef, kCFNumberIntType, &layer);
        }
        if (alphaRef) {
            CFNumberGetValue(alphaRef, kCFNumberDoubleType, &alpha);
        }
        if (layer < 0 || layer > maxApplicationWindowLayer || alpha <= 0.0) {
            continue;
        }

        CGRect bounds = CGRectZero;
        const auto boundsRef = static_cast<CFDictionaryRef>(CFDictionaryGetValue(info, kCGWindowBounds));
        if (!boundsRef || !CGRectMakeWithDictionaryRepresentation(boundsRef, &bounds) ||
            !CGRectContainsPoint(bounds, CGPointMake(point.x(), point.y()))) {
            continue;
        }

        WindowHit hit;
        hit.processId = static_cast<pid_t>(processId);
        hit.bounds = frameToRect(bounds);
        hit.layer = layer;
        if (const auto nameRef = static_cast<CFStringRef>(CFDictionaryGetValue(info, kCGWindowOwnerName))) {
            hit.ownerName = QString::fromCFString(nameRef);
        }
        return hit;
    }
    return std::nullopt;
}

// Chrome can expose the visible bounds of an ARIA log without exposing
// its scrollbar. Retain the log itself for pinned input only. Never
// redirect to the surrounding AXScrollArea if the log disappears.
bool isMessageLog(AXUIElementRef element)
{
    CFTypeRef subrole = nullptr;
    if (AXUIElementCopyAttributeValue(element, kAXSubroleAttribute, &subrole) != kAXErrorSuccess)
        return false;
    ScopedCF<CFTypeRef> value(subrole);
    return value && CFEqual(value.get(), CFSTR("AXApplicationLog"));
}

enum class AreaHit { NotScrollable, Outside, Inside };

AreaHit scrollAreaHit(AXUIElementRef element, const QString& role, const QPoint& point, bool includeLog)
{
    if (role != kScrollAreaRole && !(includeLog && role == "AXGroup" && isMessageLog(element))) {
        ScopedCF<AXUIElementRef> scrollBar(copyAXElementAttribute(element, kAXVerticalScrollBarAttribute));
        if (!scrollBar) return AreaHit::NotScrollable;
    }
    CGRect frame = CGRectZero;
    return getAXElementFrame(element, frame) && macScrollAreaContainsPoint(frameToRect(frame), point)
        ? AreaHit::Inside : AreaHit::Outside;
}

// Innermost scroll area of an application at a point, retained, or null.
AXUIElementRef copyInnermostScrollAreaAt(pid_t processId, const QPoint& point, bool includeLog = false)
{
    ScopedCF<AXUIElementRef> application(AXUIElementCreateApplication(processId));
    AXUIElementSetMessagingTimeout(application.get(), kAXMessagingTimeoutSeconds);
    AXUIElementRef hitElement = nullptr;
    if (AXUIElementCopyElementAtPosition(application.get(), static_cast<float>(point.x()),
                                         static_cast<float>(point.y()), &hitElement) != kAXErrorSuccess) {
        return nullptr;
    }
    ScopedCF<AXUIElementRef> current(hitElement);
    for (int depth = 0; depth < kMaxAncestorWalk && current; ++depth) {
        AXUIElementSetMessagingTimeout(current.get(), kAXMessagingTimeoutSeconds);
        const QString role = getAXElementRole(current.get());
        if (kWalkStopRoles.contains(role)) {
            break;
        }
        const auto hit = scrollAreaHit(current.get(), role, point, includeLog);
        if (hit == AreaHit::Inside) return current.release();
        if (includeLog && hit == AreaHit::Outside) return nullptr;
        current.reset(copyAXElementAttribute(current.get(), kAXParentAttribute));
    }
    return nullptr;
}

CFTypeRef copyDocumentURL(AXUIElementRef element)
{
    CFTypeRef value = nullptr;
    if (element && AXUIElementCopyAttributeValue(element, CFSTR("AXURL"), &value) == kAXErrorSuccess
        && value && CFGetTypeID(value) == CFURLGetTypeID()) return value;
    if (value) CFRelease(value);
    return nullptr;
}

// Read only geometry. In Chrome the element frame is clipped to the
// viewport, but the first character's range can retain its offscreen y.
bool firstCharacterFrame(AXUIElementRef node, CGRect& frame)
{
    CFRange range = CFRangeMake(0, 1);
    ScopedCF<AXValueRef> parameter(AXValueCreate(kAXValueTypeCFRange, &range));
    CFTypeRef value = nullptr;
    if (!parameter) return false;
    const auto error = AXUIElementCopyParameterizedAttributeValue(
        node, kAXBoundsForRangeParameterizedAttribute, parameter.get(), &value);
    ScopedCF<CFTypeRef> result(value);
    return error == kAXErrorSuccess && value && CFGetTypeID(value) == AXValueGetTypeID()
        && AXValueGetValue(static_cast<AXValueRef>(value), kAXValueTypeCGRect, &frame)
        && !CGRectIsEmpty(frame);
}

class StructureAnchors
{
public:
    void start(AXUIElementRef area, const QString& bundle, bool visibleChromeRows)
    {
        m_chrome = bundle == QStringLiteral("com.google.Chrome")
            || (visibleChromeRows && bundle == QStringLiteral("com.google.chrome.for.testing"));
        m_visibleChromeRows = m_chrome && visibleChromeRows;
        if (!m_chrome && bundle != QStringLiteral("com.apple.finder")) return;
        const auto role = m_chrome ? QStringLiteral("AXWebArea") : QStringLiteral("AXOutline");
        m_document.reset(copyFirstElementOfArray(area, kAXContentsAttribute, role));
        if (!m_document) return;
        const auto attr = m_chrome ? kAXChildrenAttribute : kAXRowsAttribute;
        if (AXUIElementGetAttributeValueCount(m_document.get(), attr, &m_count) != kAXErrorSuccess
            || m_count < 3) return;
        if (m_visibleChromeRows) {
            // Retain the original sequence. Never identify a replacement
            // by its index alone, even if the child count stays constant.
            constexpr CFIndex kMaxBlocks = 256;
            if (m_count <= kMaxBlocks) m_blocks = copyBlocks();
            return;
        }
        if (m_chrome) {
            // Leading ranges can change rounding as they cross the top of
            // the viewport. Use three fixed trailing paragraphs, separated
            // by at least a quarter viewport, never swap them mid-run.
            CGRect viewport = CGRectZero;
            if (!getAXElementFrame(area, viewport)) return;
            constexpr CFIndex kMaxLookback = 64;
            double previousY = 0;
            for (CFIndex i = m_count - 1; i >= 0 && m_count - i <= kMaxLookback; --i) {
                auto element = at(i);
                CGRect box = CGRectZero;
                if (!element || !firstCharacterFrame(element.get(), box)) return;
                if (!m_nodes.empty() && previousY - box.origin.y < viewport.size.height / 4) continue;
                previousY = box.origin.y;
                m_indices.insert(m_indices.begin(), i);
                m_nodes.insert(m_nodes.begin(), std::move(element));
                if (m_nodes.size() == 3) break;
            }
        } else {
            m_indices = {0, m_count / 2, m_count - 1};
            for (const auto index : m_indices) {
                auto element = at(index);
                if (!element) return;
                m_nodes.push_back(std::move(element));
            }
        }
    }

    void sample(AXUIElementRef document, QJsonObject& diagnostics) const
    {
        diagnostics.insert("anchorKind", m_visibleChromeRows ? "chrome_visible" : (m_chrome ? "chrome_range" : "finder_row"));
        diagnostics.insert("anchorItemCount", qint64(m_count));
        if (!document || !m_document || (!m_blocks && m_nodes.size() != 3) || !CFEqual(document, m_document.get())) return;
        CFIndex count = 0;
        const auto attr = m_chrome ? kAXChildrenAttribute : kAXRowsAttribute;
        if (AXUIElementGetAttributeValueCount(document, attr, &count) != kAXErrorSuccess || count != m_count)
            return;
        QJsonArray boxes;
        if (m_blocks) {
            const auto blocks = copyBlocks();
            if (!blocks || !CFEqual(m_blocks.get(), blocks.get())) {
                diagnostics.insert("chromeBlockFailure", "identity_changed");
                return;
            }
            const auto viewport = diagnostics.value("contentsFrame").toObject();
            const double top = viewport.value("y").toDouble();
            const double bottom = top + viewport.value("height").toDouble();
            for (CFIndex i = 0; i < count; ++i) {
                const auto item = CFArrayGetValueAtIndex(blocks.get(), i);
                if (!item || CFGetTypeID(item) != AXUIElementGetTypeID()) return;
                const auto node = static_cast<AXUIElementRef>(item);
                CGRect box = CGRectZero;
                if (!getAXElementFrame(node, box)) {
                    diagnostics.insert("chromeBlockFailure", "unreadable_frame");
                    return;
                }
                if (CGRectIsEmpty(box) || CGRectGetMinY(box) <= top || CGRectGetMaxY(box) >= bottom) continue;
                const auto role = getAXElementRole(node);
                if (role != QStringLiteral("AXGroup") && role != QStringLiteral("AXStaticText")) {
                    diagnostics.insert("chromeBlockFailure", "unsupported_role");
                    diagnostics.insert("chromeBlockRole", role);
                    return;
                }
                auto observation = frameToJson(box);
                observation.insert("index", qint64(i));
                boxes.append(observation);
            }
            if (boxes.size() >= 3) diagnostics.insert("anchorFrames", boxes);
            else diagnostics.insert("chromeBlockFailure", "too_few_visible_blocks");
            return;
        }
        for (const auto index : m_indices) {
            auto current = at(index);
            if (!current || !CFEqual(current.get(), m_nodes[boxes.size()].get())) return;
            CGRect box = CGRectZero;
            if (m_chrome ? !firstCharacterFrame(current.get(), box) : !getAXElementFrame(current.get(), box))
                return;
            boxes.append(frameToJson(box));
        }
        diagnostics.insert("anchorFrames", boxes);
    }

private:
    ScopedCF<CFArrayRef> copyBlocks() const
    {
        CFArrayRef items = nullptr;
        const auto error = AXUIElementCopyAttributeValues(m_document.get(), kAXChildrenAttribute, 0, m_count, &items);
        ScopedCF<CFArrayRef> result(items);
        if (error != kAXErrorSuccess || !items || CFArrayGetCount(items) != m_count)
            return ScopedCF<CFArrayRef>();
        return result;
    }

    ScopedCF<AXUIElementRef> at(CFIndex index) const
    {
        CFArrayRef items = nullptr;
        const auto attr = m_chrome ? kAXChildrenAttribute : kAXRowsAttribute;
        const auto error = AXUIElementCopyAttributeValues(m_document.get(), attr, index, 1, &items);
        ScopedCF<CFArrayRef> values(items);
        if (error != kAXErrorSuccess || !items || CFArrayGetCount(items) != 1) return ScopedCF<AXUIElementRef>();
        const auto value = CFArrayGetValueAtIndex(items, 0);
        if (!value || CFGetTypeID(value) != AXUIElementGetTypeID()) return ScopedCF<AXUIElementRef>();
        const auto node = static_cast<AXUIElementRef>(value);
        const auto role = getAXElementRole(node);
        if (m_chrome && role == QStringLiteral("AXGroup")) {
            CFIndex children = 0;
            if (AXUIElementGetAttributeValueCount(node, kAXChildrenAttribute, &children) != kAXErrorSuccess
                || children != 1) return ScopedCF<AXUIElementRef>();
            return ScopedCF<AXUIElementRef>(copyFirstElementOfArray(node, kAXChildrenAttribute,
                                                                  QStringLiteral("AXStaticText")));
        }
        if (role != (m_chrome ? QStringLiteral("AXStaticText") : QStringLiteral("AXRow"))) return ScopedCF<AXUIElementRef>();
        CFRetain(node);
        return ScopedCF<AXUIElementRef>(node);
    }

    bool m_chrome = false;
    bool m_visibleChromeRows = false;
    CFIndex m_count = 0;
    ScopedCF<AXUIElementRef> m_document;
    ScopedCF<CFArrayRef> m_blocks;
    std::vector<CFIndex> m_indices;
    std::vector<ScopedCF<AXUIElementRef>> m_nodes;
};

// Rebind in the middle of the selected viewport before each wheel event.
// Chromium clips element frames at the edges. Holding the same AX objects
// across one step avoids matching replacement rows by index or by text.
class WebAnchors
{
public:
    bool bind(pid_t pid, AXUIElementRef area, const QRect& viewport, double origin)
    {
        ScopedCF<AXUIElementRef> app(AXUIElementCreateApplication(pid));
        AXUIElementSetMessagingTimeout(app.get(), kAXMessagingTimeoutSeconds);
        constexpr int kSlices = 8;
        for (int row : {3, 4, 5}) {
            for (int column : {2, 4, 6, 1}) {
                const QPoint point = viewport.topLeft() + QPoint(viewport.width() * column / kSlices,
                                                               viewport.height() * row / kSlices);
                AXUIElementRef hit = nullptr;
                if (AXUIElementCopyElementAtPosition(app.get(), point.x(), point.y(), &hit) != kAXErrorSuccess || !hit)
                    continue;
                ScopedCF<AXUIElementRef> node(hit);
                const auto role = getAXElementRole(hit);
                if (role != "AXStaticText" && role != "AXGroup" && role != "AXLink") continue;
                CGRect rect{};
                if (!getAXElementFrame(hit, rect) || !frameToRect(rect).contains(point)
                    || rect.size.height > viewport.height() / 4) continue;
                ScopedCF<AXUIElementRef> owner(copyInnermostScrollAreaAt(pid, point, true));
                if (!owner || !CFEqual(owner.get(), area)) continue;
                const QRectF box = QRectF::fromCGRect(rect);
                if (!m_items.empty() && box.top() <= m_items.back().box.top()) continue;
                m_items.push_back({std::move(node), box});
                break;
            }
        }
        m_origin = origin;
        return m_items.size() >= 2 && offset() == origin;
    }

    std::optional<double> offset() const
    {
        std::optional<double> delta;
        for (const auto& item : m_items) {
            CGRect rect{};
            if (!getAXElementFrame(item.node.get(), rect)) return std::nullopt;
            const auto shift = macAnchorShift(item.box, QRectF::fromCGRect(rect));
            if (!shift || (delta && delta != shift)) return std::nullopt;
            delta = shift;
        }
        if (!delta) return std::nullopt;
        return m_origin + *delta;
    }

private:
    struct Item {
        ScopedCF<AXUIElementRef> node;
        QRectF box;
    };
    std::vector<Item> m_items;
    double m_origin = 0;
};

class MacScrollArea final : public ScrollArea
{
public:
    MacScrollArea(AXUIElementRef element, pid_t processId, int level, int availableLevels,
                  QString appName, QString appVersion, QJsonObject hitDiagnostics,
                  const LocateOptions& options, ScopedCF<AXUIElementRef> textAnchor)
        : m_element(element)
        , m_processId(processId)
        , m_level(level)
        , m_availableLevels(availableLevels)
        , m_appName(std::move(appName))
        , m_appVersion(std::move(appVersion))
        , m_hitDiagnostics(std::move(hitDiagnostics))
        , m_verifyWebDocument(options.verifyWebDocument)
        , m_textAnchor(std::move(textAnchor))
    {
        const auto bundle = m_hitDiagnostics.value("bundleIdentifier").toString();
        if (options.trackStructureAnchors && (bundle == "com.google.Chrome" || bundle == "com.apple.finder"
            || (options.trackVisibleChromeRows && bundle == "com.google.chrome.for.testing"))) {
            m_anchors.emplace();
            m_anchors->start(m_element.get(), bundle, options.trackVisibleChromeRows);
        }
        if (m_verifyWebDocument || options.retainDocument) {
            m_document.reset(copyFirstElementOfArray(m_element.get(), kAXContentsAttribute, QStringLiteral("AXWebArea")));
            m_documentURL.reset(copyDocumentURL(m_document.get()));
        }
    }

    bool bindAnchors(const QRect& viewport, double origin)
    {
        WebAnchors next;
        if (!next.bind(m_processId, m_element.get(), viewport, origin)
            || (m_webAnchors && m_webAnchors->offset() != origin)) return false;
        m_webAnchors = std::move(next);
        return true;
    }

    void releaseAnchors() { m_webAnchors.reset(); }
    bool hasWebAnchors() const { return m_webAnchors.has_value(); }
    AXUIElementRef element() const { return m_element.get(); }
    pid_t processId() const { return m_processId; }

    ScrollAreaSnapshot snapshot() const override
    {
        ScrollAreaSnapshot snapshot;
        snapshot.level = m_level;
        snapshot.availableLevels = m_availableLevels;
        snapshot.processId = m_processId;
        snapshot.appName = m_appName;
        snapshot.appVersion = m_appVersion;
        snapshot.role = getAXElementRole(m_element.get());
        snapshot.diagnostics = m_hitDiagnostics;

        CGRect frame = CGRectZero;
        if (!getAXElementFrame(m_element.get(), frame)) {
            snapshot.diagnostics.insert(QStringLiteral("frameReadable"), false);
            return snapshot;
        }
        snapshot.bounds = frameToRect(frame);
        readPosition(frame, snapshot);
        if (m_webAnchors) {
            snapshot.position.relativeOffset = m_webAnchors->offset();
            if (snapshot.position.relativeOffset) snapshot.position.sources << QStringLiteral("AXRetainedFrames");
        }
        if (m_textAnchor) {
            CGRect anchor = CGRectZero;
            if (getAXElementFrame(m_textAnchor.get(), anchor)) {
                snapshot.diagnostics.insert(QStringLiteral("textAnchorFrame"), frameToJson(anchor));
            }
        }
        return snapshot;
    }

private:
    void readPosition(const CGRect& frame, ScrollAreaSnapshot& snapshot) const
    {
        ScrollPosition& position = snapshot.position;
        QJsonObject& diagnostics = snapshot.diagnostics;
        QRectF viewport(frame.origin.x, frame.origin.y, frame.size.width, frame.size.height);
        CGRect barFrame = CGRectZero;

        ScopedCF<AXUIElementRef> scrollBar(copyAXElementAttribute(m_element.get(), kAXVerticalScrollBarAttribute));
        diagnostics.insert(QStringLiteral("hasVerticalScrollBar"), static_cast<bool>(scrollBar));
        if (scrollBar) {
            if (const auto value = copyAXNumberAttribute(scrollBar.get(), kAXValueAttribute)) {
                diagnostics.insert(QStringLiteral("scrollBarValue"), *value);
                position.fraction = std::clamp(*value, 0.0, 1.0);
                position.sources << QStringLiteral("AXVerticalScrollBar.AXValue");
            }
            if (getAXElementFrame(scrollBar.get(), barFrame)) {
                diagnostics.insert(QStringLiteral("scrollBarFrame"), frameToJson(barFrame));
                ScopedCF<AXUIElementRef> indicator(
                    copyFirstElementOfArray(scrollBar.get(), kAXChildrenAttribute, kValueIndicatorRole));
                CGRect indicatorFrame = CGRectZero;
                if (indicator && getAXElementFrame(indicator.get(), indicatorFrame) && barFrame.size.height > 0) {
                    diagnostics.insert(QStringLiteral("valueIndicatorFrame"), frameToJson(indicatorFrame));
                    position.viewportRatio = std::clamp(indicatorFrame.size.height / barFrame.size.height, 0.0, 1.0);
                    position.sources << QStringLiteral("AXValueIndicator");
                }
            }
        }

        ScopedCF<AXUIElementRef> contents(copyFirstElementOfArray(m_element.get(), kAXContentsAttribute));
        CGRect contentsFrame = CGRectZero;
        QString contentsRole;
        std::optional<QRectF> documentFrame;
        if (contents && getAXElementFrame(contents.get(), contentsFrame)) {
            contentsRole = getAXElementRole(contents.get());
            diagnostics.insert(QStringLiteral("contentsRole"), contentsRole);
            diagnostics.insert(QStringLiteral("contentsFrame"), frameToJson(contentsFrame));
            documentFrame = QRectF(contentsFrame.origin.x, contentsFrame.origin.y,
                                   contentsFrame.size.width, contentsFrame.size.height);
            if (contentsRole == QStringLiteral("AXOutline") && diagnostics.value("bundleIdentifier") == "com.apple.finder") {
                ScopedCF<AXUIElementRef> header(copyAXElementAttribute(contents.get(), kAXHeaderAttribute));
                if (header) {
                    CGRect headerFrame = CGRectZero;
                    diagnostics.insert("outerScrollFrame", frameToJson(frame));
                    if (getAXElementFrame(header.get(), headerFrame)) {
                        diagnostics.insert("fixedHeaderFrame", frameToJson(headerFrame));
                    }
                    snapshot.bounds = finderListViewport(snapshot.bounds, frameToRect(headerFrame), frameToRect(barFrame));
                    if (!snapshot.bounds.isValid()) return;
                    viewport = QRectF(snapshot.bounds);
                }
            }
            if (contentsRole == QStringLiteral("AXWebArea")) {
                diagnostics.insert(QStringLiteral("contentsGeometryIgnored"),
                                   QStringLiteral("web_area_frame_is_not_document_geometry"));
            }
        }
        if (m_document && !m_verifyWebDocument) {
            ScopedCF<CFTypeRef> url(copyDocumentURL(contents.get()));
            diagnostics.insert("documentChanged", !contents || !CFEqual(m_document.get(), contents.get())
                || (m_documentURL && (!url || !CFEqual(m_documentURL.get(), url.get()))));
        }
        if (m_verifyWebDocument) {
            ScopedCF<CFTypeRef> url(copyDocumentURL(contents.get()));
            const QPoint point = snapshot.bounds.center();
            const auto window = windowUnderPoint(point);
            ScopedCF<AXUIElementRef> hit(window && window->processId == m_processId
                ? copyInnermostScrollAreaAt(m_processId, point) : nullptr);
            const bool matches = hit && CFEqual(hit.get(), m_element.get())
                && m_document && contents && CFEqual(m_document.get(), contents.get())
                && m_documentURL && url && CFEqual(m_documentURL.get(), url.get());
            diagnostics.insert(QStringLiteral("webDocumentVerified"), matches);
        }
        if (m_anchors) m_anchors->sample(contents.get(), diagnostics);
        resolveMacScrollPosition(position, viewport, contentsRole, documentFrame);
    }

    ScopedCF<AXUIElementRef> m_element;
    pid_t m_processId = 0;
    int m_level = 0;
    int m_availableLevels = 0;
    QString m_appName;
    QString m_appVersion;
    QJsonObject m_hitDiagnostics;
    std::optional<WebAnchors> m_webAnchors;
    std::optional<StructureAnchors> m_anchors;
    bool m_verifyWebDocument;
    ScopedCF<AXUIElementRef> m_document;
    ScopedCF<CFTypeRef> m_documentURL;
    ScopedCF<AXUIElementRef> m_textAnchor;
};

class MacScrollAreaLocator final : public ScrollAreaLocator
{
public:
    ~MacScrollAreaLocator() override { restoreAccessibility(); }

    bool isAvailable() const override { return true; }

    LocateResult locateAt(const QPoint& globalPos, const LocateOptions& options) override
    {
        if (!AXIsProcessTrusted()) {
            LocateResult result;
            result.status = LocateStatus::PermissionDenied;
            result.detail = QStringLiteral(
                "Accessibility permission is required (System Settings > Privacy & Security > Accessibility)");
            return result;
        }

        const int maxAttempts = std::max(1, options.maxAttempts);
        LocateResult result;
        qint64 pendingPid = 0;
        for (int attempt = 1; attempt <= maxAttempts; ++attempt) {
            result = locateOnce(globalPos, options);
            result.attempts = attempt;
            if (pendingPid && result.processId != pendingPid) {
                result.area.reset();
                result.status = LocateStatus::NoScrollArea;
                result.detail = QStringLiteral("target changed during Chrome tree lookup");
                break;
            }
            bool pendingChromeTree = false;
            if (options.trackVisibleChromeRows && result.area) {
                const auto d = result.area->snapshot().diagnostics;
                pendingChromeTree = (d.value("bundleIdentifier") == "com.google.Chrome"
                    || d.value("bundleIdentifier") == "com.google.chrome.for.testing")
                    && d.value("anchorItemCount").toInteger() == 0;
                if (pendingChromeTree) pendingPid = result.processId;
            }
            if ((result.status != LocateStatus::NoScrollArea && !pendingChromeTree) || attempt == maxAttempts) {
                break;
            }
            QThread::msleep(static_cast<unsigned long>(std::max(0, options.retryDelayMs)));
        }
        return result;
    }

    QJsonObject requestFullAccessibilityTree(qint64 processId, AccessibilityBoost boost) override
    {
        const auto pid = static_cast<pid_t>(processId);
        auto it = m_boosted.find(pid);
        if (it == m_boosted.end()) {
            // Remember what was there before touching anything.
            BoostedApplication state;
            state.application.reset(AXUIElementCreateApplication(pid));
            AXUIElementSetMessagingTimeout(state.application.get(), kAXMessagingTimeoutSeconds);
            CFTypeRef previousManual = nullptr;
            if (AXUIElementCopyAttributeValue(state.application.get(), kManualAccessibilityAttribute,
                                              &previousManual) == kAXErrorSuccess) {
                state.previousManual.reset(previousManual);
            } else if (previousManual) {
                CFRelease(previousManual);
            }
            state.enhancedWasOn = copyAXBooleanAttribute(state.application.get(),
                                                         kEnhancedUserInterfaceAttribute).value_or(false);
            it = m_boosted.emplace(pid, std::move(state)).first;
        }
        BoostedApplication& state = it->second;

        QJsonObject result{
            {QStringLiteral("supported"), true},
            {QStringLiteral("mode"), QLatin1String(accessibilityBoostName(boost))},
            {QStringLiteral("enhancedUserInterfaceWasOn"), state.enhancedWasOn},
        };
        if (boost != AccessibilityBoost::EnhancedUserInterface) {
            const AXError error = AXUIElementSetAttributeValue(
                state.application.get(), kManualAccessibilityAttribute, kCFBooleanTrue);
            state.didSetManual = true;
            result.insert(QStringLiteral("AXManualAccessibility"), static_cast<int>(error));
        }
        if (boost != AccessibilityBoost::ManualAccessibility) {
            if (state.enhancedWasOn) {
                // VoiceOver or another client turned it on; turning it off
                // later would break that client, so do not take ownership.
                result.insert(QStringLiteral("AXEnhancedUserInterface"), QStringLiteral("already_on"));
            } else {
                const AXError error = AXUIElementSetAttributeValue(
                    state.application.get(), kEnhancedUserInterfaceAttribute, kCFBooleanTrue);
                state.didEnableEnhanced = true;
                result.insert(QStringLiteral("AXEnhancedUserInterface"), static_cast<int>(error));
            }
        }
        return result;
    }

    void restoreAccessibility() override
    {
        for (auto& entry : m_boosted) {
            BoostedApplication& state = entry.second;
            if (state.didSetManual) {
                AXUIElementSetAttributeValue(state.application.get(), kManualAccessibilityAttribute,
                                             state.previousManual ? state.previousManual.get() : kCFBooleanFalse);
            }
            // Chromium counts enhanced-UI requests: withdraw only our own.
            if (state.didEnableEnhanced) {
                AXUIElementSetAttributeValue(state.application.get(), kEnhancedUserInterfaceAttribute,
                                             kCFBooleanFalse);
            }
        }
        m_boosted.clear();
    }

    QJsonObject environment() const override
    {
        QJsonObject environment;
        @autoreleasepool {
            NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
            NSString* showScrollBars = [defaults stringForKey:@"AppleShowScrollBars"];
            environment.insert(QStringLiteral("appleShowScrollBars"),
                               showScrollBars ? QString::fromNSString(showScrollBars)
                                              : QStringLiteral("Automatic (default)"));
            environment.insert(QStringLiteral("preferredScrollerStyle"),
                               [NSScroller preferredScrollerStyle] == NSScrollerStyleOverlay
                                   ? QStringLiteral("overlay")
                                   : QStringLiteral("legacy"));
            if ([defaults objectForKey:@"com.apple.swipescrolldirection"]) {
                environment.insert(QStringLiteral("naturalScrolling"),
                                   static_cast<bool>([defaults boolForKey:@"com.apple.swipescrolldirection"]));
            }
        }
        environment.insert(QStringLiteral("accessibilityTrusted"), static_cast<bool>(AXIsProcessTrusted()));
        environment.insert(QStringLiteral("postEventAccess"), static_cast<bool>(CGPreflightPostEventAccess()));
        environment.insert(QStringLiteral("screenCaptureAccess"), static_cast<bool>(CGPreflightScreenCaptureAccess()));
        return environment;
    }

private:
    struct BoostedApplication {
        ScopedCF<AXUIElementRef> application;
        ScopedCF<CFTypeRef> previousManual;
        bool enhancedWasOn = false;
        bool didSetManual = false;
        bool didEnableEnhanced = false;
    };

    std::map<pid_t, BoostedApplication> m_boosted;

    static void readApplicationInfo(pid_t processId, QString* name, QString* version, QJsonObject& diagnostics)
    {
        @autoreleasepool {
            NSRunningApplication* application =
                [NSRunningApplication runningApplicationWithProcessIdentifier:processId];
            if (application.bundleIdentifier) {
                diagnostics.insert(QStringLiteral("bundleIdentifier"), QString::fromNSString(application.bundleIdentifier));
            }
            if (application.localizedName) {
                *name = QString::fromNSString(application.localizedName);
            }
            if (application.bundleURL) {
                NSBundle* bundle = [NSBundle bundleWithURL:application.bundleURL];
                id shortVersion = [bundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
                if ([shortVersion isKindOfClass:[NSString class]]) {
                    *version = QString::fromNSString(shortVersion);
                }
            }
        }
    }

    LocateResult locateOnce(const QPoint& globalPos, const LocateOptions& options) const
    {
        const int level = options.level;
        LocateResult result;
        const std::optional<WindowHit> window = windowUnderPoint(globalPos);
        if (!window) {
            result.status = LocateStatus::NoWindow;
            result.detail = QStringLiteral("no application window under the point");
            return result;
        }
        result.processId = window->processId;

        QJsonObject hitDiagnostics{
            {QStringLiteral("windowOwner"), window->ownerName},
            {QStringLiteral("windowLayer"), window->layer},
            {QStringLiteral("windowBounds"), QJsonObject{
                {QStringLiteral("x"), window->bounds.x()},
                {QStringLiteral("y"), window->bounds.y()},
                {QStringLiteral("width"), window->bounds.width()},
                {QStringLiteral("height"), window->bounds.height()},
            }},
        };

        ScopedCF<AXUIElementRef> application(AXUIElementCreateApplication(window->processId));
        AXUIElementSetMessagingTimeout(application.get(), kAXMessagingTimeoutSeconds);
        if (options.retainDocument) {
            // Reading the focused window starts Chromium's lazy AX provider.
            ScopedCF<AXUIElementRef> focused(copyAXElementAttribute(application.get(), kAXFocusedWindowAttribute));
            CGRect focusedBounds{};
            if (!focused || !getAXElementFrame(focused.get(), focusedBounds)
                || frameToRect(focusedBounds) != window->bounds) {
                result.status = LocateStatus::NoWindow;
                return result;
            }
        }
        AXUIElementRef hitElement = nullptr;
        const AXError hitError = AXUIElementCopyElementAtPosition(
            application.get(), static_cast<float>(globalPos.x()), static_cast<float>(globalPos.y()), &hitElement);
        ScopedCF<AXUIElementRef> current(hitElement);
        hitDiagnostics.insert(QStringLiteral("hitTestError"), static_cast<int>(hitError));
        if (hitError == kAXErrorAPIDisabled) {
            result.status = LocateStatus::PermissionDenied;
            result.detail = QStringLiteral("the accessibility API is disabled for this process");
            return result;
        }
        if (hitError != kAXErrorSuccess || !current) {
            result.status = LocateStatus::NoScrollArea;
            result.detail = QStringLiteral("accessibility hit test failed (AXError %1)").arg(static_cast<int>(hitError));
            return result;
        }

        // Walk from the hit element up to its window, collecting every
        // scroll area (innermost first).
        std::vector<AXUIElementRef> candidates;
        ScopedCF<AXUIElementRef> textAnchor;
        QJsonArray rolePath;
        for (int depth = 0; depth < kMaxAncestorWalk && current; ++depth) {
            AXUIElementSetMessagingTimeout(current.get(), kAXMessagingTimeoutSeconds);
            const QString role = getAXElementRole(current.get());
            if (depth == 0 && role == QStringLiteral("AXStaticText")) {
                CFRetain(current.get());
                textAnchor.reset(current.get());
            }
            rolePath.append(role);
            if (kWalkStopRoles.contains(role)) {
                break;
            }
            const auto hit = scrollAreaHit(current.get(), role, globalPos, options.retainDocument);
            if (hit == AreaHit::Inside) {
                CFRetain(current.get());
                candidates.push_back(current.get());
            } else if (options.retainDocument && candidates.empty() && hit == AreaHit::Outside) {
                // A stale inner frame must not promote the outer document.
                result.status = LocateStatus::Unsupported;
                result.detail = QStringLiteral("inner AX scroll area does not cover the hit");
                return result;
            }
            current.reset(copyAXElementAttribute(current.get(), kAXParentAttribute));
        }
        hitDiagnostics.insert(QStringLiteral("rolePath"), rolePath);

        const int available = static_cast<int>(candidates.size());
        AXUIElementRef chosen = nullptr;
        for (int index = 0; index < available; ++index) {
            if (index == level) {
                chosen = candidates[static_cast<size_t>(index)];
            } else {
                CFRelease(candidates[static_cast<size_t>(index)]);
            }
        }
        if (!chosen) {
            result.status = LocateStatus::NoScrollArea;
            result.detail = available == 0
                ? QStringLiteral("no scroll area with readable bounds containing the hit point")
                : QStringLiteral("only %1 nested scroll area(s) under the point").arg(available);
            return result;
        }

        QString appName = window->ownerName;
        QString appVersion;
        readApplicationInfo(window->processId, &appName, &appVersion, hitDiagnostics);
        const auto bundle = hitDiagnostics.value("bundleIdentifier").toString();
        if (bundle != QStringLiteral("com.google.Chrome") && bundle != QStringLiteral("com.microsoft.VSCode"))
            textAnchor.reset();
        result.status = LocateStatus::Found;
        result.area = std::make_unique<MacScrollArea>(
            chosen, window->processId, level, available, appName, appVersion, hitDiagnostics, options, std::move(textAnchor));
        if (bundle == QStringLiteral("com.apple.finder")
            && !macScrollAreaContainsPoint(result.area->snapshot().bounds, globalPos)) {
            result.area.reset();
            result.status = LocateStatus::NoScrollArea;
            result.detail = QStringLiteral("hit outside verified Finder content");
        }
        return result;
    }
};

class MacScrollInjector final : public ScrollInjector
{
public:
    QList<ScrollMethod> supportedMethods() const override
    {
        return {ScrollMethod::WheelPixels, ScrollMethod::WheelPixelsContinuous};
    }

    InjectResult scroll(const ScrollArea& area, const ScrollRequest& request) override
    {
        if (!supportedMethods().contains(request.method)) {
            return InjectResult::failed(QStringLiteral("%1 is not available on macOS").arg(QLatin1String(scrollMethodName(request.method))));
        }
        if (!CGPreflightPostEventAccess()) {
            return InjectResult::failed(QStringLiteral("posting events requires Accessibility permission"));
        }

        const auto* macArea = dynamic_cast<const MacScrollArea*>(&area);
        if (!macArea) {
            return InjectResult::failed(QStringLiteral("not a macOS scroll area"));
        }
        const ScrollAreaSnapshot snapshot = area.snapshot();
        if (macArea->hasWebAnchors() && !snapshot.position.relativeOffset)
            return InjectResult::failed(QStringLiteral("retained web anchors changed before dispatch"));
        if (snapshot.diagnostics.contains("anchorKind") && !snapshot.diagnostics.contains("anchorFrames"))
            return InjectResult::failed(QStringLiteral("structural anchors changed before dispatch"));
        if (snapshot.diagnostics.contains("webDocumentVerified")
            && !snapshot.diagnostics.value("webDocumentVerified").toBool()) {
            return InjectResult::failed(QStringLiteral("web document or foreground target changed"));
        }
        if (snapshot.bounds.isEmpty()) {
            return InjectResult::failed(QStringLiteral("scroll area bounds are not readable"));
        }
        // Wheel input goes to the innermost scroll view under the point, so
        // use a point where that is the selected area itself.
        std::optional<QPoint> chosen;
        if (snapshot.diagnostics.value("documentChanged").toBool())
            return InjectResult::failed(QStringLiteral("document changed"));
        const auto points = request.targetPoint ? QList<QPoint>{*request.targetPoint}
                                                : scrollTargetPoints(snapshot.bounds);
        for (const QPoint& point : points) {
            if (!snapshot.bounds.contains(point)) continue;
            const std::optional<WindowHit> window = windowUnderPoint(point);
            if (!window || window->processId != macArea->processId()) {
                continue;
            }
            ScopedCF<AXUIElementRef> innermost(copyInnermostScrollAreaAt(macArea->processId(), point, request.targetPoint.has_value()));
            if (innermost && CFEqual(innermost.get(), macArea->element())) {
                chosen = point;
                break;
            }
        }
        if (!chosen) {
            return InjectResult::failed(QStringLiteral("no point inside the selected scroll area reaches it: "
                                                       "nested scroll areas or other windows cover every probe point"));
        }
        const QPoint centre = *chosen;
        const CGPoint target = CGPointMake(centre.x(), centre.y());

        // Positive wheel deltas scroll toward the top, so negate.
        const int32_t delta = static_cast<int32_t>(std::clamp<qint64>(
            -static_cast<qint64>(request.amount),
            std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max()));
        ScopedCF<CGEventRef> event(CGEventCreateScrollWheelEvent2(nullptr, kCGScrollEventUnitPixel, 1, delta, 0, 0));
        if (!event) {
            return InjectResult::failed(QStringLiteral("CGEventCreateScrollWheelEvent2 failed"));
        }
        CGEventSetLocation(event.get(), target);
        // Shift selects upward travel in the picker. It must not turn
        // the injected vertical wheel into horizontal scrolling.
        if (request.targetPoint) CGEventSetFlags(event.get(), 0);
        if (request.method == ScrollMethod::WheelPixelsContinuous) {
            CGEventSetIntegerValueField(event.get(), kCGScrollWheelEventIsContinuous, 1);
        }

        if (request.postToProcess) {
            const auto dispatchedAt = std::chrono::steady_clock::now();
            CGEventPostToPid(static_cast<pid_t>(snapshot.processId), event.get());
            return {true, QStringLiteral("posted to pid %1").arg(snapshot.processId), dispatchedAt};
        }
        if (!request.targetPoint) {
            CGWarpMouseCursorPosition(target);
            CGAssociateMouseAndMouseCursorPosition(true);
        }
        const auto dispatchedAt = std::chrono::steady_clock::now();
        CGEventPost(kCGHIDEventTap, event.get());
        return {true, QStringLiteral("posted at (%1, %2)").arg(centre.x()).arg(centre.y()), dispatchedAt};
    }
};

} // namespace

bool macAreaStillAt(const ScrollArea& area, const QPoint& point)
{
    const auto* mac = dynamic_cast<const MacScrollArea*>(&area);
    if (!mac) return false;
    ScopedCF<AXUIElementRef> hit(copyInnermostScrollAreaAt(mac->processId(), point, true));
    return hit && CFEqual(hit.get(), mac->element());
}

bool bindMacWebAnchors(ScrollArea& area, const QRect& viewport, double origin)
{
    auto* mac = dynamic_cast<MacScrollArea*>(&area);
    return mac && mac->bindAnchors(viewport, origin);
}

void releaseMacWebAnchors(ScrollArea& area)
{
    if (auto* mac = dynamic_cast<MacScrollArea*>(&area)) mac->releaseAnchors();
}

std::unique_ptr<ScrollAreaLocator> ScrollAreaLocator::create()
{
    return std::make_unique<MacScrollAreaLocator>();
}

std::unique_ptr<ScrollInjector> ScrollInjector::create()
{
    return std::make_unique<MacScrollInjector>();
}

} // namespace snaptray::scrollcapture
