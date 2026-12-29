#include "nk_kill_effects.h"

#include "imgui.h"
#include "nk_radar.h"
#include "nk_style.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>
#include <vector>

namespace nk {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kEyeHeight = 1.62f;
constexpr int kMaxEffects = 12;

// 光柱, matching the reference layout: 20 thin vertical boxes on a circle.
constexpr int kPillarCount = 20;
constexpr float kPillarRadius = 0.6f;
constexpr float kPillarHeight = 3.0f;
constexpr float kPillarThickness = 0.06f;
constexpr float kPillarStagger = 0.03f;
constexpr float kPillarLife = 3.0f;
constexpr float kPillarTotal =
    kPillarLife + (kPillarCount - 1) * kPillarStagger;

// 闪电, matching the reference: 28 base boxes and 7 parallel lightning lines
// per segment, with two 0.5s stages separated by a 0.05s gap.
constexpr int kLightningRows = 7;
constexpr int kLightningCols = 4;
constexpr float kLightningGridX = 0.15f;
constexpr float kLightningGridZ = 0.30f;
constexpr float kLightningThickness = 0.06f;
constexpr float kLightningBoxHeight = 3.0f;
constexpr float kLightningMidHeight = 3.0f;
constexpr float kLightningTopHeight = 5.0f;
constexpr float kLightningStage1 = 0.5f;
constexpr float kLightningGap = 0.05f;
constexpr float kLightningStage2 = 0.5f;
constexpr float kLightningTotal =
    kLightningStage1 + kLightningGap + kLightningStage2;
constexpr int kLightningBeams = 7;
constexpr float kLightningBeamWidth = 0.9f;
constexpr float kTan30 = 0.57735026918962576451f;

constexpr ImU32 kPillarCore = IM_COL32(255, 236, 150, 255);
constexpr ImU32 kPillarGlow = IM_COL32(255, 186, 44, 255);
constexpr ImU32 kLightningCore = IM_COL32(246, 252, 255, 255);
constexpr ImU32 kLightningGlow = IM_COL32(118, 196, 255, 255);

struct EffectEvent {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    uint64_t startMs = 0;
    int type = 0;
};

std::mutex g_mutex;
std::vector<EffectEvent> g_events;

uint64_t nowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

float effectDuration(int type) {
    return type == 1 ? kLightningTotal : kPillarTotal;
}

}  // namespace

void pushKillEffect(float x, float y, float z, int type) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return;
    if (std::fabs(x) > 30000000.0f || std::fabs(y) > 30000000.0f ||
        std::fabs(z) > 30000000.0f) {
        return;
    }
    if (type != 1) type = 0;
    const EffectEvent event{x, y, z, nowMs(), type};
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_events.size() >= static_cast<size_t>(kMaxEffects)) {
        g_events.erase(g_events.begin());
    }
    g_events.push_back(event);
}

void drawKillEffectOverlay(float width, float height) {
    if (width <= 0.0f || height <= 0.0f) return;

    const uint64_t now = nowMs();
    std::vector<EffectEvent> active;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        std::vector<EffectEvent> keep;
        keep.reserve(g_events.size());
        for (const EffectEvent& event : g_events) {
            if (now < event.startMs) {
                keep.push_back(event);
                active.push_back(event);
                continue;
            }
            const float age = static_cast<float>(now - event.startMs) / 1000.0f;
            if (age <= effectDuration(event.type) + 0.15f) {
                keep.push_back(event);
                active.push_back(event);
            }
        }
        g_events.swap(keep);
    }
    if (active.empty()) return;

    RadarSnapshot snapshot;
    if (!playerGetRadarSnapshot(snapshot) || !snapshot.cameraValid ||
        !(snapshot.tanHalfH > 0.01f) || !(snapshot.tanHalfV > 0.01f)) {
        return;
    }

    const float focalX = width * 0.5f / snapshot.tanHalfH;
    const float focalY = height * 0.5f / snapshot.tanHalfV;
    const float eyeY = snapshot.ly + kEyeHeight;
    ImDrawList* drawList = ImGui::GetBackgroundDrawList();

    const auto project = [&](float x, float y, float z, ImVec2& out,
                             float& depth) -> bool {
        const float dx = x - snapshot.lx;
        const float dy = y - eyeY;
        const float dz = z - snapshot.lz;
        const float d = dx * snapshot.camForward[0] +
                        dy * snapshot.camForward[1] +
                        dz * snapshot.camForward[2];
        if (!(d > 0.05f) || !std::isfinite(d)) return false;
        const float rx = dx * snapshot.camRight[0] +
                         dy * snapshot.camRight[1] +
                         dz * snapshot.camRight[2];
        const float uy = dx * snapshot.camUp[0] +
                         dy * snapshot.camUp[1] +
                         dz * snapshot.camUp[2];
        out.x = width * 0.5f + (rx / d) * focalX;
        out.y = height * 0.5f - (uy / d) * focalY;
        depth = d;
        return std::isfinite(out.x) && std::isfinite(out.y);
    };

    const auto drawGlowLine = [&](ImVec2 a, ImVec2 b, ImU32 core, ImU32 glow,
                                  float lineWidth, float alpha) {
        if (!(alpha > 0.002f)) return;
        lineWidth = std::clamp(lineWidth, 1.0f, 18.0f);
        drawList->AddLine(a, b, style::withAlpha(glow, alpha * 0.16f),
                          lineWidth * 4.2f);
        drawList->AddLine(a, b, style::withAlpha(glow, alpha * 0.34f),
                          lineWidth * 2.2f);
        drawList->AddLine(a, b, style::withAlpha(core, alpha), lineWidth);
    };

    const auto drawProjectedLine = [&](float ax, float ay, float az, float bx,
                                       float by, float bz, ImU32 core,
                                       ImU32 glow, float lineWidth,
                                       float alpha) {
        ImVec2 a;
        ImVec2 b;
        float da = 0.0f;
        float db = 0.0f;
        if (!project(ax, ay, az, a, da) || !project(bx, by, bz, b, db)) return;
        drawGlowLine(a, b, core, glow, lineWidth, alpha);
    };

    const auto drawBeam = [&](float x, float z, float y0, float y1,
                              float thickness, ImU32 core, ImU32 glow,
                              float alpha) {
        ImVec2 a;
        ImVec2 b;
        float da = 0.0f;
        float db = 0.0f;
        if (!project(x, y0, z, a, da) || !project(x, y1, z, b, db)) return;
        const float depth = std::max(0.05f, (da + db) * 0.5f);
        const float beamWidth = thickness * focalY / depth;
        drawGlowLine(a, b, core, glow, beamWidth, alpha);
    };

    const float lightningLineWidth =
        std::clamp(std::min(width, height) / 850.0f, 1.2f, 2.4f);

    for (const EffectEvent& event : active) {
        if (now < event.startMs) continue;
        const float age =
            static_cast<float>(now - event.startMs) / 1000.0f;
        const float baseX = event.x;
        const float baseY = event.y;
        const float baseZ = event.z;

        if (event.type == 0) {
            // 光柱: ring of vertical golden beams, appearing one by one.
            for (int i = 0; i < kPillarCount; ++i) {
                const float beamAge = age - i * kPillarStagger;
                if (beamAge < 0.0f || beamAge > kPillarLife) continue;
                const float fadeIn = std::min(1.0f, beamAge / 0.08f);
                const float fadeOut =
                    std::min(1.0f, (kPillarLife - beamAge) / 0.50f);
                const float alpha = std::min(fadeIn, fadeOut) * 0.95f;
                const float angle =
                    2.0f * kPi * static_cast<float>(i) / kPillarCount;
                const float bx = baseX + std::cos(angle) * kPillarRadius;
                const float bz = baseZ + std::sin(angle) * kPillarRadius;
                drawBeam(bx, bz, baseY - kPillarHeight * 0.5f,
                         baseY + kPillarHeight * 0.5f, kPillarThickness,
                         kPillarCore, kPillarGlow, alpha);
            }
            continue;
        }

        // 闪电: two short stages, matching the reference timing.
        const bool stage1 = age >= 0.0f && age < kLightningStage1;
        const bool stage2 =
            age >= kLightningStage1 + kLightningGap &&
            age < kLightningStage1 + kLightningGap + kLightningStage2;
        if (!stage1 && !stage2) continue;
        const float stageAge =
            stage1 ? age : age - (kLightningStage1 + kLightningGap);
        const float stageLife = kLightningStage1;
        const float fadeIn = std::min(1.0f, stageAge / 0.04f);
        const float fadeOut =
            std::min(1.0f, (stageLife - stageAge) / 0.06f);
        const float alpha = std::min(fadeIn, fadeOut) * 0.95f;

        const float yBase = baseY;
        const float yTop = baseY + kLightningBoxHeight;
        for (int row = 0; row < kLightningRows; ++row) {
            const float bx =
                baseX + (row - (kLightningRows - 1) * 0.5f) * kLightningGridX;
            for (int col = 0; col < kLightningCols; ++col) {
                const float bz =
                    baseZ +
                    (col - (kLightningCols - 1) * 0.5f) * kLightningGridZ;
                drawBeam(bx, bz, yBase, yTop, kLightningThickness,
                         kLightningCore, kLightningGlow, alpha);
            }
        }

        const auto drawBundle = [&](float ax, float ay, float az, float bx,
                                    float by, float bz) {
            for (int i = 0; i < kLightningBeams; ++i) {
                const float offset =
                    -kLightningBeamWidth * 0.5f +
                    kLightningBeamWidth * static_cast<float>(i) /
                        (kLightningBeams - 1);
                drawProjectedLine(ax, ay, az + offset, bx, by, bz + offset,
                                  kLightningCore, kLightningGlow,
                                  lightningLineWidth, alpha);
            }
        };

        const float dx2 = kLightningMidHeight * kTan30;
        const float dx1 = kLightningTopHeight * kTan30;
        const float yMidStart = baseY + kLightningBoxHeight;
        const float yMidEnd = yMidStart + kLightningMidHeight;
        const float yBranchTop = yMidEnd + kLightningTopHeight;

        if (stage1) {
            drawBundle(baseX, yMidStart, baseZ, baseX - dx2, yMidEnd, baseZ);
            drawBundle(baseX - dx2, yMidEnd, baseZ, baseX - dx2 + dx1,
                       yBranchTop, baseZ);
        } else {
            drawBundle(baseX, yMidStart, baseZ, baseX - dx2, yMidEnd, baseZ);
            drawBundle(baseX - dx2, yMidEnd, baseZ, baseX - dx2 + dx1,
                       yBranchTop, baseZ);
            drawBundle(baseX, yMidStart, baseZ, baseX + dx2, yMidEnd, baseZ);
            drawBundle(baseX + dx2, yMidEnd, baseZ, baseX + dx2 - dx1,
                       yBranchTop, baseZ);
        }
    }
}

}  // namespace nk
