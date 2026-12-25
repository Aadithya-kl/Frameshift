#pragma once

#include "frameshift/channel.hpp"
#include "imgui.h"

namespace ui {

// Dark palette, chosen for contrast on #191919 and for colour-vision deficiency.
inline constexpr ImU32 page = IM_COL32(11, 11, 11, 255), surface = IM_COL32(25, 25, 25, 255), grid = IM_COL32(48, 48, 48, 255),
                       ink = IM_COL32(239, 239, 239, 255), muted = IM_COL32(156, 156, 156, 255),
                       blue = IM_COL32(51, 140, 237, 255), orange = IM_COL32(231, 102, 36, 255), aqua = IM_COL32(0, 168, 136, 255),
                       good = IM_COL32(10, 172, 35, 255), warning = IM_COL32(251, 179, 21, 255), critical = IM_COL32(220, 60, 61, 255);

void apply_style();

// Each panel fills the current ImGui child or window.
void tiles(const frameshift::Snapshot& s);
void frame_chart(const frameshift::Snapshot& s, float height);
void rate_chart(const frameshift::Snapshot& s, float height);
void details(const frameshift::Snapshot& s);
void controls(const frameshift::Snapshot& s, frameshift::Channel& channel);

}  // namespace ui
