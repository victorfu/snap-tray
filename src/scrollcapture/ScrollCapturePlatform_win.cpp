// Scroll area detection and scroll injection for Windows, through UI
// Automation (ScrollPattern) and SendInput.
#include "scrollcapture/ScrollAreaLocator.h"
#include "scrollcapture/ScrollInjector.h"
#include "scrollcapture/ScrollTargetPoints.h"
#include "scrollcapture/WinScrollGeometry.h"
#include "scrollcapture/WinScrollTarget.h"

#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QScreen>
#include <QThread>

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <uiautomation.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace snaptray::scrollcapture {

namespace {

constexpr int kMaxAncestorWalk = 64;
constexpr DWORD kUiaTimeoutMs = 200;
constexpr DWORD kPaneTraversalTimeoutMs = 650;
constexpr double kEdgePercentEpsilon = 0.01;
constexpr double kPercentScale = 100.0;
constexpr int kVersionStringLength = 64;

#ifndef SPI_GETMOUSEWHEELROUTING
#define SPI_GETMOUSEWHEELROUTING 0x201C
#endif
#ifndef MOUSEWHEEL_ROUTING_FOCUS
#define MOUSEWHEEL_ROUTING_FOCUS 0
#define MOUSEWHEEL_ROUTING_HYBRID 1
#define MOUSEWHEEL_ROUTING_MOUSE_POS 2
#endif

// SPI_GETMOUSEWHEELROUTING: whether wheel input goes to the window under the
// cursor or to the focused application ("Scroll inactive windows when I hover
// over them"). Unknown on systems without the setting, which route by cursor.
std::optional<DWORD> mouseWheelRouting()
{
    DWORD routing = 0;
    if (!SystemParametersInfoW(SPI_GETMOUSEWHEELROUTING, 0, &routing, 0)) {
        return std::nullopt;
    }
    return routing;
}

struct ControlTypeName {
    CONTROLTYPEID id;
    const char* name;
};

constexpr ControlTypeName kControlTypeNames[] = {
    {UIA_PaneControlTypeId, "Pane"},
    {UIA_DocumentControlTypeId, "Document"},
    {UIA_ListControlTypeId, "List"},
    {UIA_TreeControlTypeId, "Tree"},
    {UIA_DataGridControlTypeId, "DataGrid"},
    {UIA_TableControlTypeId, "Table"},
    {UIA_EditControlTypeId, "Edit"},
    {UIA_GroupControlTypeId, "Group"},
    {UIA_CustomControlTypeId, "Custom"},
    {UIA_WindowControlTypeId, "Window"},
    {UIA_TextControlTypeId, "Text"},
    {UIA_TabControlTypeId, "Tab"},
    {UIA_ComboBoxControlTypeId, "ComboBox"},
    {UIA_MenuControlTypeId, "Menu"},
    {UIA_ScrollBarControlTypeId, "ScrollBar"},
    {UIA_ListItemControlTypeId, "ListItem"},
    {UIA_TreeItemControlTypeId, "TreeItem"},
    {UIA_DataItemControlTypeId, "DataItem"},
    {UIA_HyperlinkControlTypeId, "Hyperlink"},
    {UIA_ImageControlTypeId, "Image"},
    {UIA_ButtonControlTypeId, "Button"},
    {UIA_ToolTipControlTypeId, "ToolTip"},
};

QString controlTypeName(CONTROLTYPEID id)
{
    for (const auto& entry : kControlTypeNames) {
        if (entry.id == id) {
            return QLatin1String(entry.name);
        }
    }
    return QStringLiteral("ControlType%1").arg(id);
}

bool containsPhysicalPoint(const RECT& bounds, const POINT& point)
{
    return point.x >= bounds.left && point.x < bounds.right
        && point.y >= bounds.top && point.y < bounds.bottom;
}

QString takeBstr(BSTR value)
{
    QString text = value ? QString::fromWCharArray(value, static_cast<int>(SysStringLen(value))) : QString();
    SysFreeString(value);
    return text;
}

// Chromium exposes Monaco's composite split view as a scrollable Group
// even when neither its editor nor its file tree exposes its own pattern.
// The split view's offset describes the layout, not either child pane.
bool isScrollTarget(IUIAutomationElement* element, const POINT& point)
{
    RECT bounds{};
    if (FAILED(element->get_CurrentBoundingRectangle(&bounds))
        || !containsPhysicalPoint(bounds, point)) {
        return false;
    }
    BSTR className = nullptr;
    if (FAILED(element->get_CurrentClassName(&className))) {
        return true;
    }
    return !takeBstr(className).split(QLatin1Char(' ')).contains(QLatin1String("split-view-container"));
}

QString hresultText(HRESULT hr)
{
    return QStringLiteral("0x%1").arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'));
}

// Qt keeps each screen's top-left corner in native pixels and scales from
// there, so logical and physical points map through the screen they are on.
QScreen* screenForLogicalPoint(const QPoint& point)
{
    QScreen* screen = QGuiApplication::screenAt(point);
    return screen ? screen : QGuiApplication::primaryScreen();
}

QPoint logicalToPhysical(const QPoint& point)
{
    const QScreen* screen = screenForLogicalPoint(point);
    if (!screen) {
        return point;
    }
    const QPoint origin = screen->geometry().topLeft();
    return origin + (point - origin) * screen->devicePixelRatio();
}

QJsonObject rectToJson(const RECT& rect)
{
    return QJsonObject{
        {QStringLiteral("left"), static_cast<int>(rect.left)},
        {QStringLiteral("top"), static_cast<int>(rect.top)},
        {QStringLiteral("right"), static_cast<int>(rect.right)},
        {QStringLiteral("bottom"), static_cast<int>(rect.bottom)},
    };
}

// Mandatory integrity level (SECURITY_MANDATORY_*_RID) of a process.
std::optional<DWORD> processIntegrityLevel(DWORD processId)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!process) {
        return std::nullopt;
    }
    std::optional<DWORD> level;
    HANDLE token = nullptr;
    if (OpenProcessToken(process, TOKEN_QUERY, &token)) {
        DWORD size = 0;
        GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &size);
        std::vector<BYTE> buffer(size);
        if (size > 0 && GetTokenInformation(token, TokenIntegrityLevel, buffer.data(), size, &size)) {
            const auto* label = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(buffer.data());
            const UCHAR count = *GetSidSubAuthorityCount(label->Label.Sid);
            if (count > 0) {
                level = *GetSidSubAuthority(label->Label.Sid, count - 1);
            }
        }
        CloseHandle(token);
    }
    CloseHandle(process);
    return level;
}

struct ProcessInfo {
    QString name;
    QString version;
    std::optional<DWORD> integrity;
};

QString fileVersion(const std::wstring& path)
{
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
    if (size == 0) {
        return {};
    }
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data())) {
        return {};
    }
    VS_FIXEDFILEINFO* info = nullptr;
    UINT length = 0;
    if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) || !info) {
        return {};
    }
    return QStringLiteral("%1.%2.%3.%4")
        .arg(HIWORD(info->dwProductVersionMS))
        .arg(LOWORD(info->dwProductVersionMS))
        .arg(HIWORD(info->dwProductVersionLS))
        .arg(LOWORD(info->dwProductVersionLS));
}

ProcessInfo readProcessInfo(DWORD processId)
{
    ProcessInfo info;
    info.integrity = processIntegrityLevel(processId);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!process) {
        return info;
    }
    std::wstring path(MAX_PATH, L'\0');
    DWORD length = static_cast<DWORD>(path.size());
    if (QueryFullProcessImageNameW(process, 0, path.data(), &length)) {
        path.resize(length);
        info.name = QFileInfo(QString::fromStdWString(path)).completeBaseName();
        info.version = fileVersion(path);
    }
    CloseHandle(process);
    return info;
}

// Chromium overflow containers can be raw-view Groups with
// IsControlElement=false. A control-view hit can skip the scroller entirely.
ComPtr<IUIAutomationCacheRequest> rawViewRequest(IUIAutomation* automation)
{
    ComPtr<IUIAutomationCacheRequest> request;
    ComPtr<IUIAutomationCondition> raw;
    if (FAILED(automation->CreateCacheRequest(&request))
        || FAILED(automation->get_RawViewCondition(&raw))
        || FAILED(request->put_TreeFilter(raw.Get()))) return {};
    return request;
}

HRESULT rawHit(IUIAutomation* automation, POINT point, IUIAutomationElement** element)
{
    auto request = rawViewRequest(automation);
    return request ? automation->ElementFromPointBuildCache(point, request.Get(), element) : E_FAIL;
}

class WinScrollArea final : public ScrollArea
{
public:
    WinScrollArea(ComPtr<IUIAutomation> automation, ComPtr<IUIAutomationTreeWalker> walker,
                  ComPtr<IUIAutomationElement> element, ComPtr<IUIAutomationScrollPattern> pattern,
                  HWND rootWindow, DWORD processId, int level, int availableLevels, ProcessInfo process,
                  const QPoint& logicalHitPoint, QJsonObject hitDiagnostics)
        : m_automation(std::move(automation))
        , m_walker(std::move(walker))
        , m_element(std::move(element))
        , m_pattern(std::move(pattern))
        , m_rootWindow(rootWindow)
        , m_processId(processId)
        , m_level(level)
        , m_availableLevels(availableLevels)
        , m_process(std::move(process))
        , m_logicalHitPoint(logicalHitPoint)
        , m_hitDiagnostics(std::move(hitDiagnostics))
    {
    }

    IUIAutomationScrollPattern* pattern() const { return m_pattern.Get(); }
    HWND rootWindow() const { return m_rootWindow; }
    QPoint hitPoint() const { return m_logicalHitPoint; }
    int level() const { return m_level; }

    QRect enclosingDocument() const
    {
        auto current = m_element;
        for (int depth = 0; depth < kMaxAncestorWalk; ++depth) {
            ComPtr<IUIAutomationElement> parent;
            CONTROLTYPEID role = 0;
            if (FAILED(m_walker->GetParentElement(current.Get(), &parent)) || !parent
                || FAILED(parent->get_CurrentControlType(&role)) || role == UIA_WindowControlTypeId) break;
            if (role == UIA_DocumentControlTypeId) return elementBounds(parent.Get());
            current = parent;
        }
        return {};
    }

    struct Column {
        ComPtr<IUIAutomationElement> main, left, right;
        ComPtr<IUIAutomationElement> sibling, header, enclosingMain;
        ComPtr<IUIAutomationElement> banner, rail;
        QRect bannerBounds, railBounds;
        QRect splitViewport;
        QRect relativeToc;
        QRect pixels;
        bool reading = false;
        bool article = false;
    };

    static QRect elementBounds(IUIAutomationElement* element)
    {
        RECT r{};
        if (!element || FAILED(element->get_CurrentBoundingRectangle(&r))) return {};
        return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
    }

    // A filter in a separate header above a navigation list may cast a
    // translucent shadow. Only the accessible header's own bounds can be
    // reserved. Never infer an exclusion from differences between frames.
    QRect bindFilter()
    {
        BSTR role = nullptr;
        if (FAILED(m_element->get_CurrentAriaRole(&role))) return {};
        const QString aria = takeBstr(role);
        if (aria != "complementary" && aria != "navigation") return {};
        VARIANT type{};
        type.vt = VT_I4;
        type.lVal = UIA_EditControlTypeId;
        ComPtr<IUIAutomationCondition> condition;
        ComPtr<IUIAutomationElement> edit, header, list;
        auto request = rawViewRequest(m_automation.Get());
        if (!request || FAILED(m_automation->CreatePropertyCondition(UIA_ControlTypePropertyId,
                                                                    type, &condition))
            || FAILED(m_element->FindFirstBuildCache(TreeScope_Descendants, condition.Get(),
                                                     request.Get(), &edit)) || !edit
            || FAILED(m_walker->GetParentElement(edit.Get(), &header)) || !header
            || FAILED(m_walker->GetParentElement(header.Get(), &list)) || !list) return {};
        const QRect pane = elementBounds(m_element.Get());
        const QRect band = elementBounds(header.Get());
        const QRect field = elementBounds(edit.Get());
        const QRect content = elementBounds(list.Get());
        if (band.isEmpty() || field.isEmpty() || !pane.contains(band) || !band.contains(field)
            || band.top() != pane.top() || band.height() > pane.height() / 4
            || field.width() < pane.width() / 2 || !content.contains(band)
            || content.left() < pane.left() || content.right() > pane.right()
            || content.height() <= pane.height() || content.bottom() < pane.bottom()) return {};
        m_filter = header;
        m_filterBounds = band;
        m_list = list;
        m_listBounds = content;
        return QRect(content.left(), band.bottom() + 1, content.width(), pane.bottom() - band.bottom());
    }

    QRect measureColumn(const Column& column) const
    {
        return articleColumn(elementBounds(m_element.Get()), elementBounds(column.main.Get()),
                             elementBounds(column.left.Get()), elementBounds(column.right.Get()),
                             logicalToPhysical(m_logicalHitPoint));
    }

    QRect bindDocument(double total, qreal scale)
    {
        // The viewer can expose a scrollbar alongside its page container.
        // Stop at the first nested document, before walking its page tree.
        VARIANT type{};
        type.vt = VT_I4;
        type.lVal = UIA_DocumentControlTypeId;
        ComPtr<IUIAutomationCondition> condition;
        ComPtr<IUIAutomationElement> paper;
        auto request = rawViewRequest(m_automation.Get());
        if (!request || FAILED(m_automation->CreatePropertyCondition(UIA_ControlTypePropertyId,
                                                                     type, &condition))
            || FAILED(m_element->FindFirstBuildCache(TreeScope_Descendants, condition.Get(),
                                                     request.Get(), &paper)) || !paper) return {};
        const QRect bounds = elementBounds(paper.Get());
        const QRect column = documentColumn(elementBounds(m_element.Get()), bounds,
                                            logicalToPhysical(m_logicalHitPoint), total, scale);
        if (column.isEmpty()) return {};
        m_paper = std::move(paper);
        m_paperBounds = bounds;
        return column;
    }

    bool columnStillVisible() const
    {
        if (m_paper) {
            const QRect paper = elementBounds(m_paper.Get());
            if (paper.left() != m_paperBounds.left() || paper.size() != m_paperBounds.size()
                || !paper.intersects(elementBounds(m_element.Get()))) return false;
        }
        if (m_filter) {
            const QRect list = elementBounds(m_list.Get());
            if (elementBounds(m_filter.Get()) != m_filterBounds || list.left() != m_listBounds.left()
                || list.size() != m_listBounds.size()) return false;
        }
        if (!m_column) return true;
        if (m_column->reading) {
            const QRect pixels = m_column->pixels;
            if (m_column->rail && (elementBounds(m_column->rail.Get()) != m_column->railBounds
                || elementBounds(m_column->banner.Get()) != m_column->bannerBounds)) return false;
            if (m_column->sibling) {
                return splitGroupColumn(m_column->splitViewport, logicalToPhysical(m_logicalHitPoint),
                                        elementBounds(m_column->main.Get()),
                                        elementBounds(m_column->left.Get()),
                                        elementBounds(m_column->sibling.Get())) == pixels;
            }
            if (m_column->left) {
                const QRect left = elementBounds(m_column->left.Get());
                if (left.isEmpty() || left.right() != pixels.left()) return false;
            }
            if (m_column->header) {
                const QRect header = elementBounds(m_column->header.Get());
                if (header.isEmpty() || header.bottom() >= pixels.top()
                    || header.left() != pixels.left() || header.right() != pixels.right()) return false;
            }
            std::optional<QRect> toc;
            if (m_column->right) toc = elementBounds(m_column->right.Get());
            return coversReadingColumn(pixels, elementBounds(m_column->main.Get()), toc,
                                       m_column->relativeToc);
        }
        const QRect current = measureColumn(*m_column);
        // A sticky header can move up. Never grow or move the original crop.
        return current.contains(m_column->pixels) && current.width() == m_column->pixels.width();
    }

    QRect bindColumn()
    {
        // Inspect only the document and main landmark's immediate children.
        // No page text, CSS selectors or site-specific dimensions.
        Column column;
        const QPoint hit = logicalToPhysical(m_logicalHitPoint);
        const auto inspect = [&](IUIAutomationElement* parent, bool document) {
            constexpr int kMaxChildren = 64;
            ComPtr<IUIAutomationElement> node;
            if (FAILED(m_walker->GetFirstChildElement(parent, &node))) return false;
            for (int i = 0; node && i < kMaxChildren; ++i) {
                RECT r{};
                BSTR value = nullptr;
                if (FAILED(node->get_CurrentBoundingRectangle(&r))) return false;
                if (r.top <= hit.y() && r.bottom > hit.y() && r.right > r.left) {
                    if (FAILED(node->get_CurrentAriaRole(&value))) return false;
                    const QString role = takeBstr(value);
                    if (document && role == "main") {
                        if (column.main) return false;
                        column.main = node;
                    } else if (role == "complementary" || role == "navigation") {
                        auto& side = r.right <= hit.x() ? column.left : column.right;
                        if (side || (r.left <= hit.x() && r.right > hit.x())) return false;
                        side = node;
                    }
                }
                ComPtr<IUIAutomationElement> next;
                if (FAILED(m_walker->GetNextSiblingElement(node.Get(), &next))) return false;
                node = next;
            }
            return !node;
        };
        if (!inspect(m_element.Get(), true) || !column.main
            || !inspect(column.main.Get(), false)) return {};
        column.pixels = measureColumn(column);
        if (!column.pixels.isEmpty()) m_column = column;
        return column.pixels;
    }

    std::optional<QRect> headedBodyBounds() const
    {
        if (!m_column || !m_column->header) return std::nullopt;
        return elementBounds(m_column->main.Get());
    }

    std::optional<ArticleBounds> readingArticleBounds() const
    {
        if (!m_column || !m_column->article) return std::nullopt;
        return ArticleBounds{elementBounds(m_column->main.Get()),
                             m_column->enclosingMain ? elementBounds(m_column->enclosingMain.Get()) : QRect{}};
    }

    std::optional<int> readingRoom(bool upward) const
    {
        // Both a reading column and a main between two full-height rails
        // can end before the bottom of the document. The latter still
        // needs the entire UIA viewport for its retained rail checks.
        if (!m_column) return std::nullopt;
        const auto body = elementBounds(m_column->main.Get());
        if (body.isEmpty()) return -1;
        return upward ? m_column->pixels.top() - body.top() : body.bottom() - m_column->pixels.bottom();
    }

    QRect alignArticle125(QRect pixels, double travel)
    {
        if (!m_column || !m_column->article || !m_column->pixels.contains(pixels)) return pixels;
        const auto aligned = alignedArticlePixels125(pixels, elementBounds(m_column->main.Get()),
                                                      logicalToPhysical(m_logicalHitPoint), travel);
        if (!aligned) return pixels;
        // The retained geometry and input limit must agree with the
        // actual capture bottom, including the excluded Edge border.
        m_column->pixels.setBottom(aligned->bottom());
        return *aligned;
    }

    static QString roleOf(IUIAutomationElement* node)
    {
        BSTR role = nullptr;
        if (!node || FAILED(node->get_CurrentAriaRole(&role))) return {};
        return takeBstr(role);
    }

    // No main/article landmark. Require a complementary pane and exactly
    // one adjacent group under their shared parent.
    QRect bindSplitGroup(QRect viewport, QPoint hit, const ComPtr<IUIAutomationElement>& rail)
    {
        Column column;
        ComPtr<IUIAutomationElement> extra;
        if (roleOf(rail.Get()) != "complementary"
            || FAILED(m_walker->GetParentElement(rail.Get(), &column.main))
            || roleOf(column.main.Get()) != "group"
            || FAILED(m_walker->GetPreviousSiblingElement(rail.Get(), &extra)) || extra
            || FAILED(m_walker->GetNextSiblingElement(rail.Get(), &column.sibling))
            || roleOf(column.sibling.Get()) != "group"
            || FAILED(m_walker->GetNextSiblingElement(column.sibling.Get(), &extra)) || extra)
            return {};
        const QRect group = elementBounds(column.main.Get());
        const QRect side = elementBounds(rail.Get());
        if (side.top() != group.top()) return {};
        column.splitViewport = group.intersected(viewport);
        column.pixels = splitGroupColumn(column.splitViewport, hit, group, side, elementBounds(column.sibling.Get()));
        if (column.pixels.isEmpty() || column.pixels.bottom() != viewport.bottom()
            || column.pixels.height() * 2 < viewport.height())
            return {};
        column.left = rail;
        column.reading = true;
        m_column = column;
        return column.pixels;
    }

    QRect bindHeading(QRect viewport, QPoint hit, Column column)
    {
        ComPtr<IUIAutomationElement> section, heading, text;
        CONTROLTYPEID type = 0;
        if (roleOf(column.header.Get()) != "navigation"
            || FAILED(m_walker->GetFirstChildElement(column.main.Get(), &section))
            || roleOf(section.Get()) != "group"
            || FAILED(m_walker->GetFirstChildElement(section.Get(), &heading))
            || roleOf(heading.Get()) != "heading"
            || FAILED(m_walker->GetFirstChildElement(heading.Get(), &text)) || !text
            || FAILED(text->get_CurrentControlType(&type)) || type != UIA_TextControlTypeId) return {};
        column.pixels = headedColumn(viewport, hit, elementBounds(column.header.Get()),
                                     elementBounds(column.main.Get()), elementBounds(section.Get()),
                                     elementBounds(heading.Get()), elementBounds(text.Get()));
        if (column.pixels.isEmpty() || column.pixels.height() * 2 < viewport.height()) return {};
        column.reading = true;
        m_column = column;
        return column.pixels;
    }

    QRect bindReading(QRect viewport)
    {
        // One filtered traversal on attachment. Retain the actual UIA
        // elements, never search for a replacement after the page moves.
        auto request = rawViewRequest(m_automation.Get());
        if (!request || FAILED(request->AddProperty(UIA_AriaRolePropertyId))
            || FAILED(request->AddProperty(UIA_BoundingRectanglePropertyId))) return {};
        ComPtr<IUIAutomationCondition> filter;
        for (const auto* role : {L"main", L"article", L"navigation", L"complementary", L"banner"}) {
            VARIANT value{};
            value.vt = VT_BSTR;
            value.bstrVal = SysAllocString(role);
            if (!value.bstrVal) return {};
            ComPtr<IUIAutomationCondition> match;
            const HRESULT hr = m_automation->CreatePropertyCondition(UIA_AriaRolePropertyId, value, &match);
            VariantClear(&value);
            if (FAILED(hr)) return {};
            if (filter) {
                ComPtr<IUIAutomationCondition> combined;
                if (FAILED(m_automation->CreateOrCondition(filter.Get(), match.Get(), &combined))) return {};
                filter = std::move(combined);
            } else {
                filter = std::move(match);
            }
        }
        constexpr int kMaxLandmarks = 128;
        ComPtr<IUIAutomationElementArray> elements;
        int count = 0;
        if (FAILED(m_element->FindAllBuildCache(TreeScope_Descendants, filter.Get(), request.Get(), &elements))
            || !elements || FAILED(elements->get_Length(&count)) || count <= 0 || count > kMaxLandmarks)
            return {};
        std::vector<Landmark> nodes;
        nodes.reserve(count);
        ComPtr<IUIAutomationElement> rail;
        Column headed;
        int mains = 0, articles = 0, headers = 0, rails = 0;
        bool sideAtHit = false;
        const auto hit = logicalToPhysical(m_logicalHitPoint);
        for (int i = 0; i < count; ++i) {
            ComPtr<IUIAutomationElement> node;
            RECT r{};
            BSTR value = nullptr;
            if (FAILED(elements->GetElement(i, &node)) || !node
                || FAILED(node->get_CachedBoundingRectangle(&r))
                || FAILED(node->get_CachedAriaRole(&value))) return {};
            const auto role = takeBstr(value);
            const auto kind = role == "main" ? LandmarkRole::Main
                : role == "article" ? LandmarkRole::Article
                : role == "banner" ? LandmarkRole::Banner : LandmarkRole::Sidebar;
            nodes.push_back({kind, QRect(r.left, r.top, r.right - r.left, r.bottom - r.top)});
            if (kind == LandmarkRole::Banner) continue;
            if (kind == LandmarkRole::Main) {
                headed.main = node;
                ++mains;
            } else if (kind == LandmarkRole::Article) {
                ++articles;
            } else if (r.top <= hit.y() && hit.y() < r.bottom) {
                sideAtHit = true;
                if (role == "complementary" && r.right <= hit.x()) {
                    rail = node;
                    ++rails;
                }
            } else if (role == "navigation" && r.top == viewport.top() && r.bottom <= hit.y()) {
                headed.header = node;
                ++headers;
            }
        }
        const auto selected = readingColumn(viewport, hit, nodes);
        if (selected.pixels.isEmpty()) {
            if (!articles && !mains && rails == 1) return bindSplitGroup(viewport, hit, rail);
            if (!articles && mains == 1 && headers == 1 && !sideAtHit)
                return bindHeading(viewport, hit, headed);
            return {};
        }
        Column column;
        if (FAILED(elements->GetElement(selected.body, &column.main))
            || !column.main) return {};
        if (selected.right >= 0
            && (FAILED(elements->GetElement(selected.right, &column.right)) || !column.right)) return {};
        if (selected.sharedLeft >= 0
            && (FAILED(elements->GetElement(selected.sharedLeft, &column.left)) || !column.left)) return {};
        if (column.right) {
            const QRect body = nodes[selected.body].bounds;
            const QRect toc = nodes[selected.right].bounds;
            if (body.contains(toc)) column.relativeToc = toc.translated(-body.topLeft());
        }
        if (selected.rail >= 0) {
            if (FAILED(elements->GetElement(selected.rail, &column.rail)) || !column.rail
                || FAILED(elements->GetElement(selected.banner, &column.banner)) || !column.banner) return {};
            column.railBounds = nodes[selected.rail].bounds;
            column.bannerBounds = nodes[selected.banner].bounds;
        }
        column.reading = true;
        column.pixels = selected.pixels;
        column.article = nodes[selected.body].role == LandmarkRole::Article;
        if (column.article && mains == 1) column.enclosingMain = headed.main;
        m_column = std::move(column);
        return selected.capturePixels();
    }

    // Chromium can return the document itself from ElementFromPoint over a
    // scrollable child. Veto that hit independently, never retarget input.
    bool clearOfNestedPanes(const POINT& point) const
    {
        VARIANT available{};
        available.vt = VT_BOOL;
        available.boolVal = VARIANT_TRUE;
        ComPtr<IUIAutomationCondition> condition;
        ComPtr<IUIAutomationElementArray> panes;
        int count = 0;
        auto request = rawViewRequest(m_automation.Get());
        // Fetch bounds in the same traversal. Many off-point scrollers (for
        // example code samples) must not veto the hit or cost a round trip each.
        if (!request || FAILED(request->AddProperty(UIA_BoundingRectanglePropertyId))
            || FAILED(m_automation->CreatePropertyCondition(UIA_IsScrollPatternAvailablePropertyId,
                                                        available, &condition))) return false;
        const auto scan = [&] {
            return m_element->FindAllBuildCache(TreeScope_Descendants, condition.Get(),
                                                request.Get(), panes.ReleaseAndGetAddressOf());
        };
        // Edge can exceed the ordinary per-call timeout on long articles.
        // Retry the same complete search. Keep the longer budget local to
        // this query, including later samples of the same retained area.
        if (!m_slowTraversal) {
            const HRESULT hr = scan();
            if (FAILED(hr) && hr != UIA_E_TIMEOUT) return false;
            m_slowTraversal = hr == UIA_E_TIMEOUT;
        }
        if (m_slowTraversal) {
            ComPtr<IUIAutomation2> client;
            DWORD previous = 0;
            if (FAILED(m_automation.As(&client)) || FAILED(client->get_TransactionTimeout(&previous))
                || FAILED(client->put_TransactionTimeout(kPaneTraversalTimeoutMs))) return false;
            const HRESULT hr = scan();
            if (FAILED(client->put_TransactionTimeout(previous)) || FAILED(hr)) return false;
        }
        if (!panes || FAILED(panes->get_Length(&count))) return false;
        for (int i = 0; i < count; ++i) {
            ComPtr<IUIAutomationElement> pane;
            RECT bounds{};
            if (FAILED(panes->GetElement(i, &pane)) || !pane
                || FAILED(pane->get_CachedBoundingRectangle(&bounds))) return false;
            if (!containsPhysicalPoint(bounds, point)) continue;
            ComPtr<IUIAutomationScrollPattern> pattern;
            BOOL vertical = FALSE;
            if (FAILED(pane->GetCurrentPatternAs(UIA_ScrollPatternId, IID_PPV_ARGS(&pattern)))
                || !pattern || FAILED(pattern->get_CurrentVerticallyScrollable(&vertical))
                || vertical) {
                qDebug() << "Scroll capture conflicting nested pane" << rectToJson(bounds);
                return false;
            }
        }
        return true;
    }

    // Whether this area is the innermost vertically scrollable element at a
    // physical point, i.e. the one wheel input there would scroll.
    bool isInnermostScrollAreaAt(const POINT& point) const
    {
        ComPtr<IUIAutomationElement> current;
        const HWND hitWindow = WindowFromPoint(point);
        if (!hitWindow || GetAncestor(hitWindow, GA_ROOT) != m_rootWindow
            || FAILED(rawHit(m_automation.Get(), point, &current))) {
            return false;
        }
        for (int depth = 0; depth < kMaxAncestorWalk && current; ++depth) {
            ComPtr<IUIAutomationScrollPattern> pattern;
            BOOL vertical = FALSE;
            if (SUCCEEDED(current->GetCurrentPatternAs(UIA_ScrollPatternId, IID_PPV_ARGS(&pattern))) && pattern &&
                SUCCEEDED(pattern->get_CurrentVerticallyScrollable(&vertical)) && vertical
                && isScrollTarget(current.Get(), point)) {
                BOOL same = FALSE;
                return SUCCEEDED(m_automation->CompareElements(current.Get(), m_element.Get(), &same)) && same;
            }
            ComPtr<IUIAutomationElement> parent;
            if (FAILED(m_walker->GetParentElement(current.Get(), &parent))) {
                return false;
            }
            current = parent;
        }
        return false;
    }

    ScrollAreaSnapshot snapshot() const override
    {
        ScrollAreaSnapshot snapshot;
        snapshot.level = m_level;
        snapshot.availableLevels = m_availableLevels;
        snapshot.processId = m_processId;
        snapshot.appName = m_process.name;
        snapshot.appVersion = m_process.version;
        snapshot.diagnostics = m_hitDiagnostics;

        CONTROLTYPEID controlType = 0;
        if (SUCCEEDED(m_element->get_CurrentControlType(&controlType))) {
            snapshot.role = controlTypeName(controlType);
        }
        BSTR className = nullptr;
        if (SUCCEEDED(m_element->get_CurrentClassName(&className))) {
            snapshot.diagnostics.insert(QStringLiteral("className"), takeBstr(className));
        }
        BSTR frameworkId = nullptr;
        if (SUCCEEDED(m_element->get_CurrentFrameworkId(&frameworkId))) {
            snapshot.diagnostics.insert(QStringLiteral("frameworkId"), takeBstr(frameworkId));
        }

        RECT rect{};
        if (FAILED(m_element->get_CurrentBoundingRectangle(&rect))) {
            snapshot.diagnostics.insert(QStringLiteral("boundsReadable"), false);
            return snapshot;
        }
        const QRectF physicalBounds(QPointF(rect.left, rect.top), QPointF(rect.right, rect.bottom));
        const auto* screen = screenForLogicalPoint(m_logicalHitPoint);
        if (screen) {
            // Keep the full UIA rectangle in the hit screen's coordinate space.
            // A corner can overhang the screen or land on a different-DPI monitor.
            snapshot.bounds = logicalScrollBounds(physicalBounds, screen->geometry().topLeft(),
                                                  screen->devicePixelRatio());
        } else {
            snapshot.bounds = physicalBounds.toAlignedRect();
        }
        snapshot.diagnostics.insert(QStringLiteral("physicalBounds"), rectToJson(rect));
        // The aligned logical rectangle can span extra rows on fractional
        // displays. UIA percentages refer to the original physical viewport.
        readPosition(snapshot, physicalBounds.height() / (screen ? screen->devicePixelRatio() : 1));
        return snapshot;
    }

private:
    void readPosition(ScrollAreaSnapshot& snapshot, double viewport) const
    {
        ScrollPosition& position = snapshot.position;
        double percent = 0.0;
        double viewSize = 0.0;
        BOOL scrollable = FALSE;
        const HRESULT percentResult = m_pattern->get_CurrentVerticalScrollPercent(&percent);
        const HRESULT viewResult = m_pattern->get_CurrentVerticalViewSize(&viewSize);
        m_pattern->get_CurrentVerticallyScrollable(&scrollable);
        snapshot.diagnostics.insert(QStringLiteral("verticallyScrollable"), scrollable != FALSE);
        if (FAILED(percentResult)) {
            snapshot.diagnostics.insert(QStringLiteral("scrollPercentError"), hresultText(percentResult));
            return;
        }
        snapshot.diagnostics.insert(QStringLiteral("verticalScrollPercent"), percent);
        if (SUCCEEDED(viewResult)) {
            snapshot.diagnostics.insert(QStringLiteral("verticalViewSize"), viewSize);
        }

        if (percent == UIA_ScrollPatternNoScroll) {
            snapshot.diagnostics.insert(QStringLiteral("noScroll"), true);
            position.atTop = true;
            position.atBottom = true;
            position.sources << QStringLiteral("ScrollPattern.NoScroll");
            return;
        }

        if (!(percent >= 0 && percent <= kPercentScale)) return;
        position.fraction = percent / kPercentScale;
        position.sources << QStringLiteral("ScrollPattern.VerticalScrollPercent");
        position.atTop = percent <= kEdgePercentEpsilon;
        position.atBottom = percent >= kPercentScale - kEdgePercentEpsilon;
        if (SUCCEEDED(viewResult) && viewSize > 0.0 && viewSize <= kPercentScale) {
            const double ratio = viewSize / kPercentScale;
            position.viewportRatio = ratio;
            position.contentHeight = viewport / ratio;
            position.offset = *position.fraction * (*position.contentHeight - viewport);
            position.sources << QStringLiteral("ScrollPattern.VerticalViewSize");
        }
    }

    ComPtr<IUIAutomation> m_automation;
    ComPtr<IUIAutomationTreeWalker> m_walker;
    ComPtr<IUIAutomationElement> m_element;
    ComPtr<IUIAutomationScrollPattern> m_pattern;
    HWND m_rootWindow = nullptr;
    DWORD m_processId = 0;
    int m_level = 0;
    int m_availableLevels = 0;
    ProcessInfo m_process;
    QPoint m_logicalHitPoint;
    QJsonObject m_hitDiagnostics;
    std::optional<Column> m_column;
    mutable bool m_slowTraversal = false;
    ComPtr<IUIAutomationElement> m_paper;
    QRect m_paperBounds;
    ComPtr<IUIAutomationElement> m_filter;
    QRect m_filterBounds;
    ComPtr<IUIAutomationElement> m_list;
    QRect m_listBounds;
};

class WinScrollAreaLocator final : public ScrollAreaLocator
{
public:
    WinScrollAreaLocator()
    {
        const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        m_comInitialized = SUCCEEDED(init);

        ComPtr<IUIAutomation2> automation2;
        if (SUCCEEDED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&automation2)))) {
            automation2->put_ConnectionTimeout(kUiaTimeoutMs);
            automation2->put_TransactionTimeout(kUiaTimeoutMs);
            m_automation = automation2;
        } else {
            CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_automation));
        }
        if (m_automation) {
            m_automation->get_RawViewWalker(&m_walker);
        }
        m_ownIntegrity = processIntegrityLevel(GetCurrentProcessId());
    }

    ~WinScrollAreaLocator() override
    {
        m_walker.Reset();
        m_automation.Reset();
        if (m_comInitialized) {
            CoUninitialize();
        }
    }

    bool isAvailable() const override { return m_automation && m_walker; }

    LocateResult locateAt(const QPoint& globalPos, const LocateOptions& options) override
    {
        LocateResult result;
        if (!isAvailable()) {
            result.status = LocateStatus::Failed;
            result.detail = QStringLiteral("UI Automation is not available");
            return result;
        }

        const int maxAttempts = std::max(1, options.maxAttempts);
        for (int attempt = 1; attempt <= maxAttempts; ++attempt) {
            result = locateOnce(globalPos, options.level);
            result.attempts = attempt;
            if (result.status != LocateStatus::NoScrollArea || attempt == maxAttempts) {
                break;
            }
            QThread::msleep(static_cast<unsigned long>(std::max(0, options.retryDelayMs)));
        }
        return result;
    }

    QJsonObject environment() const override
    {
        QJsonObject environment;
        UINT wheelLines = 0;
        if (SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &wheelLines, 0)) {
            environment.insert(QStringLiteral("wheelScrollLines"), static_cast<int>(wheelLines));
        }
        BOOL smoothListBoxes = FALSE;
        if (SystemParametersInfoW(SPI_GETLISTBOXSMOOTHSCROLLING, 0, &smoothListBoxes, 0)) {
            environment.insert(QStringLiteral("listBoxSmoothScrolling"), smoothListBoxes != FALSE);
        }
        if (const auto routing = mouseWheelRouting()) {
            environment.insert(QStringLiteral("mouseWheelRouting"), static_cast<int>(*routing));
        }
        if (m_ownIntegrity) {
            environment.insert(QStringLiteral("probeIntegrityLevel"), static_cast<qint64>(*m_ownIntegrity));
        }
        return environment;
    }

private:
    LocateResult locateOnce(const QPoint& globalPos, int level) const
    {
        LocateResult result;
        const QPoint physical = logicalToPhysical(globalPos);
        const POINT point{physical.x(), physical.y()};
        const HWND hit = WindowFromPoint(point);
        const HWND root = hit ? GetAncestor(hit, GA_ROOT) : nullptr;
        DWORD processId = 0;
        if (root) {
            GetWindowThreadProcessId(root, &processId);
        }
        if (!root || processId == 0 || processId == GetCurrentProcessId()) {
            result.status = LocateStatus::NoWindow;
            result.detail = QStringLiteral("no other application's window under the point");
            return result;
        }
        result.processId = processId;

        ProcessInfo process = readProcessInfo(processId);
        QJsonObject hitDiagnostics{
            {QStringLiteral("physicalPoint"), QJsonObject{{QStringLiteral("x"), physical.x()},
                                                          {QStringLiteral("y"), physical.y()}}},
        };
        if (process.integrity) {
            hitDiagnostics.insert(QStringLiteral("targetIntegrityLevel"), static_cast<qint64>(*process.integrity));
        }
        // UIPI silently drops input to, and hides UI of, higher-integrity
        // windows; neither SendInput nor UIA reports it.
        const bool blocked = process.integrity && m_ownIntegrity && *process.integrity > *m_ownIntegrity;
        if (blocked) {
            result.status = LocateStatus::Blocked;
            result.detail = QStringLiteral("%1 runs at a higher integrity level (elevated); "
                                           "Windows blocks input and UI Automation from this process")
                                .arg(process.name);
            return result;
        }

        ComPtr<IUIAutomationElement> current;
        const HRESULT hitResult = rawHit(m_automation.Get(), point, &current);
        if (FAILED(hitResult) || !current) {
            result.status = LocateStatus::NoScrollArea;
            result.detail = QStringLiteral("ElementFromPoint failed (%1)").arg(hresultText(hitResult));
            return result;
        }

        struct Candidate {
            ComPtr<IUIAutomationElement> element;
            ComPtr<IUIAutomationScrollPattern> pattern;
        };
        std::vector<Candidate> candidates;
        QJsonArray rolePath;
        int horizontalOnly = 0;
        int excluded = 0;
        for (int depth = 0; depth < kMaxAncestorWalk && current; ++depth) {
            CONTROLTYPEID controlType = 0;
            current->get_CurrentControlType(&controlType);
            rolePath.append(controlTypeName(controlType));

            ComPtr<IUIAutomationScrollPattern> pattern;
            if (SUCCEEDED(current->GetCurrentPatternAs(UIA_ScrollPatternId, IID_PPV_ARGS(&pattern))) && pattern) {
                BOOL vertical = FALSE;
                if (SUCCEEDED(pattern->get_CurrentVerticallyScrollable(&vertical)) && vertical) {
                    if (isScrollTarget(current.Get(), point)) {
                        candidates.push_back({current, pattern});
                    } else {
                        ++excluded;
                    }
                } else {
                    ++horizontalOnly;
                }
            }

            UIA_HWND nativeWindow = nullptr;
            current->get_CurrentNativeWindowHandle(&nativeWindow);
            if (static_cast<HWND>(nativeWindow) == root) {
                break;
            }
            ComPtr<IUIAutomationElement> parent;
            if (FAILED(m_walker->GetParentElement(current.Get(), &parent))) {
                break;
            }
            current = parent;
        }
        hitDiagnostics.insert(QStringLiteral("rolePath"), rolePath);
        hitDiagnostics.insert(QStringLiteral("nonVerticalScrollPatterns"), horizontalOnly);
        hitDiagnostics.insert(QStringLiteral("excludedScrollPatterns"), excluded);

        const int available = static_cast<int>(candidates.size());
        if (level < 0 || level >= available) {
            result.status = LocateStatus::NoScrollArea;
            result.detail = available == 0
                ? (excluded > 0
                    ? QStringLiteral("no eligible scroll target; UIA reported only composite or out-of-point scroll areas")
                    : QStringLiteral("no vertically scrollable ScrollPattern between the point and its window"))
                : QStringLiteral("only %1 nested scroll area(s) under the point").arg(available);
            return result;
        }

        Candidate& chosen = candidates[static_cast<size_t>(level)];
        result.status = LocateStatus::Found;
        result.area = std::make_unique<WinScrollArea>(
            m_automation, m_walker, chosen.element, chosen.pattern, root, processId, level, available, std::move(process),
            globalPos, std::move(hitDiagnostics));
        return result;
    }

    bool m_comInitialized = false;
    ComPtr<IUIAutomation> m_automation;
    ComPtr<IUIAutomationTreeWalker> m_walker;
    std::optional<DWORD> m_ownIntegrity;
};

class WinScrollInjector final : public ScrollInjector
{
public:
    QList<ScrollMethod> supportedMethods() const override
    {
        return {ScrollMethod::WheelDelta, ScrollMethod::PatternSmallIncrement, ScrollMethod::PatternSetPercent};
    }

    InjectResult scroll(const ScrollArea& area, const ScrollRequest& request) override
    {
        const auto* windowsArea = dynamic_cast<const WinScrollArea*>(&area);
        if (!windowsArea) {
            return InjectResult::failed(QStringLiteral("not a Windows scroll area"));
        }
        if (request.method == ScrollMethod::WheelDelta) {
            return sendWheel(*windowsArea, request.amount);
        }
        if (request.method == ScrollMethod::PatternSmallIncrement) {
            return scrollIncrements(*windowsArea, request.amount);
        }
        if (request.method == ScrollMethod::PatternSetPercent) {
            const double percent = std::clamp(request.percent, 0.0, kPercentScale);
            const auto dispatchedAt = std::chrono::steady_clock::now();
            const HRESULT hr = windowsArea->pattern()->SetScrollPercent(UIA_ScrollPatternNoScroll, percent);
            return {SUCCEEDED(hr), QStringLiteral("SetScrollPercent(%1) %2").arg(percent).arg(hresultText(hr)),
                    dispatchedAt};
        }
        return InjectResult::failed(QStringLiteral("%1 is not available on Windows").arg(QLatin1String(scrollMethodName(request.method))));
    }

private:
    static InjectResult sendWheel(const WinScrollArea& area, int amount)
    {
        // With focus routing (desktop apps under hybrid routing too), wheel
        // input goes to the focused application, not the one under the
        // cursor. Do not steal focus; say what to change instead.
        const std::optional<DWORD> routing = mouseWheelRouting();
        if (routing && *routing != MOUSEWHEEL_ROUTING_MOUSE_POS &&
            GetAncestor(GetForegroundWindow(), GA_ROOT) != area.rootWindow()) {
            return InjectResult::failed(
                QStringLiteral("wheel input goes to the focused window (routing %1): turn on "
                               "\"Scroll inactive windows when I hover over them\" or focus the target window")
                    .arg(*routing));
        }
        const QRect bounds = area.snapshot().bounds;
        if (!bounds.contains(area.hitPoint())) {
            return InjectResult::failed(QStringLiteral("scroll target no longer contains the original point"));
        }
        // Preserve the selected pane for the innermost area. Only an explicit
        // outer selection can relocate the wheel to bypass a nested area.
        const QList<QPoint> points = area.level() == 0
            ? QList<QPoint>{area.hitPoint()} : scrollTargetPoints(bounds);
        std::optional<QPoint> chosen;
        for (const QPoint& point : points) {
            const QPoint physical = logicalToPhysical(point);
            if (area.isInnermostScrollAreaAt(POINT{physical.x(), physical.y()})) {
                chosen = physical;
                break;
            }
        }
        if (!chosen) {
            return InjectResult::failed(area.level() == 0
                ? QStringLiteral("the original point no longer reaches the selected scroll area")
                : QStringLiteral("nested scroll areas or other windows cover every wheel probe point"));
        }
        const QPoint centre = *chosen;
        if (!SetCursorPos(centre.x(), centre.y())) {
            return InjectResult::failed(QStringLiteral("SetCursorPos failed"));
        }
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = MOUSEEVENTF_WHEEL;
        // Positive wheel data scrolls toward the top, so negate.
        input.mi.mouseData = static_cast<DWORD>(-amount);
        const auto dispatchedAt = std::chrono::steady_clock::now();
        const UINT sent = SendInput(1, &input, sizeof(INPUT));
        return {sent == 1, QStringLiteral("SendInput wheel %1 at (%2, %3)").arg(-amount).arg(centre.x()).arg(centre.y()),
                dispatchedAt};
    }

    static InjectResult scrollIncrements(const WinScrollArea& area, int amount)
    {
        const ScrollAmount step = amount >= 0 ? ScrollAmount_SmallIncrement : ScrollAmount_SmallDecrement;
        const int count = std::abs(amount);
        const auto dispatchedAt = std::chrono::steady_clock::now();
        for (int i = 0; i < count; ++i) {
            const HRESULT hr = area.pattern()->Scroll(ScrollAmount_NoAmount, step);
            if (FAILED(hr)) {
                return InjectResult::failed(QStringLiteral("Scroll failed at step %1 (%2)").arg(i + 1).arg(hresultText(hr)));
            }
        }
        return {true, QStringLiteral("%1 small %2(s)").arg(count).arg(QLatin1String(amount >= 0 ? "increment" : "decrement")),
                dispatchedAt};
    }
};

} // namespace

bool canControlScrollWindow(quint32 pid)
{
    const auto own = processIntegrityLevel(GetCurrentProcessId());
    const auto target = processIntegrityLevel(pid);
    return own && target && *target <= *own && *target < SECURITY_MANDATORY_HIGH_RID;
}

bool matchesScrollHit(const ScrollArea& area, quintptr window)
{
    const auto* native = dynamic_cast<const WinScrollArea*>(&area);
    if (!native || native->rootWindow() != reinterpret_cast<HWND>(window)) return false;
    const auto point = logicalToPhysical(native->hitPoint());
    const POINT physical{point.x(), point.y()};
    return native->columnStillVisible() && native->clearOfNestedPanes(physical)
        && native->isInnermostScrollAreaAt(physical);
}

QRect enclosingDocumentBounds(const ScrollArea& area)
{
    const auto* native = dynamic_cast<const WinScrollArea*>(&area);
    return native ? native->enclosingDocument() : QRect{};
}

QRect bindDocumentColumn(ScrollArea& area, double total, qreal scale)
{
    auto* native = dynamic_cast<WinScrollArea*>(&area);
    return native ? native->bindDocument(total, scale) : QRect{};
}

QRect bindArticleColumn(ScrollArea& area)
{
    auto* native = dynamic_cast<WinScrollArea*>(&area);
    return native ? native->bindColumn() : QRect{};
}

QRect bindReadingColumn(ScrollArea& area, QRect viewport)
{
    auto* native = dynamic_cast<WinScrollArea*>(&area);
    return native ? native->bindReading(viewport) : QRect{};
}

QRect alignReadingArticle125(ScrollArea& area, QRect pixels, double travel)
{
    auto* native = dynamic_cast<WinScrollArea*>(&area);
    return native ? native->alignArticle125(pixels, travel) : pixels;
}

std::optional<int> readingRoom(const ScrollArea& area, bool upward)
{
    const auto* native = dynamic_cast<const WinScrollArea*>(&area);
    return native ? native->readingRoom(upward) : std::nullopt;
}

std::optional<QRect> headedBodyBounds(const ScrollArea& area)
{
    const auto* native = dynamic_cast<const WinScrollArea*>(&area);
    return native ? native->headedBodyBounds() : std::nullopt;
}

std::optional<ArticleBounds> readingArticleBounds(const ScrollArea& area)
{
    const auto* native = dynamic_cast<const WinScrollArea*>(&area);
    return native ? native->readingArticleBounds() : std::nullopt;
}

QRect bindPaneFilter(ScrollArea& area)
{
    auto* native = dynamic_cast<WinScrollArea*>(&area);
    return native ? native->bindFilter() : QRect{};
}

std::unique_ptr<ScrollAreaLocator> ScrollAreaLocator::create()
{
    return std::make_unique<WinScrollAreaLocator>();
}

std::unique_ptr<ScrollInjector> ScrollInjector::create()
{
    return std::make_unique<WinScrollInjector>();
}

} // namespace snaptray::scrollcapture
