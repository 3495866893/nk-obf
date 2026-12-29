#pragma once

namespace nk {

// Queue a world-space kill effect at the given feet position.
// type 0 = 光柱, type 1 = 闪电.
void pushKillEffect(float x, float y, float z, int type);

// Draws active kill effects. Call once per ImGui frame between NewFrame()
// and Render().
void drawKillEffectOverlay(float width, float height);

}  // namespace nk
