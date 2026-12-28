#ifndef REGIONCAPTURESETTINGSMANAGER_H
#define REGIONCAPTURESETTINGSMANAGER_H

#include <QObject>
#include <QStringList>
#include <QRect>
#include <QString>

#include <array>
#include <optional>

class RegionCaptureSettingsManager : public QObject
{
    Q_OBJECT
signals:
    void toolbarVisibilityChanged();

public:
    QStringList hiddenToolbarTools() const;
    void setHiddenToolbarTools(const QStringList& tools);

    enum class CursorCompanionStyle {
        None = 0,
        Magnifier = 1,
        Beaver = 2,
        Rulers = 3,  // Rulers on the screen's top and left edges marking the cursor
        SmartFocus = 4
    };

    // What Full Screen Capture does with the image.
    enum class FullScreenCaptureAction {
        CopyToClipboard = 0,
        Save = 1,
        Edit = 2
    };

    static RegionCaptureSettingsManager& instance();

    CursorCompanionStyle cursorCompanionStyle() const;
    void setCursorCompanionStyle(CursorCompanionStyle style);

    bool postCaptureCard() const;
    void setPostCaptureCard(bool enabled);
    bool postCaptureCopy() const;
    void setPostCaptureCopy(bool enabled);
    bool postCaptureSave() const;
    void setPostCaptureSave(bool enabled);
    bool isMagnifierEnabled() const;
    void setMagnifierEnabled(bool enabled);
    bool isShortcutHintsEnabled() const;
    void setShortcutHintsEnabled(bool enabled);
    FullScreenCaptureAction fullScreenCaptureAction() const;
    void setFullScreenCaptureAction(FullScreenCaptureAction action);

    // Countdown length used by Delayed Capture (tray submenu and hotkey).
    // The tray offers kDelayedCapturePresetSeconds; the last choice is remembered
    // here so the hotkey reuses it.
    int delayedCaptureSeconds() const;
    void setDelayedCaptureSeconds(int seconds);
    static bool isValidDelayedCaptureSeconds(int seconds);

    // The selection of the last completed region capture, in global logical
    // coordinates, plus the name of the screen it was taken on. `snaptray gui
    // --last-region` starts from it.
    struct LastCaptureRegion {
        QRect globalRect;
        QString screenName;
    };
    std::optional<LastCaptureRegion> lastCaptureRegion() const;
    void setLastCaptureRegion(const QRect& globalRect, const QString& screenName);

    static constexpr bool kDefaultShortcutHintsEnabled = true;
    static constexpr CursorCompanionStyle kDefaultCursorCompanionStyle =
        CursorCompanionStyle::None;
    static constexpr FullScreenCaptureAction kDefaultFullScreenCaptureAction =
        FullScreenCaptureAction::CopyToClipboard;
    static constexpr std::array<int, 3> kDelayedCapturePresetSeconds = {3, 5, 10};
    static constexpr int kDefaultDelayedCaptureSeconds = 3;
    static constexpr int kMinDelayedCaptureSeconds = 1;
    static constexpr int kMaxDelayedCaptureSeconds = 60;

private:
    static constexpr auto kHiddenToolbarTools = "regionCapture/hiddenToolbarTools";
    RegionCaptureSettingsManager() = default;
    ~RegionCaptureSettingsManager() = default;
    RegionCaptureSettingsManager(const RegionCaptureSettingsManager&) = delete;
    RegionCaptureSettingsManager& operator=(const RegionCaptureSettingsManager&) = delete;

    static constexpr const char* kSettingsKeyCursorCompanionStyle =
        "regionCapture/cursorCompanionStyle";
    static constexpr const char* kSettingsKeyShowShortcutHints =
        "regionCapture/showShortcutHints";
    static constexpr const char* kSettingsKeyFullScreenCaptureAction =
        "regionCapture/fullScreenCaptureAction";
    static constexpr const char* kSettingsKeyDelayedCaptureSeconds =
        "regionCapture/delayedCaptureSeconds";
    static constexpr const char* kSettingsKeyLastCaptureRegion =
        "regionCapture/lastRegion";
    static constexpr const char* kSettingsKeyLastCaptureScreen =
        "regionCapture/lastRegionScreen";
};

#endif // REGIONCAPTURESETTINGSMANAGER_H
