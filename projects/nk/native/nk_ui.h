#pragma once

#include <cstdint>

namespace nk {

// Called once after the ImGui context exists.
void uiInit();

// Called once per rendered frame with the TextureView pixel size.
void uiDraw(float width, float height);

bool uiMenuOpen();
bool uiHitTestBall(float x, float y);
float uiOverlayAlpha();

int uiModuleCount();
bool uiGetModule(int index);
void uiSetModule(int index, bool enabled);

struct UiTheme {
    std::uint32_t accent;
    std::uint32_t accentSecondary;
    std::uint32_t text;
    std::uint32_t textDim;
    std::uint32_t card;
    std::uint32_t cardHover;
    std::uint32_t window;
    std::uint32_t side;
    std::uint32_t border;
    std::uint32_t track;
    float scale;
    float textScale;
};

UiTheme uiGetTheme();
int uiGetEspFps();
void uiSetEspFps(int fps);

int uiGetKillAuraMode();
void uiSetKillAuraMode(int mode);
int uiGetKillAuraCps();
void uiSetKillAuraCps(int cps);
float uiGetKillAuraRange();
void uiSetKillAuraRange(float range);
int uiGetKillAuraHitInterval();
void uiSetKillAuraHitInterval(int ms);
bool uiGetKillAuraViewCheck();
void uiSetKillAuraViewCheck(bool enabled);
bool uiGetKillEffectEnabled();
void uiSetKillEffectEnabled(bool enabled);
int uiGetKillEffectType();
void uiSetKillEffectType(int type);

}  // namespace nk
