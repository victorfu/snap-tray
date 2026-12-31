#ifndef IAUDIOCAPTUREENGINE_H
#define IAUDIOCAPTUREENGINE_H
#include "capture/AudioCaptureDiagnostics.h"

#include <QObject>
#include <QByteArray>
#include <QStringList>
#include <functional>

/**
 * @brief Abstract interface for cross-platform audio capture
 *
 * This interface provides a unified API for capturing audio from
 * microphones and system audio on different platforms.
 */
class IAudioCaptureEngine : public QObject
{
    Q_OBJECT

public:
    /**
     * @brief Microphone permission status (macOS)
     */
    enum class MicrophonePermission {
        Authorized,      // Permission granted
        Denied,          // User denied permission
        NotDetermined,   // Permission not yet requested
        Restricted       // Restricted by system policy
    };
    Q_ENUM(MicrophonePermission)

    /**
     * @brief Audio source options
     */
    enum class AudioSource {
        None = 0,           // No audio capture
        Microphone = 1,     // Capture from microphone/input device
        SystemAudio = 2,    // Capture system audio (loopback)
        Both = 3            // Mix microphone and system audio
    };
    Q_ENUM(AudioSource)

    /**
     * @brief Audio format specification
     */
    struct AudioFormat {
        int sampleRate = 48000;     // Sample rate in Hz (48kHz for AAC compatibility)
        int channels = 2;            // Number of channels (stereo)
        int bitsPerSample = 16;      // Bits per sample (16-bit PCM)

        int bytesPerSample() const { return bitsPerSample / 8; }
        int bytesPerFrame() const { return bytesPerSample() * channels; }
        int bytesPerSecond() const { return sampleRate * bytesPerFrame(); }
    };

    /**
     * @brief Audio device information
     */
    struct AudioDevice {
        QString id;          // Unique device identifier
        QString name;        // Human-readable device name
        bool isDefault;      // True if this is the default device
    };

    explicit IAudioCaptureEngine(QObject *parent = nullptr) : QObject(parent) {}
    virtual ~IAudioCaptureEngine() = default;

    // ========== Configuration ==========

    /**
     * @brief Set the audio source to capture
     * @param source The audio source type
     * @return true if the source is supported and configured
     */
    virtual bool setAudioSource(AudioSource source) = 0;

    /**
     * @brief Get the current audio source
     */
    virtual AudioSource audioSource() const = 0;

    /**
     * @brief Set the audio input device for microphone capture
     * @param deviceId Device ID from availableInputDevices(), empty for default
     * @return true if the device was set successfully
     */
    virtual bool setDevice(const QString &deviceId) = 0;

    /**
     * @brief Get the current audio format
     */
    virtual AudioFormat audioFormat() const = 0;

    // ========== Device Enumeration ==========

    /**
     * @brief Get list of available input devices
     * @return List of audio device information
     */
    virtual QList<AudioDevice> availableInputDevices() const = 0;

    /**
     * @brief Get the default input device ID
     */
    virtual QString defaultInputDevice() const = 0;

    // ========== Capture Control ==========

    /**
     * @brief Start audio capture
     * @return true if capture started successfully
     */
    virtual bool start() = 0;
    virtual bool startsAsynchronously() const { return false; }
    // On the owner thread, retire pending sources and report the remaining
    // active source. Return false if the whole engine must be disposed.
    virtual bool continueAfterStartTimeout() { return false; }

    // Freeze the recording-time limit before draining buffered audio. Called
    // under the duration lock, so implementations must not block or emit.
    virtual void setEndTimestampNs(qint64) {}

    /**
     * @brief Stop audio capture
     */
    virtual void stop() = 0;

    /**
     * @brief Stop capture and arrange safe deferred destruction.
     *
     * Most engines can stop synchronously and use QObject::deleteLater().
     * Engines whose worker may remain blocked can override this to retain
     * themselves until the worker has actually finished. Implementations must
     * quiesce direct data callbacks before returning ownership to the caller.
     */
    virtual void disposeAsync()
    {
        // Synchronous engines may deliver buffered PCM during stop(). Keep
        // both mixed and separate track consumers connected until it returns.
        stop();
        QObject::disconnect(this, nullptr, nullptr, nullptr);
        deleteLater();
    }

    /**
     * @brief Pause audio capture (for sync with video pause)
     */
    virtual void pause() = 0;

    /**
     * @brief Resume audio capture after pause
     */
    virtual void resume() = 0;

    /**
     * @brief Check if audio capture is currently running
     */
    virtual bool isRunning() const = 0;

    /**
     * @brief Check if audio capture is paused
     */
    virtual bool isPaused() const = 0;

    // ========== Engine Information ==========

    /**
     * @brief Get the engine name (e.g., "WASAPI", "CoreAudio")
     */
    virtual QString engineName() const = 0;

    /**
     * @brief Check if this engine is available on the current system
     */
    virtual bool isAvailable() const = 0;

    /**
     * @brief Check if system audio capture is supported
     */
    virtual bool isSystemAudioSupported() const = 0;

    // ========== Factory Methods ==========

    /**
     * @brief Create the best available audio capture engine for the platform
     * @param parent Parent QObject
     * @return Pointer to audio capture engine, or nullptr if none available
     */
    static IAudioCaptureEngine* createBestEngine(QObject *parent = nullptr);

    /**
     * @brief Check current microphone permission status (macOS only)
     * @return Permission status, always Authorized on Windows
     */
    static MicrophonePermission checkMicrophonePermission();

    /**
     * @brief Request microphone permission (macOS only)
     * @param callback Called with result (true if granted)
     * On Windows, callback is called immediately with true
     */
    static void requestMicrophonePermission(std::function<void(bool granted)> callback);

signals:
    void startCompleted(bool success);

    // The microphone can start before an asynchronous system stream is ready.
    void microphoneStarted();
    void diagnosticsReady(const SnapTray::AudioCaptureDiagnostics& diagnostics);
    /**
     * @brief Emitted when audio data is available
     * @param data Raw PCM audio data
     * @param startFrame First frame on the canonical 48 kHz capture timeline
     */
    void audioDataReady(const QByteArray &data, qint64 startFrame);

    /**
     * @brief Each source on its own (#189), when separate tracks were asked
     *        for and the engine supports them: the same frames as the
     *        audioDataReady() chunk at startFrame, silence where a source has
     *        nothing. Emitted on the capture thread, right after it.
     */
    void sourceAudioReady(const QByteArray &microphone, const QByteArray &systemAudio, qint64 startFrame);

    /**
     * @brief Emitted when an error occurs
     * @param message Error description
     */
    void error(const QString &message);

    /**
     * @brief Emitted for non-fatal warnings
     * @param message Warning description
     */
    void warning(const QString &message);

    /**
     * @brief Emitted when capture continues with a different effective source
     *
     * This reports the sources that are actually producing audio, rather than
     * the configured preference. AudioSource::None means capture will be
     * silent until the recording stops.
     */
    void activeSourceChanged(AudioSource source);

    /**
     * @brief Emitted when a capture device is disconnected
     * @param source The source whose device was lost (Microphone or
     *        SystemAudio); capture may continue with the other one.
     */
    void deviceLost(IAudioCaptureEngine::AudioSource source);

    /**
     * @brief Emitted with audio level for UI visualization
     * @param level Audio level from 0.0 to 1.0
     */
    void levelChanged(float level);

public:
    // Separate tracks (#189): set before start(); only engines that return
    // true from supportsSeparateTracks() emit sourceAudioReady().
    virtual bool supportsSeparateTracks() const { return false; }
    void setSeparateTracks(bool enabled) { m_separateTracks = enabled; }

protected:
    bool m_separateTracks = false;
    AudioSource m_source = AudioSource::None;
    AudioFormat m_format;
    QString m_deviceId;
};

#endif // IAUDIOCAPTUREENGINE_H
