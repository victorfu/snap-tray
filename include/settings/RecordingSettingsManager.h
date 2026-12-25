#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>

class RecordingSettingsManager : public QObject
{
    Q_OBJECT
public:
    static RecordingSettingsManager& instance();

    int frameRate() const;
    void setFrameRate(int value);

    int outputFormat() const;
    void setOutputFormat(int value);

    int quality() const;
    void setQuality(int value);

    bool showPreview() const;
    void setShowPreview(bool value);

    bool audioEnabled() const;
    void setAudioEnabled(bool value);

    int audioSource() const;
    void setAudioSource(int value);

    QString audioDevice() const;
    void setAudioDevice(const QString& value);

    bool countdownEnabled() const;
    void setCountdownEnabled(bool value);

    int countdownSeconds() const;
    void setCountdownSeconds(int value);

    // Show the screen and audio setup before every recording, even with one screen.
    bool showSetupBeforeRecording() const;
    void setShowSetupBeforeRecording(bool value);

    // Keys kept for shortcut hints (#187): 0 off (default), 1 shortcuts and
    // named keys, 2 all keys. Read when a recording starts.
    int keyRecordingMode() const;
    void setKeyRecordingMode(int value);

    // Last pointer effects chosen in the preview (CursorEffectSettings JSON);
    // empty = defaults.
    QJsonObject pointerEffects() const;
    void setPointerEffects(const QJsonObject& value);

    // Last shortcut-hint look chosen in the preview (KeyOverlaySettings JSON, #187).
    QJsonObject keyOverlay() const;
    void setKeyOverlay(const QJsonObject& value);

    // Choose an area before each recording (#194); off by default (the
    // whole screen, as before).
    bool preselectArea() const;
    void setPreselectArea(bool value);
    // Automatically suggest zooms for fresh recordings; off by default.
    bool autoZoomOnOpen() const;
    void setAutoZoomOnOpen(bool value);

    // Quick mode (#193, preview off): what happens once the file is saved.
    enum QuickSaveAction { QuickSaveNothing = 0, QuickSaveCopyFile = 1, QuickSaveShowInFolder = 2 };
    int quickSaveAction() const;
    void setQuickSaveAction(int action);

    // Editable projects (#191): keep the recording and its edits after saving
    // (off by default: only the saved file stays), and remove projects not
    // changed for this many days (0 = never).
    bool keepProjects() const;
    void setKeepProjects(bool value);
    int projectCleanupDays() const;
    void setProjectCleanupDays(int days);

    // Independent GIF/WebP export choices (AnimatedExportOptions JSON).
    QJsonObject animatedExportOptions(bool webp) const;
    void setAnimatedExportOptions(bool webp, const QJsonObject& value);

    // Last MP4 export choices (Mp4ExportOptions JSON); empty = export as recorded.
    QJsonObject mp4ExportOptions() const;
    void setMp4ExportOptions(const QJsonObject& value);

    // Last frame around exported recordings (RecordingAppearance JSON, #184);
    // empty = never chosen (the preview starts from the screenshot Beautify look).
    QJsonObject appearance() const;
    void setAppearance(const QJsonObject& value);

    // Hand captured surfaces straight to the hardware video encoder when they
    // fit (macOS ScreenCaptureKit + AVFoundation;
    // Windows D3D11 textures + Media Foundation after a probe encode, #155). Off forces the CPU image
    // copy for every frame; kept as a setting for A/B comparison.
    bool nativeFrameEncoding() const;
    void setNativeFrameEncoding(bool value);

    // Windows: prefer WGC by default. DXGI/BitBlt remains the fallback when
    // WGC is unavailable, fails to start, or this preference is disabled.
    bool windowsGraphicsCapture() const;
    void setWindowsGraphicsCapture(bool value);

    // Default values (shared with RecordingManager)
    static constexpr int kDefaultFrameRate = 30;
    static constexpr int kDefaultOutputFormat = 0;
    static constexpr int kDefaultQuality = 55;
    static constexpr bool kDefaultShowPreview = true;
    static constexpr bool kDefaultAudioEnabled = false;
    static constexpr int kDefaultAudioSource = 0;
    static constexpr const char* kDefaultAudioDevice = "";
    static constexpr bool kDefaultCountdownEnabled = true;
    static constexpr int kDefaultCountdownSeconds = 3;
    static constexpr bool kDefaultShowSetupBeforeRecording = false;
    static constexpr bool kDefaultPreselectArea = false;
    static constexpr bool kDefaultAutoZoomOnOpen = false;
    static constexpr bool kDefaultKeepProjects = false;
    static constexpr int kDefaultProjectCleanupDays = 0; // 0 = keep forever
    static constexpr bool kDefaultNativeFrameEncoding = true;
    static constexpr bool kDefaultWindowsGraphicsCapture = true;

signals:
    void keepProjectsChanged();

private:
    RecordingSettingsManager() = default;
    ~RecordingSettingsManager() = default;
    RecordingSettingsManager(const RecordingSettingsManager&) = delete;
    RecordingSettingsManager& operator=(const RecordingSettingsManager&) = delete;

    static constexpr const char* kKeyFrameRate = "recording/framerate";
    static constexpr const char* kKeyOutputFormat = "recording/outputFormat";
    static constexpr const char* kKeyQuality = "recording/quality";
    static constexpr const char* kKeyShowPreview = "recording/showPreview";
    static constexpr const char* kKeyAudioEnabled = "recording/audioEnabled";
    static constexpr const char* kKeyAudioSource = "recording/audioSource";
    static constexpr const char* kKeyAudioDevice = "recording/audioDevice";
    static constexpr const char* kKeyCountdownEnabled = "recording/countdownEnabled";
    static constexpr const char* kKeyCountdownSeconds = "recording/countdownSeconds";
    static constexpr const char* kKeyShowSetupBeforeRecording = "recording/showSetupBeforeRecording";
    static constexpr const char* kKeyPointerEffects = "recording/pointerEffects";
    static constexpr const char* kKeyKeyRecordingMode = "recording/keyRecordingMode";
    static constexpr const char* kKeyKeyOverlay = "recording/keyOverlay";
    static constexpr const char* kKeyKeepProjects = "recording/keepProjects";
    static constexpr const char* kKeyQuickSaveAction = "recording/quickSaveAction";
    static constexpr const char* kKeyPreselectArea = "recording/preselectArea";
    static constexpr const char* kKeyAutoZoomOnOpen = "recording/autoZoomOnOpen";
    static constexpr const char* kKeyProjectCleanupDays = "recording/projectCleanupDays";
    static constexpr const char* kKeyGifExportOptions = "recording/gifExportOptions";
    static constexpr const char* kKeyWebpExportOptions = "recording/webpExportOptions";
    static constexpr const char* kKeyMp4ExportOptions = "recording/mp4ExportOptions";
    static constexpr const char* kKeyAppearance = "recording/appearance";
    static constexpr const char* kKeyNativeFrameEncoding = "recording/nativeFrameEncoding";
    static constexpr const char* kKeyWindowsGraphicsCapture = "recording/windowsGraphicsCapture";
};
