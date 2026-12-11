#pragma once

#include "detection/SensitiveCategory.h"
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include <functional>

class tst_SettingsBackend;
struct AutoLaunchStatus;
template<typename T>
class QFutureWatcher;
struct OCRLanguageInfo;
struct OCRLanguageQueryResult;

namespace SnapTray {

struct HotkeyConfig;

class SettingsBackend : public QObject
{
    Q_OBJECT

    // ──── General ────
    // Per-setting reset (#227): keys are property names; see kResettableSettings.
    Q_PROPERTY(QStringList changedSettings READ changedSettings NOTIFY changedSettingsChanged)
    Q_PROPERTY(bool alignmentAssist READ alignmentAssist WRITE setAlignmentAssist NOTIFY alignmentAssistChanged)
    Q_PROPERTY(bool startOnLogin READ startOnLogin WRITE setStartOnLogin NOTIFY startOnLoginChanged)
    Q_PROPERTY(bool startOnLoginBusy READ startOnLoginBusy NOTIFY startOnLoginStateChanged)
    Q_PROPERTY(bool startOnLoginCanChange READ startOnLoginCanChange NOTIFY startOnLoginStateChanged)
    Q_PROPERTY(QString startOnLoginStatusText READ startOnLoginStatusText NOTIFY startOnLoginStateChanged)
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
    Q_PROPERTY(QVariantList availableLanguages READ availableLanguages CONSTANT)
    Q_PROPERTY(int appTheme READ appTheme WRITE setAppTheme NOTIFY appThemeChanged)
    Q_PROPERTY(bool cliInstalled READ cliInstalled NOTIFY cliInstalledChanged)
    Q_PROPERTY(bool isMacOS READ isMacOS CONSTANT)
    Q_PROPERTY(bool recordingSupported READ recordingSupported CONSTANT)
    Q_PROPERTY(bool recordingDirectMp4Only READ recordingDirectMp4Only CONSTANT)
    Q_PROPERTY(bool ocrSettingsVisible READ ocrSettingsVisible CONSTANT)

#ifdef Q_OS_MACOS
    // ──── macOS Permissions ────
    Q_PROPERTY(bool hasScreenRecordingPermission READ hasScreenRecordingPermission NOTIFY permissionsChanged)
    Q_PROPERTY(bool hasAccessibilityPermission READ hasAccessibilityPermission NOTIFY permissionsChanged)
#endif

    // ──── Advanced ────
    Q_PROPERTY(bool magnifierEnabled READ magnifierEnabled WRITE setMagnifierEnabled NOTIFY magnifierEnabledChanged)
    Q_PROPERTY(int cursorCompanionStyle READ cursorCompanionStyle WRITE setCursorCompanionStyle NOTIFY cursorCompanionStyleChanged)
    Q_PROPERTY(bool shortcutHintsEnabled READ shortcutHintsEnabled WRITE setShortcutHintsEnabled NOTIFY shortcutHintsEnabledChanged)
    Q_PROPERTY(int clipboardImageMode READ clipboardImageMode WRITE setClipboardImageMode NOTIFY clipboardImageModeChanged)
    Q_PROPERTY(bool postCaptureCard READ postCaptureCard WRITE setPostCaptureCard NOTIFY postCaptureCardChanged)
    Q_PROPERTY(bool postCaptureCopy READ postCaptureCopy WRITE setPostCaptureCopy NOTIFY postCaptureCopyChanged)
    Q_PROPERTY(bool postCaptureSave READ postCaptureSave WRITE setPostCaptureSave NOTIFY postCaptureSaveChanged)
    Q_PROPERTY(int fullScreenCaptureAction READ fullScreenCaptureAction WRITE setFullScreenCaptureAction NOTIFY fullScreenCaptureActionChanged)
    Q_PROPERTY(bool blurEmail READ blurEmail WRITE setBlurEmail NOTIFY sensitiveCategoriesChanged)
    Q_PROPERTY(bool blurUrl READ blurUrl WRITE setBlurUrl NOTIFY sensitiveCategoriesChanged)
    Q_PROPERTY(bool blurIpv4 READ blurIpv4 WRITE setBlurIpv4 NOTIFY sensitiveCategoriesChanged)
    Q_PROPERTY(bool blurPhone READ blurPhone WRITE setBlurPhone NOTIFY sensitiveCategoriesChanged)
    Q_PROPERTY(bool blurCard READ blurCard WRITE setBlurCard NOTIFY sensitiveCategoriesChanged)
    Q_PROPERTY(int blurIntensity READ blurIntensity WRITE setBlurIntensity NOTIFY blurIntensityChanged)
    Q_PROPERTY(int blurType READ blurType WRITE setBlurType NOTIFY blurTypeChanged)
    Q_PROPERTY(int pinDefaultOpacity READ pinDefaultOpacity WRITE setPinDefaultOpacity NOTIFY pinDefaultOpacityChanged)
    Q_PROPERTY(int pinOpacityStep READ pinOpacityStep WRITE setPinOpacityStep NOTIFY pinOpacityStepChanged)
    Q_PROPERTY(int pinZoomStep READ pinZoomStep WRITE setPinZoomStep NOTIFY pinZoomStepChanged)
    Q_PROPERTY(bool pinShowHoverControls READ pinShowHoverControls WRITE setPinShowHoverControls NOTIFY pinShowHoverControlsChanged)
    Q_PROPERTY(bool pinProtectUnsavedEdits READ pinProtectUnsavedEdits WRITE setPinProtectUnsavedEdits NOTIFY pinProtectUnsavedEditsChanged)
    Q_PROPERTY(int pinMaxCacheFiles READ pinMaxCacheFiles WRITE setPinMaxCacheFiles NOTIFY pinMaxCacheFilesChanged)

    // ──── Watermark ────
    Q_PROPERTY(bool watermarkEnabled READ watermarkEnabled WRITE setWatermarkEnabled NOTIFY watermarkEnabledChanged)
    Q_PROPERTY(bool watermarkApplyToRecording READ watermarkApplyToRecording WRITE setWatermarkApplyToRecording NOTIFY watermarkApplyToRecordingChanged)
    Q_PROPERTY(QString watermarkImagePath READ watermarkImagePath WRITE setWatermarkImagePath NOTIFY watermarkImagePathChanged)
    Q_PROPERTY(int watermarkScale READ watermarkScale WRITE setWatermarkScale NOTIFY watermarkScaleChanged)
    Q_PROPERTY(int watermarkOpacity READ watermarkOpacity WRITE setWatermarkOpacity NOTIFY watermarkOpacityChanged)
    Q_PROPERTY(int watermarkMargin READ watermarkMargin WRITE setWatermarkMargin NOTIFY watermarkMarginChanged)
    Q_PROPERTY(int watermarkPosition READ watermarkPosition WRITE setWatermarkPosition NOTIFY watermarkPositionChanged)
    Q_PROPERTY(QString watermarkPreviewUrl READ watermarkPreviewUrl NOTIFY watermarkImagePathChanged)

    // ──── Recording ────
    Q_PROPERTY(int recordingFrameRate READ recordingFrameRate WRITE setRecordingFrameRate NOTIFY recordingFrameRateChanged)
    Q_PROPERTY(int recordingOutputFormat READ recordingOutputFormat WRITE setRecordingOutputFormat NOTIFY recordingOutputFormatChanged)
    Q_PROPERTY(int recordingQuality READ recordingQuality WRITE setRecordingQuality NOTIFY recordingQualityChanged)
    Q_PROPERTY(bool recordingShowPreview READ recordingShowPreview WRITE setRecordingShowPreview NOTIFY recordingShowPreviewChanged)
    Q_PROPERTY(bool recordingShowSetup READ recordingShowSetup WRITE setRecordingShowSetup NOTIFY recordingShowSetupChanged)
    Q_PROPERTY(int recordingKeyMode READ recordingKeyMode WRITE setRecordingKeyMode NOTIFY recordingKeyModeChanged)
    Q_PROPERTY(bool recordingKeysSupported READ recordingKeysSupported CONSTANT)
    Q_PROPERTY(bool recordingPreselectArea READ recordingPreselectArea WRITE setRecordingPreselectArea NOTIFY recordingPreselectAreaChanged)
    Q_PROPERTY(bool recordingAutoZoomOnOpen READ recordingAutoZoomOnOpen WRITE setRecordingAutoZoomOnOpen NOTIFY recordingAutoZoomOnOpenChanged)
    Q_PROPERTY(int recordingQuickSaveAction READ recordingQuickSaveAction WRITE setRecordingQuickSaveAction NOTIFY recordingQuickSaveActionChanged)
    Q_PROPERTY(bool recordingKeepProjects READ recordingKeepProjects WRITE setRecordingKeepProjects NOTIFY recordingKeepProjectsChanged)
    Q_PROPERTY(int recordingProjectCleanupDays READ recordingProjectCleanupDays WRITE setRecordingProjectCleanupDays NOTIFY recordingProjectCleanupDaysChanged)
    Q_PROPERTY(bool recordingAudioEnabled READ recordingAudioEnabled WRITE setRecordingAudioEnabled NOTIFY recordingAudioEnabledChanged)
    Q_PROPERTY(int recordingAudioSource READ recordingAudioSource WRITE setRecordingAudioSource NOTIFY recordingAudioSourceChanged)
    Q_PROPERTY(QString recordingAudioDevice READ recordingAudioDevice WRITE setRecordingAudioDevice NOTIFY recordingAudioDeviceChanged)
    Q_PROPERTY(bool recordingAudioDevicesLoading READ recordingAudioDevicesLoading NOTIFY recordingAudioDevicesLoadingChanged)
    Q_PROPERTY(bool recordingAudioDevicesLoaded READ recordingAudioDevicesLoaded NOTIFY recordingAudioDevicesLoadedChanged)
    Q_PROPERTY(QVariantList recordingAudioDevices READ recordingAudioDevices NOTIFY recordingAudioDevicesChanged)
    Q_PROPERTY(bool countdownEnabled READ countdownEnabled WRITE setCountdownEnabled NOTIFY countdownEnabledChanged)
    Q_PROPERTY(int countdownSeconds READ countdownSeconds WRITE setCountdownSeconds NOTIFY countdownSecondsChanged)

    // ──── Files ────
    Q_PROPERTY(QString screenshotPath READ screenshotPath WRITE setScreenshotPath NOTIFY screenshotPathChanged)
    Q_PROPERTY(QString recordingPath READ recordingPath WRITE setRecordingPath NOTIFY recordingPathChanged)
    Q_PROPERTY(QString filenameTemplate READ filenameTemplate WRITE setFilenameTemplate NOTIFY filenameTemplateChanged)
    Q_PROPERTY(QString filenamePreview READ filenamePreview NOTIFY filenameTemplateChanged)
    Q_PROPERTY(bool autoSaveScreenshots READ autoSaveScreenshots WRITE setAutoSaveScreenshots NOTIFY autoSaveScreenshotsChanged)
    Q_PROPERTY(bool useLastScreenshotSaveLocation READ useLastScreenshotSaveLocation WRITE setUseLastScreenshotSaveLocation NOTIFY useLastScreenshotSaveLocationChanged)
    Q_PROPERTY(bool autoSaveRecordings READ autoSaveRecordings WRITE setAutoSaveRecordings NOTIFY autoSaveRecordingsChanged)

    // ──── Updates ────
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
    Q_PROPERTY(bool autoCheckUpdates READ autoCheckUpdates WRITE setAutoCheckUpdates NOTIFY autoCheckUpdatesChanged)
    Q_PROPERTY(int checkFrequencyHours READ checkFrequencyHours WRITE setCheckFrequencyHours NOTIFY checkFrequencyHoursChanged)
    Q_PROPERTY(QString lastCheckedText READ lastCheckedText NOTIFY lastCheckedTextChanged)
    Q_PROPERTY(bool isCheckingForUpdates READ isCheckingForUpdates NOTIFY isCheckingForUpdatesChanged)
    Q_PROPERTY(bool updatesExternallyManaged READ updatesExternallyManaged CONSTANT)
    Q_PROPERTY(QString updateChannelLabel READ updateChannelLabel CONSTANT)
    Q_PROPERTY(QString updateStatusMessage READ updateStatusMessage CONSTANT)

    // ──── About ────
    Q_PROPERTY(QString appName READ appName CONSTANT)
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)

    // ──── OCR ────
    Q_PROPERTY(bool ocrSupported READ ocrSupported CONSTANT)
    Q_PROPERTY(bool ocrLoading READ ocrLoading NOTIFY ocrLoadingChanged)
    Q_PROPERTY(bool ocrAvailableLanguagesLoaded READ ocrAvailableLanguagesLoaded NOTIFY ocrAvailableLanguagesLoadedChanged)
    Q_PROPERTY(QVariantList ocrAvailableLanguages READ ocrAvailableLanguages NOTIFY ocrAvailableLanguagesChanged)
    Q_PROPERTY(QVariantList ocrSelectedLanguages READ ocrSelectedLanguages NOTIFY ocrSelectedLanguagesChanged)
    Q_PROPERTY(int ocrBehavior READ ocrBehavior WRITE setOcrBehavior NOTIFY ocrBehaviorChanged)

public:
    explicit SettingsBackend(QObject* parent = nullptr);
    ~SettingsBackend() override;
    static QString hotkeyRegistrationWarningMessage(const HotkeyConfig& config,
                                                    const QString& conflictDescription,
                                                    bool isWindows);
    static bool shouldPromptWindowsPrintScreenSnippingDisable(
        bool isWindows,
        bool snippingShortcutEnabled,
        bool userDismissed);

    // ──── General ────
    bool alignmentAssist() const;
    void setAlignmentAssist(bool enabled);
    bool startOnLogin() const;
    void setStartOnLogin(bool v);
    bool startOnLoginBusy() const;
    bool startOnLoginCanChange() const;
    QString startOnLoginStatusText() const;
    void refreshStartOnLogin();
    QString language() const;
    void setLanguage(const QString& v);
    QVariantList availableLanguages() const;
    int appTheme() const;
    void setAppTheme(int v);
    bool cliInstalled() const;
    bool isMacOS() const;
    bool recordingSupported() const;
    bool recordingDirectMp4Only() const;
    bool ocrSettingsVisible() const;

#ifdef Q_OS_MACOS
    // ──── macOS Permissions ────
    bool hasScreenRecordingPermission() const;
    bool hasAccessibilityPermission() const;
#endif

    // ──── Advanced ────
    bool magnifierEnabled() const;
    void setMagnifierEnabled(bool v);
    int cursorCompanionStyle() const;
    void setCursorCompanionStyle(int v);
    bool shortcutHintsEnabled() const;
    void setShortcutHintsEnabled(bool v);
    int clipboardImageMode() const;
    void setClipboardImageMode(int mode);
    bool postCaptureCard() const;
    void setPostCaptureCard(bool enabled);
    bool postCaptureCopy() const;
    void setPostCaptureCopy(bool enabled);
    bool postCaptureSave() const;
    void setPostCaptureSave(bool enabled);
    int fullScreenCaptureAction() const;
    void setFullScreenCaptureAction(int v);
    bool blurEmail() const { return m_sensitiveCategories.contains(SensitiveCategory::Email); }
    void setBlurEmail(bool enabled) { setSensitiveCategory(SensitiveCategory::Email, enabled); }
    bool blurUrl() const { return m_sensitiveCategories.contains(SensitiveCategory::Url); }
    void setBlurUrl(bool enabled) { setSensitiveCategory(SensitiveCategory::Url, enabled); }
    bool blurIpv4() const { return m_sensitiveCategories.contains(SensitiveCategory::Ipv4); }
    void setBlurIpv4(bool enabled) { setSensitiveCategory(SensitiveCategory::Ipv4, enabled); }
    bool blurPhone() const { return m_sensitiveCategories.contains(SensitiveCategory::Phone); }
    void setBlurPhone(bool enabled) { setSensitiveCategory(SensitiveCategory::Phone, enabled); }
    bool blurCard() const { return m_sensitiveCategories.contains(SensitiveCategory::Card); }
    void setBlurCard(bool enabled) { setSensitiveCategory(SensitiveCategory::Card, enabled); }
    QStringList sensitiveCategories() const;
    void setSensitiveCategories(const QStringList& categories);
    int blurIntensity() const;
    void setBlurIntensity(int v);
    int blurType() const;
    void setBlurType(int v);
    int pinDefaultOpacity() const;
    void setPinDefaultOpacity(int v);
    int pinOpacityStep() const;
    void setPinOpacityStep(int v);
    int pinZoomStep() const;
    void setPinZoomStep(int v);
    bool pinShowHoverControls() const;
    bool pinProtectUnsavedEdits() const;
    void setPinShowHoverControls(bool v);
    void setPinProtectUnsavedEdits(bool v);
    int pinMaxCacheFiles() const;
    void setPinMaxCacheFiles(int v);

    // ──── Watermark ────
    bool watermarkEnabled() const;
    void setWatermarkEnabled(bool v);
    bool watermarkApplyToRecording() const;
    void setWatermarkApplyToRecording(bool v);
    QString watermarkImagePath() const;
    void setWatermarkImagePath(const QString& v);
    int watermarkScale() const;
    void setWatermarkScale(int v);
    int watermarkOpacity() const;
    void setWatermarkOpacity(int v);
    int watermarkMargin() const;
    void setWatermarkMargin(int v);
    int watermarkPosition() const;
    void setWatermarkPosition(int v);
    QString watermarkPreviewUrl() const;

    // ──── Recording ────
    int recordingFrameRate() const;
    void setRecordingFrameRate(int v);
    int recordingOutputFormat() const;
    void setRecordingOutputFormat(int v);
    int recordingQuality() const;
    void setRecordingQuality(int v);
    bool recordingShowPreview() const;
    void setRecordingShowPreview(bool v);
    bool recordingShowSetup() const { return m_recordingShowSetup; }
    int recordingKeyMode() const;
    void setRecordingKeyMode(int mode);
    bool recordingKeysSupported() const;
    bool recordingPreselectArea() const;
    bool recordingAutoZoomOnOpen() const;
    void setRecordingPreselectArea(bool value);
    void setRecordingAutoZoomOnOpen(bool value);
    int recordingQuickSaveAction() const;
    void setRecordingQuickSaveAction(int action);
    // Re-reads what the recording setup can also change (#193).
    void refreshRecordingMode();
    bool recordingKeepProjects() const;
    void setRecordingKeepProjects(bool value);
    int recordingProjectCleanupDays() const;
    void setRecordingProjectCleanupDays(int days);
    void setRecordingShowSetup(bool v);
    bool recordingAudioEnabled() const;
    void setRecordingAudioEnabled(bool v);
    int recordingAudioSource() const;
    void setRecordingAudioSource(int v);
    QString recordingAudioDevice() const;
    void setRecordingAudioDevice(const QString& v);
    bool recordingAudioDevicesLoading() const;
    bool recordingAudioDevicesLoaded() const;
    QVariantList recordingAudioDevices() const;
    bool countdownEnabled() const;
    void setCountdownEnabled(bool v);
    int countdownSeconds() const;
    void setCountdownSeconds(int v);

    // ──── Files ────
    QString screenshotPath() const;
    void setScreenshotPath(const QString& v);
    QString recordingPath() const;
    void setRecordingPath(const QString& v);
    QString filenameTemplate() const;
    void setFilenameTemplate(const QString& v);
    QString filenamePreview() const;
    bool autoSaveScreenshots() const;
    void setAutoSaveScreenshots(bool v);
    bool useLastScreenshotSaveLocation() const;
    void setUseLastScreenshotSaveLocation(bool v);
    bool autoSaveRecordings() const;
    void setAutoSaveRecordings(bool v);

    // ──── Updates ────
    QString currentVersion() const;
    bool autoCheckUpdates() const;
    void setAutoCheckUpdates(bool v);
    int checkFrequencyHours() const;
    void setCheckFrequencyHours(int v);
    QString lastCheckedText() const;
    bool isCheckingForUpdates() const;
    bool updatesExternallyManaged() const;
    QString updateChannelLabel() const;
    QString updateStatusMessage() const;

    // ──── About ────
    QString appName() const;
    QString appVersion() const;

    // ──── OCR ────
    bool ocrSupported() const;
    bool ocrLoading() const;
    bool ocrAvailableLanguagesLoaded() const;
    QVariantList ocrAvailableLanguages() const;
    QVariantList ocrSelectedLanguages() const;
    int ocrBehavior() const;
    void setOcrBehavior(int behavior);

    Q_INVOKABLE void installCLI();
    Q_INVOKABLE void uninstallCLI();

#ifdef Q_OS_MACOS
    Q_INVOKABLE void openScreenRecordingSettings();
    Q_INVOKABLE void openAccessibilitySettings();
    Q_INVOKABLE void refreshPermissions();
#endif

    Q_INVOKABLE void browseScreenshotPath();
    Q_INVOKABLE void browseRecordingPath();
    Q_INVOKABLE void browseWatermarkImage();

    Q_INVOKABLE void checkForUpdates();

    Q_INVOKABLE void loadOcrLanguages();
    Q_INVOKABLE void loadRecordingAudioDevices();
    Q_INVOKABLE void addOcrLanguage(const QString& code);
    Q_INVOKABLE void removeOcrLanguage(const QString& code);
    Q_INVOKABLE void moveOcrLanguage(int from, int to);

    Q_INVOKABLE QVariantList hotkeyCategories() const;
    Q_INVOKABLE QVariantList hotkeysForCategory(int category) const;
    Q_INVOKABLE void editHotkey(int action);
    Q_INVOKABLE void clearHotkey(int action);
    Q_INVOKABLE void resetHotkey(int action);
    Q_INVOKABLE void restoreAllHotkeys();

    // Settings that differ from their manager default, and resetting one of them.
    QStringList changedSettings() const { return m_changedSettings; }
    Q_INVOKABLE bool canResetSetting(const QString& key) const;
    Q_INVOKABLE void resetSetting(const QString& key);
    // Proactively offers to disable the Windows "Print Screen opens Snipping
    // Tool" shortcut so Print Screen can be bound as a global hotkey.
    Q_INVOKABLE void checkWindowsPrintScreenSnippingConflict();

    Q_INVOKABLE QVariantList audioDevices() const;

signals:
    void changedSettingsChanged();
    // General
    void alignmentAssistChanged();
    void startOnLoginChanged();
    void startOnLoginStateChanged();
    void languageChanged();
    void appThemeChanged();
    void cliInstalledChanged();
    void cliOperationFinished(bool success, const QString& errorMessage);

#ifdef Q_OS_MACOS
    void permissionsChanged();
#endif

    // Advanced
    void magnifierEnabledChanged();
    void cursorCompanionStyleChanged();
    void shortcutHintsEnabledChanged();
    void clipboardImageModeChanged();
    void postCaptureCardChanged();
    void postCaptureCopyChanged();
    void postCaptureSaveChanged();
    void fullScreenCaptureActionChanged();
    void sensitiveCategoriesChanged();
    void blurIntensityChanged();
    void blurTypeChanged();
    void pinDefaultOpacityChanged();
    void pinOpacityStepChanged();
    void pinZoomStepChanged();
    void pinShowHoverControlsChanged();
    void pinProtectUnsavedEditsChanged();
    void pinMaxCacheFilesChanged();

    // Watermark
    void watermarkEnabledChanged();
    void watermarkApplyToRecordingChanged();
    void watermarkImagePathChanged();
    void watermarkScaleChanged();
    void watermarkOpacityChanged();
    void watermarkMarginChanged();
    void watermarkPositionChanged();

    // Recording
    void recordingFrameRateChanged();
    void recordingOutputFormatChanged();
    void recordingQualityChanged();
    void recordingShowPreviewChanged();
    void recordingShowSetupChanged();
    void recordingKeyModeChanged();
    void recordingKeepProjectsChanged();
    void recordingQuickSaveActionChanged();
    void recordingPreselectAreaChanged();
    void recordingAutoZoomOnOpenChanged();
    void recordingProjectCleanupDaysChanged();
    void recordingAudioEnabledChanged();
    void recordingAudioSourceChanged();
    void recordingAudioDeviceChanged();
    void recordingAudioDevicesLoadingChanged();
    void recordingAudioDevicesLoadedChanged();
    void recordingAudioDevicesChanged();
    void countdownEnabledChanged();
    void countdownSecondsChanged();

    // Files
    void screenshotPathChanged();
    void recordingPathChanged();
    void filenameTemplateChanged();
    void autoSaveScreenshotsChanged();
    void useLastScreenshotSaveLocationChanged();
    void autoSaveRecordingsChanged();

    // Updates
    void autoCheckUpdatesChanged();
    void checkFrequencyHoursChanged();
    void lastCheckedTextChanged();
    void isCheckingForUpdatesChanged();

    void updateCheckUnavailable(const QString& reason);
    void updateCheckFailed(const QString& error);

    // Hotkeys
    void hotkeysChanged();

    // OCR
    void ocrLoadingChanged();
    void ocrAvailableLanguagesLoadedChanged();
    void ocrAvailableLanguagesChanged();
    void ocrSelectedLanguagesChanged();
    void ocrBehaviorChanged();
    void ocrLanguagesChanged(const QStringList& languages);

private slots:
    void refreshChangedSettings();

private:
    void watchResettableSettings();
    QStringList m_changedSettings;
    friend class ::tst_SettingsBackend;

    using StartOnLoginCompletion = std::function<void(AutoLaunchStatus)>;
    using StartOnLoginSetter = std::function<void(bool, StartOnLoginCompletion)>;

    void changeCLIInstallation(bool installed, const std::function<bool()>& operation);
    void loadAllSettings();
    void setStartOnLoginWithSetter(bool v, const StartOnLoginSetter& setter);
    void refreshStartOnLoginStatus();
    void applyStartOnLoginStatus(const AutoLaunchStatus& status);
    QString computeFilenamePreview() const;
    bool normalizeRecordingAudioSettings();
    bool hasRecordingAudioDevice(const QString& deviceId) const;
    void ensureOcrSettingsLoaded();
    QString ocrDisplayNameForCode(const QString& code) const;
    void persistOcrSettings();

    // ──── Current settings values ────

    // General
    bool m_startOnLogin = false;
    bool m_startOnLoginBusy = false;
    bool m_startOnLoginCanChange = true;
    QString m_startOnLoginStatusText;
    QString m_language;
    int m_appTheme = 0;
    bool m_cliInstalled = false;

#ifdef Q_OS_MACOS
    bool m_hasScreenRecordingPermission = false;
    bool m_hasAccessibilityPermission = false;
#endif

    // Advanced
    int m_cursorCompanionStyle = 4;  // CursorCompanionStyle::ColorDot
    bool m_shortcutHintsEnabled = true;
    int m_fullScreenCaptureAction = 0;
    void setSensitiveCategory(const QString& category, bool enabled);
    QStringList m_sensitiveCategories;
    int m_blurIntensity = 50;
    int m_blurType = 0;
    int m_pinDefaultOpacity = 100;
    int m_pinOpacityStep = 5;
    int m_pinZoomStep = 5;
    bool m_pinShowHoverControls = true;
    bool m_pinProtectUnsavedEdits = false;
    int m_pinMaxCacheFiles = 20;

    // Watermark
    bool m_watermarkEnabled = false;
    bool m_watermarkApplyToRecording = false;
    QString m_watermarkImagePath;
    int m_watermarkScale = 100;
    int m_watermarkOpacity = 50;
    int m_watermarkMargin = 12;
    int m_watermarkPosition = 3;

    // Recording
    int m_recordingFrameRate = 30;
    int m_recordingOutputFormat = 0;
    int m_recordingQuality = 55;
    bool m_recordingShowPreview = true;
    bool m_recordingShowSetup = false;
    bool m_recordingAudioEnabled = false;
    int m_recordingAudioSource = 0;
    QString m_recordingAudioDevice;
    bool m_recordingAudioDevicesLoading = false;
    bool m_recordingAudioDevicesLoaded = false;
    QVariantList m_recordingAudioDeviceItems;
    QFutureWatcher<QVariantList>* m_recordingAudioDevicesWatcher = nullptr;
    bool m_countdownEnabled = true;
    int m_countdownSeconds = 3;

    // Files
    QString m_screenshotPath;
    QString m_recordingPath;
    QString m_filenameTemplate;
    bool m_autoSaveScreenshots = true;
    bool m_useLastScreenshotSaveLocation = false;
    bool m_autoSaveRecordings = true;

    // Updates
    bool m_autoCheckUpdates = true;
    int m_checkFrequencyHours = 24;
    bool m_isCheckingForUpdates = false;

    // OCR (lazy-loaded)
    QStringList m_ocrSelectedLanguages;
    int m_ocrBehavior = 0;
    bool m_ocrLoaded = false;
    bool m_ocrLoading = false;
    bool m_ocrAvailableLanguagesLoaded = false;
    QVariantList m_ocrAvailableLanguageItems;
    QHash<QString, QString> m_ocrDisplayNamesByCode;
    QFutureWatcher<OCRLanguageQueryResult>* m_ocrLanguageWatcher = nullptr;

};

} // namespace SnapTray
