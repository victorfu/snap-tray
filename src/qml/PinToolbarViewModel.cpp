#include "qml/PinToolbarViewModel.h"
#include "tools/ToolRegistry.h"
#include "tools/ToolTraits.h"
#include "settings/DeviceSyncSettingsManager.h"

#include <QCoreApplication>

PinToolbarViewModel::PinToolbarViewModel(QObject* parent)
    : ToolbarViewModelBase(parent)
{
    buildButtonList();
}

void PinToolbarViewModel::setBeautifyEnabled(bool enabled)
{
    if (m_beautifyEnabled == enabled) return;
    m_beautifyEnabled = enabled;
    emit beautifyEnabledChanged();
}

void PinToolbarViewModel::buildButtonList()
{
    QVariantList buttons;
    auto& registry = ToolRegistry::instance();
    setHiddenTools(registry.hiddenTools(ToolbarType::PinWindow));
    const QVector<ToolId> tools = registry.getToolsForToolbar(ToolbarType::PinWindow);

    for (ToolId toolId : tools) {
        if (toolId == ToolId::SendToDevice && !SnapTray::DeviceSyncSettingsManager::instance().isEnabled()) {
            continue;
        }
        auto options = defaultToolButtonOptions(toolId);
        // Group boundaries add their own separator; keep the sub-blocks inside
        // Assist (Beautify/Crop/Measure | Undo/Redo | OCR/QR).
        options.separatorBefore = (toolId == ToolId::Undo || toolId == ToolId::OCR);
        options.isAction = (toolId == ToolId::Done || toolId == ToolId::Save
                            || toolId == ToolId::Copy
                            || toolId == ToolId::SendToDevice);
        const QString tooltipOverride = (toolId == ToolId::Beautify)
            ? QCoreApplication::translate("PinWindow", "Beautify")
            : QString();
        auto button = buildToolButtonEntry(toolId, options, tooltipOverride);
        if (toolId == ToolId::Beautify) button[QStringLiteral("isBeautify")] = true;
        buttons.append(button);
    }

    setButtons(std::move(buttons));
}

void PinToolbarViewModel::handleButtonClicked(int buttonId)
{
    if (buttonId == int(ToolId::Beautify) && !m_beautifyEnabled) return;
    if (buttonId >= 0 && buttonId < int(ToolId::Count) && !isToolVisible(ToolId(buttonId))) return;
    if (handleLiveTextButton(buttonId)) return;
    // Drawing tools → toolSelected
    if (buttonId >= 0 && buttonId < static_cast<int>(ToolId::Count)) {
        auto id = static_cast<ToolId>(buttonId);
        if (ToolTraits::isAnnotationTool(id)) {
            emit toolSelected(buttonId);
            return;
        }
    }

    // Action dispatch
    switch (buttonId) {
    case static_cast<int>(ToolId::Undo):    emit undoClicked(); break;
    case static_cast<int>(ToolId::Redo):    emit redoClicked(); break;
    case static_cast<int>(ToolId::OCR):     emit ocrClicked(); break;
    case int(ToolId::RemoveBackground): emit removeBackgroundClicked(); break;
    case static_cast<int>(ToolId::QRCode):  emit qrCodeClicked(); break;
    case static_cast<int>(ToolId::SendToDevice): emit sendToDeviceClicked(); break;
    case static_cast<int>(ToolId::Beautify): emit beautifyClicked(); break;
    case static_cast<int>(ToolId::Copy):    emit copyClicked(); break;
    case static_cast<int>(ToolId::Save):    emit saveClicked(); break;
    case ButtonDone:                        emit doneClicked(); break;
    default: break;
    }
}
