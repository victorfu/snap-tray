#pragma once

#include <memory>

namespace SnapTray {

// Keeps the LSUIElement app in the Dock (regular activation policy) while alive.
// The app returns to accessory mode once the last claim is destroyed, so Settings
// and an update session can overlap. Use on the GUI thread.
class DockPresenceClaim
{
public:
    DockPresenceClaim();
    ~DockPresenceClaim();

    DockPresenceClaim(const DockPresenceClaim&) = delete;
    DockPresenceClaim& operator=(const DockPresenceClaim&) = delete;
};

// Ends the claim once no SnapTray window has the keyboard, or at once if none has.
// Leaving the Dock makes macOS activate another app, and taking focus back right
// afterwards does not last, so a window in use keeps the app in the Dock.
void releaseDockPresenceWhenUnfocused(std::unique_ptr<DockPresenceClaim> claim);

} // namespace SnapTray
