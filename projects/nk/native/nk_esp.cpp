#include "nk_esp.h"

#include "nk_radar.h"
#include "nk_style.h"
#include "nk_ui.h"

#include "imgui.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace nk {
namespace {

constexpr int kEspModuleIndex = 2;
constexpr float kEspRange = 128.0f;
constexpr float kEyeHeight = 1.62f;
constexpr float kPlayerHeight = 1.8f;
constexpr float kPlayerHalfWidth = 0.3f;

struct EspBox {
    float minX;
    float minY;
    float maxX;
    float maxY;
    int meters;
    float hp;
    float hpMax;
};

std::vector<EspBox> g_boxes;
std::chrono::steady_clock::time_point g_lastUpdate{};
int g_lastFps = 0;
float g_lastWidth = 0.0f;
float g_lastHeight = 0.0f;

bool projectPoint(const RadarSnapshot& snapshot, const float eye[3], float halfW,
                  float halfH, float fx, float fy, const float point[3],
                  float& outX, float& outY) {
    const float dx = point[0] - eye[0];
    const float dy = point[1] - eye[1];
    const float dz = point[2] - eye[2];
    const float depth = dx * snapshot.camForward[0] +
                        dy * snapshot.camForward[1] +
                        dz * snapshot.camForward[2];
    if (!(depth > 0.05f)) return false;
    const float camX = dx * snapshot.camRight[0] + dy * snapshot.camRight[1] +
                       dz * snapshot.camRight[2];
    const float camY = dx * snapshot.camUp[0] + dy * snapshot.camUp[1] +
                       dz * snapshot.camUp[2];
    outX = halfW + (camX / depth) * fx;
    outY = halfH - (camY / depth) * fy;
    return std::isfinite(outX) && std::isfinite(outY);
}

void drawBox(ImDrawList* dl, const EspBox& box, const UiTheme& theme) {
    const float scale = std::max(0.65f, theme.scale);
    const float width = box.maxX - box.minX;
    const float height = box.maxY - box.minY;
    if (!(width > 1.0f && height > 1.0f)) return;

    const ImVec2 mn(box.minX, box.minY);
    const ImVec2 mx(box.maxX, box.maxY);
    const float cut = std::min({4.5f * scale, width * 0.18f, height * 0.18f});
    const ImU32 accent = theme.accent;
    const ImU32 accentSoft = style::withAlpha(accent, 0.95f);
    const ImU32 darkShadow = style::withAlpha(IM_COL32(0, 0, 0, 255), 0.30f);

    // Match the menu's cut-corner card language: soft shadow, tinted fill,
    // dark edge for readability, then the theme accent outline.
    style::fillChamfer(dl, ImVec2(mn.x, mn.y + 2.5f * scale),
                       ImVec2(mx.x, mx.y + 2.5f * scale), cut,
                       style::withAlpha(IM_COL32(0, 0, 0, 255), 0.18f));
    style::fillChamfer(dl, mn, mx, cut, style::withAlpha(accent, 0.055f));
    style::strokeChamfer(dl, mn, mx, cut, darkShadow, 2.6f * scale);
    style::strokeChamfer(
        dl, ImVec2(mn.x + 1.0f * scale, mn.y + 1.0f * scale),
        ImVec2(mx.x - 1.0f * scale, mx.y - 1.0f * scale),
        std::max(0.0f, cut - 0.5f * scale), accentSoft, 1.2f * scale);

    const bool healthValid =
        box.hpMax > 0.0f && std::isfinite(box.hp) && box.hp >= 0.0f;
    if (healthValid && height > 24.0f * scale && width > 12.0f * scale) {
        const float ratio = std::clamp(box.hp / box.hpMax, 0.0f, 1.0f);
        const float barHeight = 2.8f * scale;
        const float barY = mn.y + 4.0f * scale;
        const float barLeft = mn.x + 3.0f * scale;
        const float barRight =
            mx.x - std::max(3.0f * scale, cut * 0.8f);
        if (barRight > barLeft + 4.0f * scale) {
            const float radius = barHeight * 0.5f;
            dl->AddRectFilled(ImVec2(barLeft, barY),
                              ImVec2(barRight, barY + barHeight),
                              style::withAlpha(theme.window, 0.82f), radius);
            const float fillRight =
                barLeft + (barRight - barLeft) * ratio;
            if (fillRight > barLeft) {
                dl->AddRectFilled(
                    ImVec2(barLeft, barY), ImVec2(fillRight, barY + barHeight),
                    style::withAlpha(style::healthColor(box.hp, box.hpMax), 0.95f),
                    radius);
            }
            dl->AddRect(ImVec2(barLeft, barY),
                        ImVec2(barRight, barY + barHeight),
                        style::withAlpha(accent, 0.55f), radius, 0,
                        1.0f * scale);
        }
    }

    char label[64];
    if (healthValid) {
        std::snprintf(label, sizeof(label), "%dm  HP %.1f/%.1f", box.meters,
                      box.hp, box.hpMax);
    } else {
        std::snprintf(label, sizeof(label), "%dm", box.meters);
    }
    const float labelSize = std::max(11.0f, 15.0f * theme.textScale);
    const ImVec2 textSize = style::measureText(labelSize, label);
    const float padX = 6.0f * scale;
    const float padY = 3.0f * scale;
    const float barW = 2.0f * scale;
    const float gap = 5.0f * scale;
    const float chipWidth = padX * 2.0f + barW + gap + textSize.x;
    const float chipHeight = textSize.y + padY * 2.0f;
    ImVec2 chipMin(mn.x, mn.y - chipHeight - 3.0f * scale);
    if (chipMin.y < 2.0f * scale) chipMin.y = mn.y + 3.0f * scale;
    const ImVec2 chipMax(chipMin.x + chipWidth, chipMin.y + chipHeight);
    const float chipCut = std::max(2.0f * scale, std::min(4.0f * scale, chipHeight * 0.25f));
    style::fillChamfer(dl, chipMin, chipMax, chipCut,
                       style::withAlpha(theme.window, 0.90f));
    style::strokeChamfer(dl, chipMin, chipMax, chipCut,
                         style::withAlpha(accent, 0.70f), 1.0f * scale);
    dl->AddRectFilled(ImVec2(chipMin.x + padX, chipMin.y + padY),
                      ImVec2(chipMin.x + padX + barW, chipMax.y - padY),
                      style::withAlpha(accent, 0.95f), barW * 0.5f);
    style::boldText(dl, labelSize,
                    ImVec2(chipMin.x + padX + barW + gap,
                           chipMin.y + (chipHeight - textSize.y) * 0.5f),
                    theme.text, label);
}

}  // namespace

void drawEspOverlay(float width, float height) {
    if (width <= 0.0f || height <= 0.0f) return;
    if (!uiGetModule(kEspModuleIndex)) {
        g_boxes.clear();
        g_lastFps = 0;
        g_lastUpdate = {};
        g_lastWidth = 0.0f;
        g_lastHeight = 0.0f;
        return;
    }

    const UiTheme theme = uiGetTheme();
    const int fps = uiGetEspFps();
    const auto now = std::chrono::steady_clock::now();
    const bool sizeChanged = width != g_lastWidth || height != g_lastHeight;
    const bool needUpdate =
        g_lastFps != fps || g_lastUpdate.time_since_epoch().count() == 0 ||
        sizeChanged ||
        now - g_lastUpdate >= std::chrono::microseconds(1000000 / fps);

    if (needUpdate) {
        g_lastFps = fps;
        g_lastUpdate = now;
        g_lastWidth = width;
        g_lastHeight = height;
        g_boxes.clear();

        RadarSnapshot snapshot;
        if (playerGetRadarSnapshot(snapshot) && snapshot.cameraValid &&
            snapshot.tanHalfH > 0.05f && snapshot.tanHalfV > 0.05f) {
            float rightX = snapshot.camRight[0];
            float rightZ = snapshot.camRight[2];
            const float rightLen = std::sqrt(rightX * rightX + rightZ * rightZ);
            if (rightLen > 0.01f) {
                rightX /= rightLen;
                rightZ /= rightLen;
                const float eye[3] = {snapshot.lx, snapshot.ly + kEyeHeight,
                                      snapshot.lz};
                const float halfW = width * 0.5f;
                const float halfH = height * 0.5f;
                const float fx = halfW / snapshot.tanHalfH;
                const float fy = halfH / snapshot.tanHalfV;

                for (const RadarEntity& entity : snapshot.entities) {
                    const float dx = entity.x - eye[0];
                    const float dy = entity.y - eye[1];
                    const float dz = entity.z - eye[2];
                    const float dist2 = dx * dx + dy * dy + dz * dz;
                    if (dist2 > kEspRange * kEspRange) continue;

                    const float corners[4][3] = {
                        {entity.x - rightX * kPlayerHalfWidth, entity.y,
                         entity.z - rightZ * kPlayerHalfWidth},
                        {entity.x + rightX * kPlayerHalfWidth, entity.y,
                         entity.z + rightZ * kPlayerHalfWidth},
                        {entity.x - rightX * kPlayerHalfWidth, entity.y + kPlayerHeight,
                         entity.z - rightZ * kPlayerHalfWidth},
                        {entity.x + rightX * kPlayerHalfWidth, entity.y + kPlayerHeight,
                         entity.z + rightZ * kPlayerHalfWidth},
                    };

                    float minX = 1e30f;
                    float minY = 1e30f;
                    float maxX = -1e30f;
                    float maxY = -1e30f;
                    bool visible = true;
                    for (int i = 0; i < 4; ++i) {
                        float sx = 0.0f;
                        float sy = 0.0f;
                        if (!projectPoint(snapshot, eye, halfW, halfH, fx, fy,
                                          corners[i], sx, sy)) {
                            visible = false;
                            break;
                        }
                        minX = std::min(minX, sx);
                        minY = std::min(minY, sy);
                        maxX = std::max(maxX, sx);
                        maxY = std::max(maxY, sy);
                    }
                    if (!visible) continue;
                    if (maxX < 0.0f || minX > width || maxY < 0.0f || minY > height) {
                        continue;
                    }
                    if (maxX - minX < 1.0f || maxY - minY < 1.0f) continue;
                    g_boxes.push_back({minX, minY, maxX, maxY,
                                       (int)(std::sqrt(dist2) + 0.5f),
                                       entity.hp, entity.hpMax});
                }
            }
        }
        std::sort(g_boxes.begin(), g_boxes.end(),
                  [](const EspBox& a, const EspBox& b) { return a.meters > b.meters; });
    }

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (const EspBox& box : g_boxes) {
        drawBox(dl, box, theme);
    }
}

}  // namespace nk
