#pragma once

// A plain double-precision Gaussian blur for checking the mosaic tool's Blur
// mode. It is written independently of SnapTray::gaussianBlur (fixed point)
// and shares only the definition it must match, the one cv::GaussianBlur uses
// for 8-bit images with Size(0, 0):
//   - kernel size cvRound(sigma * 6 + 1) | 1, weights exp(-x^2 / (2 sigma^2))
//   - BORDER_REFLECT_101 at the edges
// Results are rounded to the nearest level, so production output should stay
// within one level of it per channel (two after scaled drawing).

#include <QImage>
#include <QtGlobal>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace ReferenceBlur {

inline int mirror101(int p, int length)
{
    if (length == 1)
        return 0;
    while (p < 0 || p >= length)
        p = p < 0 ? -p : 2 * length - 2 - p;
    return p;
}

// Blurs every channel of a Format_RGB32 or Format_ARGB32 image.
inline QImage gaussianBlur(const QImage& input, double sigma)
{
    const QImage source = input.convertToFormat(QImage::Format_ARGB32);
    const int size = int(std::lrint(sigma * 6 + 1)) | 1;
    const int radius = size / 2;
    std::vector<double> kernel(size);
    double total = 0;
    for (int i = 0; i < size; ++i) {
        const double x = i - radius;
        kernel[i] = std::exp(-(x * x) / (2 * sigma * sigma));
        total += kernel[i];
    }
    for (double& weight : kernel)
        weight /= total;

    const int width = source.width();
    const int height = source.height();
    std::vector<double> rows(size_t(width) * height * 4);
    for (int y = 0; y < height; ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(source.constScanLine(y));
        for (int x = 0; x < width; ++x) {
            for (int c = 0; c < 4; ++c) {
                double sum = 0;
                for (int k = -radius; k <= radius; ++k)
                    sum += kernel[k + radius] * ((line[mirror101(x + k, width)] >> (8 * c)) & 0xff);
                rows[(size_t(y) * width + x) * 4 + c] = sum;
            }
        }
    }

    QImage result(source.size(), input.format());
    for (int y = 0; y < height; ++y) {
        auto* line = reinterpret_cast<QRgb*>(result.scanLine(y));
        for (int x = 0; x < width; ++x) {
            QRgb pixel = 0;
            for (int c = 0; c < 4; ++c) {
                double sum = 0;
                for (int k = -radius; k <= radius; ++k)
                    sum += kernel[k + radius] * rows[(size_t(mirror101(y + k, height)) * width + x) * 4 + c];
                pixel |= QRgb(std::clamp(int(std::lround(sum)), 0, 255)) << (8 * c);
            }
            line[x] = pixel;
        }
    }
    return result;
}

// Largest per-channel difference, or -1 when size or format differ.
inline int maxChannelDifference(const QImage& a, const QImage& b)
{
    if (a.size() != b.size() || a.format() != b.format())
        return -1;
    // Compare stored values: unpremultiplying would magnify differences at low alpha.
    const QImage left = a.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage right = b.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    int worst = 0;
    for (int y = 0; y < left.height(); ++y) {
        const auto* l = reinterpret_cast<const QRgb*>(left.constScanLine(y));
        const auto* r = reinterpret_cast<const QRgb*>(right.constScanLine(y));
        for (int x = 0; x < left.width(); ++x) {
            for (int c = 0; c < 4; ++c)
                worst = std::max(worst, std::abs(int((l[x] >> (8 * c)) & 0xff) - int((r[x] >> (8 * c)) & 0xff)));
        }
    }
    return worst;
}

}  // namespace ReferenceBlur
