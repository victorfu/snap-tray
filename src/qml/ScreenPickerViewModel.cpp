#include "qml/ScreenPickerViewModel.h"
#include "recording/KeyProbe.h"
#include "qml/RecordingPrompter.h"

#include "qml/DialogImageProvider.h"
#include "recording/RecordingAudioStatus.h"
#include "recording/ScreenSourceService.h"
#include "settings/RecordingSettingsManager.h"
#include "PlatformFeatures.h"

#include "../platform/WindowLevel.h"
#include <QApplication>
#include <QLabel>
#include <QWindow>
#include <algorithm>
#include <memory>

#include <QScreen>
#include <QVariantMap>
#include <utility>

namespace SnapTray {

namespace {

constexpr int kOutputFormatGif = 1;
constexpr int kOutputFormatWebP = 2;

const char* outputFormatName(int format)
{
    switch (format) {
    case kOutputFormatGif: return "GIF";
    case kOutputFormatWebP: return "WebP";
    default: return "MP4";
    }
}

struct MonitorStatusText {
    SnapTray::AudioLevelMonitor::State state;
    const char* text;
};

constexpr MonitorStatusText kMonitorStatusTexts[] = {
    {SnapTray::AudioLevelMonitor::State::Idle, ""},
    {SnapTray::AudioLevelMonitor::State::WaitingForPermission,
     QT_TRANSLATE_NOOP("SnapTray::ScreenPickerViewModel", "Waiting for microphone permission...")},
    {SnapTray::AudioLevelMonitor::State::Listening,
     QT_TRANSLATE_NOOP("SnapTray::ScreenPickerViewModel", "Speak to test the microphone")},
    {SnapTray::AudioLevelMonitor::State::PermissionDenied,
     QT_TRANSLATE_NOOP("SnapTray::ScreenPickerViewModel", "Microphone permission denied")},
    {SnapTray::AudioLevelMonitor::State::DeviceMissing,
     QT_TRANSLATE_NOOP("SnapTray::ScreenPickerViewModel", "Selected microphone not found")},
    {SnapTray::AudioLevelMonitor::State::Unavailable,
     QT_TRANSLATE_NOOP("SnapTray::ScreenPickerViewModel", "Microphone unavailable")},
};

} // namespace

ScreenPickerViewModel::ScreenPickerViewModel(QObject* parent)
    : QObject(parent)
{
    loadAudioSettings();
    connect(&RecordingSettingsManager::instance(), &RecordingSettingsManager::keepProjectsChanged,
            this, &ScreenPickerViewModel::recordingModeChanged);
    connect(this, &ScreenPickerViewModel::devicesChanged, this, &ScreenPickerViewModel::selectionChanged);
    connect(this, &ScreenPickerViewModel::audioSettingsChanged, this, &ScreenPickerViewModel::selectionChanged);
    connect(this, &ScreenPickerViewModel::recordingModeChanged, this, &ScreenPickerViewModel::selectionChanged);
    connect(this, &ScreenPickerViewModel::microphoneTestChanged, this, &ScreenPickerViewModel::selectionChanged);
    connect(&m_levelMonitor, &AudioLevelMonitor::stateChanged,
            this, &ScreenPickerViewModel::microphoneTestChanged);
    connect(&m_levelMonitor, &AudioLevelMonitor::levelChanged,
            this, &ScreenPickerViewModel::microphoneLevelChanged);
}

ScreenPickerViewModel::ScreenPickerViewModel(const QVector<ScreenSourceInfo>& sources,
                                             QObject* parent)
    : ScreenPickerViewModel(parent)
{
    setSources(sources);
}

ScreenPickerViewModel::~ScreenPickerViewModel()
{
    finish();
}

void ScreenPickerViewModel::loadAudioSettings()
{
    const auto& settings = RecordingSettingsManager::instance();
    const bool enabled = settings.audioEnabled();
    const int source = settings.audioSource();
    m_microphoneEnabled = enabled && (source == kAudioSourceMicrophone || source == kAudioSourceBoth);
    m_systemAudioEnabled = enabled && (source == kAudioSourceSystem || source == kAudioSourceBoth);
    m_selectedDevice = settings.audioDevice();
}

void ScreenPickerViewModel::saveAudioSettings()
{
    auto& settings = RecordingSettingsManager::instance();
    settings.setAudioEnabled(m_microphoneEnabled || m_systemAudioEnabled);
    if (m_microphoneEnabled && m_systemAudioEnabled) {
        settings.setAudioSource(kAudioSourceBoth);
    } else if (m_microphoneEnabled) {
        settings.setAudioSource(kAudioSourceMicrophone);
    } else if (m_systemAudioEnabled) {
        settings.setAudioSource(kAudioSourceSystem);
    }
    settings.setAudioDevice(m_selectedDevice);
    emit audioSettingsChanged();
}

void ScreenPickerViewModel::setMicrophoneEnabled(bool enabled)
{
    if (m_microphoneEnabled == enabled) return;
    m_microphoneEnabled = enabled;
    if (!enabled) stopMicrophoneTest();
    else if (m_devicesLoaded && deviceMissing()) loadDevices();
    saveAudioSettings();
}

void ScreenPickerViewModel::setSystemAudioEnabled(bool enabled)
{
    if (m_systemAudioEnabled == enabled) return;
    m_systemAudioEnabled = enabled;
    saveAudioSettings();
}

void ScreenPickerViewModel::setSelectedDevice(const QString& deviceId)
{
    if (m_selectedDevice == deviceId) return;
    stopMicrophoneTest();
    m_selectedDevice = deviceId;
    if (m_devicesLoaded && deviceMissing()) loadDevices();
    saveAudioSettings();
}

bool ScreenPickerViewModel::outputHasAudio() const
{
    const auto& settings = RecordingSettingsManager::instance();
    return recordingModeSupported() && recordingCapturesAudio(settings.outputFormat(), editMode());
}

bool ScreenPickerViewModel::recordingModeSupported() const
{
    return !PlatformFeatures::instance().capabilities().recordingDirectMp4Only;
}

bool ScreenPickerViewModel::editMode() const
{
    return recordingModeSupported() && RecordingSettingsManager::instance().showPreview();
}

void ScreenPickerViewModel::setEditMode(bool edit)
{
    if (!recordingModeSupported() || editMode() == edit) return;
    RecordingSettingsManager::instance().setShowPreview(edit);
    if (!outputHasAudio()) stopMicrophoneTest();
    emit recordingModeChanged();
}

int ScreenPickerViewModel::quickSaveAction() const
{
    return RecordingSettingsManager::instance().quickSaveAction();
}

void ScreenPickerViewModel::setQuickSaveAction(int action)
{
    if (quickSaveAction() == action) return;
    RecordingSettingsManager::instance().setQuickSaveAction(action);
    emit recordingModeChanged();
}

bool ScreenPickerViewModel::preselectArea() const
{
    return RecordingSettingsManager::instance().preselectArea();
}

bool ScreenPickerViewModel::autoZoomOnOpen() const
{
    return RecordingSettingsManager::instance().autoZoomOnOpen();
}

void ScreenPickerViewModel::setPreselectArea(bool value)
{
    if (preselectArea() == value) return;
    RecordingSettingsManager::instance().setPreselectArea(value);
    emit recordingModeChanged();
}

void ScreenPickerViewModel::setAutoZoomOnOpen(bool value)
{
    if (autoZoomOnOpen() == value) return;
    RecordingSettingsManager::instance().setAutoZoomOnOpen(value);
    emit recordingModeChanged();
}

QString ScreenPickerViewModel::outputSummary() const
{
    const auto& settings = RecordingSettingsManager::instance();
    const QString format = QString::fromLatin1(outputFormatName(recordingModeSupported() ? settings.outputFormat() : 0));
    const QString preview = editMode()
        ? tr("Preview after recording")
        : tr("Saved without preview");
    const QString countdown = settings.countdownEnabled() && settings.countdownSeconds() > 0
        ? tr("Countdown: %1 s").arg(settings.countdownSeconds())
        : tr("No countdown");
    return QStringLiteral("%1 · %2 FPS · %3 · %4").arg(format).arg(settings.frameRate()).arg(preview, countdown);
}

QString ScreenPickerViewModel::audioNote() const
{
    const auto& settings = RecordingSettingsManager::instance();
    if (!recordingModeSupported()) return {};
    if (!outputHasAudio()) {
        return tr("GIF and WebP recordings have no sound. Turn on preview or choose MP4 to record audio.");
    }
    if (editMode() && settings.outputFormat() != 0) {
        return tr("Audio is recorded for the preview; GIF and WebP exports are silent.");
    }
    return {};
}

bool ScreenPickerViewModel::showSetupBeforeRecording() const
{
    return RecordingSettingsManager::instance().showSetupBeforeRecording();
}

void ScreenPickerViewModel::setShowSetupBeforeRecording(bool show)
{
    if (showSetupBeforeRecording() == show) return;
    RecordingSettingsManager::instance().setShowSetupBeforeRecording(show);
    emit showSetupBeforeRecordingChanged();
}

bool ScreenPickerViewModel::keyRecordingSupported() const
{
    return SnapTray::keyRecordingSupported();
}

bool ScreenPickerViewModel::recordShortcutKeys() const
{
    return keyRecordingSupported() && RecordingSettingsManager::instance().keyRecordingMode() != 0;
}

void ScreenPickerViewModel::setRecordShortcutKeys(bool value)
{
    if (!keyRecordingSupported() || recordShortcutKeys() == value) return;
    RecordingSettingsManager::instance().setKeyRecordingMode(value ? 1 : 0);
    emit keyRecordingChanged();
}

bool ScreenPickerViewModel::recordTypedText() const
{
    return keyRecordingSupported() && RecordingSettingsManager::instance().keyRecordingMode() == 2;
}

void ScreenPickerViewModel::setRecordTypedText(bool value)
{
    if (!recordShortcutKeys() || recordTypedText() == value) return;
    RecordingSettingsManager::instance().setKeyRecordingMode(value ? 2 : 1);
    emit keyRecordingChanged();
}

void ScreenPickerViewModel::setAudioEngineFactory(AudioLevelMonitor::EngineFactory factory)
{
    m_engineFactory = factory;
    m_levelMonitor.setEngineFactory(std::move(factory));
}

void ScreenPickerViewModel::loadDevices()
{
    std::unique_ptr<IAudioCaptureEngine> engine(
        m_engineFactory ? m_engineFactory() : IAudioCaptureEngine::createBestEngine(nullptr));
    m_inputDevices.clear();
    bool selectedFound = m_selectedDevice.isEmpty();
    if (engine) {
        m_systemAudioSupported = engine->isSystemAudioSupported();
        for (const auto& device : engine->availableInputDevices()) {
            QVariantMap entry;
            entry[QStringLiteral("text")] = device.name;
            entry[QStringLiteral("value")] = device.id;
            entry[QStringLiteral("isDefault")] = device.isDefault;
            m_inputDevices.append(entry);
            selectedFound = selectedFound || device.id == m_selectedDevice;
        }
    } else {
        m_systemAudioSupported = false;
    }
    if (!selectedFound) {
        // Keep the missing ID visible until the user picks a replacement.
        QVariantMap entry;
        entry[QStringLiteral("text")] = tr("Not connected: %1").arg(m_selectedDevice);
        entry[QStringLiteral("value")] = m_selectedDevice;
        entry[QStringLiteral("isDefault")] = false;
        entry[QStringLiteral("missing")] = true;
        m_inputDevices.append(entry);
    }
    m_devicesLoaded = true;
    emit devicesChanged();
}

void ScreenPickerViewModel::toggleMicrophoneTest()
{
    if (m_finished || waiting() || !outputHasAudio()) return;
    if (listening()) {
        stopMicrophoneTest();
        return;
    }
    if (!m_microphoneEnabled) return;
    stopMicrophoneTest();
    if (!m_devicesLoaded || deviceMissing()) loadDevices();
    if (deviceMissing()) return;
    m_levelMonitor.start(m_selectedDevice);
}

void ScreenPickerViewModel::stopMicrophoneTest()
{
    m_levelMonitor.stop();
}

bool ScreenPickerViewModel::microphoneTestActive() const
{
    return m_levelMonitor.state() != AudioLevelMonitor::State::Idle;
}

QString ScreenPickerViewModel::microphoneTestStatus() const
{
    for (const auto& entry : kMonitorStatusTexts) {
        if (entry.state == m_levelMonitor.state()) {
            return *entry.text ? tr(entry.text) : QString();
        }
    }
    return {};
}

bool ScreenPickerViewModel::keepProjects() const
{
    return RecordingSettingsManager::instance().keepProjects();
}

bool ScreenPickerViewModel::needsKeyPermission() const
{
    return recordShortcutKeys() && keyRecordingNeedsPermission();
}

bool ScreenPickerViewModel::deviceMissing() const
{
    if (m_levelMonitor.state() == AudioLevelMonitor::State::DeviceMissing) return true;
    if (!outputHasAudio() || !m_microphoneEnabled || m_selectedDevice.isEmpty() || !m_devicesLoaded)
        return false;
    for (const auto& row : m_inputDevices) {
        const auto device = row.toMap();
        if (device.value("value").toString() == m_selectedDevice && !device.value("missing").toBool())
            return false;
    }
    return true;
}

bool ScreenPickerViewModel::canStart() const
{
    if (m_finished || m_refreshPending || identifying() || !m_screenRefs.value(m_selectedIndex)) return false;
    return !outputHasAudio() || !m_microphoneEnabled || (m_devicesLoaded && !waiting() && !permissionDenied() && !deviceMissing());
}

void ScreenPickerViewModel::watchDisplays()
{
    connect(qGuiApp, &QGuiApplication::screenAdded, this, &ScreenPickerViewModel::refreshDisplays);
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, &ScreenPickerViewModel::refreshDisplays);
    connect(qGuiApp, &QGuiApplication::primaryScreenChanged, this, &ScreenPickerViewModel::refreshDisplays);
}

void ScreenPickerViewModel::refreshDisplays()
{
    if (m_finished || m_refreshPending) return;
    m_refreshPending = true;
    hideMarkers();
    emit selectionChanged();
    QTimer::singleShot(0, this, [this] {
        if (m_finished) return;
        m_refreshPending = false;
        // Never sample the setup dialog, a script or identification overlays.
        setSources(ScreenSourceService::availableSources(false));
    });
}

void ScreenPickerViewModel::setSources(const QVector<ScreenSourceInfo>& sources)
{
    hideMarkers();
    for (const auto& connection : std::as_const(m_geometryWatchers)) disconnect(connection);
    m_geometryWatchers.clear();
    auto previous = m_screenRefs;
    const auto numbers = m_numbers;
    const auto selected = previous.value(m_selectedIndex);
    const auto prompt = prompterScreen();
    clearThumbnails();
    m_screens.clear();
    m_screenRefs.clear();
    m_numbers.clear();

    auto ordered = sources;
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
        return a.geometry.x() == b.geometry.x() ? a.geometry.y() < b.geometry.y()
                                                : a.geometry.x() < b.geometry.x();
    });
    for (const auto& source : std::as_const(ordered)) {
        if (!source.screen) continue;
        const int old = previous.indexOf(source.screen);
        const int number = old < 0 ? m_nextNumber++ : numbers.at(old);
        if (old >= 0) previous[old].clear();
        m_numbers.append(number);
        m_screenRefs.append(source.screen);
        m_geometryWatchers.append(connect(source.screen, &QScreen::geometryChanged,
                                          this, &ScreenPickerViewModel::refreshDisplays));
        const auto thumbnailId = QStringLiteral("screen_picker_%1_%2").arg(quintptr(this)).arg(number);
        if (!source.thumbnail.isNull()) {
            DialogImageProvider::setImage(thumbnailId, source.thumbnail);
            m_thumbnailIds.append(thumbnailId);
        }
        QStringList position;
        if (ordered.size() > 1) {
            bool left = false, right = false, above = false, below = false, overlap = false;
            for (const auto& other : std::as_const(ordered)) {
                if (&other == &source || !other.screen) continue;
                left |= source.geometry.right() < other.geometry.left();
                right |= source.geometry.left() > other.geometry.right();
                above |= source.geometry.bottom() < other.geometry.top();
                below |= source.geometry.top() > other.geometry.bottom();
                overlap |= source.geometry.intersects(other.geometry);
            }
            if (overlap) position << tr("Mirrored");
            else {
                if (left || right) position << (left && right ? tr("Center") : left ? tr("Left") : tr("Right"));
                if (above || below) position << (above && below ? tr("Center") : above ? tr("Top") : tr("Bottom"));
            }
        }
        if (source.isPrimary) position << tr("Primary");
        position.prepend(QString::number(number));
        const QString title = position.join(QStringLiteral(" · "));
        const QString detail = source.name + QStringLiteral(" · ") + source.resolutionText;
        QString tooltip = title + QStringLiteral(" · ") + detail;
        if (source.thumbnail.isNull()) tooltip += QStringLiteral(" · ") + tr("Preview unavailable");
        m_screens.append(QVariantMap{{"name", source.name}, {"title", title}, {"number", number},
            {"detail", detail}, {"resolution", source.resolutionText}, {"tooltip", tooltip},
            {"thumbnailId", thumbnailId}, {"hasThumbnail", !source.thumbnail.isNull()},
            {"isPrimary", source.isPrimary}});
    }
    m_selectedIndex = selected ? m_screenRefs.indexOf(selected)
                               : (!m_initialized && m_screenRefs.size() == 1 ? 0 : -1);
    m_initialized = true;
    const int destination = prompt ? m_screenRefs.indexOf(prompt) : -1;
    if (m_prompterDisplay >= 0 && (destination < 0 || (m_selectedIndex >= 0 &&
        !RecordingPrompter::separate(m_screenRefs.value(m_selectedIndex), prompt)))) {
        m_prompterLost = true;
        m_prompterDisplay = -1;
        m_prompterError = tr("Enter a script and choose a recording screen separate from the teleprompter.");
    } else {
        m_prompterDisplay = destination;
    }
    ++m_thumbnailCacheBuster;
    emit screensChanged();
    emit thumbnailCacheBusterChanged();
    emit selectionChanged();
    emit prompterChanged();
}

void ScreenPickerViewModel::selectScreen(int index)
{
    if (m_finished || identifying() || m_refreshPending || !m_screenRefs.value(index)) return;
    m_selectedIndex = index;
    if (m_prompterDisplay >= 0 && !RecordingPrompter::separate(m_screenRefs.at(index), prompterScreen())) {
        m_prompterLost = true;
        m_prompterDisplay = -1;
        m_prompterError = tr("Enter a script and choose a recording screen separate from the teleprompter.");
        emit prompterChanged();
    }
    emit selectionChanged();
}

bool ScreenPickerViewModel::canPromptOn(int index) const
{
    const auto screen = m_screenRefs.value(index);
    if (!screen) return false;
    if (m_selectedIndex >= 0)
        return RecordingPrompter::separate(m_screenRefs.value(m_selectedIndex), screen);
    return std::any_of(m_screenRefs.cbegin(), m_screenRefs.cend(), [screen](const auto& other) {
        return RecordingPrompter::separate(other, screen);
    });
}

void ScreenPickerViewModel::setPrompterDisplay(int index)
{
    if (m_finished || index < -1 || index >= m_screenRefs.size()) return;
    m_prompterDisplay = index;
    m_prompterLost = false;
    m_prompterError.clear();
    emit prompterChanged();
}

void ScreenPickerViewModel::restorePrompter(QScreen* screen, const QString& script, int fontSize)
{
    m_prompterScript = script;
    m_prompterFontSize = fontSize;
    const int index = screen ? m_screenRefs.indexOf(screen) : -1;
    if (index >= 0 && (m_selectedIndex < 0 || RecordingPrompter::separate(m_screenRefs.at(m_selectedIndex), screen))) {
        setPrompterDisplay(index);
        return;
    }
    m_prompterDisplay = -1;
    m_prompterLost = true;
    m_prompterError = tr("Enter a script and choose a recording screen separate from the teleprompter.");
    emit prompterChanged();
}

void ScreenPickerViewModel::identify()
{
    if (m_finished || identifying() || m_refreshPending) return;
    constexpr int kMarkerSize = 116;
    constexpr int kMarkerDurationMs = 2000;
    for (int i = 0; i < m_screenRefs.size(); ++i) {
        QScreen* screen = m_screenRefs.at(i);
        if (!screen) continue;
        auto* marker = new QLabel(QString::number(m_numbers.at(i)), nullptr,
            Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
            Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput);
        marker->setAttribute(Qt::WA_ShowWithoutActivating);
        marker->setAttribute(Qt::WA_TranslucentBackground);
        marker->setAlignment(Qt::AlignCenter);
        marker->setStyleSheet(QStringLiteral("background:#6044d7;color:white;border-radius:24px;font:bold 60px;"));
        marker->setFixedSize(kMarkerSize, kMarkerSize);
        marker->setScreen(screen);
        marker->move(screen->geometry().center() - marker->rect().center());
        marker->winId();
        setWindowExcludedFromCapture(marker, true);
        marker->show();
        m_markers.append(marker);
    }
    emit selectionChanged();
    const auto generation = ++m_markerGeneration;
    QTimer::singleShot(kMarkerDurationMs, this, [this, generation] {
        if (generation == m_markerGeneration) hideMarkers();
    });
}

void ScreenPickerViewModel::hideMarkers()
{
    if (!identifying()) return;
    ++m_markerGeneration;
    qDeleteAll(m_markers);
    m_markers.clear();
    emit selectionChanged();
}

void ScreenPickerViewModel::setEditingScript(bool editing)
{
    if (m_editingScript == editing) return;
    m_editingScript = editing;
    emit editingScriptChanged(editing);
}

void ScreenPickerViewModel::confirm()
{
    if (canStart()) chooseScreen(m_selectedIndex);
}

void ScreenPickerViewModel::chooseScreen(int index)
{
    if (index < 0 || index != m_selectedIndex || !canStart()) return;
    QPointer<QScreen> screen = m_screenRefs.value(index);
    if (!screen || !QGuiApplication::screens().contains(screen) || m_screenRefs.count(screen) != 1) {
        m_selectedIndex = -1;
        refreshDisplays();
        return;
    }
    if (m_prompterLost || (m_prompterDisplay >= 0 &&
        (!RecordingPrompter::separate(screen, prompterScreen()) || m_prompterScript.trimmed().isEmpty()))) {
        m_prompterError = tr("Enter a script and choose a recording screen separate from the teleprompter.");
        emit prompterChanged();
        return;
    }
    if (outputHasAudio() && microphoneEnabled() && !m_selectedDevice.isEmpty()) {
        stopMicrophoneTest();
        loadDevices();
        if (!canStart()) return;
    }
    finish();
    emit screenChosen(screen);
}

void ScreenPickerViewModel::finish()
{
    if (m_finished) return;
    m_finished = true;
    hideMarkers();
    setEditingScript(false);
    stopMicrophoneTest();
    clearThumbnails();
    emit selectionChanged();
}

void ScreenPickerViewModel::cancel()
{
    if (m_finished) return;
    m_prompterScript.clear();
    m_prompterDisplay = -1;
    finish();
    emit cancelled();
}

void ScreenPickerViewModel::clearThumbnails()
{
    for (const QString& thumbnailId : std::as_const(m_thumbnailIds)) {
        DialogImageProvider::removeImage(thumbnailId);
    }
    m_thumbnailIds.clear();
}

} // namespace SnapTray
