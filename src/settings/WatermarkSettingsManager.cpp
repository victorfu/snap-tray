#include "settings/WatermarkSettingsManager.h"
#include "settings/Settings.h"

#include <QSettings>

WatermarkSettingsManager& WatermarkSettingsManager::instance()
{
    static WatermarkSettingsManager instance;
    return instance;
}

// One store per read operation, shared by all fields in a bulk load.
struct WatermarkSettingsManager::Reader
{
    QSettings stored = SnapTray::getSettings();

    bool enabled() const { return stored.value(kKeyEnabled, kDefaultEnabled).toBool(); }
    QString imagePath() const { return stored.value(kKeyImagePath, QString()).toString(); }
    qreal opacity() const { return stored.value(kKeyOpacity, kDefaultOpacity).toDouble(); }
    Position position() const { return Position(stored.value(kKeyPosition, int(kDefaultPosition)).toInt()); }
    int imageScale() const { return stored.value(kKeyImageScale, kDefaultImageScale).toInt(); }
    int margin() const { return stored.value(kKeyMargin, kDefaultMargin).toInt(); }
    bool applyToRecording() const { return stored.value(kKeyApplyToRecording, kDefaultApplyToRecording).toBool(); }
};

WatermarkSettingsManager::Settings WatermarkSettingsManager::load() const
{
    const Reader reader;
    Settings s;
    s.enabled = reader.enabled();
    s.imagePath = reader.imagePath();
    s.opacity = reader.opacity();
    s.position = reader.position();
    s.imageScale = reader.imageScale();
    s.margin = reader.margin();
    s.applyToRecording = reader.applyToRecording();
    return s;
}

void WatermarkSettingsManager::save(const Settings& s)
{
    auto stored = SnapTray::getSettings();
    stored.setValue(kKeyEnabled, s.enabled);
    stored.setValue(kKeyImagePath, s.imagePath);
    stored.setValue(kKeyOpacity, s.opacity);
    stored.setValue(kKeyPosition, int(s.position));
    stored.setValue(kKeyImageScale, s.imageScale);
    stored.setValue(kKeyMargin, s.margin);
    stored.setValue(kKeyApplyToRecording, s.applyToRecording);
}

bool WatermarkSettingsManager::loadEnabled() const { return Reader{}.enabled(); }
QString WatermarkSettingsManager::loadImagePath() const { return Reader{}.imagePath(); }
qreal WatermarkSettingsManager::loadOpacity() const { return Reader{}.opacity(); }
WatermarkSettingsManager::Position WatermarkSettingsManager::loadPosition() const { return Reader{}.position(); }
int WatermarkSettingsManager::loadImageScale() const { return Reader{}.imageScale(); }
int WatermarkSettingsManager::loadMargin() const { return Reader{}.margin(); }
bool WatermarkSettingsManager::loadApplyToRecording() const { return Reader{}.applyToRecording(); }

void WatermarkSettingsManager::saveEnabled(bool value)
{
    SnapTray::getSettings().setValue(kKeyEnabled, value);
}

void WatermarkSettingsManager::saveImagePath(const QString& value)
{
    SnapTray::getSettings().setValue(kKeyImagePath, value);
}

void WatermarkSettingsManager::saveOpacity(qreal value)
{
    SnapTray::getSettings().setValue(kKeyOpacity, value);
}

void WatermarkSettingsManager::savePosition(Position value)
{
    SnapTray::getSettings().setValue(kKeyPosition, int(value));
}

void WatermarkSettingsManager::saveImageScale(int value)
{
    SnapTray::getSettings().setValue(kKeyImageScale, value);
}

void WatermarkSettingsManager::saveMargin(int value)
{
    SnapTray::getSettings().setValue(kKeyMargin, value);
}

void WatermarkSettingsManager::saveApplyToRecording(bool value)
{
    SnapTray::getSettings().setValue(kKeyApplyToRecording, value);
}
