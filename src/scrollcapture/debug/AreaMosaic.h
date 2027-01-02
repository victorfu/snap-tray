#pragma once

#include <QHash>
#include <QImage>
#include <QPoint>
#include <functional>
#include <optional>

namespace SnapTray {

// The registration callback receives the two working images in screen
// orientation. Its signed displacement is in source pixels, not points.
class AreaMosaic
{
public:
    enum Axis { Detect, Down, Right };
    enum Result { Seed, Advanced, Still, Lost, Limit };
    using Estimate = std::function<std::optional<QPoint>(const QImage&, const QImage&)>;
    static constexpr int minimumSide = 100;
    static constexpr int votesToLock = 3;
    struct Automatic {
        std::optional<int> fixed;
        QHash<int, int> frequency;
        std::optional<int> decide(int displacement, std::optional<int> last, qreal height,
                                  const std::function<std::optional<int>()>& classic);
    };
    static std::optional<int> classic(const QImage& a, const QImage& b, Axis axis);
    static int workingLength(int extent, Axis axis);

    Result seed(const QImage& full, const QImage& reference);
    Result push(const QImage& image, const Estimate& estimate = {}, bool automatic = false);
    bool choose(Axis axis);
    Axis axis() const { return m_axis; }
    Axis visibleAxis() const;
    QImage finish() const;
    QImage previewSource() const;
    QImage thumbnail() const;
    int length() const;
    bool largeStep() const;
    int misses() const;
    bool moved() const;

private:
    struct Track {
        QImage merged;
        QImage accepted;
        QImage compared;
        std::optional<int> last;
        int votes = 0;
        int failures = 0;
        bool grew = false;
        Automatic history;
        Result compare(const QImage& image, Axis axis, const Estimate& estimate, bool automatic);
    };
    const Track& visible() const;
    Track m_down;
    Track m_right;
    Axis m_axis = Detect;
};

} // namespace SnapTray
