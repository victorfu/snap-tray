#include "qml/BeautifyPanelBackend.h"

#include "beautify/BeautifyRenderer.h"
#include "beautify/FrameStyleLibrary.h"
#include "utils/CoordinateHelper.h"
#include "settings/BeautifySettingsManager.h"

#include <QCoreApplication>
#include <QList>
#include <QColorDialog>
#include "beautify/BeautifyBackgroundImage.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>

#include <algorithm>
#include <iterator>

namespace SnapTray {

namespace {

QString beautifyText(const char* sourceText)
{
    return QCoreApplication::translate("BeautifyPanel", sourceText);
}

// A whole look for the screenshot inset (#227): padding, corners and shadow
// together. Applying one leaves the background and ratio as they are.
struct BeautifyStylePreset {
    const char* name; // translated in the "BeautifyPanel" context
    int padding;
    int cornerRadius;
    bool shadowEnabled;
    int shadowBlur;

    bool matches(const BeautifySettings& s) const
    {
        return s.padding == padding && s.cornerRadius == cornerRadius
            && s.shadowEnabled == shadowEnabled
            && (!shadowEnabled || s.shadowBlur == shadowBlur);
    }
};

// "Standard" is the BeautifySettings default look.
constexpr BeautifyStylePreset kStylePresets[] = {
    {QT_TRANSLATE_NOOP("BeautifyPanel", "Compact"), 32, 8, true, 24},
    {QT_TRANSLATE_NOOP("BeautifyPanel", "Standard"), 64, 12, true, 40},
    {QT_TRANSLATE_NOOP("BeautifyPanel", "Spacious"), 128, 16, true, 60},
    {QT_TRANSLATE_NOOP("BeautifyPanel", "Flat"), 64, 0, false, 40},
};
constexpr int kStyleCount = int(std::size(kStylePresets));

// The panel's control ranges, in logical pixels (as BeautifySettingsManager
// clamps the stored values).
constexpr int kMinPadding = 16;
constexpr int kMaxPadding = 200;
constexpr int kMaxCornerRadius = 40;
constexpr int kMaxShadowBlur = 100;
constexpr int kMaxShadowOffset = 50;

// The parts of a look the panel shows; a saved style matches when they agree.
bool sameLook(const BeautifySettings& a, const BeautifySettings& b)
{
    if (a.alignment != b.alignment || a.backgroundType != b.backgroundType || a.padding != b.padding
        || a.cornerRadius != b.cornerRadius || a.shadowEnabled != b.shadowEnabled
        || a.borderEnabled != b.borderEnabled || a.aspectRatio != b.aspectRatio) {
        return false;
    }
    if (a.shadowEnabled && a.shadowBlur != b.shadowBlur) {
        return false;
    }
    if (a.borderEnabled && (a.borderWidth != b.borderWidth || a.borderColor != b.borderColor)) {
        return false;
    }
    if (a.backgroundType == BeautifyBackgroundType::Image) return a.backgroundImagePath == b.backgroundImagePath;
    if (a.backgroundType == BeautifyBackgroundType::Transparent) return true;
    if (a.backgroundType == BeautifyBackgroundType::Solid) {
        return a.backgroundColor == b.backgroundColor;
    }
    return a.gradientStartColor == b.gradientStartColor && a.gradientEndColor == b.gradientEndColor;
}

} // namespace

BeautifyPanelBackend::BeautifyPanelBackend(QObject* parent, bool previewActive)
    : QObject(parent)
    , m_imageWatcher(new QFileSystemWatcher(this))
    , m_previewActive(previewActive)
    , m_previewTimer(new QTimer(this))
{
    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(40);
    connect(m_previewTimer, &QTimer::timeout, this, [this]() {
        ++m_previewRevision;
        emit previewRevisionChanged();
    });

    connect(m_imageWatcher, &QFileSystemWatcher::fileChanged, this, &BeautifyPanelBackend::reloadBackground);
    connect(m_imageWatcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        // Atomic replacement or recreation can remove the file watch.
        if (!m_imageWatcher->files().contains(m_settings.imageSourcePath())) reloadBackground();
    });
    rebuildPresetModel();
    connect(this, &BeautifyPanelBackend::settingsStateChanged,
            this, &BeautifyPanelBackend::customStyleStateChanged);
    connect(this, &BeautifyPanelBackend::customStylesChanged,
            this, &BeautifyPanelBackend::customStyleStateChanged);
    // One list for every pin window's panel and the recording editor (#269).
    connect(&FrameStyleLibrary::instance(), &FrameStyleLibrary::stylesChanged,
            this, &BeautifyPanelBackend::customStylesChanged);
    setSettings(BeautifySettingsManager::instance().loadSettings());
}

BeautifyPanelBackend::~BeautifyPanelBackend() = default;

void BeautifyPanelBackend::setSourcePixmap(const QPixmap& pixmap)
{
    if (m_sourceCacheKey == pixmap.cacheKey()) return;
    m_sourceCacheKey = pixmap.cacheKey();
    m_sourcePixmap = BeautifyRenderer::previewSource(pixmap);
    // Four style cards share one bounded proxy. Slider changes never rescale the source.
    constexpr QSize kSampleSize(320, 180);
    m_sample = pixmap.isNull() ? QImage{} : m_sourcePixmap.scaled(kSampleSize, Qt::KeepAspectRatio).toImage();
    m_sample.setDevicePixelRatio(1);
    emit sampleChanged();
    schedulePreviewUpdate();
}

BeautifySettings BeautifyPanelBackend::settingsFor(const FrameStyle& style) const
{
    // Screenshot Beautify works in fixed pixels, like its built-in styles and
    // sliders, so a saved style always means the same pixels here whatever
    // the screenshot's size. Only the recording frame scales a style with the
    // picture (#269). The reference size keeps styles saved before #269 exact.
    BeautifySettings s = style.toBeautify(FrameStyle::kReferenceShortSide);
    s.padding = std::clamp(s.padding, kMinPadding, kMaxPadding);
    s.cornerRadius = std::clamp(s.cornerRadius, 0, kMaxCornerRadius);
    s.shadowBlur = std::clamp(s.shadowBlur, 0, kMaxShadowBlur);
    s.shadowOffsetX = std::clamp(s.shadowOffsetX, -kMaxShadowOffset, kMaxShadowOffset);
    s.shadowOffsetY = std::clamp(s.shadowOffsetY, -kMaxShadowOffset, kMaxShadowOffset);
    s.borderWidth = std::clamp(s.borderWidth, BeautifySettingsManager::kMinBorderWidth,
                               BeautifySettingsManager::kMaxBorderWidth);
    return s;
}

BeautifySettings BeautifyPanelBackend::draftSettings() const
{
    if (m_originalLook) return *m_originalLook;
    auto draft = m_settings;
    // The original can outlive its Library entry. While decoding or showing
    // a different background type it is held separately from the preview.
    if (!m_historyBackground.isEmpty()) draft.backgroundImageData = m_historyBackground;
    return draft;
}

void BeautifyPanelBackend::setSettings(const BeautifySettings& settings)
{
    m_originalLook.reset();
    cancelStyleUpdate();
    m_settings = settings;
    // A reopened history entry brings its background with it: the entry can
    // be pruned while its pin stays open.
    m_historyBackground = settings.historyBackgroundPath.isEmpty() ? QByteArray() : settings.backgroundImageData;
    reloadBackground();
}

void BeautifyPanelBackend::adoptPreview(const BeautifyPanelBackend& editor)
{
    // An image can change on disk between Apply and Copy. Transfer the exact
    // displayed snapshot so the next action needs neither a reload nor a wait.
    if (!editor.imageBackground() || !editor.imageReady()) {
        setSettings(editor.draftSettings());
        return;
    }
    ++m_imageRevision;
    m_originalLook.reset();
    cancelStyleUpdate();
    const auto watched = m_imageWatcher->files() + m_imageWatcher->directories();
    if (!watched.isEmpty()) m_imageWatcher->removePaths(watched);
    m_settings = editor.draftSettings();
    m_backgroundPreview = editor.backgroundPreview();
    m_originalBackgroundSize = editor.originalBackgroundSize();
    m_historyBackground = m_settings.backgroundImageData;
    commitSettingsChange();
}

int BeautifyPanelBackend::backgroundType() const
{
    return static_cast<int>(m_settings.backgroundType);
}

void BeautifyPanelBackend::setBackgroundType(int type)
{
    const auto bounded = qBound(0, type, int(BeautifyBackgroundType::Image));
    const auto newType = static_cast<BeautifyBackgroundType>(bounded);
    if (m_settings.backgroundType == newType) {
        return;
    }

    m_settings.backgroundType = newType;
    reloadBackground();
}

void BeautifyPanelBackend::setAlignment(int anchor)
{
    if (anchor < 0 || anchor > int(BeautifyAlignment::BottomRight) || anchor == alignment()) return;
    m_settings.alignment = BeautifyAlignment(anchor);
    commitSettingsChange();
}

void BeautifyPanelBackend::pickBackgroundImage()
{
    const QPointer<BeautifyPanelBackend> guard(this);
    const QString path = QFileDialog::getOpenFileName(nullptr, beautifyText("Select Background Image"),
        m_settings.backgroundImagePath, beautifyText("Images") + QStringLiteral(" (*.png *.jpg *.jpeg *.jfif)"));
    if (!guard || path.isEmpty()) return;
    auto look = m_settings;
    look.backgroundImagePath = path;
    look.backgroundType = BeautifyBackgroundType::Image;
    previewFile(look);
}

void BeautifyPanelBackend::previewFile(const BeautifySettings& look)
{
    if (replacingImage()) return;
    if (!m_settings.historyBackgroundPath.isEmpty()) m_originalLook = draftSettings();
    m_settings = look;
    m_settings.historyBackgroundPath.clear();
    m_historyBackground.clear();
    reloadBackground();
}

void BeautifyPanelBackend::finishReplacement(bool accept)
{
    if (!m_originalLook) return;
    if (!accept) {
        const auto original = *m_originalLook;
        setSettings(original);
    } else if (imageReady() && QFileInfo(m_settings.backgroundImagePath).isReadable()) {
        m_originalLook.reset();
        commitSettingsChange();
    }
}

QString BeautifyPanelBackend::outputSize() const
{
    if (m_sourcePixmap.isNull()) return {};
    const auto dpr = m_sourcePixmap.devicePixelRatio();
    const auto logical = CoordinateHelper::toLogical(m_sourcePixmap.size(), dpr);
    const auto pixels = CoordinateHelper::toPhysical(BeautifyRenderer::calculateOutputSize(logical, m_settings), dpr);
    return QStringLiteral("%1 × %2 px").arg(pixels.width()).arg(pixels.height());
}

bool BeautifyPanelBackend::imageReady() const
{
    return m_settings.backgroundType != BeautifyBackgroundType::Image || !m_backgroundPreview.isNull();
}

QString BeautifyPanelBackend::imageStatus() const
{
    if (!historySnapshot() && m_settings.backgroundImagePath.isEmpty()) return beautifyText("Choose an image");
    if (m_imageLoading) return beautifyText("Loading image…");
    if (!imageReady()) return beautifyText("Image unavailable. Choose another image.");
    return QFileInfo(m_settings.backgroundImagePath).fileName();
}

void BeautifyPanelBackend::setPreviewActive(bool active)
{
    if (m_previewActive == active) return;
    m_previewActive = active;
    if (imageBackground()) reloadBackground();
}

void BeautifyPanelBackend::reloadBackground()
{
    ++m_imageRevision;
    m_backgroundPreview = {};
    m_settings.backgroundImageData.clear();
    const auto watched = m_imageWatcher->files() + m_imageWatcher->directories();
    if (!watched.isEmpty()) m_imageWatcher->removePaths(watched);
    if (m_previewActive && imageBackground() && !m_historyBackground.isEmpty()) {
        // Nothing to watch: the snapshot cannot change.
        if (!m_imageLoading) startBackgroundLoad();
    } else if (m_previewActive && imageBackground() && !m_settings.imageSourcePath().isEmpty()) {
        const QFileInfo file(m_settings.imageSourcePath());
        m_imageWatcher->addPath(file.absolutePath());
        if (file.isFile()) m_imageWatcher->addPath(file.absoluteFilePath());
        if (!m_imageLoading) startBackgroundLoad();
    }
    commitSettingsChange();
}

void BeautifyPanelBackend::startBackgroundLoad()
{
    using Preview = BeautifyBackgroundImage::Preview;
    const auto revision = m_imageRevision;
    m_imageLoading = true;
    auto* watcher = new QFutureWatcher<Preview>(this);
    connect(watcher, &QFutureWatcher<Preview>::finished, this, [this, watcher, revision] {
        watcher->deleteLater();
        m_imageLoading = false;
        if (revision == m_imageRevision) {
            const Preview result = watcher->result();
            m_backgroundPreview = result.thumbnail;
            m_originalBackgroundSize = result.originalSize;
            m_settings.backgroundImageData = result.original;
            if (historySnapshot()) m_historyBackground = result.original;
        } else if (m_previewActive && imageBackground()
                   && (!m_historyBackground.isEmpty() || !m_settings.imageSourcePath().isEmpty())) {
            startBackgroundLoad();
        }
        commitSettingsChange();
    });
    watcher->setFuture(m_historyBackground.isEmpty()
        ? QtConcurrent::run(BeautifyBackgroundImage::loadPreview, m_settings.imageSourcePath())
        : QtConcurrent::run(BeautifyBackgroundImage::previewFromOriginal, m_historyBackground));
}

QColor BeautifyPanelBackend::primaryColor() const
{
    if (m_settings.backgroundType == BeautifyBackgroundType::Transparent ||
        m_settings.backgroundType == BeautifyBackgroundType::Image) return Qt::transparent;
    return m_settings.backgroundType == BeautifyBackgroundType::Solid
        ? m_settings.backgroundColor
        : m_settings.gradientStartColor;
}

QColor BeautifyPanelBackend::secondaryColor() const
{
    return m_settings.gradientEndColor;
}

bool BeautifyPanelBackend::secondaryColorVisible() const
{
    return m_settings.backgroundType == BeautifyBackgroundType::LinearGradient
        || m_settings.backgroundType == BeautifyBackgroundType::RadialGradient;
}

void BeautifyPanelBackend::setPadding(int padding)
{
    padding = qBound(kMinPadding, padding, kMaxPadding);
    if (m_settings.padding == padding) {
        return;
    }

    m_settings.padding = padding;
    commitSettingsChange();
}

void BeautifyPanelBackend::setCornerRadius(int radius)
{
    radius = qBound(0, radius, kMaxCornerRadius);
    if (m_settings.cornerRadius == radius) {
        return;
    }

    m_settings.cornerRadius = radius;
    commitSettingsChange();
}

int BeautifyPanelBackend::aspectRatio() const
{
    return static_cast<int>(m_settings.aspectRatio);
}

void BeautifyPanelBackend::setAspectRatio(int ratio)
{
    const auto bounded = qBound(0, ratio, 5);
    const auto newRatio = static_cast<BeautifyAspectRatio>(bounded);
    if (m_settings.aspectRatio == newRatio) {
        return;
    }

    m_settings.aspectRatio = newRatio;
    commitSettingsChange();
}

void BeautifyPanelBackend::setShadowEnabled(bool enabled)
{
    if (m_settings.shadowEnabled == enabled) {
        return;
    }

    m_settings.shadowEnabled = enabled;
    commitSettingsChange();
}

void BeautifyPanelBackend::setShadowBlur(int blur)
{
    blur = qBound(0, blur, kMaxShadowBlur);
    if (m_settings.shadowBlur == blur) {
        return;
    }

    m_settings.shadowBlur = blur;
    commitSettingsChange();
}

void BeautifyPanelBackend::setBorderEnabled(bool enabled)
{
    if (m_settings.borderEnabled == enabled) {
        return;
    }

    m_settings.borderEnabled = enabled;
    commitSettingsChange();
}

QVariantList BeautifyPanelBackend::backgroundTypeModel() const
{
    return {
        QVariantMap{{QStringLiteral("text"), beautifyText("Solid")}, {QStringLiteral("value"), 0}},
        QVariantMap{{QStringLiteral("text"), beautifyText("Linear Gradient")}, {QStringLiteral("value"), 1}},
        QVariantMap{{QStringLiteral("text"), beautifyText("Radial Gradient")}, {QStringLiteral("value"), 2}},
        QVariantMap{{QStringLiteral("text"), beautifyText("Transparent")}, {QStringLiteral("value"), 3}},
        QVariantMap{{QStringLiteral("text"), beautifyText("Image")}, {QStringLiteral("value"), 4}},
    };
}

QVariantList BeautifyPanelBackend::aspectRatioModel() const
{
    return {
        QVariantMap{{QStringLiteral("text"), beautifyText("Auto")}, {QStringLiteral("value"), 0}},
        QVariantMap{{QStringLiteral("text"), QStringLiteral("1:1")}, {QStringLiteral("value"), 1}},
        QVariantMap{{QStringLiteral("text"), QStringLiteral("16:9")}, {QStringLiteral("value"), 2}},
        QVariantMap{{QStringLiteral("text"), QStringLiteral("4:3")}, {QStringLiteral("value"), 3}},
        QVariantMap{{QStringLiteral("text"), QStringLiteral("9:16")}, {QStringLiteral("value"), 4}},
        QVariantMap{{QStringLiteral("text"), QStringLiteral("2:1")}, {QStringLiteral("value"), 5}},
    };
}

void BeautifyPanelBackend::applyPreset(int index)
{
    const auto presets = beautifyPresets();
    if (index < 0 || index >= presets.size()) {
        return;
    }

    const auto& preset = presets.at(index);
    m_settings.backgroundType = BeautifyBackgroundType::LinearGradient;
    m_settings.gradientStartColor = preset.gradientStart;
    m_settings.gradientEndColor = preset.gradientEnd;
    m_settings.gradientAngle = preset.gradientAngle;
    reloadBackground();
}

QVariantList BeautifyPanelBackend::styleModel() const
{
    QVariantList model;
    for (const auto& style : kStylePresets) {
        model.append(QVariantMap{
            {QStringLiteral("name"), beautifyText(style.name)},
            {QStringLiteral("padding"), style.padding},
            {QStringLiteral("cornerRadius"), style.cornerRadius},
            {QStringLiteral("shadowEnabled"), style.shadowEnabled},
            {QStringLiteral("shadowBlur"), style.shadowBlur},
        });
    }
    return model;
}

int BeautifyPanelBackend::currentStyle() const
{
    for (int i = 0; i < kStyleCount; ++i) {
        if (kStylePresets[i].matches(m_settings)) {
            return i;
        }
    }
    return -1;
}

int BeautifyPanelBackend::currentPreset() const
{
    if (m_settings.backgroundType != BeautifyBackgroundType::LinearGradient) {
        return -1;
    }
    const auto presets = beautifyPresets();
    for (int i = 0; i < presets.size(); ++i) {
        const auto& preset = presets.at(i);
        if (preset.gradientStart == m_settings.gradientStartColor
            && preset.gradientEnd == m_settings.gradientEndColor) {
            return i;
        }
    }
    return -1;
}

void BeautifyPanelBackend::applyStyle(int index)
{
    if (index < 0 || index >= kStyleCount) {
        return;
    }

    const auto& style = kStylePresets[index];
    if (style.matches(m_settings)) {
        return;
    }
    m_settings.padding = style.padding;
    m_settings.cornerRadius = style.cornerRadius;
    m_settings.shadowEnabled = style.shadowEnabled;
    m_settings.shadowBlur = style.shadowBlur;
    commitSettingsChange();
}

QVariantList BeautifyPanelBackend::customStyleModel() const
{
    QVariantList model;
    for (const auto& style : FrameStyleLibrary::instance().styles()) {
        const BeautifySettings look = settingsFor(style.style);
        const bool solid = look.backgroundType == BeautifyBackgroundType::Solid;
        const bool colorBackground = look.backgroundType != BeautifyBackgroundType::Image
            && look.backgroundType != BeautifyBackgroundType::Transparent;
        QColor start = solid ? look.backgroundColor : look.gradientStartColor;
        QColor end = solid ? look.backgroundColor : look.gradientEndColor;
        if (!colorBackground) start = end = Qt::transparent;
        model.append(QVariantMap{
            {QStringLiteral("name"), style.name},
            {QStringLiteral("padding"), look.padding},
            {QStringLiteral("cornerRadius"), look.cornerRadius},
            {QStringLiteral("shadowEnabled"), look.shadowEnabled},
            {QStringLiteral("shadowBlur"), look.shadowBlur},
            {QStringLiteral("startColor"), start},
            {QStringLiteral("endColor"), end},
        });
    }
    return model;
}

int BeautifyPanelBackend::currentCustomStyle() const
{
    if (!canSaveStyle()) return -1;
    const auto& styles = FrameStyleLibrary::instance().styles();
    for (int i = 0; i < styles.size(); ++i) {
        if (sameLook(settingsFor(styles.at(i).style), m_settings)) {
            return i;
        }
    }
    return -1;
}

bool BeautifyPanelBackend::customStylesFull() const
{
    return FrameStyleLibrary::instance().isFull();
}

int BeautifyPanelBackend::maxCustomStyles() const
{
    return FrameStyleLibrary::maxStyles();
}

QString BeautifyPanelBackend::suggestedCustomStyleName() const
{
    return FrameStyleLibrary::instance().suggestedName();
}

bool BeautifyPanelBackend::canSaveStyle() const
{
    return !replacingImage() && (!imageBackground() || (imageReady() && !historySnapshot()
        && QFileInfo(m_settings.backgroundImagePath).isReadable()));
}

FrameStyle BeautifyPanelBackend::currentFrame() const
{
    auto style = FrameStyle::fromBeautify(m_settings, FrameStyle::kReferenceShortSide);
    if (!imageBackground()) style.backgroundImagePath.clear();
    return style;
}

bool BeautifyPanelBackend::saveCustomStyle(const QString& name)
{
    return canSaveStyle() && !customStyleNameTaken(name)
        && FrameStyleLibrary::instance().save(name, currentFrame());
}

bool BeautifyPanelBackend::beginStyleUpdate(const QString& name)
{
    cancelStyleUpdate();
    if (!canSaveStyle() || !customStyleNameTaken(name)) return false;
    m_updateName = name.trimmed();
    m_updateRevision = FrameStyleLibrary::instance().revision();
    m_updateImageRevision = m_imageRevision;
    return true;
}

bool BeautifyPanelBackend::confirmStyleUpdate()
{
    const QString name = m_updateName;
    cancelStyleUpdate();
    return !name.isEmpty() && canSaveStyle() && m_updateImageRevision == m_imageRevision
        && FrameStyleLibrary::instance().replace(name, m_updateRevision, currentFrame());
}

void BeautifyPanelBackend::applyCustomStyle(int index)
{
    const auto& styles = FrameStyleLibrary::instance().styles();
    if (index < 0 || index >= styles.size()) {
        return;
    }
    auto look = settingsFor(styles.at(index).style);
    if (look.backgroundType == BeautifyBackgroundType::Image) {
        previewFile(look);
    } else {
        look.historyBackgroundPath = m_settings.historyBackgroundPath;
        look.backgroundImageData = m_historyBackground;
        setSettings(look);
    }
}

void BeautifyPanelBackend::deleteCustomStyle(int index)
{
    FrameStyleLibrary::instance().remove(index);
}

bool BeautifyPanelBackend::customStyleNameTaken(const QString& name, int exceptIndex) const
{
    return FrameStyleLibrary::instance().nameTaken(name, exceptIndex);
}

bool BeautifyPanelBackend::renameCustomStyle(int index, const QString& name)
{
    return FrameStyleLibrary::instance().rename(index, name);
}

void BeautifyPanelBackend::pickPrimaryColor()
{
    const QPointer<BeautifyPanelBackend> guard(this);
    const QColor initial = primaryColor();
    const QColor selected = QColorDialog::getColor(
        initial,
        nullptr,
        beautifyText("Select Color"),
        QColorDialog::ShowAlphaChannel);
    if (!guard || !selected.isValid()) {
        return;
    }

    if (m_settings.backgroundType == BeautifyBackgroundType::Solid) {
        m_settings.backgroundColor = selected;
    } else {
        m_settings.gradientStartColor = selected;
    }
    commitSettingsChange();
}

void BeautifyPanelBackend::pickSecondaryColor()
{
    const QPointer<BeautifyPanelBackend> guard(this);
    const QColor selected = QColorDialog::getColor(
        m_settings.gradientEndColor,
        nullptr,
        beautifyText("Select Color"),
        QColorDialog::ShowAlphaChannel);
    if (!guard || !selected.isValid()) {
        return;
    }

    m_settings.gradientEndColor = selected;
    commitSettingsChange();
}

void BeautifyPanelBackend::requestCopy()
{
    if (!imageReady() || replacingImage()) return;
    emit copyRequested(draftSettings());
}

void BeautifyPanelBackend::requestSave()
{
    if (!imageReady() || replacingImage()) return;
    emit saveRequested(draftSettings());
}

void BeautifyPanelBackend::requestExport()
{
    if (!imageReady() || replacingImage()) return;
    emit exportRequested(draftSettings());
}

void BeautifyPanelBackend::requestClose()
{
    emit closeRequested();
}

void BeautifyPanelBackend::rebuildPresetModel()
{
    m_presetModel.clear();
    const auto presets = beautifyPresets();
    m_presetModel.reserve(presets.size());
    for (const auto& preset : presets) {
        QVariantMap entry;
        entry[QStringLiteral("name")] = beautifyText(qPrintable(preset.name));
        entry[QStringLiteral("startColor")] = preset.gradientStart;
        entry[QStringLiteral("endColor")] = preset.gradientEnd;
        m_presetModel.append(entry);
    }
    emit presetModelChanged();
}

void BeautifyPanelBackend::schedulePreviewUpdate()
{
    m_previewTimer->start();
}

void BeautifyPanelBackend::beginLookHistory()
{
    m_looks = {draftSettings()};
    m_historyIndex = 0;
    emit lookHistoryChanged();
}

void BeautifyPanelBackend::stepLook(int direction)
{
    if (replacingImage() || (direction == -1 ? !canUndoLook() : direction != 1 || !canRedoLook())) return;
    m_historyIndex += direction;
    m_restoringLook = true;
    setSettings(m_looks.at(m_historyIndex));
    m_restoringLook = false;
    emit lookHistoryChanged();
}

void BeautifyPanelBackend::resetLook()
{
    setSettings(BeautifySettings{});
}

void BeautifyPanelBackend::commitSettingsChange()
{
    if (m_historyIndex >= 0 && !m_restoringLook && !replacingImage()
        && !sameLook(m_looks.at(m_historyIndex), m_settings)) {
        constexpr int kMaxLooks = 64;
        m_looks.resize(m_historyIndex + 1);
        m_looks.append(draftSettings());
        if (m_looks.size() > kMaxLooks) m_looks.removeFirst();
        m_historyIndex = m_looks.size() - 1;
        emit lookHistoryChanged();
    }
    emit settingsStateChanged();
    schedulePreviewUpdate();
}

} // namespace SnapTray
