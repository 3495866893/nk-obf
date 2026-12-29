#pragma once

namespace nk {

// Draws the ESP overlay when the ESP module is enabled. Call once per ImGui
// frame between NewFrame() and Render().
void drawEspOverlay(float width, float height);

}  // namespace nk
