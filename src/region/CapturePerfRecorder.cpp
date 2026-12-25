#include "region/CapturePerfRecorder.h"

#include <QDebug>
#include <QRegion>
#include <atomic>

namespace snaptray::region {

namespace {

bool capturePerfEnabled()
{
    static const bool enabled = qEnvironmentVariableIntValue("SNAPTRAY_CAPTURE_PERF") > 0;
    return enabled;
}

QString rectSummary(const QRect& rect)
{
    if (!rect.isValid() || rect.isEmpty()) {
        return QStringLiteral("rect=none");
    }

    return QStringLiteral("rect=%1,%2 %3x%4 area=%5")
        .arg(rect.x())
        .arg(rect.y())
        .arg(rect.width())
        .arg(rect.height())
        .arg(rect.width() * rect.height());
}

} // namespace

CaptureTimeline CaptureTimeline::start()
{
    CaptureTimeline timeline;
    if (capturePerfEnabled()) {
        static std::atomic<quint64> nextId{0};
        timeline.m_id = ++nextId;
        timeline.m_timer.start();
    }
    return timeline;
}

void CaptureTimeline::mark(const char* stage) const
{
    if (m_timer.isValid()) {
        const auto ns = m_timer.nsecsElapsed();
        CapturePerfRecorder::recordValue(stage, QStringLiteral("elapsedMs=%1 capture=%2")
            .arg(ns / 1'000'000.0, 0, 'f', 3).arg(m_id));
    }
}

bool CapturePerfRecorder::enabled()
{
    return capturePerfEnabled();
}

void CapturePerfRecorder::recordEvent(const char* eventName,
                                      const QRect& rect,
                                      int rectCount,
                                      const char* detail)
{
    if (!capturePerfEnabled()) {
        return;
    }

    QString message = QStringLiteral("CapturePerf %1 %2")
        .arg(QString::fromUtf8(eventName), rectSummary(rect));
    if (rectCount >= 0) {
        message += QStringLiteral(" rectCount=%1").arg(rectCount);
    }
    if (detail && *detail) {
        message += QStringLiteral(" detail=%1").arg(QString::fromUtf8(detail));
    }
    qInfo().noquote() << message;
}

void CapturePerfRecorder::recordRegion(const char* eventName,
                                       const QRegion& region,
                                       const char* detail)
{
    recordEvent(eventName, region.boundingRect(), region.rectCount(), detail);
}

void CapturePerfRecorder::recordValue(const char* eventName,
                                      const QString& value)
{
    if (!capturePerfEnabled()) {
        return;
    }

    qInfo().noquote() << QStringLiteral("CapturePerf %1 %2")
        .arg(QString::fromUtf8(eventName), value);
}

CapturePerfScope::CapturePerfScope(const char* scopeName, const char* detail)
    : m_scopeName(scopeName)
    , m_detail(detail)
    , m_enabled(capturePerfEnabled())
{
    if (!m_enabled) {
        return;
    }

    m_timer.start();
}

CapturePerfScope::~CapturePerfScope()
{
    if (!m_enabled) {
        return;
    }

    const double elapsedMs = m_timer.nsecsElapsed() / 1'000'000.0;
    QString message = QStringLiteral("CapturePerfScope %1 elapsedMs=%2")
        .arg(QString::fromUtf8(m_scopeName))
        .arg(elapsedMs, 0, 'f', 3);
    if (m_detail && *m_detail) {
        message += QStringLiteral(" detail=%1").arg(QString::fromUtf8(m_detail));
    }
    qInfo().noquote() << message;
}

} // namespace snaptray::region
