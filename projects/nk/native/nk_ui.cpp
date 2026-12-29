#include "nk_ui.h"

#include "Font.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "nk_kill_effects.h"
#include "nk_radar.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>

// VK's patched ImGui BeginCombo() references these externally supplied
// checkbox/combo textures. NK uses its own switch and never opens a combo, so
// null placeholders keep the customized ImGui TU linkable without pulling in
// any VK image assets.
ImTextureID aSwitch = (ImTextureID)0;
ImTextureID aSwitch2 = (ImTextureID)0;

// The visual language below (theme palette, HUD geometry, custom switch,
// theme/scale rows) is adapted from the UI source supplied with VK.zip.
// The PUBG feature pages, game hooks, FGyro, Physx, Decrypt, cloud/sign-in
// and anti-cheat code are intentionally not included.

namespace nk {
namespace {

// ---------------------------------------------------------------------------
//  Interface scale
// ---------------------------------------------------------------------------
static float 界面缩放 = 1.0f;
static float 界面缩放目标 = 1.0f;
static float 文本缩放 = 1.0f;

static inline float 缩(float v) { return v * 界面缩放; }

namespace UI {
static float 圆角大 = 22.0f;
static float 圆角中 = 16.0f;
static float 圆角小 = 12.0f;
static float 行高 = 70.0f;
static float 左内距 = 24.0f;
static float 右内距 = 22.0f;
static float 标题栏 = 76.0f;
static float 导航宽 = 224.0f;

static void 应用缩放(float k) {
    圆角大 = 22.0f * k;
    圆角中 = 16.0f * k;
    圆角小 = 12.0f * k;
    行高 = 70.0f * k;
    左内距 = 24.0f * k;
    右内距 = 22.0f * k;
    标题栏 = 76.0f * k;
    导航宽 = 224.0f * k;
}
}  // namespace UI

static inline float 缓出(float t) {
    t = ImClamp(t, 0.0f, 1.0f);
    float f = 1.0f - t;
    return 1.0f - f * f * f;
}

static inline float 缓进出(float t) {
    t = ImClamp(t, 0.0f, 1.0f);
    return t < 0.5f ? 4.0f * t * t * t
                    : 1.0f - powf(-2.0f * t + 2.0f, 3.0f) * 0.5f;
}

static inline float 趋近(float 当前, float 目标, float 速度) {
    float dt = ImGui::GetIO().DeltaTime;
    if (dt <= 0.0f || dt > 0.2f) dt = 0.016f;
    return 当前 + (目标 - 当前) * ImMin(1.0f, dt * 速度);
}

static inline ImU32 调透明度(ImU32 c, float k) {
    int a = (int)(((c >> IM_COL32_A_SHIFT) & 0xFF) * ImClamp(k, 0.0f, 1.0f));
    a = a < 0 ? 0 : (a > 255 ? 255 : a);
    return (c & ~IM_COL32_A_MASK) | ((ImU32)a << IM_COL32_A_SHIFT);
}

static inline ImU32 混色(ImU32 a, ImU32 b, float t) {
    t = ImClamp(t, 0.0f, 1.0f);
    int ar = (int)(a & 0xFF), ag = (int)((a >> 8) & 0xFF),
        ab = (int)((a >> 16) & 0xFF), aa = (int)((a >> 24) & 0xFF);
    int br = (int)(b & 0xFF), bg = (int)((b >> 8) & 0xFF),
        bb = (int)((b >> 16) & 0xFF), ba = (int)((b >> 24) & 0xFF);
    return IM_COL32((int)(ar + (br - ar) * t), (int)(ag + (bg - ag) * t),
                    (int)(ab + (bb - ab) * t), (int)(aa + (ba - aa) * t));
}

static inline ImU32 提亮(ImU32 c, float t) {
    return 混色(c, IM_COL32(255, 255, 255, 255), t);
}

static inline ImU32 压暗(ImU32 c, float t) {
    return 混色(c, IM_COL32(0, 0, 0, 255), t);
}

static inline ImVec2 量文字(const char* 文, float 字号) {
    return ImGui::GetFont()->CalcTextSizeA(字号 * 文本缩放, FLT_MAX, 0.0f, 文);
}

static inline void AddTextBold(ImDrawList* draw_list, ImFont* font, float size,
                               ImVec2 pos, ImU32 col, const char* text) {
    const float 实际字号 = size * 文本缩放;
    draw_list->AddText(font, 实际字号, pos, col, text);
    draw_list->AddText(font, 实际字号, ImVec2(pos.x + 0.7f * 文本缩放, pos.y), col,
                       text);
}

// ---------------------------------------------------------------------------
//  VK palette
// ---------------------------------------------------------------------------
struct 主题配色 {
    const char* 名称;
    ImU32 窗口底;
    ImU32 侧栏底;
    ImU32 卡片;
    ImU32 卡片悬停;
    ImU32 强调;
    ImU32 强调次;
    ImU32 文字主;
    ImU32 文字次;
    ImU32 描边;
    ImU32 轨道;
};

static const 主题配色 主题列表[] = {
    {"极夜",
     IM_COL32(16, 17, 21, 242), IM_COL32(22, 23, 30, 238),
     IM_COL32(33, 34, 43, 232), IM_COL32(45, 47, 59, 242),
     IM_COL32(122, 172, 255, 255), IM_COL32(96, 132, 255, 255),
     IM_COL32(238, 242, 250, 255), IM_COL32(140, 146, 162, 255),
     IM_COL32(255, 255, 255, 30), IM_COL32(58, 60, 74, 255)},
    {"量子",
     IM_COL32(7, 12, 22, 247), IM_COL32(10, 17, 29, 243),
     IM_COL32(15, 24, 40, 238), IM_COL32(24, 37, 58, 250),
     IM_COL32(56, 224, 255, 255), IM_COL32(92, 158, 255, 255),
     IM_COL32(224, 244, 255, 255), IM_COL32(120, 154, 188, 255),
     IM_COL32(56, 224, 255, 72), IM_COL32(20, 34, 52, 255)},
    {"樱花",
     IM_COL32(252, 242, 247, 236), IM_COL32(255, 248, 251, 238),
     IM_COL32(255, 253, 255, 242), IM_COL32(255, 240, 247, 250),
     IM_COL32(255, 108, 176, 255), IM_COL32(255, 152, 202, 255),
     IM_COL32(74, 32, 54, 255), IM_COL32(158, 110, 132, 255),
     IM_COL32(255, 150, 200, 120), IM_COL32(255, 216, 232, 255)},
    {"霓虹",
     IM_COL32(22, 16, 34, 242), IM_COL32(30, 22, 48, 238),
     IM_COL32(42, 32, 64, 232), IM_COL32(56, 43, 84, 242),
     IM_COL32(170, 112, 255, 255), IM_COL32(132, 92, 255, 255),
     IM_COL32(240, 234, 255, 255), IM_COL32(166, 152, 198, 255),
     IM_COL32(180, 140, 255, 70), IM_COL32(64, 50, 96, 255)},
    {"青碧",
     IM_COL32(10, 28, 32, 242), IM_COL32(14, 36, 42, 238),
     IM_COL32(20, 50, 58, 232), IM_COL32(27, 66, 74, 242),
     IM_COL32(72, 226, 208, 255), IM_COL32(56, 190, 180, 255),
     IM_COL32(232, 250, 250, 255), IM_COL32(128, 180, 186, 255),
     IM_COL32(72, 226, 208, 70), IM_COL32(30, 74, 82, 255)},
};
static const int 主题数量 = (int)(sizeof(主题列表) / sizeof(主题列表[0]));
static int 当前主题 = 2;

static ImU32 主题_高亮U32 = 0;
static ImU32 主题_强调次U32 = 0;
static ImU32 主题_文字主色U32 = 0;
static ImU32 主题_文字次色U32 = 0;
static ImU32 主题_卡片色U32 = 0;
static ImU32 主题_卡片悬停U32 = 0;
static ImU32 主题_窗口底U32 = 0;
static ImU32 主题_侧栏底U32 = 0;
static ImU32 主题_滑块轨道U32 = 0;
static ImU32 主题_开关背景关U32 = 0;
static ImU32 主题_边框色U32 = 0;

static void 更新主题颜色() {
    int i = 当前主题;
    if (i < 0 || i >= 主题数量) i = 2;
    const 主题配色& t = 主题列表[i];
    主题_窗口底U32 = t.窗口底;
    主题_侧栏底U32 = t.侧栏底;
    主题_卡片色U32 = t.卡片;
    主题_卡片悬停U32 = t.卡片悬停;
    主题_高亮U32 = t.强调;
    主题_强调次U32 = t.强调次;
    主题_文字主色U32 = t.文字主;
    主题_文字次色U32 = t.文字次;
    主题_边框色U32 = t.描边;
    主题_滑块轨道U32 = t.轨道;
    主题_开关背景关U32 = 调透明度(t.轨道, 0.95f);
}

static inline void 标记配置脏() {}

// ---------------------------------------------------------------------------
//  HUD geometry
// ---------------------------------------------------------------------------
namespace HUD {
static float 切角 = 13.0f;

static inline float 脉冲(float 速度 = 2.0f, float 相位 = 0.0f) {
    return 0.5f + 0.5f * sinf((float)ImGui::GetTime() * 速度 + 相位);
}

static inline void 路径切角(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float 切) {
    if (切 < 0.5f) 切 = 0.5f;
    float 上限 = ImMin((mx.x - mn.x) * 0.5f, (mx.y - mn.y) * 0.5f);
    if (切 > 上限) 切 = 上限 > 0.5f ? 上限 : 0.5f;
    dl->PathClear();
    dl->PathLineTo(ImVec2(mn.x, mn.y));
    dl->PathLineTo(ImVec2(mx.x - 切, mn.y));
    dl->PathLineTo(ImVec2(mx.x, mn.y + 切));
    dl->PathLineTo(ImVec2(mx.x, mx.y));
    dl->PathLineTo(ImVec2(mn.x + 切, mx.y));
    dl->PathLineTo(ImVec2(mn.x, mx.y - 切));
}

static inline void 填充切角(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float 切, ImU32 色) {
    路径切角(dl, mn, mx, 切);
    dl->PathFillConvex(色);
}

static inline void 描边切角(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float 切, ImU32 色,
                            float 粗 = 1.0f) {
    路径切角(dl, mn, mx, 切);
    dl->PathStroke(色, ImDrawFlags_Closed, 粗);
}

static inline void 网格(ImDrawList* dl, ImVec2 mn, ImVec2 mx, ImU32 色, float 间距 = 46.0f) {
    if (间距 < 4.0f) return;
    float 起X = mn.x + 间距 - fmodf(mn.x, 间距);
    for (float x = 起X; x < mx.x; x += 间距)
        dl->AddLine(ImVec2(x, mn.y), ImVec2(x, mx.y), 色, 1.0f);
    float 起Y = mn.y + 间距 - fmodf(mn.y, 间距);
    for (float y = 起Y; y < mx.y; y += 间距)
        dl->AddLine(ImVec2(mn.x, y), ImVec2(mx.x, y), 色, 1.0f);
}

static inline void 角标(ImDrawList* dl, ImVec2 mn, ImVec2 mx, ImU32 色, float 长 = 16.0f,
                        float 粗 = 1.6f) {
    float w = mx.x - mn.x, h = mx.y - mn.y;
    if (w < 长 * 2.0f || h < 长 * 2.0f) 长 = ImMin(w, h) * 0.35f;
    dl->AddLine(ImVec2(mn.x, mn.y + 长), ImVec2(mn.x, mn.y), 色, 粗);
    dl->AddLine(ImVec2(mn.x, mn.y), ImVec2(mn.x + 长, mn.y), 色, 粗);
    dl->AddLine(ImVec2(mx.x - 长, mn.y), ImVec2(mx.x, mn.y), 色, 粗);
    dl->AddLine(ImVec2(mx.x, mn.y), ImVec2(mx.x, mn.y + 长), 色, 粗);
    dl->AddLine(ImVec2(mn.x, mx.y - 长), ImVec2(mn.x, mx.y), 色, 粗);
    dl->AddLine(ImVec2(mn.x, mx.y), ImVec2(mn.x + 长, mx.y), 色, 粗);
    dl->AddLine(ImVec2(mx.x - 长, mx.y), ImVec2(mx.x, mx.y), 色, 粗);
    dl->AddLine(ImVec2(mx.x, mx.y - 长), ImVec2(mx.x, mx.y), 色, 粗);
}

static inline void 扫描带(ImDrawList* dl, ImVec2 mn, ImVec2 mx, ImU32 色, float 周期 = 8.5f,
                          float 强度 = 1.0f) {
    float 高 = mx.y - mn.y;
    if (高 < 8.0f) return;
    float t = fmodf((float)ImGui::GetTime(), 周期) / 周期;
    float y = mn.y + t * 高;
    ImU32 亮 = 调透明度(色, 0.55f * 强度);
    ImU32 无 = 调透明度(色, 0.0f);
    dl->AddRectFilledMultiColor(ImVec2(mn.x, y - 56.0f), ImVec2(mx.x, y), 无, 无, 亮, 亮);
    dl->AddLine(ImVec2(mn.x, y), ImVec2(mx.x, y), 调透明度(色, 0.8f * 强度), 1.2f);
}

static inline void 刻度尺(ImDrawList* dl, float x0, float x1, float y, ImU32 色,
                          float 间距 = 13.0f, float 长 = 6.0f) {
    int i = 0;
    for (float x = x0; x <= x1; x += 间距, ++i) {
        float h = (i % 5 == 0) ? 长 : 长 * 0.55f;
        dl->AddLine(ImVec2(x, y), ImVec2(x, y + h),
                    调透明度(色, (i % 5 == 0) ? 0.85f : 0.40f), 1.0f);
    }
}

static inline void 六边形(ImDrawList* dl, ImVec2 中心, float 半径, ImU32 色, float 粗 = 1.5f,
                          float 旋转 = 0.0f, bool 填充 = false) {
    dl->PathClear();
    for (int i = 0; i < 6; ++i) {
        float a = 旋转 + IM_PI / 3.0f * i;
        dl->PathLineTo(ImVec2(中心.x + cosf(a) * 半径, 中心.y + sinf(a) * 半径));
    }
    if (填充) dl->PathFillConvex(色);
    else dl->PathStroke(色, ImDrawFlags_Closed, 粗);
}

static inline void 刻度环(ImDrawList* dl, ImVec2 中心, float 半径, ImU32 色, int 数量 = 24,
                          float 旋转 = 0.0f, float 淡 = 0.35f) {
    for (int i = 0; i < 数量; ++i) {
        float a = 旋转 + (float)i / (float)数量 * IM_PI * 2.0f;
        float 长 = (i % 6 == 0) ? 6.0f : 3.2f;
        dl->AddLine(ImVec2(中心.x + cosf(a) * 半径, 中心.y + sinf(a) * 半径),
                    ImVec2(中心.x + cosf(a) * (半径 + 长), 中心.y + sinf(a) * (半径 + 长)),
                    调透明度(色, (i % 6 == 0) ? 0.85f : 淡), 1.0f);
    }
}

static inline void 弧(ImDrawList* dl, ImVec2 中心, float 半径, float 起, float 扫, ImU32 色,
                      float 粗) {
    dl->PathArcTo(中心, 半径, 起, 起 + 扫, 36);
    dl->PathStroke(色, 0, 粗);
}
}  // namespace HUD

// ---------------------------------------------------------------------------
//  Falling sakura from VK's Sakura theme. Always drawn in the body area with
//  the current accent color, like the original UI.
// ---------------------------------------------------------------------------
namespace 樱花 {
struct 花瓣 {
    float x = 0.0f, y = 0.0f;
    float 速度 = 0.0f;
    float 摆幅 = 0.0f;
    float 相位 = 0.0f;
    float 旋转 = 0.0f;
    float 转速 = 0.0f;
    float 大小 = 0.0f;
    float 透明 = 0.0f;
};
static const int 数量 = 200;
static 花瓣 花瓣表[数量];
static bool 已初始化 = false;
static unsigned int 种子 = 20261111u;

static float 随机01() {
    种子 = 种子 * 1664525u + 1013904223u;
    return (float)((种子 >> 8) & 0xFFFF) / 65535.0f;
}

static void 重置(花瓣& p, ImVec2 最小, ImVec2 最大, bool 从顶部) {
    float 宽 = 最大.x - 最小.x;
    if (宽 < 8.0f) 宽 = 8.0f;
    p.x = 最小.x + 随机01() * 宽;
    p.y = 从顶部 ? (最小.y - 随机01() * 缩(40.0f))
                 : (最小.y + 随机01() * (最大.y - 最小.y));
    p.速度 = 缩(48.0f + 随机01() * 46.0f);
    p.摆幅 = 缩(10.0f + 随机01() * 22.0f);
    p.相位 = 随机01() * 6.2831f;
    p.旋转 = 随机01() * 6.2831f;
    p.转速 = (随机01() - 0.5f) * 2.4f;
    p.大小 = 缩(3.8f + 随机01() * 3.8f);
    p.透明 = 0.28f + 随机01() * 0.42f;
}

static void 更新(float dt, ImVec2 最小, ImVec2 最大) {
    if (!已初始化) {
        for (int i = 0; i < 数量; ++i) 重置(花瓣表[i], 最小, 最大, false);
        已初始化 = true;
        return;
    }
    if (dt <= 0.0f) return;
    if (dt > 0.1f) dt = 0.1f;
    for (int i = 0; i < 数量; ++i) {
        花瓣& p = 花瓣表[i];
        p.y += p.速度 * dt;
        p.旋转 += p.转速 * dt;
        if (p.y > 最大.y + 缩(18.0f)) 重置(p, 最小, 最大, true);
    }
}

static void 绘制(ImDrawList* dl, ImVec2 最小, ImVec2 最大) {
    (void)最大;
    float 时 = (float)ImGui::GetTime();
    ImU32 粉色 = 混色(IM_COL32(255, 168, 202, 255), 主题_高亮U32, 0.30f);
    for (int i = 0; i < 数量; ++i) {
        const 花瓣& p = 花瓣表[i];
        float 漂X = sinf(时 * 0.85f + p.相位) * p.摆幅;
        float x = p.x + 漂X;
        float y = p.y;
        if (y < 最小.y - 缩(24.0f) || y > 最大.y + 缩(24.0f)) continue;
        float 伸缩 = 0.82f + 0.18f * sinf(时 * 1.7f + p.相位);
        float 大小 = p.大小 * 伸缩;
        float c = cosf(p.旋转), s2 = sinf(p.旋转);
        struct 转点 {
            static ImVec2 算(float cx, float cy, float lx, float ly, float cc, float ss) {
                return ImVec2(cx + lx * cc - ly * ss, cy + lx * ss + ly * cc);
            }
        };
        ImU32 色 = 调透明度(粉色, p.透明);
        dl->PathClear();
        dl->PathLineTo(转点::算(x, y, 0.0f, -大小 * 1.15f, c, s2));
        dl->PathBezierCubicCurveTo(转点::算(x, y, 大小 * 1.05f, -大小 * 0.45f, c, s2),
                                   转点::算(x, y, 大小 * 0.55f, 大小 * 0.75f, c, s2),
                                   转点::算(x, y, 0.0f, 大小, c, s2));
        dl->PathBezierCubicCurveTo(转点::算(x, y, -大小 * 0.55f, 大小 * 0.75f, c, s2),
                                   转点::算(x, y, -大小 * 1.05f, -大小 * 0.45f, c, s2),
                                   转点::算(x, y, 0.0f, -大小 * 1.15f, c, s2));
        dl->PathFillConvex(色);
        dl->AddLine(转点::算(x, y, 0.0f, -大小 * 0.85f, c, s2),
                    转点::算(x, y, 0.0f, 大小 * 0.75f, c, s2),
                    调透明度(提亮(粉色, 0.45f), p.透明 * 0.55f), 1.0f);
    }
}

static void 重置状态() { 已初始化 = false; }
}  // namespace 樱花

// ---------------------------------------------------------------------------
//  Cards, section titles, switch and theme/size rows
// ---------------------------------------------------------------------------
static void 绘制柔性阴影(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float 圆角, int 强度 = 52,
                         float 扩散 = 4.0f) {
    for (int i = 3; i >= 1; --i) {
        float e = 扩散 * i;
        int a = (int)(强度 / (float)(i * 2));
        ImU32 色 = 混色(IM_COL32(0, 0, 0, a), 主题_高亮U32, 0.10f);
        色 = (色 & ~IM_COL32_A_MASK) | ((ImU32)a << IM_COL32_A_SHIFT);
        dl->AddRectFilled(ImVec2(mn.x - e, mn.y - e + 2.0f),
                          ImVec2(mx.x + e, mx.y + e + 2.0f), 色, 圆角 + e);
    }
}

static void 绘制卡片底(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float 圆角, ImU32 填充,
                       ImU32 描边, bool 阴影 = true, float 高光 = 0.05f) {
    (void)圆角;
    if (阴影) 绘制柔性阴影(dl, mn, mx, 圆角);
    const float 切 = ImMin(HUD::切角, (mx.y - mn.y) * 0.42f);
    HUD::填充切角(dl, mn, mx, 切, 填充);
    HUD::描边切角(dl, ImVec2(mn.x + 0.9f, mn.y + 0.9f),
                  ImVec2(mx.x - 0.9f, mx.y - 0.9f), 切 - 0.5f,
                  IM_COL32(255, 255, 255, (int)(255 * 高光)), 1.0f);
    HUD::描边切角(dl, mn, mx, 切, 描边, 1.0f);
}

static void 绘制分区标题(const char* 标题, const char* 副标题 = nullptr) {
    ImVec2 光标 = ImGui::GetCursorScreenPos();
    ImDrawList* 画布 = ImGui::GetWindowDrawList();
    float 宽 = ImGui::GetContentRegionAvail().x;

    画布->AddRectFilled(ImVec2(光标.x, 光标.y + 缩(2.0f)),
                        ImVec2(光标.x + 缩(3.0f), 光标.y + 缩(28.0f)), 主题_高亮U32, 1.0f);
    画布->AddRectFilled(ImVec2(光标.x + 缩(7.0f), 光标.y + 缩(8.0f)),
                        ImVec2(光标.x + 缩(11.0f), 光标.y + 缩(12.0f)),
                        调透明度(主题_高亮U32, 0.85f));

    AddTextBold(画布, ImGui::GetFont(), 26.0f, ImVec2(光标.x + 缩(20.0f), 光标.y),
                主题_文字主色U32, 标题);
    float 走位 = 缩(20.0f) + 量文字(标题, 26.0f).x;
    if (副标题) {
        AddTextBold(画布, ImGui::GetFont(), 20.0f,
                    ImVec2(光标.x + 走位 + 缩(12.0f), 光标.y + 缩(6.0f)),
                    调透明度(主题_高亮U32, 0.75f), "//");
        AddTextBold(画布, ImGui::GetFont(), 19.0f,
                    ImVec2(光标.x + 走位 + 缩(32.0f), 光标.y + 缩(7.0f)),
                    调透明度(主题_文字次色U32, 0.85f), 副标题);
        走位 += 缩(40.0f) + 量文字(副标题, 19.0f).x;
    }

    float 线起 = 光标.x + 走位 + 缩(26.0f);
    float 线止 = 光标.x + 宽 - 缩(8.0f);
    if (线止 - 线起 > 缩(90.0f)) {
        画布->AddLine(ImVec2(线起, 光标.y + 缩(15.0f)),
                      ImVec2(线止 - 缩(96.0f), 光标.y + 缩(15.0f)),
                      调透明度(主题_边框色U32, 0.55f), 1.0f);
        HUD::刻度尺(画布, 线止 - 缩(84.0f), 线止, 光标.y + 缩(11.0f), 主题_高亮U32,
                    缩(12.0f), 缩(5.0f));
    }
    ImGui::Dummy(ImVec2(0, 缩(34.0f)));
}

static void 绘制简约开关(const char* 标签, bool* 值, int* fps = nullptr) {
    ImGui::PushID(标签);
    const bool 旧值 = *值;
    const float 高 = UI::行高;
    ImVec2 大小 = ImVec2(ImGui::GetContentRegionAvail().x, 高);
    ImVec2 光标 = ImGui::GetCursorScreenPos();
    ImDrawList* 画布 = ImGui::GetWindowDrawList();

    ImGui::SetCursorScreenPos(光标);
    ImGui::InvisibleButton("##row_hover", 大小, ImGuiButtonFlags_PressedOnRelease);
    ImGuiID id = ImGui::GetItemID();
    bool 悬停 = ImGui::IsItemHovered();
    bool 点击 = ImGui::IsItemClicked();

    static std::map<ImGuiID, float> 悬动画, 开动画;
    float& 悬 = 悬动画[id];
    float& 开 = 开动画[id];
    悬 = 趋近(悬, 悬停 ? 1.0f : 0.0f, 16.0f);
    开 = 趋近(开, *值 ? 1.0f : 0.0f, 18.0f);

    ImVec2 最小(光标.x, 光标.y - 悬 * 缩(1.0f));
    ImVec2 最大(光标.x + 大小.x, 光标.y + 高 - 悬 * 缩(1.0f));

    ImU32 底 = 混色(主题_卡片色U32, 主题_卡片悬停U32, 悬);
    底 = 混色(底, 主题_高亮U32, 开 * 0.10f + 悬 * 0.05f);
    ImU32 边 = 混色(调透明度(主题_边框色U32, 0.9f),
                    调透明度(主题_高亮U32, 0.95f), 开 * (0.35f + 悬 * 0.4f));
    绘制卡片底(画布, 最小, 最大, UI::圆角中, 底, 边, 悬 > 0.02f, 0.045f + 悬 * 0.03f);

    if (开 > 0.01f) {
        float 半高 = (高 * 0.5f - 缩(16.0f)) * 开;
        float 中线 = 光标.y + 高 * 0.5f;
        画布->AddRectFilled(ImVec2(最小.x + 缩(10.0f), 中线 - 半高),
                            ImVec2(最小.x + 缩(13.0f), 中线 + 半高),
                            调透明度(主题_高亮U32, 开), 缩(1.5f));
    }

    AddTextBold(画布, ImGui::GetFont(), 32.0f,
                ImVec2(最小.x + UI::左内距,
                       光标.y + (高 - 缩(32.0f)) * 0.5f - 缩(4.0f)),
                混色(主题_文字主色U32, 主题_高亮U32, 开 * 0.30f), 标签);

    float 轨宽 = 缩(62.0f), 轨高 = 缩(34.0f);
    ImVec2 轨最小(最大.x - 轨宽 - UI::右内距, 光标.y + (高 - 轨高) * 0.5f);
    ImVec2 轨最大(轨最小.x + 轨宽, 轨最小.y + 轨高);

    static bool 帧率拖动 = false;
    if (fps != nullptr) {
        if (*fps < 30) *fps = 30;
        if (*fps > 120) *fps = 120;
        const float 标签右 = 最小.x + UI::左内距 + 量文字(标签, 32.0f).x;
        const ImVec2 帧率状尺 = 量文字(开 > 0.5f ? "ON" : "OFF", 17.0f);
        const float 帧率状态左 = 轨最小.x - 缩(14.0f) - 帧率状尺.x;
        const float 空闲左 = 标签右 + 缩(24.0f);
        const float 空闲右 = 帧率状态左 - 缩(18.0f);
        const float 空闲宽 = 空闲右 - 空闲左;
        if (空闲宽 > 缩(120.0f)) {
            const float 胶囊宽 = ImMin(空闲宽, 缩(210.0f));
            const float 胶囊高 = ImMin(缩(32.0f), 高 - 缩(18.0f));
            const ImVec2 胶最小(空闲左, 光标.y + (高 - 胶囊高) * 0.5f);
            const ImVec2 胶最大(胶最小.x + 胶囊宽, 胶最小.y + 胶囊高);
            const ImU32 胶底 = 混色(调透明度(主题_卡片色U32, 0.88f),
                                     调透明度(主题_滑块轨道U32, 0.95f), 0.35f);
            const ImU32 胶边 = 混色(调透明度(主题_边框色U32, 0.75f),
                                     调透明度(主题_高亮U32, 0.9f), 悬 * 0.35f);
            画布->AddRectFilled(胶最小, 胶最大, 胶底, 胶囊高 * 0.5f);
            画布->AddRect(胶最小, 胶最大, 胶边, 胶囊高 * 0.5f, 0, 1.0f);

            const float 内距 = 缩(11.0f);
            const ImVec2 fps尺 = 量文字("FPS", 15.0f);
            const ImVec2 值尺 = 量文字("120", 17.0f);
            const float 中点Y = 胶最小.y + 胶囊高 * 0.5f;
            AddTextBold(画布, ImGui::GetFont(), 15.0f,
                        ImVec2(胶最小.x + 内距, 中点Y - fps尺.y * 0.5f),
                        调透明度(主题_文字次色U32, 0.85f), "FPS");
            const float 值左 = 胶最大.x - 内距 - 值尺.x;
            char 值文[8];
            snprintf(值文, sizeof(值文), "%d", *fps);
            AddTextBold(画布, ImGui::GetFont(), 17.0f,
                        ImVec2(值左, 中点Y - 值尺.y * 0.5f),
                        主题_高亮U32, 值文);

            const float 轨左 = 胶最小.x + 内距 + fps尺.x + 缩(10.0f);
            const float 轨右 = 值左 - 缩(10.0f);
            const bool 有轨 = (轨右 - 轨左 > 缩(24.0f));
            if (有轨) {
                const float 轨半高 = 缩(3.0f);
                const float t = ImClamp((*fps - 30.0f) / 90.0f, 0.0f, 1.0f);
                const float 钮X = 轨左 + (轨右 - 轨左) * t;
                画布->AddRectFilled(ImVec2(轨左, 中点Y - 轨半高),
                                    ImVec2(轨右, 中点Y + 轨半高),
                                    调透明度(主题_滑块轨道U32, 0.95f), 轨半高);
                画布->AddRectFilled(ImVec2(轨左, 中点Y - 轨半高),
                                    ImVec2(钮X, 中点Y + 轨半高),
                                    调透明度(主题_高亮U32, 0.95f), 轨半高);
                画布->AddCircleFilled(ImVec2(钮X, 中点Y), 缩(5.5f),
                                      IM_COL32(255, 255, 255, 255), 24);
                画布->AddCircle(ImVec2(钮X, 中点Y), 缩(5.5f),
                                调透明度(主题_高亮U32, 0.95f), 24, 1.2f);
            }

            const ImVec2 鼠标 = ImGui::GetMousePos();
            const bool 在胶囊内 = 鼠标.x >= 胶最小.x && 鼠标.x <= 胶最大.x &&
                                 鼠标.y >= 胶最小.y && 鼠标.y <= 胶最大.y;
            if (ImGui::IsMouseClicked(0) && 在胶囊内) 帧率拖动 = true;
            if (帧率拖动 && ImGui::IsMouseDown(0) && 有轨) {
                const float t = ImClamp((鼠标.x - 轨左) / (轨右 - 轨左), 0.0f, 1.0f);
                int 新帧率 = 30 + (int)(t * 90.0f + 0.5f);
                if (新帧率 < 30) 新帧率 = 30;
                if (新帧率 > 120) 新帧率 = 120;
                if (*fps != 新帧率) {
                    *fps = 新帧率;
                    标记配置脏();
                }
            }
        } else if (空闲宽 > 缩(50.0f)) {
            char 值文[16];
            snprintf(值文, sizeof(值文), "%d FPS", *fps);
            const ImVec2 值尺 = 量文字(值文, 15.0f);
            AddTextBold(画布, ImGui::GetFont(), 15.0f,
                        ImVec2(空闲左, 光标.y + (高 - 缩(15.0f)) * 0.5f - 缩(2.0f)),
                        调透明度(主题_高亮U32, 0.95f), 值文);
        }
    }

    if (点击 && !(fps != nullptr && 帧率拖动)) {
        ImVec2 鼠标 = ImGui::GetMousePos();
        float 容差 = 缩(10.0f);
        if (鼠标.x >= 轨最小.x - 容差 && 鼠标.x <= 轨最大.x + 容差 &&
            鼠标.y >= 轨最小.y - 容差 && 鼠标.y <= 轨最大.y + 容差) {
            *值 = !*值;
        }
    }
    if (*值 != 旧值) 标记配置脏();

    ImU32 轨色 = 混色(主题_开关背景关U32, 主题_高亮U32, 开);

    const char* 状态文 = 开 > 0.5f ? "ON" : "OFF";
    ImVec2 状尺 = 量文字(状态文, 17.0f);
    AddTextBold(画布, ImGui::GetFont(), 17.0f,
                ImVec2(轨最小.x - 缩(14.0f) - 状尺.x,
                       轨最小.y + (轨高 - 缩(17.0f)) * 0.5f - 缩(1.0f)),
                开 > 0.5f ? 调透明度(主题_高亮U32, 0.95f)
                          : 调透明度(主题_文字次色U32, 0.7f),
                状态文);

    if (开 > 0.02f) {
        画布->AddRectFilled(ImVec2(轨最小.x - 缩(5.0f), 轨最小.y - 缩(4.0f)),
                            ImVec2(轨最大.x + 缩(5.0f), 轨最大.y + 缩(4.0f)),
                            调透明度(主题_高亮U32, 0.15f * 开),
                            轨高 * 0.5f + 缩(4.0f));
    }
    画布->AddRectFilled(轨最小, 轨最大, 轨色, 轨高 * 0.5f);
    for (int i = 1; i <= 3; ++i) {
        float sx = 轨最小.x + 轨宽 * (float)i / 4.0f;
        画布->AddLine(ImVec2(sx, 轨最小.y + 缩(7.0f)),
                      ImVec2(sx, 轨最大.y - 缩(7.0f)),
                      开 > 0.5f ? IM_COL32(4, 16, 26, 70)
                                : 调透明度(主题_文字主色U32, 0.09f),
                      1.0f);
    }
    画布->AddRect(轨最小, 轨最大, 调透明度(主题_文字主色U32, 0.10f), 轨高 * 0.5f, 0, 1.0f);

    float 球心Y = 轨最小.y + 轨高 * 0.5f;
    float 球位 = ImLerp(轨最小.x + 轨高 * 0.5f, 轨最大.x - 轨高 * 0.5f, 缓进出(开));
    float 球半径 = 缩(13.0f);
    画布->AddCircleFilled(ImVec2(球位, 球心Y + 缩(1.5f)), 球半径 + 缩(1.0f),
                          IM_COL32(0, 0, 0, 45), 32);
    画布->AddCircleFilled(ImVec2(球位, 球心Y), 球半径, IM_COL32(255, 255, 255, 255), 32);
    if (开 > 0.05f) {
        HUD::六边形(画布, ImVec2(球位, 球心Y), 缩(4.2f) + 开 * 缩(1.4f),
                    调透明度(主题_高亮U32, 0.95f * 开), 1.4f, IM_PI / 6.0f, true);
    }

    if (fps != nullptr && !ImGui::IsMouseDown(0)) 帧率拖动 = false;
    ImGui::PopID();
    ImGui::Dummy(ImVec2(0, 缩(0.0f)));
}

static void 绘制主题选择按钮() {
    ImGui::PushID("NkThemeRow");
    ImVec2 大小 = ImVec2(ImGui::GetContentRegionAvail().x, UI::行高);
    ImVec2 光标 = ImGui::GetCursorScreenPos();
    ImDrawList* 画布 = ImGui::GetWindowDrawList();

    ImGui::Dummy(大小);

    绘制卡片底(画布, 光标, ImVec2(光标.x + 大小.x, 光标.y + UI::行高), UI::圆角中,
                主题_卡片色U32, 调透明度(主题_边框色U32, 0.9f), true, 0.045f);

    AddTextBold(画布, ImGui::GetFont(), 32.0f,
                ImVec2(光标.x + UI::左内距,
                       光标.y + (UI::行高 - 缩(32.0f)) * 0.5f - 缩(4.0f)),
                主题_文字主色U32, "主题");

    int 主题索引 = 当前主题;
    if (主题索引 < 0 || 主题索引 >= 主题数量) 主题索引 = 2;
    AddTextBold(画布, ImGui::GetFont(), 16.0f,
                ImVec2(光标.x + UI::左内距 + 缩(76.0f),
                       光标.y + (UI::行高 - 缩(16.0f)) * 0.5f - 缩(2.0f)),
                调透明度(主题_文字次色U32, 0.85f), 主题列表[主题索引].名称);

    float 右端 = 光标.x + 大小.x - UI::右内距 - 缩(16.0f);
    float 间距 = 缩(44.0f);
    for (int i = 0; i < 主题数量; ++i) {
        float cx = 右端 - (主题数量 - 1 - i) * 间距;
        ImVec2 中心(cx, 光标.y + UI::行高 * 0.5f);
        ImGui::SetCursorScreenPos(ImVec2(cx - 缩(16.0f), 中心.y - 缩(16.0f)));
        ImGui::PushID(i);
        ImGui::InvisibleButton("##theme_dot", ImVec2(缩(32.0f), 缩(32.0f)));
        bool 悬停 = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked()) 当前主题 = i;
        ImGui::PopID();

        bool 选中 = (i == 主题索引);
        ImU32 色 = 主题列表[i].强调;
        画布->AddCircleFilled(中心, 缩(11.0f), 色, 24);
        if (选中) {
            画布->AddCircle(中心, 缩(16.0f), 主题_高亮U32, 28, 2.0f);
        } else if (悬停) {
            画布->AddCircle(中心, 缩(14.0f), 调透明度(主题_高亮U32, 0.55f), 24, 1.0f);
        }
    }
    ImGui::PopID();
}

static void 绘制界面大小选择按钮() {
    static const float 档位[3] = {0.5f, 1.0f, 1.5f};
    static const char* 档名[3] = {"0.5", "1.0", "1.5"};
    ImGui::PushID("NkScaleRow");
    ImVec2 大小 = ImVec2(ImGui::GetContentRegionAvail().x, UI::行高);
    ImVec2 光标 = ImGui::GetCursorScreenPos();
    ImDrawList* 画布 = ImGui::GetWindowDrawList();

    ImGui::Dummy(大小);

    绘制卡片底(画布, 光标, ImVec2(光标.x + 大小.x, 光标.y + UI::行高), UI::圆角中,
                主题_卡片色U32, 调透明度(主题_边框色U32, 0.9f), true, 0.045f);

    AddTextBold(画布, ImGui::GetFont(), 32.0f,
                ImVec2(光标.x + UI::左内距,
                       光标.y + (UI::行高 - 缩(32.0f)) * 0.5f - 缩(4.0f)),
                主题_文字主色U32, "界面大小");

    float 药宽 = 缩(74.0f), 药高 = 缩(38.0f);
    float 间距 = 缩(8.0f);
    float 组宽 = 药宽 * 3.0f + 间距 * 2.0f;
    float 组左 = 光标.x + 大小.x - UI::右内距 - 组宽;
    float 组Y = 光标.y + (UI::行高 - 药高) * 0.5f;
    for (int i = 0; i < 3; ++i) {
        ImVec2 最小(组左 + i * (药宽 + 间距), 组Y);
        ImVec2 最大(最小.x + 药宽, 最小.y + 药高);
        ImGui::SetCursorScreenPos(最小);
        ImGui::PushID(i);
        ImGui::InvisibleButton("##ui_scale", ImVec2(药宽, 药高));
        bool 悬停 = ImGui::IsItemHovered();
        bool 点击 = ImGui::IsItemClicked();
        ImGui::PopID();

        bool 选中 = fabsf(界面缩放目标 - 档位[i]) < 0.01f;
        ImU32 底 = 选中 ? 主题_高亮U32
                        : 混色(主题_卡片色U32, 主题_卡片悬停U32, 悬停 ? 1.0f : 0.0f);
        ImU32 边 = 选中 ? 调透明度(主题_高亮U32, 0.95f)
                        : 调透明度(主题_边框色U32, 0.8f);
        画布->AddRectFilled(最小, 最大, 底, 药高 * 0.5f);
        画布->AddRect(最小, 最大, 边, 药高 * 0.5f, 0, 1.0f);
        ImVec2 尺 = 量文字(档名[i], 18.0f);
        AddTextBold(画布, ImGui::GetFont(), 18.0f,
                    ImVec2(最小.x + (药宽 - 尺.x) * 0.5f,
                           最小.y + (药高 - 缩(18.0f)) * 0.5f - 缩(1.0f)),
                    选中 ? IM_COL32(255, 255, 255, 250)
                         : 混色(主题_文字主色U32, 主题_高亮U32, 悬停 ? 0.6f : 0.0f),
                    档名[i]);
        if (点击 && fabsf(界面缩放目标 - 档位[i]) > 0.01f) {
            界面缩放目标 = 档位[i];
            标记配置脏();
        }
    }
    ImGui::PopID();
}

// ---------------------------------------------------------------------------
//  NK menu state
// ---------------------------------------------------------------------------
static std::atomic<bool> s_menuOpen{false};
static std::atomic<bool> s_menuAnimActive{false};
static std::atomic<bool> s_module[16];
static std::atomic<int> s_espFps{60};
static std::atomic<int> s_killAuraMode{0};
static std::atomic<int> s_killAuraCps{8};
static std::atomic<int> s_killAuraRangeTen{50};
static std::atomic<int> s_killAuraHitInterval{0};
static std::atomic<bool> s_killAuraViewCheck{false};
static std::atomic<bool> s_killEffectEnabled{true};
static std::atomic<int> s_killEffectType{0};
static bool s_killAuraSettingsOpen = false;
static std::atomic<bool> s_ballInitialized{false};
static std::atomic<float> s_ballX{0.0f};
static std::atomic<float> s_ballY{0.0f};
static std::atomic<float> s_ballRadius{36.0f};
static int 当前页 = 0;
static float 导航指示Y = 0.0f;
static bool 导航指示已初始化 = false;
static float s_menuAnim = 0.0f;
static float s_menuTarget = 0.0f;
static float s_menuAnimStart = 0.0f;
static float s_menuAnimTimer = 0.0f;
static float s_frameAlpha = 1.0f;
static bool s_windowLocked = false;
static ImVec2 s_windowPos(0.0f, 0.0f);
static bool s_windowPosInitialized = false;
static int s_windowLastScreenW = 0;
static int s_windowLastScreenH = 0;
static float s_windowLastScale = 0.0f;

static const char* kNavNames[4] = {"战斗", "视觉", "玩家", "设置"};
static const char* kNavEnglish[4] = {"COMBAT", "VISUAL", "PLAYER", "SETTINGS"};
static const char* kPageNames[4] = {"战斗", "视觉", "玩家", "设置"};
static const char* kPageSubtitles[4] = {"COMBAT", "VISUAL", "PLAYER", "SETTINGS"};
static const char* kModuleNames[7] = {"自动瞄准", "杀戮光环", "ESP", "自动点击", "头像连线", "雷达", "自动搭路"};
static const int kPageModules[4][3] = {{0, 1, -1}, {2, 4, 5}, {3, 6, -1}, {-1, -1, -1}};

static bool 绘制设置开关行(const char* 标签, bool* 值) {
    ImGui::PushID(标签);
    const float 高 = 缩(48.0f);
    ImVec2 大小(ImGui::GetContentRegionAvail().x, 高);
    ImVec2 光标 = ImGui::GetCursorScreenPos();
    ImDrawList* 画布 = ImGui::GetWindowDrawList();
    ImGui::SetCursorScreenPos(光标);
    ImGui::InvisibleButton("##setting_switch", 大小,
                           ImGuiButtonFlags_PressedOnRelease);
    const bool 悬停 = ImGui::IsItemHovered();
    const bool 点击 = ImGui::IsItemClicked();
    const ImVec2 最大(光标.x + 大小.x, 光标.y + 大小.y);
    const ImU32 底 = 混色(主题_卡片色U32, 主题_卡片悬停U32,
                         悬停 ? 1.0f : 0.0f);
    绘制卡片底(画布, 光标, 最大, UI::圆角中, 底,
               调透明度(主题_边框色U32, 悬停 ? 0.95f : 0.70f), false,
               0.03f);
    AddTextBold(画布, ImGui::GetFont(), 22.0f,
                ImVec2(光标.x + UI::左内距,
                       光标.y + (高 - 缩(22.0f)) * 0.5f - 缩(3.0f)),
                主题_文字主色U32, 标签);

    const float 轨宽 = 缩(50.0f);
    const float 轨高 = 缩(27.0f);
    ImVec2 轨最小(最大.x - UI::右内距 - 轨宽,
                 光标.y + (高 - 轨高) * 0.5f);
    ImVec2 轨最大(轨最小.x + 轨宽, 轨最小.y + 轨高);
    const float 开 = *值 ? 1.0f : 0.0f;
    画布->AddRectFilled(轨最小, 轨最大,
                       混色(主题_开关背景关U32, 主题_高亮U32, 开),
                       轨高 * 0.5f);
    const float 球位 = ImLerp(轨最小.x + 轨高 * 0.5f,
                             轨最大.x - 轨高 * 0.5f, 开);
    画布->AddCircleFilled(ImVec2(球位, 轨最小.y + 轨高 * 0.5f),
                         轨高 * 0.36f, IM_COL32(255, 255, 255, 255), 24);
    if (点击) {
        *值 = !*值;
        标记配置脏();
    }
    ImGui::PopID();
    return 点击;
}

static bool 绘制设置分段行(const char* 标签, const char* const* 选项,
                           int 数量, int* 当前) {
    if (数量 <= 0 || 当前 == nullptr) return false;
    ImGui::PushID(标签);
    const float 高 = 缩(50.0f);
    ImVec2 大小(ImGui::GetContentRegionAvail().x, 高);
    ImVec2 光标 = ImGui::GetCursorScreenPos();
    ImDrawList* 画布 = ImGui::GetWindowDrawList();
    ImGui::Dummy(大小);
    const ImVec2 最大(光标.x + 大小.x, 光标.y + 大小.y);
    绘制卡片底(画布, 光标, 最大, UI::圆角中, 主题_卡片色U32,
               调透明度(主题_边框色U32, 0.75f), false, 0.03f);
    AddTextBold(画布, ImGui::GetFont(), 22.0f,
                ImVec2(光标.x + UI::左内距,
                       光标.y + (高 - 缩(22.0f)) * 0.5f - 缩(3.0f)),
                主题_文字主色U32, 标签);

    const float 药高 = 缩(30.0f);
    const float 间距 = 缩(6.0f);
    float 药宽 = 缩(62.0f);
    for (int i = 0; i < 数量; ++i) {
        const float 文字宽 = 量文字(选项[i], 18.0f).x;
        药宽 = ImMax(药宽, 文字宽 + 缩(24.0f));
    }
    const float 组宽 = 数量 * 药宽 + (数量 - 1) * 间距;
    const float 组左 = 最大.x - UI::右内距 - 组宽;
    int 选择 = *当前;
    if (选择 < 0 || 选择 >= 数量) 选择 = 0;
    bool 变化 = false;
    for (int i = 0; i < 数量; ++i) {
        ImVec2 最小(组左 + i * (药宽 + 间距),
                   光标.y + (高 - 药高) * 0.5f);
        ImVec2 按钮最大(最小.x + 药宽, 最小.y + 药高);
        ImGui::SetCursorScreenPos(最小);
        ImGui::PushID(i);
        ImGui::InvisibleButton("##setting_segment", ImVec2(药宽, 药高));
        const bool 悬停 = ImGui::IsItemHovered();
        const bool 点击 = ImGui::IsItemClicked();
        ImGui::PopID();
        const bool 选中 = (i == 选择);
        const ImU32 底 = 选中 ? 主题_高亮U32
                              : 混色(主题_卡片色U32, 主题_卡片悬停U32,
                                    悬停 ? 1.0f : 0.0f);
        画布->AddRectFilled(最小, 按钮最大, 底, 药高 * 0.5f);
        画布->AddRect(最小, 按钮最大,
                      选中 ? 调透明度(主题_高亮U32, 0.95f)
                           : 调透明度(主题_边框色U32, 0.8f),
                      药高 * 0.5f, 0, 1.0f);
        const ImVec2 字尺 = 量文字(选项[i], 18.0f);
        AddTextBold(
            画布, ImGui::GetFont(), 18.0f,
            ImVec2(最小.x + (药宽 - 字尺.x) * 0.5f,
                   最小.y + (药高 - 缩(18.0f)) * 0.5f - 缩(1.0f)),
            选中 ? IM_COL32(255, 255, 255, 250)
                 : 混色(主题_文字主色U32, 主题_高亮U32,
                        悬停 ? 0.6f : 0.0f),
            选项[i]);
        if (点击 && !选中) {
            选择 = i;
            变化 = true;
        }
    }
    ImGui::SetCursorScreenPos(ImVec2(光标.x, 光标.y + 高));
    if (变化) {
        *当前 = 选择;
        标记配置脏();
    }
    ImGui::PopID();
    return 变化;
}

static bool 绘制设置滑块行(const char* 标签, int* 值, int 最小, int 最大,
                           int 步长, const char* 后缀, bool 小数) {
    if (值 == nullptr || 最大 <= 最小 || 步长 <= 0) return false;
    ImGui::PushID(标签);
    const float 高 = 缩(62.0f);
    ImVec2 大小(ImGui::GetContentRegionAvail().x, 高);
    ImVec2 光标 = ImGui::GetCursorScreenPos();
    ImDrawList* 画布 = ImGui::GetWindowDrawList();
    ImGui::SetCursorScreenPos(光标);
    ImGui::InvisibleButton("##setting_slider_row", 大小);
    const ImGuiID 滑块ID = ImGui::GetItemID();
    const bool 悬停 = ImGui::IsItemHovered();
    const ImVec2 行最大(光标.x + 大小.x, 光标.y + 大小.y);
    绘制卡片底(画布, 光标, 行最大, UI::圆角中, 主题_卡片色U32,
               调透明度(主题_边框色U32, 0.75f), false, 0.03f);
    AddTextBold(画布, ImGui::GetFont(), 22.0f,
                ImVec2(光标.x + UI::左内距, 光标.y + 缩(6.0f)),
                主题_文字主色U32, 标签);
    char 值文[64];
    if (小数) {
        std::snprintf(值文, sizeof(值文), "%.1f%s", *值 / 10.0f, 后缀);
    } else {
        std::snprintf(值文, sizeof(值文), "%d%s", *值, 后缀);
    }
    const ImVec2 值尺 = 量文字(值文, 20.0f);
    AddTextBold(画布, ImGui::GetFont(), 20.0f,
                ImVec2(行最大.x - UI::右内距 - 值尺.x, 光标.y + 缩(6.0f)),
                主题_高亮U32, 值文);

    const float 轨左 = 光标.x + UI::左内距;
    const float 轨右 = 行最大.x - UI::右内距;
    const float 轨Y = 光标.y + 缩(39.0f);
    const float 轨半高 = 缩(3.5f);
    int 钳值 = *值 < 最小 ? 最小 : (*值 > 最大 ? 最大 : *值);
    float 比例 = (float)(钳值 - 最小) / (float)(最大 - 最小);
    比例 = ImClamp(比例, 0.0f, 1.0f);
    const float 钮X = 轨左 + (轨右 - 轨左) * 比例;
    画布->AddRectFilled(ImVec2(轨左, 轨Y - 轨半高),
                        ImVec2(轨右, 轨Y + 轨半高),
                        调透明度(主题_滑块轨道U32, 0.95f), 轨半高);
    画布->AddRectFilled(ImVec2(轨左, 轨Y - 轨半高),
                        ImVec2(钮X, 轨Y + 轨半高),
                        调透明度(主题_高亮U32, 0.95f), 轨半高);
    画布->AddCircleFilled(ImVec2(钮X, 轨Y), 缩(7.0f),
                          IM_COL32(255, 255, 255, 255), 24);
    画布->AddCircle(ImVec2(钮X, 轨Y), 缩(7.0f),
                    调透明度(主题_高亮U32, 0.95f), 24, 1.2f);

    static ImGuiID 拖动滑块 = 0;
    const ImVec2 鼠标 = ImGui::GetMousePos();
    const bool 点中轨道 =
        鼠标.x >= 轨左 - 缩(12.0f) && 鼠标.x <= 轨右 + 缩(12.0f) &&
        鼠标.y >= 光标.y && 鼠标.y <= 行最大.y;
    if (悬停 && ImGui::IsMouseClicked(0) && 点中轨道) {
        拖动滑块 = 滑块ID;
    }
    bool 变化 = false;
    if (拖动滑块 == 滑块ID && ImGui::IsMouseDown(0)) {
        const float 新比例 =
            ImClamp((鼠标.x - 轨左) / (轨右 - 轨左), 0.0f, 1.0f);
        int 新值 = 最小 + (int)std::lround(
                              (新比例 * (float)(最大 - 最小)) / (float)步长) *
                             步长;
        新值 = 新值 < 最小 ? 最小 : (新值 > 最大 ? 最大 : 新值);
        if (新值 != *值) {
            *值 = 新值;
            变化 = true;
        }
    }
    if (!ImGui::IsMouseDown(0)) 拖动滑块 = 0;
    if (变化) 标记配置脏();
    ImGui::PopID();
    return 变化;
}

static bool 绘制设置页头(const char* 标题) {
    ImGui::PushID(标题);
    const float 高 = 缩(42.0f);
    ImVec2 大小(ImGui::GetContentRegionAvail().x, 高);
    ImVec2 光标 = ImGui::GetCursorScreenPos();
    ImDrawList* 画布 = ImGui::GetWindowDrawList();
    ImGui::Dummy(大小);
    const ImVec2 最大(光标.x + 大小.x, 光标.y + 大小.y);
    AddTextBold(画布, ImGui::GetFont(), 24.0f,
                ImVec2(光标.x, 光标.y + 缩(4.0f)), 主题_文字主色U32, 标题);
    const float 钮宽 = 缩(70.0f);
    const float 钮高 = 缩(30.0f);
    ImVec2 钮最小(最大.x - 钮宽, 光标.y + (高 - 钮高) * 0.5f);
    ImVec2 钮最大(钮最小.x + 钮宽, 钮最小.y + 钮高);
    ImGui::SetCursorScreenPos(钮最小);
    ImGui::InvisibleButton("##setting_back", ImVec2(钮宽, 钮高));
    const bool 悬停 = ImGui::IsItemHovered();
    const bool 点击 = ImGui::IsItemClicked();
    画布->AddRectFilled(钮最小, 钮最大,
                       混色(主题_卡片色U32, 主题_卡片悬停U32,
                            悬停 ? 1.0f : 0.0f),
                       钮高 * 0.5f);
    画布->AddRect(钮最小, 钮最大,
                  调透明度(主题_高亮U32, 悬停 ? 0.95f : 0.55f),
                  钮高 * 0.5f, 0, 1.0f);
    const ImVec2 字尺 = 量文字("返回", 18.0f);
    AddTextBold(画布, ImGui::GetFont(), 18.0f,
                ImVec2(钮最小.x + (钮宽 - 字尺.x) * 0.5f,
                       钮最小.y + (钮高 - 缩(18.0f)) * 0.5f - 缩(1.0f)),
                主题_文字主色U32, "返回");
    ImGui::SetCursorScreenPos(ImVec2(光标.x, 最大.y));
    ImGui::PopID();
    return 点击;
}

static bool 绘制设置入口行(const char* 标签, const char* 提示) {
    ImGui::PushID(标签);
    const float 高 = 缩(50.0f);
    ImVec2 大小(ImGui::GetContentRegionAvail().x, 高);
    ImVec2 光标 = ImGui::GetCursorScreenPos();
    ImDrawList* 画布 = ImGui::GetWindowDrawList();
    ImGui::SetCursorScreenPos(光标);
    ImGui::InvisibleButton("##setting_entry", 大小,
                           ImGuiButtonFlags_PressedOnRelease);
    const bool 悬停 = ImGui::IsItemHovered();
    const bool 点击 = ImGui::IsItemClicked();
    const ImVec2 最大(光标.x + 大小.x, 光标.y + 大小.y);
    绘制卡片底(画布, 光标, 最大, UI::圆角中,
               混色(主题_卡片色U32, 主题_卡片悬停U32,
                    悬停 ? 1.0f : 0.0f),
               调透明度(主题_高亮U32, 悬停 ? 0.9f : 0.45f), false, 0.035f);
    AddTextBold(画布, ImGui::GetFont(), 22.0f,
                ImVec2(光标.x + UI::左内距,
                       光标.y + (高 - 缩(22.0f)) * 0.5f - 缩(3.0f)),
                主题_文字主色U32, 标签);
    const ImVec2 提尺 = 量文字(提示, 18.0f);
    AddTextBold(画布, ImGui::GetFont(), 18.0f,
                ImVec2(最大.x - UI::右内距 - 提尺.x,
                       光标.y + (高 - 缩(18.0f)) * 0.5f - 缩(2.0f)),
                混色(主题_高亮U32, 主题_文字主色U32, 悬停 ? 0.35f : 0.15f),
                提示);
    ImGui::PopID();
    return 点击;
}

static void 绘制杀戮光环设置页() {
    static const char* 模式选项[3] = {"单体", "轮流", "全部"};
    if (绘制设置页头("杀戮光环设置")) {
        s_killAuraSettingsOpen = false;
        return;
    }
    ImGui::Dummy(ImVec2(0, 缩(4.0f)));

    bool 启用 = s_module[1].load();
    if (绘制设置开关行("启用杀戮光环", &启用)) s_module[1].store(启用);
    ImGui::Dummy(ImVec2(0, 缩(4.0f)));

    int 模式 = s_killAuraMode.load();
    if (绘制设置分段行("模式", 模式选项, 3, &模式)) {
        s_killAuraMode.store(模式);
    }
    ImGui::Dummy(ImVec2(0, 缩(4.0f)));

    int 频率 = s_killAuraCps.load();
    if (绘制设置滑块行("攻击频率", &频率, 1, 20, 1, " CPS", false)) {
        s_killAuraCps.store(频率);
    }
    ImGui::Dummy(ImVec2(0, 缩(4.0f)));

    int 距离十 = s_killAuraRangeTen.load();
    if (绘制设置滑块行("攻击距离", &距离十, 10, 80, 5, " m", true)) {
        s_killAuraRangeTen.store(距离十);
    }
    ImGui::Dummy(ImVec2(0, 缩(4.0f)));

    int 受击间隔 = s_killAuraHitInterval.load();
    if (绘制设置滑块行("受击间隔", &受击间隔, 0, 1000, 50, " ms", false)) {
        s_killAuraHitInterval.store(受击间隔);
    }
    ImGui::Dummy(ImVec2(0, 缩(4.0f)));

    bool 视角检查 = s_killAuraViewCheck.load();
    if (绘制设置开关行("视角检查", &视角检查)) {
        s_killAuraViewCheck.store(视角检查);
    }
    ImGui::Dummy(ImVec2(0, 缩(4.0f)));

    bool 击杀特效 = s_killEffectEnabled.load();
    if (绘制设置开关行("击杀特效", &击杀特效)) {
        s_killEffectEnabled.store(击杀特效);
    }
    ImGui::Dummy(ImVec2(0, 缩(4.0f)));

    static const char* 特效类型选项[2] = {"光柱", "闪电"};
    int 特效类型 = s_killEffectType.load();
    if (绘制设置分段行("特效类型", 特效类型选项, 2, &特效类型)) {
        s_killEffectType.store(特效类型);
    }
    ImGui::Dummy(ImVec2(0, 缩(4.0f)));

    if (绘制设置入口行("测试特效", "触发 >")) {
        RadarSnapshot snapshot;
        if (playerGetRadarSnapshot(snapshot) && snapshot.valid) {
            pushKillEffect(snapshot.lx, snapshot.ly, snapshot.lz, 特效类型);
        }
    }
}

static void 应用界面缩放() {
    UI::应用缩放(界面缩放);
    文本缩放 = 界面缩放;
    HUD::切角 = 13.0f * 界面缩放;
}

static void 应用样式() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowPadding = ImVec2(0.0f, 0.0f);
    s.WindowRounding = 0.0f;
    s.WindowBorderSize = 0.0f;
    s.ChildRounding = 0.0f;
    s.ChildBorderSize = 0.0f;
    s.FrameRounding = 0.0f;
    s.FrameBorderSize = 0.0f;
    s.PopupRounding = 0.0f;
    s.ItemSpacing = ImVec2(0.0f, 0.0f);
    s.ItemInnerSpacing = ImVec2(0.0f, 0.0f);
    s.ScrollbarSize = 缩(8.0f);
    s.AntiAliasedLines = true;
    s.AntiAliasedFill = true;

    s.Colors[ImGuiCol_Text] = ImGui::ColorConvertU32ToFloat4(主题_文字主色U32);
    s.Colors[ImGuiCol_TextDisabled] = ImGui::ColorConvertU32ToFloat4(主题_文字次色U32);
    s.Colors[ImGuiCol_WindowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    s.Colors[ImGuiCol_ChildBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    s.Colors[ImGuiCol_PopupBg] = ImGui::ColorConvertU32ToFloat4(主题_窗口底U32);
    s.Colors[ImGuiCol_Border] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    s.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    s.Colors[ImGuiCol_ScrollbarGrab] =
        ImGui::ColorConvertU32ToFloat4(调透明度(主题_文字次色U32, 0.35f));
    s.Colors[ImGuiCol_ScrollbarGrabHovered] =
        ImGui::ColorConvertU32ToFloat4(调透明度(主题_文字次色U32, 0.55f));
    s.Colors[ImGuiCol_ScrollbarGrabActive] =
        ImGui::ColorConvertU32ToFloat4(调透明度(主题_高亮U32, 0.8f));
}

static void 更新菜单动画() {
    const float dt = ImGui::GetIO().DeltaTime;
    const float 动画时长 = 0.35f;
    const float 目标 = s_menuOpen.load() ? 1.0f : 0.0f;
    if (fabsf(目标 - s_menuTarget) > 0.0001f) {
        s_menuTarget = 目标;
        s_menuAnimStart = s_menuAnim;
        s_menuAnimTimer = 0.0f;
    }
    if (s_menuAnimTimer < 动画时长) {
        s_menuAnimTimer += dt;
        if (s_menuAnimTimer > 动画时长) s_menuAnimTimer = 动画时长;
        const float t = s_menuAnimTimer / 动画时长;
        const float eased = 缓进出(t);
        s_menuAnim = s_menuAnimStart + (s_menuTarget - s_menuAnimStart) * eased;
    } else {
        s_menuAnim = s_menuTarget;
    }
    s_menuAnim = ImClamp(s_menuAnim, 0.0f, 1.0f);
    if (fabsf(s_menuAnim - s_menuTarget) < 0.0005f) s_menuAnim = s_menuTarget;
    s_menuAnimActive.store(s_menuOpen.load() || s_menuAnim > 0.0015f);
}

// ---------------------------------------------------------------------------
//  Floating ball
// ---------------------------------------------------------------------------
static void 绘制悬浮球(float W, float H) {
    const float radius = 缩(36.0f);
    if (!s_ballInitialized.load()) {
        s_ballX.store(W - 缩(92.0f));
        s_ballY.store(缩(132.0f));
        s_ballInitialized.store(true);
    }

    float x = s_ballX.load();
    float y = s_ballY.load();
    const float margin = 缩(8.0f);
    x = ImClamp(x, radius + margin, ImMax(radius + margin, W - radius - margin));
    y = ImClamp(y, radius + margin, ImMax(radius + margin, H - radius - margin));

    const float half = radius + 缩(18.0f);
    ImGui::SetNextWindowPos(ImVec2(x - half, y - half), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(half * 2.0f, half * 2.0f), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus;

    if (ImGui::Begin("##NKFloatBall", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImGuiIO& io = ImGui::GetIO();

        ImGui::SetCursorScreenPos(ImVec2(x - radius, y - radius));
        ImGui::InvisibleButton("##NKFloatBallHit", ImVec2(radius * 2.0f, radius * 2.0f));
        const bool hover = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();

        static ImVec2 pressMouse(0.0f, 0.0f);
        static ImVec2 pressCenter(0.0f, 0.0f);
        static bool dragged = false;
        if (ImGui::IsItemActivated()) {
            pressMouse = io.MousePos;
            pressCenter = ImVec2(x, y);
            dragged = false;
        }
        if (active) {
            const float dx = io.MousePos.x - pressMouse.x;
            const float dy = io.MousePos.y - pressMouse.y;
            if (!dragged && (fabsf(dx) > 缩(6.0f) || fabsf(dy) > 缩(6.0f))) dragged = true;
            if (dragged) {
                x = ImClamp(pressCenter.x + dx, radius + margin,
                            ImMax(radius + margin, W - radius - margin));
                y = ImClamp(pressCenter.y + dy, radius + margin,
                            ImMax(radius + margin, H - radius - margin));
            }
        }
        if (ImGui::IsItemDeactivated()) {
            if (!dragged) s_menuOpen.store(true);
            dragged = false;
        }

        s_ballX.store(x);
        s_ballY.store(y);
        s_ballRadius.store(radius);

        ImVec2 center(x, y);
        const float pulse = HUD::脉冲(1.8f);
        static float rotation = 0.0f;
        rotation += io.DeltaTime * (active ? 3.0f : 0.8f);
        if (rotation > IM_PI * 2.0f) rotation -= IM_PI * 2.0f;

        for (int i = 6; i >= 1; --i) {
            float 扩 = (float)i * 3.2f * (0.8f + pulse * 0.45f);
            dl->AddCircleFilled(center, radius + 扩,
                                调透明度(主题_高亮U32, 0.018f + (hover ? 0.012f : 0.0f)), 56);
        }
        dl->AddCircleFilled(center, radius * 0.94f,
                            调透明度(主题_侧栏底U32, 0.96f), 48);
        dl->AddCircle(center, radius, 调透明度(主题_高亮U32, 0.95f), 48, 2.0f);
        HUD::刻度环(dl, center, radius * 0.78f, 主题_高亮U32, 30, rotation, 0.45f);
        HUD::六边形(dl, center, radius * 0.60f, 调透明度(主题_高亮U32, 0.70f), 1.4f,
                    rotation * 0.5f, false);
        AddTextBold(dl, ImGui::GetFont(), 20.0f,
                    ImVec2(center.x - 缩(15.0f), center.y - 缩(14.0f)),
                    主题_文字主色U32, "NK");
        AddTextBold(dl, ImGui::GetFont(), 8.0f,
                    ImVec2(center.x - 缩(12.0f), center.y + 缩(13.0f)),
                    调透明度(主题_高亮U32, 0.85f), "0.1.20");
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// ---------------------------------------------------------------------------
//  Main menu
// ---------------------------------------------------------------------------
static void 绘制主窗口(float W, float H) {
    float 缩放 = 1.1f * 界面缩放;
    float 面板宽 = ImMin(1200.0f * 缩放, W - 缩(12.0f));
    float 面板高 = ImMin(900.0f * 缩放, H - 缩(12.0f));
    if (面板宽 < 600.0f * 界面缩放) 面板宽 = 600.0f * 界面缩放;
    if (面板高 < 450.0f * 界面缩放) 面板高 = 450.0f * 界面缩放;
    if (!s_windowPosInitialized || s_windowLastScreenW != (int)W ||
        s_windowLastScreenH != (int)H || fabsf(s_windowLastScale - 界面缩放) > 0.0001f) {
        s_windowPos = ImVec2((W - 面板宽) * 0.5f, (H - 面板高) * 0.5f);
        s_windowPosInitialized = true;
        s_windowLastScreenW = (int)W;
        s_windowLastScreenH = (int)H;
        s_windowLastScale = 界面缩放;
    }
    s_windowPos.x = ImClamp(s_windowPos.x, -面板宽 + 缩(100.0f), W - 缩(100.0f));
    s_windowPos.y = ImClamp(s_windowPos.y, 0.0f, H - 缩(50.0f));
    const ImVec2 mn = s_windowPos;
    const ImVec2 mx(mn.x + 面板宽, mn.y + 面板高);

    ImGui::SetNextWindowPos(mn, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(面板宽, 面板高), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    if (ImGui::Begin("##NKMainWindow", nullptr, flags)) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        绘制柔性阴影(draw, mn, mx, UI::圆角大, 70, 缩(4.0f));
        draw->PushClipRect(mn, mx, true);
        HUD::填充切角(draw, mn, mx, HUD::切角, 主题_窗口底U32);
        HUD::网格(draw, mn, mx, 调透明度(主题_高亮U32, 0.035f), 缩(46.0f));
        HUD::角标(draw, ImVec2(mn.x + 缩(10.0f), mn.y + 缩(10.0f)),
                  ImVec2(mx.x - 缩(10.0f), mx.y - 缩(10.0f)),
                  调透明度(主题_高亮U32, 0.38f), 缩(12.0f), 1.2f);
        draw->PopClipRect();
        HUD::描边切角(draw, mn, mx, HUD::切角, 调透明度(主题_边框色U32, 0.9f), 1.0f);

        // ==================== VK-style title bar ====================
        const float 栏高 = UI::标题栏;
        draw->AddRectFilledMultiColor(ImVec2(mn.x, mn.y), ImVec2(mx.x, mn.y + 栏高),
                                      调透明度(主题_高亮U32, 0.10f), 调透明度(主题_高亮U32, 0.03f),
                                      IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));
        {
            float 流光 = fmodf((float)ImGui::GetTime() * 0.13f, 1.0f);
            float 光X = mn.x + 流光 * 面板宽;
            float 光宽 = 缩(150.0f);
            draw->AddRectFilledMultiColor(ImVec2(光X - 光宽, mn.y),
                                          ImVec2(光X + 光宽, mn.y + 栏高),
                                          IM_COL32(0, 0, 0, 0), 调透明度(主题_高亮U32, 0.06f),
                                          调透明度(主题_高亮U32, 0.06f), IM_COL32(0, 0, 0, 0));
        }
        draw->AddRectFilled(ImVec2(mn.x, mn.y + 栏高 - 1.0f),
                            ImVec2(mx.x, mn.y + 栏高), 调透明度(主题_边框色U32, 0.85f));
        draw->AddRectFilledMultiColor(
            ImVec2(mn.x + 缩(22.0f), mn.y + 栏高 - 缩(3.0f)),
            ImVec2(mn.x + 面板宽 * 0.62f, mn.y + 栏高 - 1.0f),
            主题_高亮U32, IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0),
            调透明度(主题_高亮U32, 0.6f));

        ImVec2 徽心(mn.x + 缩(46.0f), mn.y + 栏高 * 0.5f);
        float 徽转 = (float)ImGui::GetTime() * 0.45f;
        HUD::刻度环(draw, 徽心, 缩(26.0f), 主题_高亮U32, 24, 徽转, 0.22f);
        HUD::六边形(draw, 徽心, 缩(21.0f), 调透明度(主题_高亮U32, 0.55f), 1.3f,
                    徽转 * 0.5f, false);
        HUD::六边形(draw, 徽心, 缩(15.5f), 调透明度(主题_高亮U32, 0.16f), 1.0f,
                    -徽转 * 0.8f, true);
        {
            ImVec2 N尺 = 量文字("N", 27.0f);
            AddTextBold(draw, ImGui::GetFont(), 27.0f,
                        ImVec2(徽心.x - N尺.x * 0.5f, 徽心.y - 缩(18.0f)),
                        主题_高亮U32, "N");
        }
        AddTextBold(draw, ImGui::GetFont(), 27.0f,
                    ImVec2(mn.x + 缩(82.0f), mn.y + 缩(15.0f)),
                    主题_文字主色U32, "NK");
        AddTextBold(draw, ImGui::GetFont(), 13.0f,
                    ImVec2(mn.x + 缩(84.0f), mn.y + 缩(50.0f)),
                    调透明度(主题_文字次色U32, 0.85f),
                    "TACTICAL OVERLAY   //   BUILD 0.1.20");
        {
            float 灯X = mn.x + 缩(82.0f) + 量文字("NK", 27.0f).x + 缩(22.0f);
            float 灯Y = mn.y + 缩(29.0f);
            float 脉 = HUD::脉冲(2.4f);
            draw->AddCircleFilled(ImVec2(灯X, 灯Y), 缩(3.5f) + 脉 * 缩(3.0f),
                                  IM_COL32(72, 214, 138, (int)(45.0f * (1.0f - 脉))), 20);
            draw->AddCircleFilled(ImVec2(灯X, 灯Y), 缩(3.5f),
                                  IM_COL32(72, 214, 138, 235), 16);
            AddTextBold(draw, ImGui::GetFont(), 15.0f,
                        ImVec2(灯X + 缩(11.0f), 灯Y - 缩(9.0f)),
                        IM_COL32(72, 214, 138, 210), "READY");
        }

        char 时间文[32]; char 日期文[32]; char 组合[96];
        time_t now = time(nullptr);
        struct tm* tm_now = localtime(&now);
        if (tm_now != nullptr) {
            strftime(时间文, sizeof(时间文), "%H:%M", tm_now);
            strftime(日期文, sizeof(日期文), "%m/%d", tm_now);
            snprintf(组合, sizeof(组合), "%s   %s", 日期文, 时间文);
        } else {
            snprintf(时间文, sizeof(时间文), "00:00");
            snprintf(日期文, sizeof(日期文), "01/01");
            snprintf(组合, sizeof(组合), "%s   %s", 日期文, 时间文);
        }

        const float 按钮右 = mx.x - 缩(24.0f);
        const float 按钮Y = mn.y + 栏高 * 0.5f;
        const float 钮距 = 缩(40.0f);
        const float 钮径 = 缩(34.0f);
        const float 时字号 = 19.0f;
        ImVec2 时尺 = 量文字(组合, 时字号);
        float 药宽 = 时尺.x + 缩(34.0f);
        float 药高 = 缩(34.0f);
        ImVec2 药最小(按钮右 - 3.0f * 钮距 - 缩(20.0f) - 药宽, 按钮Y - 药高 * 0.5f);
        ImVec2 药最大(药最小.x + 药宽, 药最小.y + 药高);
        draw->AddRectFilled(药最小, 药最大, 调透明度(主题_卡片色U32, 0.80f), 缩(4.0f));
        HUD::描边切角(draw, 药最小, 药最大, 缩(8.0f),
                      调透明度(主题_边框色U32, 0.9f), 1.0f);
        AddTextBold(draw, ImGui::GetFont(), 时字号,
                    ImVec2(药最小.x + 缩(19.0f),
                           药最小.y + (药高 - 缩(时字号)) * 0.5f - 缩(2.0f)),
                    主题_文字次色U32, 组合);
        {
            float 脉2 = HUD::脉冲(1.6f, 1.1f);
            draw->AddCircleFilled(ImVec2(药最小.x - 缩(14.0f), 按钮Y),
                                  缩(3.0f) + 脉2 * 缩(1.2f),
                                  IM_COL32(72, 214, 138, (int)(90 + 90 * 脉2)), 16);
        }

        {
            ImGuiIO& io = ImGui::GetIO();
            static const time_t 启动时刻 = time(nullptr);
            long 运行秒 = (long)difftime(time(nullptr), 启动时刻);
            if (运行秒 < 0) 运行秒 = 0;
            float 帧率 = io.Framerate > 1.0f ? io.Framerate : 1.0f;
            float 帧毫秒 = 1000.0f / 帧率;
            char 帧率文[24], 毫秒文[24], 运行文[24];
            snprintf(帧率文, sizeof(帧率文), "%.0f", 帧率);
            snprintf(毫秒文, sizeof(毫秒文), "%.1f", 帧毫秒);
            snprintf(运行文, sizeof(运行文), "%02ld:%02ld:%02ld",
                     运行秒 / 3600, (运行秒 / 60) % 60, 运行秒 % 60);

            float 区右 = 药最小.x - 缩(14.0f);
            float 区左 = mn.x + 缩(330.0f);
            float 区宽 = 区右 - 区左;
            if (区宽 >= 缩(320.0f)) {
                const char* 块名[3] = {"FPS", "FRAME ms", "UPTIME"};
                const char* 块值[3] = {帧率文, 毫秒文, 运行文};
                float 块高 = 缩(40.0f);
                float 间 = 缩(8.0f);
                float 块宽 = (区宽 - 间 * 2.0f) / 3.0f;
                for (int i = 0; i < 3; ++i) {
                    float x0 = 区右 - (float)(3 - i) * 块宽 - (float)(2 - i) * 间;
                    ImVec2 a(x0, 按钮Y - 块高 * 0.5f);
                    ImVec2 b(x0 + 块宽, 按钮Y + 块高 * 0.5f);
                    draw->AddRectFilled(a, b, 调透明度(主题_卡片色U32, 0.62f), 缩(4.0f));
                    HUD::描边切角(draw, a, b, 缩(7.0f),
                                  调透明度(主题_边框色U32, 0.8f), 1.0f);
                    draw->AddRectFilled(ImVec2(a.x + 缩(1.0f), a.y + 缩(9.0f)),
                                        ImVec2(a.x + 缩(2.8f), b.y - 缩(9.0f)),
                                        调透明度(主题_高亮U32, 0.7f), 缩(1.0f));
                    AddTextBold(draw, ImGui::GetFont(), 11.0f,
                                ImVec2(a.x + 缩(10.0f), a.y + 缩(3.0f)),
                                调透明度(主题_文字次色U32, 0.7f), 块名[i]);
                    AddTextBold(draw, ImGui::GetFont(), 18.0f,
                                ImVec2(a.x + 缩(10.0f), a.y + 缩(17.0f)),
                                主题_高亮U32, 块值[i]);
                }
            } else if (区宽 >= 缩(200.0f)) {
                char 一行文[128];
                snprintf(一行文, sizeof(一行文), "FPS %s   //   %s ms   //   %s",
                         帧率文, 毫秒文, 运行文);
                ImVec2 一行尺 = 量文字(一行文, 13.0f);
                AddTextBold(draw, ImGui::GetFont(), 13.0f,
                            ImVec2(区右 - 一行尺.x, 按钮Y - 缩(8.0f)),
                            调透明度(主题_文字次色U32, 0.9f), 一行文);
            }
        }

        for (int i = 0; i < 3; ++i) {
            float cx = 按钮右 - (2 - i) * 钮距;
            ImGui::SetCursorScreenPos(ImVec2(cx - 钮径 * 0.5f, 按钮Y - 钮径 * 0.5f));
            ImGui::PushID(700 + i);
            ImGui::InvisibleButton("##title_btn", ImVec2(钮径, 钮径));
            const bool 悬 = ImGui::IsItemHovered();
            const bool 点 = ImGui::IsItemClicked();
            ImGui::PopID();

            static float 顶栏悬停量[3] = {0.0f, 0.0f, 0.0f};
            顶栏悬停量[i] = 趋近(顶栏悬停量[i], 悬 ? 1.0f : 0.0f, 18.0f);
            bool 选中态 = (i == 0 && s_windowLocked);
            float 亮 = ImMax(顶栏悬停量[i], 选中态 ? 1.0f : 0.0f);
            if (亮 > 0.01f) {
                draw->AddCircleFilled(ImVec2(cx, 按钮Y), 钮径 * 0.5f,
                                      调透明度(主题_高亮U32, 0.13f * 亮), 28);
                HUD::六边形(draw, ImVec2(cx, 按钮Y), 钮径 * 0.51f,
                             调透明度(主题_高亮U32, 0.30f * 亮), 1.0f, IM_PI / 6.0f, false);
            }
            ImU32 线色 = 混色(调透明度(主题_文字次色U32, 0.9f),
                              主题_文字主色U32, 顶栏悬停量[i]);
            if (选中态) 线色 = 主题_高亮U32;
            if (i == 0) {
                draw->AddRect(ImVec2(cx - 缩(6.0f), 按钮Y - 缩(1.0f)),
                              ImVec2(cx + 缩(6.0f), 按钮Y + 缩(8.0f)),
                              线色, 缩(2.0f), 0, 1.8f);
                draw->PathClear();
                draw->PathArcTo(ImVec2(cx, 按钮Y - 缩(1.0f)), 缩(5.2f), IM_PI,
                                IM_PI * 2.0f, 16);
                draw->PathStroke(线色, 0, 1.8f);
            } else if (i == 1) {
                draw->AddCircle(ImVec2(cx, 按钮Y), 缩(8.0f), 线色, 28, 1.8f);
                draw->PathClear();
                draw->PathArcTo(ImVec2(cx, 按钮Y), 缩(8.0f), -IM_PI * 0.5f,
                                IM_PI * 0.5f, 16);
                draw->PathFillConvex(线色);
            } else {
                draw->AddLine(ImVec2(cx - 缩(7.0f), 按钮Y - 缩(3.0f)),
                              ImVec2(cx, 按钮Y + 缩(4.0f)), 线色, 1.9f);
                draw->AddLine(ImVec2(cx, 按钮Y + 缩(4.0f)),
                              ImVec2(cx + 缩(7.0f), 按钮Y - 缩(3.0f)), 线色, 1.9f);
            }
            if (点) {
                if (i == 0) {
                    s_windowLocked = !s_windowLocked;
                } else if (i == 1) {
                    当前主题 = (当前主题 + 1) % 主题数量;
                    更新主题颜色();
                } else {
                    s_menuOpen.store(false);
                }
            }
        }

        // Left navigation.
        const float bottomReserve = 缩(56.0f);
        const float navH = 面板高 - UI::标题栏 - bottomReserve;
        ImGui::SetCursorScreenPos(ImVec2(mn.x + 缩(10.0f), mn.y + UI::标题栏 + 缩(6.0f)));
        if (ImGui::BeginChild("##NKNav", ImVec2(UI::导航宽 - 缩(10.0f), navH), false,
                              ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
                                  ImGuiWindowFlags_NoScrollWithMouse)) {
            ImDrawList* nd = ImGui::GetWindowDrawList();
            const ImVec2 cp = ImGui::GetWindowPos();
            const float navW = ImGui::GetWindowSize().x;
            AddTextBold(nd, ImGui::GetFont(), 11.0f,
                        ImVec2(cp.x + 缩(12.0f), cp.y + 缩(8.0f)), 主题_高亮U32,
                        "// NAVIGATION");
            nd->AddLine(ImVec2(cp.x + 缩(12.0f), cp.y + 缩(30.0f)),
                        ImVec2(cp.x + navW - 缩(12.0f), cp.y + 缩(30.0f)),
                        调透明度(主题_边框色U32, 0.65f), 1.0f);

            const float itemH = UI::行高;
            const float itemGap = 缩(8.0f);
            const float startY = cp.y + 缩(44.0f);
            const int page = (当前页 >= 0 && 当前页 < 4) ? 当前页 : 0;
            const float targetY = startY + page * (itemH + itemGap) + itemH * 0.5f;
            if (!导航指示已初始化) {
                导航指示Y = targetY;
                导航指示已初始化 = true;
            }
            导航指示Y = 趋近(导航指示Y, targetY, 14.0f);
            nd->AddRectFilled(ImVec2(cp.x + 缩(8.0f), 导航指示Y - itemH * 0.5f),
                              ImVec2(cp.x + navW - 缩(8.0f), 导航指示Y + itemH * 0.5f),
                              调透明度(主题_高亮U32, 0.13f), UI::圆角中);
            nd->AddRectFilled(ImVec2(cp.x + 缩(8.0f), 导航指示Y - itemH * 0.30f),
                              ImVec2(cp.x + 缩(11.0f), 导航指示Y + itemH * 0.30f),
                              调透明度(主题_高亮U32, 0.95f), 缩(1.5f));

            for (int i = 0; i < 4; ++i) {
                ImVec2 itemMin(cp.x + 缩(8.0f), startY + i * (itemH + itemGap));
                ImVec2 itemSize(navW - 缩(16.0f), itemH);
                ImGui::SetCursorScreenPos(itemMin);
                ImGui::PushID(i);
                ImGui::InvisibleButton("##nav_item", itemSize);
                const bool hover = ImGui::IsItemHovered();
                if (ImGui::IsItemClicked()) 当前页 = i;
                ImGui::PopID();
                const bool selected = (当前页 == i);
                const ImVec2 iconCenter(itemMin.x + 缩(26.0f), itemMin.y + itemH * 0.5f);
                HUD::六边形(nd, iconCenter, 缩(9.0f),
                            调透明度(主题_高亮U32, selected ? 0.95f : (hover ? 0.7f : 0.35f)),
                            1.3f, 0.0f, selected);
                AddTextBold(nd, ImGui::GetFont(), 20.0f,
                            ImVec2(itemMin.x + 缩(52.0f), itemMin.y + 缩(15.0f)),
                            selected ? 主题_高亮U32 : 主题_文字主色U32, kNavNames[i]);
                AddTextBold(nd, ImGui::GetFont(), 9.0f,
                            ImVec2(itemMin.x + 缩(54.0f), itemMin.y + 缩(43.0f)),
                            调透明度(主题_文字次色U32, 0.75f), kNavEnglish[i]);
            }
        }
        ImGui::EndChild();

        // Page body.
        const float contentX = mn.x + UI::导航宽 + 缩(16.0f);
        const float contentY = mn.y + UI::标题栏 + 缩(14.0f);
        const float contentW = 面板宽 - UI::导航宽 - 缩(34.0f);
        const float contentH = 面板高 - UI::标题栏 - bottomReserve - 缩(14.0f);
        ImGui::SetCursorScreenPos(ImVec2(contentX, contentY));
        if (ImGui::BeginChild("##NKContent", ImVec2(contentW, contentH), false,
                              ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
                                  ImGuiWindowFlags_NoScrollWithMouse)) {
            const int page = (当前页 >= 0 && 当前页 < 4) ? 当前页 : 0;
            绘制分区标题(kPageNames[page], kPageSubtitles[page]);
            if (page == 0 && s_killAuraSettingsOpen) {
                绘制杀戮光环设置页();
            } else if (page < 3) {
                for (int i = 0; i < 3; ++i) {
                    const int moduleId = kPageModules[page][i];
                    if (moduleId < 0) break;
                    bool value = s_module[moduleId].load();
                    const bool oldValue = value;
                    if (moduleId == 2) {
                        int espFps = s_espFps.load(std::memory_order_relaxed);
                        const int oldEspFps = espFps;
                        绘制简约开关(kModuleNames[moduleId], &value, &espFps);
                        if (espFps != oldEspFps) {
                            s_espFps.store(espFps, std::memory_order_relaxed);
                        }
                    } else {
                        绘制简约开关(kModuleNames[moduleId], &value);
                    }
                    if (value != oldValue) s_module[moduleId].store(value);
                }
                if (page == 0) {
                    ImGui::Dummy(ImVec2(0.0f, 缩(4.0f)));
                    if (绘制设置入口行("杀戮光环设置", "调整 >")) {
                        s_killAuraSettingsOpen = true;
                    }
                }
            } else {
                绘制主题选择按钮();
                绘制界面大小选择按钮();
            }
        }
        ImGui::EndChild();

        // Falling sakura, drawn over the content area like the original UI.
        {
            ImVec2 花最小(mn.x + 缩(6.0f), mn.y + UI::标题栏 + 缩(2.0f));
            ImVec2 花最大(mn.x + 面板宽 - 缩(6.0f), mn.y + 面板高 - 缩(44.0f));
            樱花::更新(ImGui::GetIO().DeltaTime, 花最小, 花最大);
            draw->PushClipRect(花最小, 花最大, true);
            樱花::绘制(draw, 花最小, 花最大);
            draw->PopClipRect();
        }

        // Bottom HUD status bar.
        {
            const float 条高 = 缩(26.0f);
            ImVec2 条最小(mn.x + 缩(18.0f), mn.y + 面板高 - 缩(40.0f));
            ImVec2 条最大(mn.x + 面板宽 - 缩(18.0f), 条最小.y + 条高);
            draw->AddRectFilledMultiColor(条最小, 条最大, IM_COL32(0, 0, 0, 0),
                                          调透明度(主题_卡片色U32, 0.55f),
                                          调透明度(主题_卡片色U32, 0.55f),
                                          IM_COL32(0, 0, 0, 0));
            draw->AddLine(ImVec2(条最小.x, 条最小.y), ImVec2(条最大.x, 条最小.y),
                          调透明度(主题_边框色U32, 0.55f), 1.0f);

            AddTextBold(draw, ImGui::GetFont(), 13.0f,
                        ImVec2(条最小.x + 缩(12.0f), 条最小.y + 缩(6.0f)),
                        调透明度(主题_文字次色U32, 0.75f),
                        "NK CORE   //   XPOSED   //   IMGUI");

            char 右文[96];
            int themeIndex = (当前主题 >= 0 && 当前主题 < 主题数量) ? 当前主题 : 0;
            snprintf(右文, sizeof(右文), "THEME %s   //   V0.1.20",
                     主题列表[themeIndex].名称);
            float 右宽 = 量文字(右文, 13.0f).x;
            AddTextBold(draw, ImGui::GetFont(), 13.0f,
                        ImVec2(条最大.x - 右宽 - 缩(12.0f), 条最小.y + 缩(6.0f)),
                        调透明度(主题_高亮U32, 0.85f), 右文);

            float 流宽 = 缩(240.0f);
            float 流起 = (条最小.x + 条最大.x) * 0.5f - 缩(120.0f);
            for (int i = 0; i < 22; ++i) {
                float t = fmodf((float)ImGui::GetTime() * 0.22f + i * 0.055f, 1.0f);
                float x = 流起 + t * 流宽;
                float 亮 = 0.15f + 0.5f * (1.0f - fabsf(t - 0.5f) * 2.0f);
                draw->AddRectFilled(ImVec2(x, 条最小.y + 缩(11.0f)),
                                    ImVec2(x + 缩(2.0f), 条最小.y + 缩(15.0f)),
                                    调透明度(主题_高亮U32, 亮), 1.0f);
            }
        }

        // Whole-window drag, unlocked by the title-bar padlock button.
        {
            static ImVec2 拖拽偏移;
            static bool 拖拽中 = false;
            const bool 主窗悬停 = ImGui::IsWindowHovered(ImGuiHoveredFlags_None);
            const bool 悬停控件 = ImGui::IsAnyItemHovered();
            const bool 控件激活 = ImGui::IsAnyItemActive();
            if (!s_windowLocked && 主窗悬停 && !悬停控件 && !控件激活 &&
                ImGui::IsMouseClicked(0)) {
                拖拽中 = true;
                拖拽偏移 = ImGui::GetMousePos() - mn;
            }
            if (!ImGui::IsMouseDown(0)) 拖拽中 = false;
            if (拖拽中 && !s_windowLocked) {
                s_windowPos = ImGui::GetMousePos() - 拖拽偏移;
                s_windowPos.x = ImClamp(s_windowPos.x, -面板宽 + 缩(100.0f),
                                        W - 缩(100.0f));
                s_windowPos.y = ImClamp(s_windowPos.y, 0.0f, H - 缩(50.0f));
                ImGui::SetWindowPos(s_windowPos);
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
}

}  // namespace

void uiInit() {
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    // VK's original menu labels use characters such as 瞄/戮 that are not part
    // of ImGui's "Chinese Simplified Common" range. Keep that compact atlas and
    // explicitly add every Chinese string this version of NK can draw.
    static ImVector<ImWchar> glyphRanges;
    ImFontGlyphRangesBuilder glyphBuilder;
    glyphBuilder.AddRanges(io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
    glyphBuilder.AddText("战斗视觉玩家设置自动瞄准杀戮光环自动点击头像连线雷达主题界面大小极夜量子樱花霓虹青碧导航");
    glyphBuilder.AddText("杀戮光环设置返回启用模式单体轮流全部攻击频率距离受击间隔视角检查调整击杀特效类型光柱闪电测试触发自动搭路");
    glyphRanges.clear();
    glyphBuilder.BuildRanges(&glyphRanges);
    ImFontConfig font_cfg;
    font_cfg.FontDataOwnedByAtlas = false;
    io.Fonts->AddFontFromMemoryTTF((void*)OPPOSans_H, OPPOSans_H_size, 34.0f, &font_cfg,
                                   glyphRanges.Data);
    s_menuOpen.store(false);
    s_menuAnimActive.store(false);
    s_menuAnim = 0.0f;
    s_menuTarget = 0.0f;
    s_menuAnimStart = 0.0f;
    s_menuAnimTimer = 0.0f;
    s_frameAlpha = 1.0f;
    s_windowPosInitialized = false;
    s_windowLastScreenW = 0;
    s_windowLastScreenH = 0;
    s_windowLastScale = 0.0f;
    樱花::重置状态();
    s_ballInitialized.store(false);
    当前页 = 0;
    导航指示已初始化 = false;
    更新主题颜色();
    应用界面缩放();
    应用样式();
}

void uiDraw(float width, float height) {
    if (width <= 0.0f || height <= 0.0f) return;
    if (fabsf(界面缩放 - 界面缩放目标) > 0.0001f) {
        界面缩放 = 界面缩放目标;
        导航指示已初始化 = false;
    }
    更新主题颜色();
    应用界面缩放();
    应用样式();
    更新菜单动画();
    const bool menuVisible = s_menuOpen.load() || s_menuAnim > 0.0015f;
    if (menuVisible) {
        s_frameAlpha = s_menuAnim;
        绘制主窗口(width, height);
    } else {
        s_frameAlpha = 1.0f;
        绘制悬浮球(width, height);
    }
}

bool uiMenuOpen() { return s_menuOpen.load() || s_menuAnimActive.load(); }

bool uiHitTestBall(float x, float y) {
    if (uiMenuOpen() || !s_ballInitialized.load()) return false;
    const float dx = x - s_ballX.load();
    const float dy = y - s_ballY.load();
    const float r = s_ballRadius.load();
    return dx * dx + dy * dy <= r * r;
}

float uiOverlayAlpha() { return s_frameAlpha; }

int uiModuleCount() { return 7; }

bool uiGetModule(int index) {
    if (index < 0 || index >= 16) return false;
    return s_module[index].load();
}

void uiSetModule(int index, bool enabled) {
    if (index < 0 || index >= 16) return;
    s_module[index].store(enabled);
}

UiTheme uiGetTheme() {
    UiTheme theme;
    theme.accent = 主题_高亮U32;
    theme.accentSecondary = 主题_强调次U32;
    theme.text = 主题_文字主色U32;
    theme.textDim = 主题_文字次色U32;
    theme.card = 主题_卡片色U32;
    theme.cardHover = 主题_卡片悬停U32;
    theme.window = 主题_窗口底U32;
    theme.side = 主题_侧栏底U32;
    theme.border = 主题_边框色U32;
    theme.track = 主题_滑块轨道U32;
    theme.scale = 界面缩放;
    theme.textScale = 文本缩放;
    return theme;
}

int uiGetEspFps() {
    int fps = s_espFps.load(std::memory_order_relaxed);
    if (fps < 30) fps = 30;
    if (fps > 120) fps = 120;
    return fps;
}

void uiSetEspFps(int fps) {
    if (fps < 30) fps = 30;
    if (fps > 120) fps = 120;
    s_espFps.store(fps, std::memory_order_relaxed);
}

int uiGetKillAuraMode() {
    int mode = s_killAuraMode.load(std::memory_order_relaxed);
    if (mode < 0) mode = 0;
    if (mode > 2) mode = 2;
    return mode;
}

void uiSetKillAuraMode(int mode) {
    if (mode < 0) mode = 0;
    if (mode > 2) mode = 2;
    s_killAuraMode.store(mode, std::memory_order_relaxed);
}

int uiGetKillAuraCps() {
    int cps = s_killAuraCps.load(std::memory_order_relaxed);
    if (cps < 1) cps = 1;
    if (cps > 20) cps = 20;
    return cps;
}

void uiSetKillAuraCps(int cps) {
    if (cps < 1) cps = 1;
    if (cps > 20) cps = 20;
    s_killAuraCps.store(cps, std::memory_order_relaxed);
}

float uiGetKillAuraRange() {
    int ten = s_killAuraRangeTen.load(std::memory_order_relaxed);
    if (ten < 10) ten = 10;
    if (ten > 80) ten = 80;
    return ten / 10.0f;
}

void uiSetKillAuraRange(float range) {
    int ten = (int)std::lround(range * 10.0f);
    if (ten < 10) ten = 10;
    if (ten > 80) ten = 80;
    s_killAuraRangeTen.store(ten, std::memory_order_relaxed);
}

int uiGetKillAuraHitInterval() {
    int ms = s_killAuraHitInterval.load(std::memory_order_relaxed);
    if (ms < 0) ms = 0;
    if (ms > 1000) ms = 1000;
    return ms;
}

void uiSetKillAuraHitInterval(int ms) {
    if (ms < 0) ms = 0;
    if (ms > 1000) ms = 1000;
    s_killAuraHitInterval.store(ms, std::memory_order_relaxed);
}

bool uiGetKillAuraViewCheck() {
    return s_killAuraViewCheck.load(std::memory_order_relaxed);
}

void uiSetKillAuraViewCheck(bool enabled) {
    s_killAuraViewCheck.store(enabled, std::memory_order_relaxed);
}

bool uiGetKillEffectEnabled() {
    return s_killEffectEnabled.load(std::memory_order_relaxed);
}

void uiSetKillEffectEnabled(bool enabled) {
    s_killEffectEnabled.store(enabled, std::memory_order_relaxed);
}

int uiGetKillEffectType() {
    int type = s_killEffectType.load(std::memory_order_relaxed);
    if (type < 0) type = 0;
    if (type > 1) type = 1;
    return type;
}

void uiSetKillEffectType(int type) {
    if (type < 0) type = 0;
    if (type > 1) type = 1;
    s_killEffectType.store(type, std::memory_order_relaxed);
}

}  // namespace nk
