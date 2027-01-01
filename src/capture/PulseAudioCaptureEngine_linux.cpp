#include "capture/PulseAudioCaptureEngine.h"
#include "capture/TimestampedPcmMixer.h"
#include <pulse/pulseaudio.h>
#include <QElapsedTimer>
#include <atomic>
#include <thread>
#include <future>
#include <chrono>
#include <mutex>
#include <vector>

namespace {
using namespace SnapTray::Audio;
// All PulseAudio objects stay on their owning thread. The bounded mainloop poll
// also makes shutdown independent of whether a device is delivering samples.
struct Connection {
    pa_mainloop* loop = pa_mainloop_new();
    pa_context* context = pa_context_new(pa_mainloop_get_api(loop), "SnapTray");
    ~Connection() { pa_context_disconnect(context); pa_context_unref(context); pa_mainloop_free(loop); }
    bool tick() {
        if (pa_mainloop_prepare(loop, 20) < 0 || pa_mainloop_poll(loop) < 0
            || pa_mainloop_dispatch(loop) < 0) return false;
        return PA_CONTEXT_IS_GOOD(pa_context_get_state(context));
    }
    bool connect() {
        if (pa_context_connect(context, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0) return false;
        QElapsedTimer timeout; timeout.start();
        while (pa_context_get_state(context) != PA_CONTEXT_READY) {
            if (timeout.elapsed() > 2000 || !tick()) return false;
        }
        return true;
    }
    bool wait(pa_operation* operation) {
        if (!operation) return false;
        QElapsedTimer timeout; timeout.start();
        while (pa_operation_get_state(operation) == PA_OPERATION_RUNNING) {
            if (timeout.elapsed() > 2000 || !tick()) { pa_operation_cancel(operation); pa_operation_unref(operation); return false; }
        }
        const bool success = pa_operation_get_state(operation) == PA_OPERATION_DONE;
        pa_operation_unref(operation); return success;
    }
};
struct Devices {
    QList<IAudioCaptureEngine::AudioDevice> inputs;
    QString serverDefault;
    QString monitor;

    // PulseAudio may select a sink monitor as its default source. Only
    // resolve microphone requests against enumerated non-monitor inputs.
    QString microphone(const QString& requested = {}) const {
        for (const auto& input : inputs) {
            if (requested.isEmpty() ? input.isDefault : input.id == requested)
                return input.id;
        }
        return {};
    }
};
Devices enumerate(Connection& connection) {
    Devices devices;
    QString sink;
    struct Defaults { Devices* devices; QString* sink; } defaults{&devices, &sink};
    connection.wait(pa_context_get_server_info(connection.context, [](pa_context*, const pa_server_info* info, void* data) {
        if (!info) return;
        auto& d = *static_cast<Defaults*>(data);
        d.devices->serverDefault = QString::fromUtf8(info->default_source_name);
        *d.sink = QString::fromUtf8(info->default_sink_name);
    }, &defaults));
    connection.wait(pa_context_get_source_info_list(connection.context, [](pa_context*, const pa_source_info* info, int end, void* data) {
        if (end || !info) return;
        auto& d = *static_cast<Devices*>(data);
        if (info->monitor_of_sink == PA_INVALID_INDEX) {
            const QString id = QString::fromUtf8(info->name);
            d.inputs.append({id, QString::fromUtf8(info->description), id == d.serverDefault});
        }
    }, &devices));
    if (!sink.isEmpty()) connection.wait(pa_context_get_sink_info_by_name(connection.context, sink.toUtf8().constData(),
        [](pa_context*, const pa_sink_info* info, int end, void* data) {
            if (!end && info) static_cast<Devices*>(data)->monitor = QString::fromUtf8(info->monitor_source_name);
        }, &devices));
    return devices;
}
}

struct PulseAudioCaptureEngine::State {
    std::atomic<bool> running{false}, paused{false};
    std::atomic<qint64> endNs{-1};
    std::thread worker;

    // A direct PCM consumer may stall the worker. Timestamp both edges on
    // the caller thread, even if a whole pause passes between two polls.
    struct Transition { bool paused; qint64 activeNs; };
    QElapsedTimer clock;
    std::mutex mutex;
    qint64 pauseStartNs = 0, pausedNs = 0;
    std::vector<Transition> transitions;

    void setPaused(bool value) {
        std::lock_guard lock(mutex);
        if (paused == value) return;
        const auto now = clock.nsecsElapsed();
        if (value) pauseStartNs = now;
        else pausedNs += now - pauseStartNs;
        transitions.push_back({value, now - pausedNs});
        paused = value;
    }
    qint64 activeNs() {
        std::lock_guard lock(mutex);
        return (paused ? pauseStartNs : clock.nsecsElapsed()) - pausedNs;
    }
};
PulseAudioCaptureEngine::PulseAudioCaptureEngine(QObject* parent) : IAudioCaptureEngine(parent) {}
PulseAudioCaptureEngine::~PulseAudioCaptureEngine() { stop(); }
bool PulseAudioCaptureEngine::setAudioSource(AudioSource source) {
    if (isRunning() || source == AudioSource::None) return false;
    m_source = source; return true;
}
bool PulseAudioCaptureEngine::setDevice(const QString& id) {
    if (isRunning()) return false;
    m_deviceId = id; return true;
}
QList<IAudioCaptureEngine::AudioDevice> PulseAudioCaptureEngine::availableInputDevices() const {
    Connection c; return c.connect() ? enumerate(c).inputs : QList<AudioDevice>{};
}
QString PulseAudioCaptureEngine::defaultInputDevice() const {
    Connection c; return c.connect() ? enumerate(c).microphone() : QString{};
}
bool PulseAudioCaptureEngine::isAvailable() const { Connection c; return c.connect(); }
bool PulseAudioCaptureEngine::isRunning() const { return d && d->running; }
bool PulseAudioCaptureEngine::isPaused() const { return d && d->paused; }
void PulseAudioCaptureEngine::pause() { if (d) d->setPaused(true); }
void PulseAudioCaptureEngine::resume() { if (d) d->setPaused(false); }
void PulseAudioCaptureEngine::setEndTimestampNs(qint64 endNs) {
    if (d) d->endNs = endNs;
}
void PulseAudioCaptureEngine::stop() {
    if (!d) return;
    d->running = false;
    if (d->worker.joinable()) d->worker.join();
    d.reset();
}
bool PulseAudioCaptureEngine::start() {
    stop();
    if (m_source == AudioSource::None) return false;
    d = std::make_unique<State>(); d->running = true;
    std::promise<AudioSource> ready; auto result = ready.get_future();
    // RecordingManager starts its clock immediately before start(). Include
    // audio-server setup in this same timeline rather than shifting audio early.
    d->clock.start();
    d->worker = std::thread([this, ready = std::move(ready)]() mutable {
        Connection connection;
        if (!connection.connect()) { d->running = false; ready.set_value(AudioSource::None); return; }
        const auto devices = enumerate(connection);
        const QString names[] = {devices.microphone(m_deviceId), devices.monitor};
        bool degraded = false;
        TimestampedPcmMixer::Config config;
        config.microphoneEnabled = m_source == AudioSource::Microphone
            || m_source == AudioSource::Both;
        config.systemAudioEnabled = m_source == AudioSource::SystemAudio || m_source == AudioSource::Both;
        config.splitSources = m_separateTracks && m_source == AudioSource::Both;
        TimestampedPcmMixer mixer(config);
        bool paused = false;
        bool reportedMixerDrop = false;
        bool receivedSourcePcm = false;
        auto deliver = [this, &mixer, &reportedMixerDrop, &receivedSourcePcm, split = config.splitSources](
                           TimestampedPcmMixer::ProcessResult result) {
            using Code = TimestampedPcmMixer::ResultCode;
            if (!reportedMixerDrop && result.code == Code::FutureTimestamp) {
                reportedMixerDrop = true;
                emit warning(QStringLiteral("An audio source reported an invalid timestamp and was skipped."));
            } else if (!reportedMixerDrop && result.code == Code::TooLate) {
                reportedMixerDrop = true;
                emit warning(QStringLiteral("Audio capture fell behind; a short section may be silent."));
            }
            if (!result.output.isEmpty()) {
                auto diagnostics = mixer.stats().perSource;
                diagnostics.receivedSourcePcm = receivedSourcePcm;
                emit diagnosticsReady(diagnostics);
            }
            // Keep the arrival clock running for latency correction. Only
            // limit delivery, so late packets can still fill the pre-stop tail.
            for (auto& chunk : result.output) {
                const qint64 end = d->endNs.load();
                if (end >= 0) chunk.truncateAtNs(end);
                if (chunk.isEmpty()) continue;
                emit audioDataReady(chunk.pcm, chunk.startFrame);
                if (split) emit sourceAudioReady(chunk.microphonePcm, chunk.systemAudioPcm, chunk.startFrame);
            }
        };
        struct Input {
            pa_stream* stream = nullptr;
            Source source;
            std::function<bool(pa_stream*, Source)> read;
            void close() {
                if (!stream) return;
                pa_stream_set_read_callback(stream, nullptr, nullptr);
                pa_stream_disconnect(stream);
                pa_stream_unref(stream);
                stream = nullptr;
            }
        } inputs[2];
        const pa_sample_spec spec{PA_SAMPLE_S16LE, 48000, 2};
        const pa_buffer_attr buffers{uint32_t(-1), uint32_t(-1), uint32_t(-1), uint32_t(-1), 1920};
        const bool enabled[] = {config.microphoneEnabled, config.systemAudioEnabled};
        auto canContinueWithout = [&](Input& input) {
            if (m_source != AudioSource::Both || degraded) return false;
            input.close();
            degraded = true;
            deliver(mixer.setSourceEnabled(input.source, false, 0));
            return true;
        };
        bool initialized = true;
        for (int i = 0; i < 2; ++i) {
            if (!enabled[i]) continue;
            auto& input = inputs[i];
            input.source = i == 0 ? Source::Microphone : Source::SystemAudio;
            if (!names[i].isEmpty())
                input.stream = pa_stream_new(connection.context, i == 0 ? "Microphone" : "System audio", &spec, nullptr);
            if (!input.stream) {
                if (canContinueWithout(input)) continue;
                initialized = false;
                break;
            }
            input.read = [&](pa_stream* stream, Source source) {
                const void* data = nullptr; size_t bytes = 0;
                if (pa_stream_peek(stream, &data, &bytes) < 0 || !bytes) return false;
                if (!paused && !d->paused) {
                    pa_usec_t latency = 0; int negative = 0;
                    if (pa_stream_get_latency(stream, &latency, &negative) < 0) {
                        latency = pa_bytes_to_usec(bytes, &spec); negative = 0;
                    }
                    const qint64 now = d->activeNs();
                    const qint64 start = qMax<qint64>(0, now - (negative ? -qint64(latency)*1000 : qint64(latency)*1000));
                    QByteArray pcm = data ? QByteArray(static_cast<const char*>(data), bytes) : QByteArray(bytes, '\0');
                    auto result = mixer.push(source, {pcm, start, {48000, 2}}, now);
                    // A PulseAudio hole has a length but no data. Real PCM can be all zeros.
                    using Code = TimestampedPcmMixer::ResultCode;
                    if (data && (result.code == Code::Accepted || result.code == Code::AcceptedWithDrops))
                        receivedSourcePcm = true;
                    deliver(std::move(result));
                }
                return pa_stream_drop(stream) == 0;
            };
            pa_stream_set_read_callback(input.stream, [](pa_stream* stream, size_t, void* data) {
                auto& input = *static_cast<Input*>(data); input.read(stream, input.source);
            }, &input);
            // Keep the latency clock advancing between server timing updates.
            // Otherwise consuming packets alone drives reported latency negative.
            constexpr auto kFlags = pa_stream_flags_t(PA_STREAM_ADJUST_LATENCY
                | PA_STREAM_AUTO_TIMING_UPDATE | PA_STREAM_INTERPOLATE_TIMING);
            // A microphone stream must never be moved onto a sink monitor.
            const auto flags = i == 0 ? pa_stream_flags_t(kFlags | PA_STREAM_DONT_MOVE) : kFlags;
            if (pa_stream_connect_record(input.stream, names[i].toUtf8().constData(), &buffers,
                                         flags) < 0 && !canContinueWithout(input)) {
                initialized = false;
                break;
            }
        }
        constexpr int kStreamReadyTimeoutMs = 2000;
        QElapsedTimer timeout; timeout.start();
        while (initialized && d->running) {
            bool allReady = true;
            const bool timedOut = timeout.elapsed() > kStreamReadyTimeoutMs;
            for (auto& input : inputs) if (input.stream) {
                const auto state = pa_stream_get_state(input.stream);
                if (state == PA_STREAM_READY) continue;
                if (!PA_STREAM_IS_GOOD(state) || timedOut) {
                    if (canContinueWithout(input)) continue;
                    initialized = false;
                    break;
                }
                allReady = false;
            }
            if (allReady || !initialized) break;
            if (!connection.tick()) initialized = false;
        }
        const auto active = degraded
            ? (inputs[0].stream ? AudioSource::Microphone : AudioSource::SystemAudio)
            : m_source;
        ready.set_value(initialized && d->running ? active : AudioSource::None);
        std::vector<State::Transition> changes;
        while (initialized && d->running) {
            changes.clear();
            {
                std::lock_guard lock(d->mutex);
                changes.swap(d->transitions);
            }
            // Never hold the control mutex across a callback or server call.
            for (const auto& change : changes) {
                paused = change.paused;
                deliver(paused ? mixer.pause(change.activeNs) : mixer.resume(change.activeNs));
                for (auto& input : inputs) if (input.stream) {
                    if (auto* op = pa_stream_flush(input.stream, nullptr, nullptr)) pa_operation_unref(op);
                    if (auto* op = pa_stream_cork(input.stream, paused, nullptr, nullptr)) pa_operation_unref(op);
                }
            }
            if (!connection.tick()) { initialized = false; break; }
            bool lostSource = false;
            for (auto& input : inputs) {
                if (input.stream && !PA_STREAM_IS_GOOD(pa_stream_get_state(input.stream))) {
                    input.close();
                    deliver(mixer.setSourceEnabled(input.source, false, d->activeNs()));
                    lostSource = true;
                }
            }
            if (lostSource) {
                if (!inputs[0].stream && !inputs[1].stream) { initialized = false; break; }
                emit activeSourceChanged(inputs[0].stream ? AudioSource::Microphone : AudioSource::SystemAudio);
            }
            if (!paused) {
                // push() drains available audio immediately. Leave room for
                // packets still in transit before filling gaps with silence.
                // The mixer already applies this allowance for two sources.
                constexpr qint64 kSingleSourceLagNs = 250'000'000;
                const qint64 lagNs = inputs[0].stream && inputs[1].stream ? 0 : kSingleSourceLagNs;
                deliver(mixer.advanceTo(qMax<qint64>(0, d->activeNs() - lagNs)));
            }
        }
        // A read callback consumes one fragment. Drain any others already
        // buffered locally without waiting for more packets from the server.
        for (auto& input : inputs) {
            if (paused || !input.stream || pa_stream_get_state(input.stream) != PA_STREAM_READY) continue;
            while (input.read(input.stream, input.source)) {}
        }
        const qint64 end = d->endNs.load();
        deliver(mixer.flush(end >= 0 ? end : d->activeNs()));
        for (auto& input : inputs) input.close();
        if (!initialized && d->running) { emit warning(QStringLiteral("The audio server or capture device disconnected.")); emit activeSourceChanged(AudioSource::None); }
        d->running = false;
    });
    const auto active = result.get();
    if (active == AudioSource::None) {
        stop();
        return false;
    }
    // Publish startup degradation on the caller thread before RecordingManager
    // marks the remaining sources active and emits recordingStarted.
    if (active != m_source) emit activeSourceChanged(active);
    return true;
}
