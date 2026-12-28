#include "qml/RegionToolbarViewModel.h"
#include "settings/DeviceSyncSettingsManager.h"
#include "tools/ToolRegistry.h"
#include "tools/ToolTraits.h"
#include "tools/ToolId.h"
#include "PlatformFeatures.h"

RegionToolbarViewModel::RegionToolbarViewModel(QObject* parent)
    : RegionToolbarViewModel(parent, PlatformFeatures::instance().isOCRAvailable())
{
}

RegionToolbarViewModel::RegionToolbarViewModel(QObject* parent, bool ocrAvailable)
    : ToolbarViewModelBase(parent)
{
    setOCRAvailable(ocrAvailable);
    buildButtonList();
}

void RegionToolbarViewModel::setCanDelayCapture(bool enabled)
{
    if (m_canDelayCapture == enabled) return;
    m_canDelayCapture = enabled;
    emit canDelayCaptureChanged();
}

void RegionToolbarViewModel::setCutoutState(bool active, bool busy, bool allowed)
{
    if (active == m_cutoutActive && busy == m_cutoutBusy && allowed == m_cutoutAllowed) return;
    const bool changed = active != m_cutoutActive;
    m_cutoutActive = active;
    m_cutoutBusy = busy;
    m_cutoutAllowed = allowed;
    if (changed) {
        setOverflowKeepTool(active ? int(ToolId::RemoveBackground) : -1);
        if (!isToolVisible(ToolId::RemoveBackground)) buildButtonList();
    }
    emit cutoutChanged();
}

void RegionToolbarViewModel::buildButtonList()
{
    QVariantList buttons;
    auto& registry = ToolRegistry::instance();
    setHiddenTools(registry.hiddenTools(ToolbarType::RegionSelector));
    const QVector<ToolId> tools = registry.getToolsForToolbar(ToolbarType::RegionSelector, m_cutoutActive);

    for (ToolId toolId : tools) {
        if (toolId != ToolId::RemoveBackground && !isToolVisible(toolId)) continue;
        if (ToolTraits::requiresOCR(toolId) && !ocrAvailable()) {
            continue;
        }
        if (toolId == ToolId::SendToDevice && !SnapTray::DeviceSyncSettingsManager::instance().isEnabled()) {
            continue;
        }

        auto options = defaultToolButtonOptions(toolId);
        // Group boundaries (ToolbarTraits) supply the separators; OCR keeps the
        // sub-block break inside Assist (Undo/Redo | OCR/QR).
        options.separatorBefore = (toolId == ToolId::OCR);
        options.isAction = (toolId == ToolId::Pin
                            || toolId == ToolId::Save
                            || toolId == ToolId::Copy
                            || toolId == ToolId::SendToDevice);
        options.isCancel = (toolId == ToolId::Cancel);
        auto button = buildToolButtonEntry(toolId, options);
        if (toolId == ToolId::RemoveBackground) button[QStringLiteral("isCutout")] = true;
        if (toolId == ToolId::Mosaic) button[QStringLiteral("isMosaic")] = true;
        if (toolId == ToolId::DelayedCapture)
            button[QStringLiteral("isDelayedCapture")] = true;
        buttons.append(button);
    }

    setButtons(std::move(buttons));
}

void RegionToolbarViewModel::handleButtonClicked(int buttonId)
{
    if (buttonId == int(ToolId::RemoveBackground)) {
        if (!m_cutoutActive && (!m_cutoutAllowed || !isToolVisible(ToolId::RemoveBackground))) return;
        if (!handleLiveTextButton(buttonId)) emit removeBackgroundClicked();
        return;
    }
    if (m_cutoutBusy || (m_cutoutActive && buttonId == int(ToolId::Mosaic))) return;
    if (buttonId >= 0 && buttonId < int(ToolId::Count) && !isToolVisible(ToolId(buttonId))) return;
    if (handleLiveTextButton(buttonId)) return;
    // Drawing/annotation tools → toolSelected
    if (buttonId >= 0 && buttonId < static_cast<int>(ToolId::Count)) {
        auto id = static_cast<ToolId>(buttonId);
        if (ToolTraits::isAnnotationTool(id) || id == ToolId::Selection) {
            emit toolSelected(buttonId);
            return;
        }
    }

    // Action dispatch
    switch (buttonId) {
    case static_cast<int>(ToolId::Undo):            emit undoClicked(); break;
    case static_cast<int>(ToolId::Redo):             emit redoClicked(); break;
    case static_cast<int>(ToolId::Cancel):           emit cancelClicked(); break;
    case static_cast<int>(ToolId::OCR):              emit ocrClicked(); break;
    case static_cast<int>(ToolId::QRCode):           emit qrCodeClicked(); break;
    case static_cast<int>(ToolId::DelayedCapture):
        if (canDelayCapture()) emit delayedCaptureClicked();
        break;
    case static_cast<int>(ToolId::SendToDevice):     emit sendToDeviceClicked(); break;
    case static_cast<int>(ToolId::Pin):              emit pinClicked(); break;
    case static_cast<int>(ToolId::Save):             emit saveClicked(); break;
    case static_cast<int>(ToolId::Copy):             emit copyClicked(); break;
    default: break;
    }
}
