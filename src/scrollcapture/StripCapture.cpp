#include "scrollcapture/StripCapture.h"

#include <QColorSpace>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace snaptray::scrollcapture {
namespace {
constexpr qint64 kMaxPixels = 64LL * 1024 * 1024;
constexpr double kWidth = 0.70;
constexpr double kTravel = 0.40;
constexpr double kRunnerMargin = 1.2;
constexpr double kSixthMargin = 1.4;
constexpr int kSampleColumns = 160;
constexpr int kSampleRows = 96;
constexpr double kMaxChannelError = 8;
constexpr double kStillError = 1;
constexpr double kImprovement = 0.75;

QVector<double> stamps(const QImage& frame, int top, int count)
{
    const int width = int(frame.width() * kWidth);
    const int left = (frame.width() - width) / 2;
    QVector<double> rows(count);
    for (int y = 0; y < count; ++y) {
        const auto* p = frame.constScanLine(top + y) + 4 * left;
        int last[3] = {};
        qint64 total = 0;
        for (int x = 0; x < width; ++x, p += 4) {
            for (int c = 0; c < 3; ++c) {
                total += std::abs(p[c] - last[c]);
                last[c] = p[c];
            }
        }
        rows[y] = double(total) / (3 * width);
    }
    return rows;
}
} // namespace

int StripCapture::displacement(const QImage& a, const QImage& b, int expected)
{
    if (a.size() != b.size() || a.width() < minimumEdge || a.height() < minimumEdge
        || a.format() != QImage::Format_ARGB32 || b.format() != a.format()
        || a.colorSpace() != b.colorSpace()) return -1;
    const int h = a.height();
    const int width = int(a.width() * kWidth);
    const int left = (a.width() - width) / 2;
    const int margin = (h - int(h * kWidth)) / 2;
    const int travel = int(h * kTravel);
    // Compare the central rectangle directly. This also avoids checksum
    // collisions and keeps a blinking caret outside the region harmless.
    int y = margin;
    while (y < h - margin && !std::memcmp(a.constScanLine(y) + left * 4,
                                           b.constScanLine(y) + left * 4, width * 4)) ++y;
    if (y == h - margin) return 0;

    // Verify proposals across the moving body, excluding static edge bars.
    // Use the same number of samples for each candidate so SAD can prune.
    const int nx = std::min(width, kSampleColumns);
    const int ny = std::min(h - 2 * margin - travel, kSampleRows);
    const auto error = [&](int d, double limit) {
        const int count = nx * ny * 3;
        qint64 sum = 0;
        for (int i = 0; i < ny; ++i) {
            const int row = margin + i * (h - 2 * margin - d) / ny;
            const auto* p = a.constScanLine(row + d);
            const auto* q = b.constScanLine(row);
            for (int j = 0; j < nx; ++j) {
                const int x = 4 * (left + j * width / nx);
                for (int c = 0; c < 3; ++c) sum += std::abs(p[x + c] - q[x + c]);
            }
            if (sum > limit * count) return std::numeric_limits<double>::infinity();
        }
        return double(sum) / count;
    };
    const double still = error(0, std::numeric_limits<double>::infinity());
    if (still == 0) return 0;
    // A pixel wheel event usually moves exactly the requested distance.
    if (expected > 0 && expected <= travel && error(expected, 0) == 0) return expected;

    const int half = h / 2;
    const int length = half - travel;
    const int pad = (h - half) / 2;
    const auto first = stamps(a, pad + travel, length);
    const auto second = stamps(b, pad, half);
    struct Candidate { double score; int shift; };
    QVector<Candidate> options;
    for (int d = 1; d <= travel; ++d) {
        double score = 0;
        for (int j = 0; j < length; ++j)
            score += std::abs(first[j] - second[travel - d + j]);
        options.append({score, d});
    }
    std::sort(options.begin(), options.end(), [](const Candidate& x, const Candidate& y) {
        return x.score == y.score ? x.shift < y.shift : x.score < y.score;
    });
    const double ceiling = std::min(kMaxChannelError, still * kImprovement);
    if (options[0].score * kRunnerMargin < options[1].score
        && options[0].score * kSixthMargin < options[5].score
        && error(options[0].shift, ceiling) <= ceiling) return options[0].shift;

    double best = ceiling;
    int winner = -1;
    for (const auto& option : options) {
        const double e = error(option.shift, best);
        if (e < best) {
            best = e;
            winner = option.shift;
            if (best == 0) break;
        }
    }
    return winner < 0 && still <= kStillError ? 0 : winner;
}

bool StripCapture::append(const QImage& frame, int shift)
{
    const bool seed = m_last.isNull();
    const int mid = frame.height() / 2;
    if (frame.format() != QImage::Format_ARGB32 || frame.isNull()
        || (seed ? shift != 0 : (shift <= 0 || shift > mid || frame.size() != m_last.size())))
        return false;
    const int rows = seed ? frame.height() : m_height + shift;
    if (qint64(rows) * frame.width() > kMaxPixels) return false;
    // Close only the middle strip. Keep the latest lower half replaceable
    // so a sticky footer appears exactly once, at the final edge.
    const int start = seed ? 0 : mid - shift;
    auto strip = frame.copy(0, start, frame.width(), mid - start);
    if (strip.isNull()) return false;
    m_strips.append(std::move(strip));
    m_last = frame;
    m_height = rows;
    return true;
}

QImage StripCapture::finish(bool upward) const
{
    if (m_last.isNull()) return {};
    QImage result(m_last.width(), m_height, m_last.format());
    if (result.isNull()) return {};
    result.setColorSpace(m_last.colorSpace());
    int row = 0;
    const auto write = [&](const QImage& part, int start) {
        for (int y = start; y < part.height(); ++y, ++row)
            std::memcpy(result.scanLine(upward ? m_height - 1 - row : row),
                        part.constScanLine(y), result.width() * 4);
    };
    for (const auto& part : m_strips) write(part, 0);
    write(m_last, m_last.height() / 2);
    return result;
}
} // namespace snaptray::scrollcapture
