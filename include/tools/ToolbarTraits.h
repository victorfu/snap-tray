#pragma once

#include <array>
#include <climits>

#include "tools/ToolId.h"

// Toolbar grouping and collapse order (#224). One table, no switch.
enum class ToolbarGroup { Draw = 0, Assist = 1, Finish = 2 };

constexpr int kNeverCollapse = INT_MAX;

namespace ToolbarTraitsDetail {
struct Entry {
    bool locked = false;
    ToolbarGroup group;
    int collapsePriority; // lower collapses first
    bool exportAction = false;
};

// Base priority for drawing tools without an explicit rank. The view model
// subtracts the button's row index, so later buttons collapse first.
constexpr int kDrawBasePriority = 1000;

constexpr std::array<Entry, static_cast<int>(ToolId::Count)> makeTable()
{
    std::array<Entry, static_cast<int>(ToolId::Count)> t{};
    for (auto& e : t) e = {false, ToolbarGroup::Draw, kDrawBasePriority};
    auto set = [&t](ToolId id, ToolbarGroup g, int p) { t[static_cast<int>(id)] = {false, g, p}; };
    // Assist group
    set(ToolId::RemoveBackground, ToolbarGroup::Assist, 5);
    set(ToolId::QRCode, ToolbarGroup::Assist, 10);
    set(ToolId::DelayedCapture, ToolbarGroup::Assist, 15);
    set(ToolId::OCR, ToolbarGroup::Assist, 20);
    set(ToolId::LiveText, ToolbarGroup::Assist, 19);
    set(ToolId::Measure, ToolbarGroup::Assist, 35);
    set(ToolId::Crop, ToolbarGroup::Assist, 36);
    set(ToolId::CutOut, ToolbarGroup::Assist, 34);
    set(ToolId::Beautify, ToolbarGroup::Assist, 37);
    set(ToolId::CanvasBlackboard, ToolbarGroup::Assist, 38);
    set(ToolId::CanvasWhiteboard, ToolbarGroup::Assist, 39);
    set(ToolId::Clear, ToolbarGroup::Assist, 45);
    set(ToolId::Undo, ToolbarGroup::Assist, kNeverCollapse);
    set(ToolId::Redo, ToolbarGroup::Assist, kNeverCollapse);
    // Draw group, explicit ranks
    set(ToolId::EmojiSticker, ToolbarGroup::Draw, 40);
    set(ToolId::StepBadge, ToolbarGroup::Draw, 50);
    set(ToolId::Eraser, ToolbarGroup::Draw, 60);
    set(ToolId::Mosaic, ToolbarGroup::Draw, 70);
    // Finish group
    set(ToolId::SendToDevice, ToolbarGroup::Finish, kNeverCollapse);
    set(ToolId::Pin, ToolbarGroup::Finish, kNeverCollapse);
    set(ToolId::Save, ToolbarGroup::Finish, kNeverCollapse);
    set(ToolId::Copy, ToolbarGroup::Finish, kNeverCollapse);
    set(ToolId::Cancel, ToolbarGroup::Finish, kNeverCollapse);
    set(ToolId::Exit, ToolbarGroup::Finish, kNeverCollapse);
    set(ToolId::Done, ToolbarGroup::Finish, kNeverCollapse);
    for (auto id : {ToolId::Undo, ToolId::Redo, ToolId::Pin, ToolId::Save, ToolId::Copy})
        t[static_cast<int>(id)].locked = true;
    for (auto id : {ToolId::SendToDevice, ToolId::Pin, ToolId::Save, ToolId::Copy})
        t[static_cast<int>(id)].exportAction = true;
    return t;
}
inline constexpr auto kTable = makeTable();
} // namespace ToolbarTraitsDetail

constexpr ToolbarGroup toolbarGroup(ToolId id)
{
    return ToolbarTraitsDetail::kTable[static_cast<int>(id)].group;
}

constexpr int toolbarCollapsePriority(ToolId id)
{
    return ToolbarTraitsDetail::kTable[static_cast<int>(id)].collapsePriority;
}

constexpr bool toolbarToolLocked(ToolId id)
{
    return ToolbarTraitsDetail::kTable[static_cast<int>(id)].locked;
}

constexpr bool toolbarExportAction(ToolId id)
{
    return ToolbarTraitsDetail::kTable[static_cast<int>(id)].exportAction;
}

// Pin's Done button is accented but does not export an image.
constexpr bool toolbarAction(ToolId id)
{
    return toolbarExportAction(id) || id == ToolId::Done;
}

constexpr bool toolbarAssistSeparator(ToolId id, bool pin)
{
    return id == ToolId::OCR || (pin && id == ToolId::Undo);
}
