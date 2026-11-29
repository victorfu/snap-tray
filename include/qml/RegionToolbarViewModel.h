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

public:
    explicit RegionToolbarViewModel(QObject* parent = nullptr);

    RegionToolbarViewModel(QObject* parent, bool ocrAvailable);

signals:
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
    void buildButtonList();
};
