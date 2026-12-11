#include "utils/ImageBlur.h"

#include <QDebug>
#include <QtGlobal>

#include <cmath>
#include <cstring>
#include <vector>

// Follows the 8-bit path of OpenCV's cv::GaussianBlur
// (modules/imgproc/src/smooth.dispatch.cpp and getGaussianKernel() in
// modules/imgproc/src/smooth.simd.hpp). Both passes are separable
// convolutions in fixed point. Each inner loop walks one contiguous row,
// which lets the compiler vectorize it.

namespace {

// Kernel weights are scaled so they sum to 2^14. The horizontal pass keeps
// 8 fractional bits in 16-bit intermediates; the vertical pass then fits in
// 32 bits: 255 * 2^8 * 2^14 < 2^32.
constexpr int kWeightBits = 14;
constexpr int kIntermediateFractionBits = 8;
constexpr int kHorizontalShift = kWeightBits - kIntermediateFractionBits;
constexpr int kVerticalShift = kWeightBits + kIntermediateFractionBits;
constexpr int kChannels = 4;

// cv::BORDER_REFLECT_101: gfedcb|abcdefgh|gfedcba
int reflect101(int p, int length)
{
    if (length == 1) {
        return 0;
    }
    while (p < 0 || p >= length) {
        p = p < 0 ? -p : 2 * length - 2 - p;
    }
    return p;
}

std::vector<quint32> quantize(const QVector<double>& kernel)
{
    const int size = kernel.size();
    std::vector<quint32> weights(size);
    qint64 sum = 0;
    for (int i = 0; i < size; ++i) {
        weights[i] = static_cast<quint32>(std::lround(kernel[i] * (1 << kWeightBits)));
        sum += weights[i];
    }
    // Rounding can miss the exact total; settle the difference at the center
    // so a flat image keeps its exact value.
    weights[size / 2] = static_cast<quint32>(weights[size / 2] + ((1 << kWeightBits) - sum));
    return weights;
}

}  // namespace

namespace SnapTray {

QVector<double> gaussianKernel(double sigma)
{
    // cv::GaussianBlur with Size(0, 0) on CV_8U: cvRound(sigma * 3 * 2 + 1) | 1.
    const int size = static_cast<int>(std::lrint(sigma * 6 + 1)) | 1;
    QVector<double> kernel(size);
    const double scale = -0.5 / (sigma * sigma);
    double sum = 0;
    for (int i = 0; i < size; ++i) {
        const double x = i - (size - 1) * 0.5;
        kernel[i] = std::exp(scale * x * x);
        sum += kernel[i];
    }
    for (double& weight : kernel) {
        weight /= sum;
    }
    return kernel;
}

void gaussianBlur(QImage& image, double sigma)
{
    if (image.isNull() || !(sigma > 0)) {
        return;
    }
    const QImage::Format format = image.format();
    if (format != QImage::Format_RGB32 && format != QImage::Format_ARGB32 &&
        format != QImage::Format_ARGB32_Premultiplied) {
        qWarning() << "gaussianBlur: unsupported image format" << format;
        return;
    }

    const std::vector<quint32> weights = quantize(gaussianKernel(sigma));
    const int taps = static_cast<int>(weights.size());
    const int radius = taps / 2;
    const int width = image.width();
    const int height = image.height();
    const int rowValues = width * kChannels;

    std::vector<quint16> intermediate(static_cast<size_t>(rowValues) * height);
    std::vector<quint8> padded(static_cast<size_t>(width + 2 * radius) * kChannels);
    std::vector<quint32> sums(rowValues);

    // Horizontal pass: each row, padded by the border, into 16-bit values.
    for (int y = 0; y < height; ++y) {
        const uchar* source = image.constScanLine(y);
        for (int x = -radius; x < width + radius; ++x) {
            std::memcpy(padded.data() + static_cast<size_t>(x + radius) * kChannels,
                        source + static_cast<size_t>(reflect101(x, width)) * kChannels, kChannels);
        }
        quint32* sum = sums.data();
        {
            const quint32 weight = weights[radius];
            const quint8* center = padded.data() + static_cast<size_t>(radius) * kChannels;
            for (int i = 0; i < rowValues; ++i) {
                sum[i] = weight * center[i];
            }
        }
        // The kernel is symmetric: pair the taps on both sides of the center.
        for (int k = 0; k < radius; ++k) {
            const quint32 weight = weights[k];
            if (weight == 0) {
                continue;
            }
            const quint8* left = padded.data() + static_cast<size_t>(k) * kChannels;
            const quint8* right = padded.data() + static_cast<size_t>(taps - 1 - k) * kChannels;
            for (int i = 0; i < rowValues; ++i) {
                sum[i] += weight * (static_cast<quint32>(left[i]) + right[i]);
            }
        }
        quint16* out = intermediate.data() + static_cast<size_t>(y) * rowValues;
        constexpr quint32 kRound = 1u << (kHorizontalShift - 1);
        for (int i = 0; i < rowValues; ++i) {
            out[i] = static_cast<quint16>((sums[i] + kRound) >> kHorizontalShift);
        }
    }

    // Vertical pass: weighted rows of the intermediate image, back to 8 bits.
    for (int y = 0; y < height; ++y) {
        const auto row = [&](int offset) {
            return intermediate.data() +
                static_cast<size_t>(reflect101(y + offset, height)) * rowValues;
        };
        quint32* sum = sums.data();
        {
            const quint32 weight = weights[radius];
            const quint16* center = row(0);
            for (int i = 0; i < rowValues; ++i) {
                sum[i] = weight * center[i];
            }
        }
        for (int k = 0; k < radius; ++k) {
            const quint32 weight = weights[k];
            if (weight == 0) {
                continue;
            }
            const quint16* above = row(k - radius);
            const quint16* below = row(radius - k);
            for (int i = 0; i < rowValues; ++i) {
                sum[i] += weight * (static_cast<quint32>(above[i]) + below[i]);
            }
        }
        uchar* out = image.scanLine(y);
        constexpr quint32 kRound = 1u << (kVerticalShift - 1);
        for (int i = 0; i < rowValues; ++i) {
            out[i] = static_cast<uchar>(qMin<quint32>(255u, (sums[i] + kRound) >> kVerticalShift));
        }
    }
}

}  // namespace SnapTray
