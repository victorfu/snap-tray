#ifndef PINWINDOWSETTINGSMANAGER_H
#define PINWINDOWSETTINGSMANAGER_H

#include <QObject>
#include <QStringList>
#include <QtGlobal>

/**
 * @brief Singleton class for managing Pin Window behavior settings.
 *
 * This class provides centralized access to Pin Window settings
 * such as default opacity and adjustment step sizes.
 */
class PinWindowSettingsManager : public QObject
{
    Q_OBJECT
signals:
    void toolbarVisibilityChanged();

public:
    QStringList hiddenToolbarTools() const;
    void setHiddenToolbarTools(const QStringList& tools);

    static PinWindowSettingsManager& instance();

    // Default opacity (0.1 - 1.0)
    qreal loadDefaultOpacity() const;
    void saveDefaultOpacity(qreal opacity);

    // Opacity step (0.01 - 0.20)
    qreal loadOpacityStep() const;
    void saveOpacityStep(qreal step);

    // Zoom step (0.01 - 0.20)
    qreal loadZoomStep() const;
    void saveZoomStep(qreal step);

    // Shadow visibility
    bool loadShadowEnabled() const;
    void saveShadowEnabled(bool enabled);

    // The hover bar with zoom/opacity values (#225).
    bool loadShowHoverControls() const;
    void saveShowHoverControls(bool enabled);

    bool loadProtectUnsavedEdits() const;
    void saveProtectUnsavedEdits(bool enabled);

    // Measure tool: image-based auto mode next to the dragged line (#348).
    bool loadMeasureAutoMode() const;
    void saveMeasureAutoMode(bool enabled);

    // Max history entries (5 - 200)
    int loadMaxCacheFiles() const;
    void saveMaxCacheFiles(int maxFiles);

    // Default values
    static constexpr qreal kDefaultOpacity = 1.0;
    static constexpr qreal kDefaultOpacityStep = 0.05;
    static constexpr qreal kDefaultZoomStep = 0.05;
    static constexpr bool kDefaultShadowEnabled = true;
    static constexpr bool kDefaultShowHoverControls = true;
    static constexpr bool kDefaultProtectUnsavedEdits = false;
    static constexpr bool kDefaultMeasureAutoMode = false;
    static constexpr int kDefaultMaxCacheFiles = 20;

private:
    static constexpr auto kHiddenToolbarTools = "pinWindow/hiddenToolbarTools";
    PinWindowSettingsManager() = default;
    PinWindowSettingsManager(const PinWindowSettingsManager&) = delete;
    PinWindowSettingsManager& operator=(const PinWindowSettingsManager&) = delete;

    static constexpr const char* kSettingsKeyDefaultOpacity = "pinWindow/defaultOpacity";
    static constexpr const char* kSettingsKeyOpacityStep = "pinWindow/opacityStep";
    static constexpr const char* kSettingsKeyZoomStep = "pinWindow/zoomStep";
    static constexpr const char* kSettingsKeyShadowEnabled = "pinWindow/shadowEnabled";
    static constexpr const char* kSettingsKeyShowHoverControls = "pinWindow/showHoverControls";
    static constexpr const char* kSettingsKeyProtectUnsavedEdits = "pinWindow/protectUnsavedEdits";
    static constexpr const char* kSettingsKeyMeasureAutoMode = "pinWindow/measureAutoMode";
    static constexpr const char* kSettingsKeyMaxCacheFiles = "history/maxEntries";
};

#endif // PINWINDOWSETTINGSMANAGER_H
