#ifndef COREAUDIOCAPTUREENGINE_H
#define COREAUDIOCAPTUREENGINE_H

#include "IAudioCaptureEngine.h"
#include "capture/TimestampedPcmMixer.h"

#ifdef Q_OS_MACOS

#include <QMutex>
#include <atomic>
#include <memory>

/**
 * @brief macOS CoreAudio/AVFoundation-based audio capture engine
 *
 * Uses AVFoundation for microphone capture and ScreenCaptureKit (macOS 13+)
 * for system audio capture.
 */
class CoreAudioCaptureEngine : public IAudioCaptureEngine
{
    Q_OBJECT

public:
    explicit CoreAudioCaptureEngine(QObject *parent = nullptr);
    ~CoreAudioCaptureEngine() override;

    bool supportsSeparateTracks() const override { return true; }

    // IAudioCaptureEngine interface
    bool setAudioSource(AudioSource source) override;
    AudioSource audioSource() const override { return m_source; }
    bool setDevice(const QString &deviceId) override;
    AudioFormat audioFormat() const override { return m_format; }

    QList<AudioDevice> availableInputDevices() const override;
    QString defaultInputDevice() const override;

    bool start() override;
    bool startsAsynchronously() const override;
    bool continueAfterStartTimeout() override;
    void stop() override;
    void disposeAsync() override;
    void pause() override;
    void resume() override;
    void setEndTimestampNs(qint64 endNs) override { m_endTimestampNs = endNs; }
    bool isRunning() const override { return m_running; }
    bool isPaused() const override { return m_paused; }

    QString engineName() const override;
    bool isAvailable() const override;
    bool isSystemAudioSupported() const override;

    // Internal bridge used by the Objective-C capture delegates.
    void processCapturedAudio(SnapTray::Audio::Source source,
                              const QByteArray& pcm,
                              const SnapTray::Audio::Pcm16Format& format,
                              qint64 timestampNs,
                              qint64 activeTimeNs);
    void reportCapturedAudioFormatFailure(SnapTray::Audio::Source source,
                                          qint64 effectiveTimeNs);
    void handleSystemAudioCaptureFailure(const QString& details);

private:
    friend class TestCoreAudioRuntime;
    void initializeMixer(bool microphone, bool systemAudio);
    void installMicrophoneObservers(void* session, void* device);
    void handleMicrophoneCaptureFailure(const QString& details);
    AudioSource activeAudioSource() const;
    void notifyActiveSourceChanged();
    bool finishStart(bool systemAudioActive);
    quint64 m_startGeneration = 0;
    void deliverMixerOutput(
        const SnapTray::Audio::TimestampedPcmMixer::ProcessResult& result);

    class Private;
    Private *d;
    std::unique_ptr<SnapTray::Audio::TimestampedPcmMixer> m_mixer;
    bool m_reportedMixerDrop = false;
    std::atomic<bool> m_reportedMicrophoneFormatFailure{false};
    std::atomic<bool> m_reportedSystemFormatFailure{false};
    std::atomic<bool> m_microphoneActive{false};
    std::atomic<bool> m_systemAudioActive{false};
    std::atomic<int> m_lastNotifiedActiveSource{
        static_cast<int>(AudioSource::None)};
    std::atomic<bool> m_starting{false};
    std::atomic<bool> m_stopping{false};
    bool m_systemAudioFailed = false;
    bool m_microphoneFailed = false;

    std::atomic<bool> m_running{false};
    std::atomic<qint64> m_endTimestampNs{-1};
    std::atomic<bool> m_paused{false};

    // Timing
    qint64 m_startTime = 0;
    qint64 m_pausedDuration = 0;
    qint64 m_pauseStartTime = 0;
    mutable QMutex m_timingMutex;
};

#endif // Q_OS_MACOS

#endif // COREAUDIOCAPTUREENGINE_H
