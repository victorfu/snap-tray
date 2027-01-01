#pragma once

#include <functional>

class QScreen;

namespace SnapTray {

// Keeps the pointer on one screen for the length of a drag. Where monitors of
// different sizes touch, the pointer otherwise slips onto the neighbour and
// cannot follow the shared edge to the corner of the screen being captured.
// Only Windows confines the pointer; elsewhere this does nothing.
class CursorConfinement
{
public:
    // Confines to the screen, or releases for nullptr. Returns whether the
    // pointer is now confined.
    using Clip = std::function<bool(QScreen*)>;

    explicit CursorConfinement(Clip clip = platformClip());
    ~CursorConfinement();
    CursorConfinement(const CursorConfinement&) = delete;
    CursorConfinement& operator=(const CursorConfinement&) = delete;

    void confineTo(QScreen* screen);
    void release();

private:
    static Clip platformClip();

    Clip m_clip;
    bool m_confined = false;
};

} // namespace SnapTray
