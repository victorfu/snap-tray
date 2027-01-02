#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

#include <optional>

#include "tools/ToolId.h"
#include "tools/ToolbarTraits.h"

/**
 * Shared base for QML toolbar view models.
 *
 * Keeps the QML-facing state contract consistent across PinWindow,
 * RegionSelector, and ScreenCanvas toolbars.
 */
class ToolbarViewModelBase : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QVariantList buttons READ buttons NOTIFY buttonsChanged)
    Q_PROPERTY(QVariantList suggestedTools READ suggestedTools NOTIFY suggestedToolsChanged)
    Q_PROPERTY(int activeTool READ activeTool WRITE setActiveTool NOTIFY activeToolChanged)
    Q_PROPERTY(bool beautifyActive READ beautifyActive NOTIFY beautifyActiveChanged)
    Q_PROPERTY(bool canUndo READ canUndo WRITE setCanUndo NOTIFY canUndoChanged)
    Q_PROPERTY(bool canRedo READ canRedo WRITE setCanRedo NOTIFY canRedoChanged)
    Q_PROPERTY(bool ocrAvailable READ ocrAvailable WRITE setOCRAvailable NOTIFY ocrAvailableChanged)

public:
    struct ToolButtonOptions {
        bool separatorBefore = false;
        bool isDrawing = false;
        bool isOCR = false;
        bool isUndo = false;
        bool isRedo = false;
        bool isAction = false;
        bool isExportAction = false;
        bool isCancel = false;
        std::optional<ToolbarGroup> group;      // custom buttons must set it
        std::optional<int> collapsePriority;    // custom buttons must set it
    };

    explicit ToolbarViewModelBase(QObject* parent = nullptr);

    QVariantList buttons() const;
    bool isToolVisible(ToolId tool) const;
    QVariantList suggestedTools() const { return m_suggestedTools; }
    void setSuggestedTools(const QVariantList& tools)
    {
        if (tools == m_suggestedTools) return;
        m_suggestedTools = tools;
        emit suggestedToolsChanged();
    }

    int activeTool() const;
    void setActiveTool(int toolId);

    // A tool that must stay out of More besides activeTool, for toolbars whose
    // highlight can sit on a mode button (canvas whiteboard/blackboard) while
    // another tool is in use. -1 when unused.
    int overflowKeepTool() const { return m_overflowKeepTool; }
    void setOverflowKeepTool(int toolId);

    bool beautifyActive() const { return m_beautifyActive; }
    void setBeautifyActive(bool active)
    {
        if (m_beautifyActive == active) return;
        m_beautifyActive = active;
        emit beautifyActiveChanged();
    }

    bool canUndo() const;
    void setCanUndo(bool value);

    bool canRedo() const;
    void setCanRedo(bool value);

    bool ocrAvailable() const;
    void setOCRAvailable(bool value);

signals:
    void visibilityChanged();
    void liveTextRequested();
    void liveTextDismissed();
    void liveTextCopyRequested();
    void suggestedToolsChanged();
    void suggestionsRequested();
    void buttonsChanged();
    void activeToolChanged();
    void overflowKeepToolChanged();
    void beautifyActiveChanged();
    void canUndoChanged();
    void canRedoChanged();
    void ocrAvailableChanged();

protected:
    void setHiddenTools(const QStringList& tools);
    bool handleLiveTextButton(int buttonId);
    ToolButtonOptions defaultToolButtonOptions(ToolId toolId) const;
    QVariantMap buildToolButtonEntry(ToolId toolId,
                                     const ToolButtonOptions& options,
                                     QString tooltipOverride = QString()) const;
    QVariantMap buildCustomButtonEntry(int id,
                                       const QString& iconKey,
                                       const QString& iconSource,
                                       const QString& tooltip,
                                       const ToolButtonOptions& options) const;
    void setButtons(QVariantList buttons);

private:
    bool m_beautifyActive = false;
    QStringList m_hiddenTools;
    QVariantList m_buttons;
    QVariantList m_suggestedTools;
    int m_activeTool = -1;
    int m_overflowKeepTool = -1;
    bool m_canUndo = false;
    bool m_canRedo = false;
    bool m_ocrAvailable = true;
};
