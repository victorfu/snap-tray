#ifndef STATICCAPTUREBACKGROUNDWINDOW_H
#define STATICCAPTUREBACKGROUNDWINDOW_H

#include <QPixmap>
#include <QWidget>
#include "region/CapturePerfRecorder.h"

class StaticCaptureBackgroundWindow : public QWidget
{
public:
    explicit StaticCaptureBackgroundWindow(QWidget* parent = nullptr);
    ~StaticCaptureBackgroundWindow() override = default;

    void syncToHost(QWidget* host, const QPixmap& backgroundPixmap, bool shouldShow);
    void hideOverlay();
    void setCaptureTimeline(const snaptray::region::CaptureTimeline& timeline) { m_timeline = timeline; }

    // Paint the frame pixel for pixel in a window of windowSize logical pixels.
    static void paintFrame(QPainter& painter, const QPixmap& frame,
                           const QSize& windowSize, qreal devicePixelRatio);

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    QWidget* m_host = nullptr;
    snaptray::region::CaptureTimeline m_timeline;
    QPixmap m_backgroundPixmap;
    bool m_useNativeLayeredBackend = false;
};

#endif // STATICCAPTUREBACKGROUNDWINDOW_H
