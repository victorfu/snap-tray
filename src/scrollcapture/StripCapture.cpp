#include "scrollcapture/StripCapture.h"

#include <QColorSpace>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace snaptray::scrollcapture {
namespace {
constexpr double kWidth = 0.70;
constexpr double kTravel = 0.40;
constexpr double kRunnerMargin = 1.2;
constexpr double kSixthMargin = 1.4;
constexpr int kOverlapDivisor = 3;
constexpr int kMaxSegmentTravel = 240;
constexpr int kMinimumVotes = 5;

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

int StripCapture::displacement(const QImage& a, const QImage& b, int expected, bool fixedOnly)
{
    if (a.size() != b.size() || a.width() < minimumEdge || a.height() < minimumEdge
        || a.format() != QImage::Format_ARGB32 || b.format() != a.format()
        || a.colorSpace() != b.colorSpace()) return -1;
    const int h = a.height();
    const int width = int(a.width() * kWidth);
    const int left = (a.width() - width) / 2;
    const int margin = (h - int(h * kWidth)) / 2;

    // Compare the central rectangle directly. This also avoids checksum
    // collisions and keeps a blinking caret outside the region harmless.
    int y = margin;
    while (y < h - margin && !std::memcmp(a.constScanLine(y) + left * 4,
                                           b.constScanLine(y) + left * 4, width * 4)) ++y;
    if (y == h - margin) return 0;

    const int half = h / 2;
    const int travel = expected > 0 && expected < half ? expected : int(h * kTravel);
    // Score the moving parts of the overlap independently. A fixed column
    // provides no evidence, and an animated column cannot veto the others.
    constexpr int columns = 7;
    constexpr int bands = 4;
    constexpr int samples = 12;
    // A featureless tile can line up at many offsets. Require vertical
    // detail in both images before counting it as motion.
    const auto support = [&](int d) {
        const int inset = std::min(margin, (h - d) / 4);
        const int rows = h - d - 2 * inset;
        int votes = 0;
        for (int band = 0; band < bands; ++band) {
            int moved[columns] = {}, same[columns] = {}, detail[columns] = {};
            for (int i = 0; i < samples; ++i) {
                const int row = inset + (band * samples + i) * rows / (bands * samples);
                const auto* p = a.constScanLine(row + d);
                const auto* q = b.constScanLine(row);
                const auto* old = a.constScanLine(row);
                const auto* lower = b.constScanLine(row + d);
                for (int j = 0; j < columns * samples; ++j) {
                    const int x = 4 * (left + j * width / (columns * samples));
                    for (int c = 0; c < 3; ++c) {
                        moved[j / samples] += std::abs(p[x + c] - q[x + c]);
                        detail[j / samples] += std::abs(lower[x + c] - q[x + c]);
                        same[j / samples] += std::abs(old[x + c] - q[x + c]);
                    }
                }
            }
            for (int j = 0; j < columns; ++j) {
                constexpr int pixels = samples * samples * 3;
                if (same[j] > pixels && detail[j] > pixels && moved[j] < 2 * pixels && moved[j] * 4 < same[j])
                    ++votes;
            }
        }
        return votes;
    };
    const auto exact = [&](int d) {
        const int inset = std::min(margin, (h - d) / 4);
        bool changed = false;
        bool textured = false;
        const auto* first = b.constScanLine(inset) + left * 4;
        for (int row = inset; row < h - inset - d; ++row) {
            const auto* q = b.constScanLine(row) + left * 4;
            if (std::memcmp(a.constScanLine(row + d) + left * 4, q, width * 4)) return false;
            if (!textured && std::memcmp(first, q, width * 4)) textured = true;
            if (!changed && std::memcmp(a.constScanLine(row) + left * 4, q, width * 4)) changed = true;
        }
        return changed && textured;
    };
    if (expected > 0 && expected <= travel && exact(expected)) return expected;

    // Ordinary wheel events need only a fixed-step check. Leave ambiguous
    // frames untouched until the browser has had time to repaint.
    if (fixedOnly) {
        if (expected > 0 && expected <= travel && support(expected) >= columns * bands / 2)
            return expected;
        return -1;
    }
    const int length = half - travel;
    const int pad = h - half - (h - half) / 2;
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
    if (options.size() >= 6 && options[0].score * kRunnerMargin < options[1].score
        && options[0].score * kSixthMargin < options[5].score
        && (exact(options[0].shift) || support(options[0].shift) >= kMinimumVotes)) return options[0].shift;

    if (expected > 0 && expected <= travel && support(expected) >= columns * bands / 2) return expected;

    // Short last steps often land on whitespace. Compare the full central
    // segment, pruning each candidate as soon as it exceeds the best SAD.
    // The automatic step is bounded. Avoid quadratic full-pixel work
    // on large manual jumps by using the sampled search below instead.
    const int skip = travel / 5;
    const int start = h - travel;
    qint64 best = std::numeric_limits<qint64>::max();
    int winner = -1;
    for (int d = travel <= kMaxSegmentTravel ? travel : -1; d >= 0; --d) {
        qint64 sad = 0;
        for (int row = start; row < h - skip && sad < best; ++row) {
            const auto* p = a.constScanLine(row) + left * 4;
            const auto* q = b.constScanLine(row - d) + left * 4;
            if (std::memcmp(p, q, width * 4) == 0) continue;
            for (int x = 0; x < width * 4; ++x) sad += std::abs(p[x] - q[x]);
        }
        if (sad < best) {
            best = sad;
            winner = d;
            if (!best) break;
        }
    }
    if (winner > 0 && (exact(winner) || support(winner) >= kMinimumVotes)) return winner;

    // For non-standard wheel scaling, fast manual input or a changing
    // sidebar, search beyond the nominal step with a bounded sample grid.
    // The correct row can be outside the stamp window on sparse pages.
    for (const auto& option : options)
        if (exact(option.shift)) return option.shift;

    int votes = 0;
    winner = -1;
    for (int d = 1; d <= h - h / kOverlapDivisor; ++d) {
        const int count = support(d);
        if (count > votes) {
            winner = d;
            votes = count;
        }
    }
    if (votes >= kMinimumVotes) return winner;

    // If most of the textured body stayed put, a repaint on its own is
    // not grounds for another wheel event or a failed join.
    int stable = 0;
    int features = 0;
    for (int row = margin; row < h - margin; row += std::max(1, h / 100)) {
        const auto* p = reinterpret_cast<const QRgb*>(a.constScanLine(row)) + left;
        const auto* q = reinterpret_cast<const QRgb*>(b.constScanLine(row)) + left;
        for (int x = 1; x < width; ++x) {
            if (p[x] == p[x - 1] && q[x] == q[x - 1]) continue;
            ++features;
            if (p[x] == q[x]) ++stable;
        }
    }
    return features && stable * 2 > features ? 0 : -1;
}

bool StripCapture::append(const QImage& frame, int shift, int cut)
{
    const bool seed = m_last.isNull();
    const int height = frame.height();
    if (frame.format() != QImage::Format_ARGB32 || frame.isNull()) return false;
    if (seed ? shift != 0 : (shift <= 0 || shift > height - height / kOverlapDivisor
                              || frame.size() != m_last.size() || frame.colorSpace() != m_last.colorSpace()))
        return false;
    const int rows = seed ? frame.height() : m_height + shift;
    if (qint64(rows) * frame.width() > maxPixels) return false;
    // Split the actual overlap, not the viewport. This keeps the seam
    // away from both sticky bars even when the last step is shorter.
    if (!seed) {
        const int nextStart = cut < 0 ? (height - shift) / 2 : cut;
        if (nextStart + shift > height || nextStart + shift <= m_start) return false;
        const int end = nextStart + shift;
        auto strip = m_last.copy(0, m_start, frame.width(), end - m_start);
        if (strip.isNull()) return false;
        m_strips.append(std::move(strip));
        m_start = nextStart;
    }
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
    result.setDevicePixelRatio(m_last.devicePixelRatio());
    int row = 0;
    const auto write = [&](const QImage& part, int start) {
        for (int y = start; y < part.height(); ++y, ++row)
            std::memcpy(result.scanLine(upward ? m_height - 1 - row : row),
                        part.constScanLine(y), result.width() * 4);
    };
    for (const auto& part : m_strips) write(part, 0);
    write(m_last, m_start);
    return result;
}
} // namespace snaptray::scrollcapture
