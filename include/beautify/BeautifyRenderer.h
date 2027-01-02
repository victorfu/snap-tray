#ifndef BEAUTIFYRENDERER_H
#define BEAUTIFYRENDERER_H

#include "beautify/BeautifySettings.h"
#include <QImage>
#include <QPixmap>
#include <QPainter>
#include <QSize>

class BeautifyRenderer {
public:
    static QPixmap applyToPixmap(const QPixmap& source, const BeautifySettings& settings);
    // The same picture as applyToPixmap, drawn only with QImage so it can run
    // off the GUI thread (#353).
    static QImage applyToImage(const QImage& source, const BeautifySettings& settings);
    static QSize calculateOutputSize(const QSize& sourceSize, const BeautifySettings& settings);
    // A copy small enough to redraw on every settings change, with the same
    // logical size as the source. Small sources are returned unchanged.
    static QPixmap previewSource(const QPixmap& source);
    static void render(QPainter& painter, const QRect& targetRect,
                       const QPixmap& source, const BeautifySettings& settings,
                       const QImage& backgroundPreview = {}, QSize originalBackgroundSize = {});

    // Building blocks, shared with recording appearance (#184), which draws
    // video frames (QImage, off the GUI thread) with the same rules.
    static void drawBackground(QPainter& painter, const QRect& rect,
                               const BeautifySettings& settings);
    static void drawShadow(QPainter& painter, const QRect& insetRect,
                           const BeautifySettings& settings);
    // The border just inside the picture's edge, following its corners.
    static void drawBorder(QPainter& painter, const QRect& insetRect,
                           const BeautifySettings& settings);
    static QRect calculateInsetRect(const QSize& outputSize, const QSize& sourceSize,
                                    const BeautifySettings& settings);
    static QSize applyAspectRatio(const QSize& baseSize, BeautifyAspectRatio ratio);
};

#endif // BEAUTIFYRENDERER_H
