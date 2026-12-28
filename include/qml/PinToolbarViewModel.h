#pragma once

#include "qml/ToolbarViewModelBase.h"

/**
 * @brief ViewModel exposing PinWindow toolbar state to QML.
 *
 * Builds a button list from ToolRegistry::getToolsForToolbar(PinWindow),
 * tracks active tool and undo/redo state, and forwards QML clicks
 * back to PinWindow via signals.
 */
class PinToolbarViewModel : public ToolbarViewModelBase
{
    Q_OBJECT
    Q_PROPERTY(bool beautifyEnabled READ beautifyEnabled NOTIFY beautifyEnabledChanged)

public:
    explicit PinToolbarViewModel(QObject* parent = nullptr);

    bool beautifyEnabled() const { return m_beautifyEnabled; }
    void setBeautifyEnabled(bool enabled);

    static constexpr int ButtonDone = static_cast<int>(ToolId::Done);

signals:
    void beautifyEnabledChanged();
    // Action signals (QML → C++)
    void toolSelected(int toolId);
    void undoClicked();
    void redoClicked();
    void ocrClicked();
    void removeBackgroundClicked();
    void qrCodeClicked();
    void sendToDeviceClicked();
    void beautifyClicked();
    void copyClicked();
    void saveClicked();
    void doneClicked();

public slots:
    /**
     * @brief Called from QML when a button is clicked.
     * Dispatches to the correct signal based on button type.
     */
    void handleButtonClicked(int buttonId);

    /**
     * @brief Rebuild the buttons, e.g. after Device Sync was turned on or off
     * (the Send button is shown only while it is on).
     */
    void refreshButtons() { buildButtonList(); }

private:
    bool m_beautifyEnabled = true;
    void buildButtonList();
};
