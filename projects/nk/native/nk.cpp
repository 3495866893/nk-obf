#include <jni.h>

#include <android/log.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "nk_esp.h"
#include "nk_kill_effects.h"
#include "nk_players.h"
#include "nk_python.h"
#include "nk_radar.h"
#include "nk_ui.h"

#define NK_TAG "NK"

namespace {

struct TouchEvent {
    int action;
    float x;
    float y;
};

std::mutex g_lifecycleMutex;
std::mutex g_inputMutex;
std::vector<TouchEvent> g_input;
std::thread g_renderThread;
std::atomic<bool> g_stop{false};
std::atomic<int> g_width{0};
std::atomic<int> g_height{0};

void logError(const char* what) {
    __android_log_print(ANDROID_LOG_ERROR, NK_TAG, "%s", what);
}

bool initEgl(EGLDisplay& display, EGLSurface& surface, EGLContext& context,
             ANativeWindow* window) {
    display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY) {
        logError("eglGetDisplay failed");
        return false;
    }
    if (!eglInitialize(display, nullptr, nullptr)) {
        logError("eglInitialize failed");
        return false;
    }

    const EGLint configAttribs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig config = nullptr;
    EGLint configCount = 0;
    if (!eglChooseConfig(display, configAttribs, &config, 1, &configCount) ||
        configCount <= 0) {
        logError("eglChooseConfig failed");
        eglTerminate(display);
        return false;
    }

    surface = eglCreateWindowSurface(display, config, (EGLNativeWindowType)window, nullptr);
    if (surface == EGL_NO_SURFACE) {
        logError("eglCreateWindowSurface failed");
        eglTerminate(display);
        return false;
    }

    const EGLint contextAttribs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 3,
        EGL_NONE
    };
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttribs);
    if (context == EGL_NO_CONTEXT) {
        logError("eglCreateContext failed");
        eglDestroySurface(display, surface);
        eglTerminate(display);
        surface = EGL_NO_SURFACE;
        return false;
    }
    if (!eglMakeCurrent(display, surface, surface, context)) {
        logError("eglMakeCurrent failed");
        eglDestroyContext(display, context);
        eglDestroySurface(display, surface);
        eglTerminate(display);
        surface = EGL_NO_SURFACE;
        context = EGL_NO_CONTEXT;
        return false;
    }
    eglSwapInterval(display, 1);
    return true;
}

void renderThread(ANativeWindow* window) {
    ANativeWindow_setBuffersGeometry(window, g_width.load(), g_height.load(),
                                     WINDOW_FORMAT_RGBA_8888);

    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    if (!initEgl(display, surface, context, window)) {
        ANativeWindow_release(window);
        return;
    }

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    if (!ImGui_ImplOpenGL3_Init("#version 300 es")) {
        logError("ImGui_ImplOpenGL3_Init failed");
        ImGui::DestroyContext();
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(display, context);
        eglDestroySurface(display, surface);
        eglTerminate(display);
        ANativeWindow_release(window);
        return;
    }
    nk::uiInit();

    int lastWidth = -1;
    int lastHeight = -1;
    auto lastTime = std::chrono::steady_clock::now();

    while (!g_stop.load()) {
        const int width = g_width.load();
        const int height = g_height.load();
        if (width <= 0 || height <= 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }
        if (width != lastWidth || height != lastHeight) {
            ANativeWindow_setBuffersGeometry(window, width, height, WINDOW_FORMAT_RGBA_8888);
            lastWidth = width;
            lastHeight = height;
        }

        std::vector<TouchEvent> events;
        {
            std::lock_guard<std::mutex> lock(g_inputMutex);
            events.swap(g_input);
        }
        for (const TouchEvent& ev : events) {
            io.AddMousePosEvent(ev.x, ev.y);
            if (ev.action == 0) {
                io.AddMouseButtonEvent(0, true);
            } else if (ev.action == 1 || ev.action == 3) {
                io.AddMouseButtonEvent(0, false);
            }
        }

        const auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - lastTime).count();
        lastTime = now;
        if (dt <= 0.0f || dt > 0.2f) dt = 1.0f / 60.0f;
        io.DeltaTime = dt;
        io.DisplaySize = ImVec2((float)width, (float)height);
        io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);

        ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();
        nk::uiDraw((float)width, (float)height);
        nk::drawEspOverlay((float)width, (float)height);
        nk::drawRadarOverlay((float)width, (float)height);
        nk::drawKillEffectOverlay((float)width, (float)height);
        ImGui::Render();

        const float fade = nk::uiOverlayAlpha();
        if (fade < 0.999f) {
            ImDrawData* drawData = ImGui::GetDrawData();
            if (drawData != nullptr) {
                for (int n = 0; n < drawData->CmdListsCount; ++n) {
                    ImDrawList* list = drawData->CmdLists[n];
                    for (int i = 0; i < list->VtxBuffer.Size; ++i) {
                        ImDrawVert& vtx = list->VtxBuffer[i];
                        const ImU32 color = vtx.col;
                        const unsigned int alpha =
                            (unsigned int)(((color >> 24) & 0xFF) * fade);
                        vtx.col = (color & 0x00FFFFFFu) | (alpha << 24);
                    }
                }
            }
        }

        glViewport(0, 0, width, height);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (!eglSwapBuffers(display, surface)) {
            logError("eglSwapBuffers failed");
            break;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui::DestroyContext();
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);
    ANativeWindow_release(window);
}

void stopLocked() {
    g_stop.store(true);
    if (g_renderThread.joinable()) {
        g_renderThread.join();
    }
}

}  // namespace

extern "C" JNIEXPORT jint JNICALL
Java_com_nk_mod_NativeBridge_ping(JNIEnv*, jclass) {
    return 0x4E4B;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_nk_mod_NativeBridge_getModuleState(JNIEnv*, jclass, jint index) {
    return nk::uiGetModule((int)index) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_com_nk_mod_NativeBridge_setModuleState(JNIEnv*, jclass, jint index, jboolean enabled) {
    nk::uiSetModule((int)index, enabled == JNI_TRUE);
}

extern "C" JNIEXPORT void JNICALL
Java_com_nk_mod_NativeBridge_start(JNIEnv* env, jclass, jobject surface, jint width,
                                   jint height) {
    std::lock_guard<std::mutex> lock(g_lifecycleMutex);
    stopLocked();
    {
        std::lock_guard<std::mutex> inputLock(g_inputMutex);
        g_input.clear();
    }

    ANativeWindow* window = ANativeWindow_fromSurface(env, surface);
    if (window == nullptr) {
        logError("ANativeWindow_fromSurface failed");
        return;
    }
    g_width.store((int)width);
    g_height.store((int)height);
    g_stop.store(false);
    nk::pythonBridgeStart();
    g_renderThread = std::thread(renderThread, window);
}

extern "C" JNIEXPORT void JNICALL
Java_com_nk_mod_NativeBridge_stop(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lock(g_lifecycleMutex);
    stopLocked();
}

extern "C" JNIEXPORT void JNICALL
Java_com_nk_mod_NativeBridge_resize(JNIEnv*, jclass, jint width, jint height) {
    g_width.store((int)width);
    g_height.store((int)height);
}

extern "C" JNIEXPORT void JNICALL
Java_com_nk_mod_NativeBridge_touch(JNIEnv*, jclass, jint action, jfloat x, jfloat y) {
    std::lock_guard<std::mutex> lock(g_inputMutex);
    g_input.push_back(TouchEvent{(int)action, (float)x, (float)y});
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_nk_mod_NativeBridge_isMenuOpen(JNIEnv*, jclass) {
    return nk::uiMenuOpen() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_nk_mod_NativeBridge_hitTestBall(JNIEnv*, jclass, jfloat x, jfloat y) {
    return nk::uiHitTestBall((float)x, (float)y) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM*, void*) {
    nk::pythonBridgeStart();
    nk::playerHooksStart();
    return JNI_VERSION_1_6;
}
