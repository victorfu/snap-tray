#include "AreaMosaic.h"

#include <QColorSpace>
#include <QPainter>
#include <QRandomGenerator>
#include <QSet>
#include <array>
#include <atomic>
#include <cmath>
#include <future>
#include <mutex>

namespace SnapTray {
namespace {
constexpr double kVerticalFraction = 0.75;
constexpr double kHorizontalFraction = 0.70;
constexpr double kRegistrationFraction = 0.85;
constexpr double kAutomaticChange = 0.4;
constexpr double kClassicMinimum = 0.95;
constexpr int kComponentTolerance = 4;
constexpr int kWorkers = 5;
constexpr int kConsensus = 5;
constexpr int kPreviewEdge = 400;
constexpr qint64 kMaxPixels = 64LL * 1024 * 1024;

bool compatible(QRgb a, QRgb b)
{
    return qAbs(qRed(a) - qRed(b)) <= kComponentTolerance
        && qAbs(qGreen(a) - qGreen(b)) <= kComponentTolerance
        && qAbs(qBlue(a) - qBlue(b)) <= kComponentTolerance;
}

QList<int> samples(int first, int last, int count)
{
    QSet<int> selected;
    for (int i = 0; i < count; ++i)
        selected.insert(QRandomGenerator::global()->bounded(first, last + 1));
    return selected.values();
}

int extent(const QImage& image, AreaMosaic::Axis axis)
{
    return axis == AreaMosaic::Down ? image.height() : image.width();
}

QImage registrationRegion(const QImage& image, AreaMosaic::Axis axis)
{
    QSize size = image.size();
    if (axis == AreaMosaic::Down) size.setHeight(int(size.height() * kRegistrationFraction));
    else size.setWidth(int(size.width() * kRegistrationFraction));
    return image.copy(QRect(QPoint(), size));
}
} // namespace

int AreaMosaic::workingLength(int size, Axis axis)
{
    const int rounded = qRound(size * (axis == Down ? kVerticalFraction : kHorizontalFraction));
    return rounded + (rounded % 2);
}

std::optional<int> AreaMosaic::classic(const QImage& first, const QImage& next, Axis axis)
{
    if (first.isNull() || first.size() != next.size() || first.format() != QImage::Format_ARGB32
        || next.format() != first.format() || axis == Detect) return {};
    const QTransform turn = QTransform().rotate(90);
    const QImage a = axis == Right ? first.transformed(turn) : first;
    const QImage b = axis == Right ? next.transformed(turn) : next;
    if (a.isNull() || b.isNull()) return {};
    const int w = a.width(), h = a.height();
    const int maximum = h * 4 / 5;
    if (maximum < 1) return {};
    const int count = int(std::sqrt(std::sqrt(double(w) * maximum)));
    const auto xs = samples(w / 10, 9 * w / 10, count);
    const auto ys = samples(1, maximum, count);
    const auto row = [](const QImage& frame, int y) {
        return reinterpret_cast<const QRgb*>(frame.constScanLine(y));
    };
    std::atomic<int> nextCandidate{0};
    std::atomic<bool> perfect{false};
    std::mutex lock;
    double best = 0;
    std::optional<int> winner;
    const auto score = [&](int d) {
        const auto* from = row(a, d);
        const auto* to = row(b, 0);
        for (int i = w / 20; i <= 9 * w / 20; ++i)
            if (!compatible(from[2 * i], to[2 * i])) return;
        int good = 0, bad = 0;
        for (int x : xs) {
            for (int y : ys) {
                if (y + d >= h) continue;
                if (compatible(row(a, y + d)[x], row(b, y)[x])) ++good;
                else ++bad;
            }
            if (bad > 2 * good) return;
        }
        if (!good) return;
        const double ratio = double(good) / (good + bad);
        const std::lock_guard guard(lock);
        if (ratio > best) {
            best = ratio;
            winner = d;
            if (!bad) perfect = true;
        }
    };
    const auto worker = [&] {
        while (!perfect) {
            const int d = nextCandidate++;
            if (d > maximum) return;
            score(d);
        }
    };
    // The session already runs on Qt's pool. Don't wait recursively on it.
    std::array<std::future<void>, kWorkers - 1> others;
    for (auto& job : others) job = std::async(std::launch::async, worker);
    worker();
    for (auto& job : others) job.get();
    return best >= kClassicMinimum ? winner : std::nullopt;
}

std::optional<int> AreaMosaic::Automatic::decide(int v, std::optional<int> last, qreal height,
                                               const std::function<std::optional<int>()>& classic)
{
    if (!fixed) {
        for (auto it = frequency.cbegin(); it != frequency.cend(); ++it) {
            if (it.value() >= kConsensus) {
                fixed = it.key();
                break;
            }
        }
    }
    if (!fixed) {
        if (v < 0) return {};
        if (v > 0) ++frequency[v];
        if (last && qAbs(v - *last) > kAutomaticChange * height) return {};
        return v;
    }
    const int f = *fixed;
    if (v == -1) return {};
    if (v < 0) return f;
    if (!v) return -1;
    if (v == f || qAbs(v - 2 * f) <= 1 || qAbs(v - f / 2) <= 1) return v;
    const auto other = classic();
    if (other && qAbs(*other) - v <= 1 && qAbs(v - f) < 3 * f) return v;
    return f;
}

AreaMosaic::Result AreaMosaic::Track::compare(const QImage& image, Axis axis,
                                             const Estimate& estimate, bool automatic)
{
    const bool down = axis == Down;
    const int size = extent(image, axis);
    const qreal scale = image.devicePixelRatio();
    const int length = qRound(workingLength(qRound(size / scale), axis) * scale);
    if (length < 1 || length > size) return Lost;
    const QRect bounds = down ? QRect(0, size - length, image.width(), length)
                              : QRect(size - length, 0, length, image.height());
    auto current = image.copy(bounds);
    if (current.isNull()) return Limit;
    current.setDevicePixelRatio(1);
    if (merged.isNull()) {
        merged = image;
        accepted = compared = current;
        return Seed;
    }
    if (current.size() != accepted.size() || image.colorSpace() != merged.colorSpace()
        || scale != merged.devicePixelRatio()) return Lost;
    if (current == compared) {
        if (failures && !automatic) ++failures;
        return failures ? Lost : Still;
    }
    compared = current;
    const auto search = [&] { return classic(accepted, current, axis); };
    std::optional<int> delta;
    if (estimate) {
        const auto motion = automatic ? estimate(accepted, current)
            : estimate(registrationRegion(accepted, axis), registrationRegion(current, axis));
        if (motion) {
            const int v = down ? motion->y() : motion->x();
            const int other = down ? motion->x() : motion->y();
            if (!automatic && v > 0 && !other) ++votes;
            if (automatic) delta = history.decide(v, last, accepted.height() / scale, search);
            else if (v >= 0 && (!last || 2 * qAbs(*last - v) <= length)) delta = v;
        }
    } else {
        delta = search();
        if (delta && *delta > 0) ++votes;
    }
    if (!delta || *delta > length) {
        ++failures;
        return Lost;
    }
    if (*delta < 0) {
        if (failures) ++failures;
        return failures ? Lost : Still;
    }

    // Keep the full seed and repaint the whole new working rectangle, including
    // overlap. A changed zero-displacement frame can refresh the tail.
    const int d = *delta;
    QSize output = merged.size();
    if (down) output.rheight() += d;
    else output.rwidth() += d;
    if (qint64(output.width()) * output.height() > kMaxPixels) return Limit;
    QImage result(output, QImage::Format_ARGB32);
    if (result.isNull()) return Limit;
    result.setColorSpace(merged.colorSpace());
    QPainter painter(&result);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.drawImage(merged.rect(), merged, merged.rect());
    const QPoint origin(output.width() - current.width(), output.height() - current.height());
    painter.drawImage(origin, current);
    painter.end();
    result.setDevicePixelRatio(scale);
    merged = std::move(result);
    accepted = current;
    last = d;
    failures = 0;
    grew |= d > 0;
    return d ? Advanced : Still;
}

AreaMosaic::Result AreaMosaic::seed(const QImage& full, const QImage& reference)
{
    if (!finish().isNull() || full.isNull() || full.size() != reference.size()
        || full.devicePixelRatio() != reference.devicePixelRatio()
        || full.colorSpace() != reference.colorSpace()) return Lost;
    if (qint64(full.width()) * full.height() > kMaxPixels) return Limit;
    const auto image = full.convertToFormat(QImage::Format_ARGB32);
    if (image.isNull()) return Limit;
    AreaMosaic fresh;
    if (m_axis != Detect) fresh.choose(m_axis);
    const auto result = fresh.push(reference);
    if (result != Seed) return result;
    // Capture the working baseline separately. Only the first exposure is exported.
    if (m_axis != Right) fresh.m_down.merged = image;
    if (m_axis != Down) fresh.m_right.merged = image;
    *this = std::move(fresh);
    return Seed;
}

AreaMosaic::Result AreaMosaic::push(const QImage& image, const Estimate& estimate, bool automatic)
{
    if (image.isNull() || qMin(image.width(), image.height()) < minimumSide) return Lost;
    if (qint64(image.width()) * image.height() > kMaxPixels) return Limit;
    const auto frame = image.convertToFormat(QImage::Format_ARGB32);
    if (frame.isNull()) return Limit;
    if (m_axis == Down) return m_down.compare(frame, Down, estimate, automatic);
    if (m_axis == Right) return m_right.compare(frame, Right, estimate, automatic);
    const auto vertical = m_down.compare(frame, Down, estimate, false);
    if (m_down.votes >= votesToLock) {
        choose(Down);
        return vertical;
    }
    const auto horizontal = m_right.compare(frame, Right, estimate, false);
    if (m_right.votes >= votesToLock) choose(Right);
    return visibleAxis() == Right ? horizontal : vertical;
}

bool AreaMosaic::choose(Axis axis)
{
    if (axis == Detect || (m_axis != Detect && m_axis != axis)) return false;
    m_axis = axis;
    if (axis == Right) m_down = {};
    else m_right = {};
    return true;
}

AreaMosaic::Axis AreaMosaic::visibleAxis() const
{
    if (m_axis != Detect) return m_axis;
    return m_right.votes > m_down.votes ? Right : Down;
}

const AreaMosaic::Track& AreaMosaic::visible() const
{
    return visibleAxis() == Right ? m_right : m_down;
}

int AreaMosaic::length() const { return extent(visible().merged, visibleAxis()); }
int AreaMosaic::misses() const { return visible().failures; }
bool AreaMosaic::moved() const { return visible().grew; }
bool AreaMosaic::largeStep() const
{
    const auto& track = visible();
    return track.last.value_or(0) > track.accepted.height() / 2;
}

// Before lock the preview can follow the horizontal challenger. Only a
// three-vote win promotes it to the primary composition used by Done.
QImage AreaMosaic::finish() const { return m_axis == Right ? m_right.merged : m_down.merged; }
QImage AreaMosaic::previewSource() const { return visible().merged; }

QImage AreaMosaic::thumbnail() const
{
    auto preview = visible().merged.scaled(kPreviewEdge, kPreviewEdge, Qt::KeepAspectRatio,
                                          Qt::SmoothTransformation);
    preview.setDevicePixelRatio(1);
    return preview;
}
} // namespace SnapTray
