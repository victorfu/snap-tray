#ifndef CAPTUREPERFRECORDER_H
#define CAPTUREPERFRECORDER_H

#include <QElapsedTimer>
#include <QRect>
#include <QString>

class QRegion;

namespace snaptray::region {

// mark() is a no-op unless SNAPTRAY_CAPTURE_PERF was enabled at start.
// Each selector keeps its capture's time origin through late paints. On
// Windows the detached background resets its copy after its first paint.
class CaptureTimeline
{
public:
    static CaptureTimeline start();
    void mark(const char* stage) const;

private:
    QElapsedTimer m_timer;
    quint64 m_id = 0;
};

class CapturePerfRecorder
{
public:
    static bool enabled();
    static void recordEvent(const char* eventName,
                            const QRect& rect = QRect(),
                            int rectCount = -1,
                            const char* detail = nullptr);
    static void recordRegion(const char* eventName,
                             const QRegion& region,
                             const char* detail = nullptr);
    static void recordValue(const char* eventName,
                            const QString& value);
};

class CapturePerfScope
{
public:
    explicit CapturePerfScope(const char* scopeName, const char* detail = nullptr);
    ~CapturePerfScope();

private:
    const char* m_scopeName = nullptr;
    const char* m_detail = nullptr;
    QElapsedTimer m_timer;
    bool m_enabled = false;
};

} // namespace snaptray::region

#endif // CAPTUREPERFRECORDER_H
