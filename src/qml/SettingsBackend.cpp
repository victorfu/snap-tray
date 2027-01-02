#include "settings/AnnotationSettingsManager.h"
#include "qml/SettingsBackend.h"

#include "AutoLaunchManager.h"
#include "PlatformFeatures.h"
#include "capture/IAudioCaptureEngine.h"
#include "hotkey/HotkeyManager.h"
#include "hotkey/HotkeyTypes.h"
#include "settings/AutoLaunchSettingsManager.h"
#include "settings/FileSettingsManager.h"
#include "settings/LanguageManager.h"
#include "settings/OCRSettingsManager.h"
#include "settings/PinWindowSettingsManager.h"
#include "settings/RecordingSettingsManager.h"
#include "settings/RegionCaptureSettingsManager.h"
#include "settings/Settings.h"
#include "settings/WatermarkSettingsManager.h"
#include "settings/WindowsPrintScreenSettingsManager.h"
#include "OCRManager.h"
#include "ToolbarStyle.h"
#include "tools/ToolRegistry.h"
#include "tools/ToolbarTraits.h"
#include "qml/QmlToast.h"
#include "qml/ThemeManager.h"
#include "update/UpdateCoordinator.h"
#include "update/UpdateSettingsManager.h"
#include "utils/FilenameTemplateEngine.h"
#include "version.h"
#include "widgets/TypeHotkeyDialog.h"

#include <QCoreApplication>
#include <QFileDialog>
#include "recording/KeyProbe.h"
#include <QFutureWatcher>
#include <QLocale>
#include <QMetaProperty>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSettings>
#include <QUrl>
#include <QVariantMap>
#include <QtConcurrent/QtConcurrentRun>

#include <memory>

namespace {
QString normalizeRecordingAudioInputDeviceId(const QString& deviceId)
{
    if (deviceId.isEmpty()) {
        return QString();
    }

    std::unique_ptr<IAudioCaptureEngine> engine(IAudioCaptureEngine::createBestEngine(nullptr));
    if (!engine) {
        qWarning() << "SettingsBackend: Cannot validate audio device, audio engine unavailable";
        return deviceId;
    }

    const auto devices = engine->availableInputDevices();
    for (const auto& device : devices) {
        if (device.id == deviceId) {
            return deviceId;
        }
    }

    return QString();
}

QVariantList queryRecordingAudioDevices()
{
    QVariantList result;
    auto engine = std::unique_ptr<IAudioCaptureEngine>(
        IAudioCaptureEngine::createBestEngine());
    if (!engine) {
        return result;
    }

    const auto devices = engine->availableInputDevices();
    for (const auto& device : devices) {
        QVariantMap entry;
        entry[QStringLiteral("text")] = device.name;
        entry[QStringLiteral("value")] = device.id;
        entry[QStringLiteral("isDefault")] = device.isDefault;
        result.append(entry);
    }
    return result;
}

using CursorCompanionStyle = RegionCaptureSettingsManager::CursorCompanionStyle;

int cursorCompanionStyleToUiValue(CursorCompanionStyle style)
{
    return static_cast<int>(style);
}

CursorCompanionStyle cursorCompanionStyleFromUiValue(int value)
{
    switch (value) {
    case static_cast<int>(CursorCompanionStyle::None):
        return CursorCompanionStyle::None;
    case static_cast<int>(CursorCompanionStyle::Magnifier):
        return CursorCompanionStyle::Magnifier;
    case static_cast<int>(CursorCompanionStyle::Beaver):
        return CursorCompanionStyle::Beaver;
    case static_cast<int>(CursorCompanionStyle::Rulers):
        return CursorCompanionStyle::Rulers;
    case static_cast<int>(CursorCompanionStyle::SmartFocus):
        return CursorCompanionStyle::SmartFocus;
    default:
        return RegionCaptureSettingsManager::kDefaultCursorCompanionStyle;
    }
}

// Settings with a per-setting reset (#227). The key is the SettingsBackend
// property; the default comes from the subsystem manager, in the property's
// UI units (percent, list index). Resetting writes it through the property's
// setter, so the manager stores it as usual.
struct ResettableSetting {
    const char* property;
    QVariant (*defaultValue)();
};

const ResettableSetting kResettableSettings[] = {
    // Capture
    {"clipboardImageMode", [] { return QVariant(int(FileSettingsManager::ClipboardImageMode::ImageOnly)); }},
    {"postCaptureCard", [] { return QVariant(false); }},
    {"postCaptureCopy", [] { return QVariant(false); }},
    {"postCaptureSave", [] { return QVariant(false); }},
    {"fullScreenCaptureAction", [] { return QVariant(int(RegionCaptureSettingsManager::kDefaultFullScreenCaptureAction)); }},
    {"cursorCompanionStyle", [] { return QVariant(cursorCompanionStyleToUiValue(RegionCaptureSettingsManager::kDefaultCursorCompanionStyle)); }},
    {"shortcutHintsEnabled", [] { return QVariant(RegionCaptureSettingsManager::kDefaultShortcutHintsEnabled); }},
    // Pin Windows and Library
    {"pinDefaultOpacity", [] { return QVariant(qRound(PinWindowSettingsManager::kDefaultOpacity * 100.0)); }},
    {"pinShowHoverControls", [] { return QVariant(PinWindowSettingsManager::kDefaultShowHoverControls); }},
    {"pinProtectUnsavedEdits", [] { return QVariant(PinWindowSettingsManager::kDefaultProtectUnsavedEdits); }},
    {"pinOpacityStep", [] { return QVariant(qRound(PinWindowSettingsManager::kDefaultOpacityStep * 100.0)); }},
    {"pinZoomStep", [] { return QVariant(qRound(PinWindowSettingsManager::kDefaultZoomStep * 100.0)); }},
    {"pinMaxCacheFiles", [] { return QVariant(PinWindowSettingsManager::kDefaultMaxCacheFiles); }},
    // Saving
    {"screenshotPath", [] { return QVariant(FileSettingsManager::defaultScreenshotPath()); }},
    {"recordingPath", [] { return QVariant(FileSettingsManager::defaultRecordingPath()); }},
    {"filenameTemplate", [] { return QVariant(FileSettingsManager::defaultFilenameTemplate()); }},
    {"autoSaveScreenshots", [] { return QVariant(FileSettingsManager::defaultAutoSaveScreenshots()); }},
    {"useLastScreenshotSaveLocation", [] { return QVariant(FileSettingsManager::defaultUseLastScreenshotSaveLocation()); }},
    {"autoSaveRecordings", [] { return QVariant(FileSettingsManager::defaultAutoSaveRecordings()); }},
    {"watermarkEnabled", [] { return QVariant(WatermarkSettingsManager::kDefaultEnabled); }},
    {"watermarkApplyToRecording", [] { return QVariant(WatermarkSettingsManager::kDefaultApplyToRecording); }},
    {"watermarkScale", [] { return QVariant(WatermarkSettingsManager::kDefaultImageScale); }},
    {"watermarkOpacity", [] { return QVariant(qRound(WatermarkSettingsManager::kDefaultOpacity * 100.0)); }},
    {"watermarkMargin", [] { return QVariant(WatermarkSettingsManager::kDefaultMargin); }},
    {"watermarkPosition", [] { return QVariant(int(WatermarkSettingsManager::kDefaultPosition)); }},
    // Recording
    {"recordingFrameRate", [] { return QVariant(RecordingSettingsManager::kDefaultFrameRate); }},
    {"recordingOutputFormat", [] { return QVariant(RecordingSettingsManager::kDefaultOutputFormat); }},
    {"recordingQuality", [] { return QVariant(RecordingSettingsManager::kDefaultQuality); }},
    {"recordingAudioEnabled", [] { return QVariant(RecordingSettingsManager::kDefaultAudioEnabled); }},
    {"recordingAudioSource", [] { return QVariant(RecordingSettingsManager::kDefaultAudioSource); }},
    {"recordingShowSetup", [] { return QVariant(RecordingSettingsManager::kDefaultShowSetupBeforeRecording); }},
    {"recordingShowPreview", [] { return QVariant(RecordingSettingsManager::kDefaultShowPreview); }},
    {"recordingPreselectArea", [] { return QVariant(RecordingSettingsManager::kDefaultPreselectArea); }},
    {"recordingAutoZoomOnOpen", [] { return QVariant(RecordingSettingsManager::kDefaultAutoZoomOnOpen); }},
    {"recordingKeepProjects", [] { return QVariant(RecordingSettingsManager::kDefaultKeepProjects); }},
    {"recordingProjectCleanupDays", [] { return QVariant(RecordingSettingsManager::kDefaultProjectCleanupDays); }},
    {"countdownEnabled", [] { return QVariant(RecordingSettingsManager::kDefaultCountdownEnabled); }},
    {"countdownSeconds", [] { return QVariant(RecordingSettingsManager::kDefaultCountdownSeconds); }},
    // Updates
    {"autoCheckUpdates", [] { return QVariant(UpdateSettingsManager::kDefaultAutoCheck); }},
    {"checkFrequencyHours", [] { return QVariant(UpdateSettingsManager::kDefaultCheckIntervalHours); }},
};

const ResettableSetting* findResettable(const QString& key)
{
    for (const auto& setting : kResettableSettings) {
        if (key == QLatin1String(setting.property)) {
            return &setting;
        }
    }
    return nullptr;
}

bool isWindowsBuild()
{
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

void showHotkeyRegistrationWarning(SnapTray::HotkeyManager& manager,
                                   SnapTray::HotkeyAction action)
{
    const SnapTray::HotkeyConfig config = manager.getConfig(action);
    if (config.status != SnapTray::HotkeyStatus::Failed) {
        return;
    }

    const QString conflictDescription = manager.getConflictDescription(config.keySequence, action);
    const QString message = SnapTray::SettingsBackend::hotkeyRegistrationWarningMessage(
        config,
        conflictDescription,
        isWindowsBuild());

    SnapTray::QmlToast::screenToast().showToast(
        SnapTray::QmlToast::Level::Warning,
        SnapTray::SettingsBackend::tr("Hotkey Conflict"),
        message,
        4000);
}

void showRestoreAllHotkeyWarning(const QStringList& failedHotkeys)
{
    if (failedHotkeys.isEmpty()) {
        return;
    }

    const QString message = SnapTray::SettingsBackend::tr(
        "Defaults were restored, but these shortcuts are still inactive: %1")
        .arg(failedHotkeys.join(QStringLiteral(", ")));
    SnapTray::QmlToast::screenToast().showToast(
        SnapTray::QmlToast::Level::Warning,
        SnapTray::SettingsBackend::tr("Hotkey Conflict"),
        message,
        4500);
}
}

namespace SnapTray {

QString SettingsBackend::hotkeyRegistrationWarningMessage(const HotkeyConfig& config,
                                                          const QString& conflictDescription,
                                                          bool isWindows)
{
    Q_UNUSED(isWindows)

    if (conflictDescription.isEmpty()) {
        return tr(
            "%1 was saved, but it could not be activated because the shortcut is already in use by another app or the system.")
            .arg(config.displayName);
    }

    return tr("%1 was saved, but it could not be activated. %2")
        .arg(config.displayName, conflictDescription);
}

bool SettingsBackend::shouldPromptWindowsPrintScreenSnippingDisable(
    bool isWindows,
    bool snippingShortcutEnabled,
    bool userDismissed)
{
    return isWindows && snippingShortcutEnabled && !userDismissed;
}

void SettingsBackend::checkWindowsPrintScreenSnippingConflict()
{
#ifdef Q_OS_WIN
    auto& manager = WindowsPrintScreenSettingsManager::instance();
    QSettings settings = getSettings();
    const bool userDismissed =
        settings.value(QStringLiteral("hotkeys/ignorePrintScreenSnippingPrompt"), false).toBool();

    if (!shouldPromptWindowsPrintScreenSnippingDisable(
            true, manager.isSnippingShortcutEnabled(), userDismissed)) {
        return;
    }

    QMessageBox msgBox;
    msgBox.setWindowTitle(tr("Disable Windows Print Screen Shortcut?"));
    msgBox.setIcon(QMessageBox::Question);
    msgBox.setText(
        tr("Windows is using the Print Screen key to open its Snipping Tool, "
           "which stops SnapTray from using Print Screen as a shortcut. "
           "Turn this off so SnapTray can use the Print Screen key?")
        + QStringLiteral("\n\n")
        + tr("After this, restart SnapTray. If Windows still opens the Snipping "
             "Tool, sign out of Windows (or restart) and try again."));
    QPushButton* yesButton = msgBox.addButton(QMessageBox::Yes);
    QPushButton* noButton = msgBox.addButton(QMessageBox::No);
    QPushButton* dontAskButton =
        msgBox.addButton(tr("No, don't ask again"), QMessageBox::RejectRole);
    msgBox.setDefaultButton(noButton);
    msgBox.setEscapeButton(noButton);
    msgBox.exec();

    if (msgBox.clickedButton() == yesButton) {
        if (manager.disableSnippingShortcut()) {
            QmlToast::screenToast().showToast(
                QmlToast::Level::Success,
                tr("Windows Print Screen Shortcut Disabled"),
                tr("Restart SnapTray to use Print Screen. If it still opens the "
                   "Snipping Tool, sign out of Windows and back in."),
                4500);
        } else {
            QmlToast::screenToast().showToast(
                QmlToast::Level::Error,
                tr("Windows Setting Not Changed"),
                tr("SnapTray could not change the Windows Print Screen setting."),
                4500);
        }
    } else if (msgBox.clickedButton() == dontAskButton) {
        settings.setValue(QStringLiteral("hotkeys/ignorePrintScreenSnippingPrompt"), true);
    }
#endif
}

SettingsBackend::SettingsBackend(QObject* parent)
    : QObject(parent)
{
    connect(&UpdateCoordinator::instance(), &UpdateCoordinator::updateStateChanged,
            this, &SettingsBackend::isCheckingForUpdatesChanged);

    connect(&UpdateCoordinator::instance(), &UpdateCoordinator::lastCheckTimeChanged,
            this, &SettingsBackend::lastCheckedTextChanged);
    connect(&PinWindowSettingsManager::instance(), &PinWindowSettingsManager::toolbarVisibilityChanged,
            this, &SettingsBackend::toolbarVisibilityChanged);
    connect(&RegionCaptureSettingsManager::instance(), &RegionCaptureSettingsManager::toolbarVisibilityChanged,
            this, &SettingsBackend::toolbarVisibilityChanged);
    refreshStartOnLogin();
    loadAllSettings();
    watchResettableSettings();
}

SettingsBackend::~SettingsBackend() = default;

QStringList SettingsBackend::hiddenPinTools() const
{
    return PinWindowSettingsManager::instance().hiddenToolbarTools();
}

QStringList SettingsBackend::hiddenCaptureTools() const
{
    return RegionCaptureSettingsManager::instance().hiddenToolbarTools();
}

QVariantList SettingsBackend::toolbarTools(bool pin) const
{
    const auto type = pin ? ToolbarType::PinWindow : ToolbarType::RegionSelector;
    const auto& registry = ToolRegistry::instance();
    QVariantList rows;
    for (auto id : registry.getToolsForToolbar(type, true)) {
        const bool imageTool = id == ToolId::Beautify || id == ToolId::Crop || id == ToolId::CutOut
            || id == ToolId::RemoveBackground || id == ToolId::Measure;
        const auto group = toolbarGroup(id);
        const QString category = group == ToolbarGroup::Draw ? QStringLiteral("drawing")
            : imageTool ? QStringLiteral("image") : QStringLiteral("actions");
        rows.append(QVariantMap{{"key", registry.visibilityKey(id)}, {"label", registry.getTooltip(id)},
                                {"icon", registry.iconSource(id)}, {"group", int(group)},
                                {"isAction", toolbarAction(id)},
                                {"separatorBefore", toolbarAssistSeparator(id, pin)},
                                {"requiresOCR", registry.requiresOCR(id)},
                                {"category", category}, {"locked", toolbarToolLocked(id)}});
    }
    return rows;
}

void SettingsBackend::setToolVisible(bool pin, const QString& key, bool visible)
{
    const auto type = pin ? ToolbarType::PinWindow : ToolbarType::RegionSelector;
    const auto& registry = ToolRegistry::instance();
    for (auto id : registry.getToolsForToolbar(type, true)) {
        if (toolbarToolLocked(id) || registry.visibilityKey(id) != key) continue;
        auto hidden = registry.hiddenTools(type);
        hidden.removeAll(key);
        if (!visible) hidden.append(key);
        if (pin) PinWindowSettingsManager::instance().setHiddenToolbarTools(hidden);
        else RegionCaptureSettingsManager::instance().setHiddenToolbarTools(hidden);
        return;
    }
}

void SettingsBackend::resetToolbar(bool pin)
{
    if (pin) PinWindowSettingsManager::instance().setHiddenToolbarTools({});
    else RegionCaptureSettingsManager::instance().setHiddenToolbarTools({});
}

// ─────────────────────────────────────────────────────────────────────────────
// Per-setting reset (#227)
// ─────────────────────────────────────────────────────────────────────────────

void SettingsBackend::watchResettableSettings()
{
    const QMetaObject* meta = metaObject();
    const QMetaMethod refresh = meta->method(meta->indexOfSlot("refreshChangedSettings()"));
    for (const auto& setting : kResettableSettings) {
        const QMetaProperty property = meta->property(meta->indexOfProperty(setting.property));
        Q_ASSERT_X(property.isValid() && property.isWritable() && property.hasNotifySignal(),
                   "SettingsBackend", setting.property);
        if (property.hasNotifySignal()) {
            connect(this, property.notifySignal(), this, refresh, Qt::UniqueConnection);
        }
    }
    refreshChangedSettings();
}

void SettingsBackend::refreshChangedSettings()
{
    if (m_refreshingSettings) return;
    QStringList changed;
    const QMetaObject* meta = metaObject();
    for (const auto& setting : kResettableSettings) {
        const QMetaProperty property = meta->property(meta->indexOfProperty(setting.property));
        if (!property.isValid()) {
            continue;
        }
        QVariant defaultValue = setting.defaultValue();
        defaultValue.convert(property.metaType());
        if (property.read(this) != defaultValue) {
            changed.append(QString::fromLatin1(setting.property));
        }
    }
    if (changed != m_changedSettings) {
        m_changedSettings = changed;
        emit changedSettingsChanged();
    }
}

bool SettingsBackend::canResetSetting(const QString& key) const
{
    return findResettable(key) != nullptr;
}

void SettingsBackend::resetSetting(const QString& key)
{
    const ResettableSetting* setting = findResettable(key);
    if (!setting) {
        qWarning() << "SettingsBackend: no reset for" << key;
        return;
    }
    setProperty(setting->property, setting->defaultValue());
}

// ─────────────────────────────────────────────────────────────────────────────
// Load all settings from managers into the current view model state
// ─────────────────────────────────────────────────────────────────────────────

void SettingsBackend::loadAllSettings()
{
    // Read through the managers without writing external changes back via the setters.
    const auto refresh = [this](auto& cached, const auto& value, auto changed) {
        if (cached != value) {
            cached = value;
            (this->*changed)();
        }
    };
    const bool wasMagnifierEnabled = magnifierEnabled();

    // General
    refresh(m_language, LanguageManager::instance().loadLanguage(), &SettingsBackend::languageChanged);
    // The theme may already be in use before the first settings window opens.
    ThemeManager::instance().refreshTheme();
    refresh(m_appTheme, static_cast<int>(ToolbarStyleConfig::loadStyle()), &SettingsBackend::appThemeChanged);
    refresh(m_cliInstalled, PlatformFeatures::instance().isCLIInstalled(),
            &SettingsBackend::cliInstalledChanged);

    // Advanced
    auto& capture = RegionCaptureSettingsManager::instance();
    refresh(m_cursorCompanionStyle, cursorCompanionStyleToUiValue(capture.cursorCompanionStyle()),
            &SettingsBackend::cursorCompanionStyleChanged);
    refresh(m_shortcutHintsEnabled, capture.isShortcutHintsEnabled(),
            &SettingsBackend::shortcutHintsEnabledChanged);
    refresh(m_fullScreenCaptureAction, static_cast<int>(capture.fullScreenCaptureAction()),
            &SettingsBackend::fullScreenCaptureActionChanged);

    if (wasMagnifierEnabled != magnifierEnabled()) emit magnifierEnabledChanged();

    auto& pinMgr = PinWindowSettingsManager::instance();
    refresh(m_pinDefaultOpacity, qRound(pinMgr.loadDefaultOpacity() * 100.0),
            &SettingsBackend::pinDefaultOpacityChanged);
    refresh(m_pinOpacityStep, qRound(pinMgr.loadOpacityStep() * 100.0),
            &SettingsBackend::pinOpacityStepChanged);
    refresh(m_pinZoomStep, qRound(pinMgr.loadZoomStep() * 100.0), &SettingsBackend::pinZoomStepChanged);
    refresh(m_pinShowHoverControls, pinMgr.loadShowHoverControls(),
            &SettingsBackend::pinShowHoverControlsChanged);
    refresh(m_pinProtectUnsavedEdits, pinMgr.loadProtectUnsavedEdits(),
            &SettingsBackend::pinProtectUnsavedEditsChanged);
    refresh(m_pinMaxCacheFiles, pinMgr.loadMaxCacheFiles(), &SettingsBackend::pinMaxCacheFilesChanged);

    // Watermark
    auto wmSettings = WatermarkSettingsManager::instance().load();
    refresh(m_watermarkEnabled, wmSettings.enabled, &SettingsBackend::watermarkEnabledChanged);
    refresh(m_watermarkApplyToRecording, wmSettings.applyToRecording,
            &SettingsBackend::watermarkApplyToRecordingChanged);
    refresh(m_watermarkImagePath, wmSettings.imagePath, &SettingsBackend::watermarkImagePathChanged);
    refresh(m_watermarkScale, wmSettings.imageScale, &SettingsBackend::watermarkScaleChanged);
    refresh(m_watermarkOpacity, qRound(wmSettings.opacity * 100.0), &SettingsBackend::watermarkOpacityChanged);
    refresh(m_watermarkMargin, wmSettings.margin, &SettingsBackend::watermarkMarginChanged);
    refresh(m_watermarkPosition, static_cast<int>(wmSettings.position),
            &SettingsBackend::watermarkPositionChanged);

    // Recording
    auto& recMgr = RecordingSettingsManager::instance();
    refresh(m_recordingFrameRate, recMgr.frameRate(), &SettingsBackend::recordingFrameRateChanged);
    refresh(m_recordingOutputFormat, recMgr.outputFormat(), &SettingsBackend::recordingOutputFormatChanged);
    refresh(m_recordingQuality, recMgr.quality(), &SettingsBackend::recordingQualityChanged);
    refreshRecordingMode();
    refresh(m_countdownEnabled, recMgr.countdownEnabled(), &SettingsBackend::countdownEnabledChanged);
    refresh(m_countdownSeconds, recMgr.countdownSeconds(), &SettingsBackend::countdownSecondsChanged);

    // Files
    auto& fileMgr = FileSettingsManager::instance();
    refresh(m_screenshotPath, fileMgr.loadScreenshotPath(), &SettingsBackend::screenshotPathChanged);
    refresh(m_recordingPath, fileMgr.loadRecordingPath(), &SettingsBackend::recordingPathChanged);
    refresh(m_filenameTemplate, fileMgr.loadFilenameTemplate(), &SettingsBackend::filenameTemplateChanged);
    refresh(m_autoSaveScreenshots, fileMgr.loadAutoSaveScreenshots(),
            &SettingsBackend::autoSaveScreenshotsChanged);
    refresh(m_useLastScreenshotSaveLocation, fileMgr.loadUseLastScreenshotSaveLocation(),
            &SettingsBackend::useLastScreenshotSaveLocationChanged);
    refresh(m_autoSaveRecordings, fileMgr.loadAutoSaveRecordings(),
            &SettingsBackend::autoSaveRecordingsChanged);

    // Updates
    auto& updateMgr = UpdateSettingsManager::instance();
    const bool autoCheck = updateMgr.isAutoCheckEnabled();
    const int intervalHours = updateMgr.checkIntervalHours();
    if (!m_refreshingSettings || autoCheck != m_autoCheckUpdates || intervalHours != m_checkFrequencyHours)
        UpdateCoordinator::instance().syncSettings(autoCheck, intervalHours);
    refresh(m_autoCheckUpdates, autoCheck, &SettingsBackend::autoCheckUpdatesChanged);
    refresh(m_checkFrequencyHours, intervalHours, &SettingsBackend::checkFrequencyHoursChanged);

    if (m_ocrLoaded) {
        auto& ocr = OCRSettingsManager::instance();
        ocr.load();
        if (m_ocrSelectedLanguages != ocr.languages()) {
            m_ocrSelectedLanguages = ocr.languages();
            emit ocrSelectedLanguagesChanged();
            emit ocrLanguagesChanged(m_ocrSelectedLanguages);
        }
        refresh(m_ocrBehavior, int(ocr.behavior()), &SettingsBackend::ocrBehaviorChanged);
    }
}

void SettingsBackend::refreshSettings()
{
    if (m_refreshingSettings) return;
    refreshStartOnLogin();
    {
        QScopedValueRollback<bool> refreshing(m_refreshingSettings, true);
        getSettings().sync();
        loadAllSettings();
        // These properties read their managers directly, without a cached value.
        emit toolbarVisibilityChanged();
        emit alignmentAssistChanged();
        emit clipboardImageModeChanged();
        emit postCaptureCardChanged();
        emit postCaptureCopyChanged();
        emit postCaptureSaveChanged();
        emit recordingKeepProjectsChanged();
        emit recordingProjectCleanupDaysChanged();
        emit lastCheckedTextChanged();
    }
    refreshChangedSettings();
}

// ─────────────────────────────────────────────────────────────────────────────
// General property accessors
// ─────────────────────────────────────────────────────────────────────────────

bool SettingsBackend::startOnLogin() const { return m_startOnLogin; }
bool SettingsBackend::startOnLoginBusy() const { return m_startOnLoginBusy; }
bool SettingsBackend::startOnLoginCanChange() const { return m_startOnLoginCanChange; }
QString SettingsBackend::startOnLoginStatusText() const { return m_startOnLoginStatusText; }

void SettingsBackend::refreshStartOnLogin()
{
    if (m_startOnLoginBusy) {
        return;
    }

    m_startOnLoginBusy = true;
    m_startOnLoginCanChange = false;
    m_startOnLoginStatusText = tr("Checking start on login status...");
    emit startOnLoginStateChanged();
    refreshStartOnLoginStatus();
}

void SettingsBackend::setStartOnLogin(bool v)
{
    setStartOnLoginWithSetter(
        v,
        [](bool enabled, StartOnLoginCompletion completion) {
            AutoLaunchManager::setEnabledAsync(enabled, std::move(completion));
        });
}

void SettingsBackend::setStartOnLoginWithSetter(
    bool v,
    const StartOnLoginSetter& setter)
{
    if (!setter || m_startOnLogin == v || m_startOnLoginBusy
        || !m_startOnLoginCanChange) {
        return;
    }

    // Record the accepted intent before the OS can answer with a non-mutable
    // intermediate state such as macOS RequiresApproval.
    AutoLaunchSettingsManager::instance().savePreferredEnabled(v);
    m_startOnLoginBusy = true;
    m_startOnLoginCanChange = false;
    m_startOnLoginStatusText = tr("Updating start on login status...");
    emit startOnLoginStateChanged();

    QPointer<SettingsBackend> safeThis(this);
    QPointer<QCoreApplication> dispatcher(QCoreApplication::instance());
    setter(
        v,
        [safeThis, dispatcher](AutoLaunchStatus status) mutable {
            if (!dispatcher) {
                return;
            }
            QMetaObject::invokeMethod(
                dispatcher.data(),
                [safeThis, status = std::move(status)]() mutable {
                    if (safeThis) {
                        safeThis->applyStartOnLoginStatus(status);
                    }
                },
                Qt::QueuedConnection);
        });
}

void SettingsBackend::refreshStartOnLoginStatus()
{
    QPointer<SettingsBackend> safeThis(this);
    QPointer<QCoreApplication> dispatcher(QCoreApplication::instance());
    AutoLaunchManager::queryStatus(
        [safeThis, dispatcher](AutoLaunchStatus status) mutable {
            if (!dispatcher) {
                return;
            }
            QMetaObject::invokeMethod(
                dispatcher.data(),
                [safeThis, status = std::move(status)]() mutable {
                    if (safeThis) {
                        safeThis->applyStartOnLoginStatus(status);
                    }
                },
                Qt::QueuedConnection);
        });
}

void SettingsBackend::applyStartOnLoginStatus(const AutoLaunchStatus& status)
{
    const bool enabledChanged = m_startOnLogin != status.isEnabled();

    m_startOnLogin = status.isEnabled();
    m_startOnLoginBusy = false;
    m_startOnLoginCanChange = status.canChange();

    if (!status.errorMessage.isEmpty()) {
        m_startOnLoginStatusText = tr("Start on login status error: %1")
                                       .arg(status.errorMessage);
    } else {
        switch (status.state) {
        case AutoLaunchState::Disabled:
        case AutoLaunchState::Enabled:
            m_startOnLoginStatusText.clear();
            break;
        case AutoLaunchState::DisabledByUser:
            m_startOnLoginStatusText =
                tr("Disabled in system startup settings. Re-enable it there.");
            break;
        case AutoLaunchState::DisabledByPolicy:
            m_startOnLoginStatusText = tr("Disabled by your organization.");
            break;
        case AutoLaunchState::EnabledByPolicy:
            m_startOnLoginStatusText = tr("Enabled by your organization.");
            break;
        case AutoLaunchState::Unavailable:
            m_startOnLoginStatusText = tr("Start on login is unavailable for this package.");
            break;
        }
    }

    // Only authoritative mutable states may reconcile the saved intent. User-
    // or policy-managed states can differ from the preference temporarily.
    if (status.canChange() && status.errorMessage.isEmpty()) {
        AutoLaunchSettingsManager::instance().savePreferredEnabled(m_startOnLogin);
    }

    if (enabledChanged) {
        emit startOnLoginChanged();
    }
    emit startOnLoginStateChanged();
}

QString SettingsBackend::language() const { return m_language; }
void SettingsBackend::setLanguage(const QString& v) {
    if (m_language != v) {
        m_language = v;
        LanguageManager::instance().saveLanguage(v);
        emit languageChanged();
    }
}

QVariantList SettingsBackend::availableLanguages() const
{
    QVariantList result;
    const auto langs = LanguageManager::instance().availableLanguages();
    for (const auto& lang : langs) {
        QVariantMap entry;
        entry[QStringLiteral("code")] = lang.code;
        entry[QStringLiteral("text")] = lang.nativeName;
        result.append(entry);
    }
    return result;
}

int SettingsBackend::appTheme() const { return m_appTheme; }
void SettingsBackend::setAppTheme(int v) {
    if (m_appTheme != v) {
        m_appTheme = v;
        ToolbarStyleConfig::saveStyle(static_cast<ToolbarStyleType>(v));
        ThemeManager::instance().refreshTheme();
        emit appThemeChanged();
    }
}

bool SettingsBackend::cliInstalled() const { return m_cliInstalled; }

bool SettingsBackend::isMacOS() const
{
#ifdef Q_OS_MACOS
    return true;
#else
    return false;
#endif
}

// ─────────────────────────────────────────────────────────────────────────────
// macOS Permissions
// ─────────────────────────────────────────────────────────────────────────────

#ifdef Q_OS_MACOS
bool SettingsBackend::hasScreenRecordingPermission() const { return m_hasScreenRecordingPermission; }
bool SettingsBackend::hasAccessibilityPermission() const { return m_hasAccessibilityPermission; }
#endif

// ─────────────────────────────────────────────────────────────────────────────
// Advanced property accessors
// ─────────────────────────────────────────────────────────────────────────────

bool SettingsBackend::magnifierEnabled() const
{
    return m_cursorCompanionStyle ==
        static_cast<int>(CursorCompanionStyle::Magnifier);
}

int SettingsBackend::cursorCompanionStyle() const { return m_cursorCompanionStyle; }

bool SettingsBackend::shortcutHintsEnabled() const { return m_shortcutHintsEnabled; }

void SettingsBackend::setMagnifierEnabled(bool v) {
    setCursorCompanionStyle(
        v ? static_cast<int>(CursorCompanionStyle::Magnifier)
          : static_cast<int>(CursorCompanionStyle::None));
}

void SettingsBackend::setCursorCompanionStyle(int v)
{
    v = qBound(
        static_cast<int>(CursorCompanionStyle::None),
        v,
        static_cast<int>(CursorCompanionStyle::SmartFocus));

    if (m_cursorCompanionStyle == v) {
        return;
    }

    const bool previousMagnifierEnabled = magnifierEnabled();
    m_cursorCompanionStyle = v;
    RegionCaptureSettingsManager::instance().setCursorCompanionStyle(
        cursorCompanionStyleFromUiValue(v));
    emit cursorCompanionStyleChanged();
    if (previousMagnifierEnabled != magnifierEnabled()) {
        emit magnifierEnabledChanged();
    }
}

void SettingsBackend::setShortcutHintsEnabled(bool v) {
    if (m_shortcutHintsEnabled != v) {
        m_shortcutHintsEnabled = v;
        RegionCaptureSettingsManager::instance().setShortcutHintsEnabled(v);
        emit shortcutHintsEnabledChanged();
    }
}

int SettingsBackend::clipboardImageMode() const
{
    return int(FileSettingsManager::instance().clipboardImageMode());
}

void SettingsBackend::setClipboardImageMode(int value)
{
    using Mode = FileSettingsManager::ClipboardImageMode;
    if (value < int(Mode::ImageOnly) || value > int(Mode::FileOnly) || value == clipboardImageMode())
        return;
    FileSettingsManager::instance().setClipboardImageMode(static_cast<Mode>(value));
    emit clipboardImageModeChanged();
}

bool SettingsBackend::postCaptureCard() const
{
    return RegionCaptureSettingsManager::instance().postCaptureCard();
}

void SettingsBackend::setPostCaptureCard(bool enabled)
{
    if (enabled == postCaptureCard())
        return;
    RegionCaptureSettingsManager::instance().setPostCaptureCard(enabled);
    emit postCaptureCardChanged();
}

bool SettingsBackend::postCaptureCopy() const
{
    return RegionCaptureSettingsManager::instance().postCaptureCopy();
}

void SettingsBackend::setPostCaptureCopy(bool enabled)
{
    if (enabled == postCaptureCopy())
        return;
    RegionCaptureSettingsManager::instance().setPostCaptureCopy(enabled);
    emit postCaptureCopyChanged();
}

bool SettingsBackend::postCaptureSave() const
{
    return RegionCaptureSettingsManager::instance().postCaptureSave();
}

void SettingsBackend::setPostCaptureSave(bool enabled)
{
    if (enabled == postCaptureSave())
        return;
    RegionCaptureSettingsManager::instance().setPostCaptureSave(enabled);
    emit postCaptureSaveChanged();
}

int SettingsBackend::fullScreenCaptureAction() const { return m_fullScreenCaptureAction; }

void SettingsBackend::setFullScreenCaptureAction(int v)
{
    using FullScreenCaptureAction = RegionCaptureSettingsManager::FullScreenCaptureAction;
    v = qBound(
        static_cast<int>(FullScreenCaptureAction::CopyToClipboard),
        v,
        static_cast<int>(FullScreenCaptureAction::Edit));

    if (m_fullScreenCaptureAction == v) {
        return;
    }

    m_fullScreenCaptureAction = v;
    RegionCaptureSettingsManager::instance().setFullScreenCaptureAction(
        static_cast<FullScreenCaptureAction>(v));
    emit fullScreenCaptureActionChanged();
}

int SettingsBackend::pinDefaultOpacity() const { return m_pinDefaultOpacity; }
void SettingsBackend::setPinDefaultOpacity(int v) {
    if (m_pinDefaultOpacity != v) {
        m_pinDefaultOpacity = v;
        PinWindowSettingsManager::instance().saveDefaultOpacity(v / 100.0);
        emit pinDefaultOpacityChanged();
    }
}

int SettingsBackend::pinOpacityStep() const { return m_pinOpacityStep; }
void SettingsBackend::setPinOpacityStep(int v) {
    if (m_pinOpacityStep != v) {
        m_pinOpacityStep = v;
        PinWindowSettingsManager::instance().saveOpacityStep(v / 100.0);
        emit pinOpacityStepChanged();
    }
}

int SettingsBackend::pinZoomStep() const { return m_pinZoomStep; }
void SettingsBackend::setPinZoomStep(int v) {
    if (m_pinZoomStep != v) {
        m_pinZoomStep = v;
        PinWindowSettingsManager::instance().saveZoomStep(v / 100.0);
        emit pinZoomStepChanged();
    }
}

bool SettingsBackend::pinShowHoverControls() const { return m_pinShowHoverControls; }
void SettingsBackend::setPinShowHoverControls(bool v) {
    if (m_pinShowHoverControls != v) {
        m_pinShowHoverControls = v;
        PinWindowSettingsManager::instance().saveShowHoverControls(v);
        emit pinShowHoverControlsChanged();
    }
}

bool SettingsBackend::pinProtectUnsavedEdits() const { return m_pinProtectUnsavedEdits; }
void SettingsBackend::setPinProtectUnsavedEdits(bool v) {
    if (m_pinProtectUnsavedEdits != v) {
        m_pinProtectUnsavedEdits = v;
        PinWindowSettingsManager::instance().saveProtectUnsavedEdits(v);
        emit pinProtectUnsavedEditsChanged();
    }
}

int SettingsBackend::pinMaxCacheFiles() const { return m_pinMaxCacheFiles; }
void SettingsBackend::setPinMaxCacheFiles(int v) {
    if (m_pinMaxCacheFiles != v) {
        m_pinMaxCacheFiles = v;
        PinWindowSettingsManager::instance().saveMaxCacheFiles(v);
        emit pinMaxCacheFilesChanged();
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Watermark property accessors
// ─────────────────────────────────────────────────────────────────────────────

bool SettingsBackend::watermarkEnabled() const { return m_watermarkEnabled; }
void SettingsBackend::setWatermarkEnabled(bool v) {
    if (m_watermarkEnabled != v) {
        m_watermarkEnabled = v;
        WatermarkSettingsManager::instance().saveEnabled(v);
        emit watermarkEnabledChanged();
    }
}

bool SettingsBackend::watermarkApplyToRecording() const { return m_watermarkApplyToRecording; }
void SettingsBackend::setWatermarkApplyToRecording(bool v) {
    if (m_watermarkApplyToRecording != v) {
        m_watermarkApplyToRecording = v;
        WatermarkSettingsManager::instance().saveApplyToRecording(v);
        emit watermarkApplyToRecordingChanged();
    }
}

QString SettingsBackend::watermarkImagePath() const { return m_watermarkImagePath; }
void SettingsBackend::setWatermarkImagePath(const QString& v) {
    if (m_watermarkImagePath != v) {
        m_watermarkImagePath = v;
        WatermarkSettingsManager::instance().saveImagePath(v);
        emit watermarkImagePathChanged();
    }
}

int SettingsBackend::watermarkScale() const { return m_watermarkScale; }
void SettingsBackend::setWatermarkScale(int v) {
    if (m_watermarkScale != v) {
        m_watermarkScale = v;
        WatermarkSettingsManager::instance().saveImageScale(v);
        emit watermarkScaleChanged();
    }
}

int SettingsBackend::watermarkOpacity() const { return m_watermarkOpacity; }
void SettingsBackend::setWatermarkOpacity(int v) {
    if (m_watermarkOpacity != v) {
        m_watermarkOpacity = v;
        WatermarkSettingsManager::instance().saveOpacity(v / 100.0);
        emit watermarkOpacityChanged();
    }
}

int SettingsBackend::watermarkMargin() const { return m_watermarkMargin; }
void SettingsBackend::setWatermarkMargin(int v) {
    if (m_watermarkMargin != v) {
        m_watermarkMargin = v;
        WatermarkSettingsManager::instance().saveMargin(v);
        emit watermarkMarginChanged();
    }
}

int SettingsBackend::watermarkPosition() const { return m_watermarkPosition; }
void SettingsBackend::setWatermarkPosition(int v) {
    if (m_watermarkPosition != v) {
        m_watermarkPosition = v;
        WatermarkSettingsManager::instance().savePosition(
            static_cast<WatermarkSettingsManager::Position>(v));
        emit watermarkPositionChanged();
    }
}

QString SettingsBackend::watermarkPreviewUrl() const
{
    if (m_watermarkImagePath.isEmpty())
        return {};
    return QUrl::fromLocalFile(m_watermarkImagePath).toString();
}

// ─────────────────────────────────────────────────────────────────────────────
// Recording property accessors
// ─────────────────────────────────────────────────────────────────────────────

int SettingsBackend::recordingFrameRate() const { return m_recordingFrameRate; }
void SettingsBackend::setRecordingFrameRate(int v) {
    if (m_recordingFrameRate != v) {
        m_recordingFrameRate = v;
        RecordingSettingsManager::instance().setFrameRate(v);
        emit recordingFrameRateChanged();
    }
}

int SettingsBackend::recordingOutputFormat() const { return recordingDirectMp4Only() ? 0 : m_recordingOutputFormat; }
void SettingsBackend::setRecordingOutputFormat(int v) {
    if (recordingDirectMp4Only()) return;
    v = qBound(0, v, 2);
    if (m_recordingOutputFormat == v)
        return;

    m_recordingOutputFormat = v;
    RecordingSettingsManager::instance().setOutputFormat(v);
    emit recordingOutputFormatChanged();
}

int SettingsBackend::recordingQuality() const { return m_recordingQuality; }
void SettingsBackend::setRecordingQuality(int v) {
    if (m_recordingQuality != v) {
        m_recordingQuality = v;
        RecordingSettingsManager::instance().setQuality(v);
        emit recordingQualityChanged();
    }
}

int SettingsBackend::recordingKeyMode() const
{
    return recordingKeysSupported() ? RecordingSettingsManager::instance().keyRecordingMode() : 0;
}

void SettingsBackend::setRecordingKeyMode(int mode)
{
    if (!recordingKeysSupported() || recordingKeyMode() == mode) return;
    RecordingSettingsManager::instance().setKeyRecordingMode(mode);
    emit recordingKeyModeChanged();
}

bool SettingsBackend::recordingKeysSupported() const
{
    return SnapTray::keyRecordingSupported();
}

bool SettingsBackend::recordingPreselectArea() const
{
    return RecordingSettingsManager::instance().preselectArea();
}

bool SettingsBackend::recordingAutoZoomOnOpen() const
{
    return RecordingSettingsManager::instance().autoZoomOnOpen();
}

void SettingsBackend::setRecordingPreselectArea(bool value)
{
    if (recordingPreselectArea() == value) return;
    RecordingSettingsManager::instance().setPreselectArea(value);
    emit recordingPreselectAreaChanged();
}

void SettingsBackend::setRecordingAutoZoomOnOpen(bool value)
{
    if (recordingAutoZoomOnOpen() == value) return;
    RecordingSettingsManager::instance().setAutoZoomOnOpen(value);
    emit recordingAutoZoomOnOpenChanged();
}

int SettingsBackend::recordingQuickSaveAction() const
{
    return RecordingSettingsManager::instance().quickSaveAction();
}

void SettingsBackend::setRecordingQuickSaveAction(int action)
{
    if (recordingQuickSaveAction() == action) return;
    RecordingSettingsManager::instance().setQuickSaveAction(action);
    emit recordingQuickSaveActionChanged();
}

void SettingsBackend::refreshRecordingMode()
{
    const bool showPreview = RecordingSettingsManager::instance().showPreview();
    if (m_recordingShowPreview != showPreview) {
        m_recordingShowPreview = showPreview;
        emit recordingShowPreviewChanged();
    }
    const auto& settings = RecordingSettingsManager::instance();
    const auto refresh = [](auto& cached, const auto& current, auto notify) {
        if (cached != current) {
            cached = current;
            notify();
        }
    };
    refresh(m_recordingAudioEnabled, settings.audioEnabled(), [this] { emit recordingAudioEnabledChanged(); });
    refresh(m_recordingAudioSource, settings.audioSource(), [this] { emit recordingAudioSourceChanged(); });
    refresh(m_recordingAudioDevice, settings.audioDevice(), [this] {
        emit recordingAudioDeviceChanged();
        emit recordingAudioDevicesChanged();
    });
    refresh(m_recordingShowSetup, settings.showSetupBeforeRecording(), [this] { emit recordingShowSetupChanged(); });
    emit recordingQuickSaveActionChanged();
    emit recordingPreselectAreaChanged();
    emit recordingAutoZoomOnOpenChanged();
    emit recordingKeyModeChanged();
}

bool SettingsBackend::recordingKeepProjects() const
{
    return RecordingSettingsManager::instance().keepProjects();
}

void SettingsBackend::setRecordingKeepProjects(bool value)
{
    if (recordingKeepProjects() == value) return;
    RecordingSettingsManager::instance().setKeepProjects(value);
    emit recordingKeepProjectsChanged();
}

int SettingsBackend::recordingProjectCleanupDays() const
{
    return RecordingSettingsManager::instance().projectCleanupDays();
}

void SettingsBackend::setRecordingProjectCleanupDays(int days)
{
    if (recordingProjectCleanupDays() == days) return;
    RecordingSettingsManager::instance().setProjectCleanupDays(days);
    emit recordingProjectCleanupDaysChanged();
}

void SettingsBackend::setRecordingShowSetup(bool v) {
    if (m_recordingShowSetup == v)
        return;
    m_recordingShowSetup = v;
    RecordingSettingsManager::instance().setShowSetupBeforeRecording(v);
    emit recordingShowSetupChanged();
}

bool SettingsBackend::recordingShowPreview() const { return !recordingDirectMp4Only() && m_recordingShowPreview; }
void SettingsBackend::setRecordingShowPreview(bool v) {
    if (recordingDirectMp4Only()) return;
    if (m_recordingShowPreview == v)
        return;

    m_recordingShowPreview = v;
    RecordingSettingsManager::instance().setShowPreview(v);
    emit recordingShowPreviewChanged();
}

bool SettingsBackend::recordingAudioEnabled() const { return !recordingDirectMp4Only() && m_recordingAudioEnabled; }
void SettingsBackend::setRecordingAudioEnabled(bool v) {
    if (recordingDirectMp4Only()) return;
    if (m_recordingAudioEnabled != v) {
        m_recordingAudioEnabled = v;
        RecordingSettingsManager::instance().setAudioEnabled(v);
        emit recordingAudioEnabledChanged();
    }
}

int SettingsBackend::recordingAudioSource() const { return m_recordingAudioSource; }
void SettingsBackend::setRecordingAudioSource(int v) {
    v = qBound(0, v, 2);
    if (m_recordingAudioSource != v) {
        m_recordingAudioSource = v;
        RecordingSettingsManager::instance().setAudioSource(v);
        emit recordingAudioSourceChanged();
    }
}

QString SettingsBackend::recordingAudioDevice() const { return m_recordingAudioDevice; }
void SettingsBackend::setRecordingAudioDevice(const QString& v) {
    if (m_recordingAudioDevice != v) {
        m_recordingAudioDevice = v;
        RecordingSettingsManager::instance().setAudioDevice(m_recordingAudioDevice);
        emit recordingAudioDeviceChanged();
        emit recordingAudioDevicesChanged();
    }
}

bool SettingsBackend::recordingAudioDevicesLoading() const
{
    return m_recordingAudioDevicesLoading;
}

bool SettingsBackend::recordingAudioDevicesLoaded() const
{
    return m_recordingAudioDevicesLoaded;
}

QVariantList SettingsBackend::recordingAudioDevices() const
{
    QVariantList items = m_recordingAudioDeviceItems;
    if (m_recordingAudioDevicesLoaded && !m_recordingAudioDevice.isEmpty()
        && !hasRecordingAudioDevice(m_recordingAudioDevice)) {
        items.append(QVariantMap{
            {QStringLiteral("text"), QCoreApplication::translate("SnapTray::ScreenPickerViewModel", "Not connected: %1").arg(m_recordingAudioDevice)},
            {QStringLiteral("value"), m_recordingAudioDevice},
            {QStringLiteral("missing"), true},
        });
    }
    return items;
}

bool SettingsBackend::countdownEnabled() const { return m_countdownEnabled; }
void SettingsBackend::setCountdownEnabled(bool v) {
    if (m_countdownEnabled != v) {
        m_countdownEnabled = v;
        RecordingSettingsManager::instance().setCountdownEnabled(v);
        emit countdownEnabledChanged();
    }
}

int SettingsBackend::countdownSeconds() const { return m_countdownSeconds; }
void SettingsBackend::setCountdownSeconds(int v) {
    if (m_countdownSeconds != v) {
        m_countdownSeconds = v;
        RecordingSettingsManager::instance().setCountdownSeconds(v);
        emit countdownSecondsChanged();
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Files property accessors
// ─────────────────────────────────────────────────────────────────────────────

QString SettingsBackend::screenshotPath() const { return m_screenshotPath; }
void SettingsBackend::setScreenshotPath(const QString& v) {
    if (m_screenshotPath != v) {
        m_screenshotPath = v;
        FileSettingsManager::instance().saveScreenshotPath(v);
        emit screenshotPathChanged();
    }
}

QString SettingsBackend::recordingPath() const { return m_recordingPath; }
void SettingsBackend::setRecordingPath(const QString& v) {
    if (m_recordingPath != v) {
        m_recordingPath = v;
        FileSettingsManager::instance().saveRecordingPath(v);
        emit recordingPathChanged();
    }
}

QString SettingsBackend::filenameTemplate() const { return m_filenameTemplate; }
void SettingsBackend::setFilenameTemplate(const QString& v) {
    if (m_filenameTemplate != v) {
        m_filenameTemplate = v;
        FileSettingsManager::instance().saveFilenameTemplate(v);
        emit filenameTemplateChanged();
    }
}

QString SettingsBackend::filenamePreview() const
{
    return computeFilenamePreview();
}

bool SettingsBackend::filenameUsesFallback() const
{
    bool fallback = false;
    computeFilenamePreview(&fallback);
    return fallback;
}

bool SettingsBackend::autoSaveScreenshots() const { return m_autoSaveScreenshots; }
void SettingsBackend::setAutoSaveScreenshots(bool v) {
    if (m_autoSaveScreenshots != v) {
        m_autoSaveScreenshots = v;
        FileSettingsManager::instance().saveAutoSaveScreenshots(v);
        emit autoSaveScreenshotsChanged();
    }
}

bool SettingsBackend::useLastScreenshotSaveLocation() const
{
    return m_useLastScreenshotSaveLocation;
}

void SettingsBackend::setUseLastScreenshotSaveLocation(bool v)
{
    if (m_useLastScreenshotSaveLocation == v) {
        return;
    }

    m_useLastScreenshotSaveLocation = v;
    FileSettingsManager::instance().saveUseLastScreenshotSaveLocation(v);
    emit useLastScreenshotSaveLocationChanged();
}

bool SettingsBackend::autoSaveRecordings() const { return m_autoSaveRecordings; }
void SettingsBackend::setAutoSaveRecordings(bool v) {
    if (m_autoSaveRecordings != v) {
        m_autoSaveRecordings = v;
        FileSettingsManager::instance().saveAutoSaveRecordings(v);
        emit autoSaveRecordingsChanged();
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Updates property accessors
// ─────────────────────────────────────────────────────────────────────────────

QString SettingsBackend::currentVersion() const
{
    return QString::fromLatin1(SNAPTRAY_VERSION);
}

bool SettingsBackend::autoCheckUpdates() const { return m_autoCheckUpdates; }
void SettingsBackend::setAutoCheckUpdates(bool v) {
    if (m_autoCheckUpdates != v) {
        m_autoCheckUpdates = v;
        UpdateSettingsManager::instance().setAutoCheckEnabled(v);
        UpdateCoordinator::instance().syncSettings(m_autoCheckUpdates, m_checkFrequencyHours);
        emit autoCheckUpdatesChanged();
    }
}

int SettingsBackend::checkFrequencyHours() const { return m_checkFrequencyHours; }
void SettingsBackend::setCheckFrequencyHours(int v) {
    if (m_checkFrequencyHours != v) {
        m_checkFrequencyHours = v;
        UpdateSettingsManager::instance().setCheckIntervalHours(v);
        UpdateCoordinator::instance().syncSettings(m_autoCheckUpdates, m_checkFrequencyHours);
        emit checkFrequencyHoursChanged();
    }
}

QString SettingsBackend::lastCheckedText() const
{
    const QDateTime lastCheck = UpdateCoordinator::instance().lastCheckTime();
    if (!lastCheck.isValid())
        return tr("Never");
    return QLocale().toString(lastCheck, QLocale::ShortFormat);
}

bool SettingsBackend::isCheckingForUpdates() const { return m_isCheckingForUpdates || UpdateCoordinator::instance().isBusy(); }

bool SettingsBackend::updatesExternallyManaged() const
{
    return UpdateCoordinator::instance().isExternallyManaged();
}

QString SettingsBackend::updateChannelLabel() const
{
    return UpdateCoordinator::instance().updateChannelLabel();
}

QString SettingsBackend::updateStatusMessage() const
{
    return UpdateCoordinator::instance().managementMessage();
}

// ─────────────────────────────────────────────────────────────────────────────
// About property accessors
// ─────────────────────────────────────────────────────────────────────────────

QString SettingsBackend::appName() const
{
    return QString::fromLatin1(SnapTray::kApplicationName);
}

QString SettingsBackend::appVersion() const
{
    return QString::fromLatin1(SNAPTRAY_VERSION);
}

bool SettingsBackend::recordingSupported() const
{
    return PlatformFeatures::instance().capabilities().supportsRecording;
}

bool SettingsBackend::recordingDirectMp4Only() const
{
    return PlatformFeatures::instance().capabilities().recordingDirectMp4Only;
}

namespace {
QPointer<QObject>& registeredDeviceSync()
{
    static QPointer<QObject> controller;
    return controller;
}
} // namespace

QObject* SettingsBackend::deviceSync() const
{
    return registeredDeviceSync().data();
}

void SettingsBackend::registerDeviceSync(QObject* controller)
{
    registeredDeviceSync() = controller;
}

bool SettingsBackend::ocrSettingsVisible() const
{
    return PlatformFeatures::instance().capabilities().supportsOCR;
}

bool SettingsBackend::ocrSupported() const
{
    return PlatformFeatures::instance().capabilities().supportsOCR
        && PlatformFeatures::instance().isOCRAvailable();
}

bool SettingsBackend::ocrLoading() const
{
    return m_ocrLoading;
}

bool SettingsBackend::ocrAvailableLanguagesLoaded() const
{
    return !ocrSupported() || m_ocrAvailableLanguagesLoaded;
}

// ─────────────────────────────────────────────────────────────────────────────
// CLI
// ─────────────────────────────────────────────────────────────────────────────

void SettingsBackend::installCLI()
{
    changeCLIInstallation(true, [] { return PlatformFeatures::instance().installCLI(); });
}

void SettingsBackend::uninstallCLI()
{
    changeCLIInstallation(false, [] { return PlatformFeatures::instance().uninstallCLI(); });
}

void SettingsBackend::changeCLIInstallation(bool installed, const std::function<bool()>& operation)
{
    const bool success = operation();
    if (success && m_cliInstalled != installed) {
        m_cliInstalled = installed;
        emit cliInstalledChanged();
    }
    emit cliOperationFinished(success, success ? QString() : installed
        ? tr("Could not install the CLI. Check permissions and try again.")
        : tr("Could not uninstall the CLI. Check permissions and try again."));
}

// ─────────────────────────────────────────────────────────────────────────────
// macOS Permissions
// ─────────────────────────────────────────────────────────────────────────────

#ifdef Q_OS_MACOS
void SettingsBackend::openScreenRecordingSettings()
{
    PlatformFeatures::openScreenRecordingSettings();
}

void SettingsBackend::openAccessibilitySettings()
{
    PlatformFeatures::openAccessibilitySettings();
}

void SettingsBackend::refreshPermissions()
{
    if (m_checkingScreenPermission) return;
    m_hasAccessibilityPermission = PlatformFeatures::hasAccessibilityPermission();
    m_checkingScreenPermission = true;
    m_screenPermissionTimedOut = false;
    auto* probe = new QFutureWatcher<std::optional<bool>>(this);
    connect(probe, &QFutureWatcher<std::optional<bool>>::finished, this, [this, probe] {
        const auto granted = probe->result();
        probe->deleteLater();
        m_checkingScreenPermission = false;
        m_screenPermissionTimedOut = !granted.has_value();
        if (granted) m_hasScreenRecordingPermission = *granted;
        emit permissionsChanged();
    });
    probe->setFuture(QtConcurrent::run(&PlatformFeatures::screenRecordingPermission));
    emit permissionsChanged();
}
#endif

// ─────────────────────────────────────────────────────────────────────────────
// Browse dialogs
// ─────────────────────────────────────────────────────────────────────────────

void SettingsBackend::browseScreenshotPath()
{
    const QString dir = QFileDialog::getExistingDirectory(
        nullptr, tr("Select Screenshot Folder"), m_screenshotPath);
    if (!dir.isEmpty())
        setScreenshotPath(dir);
}

void SettingsBackend::browseRecordingPath()
{
    const QString dir = QFileDialog::getExistingDirectory(
        nullptr, tr("Select Recording Folder"), m_recordingPath);
    if (!dir.isEmpty())
        setRecordingPath(dir);
}

void SettingsBackend::browseWatermarkImage()
{
    const QString file = QFileDialog::getOpenFileName(
        nullptr, tr("Select Watermark Image"), m_watermarkImagePath,
        tr("Images (*.png *.jpg *.jpeg *.bmp *.svg)"));
    if (!file.isEmpty())
        setWatermarkImagePath(file);
}

// ─────────────────────────────────────────────────────────────────────────────
// Update checking
// ─────────────────────────────────────────────────────────────────────────────

void SettingsBackend::checkForUpdates()
{
    if (m_isCheckingForUpdates)
        return;

    m_isCheckingForUpdates = true;
    emit isCheckingForUpdatesChanged();

    const UpdateCheckResult result = UpdateCoordinator::instance().checkForUpdatesInteractive();

    m_isCheckingForUpdates = false;
    emit isCheckingForUpdatesChanged();

    if (result.isStarted()) {
        return;
    }

    if (result.status == UpdateCheckResult::Status::Unavailable) {
        emit updateCheckUnavailable(result.message);
        return;
    }

    emit updateCheckFailed(result.message);
}

// ─────────────────────────────────────────────────────────────────────────────
// OCR
// ─────────────────────────────────────────────────────────────────────────────

void SettingsBackend::loadOcrLanguages()
{
    ensureOcrSettingsLoaded();

    if (!ocrSupported() || m_ocrAvailableLanguagesLoaded || m_ocrLoading)
        return;

    if (!m_ocrLanguageWatcher) {
        m_ocrLanguageWatcher = new QFutureWatcher<OCRLanguageQueryResult>(this);
        connect(m_ocrLanguageWatcher, &QFutureWatcher<OCRLanguageQueryResult>::finished,
                this, [this]() {
            const OCRLanguageQueryResult queryResult = m_ocrLanguageWatcher->result();
            const auto& languages = queryResult.languages;
            m_ocrAvailableLanguageItems.clear();
            m_ocrDisplayNamesByCode.clear();

            for (const auto& lang : languages) {
                QVariantMap entry;
                entry[QStringLiteral("code")] = lang.code;
                entry[QStringLiteral("displayName")] = lang.nativeName;
                m_ocrAvailableLanguageItems.append(entry);
                m_ocrDisplayNamesByCode.insert(lang.code, lang.nativeName);
            }

            const bool loadedChanged = !m_ocrAvailableLanguagesLoaded;
            // A completed query, even an unsuccessful one, should unblock the
            // page so the user sees the empty/fallback state instead of an
            // infinite loading spinner.
            m_ocrAvailableLanguagesLoaded = true;
            m_ocrLoading = false;
            emit ocrLoadingChanged();
            if (loadedChanged)
                emit ocrAvailableLanguagesLoadedChanged();
            emit ocrAvailableLanguagesChanged();
            emit ocrSelectedLanguagesChanged();
        });
    }

    m_ocrLoading = true;
    emit ocrLoadingChanged();
    m_ocrLanguageWatcher->setFuture(QtConcurrent::run([]() {
        return OCRManager::queryAvailableLanguages();
    }));
}

void SettingsBackend::loadRecordingAudioDevices()
{
    if (m_recordingAudioDevicesLoading)
        return;

    if (!m_recordingAudioDevicesWatcher) {
        m_recordingAudioDevicesWatcher = new QFutureWatcher<QVariantList>(this);
        connect(m_recordingAudioDevicesWatcher, &QFutureWatcher<QVariantList>::finished,
                this, [this]() {
            m_recordingAudioDeviceItems = m_recordingAudioDevicesWatcher->result();

            const bool loadedChanged = !m_recordingAudioDevicesLoaded;
            m_recordingAudioDevicesLoaded = true;
            m_recordingAudioDevicesLoading = false;
            const bool deviceChanged = normalizeRecordingAudioSettings();
            if (deviceChanged) {
                RecordingSettingsManager::instance().setAudioDevice(m_recordingAudioDevice);
            }
            emit recordingAudioDevicesLoadingChanged();
            if (loadedChanged)
                emit recordingAudioDevicesLoadedChanged();
            emit recordingAudioDevicesChanged();
        });
    }

    m_recordingAudioDevicesLoading = true;
    emit recordingAudioDevicesLoadingChanged();
    m_recordingAudioDevicesWatcher->setFuture(QtConcurrent::run([]() {
        return queryRecordingAudioDevices();
    }));
}

QVariantList SettingsBackend::ocrAvailableLanguages() const
{
    return m_ocrAvailableLanguageItems;
}

QVariantList SettingsBackend::ocrSelectedLanguages() const
{
    QVariantList result;
    if (!ocrSupported())
        return result;

    for (const auto& code : m_ocrSelectedLanguages) {
        QVariantMap entry;
        entry[QStringLiteral("code")] = code;
        entry[QStringLiteral("displayName")] = ocrDisplayNameForCode(code);
        result.append(entry);
    }
    return result;
}

void SettingsBackend::addOcrLanguage(const QString& code)
{
    ensureOcrSettingsLoaded();
    if (!m_ocrSelectedLanguages.contains(code)) {
        m_ocrSelectedLanguages.append(code);
        persistOcrSettings();
        emit ocrSelectedLanguagesChanged();
        emit ocrLanguagesChanged(m_ocrSelectedLanguages);
    }
}

void SettingsBackend::removeOcrLanguage(const QString& code)
{
    ensureOcrSettingsLoaded();
    if (m_ocrSelectedLanguages.removeAll(code) > 0) {
        persistOcrSettings();
        emit ocrSelectedLanguagesChanged();
        emit ocrLanguagesChanged(m_ocrSelectedLanguages);
    }
}

void SettingsBackend::moveOcrLanguage(int from, int to)
{
    ensureOcrSettingsLoaded();
    if (from < 0 || from >= m_ocrSelectedLanguages.size()
        || to < 0 || to >= m_ocrSelectedLanguages.size()
        || from == to)
        return;
    m_ocrSelectedLanguages.move(from, to);
    persistOcrSettings();
    emit ocrSelectedLanguagesChanged();
    emit ocrLanguagesChanged(m_ocrSelectedLanguages);
}

int SettingsBackend::ocrBehavior() const { return m_ocrBehavior; }

void SettingsBackend::setOcrBehavior(int behavior)
{
    ensureOcrSettingsLoaded();
    if (m_ocrBehavior == behavior)
        return;

    m_ocrBehavior = behavior;
    persistOcrSettings();
    emit ocrBehaviorChanged();
}

// ─────────────────────────────────────────────────────────────────────────────
// Hotkeys
// ─────────────────────────────────────────────────────────────────────────────

QVariantList SettingsBackend::hotkeyCategories() const
{
    QVariantList result;
    static const HotkeyCategory categories[] = {
        HotkeyCategory::Capture,
        HotkeyCategory::Canvas,
        HotkeyCategory::Clipboard,
        HotkeyCategory::Pin,
        HotkeyCategory::Recording,
    };
    for (auto cat : categories) {
        if (cat == HotkeyCategory::Recording && !recordingSupported()) {
            continue;
        }

        QVariantMap entry;
        entry[QStringLiteral("category")] = static_cast<int>(cat);
        entry[QStringLiteral("name")] = getCategoryDisplayName(cat);
        result.append(entry);
    }
    return result;
}

QVariantList SettingsBackend::hotkeysForCategory(int category) const
{
    QVariantList result;
    auto& mgr = HotkeyManager::instance();
    const auto configs = mgr.getConfigsByCategory(static_cast<HotkeyCategory>(category));
    for (const auto& config : configs) {
        // Without OCR the row is not offered, but a shortcut saved earlier
        // stays listed so it can still be cleared.
        if (config.action == HotkeyAction::QuickOCR && !ocrSupported()
            && config.keySequence.isEmpty()) {
            continue;
        }
        QVariantMap entry;
        entry[QStringLiteral("action")] = static_cast<int>(config.action);
        entry[QStringLiteral("name")] = config.displayName;
        entry[QStringLiteral("keySequence")] = HotkeyManager::formatKeySequence(config.keySequence);
        entry[QStringLiteral("status")] = static_cast<int>(config.status);
        result.append(entry);
    }
    return result;
}

void SettingsBackend::editHotkey(int action)
{
    auto& mgr = HotkeyManager::instance();
    auto config = mgr.getConfig(static_cast<HotkeyAction>(action));

    TypeHotkeyDialog dialog;
    dialog.setActionName(config.displayName);
    dialog.setInitialKeySequence(config.keySequence);

    mgr.suspendRegistration();
    const int dialogResult = dialog.exec();
    mgr.resumeRegistration();
    if (dialogResult != QDialog::Accepted) emit hotkeysChanged();

    if (dialogResult == QDialog::Accepted) {
        const auto hotkeyAction = static_cast<HotkeyAction>(action);
        const bool updated = mgr.updateHotkey(hotkeyAction, dialog.keySequence());
        emit hotkeysChanged();
        if (!updated) {
            showHotkeyRegistrationWarning(mgr, hotkeyAction);
        }
    }
}

void SettingsBackend::clearHotkey(int action)
{
    auto& mgr = HotkeyManager::instance();
    mgr.updateHotkey(static_cast<HotkeyAction>(action), QString());
    emit hotkeysChanged();
}

void SettingsBackend::resetHotkey(int action)
{
    auto& mgr = HotkeyManager::instance();
    const auto hotkeyAction = static_cast<HotkeyAction>(action);
    const bool reset = mgr.resetToDefault(hotkeyAction);
    emit hotkeysChanged();
    if (!reset) {
        showHotkeyRegistrationWarning(mgr, hotkeyAction);
    }
}

void SettingsBackend::restoreAllHotkeys()
{
    const QStringList failedHotkeys = HotkeyManager::instance().resetAllToDefaults();
    emit hotkeysChanged();
    showRestoreAllHotkeyWarning(failedHotkeys);
}

// ─────────────────────────────────────────────────────────────────────────────
// Audio devices
// ─────────────────────────────────────────────────────────────────────────────

QVariantList SettingsBackend::audioDevices() const
{
    return m_recordingAudioDeviceItems;
}

// ─────────────────────────────────────────────────────────────────────────────
// Helpers
// ─────────────────────────────────────────────────────────────────────────────

bool SettingsBackend::normalizeRecordingAudioSettings()
{
    QString normalized = m_recordingAudioDevice;
    if (!normalized.isEmpty()) {
        const QString canonical = normalizeRecordingAudioInputDeviceId(normalized);
        if (!canonical.isEmpty()) {
            normalized = canonical;
        }
    }

    if (m_recordingAudioDevice == normalized) {
        return false;
    }

    m_recordingAudioDevice = normalized;
    emit recordingAudioDeviceChanged();
    return true;
}

bool SettingsBackend::hasRecordingAudioDevice(const QString& deviceId) const
{
    for (const auto& deviceValue : m_recordingAudioDeviceItems) {
        const QVariantMap device = deviceValue.toMap();
        if (device.value(QStringLiteral("value")).toString() == deviceId) {
            return true;
        }
    }

    return false;
}

QString SettingsBackend::computeFilenamePreview(bool* usedFallback) const
{
    FilenameTemplateEngine::Context ctx;
    ctx.type = QStringLiteral("Screenshot");
    ctx.prefix = FileSettingsManager::instance().loadFilenamePrefix();
    ctx.dateFormat = FileSettingsManager::instance().loadDateFormat();
    ctx.ext = QStringLiteral("png");
    ctx.width = 1920;
    ctx.height = 1080;

    auto result = FilenameTemplateEngine::renderFilename(m_filenameTemplate, ctx);
    if (usedFallback)
        *usedFallback = result.usedFallback;
    return result.filename;
}

void SettingsBackend::ensureOcrSettingsLoaded()
{
    if (m_ocrLoaded)
        return;

    auto& ocrMgr = OCRSettingsManager::instance();
    ocrMgr.load();
    m_ocrSelectedLanguages = ocrMgr.languages();
    m_ocrBehavior = static_cast<int>(ocrMgr.behavior());
    m_ocrLoaded = true;
    emit ocrSelectedLanguagesChanged();
    emit ocrBehaviorChanged();
}

void SettingsBackend::persistOcrSettings()
{
    auto& ocrMgr = OCRSettingsManager::instance();
    ocrMgr.setLanguages(m_ocrSelectedLanguages);
    ocrMgr.setBehavior(static_cast<OCRBehavior>(m_ocrBehavior));
    ocrMgr.save();
    m_ocrSelectedLanguages = ocrMgr.languages();
    m_ocrBehavior = static_cast<int>(ocrMgr.behavior());
}

QString SettingsBackend::ocrDisplayNameForCode(const QString& code) const
{
    const auto it = m_ocrDisplayNamesByCode.constFind(code);
    if (it != m_ocrDisplayNamesByCode.cend())
        return it.value();

    return code;
}

bool SettingsBackend::alignmentAssist() const
{
    return AnnotationSettingsManager::instance().loadAlignmentAssist();
}
void SettingsBackend::setAlignmentAssist(bool enabled)
{
    if (alignmentAssist() == enabled) return;
    AnnotationSettingsManager::instance().saveAlignmentAssist(enabled);
    emit alignmentAssistChanged();
}
} // namespace SnapTray
