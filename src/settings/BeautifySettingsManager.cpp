#include "settings/BeautifySettingsManager.h"
#include "settings/Settings.h"
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSettings>
#include <algorithm>

BeautifySettingsManager& BeautifySettingsManager::instance()
{
    static BeautifySettingsManager instance;
    return instance;
}

namespace {
constexpr int kMaxAngle = 360;
constexpr int kMinPadding = 16;
constexpr int kMaxPadding = 200;
constexpr int kMaxRadius = 40;
constexpr int kMaxBlur = 100;
constexpr int kMaxOffset = 50;
}

// One store per read operation, shared by all fields in a bulk load.
struct BeautifySettingsManager::Reader
{
    QSettings stored = SnapTray::getSettings();
    const BeautifySettings defaults;

    BeautifyBackgroundType backgroundType() const
    {
        const int value = stored.value(kKeyBackgroundType, int(defaults.backgroundType)).toInt();
        return value >= 0 && value <= int(BeautifyBackgroundType::Image)
            ? BeautifyBackgroundType(value) : defaults.backgroundType;
    }

    QColor color(const char* key, const QColor& fallback) const
    {
        return stored.value(key, fallback).value<QColor>();
    }

    int bounded(const char* key, int fallback, int low, int high) const
    {
        return std::clamp(stored.value(key, fallback).toInt(), low, high);
    }

    QColor backgroundColor() const { return color(kKeyBackgroundColor, defaults.backgroundColor); }
    QColor gradientStartColor() const { return color(kKeyGradientStart, defaults.gradientStartColor); }
    QColor gradientEndColor() const { return color(kKeyGradientEnd, defaults.gradientEndColor); }
    int gradientAngle() const { return bounded(kKeyGradientAngle, defaults.gradientAngle, 0, kMaxAngle); }
    int padding() const { return bounded(kKeyPadding, defaults.padding, kMinPadding, kMaxPadding); }
    int cornerRadius() const { return bounded(kKeyCornerRadius, defaults.cornerRadius, 0, kMaxRadius); }
    bool shadowEnabled() const { return stored.value(kKeyShadowEnabled, defaults.shadowEnabled).toBool(); }
    int shadowBlur() const { return bounded(kKeyShadowBlur, defaults.shadowBlur, 0, kMaxBlur); }
    int shadowOffsetX() const { return bounded(kKeyShadowOffsetX, defaults.shadowOffsetX, -kMaxOffset, kMaxOffset); }
    int shadowOffsetY() const { return bounded(kKeyShadowOffsetY, defaults.shadowOffsetY, -kMaxOffset, kMaxOffset); }
    QColor shadowColor() const { return color(kKeyShadowColor, defaults.shadowColor); }

    BeautifyAspectRatio aspectRatio() const
    {
        const int value = stored.value(kKeyAspectRatio, int(defaults.aspectRatio)).toInt();
        return value >= 0 && value <= int(BeautifyAspectRatio::Twitter_2_1)
            ? BeautifyAspectRatio(value) : defaults.aspectRatio;
    }
};

BeautifySettings BeautifySettingsManager::loadSettings() const
{
    const Reader reader;
    BeautifySettings s;
    s.backgroundType = reader.backgroundType();
    s.backgroundColor = reader.backgroundColor();
    s.gradientStartColor = reader.gradientStartColor();
    s.gradientEndColor = reader.gradientEndColor();
    s.gradientAngle = reader.gradientAngle();
    s.padding = reader.padding();
    s.cornerRadius = reader.cornerRadius();
    s.shadowEnabled = reader.shadowEnabled();
    s.shadowBlur = reader.shadowBlur();
    s.shadowOffsetX = reader.shadowOffsetX();
    s.shadowOffsetY = reader.shadowOffsetY();
    s.shadowColor = reader.shadowColor();
    s.aspectRatio = reader.aspectRatio();
    const auto& stored = reader.stored;
    s.backgroundImagePath = stored.value(kKeyImagePath).toString();
    const int anchor = stored.value(kKeyAlignment, int(s.alignment)).toInt();
    if (anchor >= 0 && anchor <= int(BeautifyAlignment::BottomRight)) s.alignment = BeautifyAlignment(anchor);
    s.borderEnabled = stored.value(kKeyBorderEnabled, s.borderEnabled).toBool();
    s.borderWidth = reader.bounded(kKeyBorderWidth, s.borderWidth, kMinBorderWidth, kMaxBorderWidth);
    const QColor border = reader.color(kKeyBorderColor, s.borderColor);
    if (border.isValid()) s.borderColor = border;
    return s;
}

void BeautifySettingsManager::saveSettings(const BeautifySettings& s)
{
    auto stored = SnapTray::getSettings();
    stored.setValue(kKeyBackgroundType, int(s.backgroundType));
    stored.setValue(kKeyBackgroundColor, s.backgroundColor);
    stored.setValue(kKeyGradientStart, s.gradientStartColor);
    stored.setValue(kKeyGradientEnd, s.gradientEndColor);
    stored.setValue(kKeyGradientAngle, s.gradientAngle);
    stored.setValue(kKeyPadding, s.padding);
    stored.setValue(kKeyCornerRadius, s.cornerRadius);
    stored.setValue(kKeyShadowEnabled, s.shadowEnabled);
    stored.setValue(kKeyShadowBlur, s.shadowBlur);
    stored.setValue(kKeyShadowOffsetX, s.shadowOffsetX);
    stored.setValue(kKeyShadowOffsetY, s.shadowOffsetY);
    stored.setValue(kKeyShadowColor, s.shadowColor);
    stored.setValue(kKeyAspectRatio, int(s.aspectRatio));
    stored.setValue(kKeyImagePath, s.backgroundImagePath);
    stored.setValue(kKeyAlignment, int(s.alignment));
    stored.setValue(kKeyBorderEnabled, s.borderEnabled);
    stored.setValue(kKeyBorderWidth, s.borderWidth);
    stored.setValue(kKeyBorderColor, s.borderColor);
}

BeautifyBackgroundType BeautifySettingsManager::loadBackgroundType() const { return Reader{}.backgroundType(); }
QColor BeautifySettingsManager::loadBackgroundColor() const { return Reader{}.backgroundColor(); }
QColor BeautifySettingsManager::loadGradientStartColor() const { return Reader{}.gradientStartColor(); }
QColor BeautifySettingsManager::loadGradientEndColor() const { return Reader{}.gradientEndColor(); }
int BeautifySettingsManager::loadGradientAngle() const { return Reader{}.gradientAngle(); }
int BeautifySettingsManager::loadPadding() const { return Reader{}.padding(); }
int BeautifySettingsManager::loadCornerRadius() const { return Reader{}.cornerRadius(); }
bool BeautifySettingsManager::loadShadowEnabled() const { return Reader{}.shadowEnabled(); }
int BeautifySettingsManager::loadShadowBlur() const { return Reader{}.shadowBlur(); }
int BeautifySettingsManager::loadShadowOffsetX() const { return Reader{}.shadowOffsetX(); }
int BeautifySettingsManager::loadShadowOffsetY() const { return Reader{}.shadowOffsetY(); }
QColor BeautifySettingsManager::loadShadowColor() const { return Reader{}.shadowColor(); }
BeautifyAspectRatio BeautifySettingsManager::loadAspectRatio() const { return Reader{}.aspectRatio(); }

void BeautifySettingsManager::saveBackgroundType(BeautifyBackgroundType value)
{
    SnapTray::getSettings().setValue(kKeyBackgroundType, int(value));
}

void BeautifySettingsManager::saveBackgroundColor(const QColor& value)
{
    SnapTray::getSettings().setValue(kKeyBackgroundColor, value);
}

void BeautifySettingsManager::saveGradientStartColor(const QColor& value)
{
    SnapTray::getSettings().setValue(kKeyGradientStart, value);
}

void BeautifySettingsManager::saveGradientEndColor(const QColor& value)
{
    SnapTray::getSettings().setValue(kKeyGradientEnd, value);
}

void BeautifySettingsManager::saveGradientAngle(int value)
{
    SnapTray::getSettings().setValue(kKeyGradientAngle, value);
}

void BeautifySettingsManager::savePadding(int value)
{
    SnapTray::getSettings().setValue(kKeyPadding, value);
}

void BeautifySettingsManager::saveCornerRadius(int value)
{
    SnapTray::getSettings().setValue(kKeyCornerRadius, value);
}

void BeautifySettingsManager::saveShadowEnabled(bool value)
{
    SnapTray::getSettings().setValue(kKeyShadowEnabled, value);
}

void BeautifySettingsManager::saveShadowBlur(int value)
{
    SnapTray::getSettings().setValue(kKeyShadowBlur, value);
}

void BeautifySettingsManager::saveShadowOffsetX(int value)
{
    SnapTray::getSettings().setValue(kKeyShadowOffsetX, value);
}

void BeautifySettingsManager::saveShadowOffsetY(int value)
{
    SnapTray::getSettings().setValue(kKeyShadowOffsetY, value);
}

void BeautifySettingsManager::saveShadowColor(const QColor& value)
{
    SnapTray::getSettings().setValue(kKeyShadowColor, value);
}

void BeautifySettingsManager::saveAspectRatio(BeautifyAspectRatio value)
{
    SnapTray::getSettings().setValue(kKeyAspectRatio, int(value));
}

namespace {

QColor colorOr(const QJsonObject& json, const char* key, const QColor& fallback)
{
    const QColor color(json.value(QLatin1String(key)).toString());
    return color.isValid() ? color : fallback;
}

// A style saved before #269: pixel values, clamped like the single settings.
BeautifySettings legacyStyleFromJson(const QJsonObject& json)
{
    const BeautifySettings d;
    BeautifySettings s;
    s.backgroundType = static_cast<BeautifyBackgroundType>(
        std::clamp(json.value(QStringLiteral("backgroundType")).toInt(static_cast<int>(d.backgroundType)), 0, 2));
    s.backgroundColor = colorOr(json, "backgroundColor", d.backgroundColor);
    s.gradientStartColor = colorOr(json, "gradientStartColor", d.gradientStartColor);
    s.gradientEndColor = colorOr(json, "gradientEndColor", d.gradientEndColor);
    s.gradientAngle = std::clamp(json.value(QStringLiteral("gradientAngle")).toInt(d.gradientAngle), 0, 360);
    s.padding = std::clamp(json.value(QStringLiteral("padding")).toInt(d.padding), 16, 200);
    s.cornerRadius = std::clamp(json.value(QStringLiteral("cornerRadius")).toInt(d.cornerRadius), 0, 40);
    s.shadowEnabled = json.value(QStringLiteral("shadowEnabled")).toBool(d.shadowEnabled);
    s.shadowBlur = std::clamp(json.value(QStringLiteral("shadowBlur")).toInt(d.shadowBlur), 0, 100);
    s.shadowOffsetX = std::clamp(json.value(QStringLiteral("shadowOffsetX")).toInt(d.shadowOffsetX), -50, 50);
    s.shadowOffsetY = std::clamp(json.value(QStringLiteral("shadowOffsetY")).toInt(d.shadowOffsetY), -50, 50);
    s.shadowColor = colorOr(json, "shadowColor", d.shadowColor);
    s.aspectRatio = static_cast<BeautifyAspectRatio>(
        std::clamp(json.value(QStringLiteral("aspectRatio")).toInt(static_cast<int>(d.aspectRatio)), 0, 5));
    return s;
}

// The list stored under key. A value that is there but not a JSON array is
// damaged: it reads as empty, with a warning, and *damaged is set.
QJsonArray readArray(const QSettings& settings, const char* key, bool* damaged = nullptr)
{
    if (damaged) *damaged = false;
    const QString text = settings.value(QLatin1String(key)).toString();
    if (text.isEmpty()) return {};
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isArray()) {
        qWarning() << "BeautifySettingsManager: ignoring damaged" << key << "-"
                   << (error.error != QJsonParseError::NoError ? error.errorString() : QStringLiteral("not a list"))
                   << "at offset" << error.offset;
        if (damaged) *damaged = true;
        return {};
    }
    return document.array();
}

} // namespace

QVector<SnapTray::NamedFrameStyle> BeautifySettingsManager::loadFrameStyles() const
{
    auto settings = SnapTray::getSettings();
    QVector<SnapTray::NamedFrameStyle> styles;
    const auto add = [&styles](const QString& name, const SnapTray::FrameStyle& style) {
        const QString trimmed = name.trimmed();
        if (!trimmed.isEmpty() && styles.size() < kMaxCustomStyles) {
            styles.append({trimmed, style});
        }
    };
    if (settings.contains(QLatin1String(kKeyFrameStyles))) {
        for (const QJsonValue& value : readArray(settings, kKeyFrameStyles)) {
            const QJsonObject json = value.toObject();
            const QString name = json.value(QStringLiteral("name")).toString();
            if (name.trimmed().isEmpty()) continue;
            const QJsonValue style = json.value(QStringLiteral("style"));
            // Without its look, an entry would come back as the default look
            // under the user's name and be saved that way.
            if (!style.isObject()) {
                qWarning() << "BeautifySettingsManager: skipping saved style" << name << "without a look";
                continue;
            }
            add(name, SnapTray::FrameStyle::fromJson(style.toObject()));
        }
        return styles;
    }
    for (const QJsonValue& value : readArray(settings, kKeyCustomStyles)) {
        const QJsonObject json = value.toObject();
        add(json.value(QStringLiteral("name")).toString(),
            SnapTray::FrameStyle::fromBeautify(legacyStyleFromJson(json)));
    }
    return styles;
}

void BeautifySettingsManager::saveFrameStyles(const QVector<SnapTray::NamedFrameStyle>& styles)
{
    QJsonArray array;
    for (const auto& style : styles) {
        const QString name = style.name.trimmed();
        if (!name.isEmpty() && array.size() < kMaxCustomStyles) {
            array.append(QJsonObject{{QStringLiteral("name"), name}, {QStringLiteral("style"), style.style.toJson()}});
        }
    }
    // Kept even when empty: a missing key would bring the old styles back.
    auto settings = SnapTray::getSettings();
    // A damaged list read as empty; keep its text before it is overwritten.
    bool damaged = false;
    readArray(settings, kKeyFrameStyles, &damaged);
    if (damaged) {
        settings.setValue(QLatin1String(kKeyFrameStylesDamaged), settings.value(QLatin1String(kKeyFrameStyles)));
    }
    settings.setValue(QLatin1String(kKeyFrameStyles),
                      QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
}
