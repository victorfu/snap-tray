#include "AreaMosaic.h"

#include <QColorSpace>
#include <QPainter>
#include <algorithm>
#include <array>

namespace SnapTray {
namespace {
constexpr qint64 kPixelBudget = 64LL * 1024 * 1024;
constexpr int kLanes = 7;
constexpr int kRows = 56;
constexpr int kPoints = 6;
constexpr int kOffsetStride = 37;
constexpr int kAgreementPercent = 95;
constexpr int kTolerance = 4;
constexpr int kMinDetail = 6;
constexpr int kMinLanes = 2;
constexpr int kHistory = 16;
constexpr int kConsensus = 5;
constexpr int kPreviewEdge = 400;

QImage rotate(const QImage& frame, int degrees)
{
    return frame.transformed(QTransform().rotate(degrees));
}

bool similar(QRgb a, QRgb b)
{
    return qAbs(qRed(a) - qRed(b)) <= kTolerance
        && qAbs(qGreen(a) - qGreen(b)) <= kTolerance
        && qAbs(qBlue(a) - qBlue(b)) <= kTolerance;
}

// Compare the moving evidence in each lane independently. Stationary rails
// cannot vote for motion. An equally good repeated pattern needs another
// frame, even if Vision or the wheel history suggested that displacement.
int match(const QImage& a, const QImage& b, int hint)
{
    if (a.isNull() || a.size() != b.size() || a.colorSpace() != b.colorSpace()) return -1;
    const int height = a.height();
    const int width = a.width();
    const int maximum = height * 2 / 3;
    int best = 0, shift = -1;
    const auto votes = [&](int d) {
        std::array<int, kLanes> good{}, detail{};
        constexpr int maxMisses = kRows * kPoints * (100 - kAgreementPercent) / 100;
        int possible = kLanes;
        const int inset = qMin(height / 7, (height - d) / 4);
        const int span = height - d - 2 * inset;
        for (int i = 0; i < kRows; ++i) {
            const int y = inset + (2 * i + 1) * span / (2 * kRows);
            const auto* old = reinterpret_cast<const QRgb*>(a.constScanLine(y));
            const auto* moved = reinterpret_cast<const QRgb*>(a.constScanLine(y + d));
            const auto* current = reinterpret_cast<const QRgb*>(b.constScanLine(y));
            for (int j = 0; j < kLanes * kPoints; ++j) {
                const int x = (j * width + (i * kOffsetStride % width)) / (kLanes * kPoints);
                if (similar(old[x], current[x])) continue;
                const int lane = j / kPoints;
                ++detail[lane];
                if (similar(moved[x], current[x])) {
                    ++good[lane];
                } else if (detail[lane] - good[lane] == maxMisses + 1) {
                    // Even a perfect match for every remaining point cannot
                    // get this lane back over the agreement threshold.
                    if (--possible < kMinLanes) return 0;
                }
            }
        }
        int count = 0;
        for (int j = 0; j < kLanes; ++j) {
            if (detail[j] >= kMinDetail && good[j] * 100 >= detail[j] * kAgreementPercent) ++count;
        }
        return count;
    };
    if (hint < 1 || hint > maximum) hint = 0;
    for (int i = 0; i <= maximum; ++i) {
        const int d = i == 0 ? hint : i;
        if (!d || (i && d == hint)) continue;
        const int score = votes(d);
        if (best >= kMinLanes && score >= kMinLanes) return -1;
        if (score > best) {
            best = score;
            shift = d;
        }
    }
    if (best < kMinLanes) return -1;
    return shift;
}
} // namespace

bool AreaMosaic::Track::append(const QImage& frame, int delta)
{
    if (frame.isNull() || qint64(length + delta) * frame.width() > kPixelBudget) return false;
    if (anchor.isNull()) {
        length = frame.height();
    } else {
        const int seam = (frame.height() - delta) / 2;
        const auto piece = anchor.copy(0, start, frame.width(), seam + delta - start);
        if (piece.isNull()) return false;
        pieces.append(piece);
        start = seam;
        length += delta;
        history.append(delta);
        if (history.size() > kHistory) history.removeFirst();
    }
    anchor = frame;
    return true;
}

AreaMosaic::Result AreaMosaic::push(const QImage& image, QPoint translation)
{
    if (image.isNull() || image.width() < minimumSide || image.height() < minimumSide) return Lost;
    if (qint64(image.width()) * image.height() > kPixelBudget) return Limit;
    QImage frame = image.convertToFormat(QImage::Format_ARGB32);
    if (frame.isNull()) return Limit;
    frame.setDevicePixelRatio(1);
    if (!length()) {
        if (m_axis != Right && !m_down.append(frame, 0)) return Limit;
        if (m_axis != Down && !m_right.append(rotate(frame, 90), 0)) return Limit;
        return Seed;
    }
    const bool down = m_axis != Right;
    const bool right = m_axis != Down;
    if (down && frame == m_down.anchor) return Still;
    const auto sideways = right ? rotate(frame, 90) : QImage();
    if (!down && sideways == m_right.anchor) return Still;
    const int dy = down ? match(m_down.anchor, frame, translation.y()) : -1;
    const int dx = right ? match(m_right.anchor, sideways, translation.x()) : -1;
    if ((dy > 0) == (dx > 0)) return Lost;
    const Axis winner = dy > 0 ? Down : Right;
    auto& track = winner == Down ? m_down : m_right;
    if (!track.append(winner == Down ? frame : sideways, qMax(dx, dy))) return Limit;
    if (m_axis == Detect && track.pieces.size() >= votesToLock) choose(winner);
    return Advanced;
}

bool AreaMosaic::choose(Axis axis)
{
    if (axis == Detect || (m_axis != Detect && m_axis != axis)) return false;
    if (!visible().pieces.isEmpty() && axis != visibleAxis()) return false;
    m_axis = axis;
    if (axis == Right) m_down = {};
    else m_right = {};
    return true;
}

AreaMosaic::Axis AreaMosaic::visibleAxis() const
{
    if (m_axis != Detect) return m_axis;
    return m_right.pieces.size() > m_down.pieces.size() ? Right : Down;
}

const AreaMosaic::Track& AreaMosaic::visible() const
{
    return visibleAxis() == Right ? m_right : m_down;
}

int AreaMosaic::length() const { return visible().length; }

bool AreaMosaic::largeStep() const
{
    const auto& track = visible();
    return !track.history.isEmpty() && track.history.last() > track.anchor.height() / 2;
}

int AreaMosaic::step(int extent) const
{
    // Reserve more overlap following a large observed step. Never substitute
    // the requested amount for pixels we couldn't actually match.
    const auto& history = visible().history;
    const int nominal = qMax(1, extent / 8);
    if (!history.isEmpty() && history.last() > visible().anchor.height() / 3
        && std::count(history.begin(), history.end(), history.last()) >= kConsensus)
        return qMax(1, nominal / 2);
    return nominal;
}

QImage AreaMosaic::reference() const
{
    return visibleAxis() == Right ? rotate(m_right.anchor, -90) : m_down.anchor;
}

QImage AreaMosaic::Track::paint(bool small) const
{
    if (anchor.isNull()) return {};
    QSize size(anchor.width(), length);
    if (small) size.scale(kPreviewEdge, kPreviewEdge, Qt::KeepAspectRatio);
    QImage out(size.expandedTo({1, 1}), QImage::Format_ARGB32);
    if (out.isNull()) return {};
    out.setColorSpace(anchor.colorSpace());
    QPainter painter(&out);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    int y = 0;
    const auto draw = [&](const QImage& image, int from) {
        const int top = qRound(double(y) * out.height() / length);
        y += image.height() - from;
        const int bottom = qRound(double(y) * out.height() / length);
        if (top != bottom)
            painter.drawImage(QRect(0, top, out.width(), bottom - top), image,
                              QRect(0, from, image.width(), image.height() - from));
    };
    for (const auto& piece : pieces) draw(piece, 0);
    draw(anchor, start);
    painter.end();
    return out;
}

QImage AreaMosaic::finish() const
{
    const auto image = visible().paint(false);
    return visibleAxis() == Right ? rotate(image, -90) : image;
}

QImage AreaMosaic::thumbnail() const
{
    const auto image = visible().paint(true);
    return visibleAxis() == Right ? rotate(image, -90) : image;
}
} // namespace SnapTray
