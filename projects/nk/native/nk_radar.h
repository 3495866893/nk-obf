#pragma once

#include <vector>

namespace nk {

struct RadarEntity {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float hp = 0.0f;
    float hpMax = 0.0f;
};

struct RadarSnapshot {
    bool valid = false;
    float lx = 0.0f;
    float ly = 0.0f;
    float lz = 0.0f;
    float yaw = 0.0f;
    float lhp = 0.0f;
    float lhpMax = 0.0f;
    bool cameraValid = false;
    float camForward[3] = {0.0f, 0.0f, -1.0f};
    float camRight[3] = {1.0f, 0.0f, 0.0f};
    float camUp[3] = {0.0f, 1.0f, 0.0f};
    float tanHalfH = 0.0f;
    float tanHalfV = 0.0f;
    std::vector<RadarEntity> entities;
};

// Native online data source. Returns true while a local player is available.
bool playerGetRadarSnapshot(RadarSnapshot& out);

// Draws the radar overlay when the Radar module is enabled. Call once per
// ImGui frame between NewFrame() and Render().
void drawRadarOverlay(float width, float height);

}  // namespace nk
