#pragma once

#include <QImage>
#include <QPoint>
#include <QVector>

namespace SnapTray {

// All stored coordinates are physical pixels. Horizontal frames are rotated
// clockwise so a rightward gesture has the same seam rules as downward motion.
class AreaMosaic
{
public:
    enum Axis { Detect, Down, Right };
    enum Result { Seed, Advanced, Still, Lost, Limit };
    static constexpr int minimumSide = 100;
    static constexpr int votesToLock = 3;

    Result push(const QImage& image, QPoint translation = {});
    bool choose(Axis axis);
    Axis axis() const { return m_axis; }
    Axis visibleAxis() const;
    QImage finish() const;
    QImage thumbnail() const;
    QImage reference() const;
    int length() const;
    int step(int extent) const;
    bool largeStep() const;

private:
    struct Track {
        QImage anchor;
        QVector<QImage> pieces;
        int start = 0;
        int length = 0;
        QVector<int> history;
        bool append(const QImage& frame, int delta);
        QImage paint(bool small) const;
    };
    const Track& visible() const;
    Track m_down;
    Track m_right;
    Axis m_axis = Detect;
};

} // namespace SnapTray
