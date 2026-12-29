#pragma once

#include "imgui.h"
#include "nk_ui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace nk {
namespace style {

inline float clamp01(float value) {
    return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
}

inline ImU32 withAlpha(ImU32 color, float alpha) {
    const int a = (int)(((color >> IM_COL32_A_SHIFT) & 0xFF) * clamp01(alpha));
    return (color & ~IM_COL32_A_MASK) | ((ImU32)(a < 0 ? 0 : (a > 255 ? 255 : a)) << IM_COL32_A_SHIFT);
}

inline ImU32 mixColor(ImU32 a, ImU32 b, float t) {
    t = clamp01(t);
    const ImVec4 ca = ImGui::ColorConvertU32ToFloat4(a);
    const ImVec4 cb = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32(
        ImVec4(ca.x + (cb.x - ca.x) * t, ca.y + (cb.y - ca.y) * t,
               ca.z + (cb.z - ca.z) * t, ca.w + (cb.w - ca.w) * t));
}

inline ImU32 healthColor(float current, float maximum) {
    const float t = maximum > 0.0001f ? clamp01(current / maximum) : 0.0f;
    const ImU32 red = IM_COL32(255, 86, 86, 255);
    const ImU32 yellow = IM_COL32(255, 205, 90, 255);
    const ImU32 green = IM_COL32(96, 225, 145, 255);
    return t < 0.5f ? mixColor(red, yellow, t * 2.0f)
                    : mixColor(yellow, green, (t - 0.5f) * 2.0f);
}

inline ImVec2 measureText(float size, const char* text) {
    return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
}

inline void boldText(ImDrawList* dl, float size, ImVec2 pos, ImU32 color, const char* text) {
    dl->AddText(ImGui::GetFont(), size, pos, color, text);
    dl->AddText(ImGui::GetFont(), size, ImVec2(pos.x + std::max(0.6f, size * 0.03f), pos.y),
                color, text);
}

// Matches the main menu's two-cut-corner card shape (top-right and bottom-left).
inline void chamferPath(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float cut) {
    const float maxCut = std::min((mx.x - mn.x) * 0.5f, (mx.y - mn.y) * 0.5f);
    cut = std::clamp(cut, 0.0f, std::max(0.0f, maxCut));
    dl->PathClear();
    dl->PathLineTo(ImVec2(mn.x, mn.y));
    dl->PathLineTo(ImVec2(mx.x - cut, mn.y));
    dl->PathLineTo(ImVec2(mx.x, mn.y + cut));
    dl->PathLineTo(ImVec2(mx.x, mx.y));
    dl->PathLineTo(ImVec2(mn.x + cut, mx.y));
    dl->PathLineTo(ImVec2(mn.x, mx.y - cut));
}

inline void fillChamfer(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float cut, ImU32 color) {
    chamferPath(dl, mn, mx, cut);
    dl->PathFillConvex(color);
}

inline void strokeChamfer(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float cut, ImU32 color,
                          float thickness) {
    chamferPath(dl, mn, mx, cut);
    dl->PathStroke(color, ImDrawFlags_Closed, thickness);
}

}  // namespace style
}  // namespace nk
