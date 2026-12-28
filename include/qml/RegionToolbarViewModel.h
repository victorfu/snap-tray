#pragma once

#include "qml/ToolbarViewModelBase.h"

/**
 * @brief ViewModel exposing RegionSelector toolbar state to QML.
 *
 * Builds a button list from ToolRegistry::getToolsForToolbar(RegionSelector),
 * tracks active tool and undo/redo state, and forwards QML clicks
 * back to RegionSelector via signals.
 */
class RegionToolbarViewModel : public ToolbarViewModelBase
{
    Q_OBJECT
    Q_PROPERTY(bool captureToolbar READ captureToolbar CONSTANT)
    Q_PROPERTY(bool canDelayCapture READ canDelayCapture NOTIFY canDelayCaptureChanged)

public:
    bool captureToolbar() const { return true; }
    explicit RegionToolbarViewModel(QObject* parent = nullptr);

    RegionToolbarViewModel(QObject* parent, bool ocrAvailable);

    void refreshButtons() { buildButtonList(); }
    bool canDelayCapture() const { return m_canDelayCapture; }
    void setCanDelayCapture(bool enabled);

signals:
    void canDelayCaptureChanged();
    void delayedCaptureClicked();
    void sendToDeviceClicked();
    // Action signals (QML → C++)
    void toolSelected(int toolId);
    void undoClicked();
    void redoClicked();
    void cancelClicked();
    void ocrClicked();
    void qrCodeClicked();
    void pinClicked();
    void saveClicked();
    void copyClicked();

public slots:
    void handleButtonClicked(int buttonId);

private:
    bool m_canDelayCapture = true;
    void buildButtonList();
};
