#include "nk_radar.h"

#include "nk_style.h"
#include "nk_ui.h"

#include "imgui.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <vector>

namespace nk {
namespace {

constexpr const char* kRadarPath = "/data/data/com.netease.x19/files/nk_radar.txt";
constexpr int kRadarModuleIndex = 5;
constexpr float kRadarRange = 64.0f;

bool readSnapshot(RadarSnapshot& out) {
    FILE* f = fopen(kRadarPath, "r");
    if (f == nullptr) return false;

    RadarSnapshot temp;
    temp.lhpMax = 20.0f;
    int count = 0;
    bool ok = true;
    if (fscanf(f, "%f %f %f %f %f", &temp.lx, &temp.ly, &temp.lz, &temp.yaw, &temp.lhp) != 5) {
        ok = false;
    }
    if (ok && (fscanf(f, "%d", &count) != 1 || count < 0 || count > 256)) {
        ok = false;
    }
    if (ok) {
        temp.entities.reserve((size_t)count);
        for (int i = 0; i < count; ++i) {
            RadarEntity e{};
            if (fscanf(f, "%f %f %f %f", &e.x, &e.y, &e.z, &e.hp) != 4) {
                ok = false;
                break;
            }
            e.hpMax = 20.0f;
            temp.entities.push_back(e);
        }
    }
    fclose(f);
    if (!ok) return false;
    temp.valid = true;
    out = temp;
    return true;
}

void drawRadarFrame(ImDrawList* dl, const ImVec2& center, float radius, bool hasData,
                    float yawDeg, const UiTheme& theme) {
    const float scale = std::max(0.65f, theme.scale);
    const ImU32 accent = theme.accent;
    const ImU32 accentSoft = style::withAlpha(accent, 0.92f);
    const ImU32 accentDim = style::withAlpha(accent, 0.55f);
    const ImU32 accentFaint = style::withAlpha(accent, 0.16f);
    const ImU32 gridSoft = style::withAlpha(theme.text, 0.08f);
    const ImU32 windowFill = style::withAlpha(theme.window, 0.90f);
    const ImU32 cardFill = style::withAlpha(theme.card, 0.38f);

    dl->AddCircleFilled(center, radius + 5.0f * scale,
                        style::withAlpha(accent, 0.04f), 80);
    dl->AddCircleFilled(center, radius + 2.0f * scale,
                        style::withAlpha(accent, 0.075f), 80);
    dl->AddCircleFilled(center, radius, windowFill, 80);
    dl->AddCircleFilled(center, radius * 0.52f, cardFill, 56);

    dl->AddCircle(center, radius, accentSoft, 80, 1.8f * scale);
    dl->AddCircle(center, radius * 0.52f, accentFaint, 56, 1.0f * scale);
    dl->AddLine(ImVec2(center.x - radius * 0.78f, center.y),
                ImVec2(center.x + radius * 0.78f, center.y), gridSoft, 1.0f * scale);
    dl->AddLine(ImVec2(center.x, center.y - radius * 0.78f),
                ImVec2(center.x, center.y + radius * 0.78f), gridSoft, 1.0f * scale);

    for (int i = 0; i < 48; ++i) {
        const float angle =
            (float)i / 48.0f * 2.0f * 3.14159265358979323846f;
        const bool major = (i % 6) == 0;
        const float length = (major ? 7.0f : 3.5f) * scale;
        const float outer = radius - 2.0f * scale;
        dl->AddLine(ImVec2(center.x + cosf(angle) * (outer - length),
                           center.y + sinf(angle) * (outer - length)),
                    ImVec2(center.x + cosf(angle) * outer,
                           center.y + sinf(angle) * outer),
                    style::withAlpha(accent, major ? 0.55f : 0.20f), 1.0f * scale);
    }

    // Title chip, styled like the menu's section headers.
    const float titleSize = 18.0f * theme.textScale;
    const float subSize = 12.0f * theme.textScale;
    const ImVec2 titleTs = style::measureText(titleSize, "雷达");
    const ImVec2 subTs = style::measureText(subSize, "RADAR");
    const float padX = 10.0f * scale;
    const float padY = 5.0f * scale;
    const float barW = 2.4f * scale;
    const float gap = 7.0f * scale;
    const float gap2 = 8.0f * scale;
    const float chipW = padX * 2.0f + barW + gap + titleTs.x + gap2 + subTs.x;
    const float chipH = std::max(titleTs.y, subTs.y) + padY * 2.0f;
    ImVec2 chipMin(center.x - radius, center.y - radius - chipH - 8.0f * scale);
    if (chipMin.y < 2.0f * scale) chipMin.y = 2.0f * scale;
    const ImVec2 chipMax(chipMin.x + chipW, chipMin.y + chipH);
    const float chipCut = std::max(2.0f * scale, std::min(4.5f * scale, chipH * 0.3f));
    style::fillChamfer(dl, chipMin, chipMax, chipCut,
                       style::withAlpha(theme.window, 0.90f));
    style::strokeChamfer(dl, chipMin, chipMax, chipCut,
                         style::withAlpha(accent, 0.55f), 1.0f * scale);
    const float barX = chipMin.x + padX;
    dl->AddRectFilled(ImVec2(barX, chipMin.y + padY),
                      ImVec2(barX + barW, chipMax.y - padY), accent, barW * 0.5f);
    style::boldText(dl, titleSize,
                    ImVec2(barX + barW + gap,
                           chipMin.y + (chipH - titleTs.y) * 0.5f),
                    theme.text, "雷达");
    style::boldText(dl, subSize,
                    ImVec2(barX + barW + gap + titleTs.x + gap2,
                           chipMin.y + (chipH - subTs.y) * 0.5f),
                    style::withAlpha(theme.textDim, 0.90f), "RADAR");

    if (!hasData) {
        const float waitSize = 15.0f * theme.textScale;
        const ImVec2 waitTs = style::measureText(waitSize, "WAIT");
        style::boldText(dl, waitSize,
                        ImVec2(center.x - waitTs.x * 0.5f,
                               center.y - waitTs.y * 0.5f),
                        accentDim, "WAIT");
        return;
    }

    // North indicator rotates with the view; the radar itself is view-up.
    const float yawRad = yawDeg * 3.14159265358979323846f / 180.0f;
    const float nx = -sinf(yawRad);
    const float ny = -cosf(yawRad);
    dl->AddLine(ImVec2(center.x + nx * (radius - 22.0f * scale),
                       center.y + ny * (radius - 22.0f * scale)),
                ImVec2(center.x + nx * (radius - 6.0f * scale),
                       center.y + ny * (radius - 6.0f * scale)),
                style::withAlpha(accent, 0.80f), 1.5f * scale);
    const float northSize = 12.0f * theme.textScale;
    const ImVec2 northTs = style::measureText(northSize, "N");
    style::boldText(dl, northSize,
                    ImVec2(center.x + nx * radius * 0.82f - northTs.x * 0.5f,
                           center.y + ny * radius * 0.82f - northTs.y * 0.5f),
                    accentSoft, "N");

    // Local player marker: a small accent triangle with a soft halo.
    const float r = std::max(5.0f * scale, radius * 0.050f);
    dl->AddCircleFilled(center, r * 2.0f, style::withAlpha(accent, 0.10f), 32);
    dl->AddCircleFilled(center, r * 1.25f,
                        style::withAlpha(theme.window, 0.80f), 24);
    dl->AddTriangleFilled(ImVec2(center.x, center.y - r * 1.25f),
                          ImVec2(center.x - r * 0.95f, center.y + r * 0.95f),
                          ImVec2(center.x + r * 0.95f, center.y + r * 0.95f),
                          theme.accentSecondary);
    dl->AddCircleFilled(center, r * 0.24f, IM_COL32(255, 255, 255, 225), 12);
}

}  // namespace

void drawRadarOverlay(float width, float height) {
    if (width <= 0.0f || height <= 0.0f) return;
    if (!uiGetModule(kRadarModuleIndex)) return;

    static RadarSnapshot fileSnapshot;
    static auto lastRead = std::chrono::steady_clock::time_point{};
    RadarSnapshot nativeSnapshot;
    const bool haveNative = playerGetRadarSnapshot(nativeSnapshot);
    RadarSnapshot* snapshotPtr = &nativeSnapshot;
    if (!haveNative) {
        const auto now = std::chrono::steady_clock::now();
        if (lastRead.time_since_epoch().count() == 0 ||
            now - lastRead >= std::chrono::milliseconds(100)) {
            lastRead = now;
            readSnapshot(fileSnapshot);
        }
        snapshotPtr = &fileSnapshot;
    }
    const RadarSnapshot& snapshot = *snapshotPtr;
    const UiTheme theme = uiGetTheme();

    const float minDim = std::min(width, height);
    const float radius = minDim * 0.155f;
    const float margin = minDim * 0.035f;
    const ImVec2 center(margin + radius, margin + radius + minDim * 0.03f);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    drawRadarFrame(dl, center, radius, snapshot.valid, snapshot.yaw, theme);
    if (!snapshot.valid) return;

    const float yawRad = snapshot.yaw * 3.14159265358979323846f / 180.0f;
    const float cy = std::cos(yawRad);
    const float sy = std::sin(yawRad);
    const float scale = radius / kRadarRange;
    const float dot = std::max(2.5f * std::max(0.65f, theme.scale),
                               radius * 0.028f);

    for (const RadarEntity& e : snapshot.entities) {
        const float dx = e.x - snapshot.lx;
        const float dz = e.z - snapshot.lz;
        if (dx * dx + dz * dz > kRadarRange * kRadarRange) continue;
        // Native camera yaw: forward = (sin(yaw), -cos(yaw)), right = (cos(yaw), sin(yaw)).
        const float right = dx * cy + dz * sy;
        const float forward = dx * sy - dz * cy;
        const ImVec2 pos(center.x + right * scale, center.y - forward * scale);
        const ImU32 baseColor =
            e.hpMax > 0.0f && std::isfinite(e.hp) && e.hp >= 0.0f
                ? style::healthColor(e.hp, e.hpMax)
                : theme.accent;
        dl->AddCircleFilled(pos, dot * 1.8f,
                            style::withAlpha(baseColor, 0.10f), 16);
        dl->AddCircleFilled(pos, dot + 1.3f * std::max(0.65f, theme.scale),
                            style::withAlpha(IM_COL32(5, 8, 14, 255), 0.85f), 16);
        dl->AddCircleFilled(pos, dot, style::withAlpha(baseColor, 0.95f), 16);
    }

    if (snapshot.lhpMax > 0.0f && std::isfinite(snapshot.lhp)) {
        char hpLabel[64];
        std::snprintf(hpLabel, sizeof(hpLabel), "HP %.1f/%.1f", snapshot.lhp,
                      snapshot.lhpMax);
        const float hpSize = 13.0f * theme.textScale;
        const ImVec2 hpTs = style::measureText(hpSize, hpLabel);
        const float padX = 7.0f * scale;
        const float padY = 4.0f * scale;
        const float barW = 2.0f * scale;
        const float gap = 5.0f * scale;
        const float chipW = padX * 2.0f + barW + gap + hpTs.x;
        const float chipH = hpTs.y + padY * 2.0f;
        ImVec2 chipMin(center.x - radius, center.y + radius + 8.0f * scale);
        if (chipMin.y + chipH > height - 2.0f * scale) {
            chipMin.y = height - chipH - 2.0f * scale;
        }
        const ImVec2 chipMax(chipMin.x + chipW, chipMin.y + chipH);
        const float chipCut = std::max(2.0f * scale,
                                       std::min(4.0f * scale, chipH * 0.3f));
        style::fillChamfer(dl, chipMin, chipMax, chipCut,
                           style::withAlpha(theme.window, 0.88f));
        style::strokeChamfer(dl, chipMin, chipMax, chipCut,
                             style::withAlpha(theme.accent, 0.55f),
                             1.0f * scale);
        dl->AddRectFilled(
            ImVec2(chipMin.x + padX, chipMin.y + padY),
            ImVec2(chipMin.x + padX + barW, chipMax.y - padY),
            style::healthColor(snapshot.lhp, snapshot.lhpMax), barW * 0.5f);
        style::boldText(dl, hpSize,
                        ImVec2(chipMin.x + padX + barW + gap,
                               chipMin.y + (chipH - hpTs.y) * 0.5f),
                        theme.text, hpLabel);
    }
}

}  // namespace nk
