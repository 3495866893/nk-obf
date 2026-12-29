package com.nk.mod;

import android.view.Surface;

public final class NativeBridge {
    private NativeBridge() {
    }

    public static native int ping();

    public static native boolean getModuleState(int index);

    public static native void setModuleState(int index, boolean enabled);

    public static native void start(Surface surface, int width, int height);

    public static native void stop();

    public static native void resize(int width, int height);

    public static native void touch(int action, float x, float y);

    public static native boolean isMenuOpen();

    public static native boolean hitTestBall(float x, float y);
}
