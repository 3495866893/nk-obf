package com.nk.mod;

import android.app.Activity;
import android.graphics.SurfaceTexture;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.TextureView;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.view.ViewTreeObserver;
import android.widget.FrameLayout;

import de.robv.android.xposed.XposedBridge;

import java.util.ArrayList;
import java.util.List;

public final class Overlay {
    private static final String TAG = "nk_imgui_surface_v1";
    private static final String TARGET = "com.netease.x19";
    private static final String LOG_TAG = "NK";

    // There is only one native renderer in libnk.so. Only the focused Activity
    // window may own it; all other overlay views are hidden.
    private static final List<NkSurfaceView> sViews = new ArrayList<>();
    private static NkSurfaceView sActiveView;
    private static NkSurfaceView sRendererOwner;
    private static Activity sFocusedActivity;

    private Overlay() {
    }

    public static void attach(final Activity activity) {
        if (activity == null) return;
        try {
            if (!TARGET.equals(activity.getPackageName())) return;
            if (!NativeLoader.ensureLoaded(activity)) return;
            NkLog.log(activity, "NK 0.1.20 attach cls=" + activity.getClass().getName());

            final View root = activity.getWindow().getDecorView();
            if (!(root instanceof ViewGroup)) return;
            final ViewGroup decor = (ViewGroup) root;

            activity.runOnUiThread(new Runnable() {
                @Override
                public void run() {
                    // Minecraft adds its full-screen "tap to login" layer inside
                    // onResume after super.onResume(). Defer one turn so we are
                    // inserted after it and then activate.
                    decor.post(new Runnable() {
                        @Override
                        public void run() {
                            try {
                                NkSurfaceView view = findViewForActivity(activity);
                                if (view == null) {
                                    View existing = decor.findViewWithTag(TAG);
                                    if (existing instanceof NkSurfaceView) {
                                        view = (NkSurfaceView) existing;
                                        if (!sViews.contains(view)) sViews.add(view);
                                    }
                                }

                                if (view == null) {
                                    view = new NkSurfaceView(activity);
                                    view.setTag(TAG);
                                    sViews.add(view);
                                    FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(
                                            ViewGroup.LayoutParams.MATCH_PARENT,
                                            ViewGroup.LayoutParams.MATCH_PARENT);
                                    params.gravity = Gravity.TOP | Gravity.START;
                                    decor.addView(view, params);
                                    view.installTopmost(decor);
                                    NkLog.log(activity, "overlay created cls="
                                            + activity.getClass().getName());
                                }

                                decor.bringChildToFront(view);
                                // sFocusedActivity may still be the previous
                                // Activity if this was called from onResume before
                                // the window focus callback. In that case the focus
                                // callback will activate this view.
                                if (sFocusedActivity == null || sFocusedActivity == activity) {
                                    activateView(view);
                                } else {
                                    NkLog.log(activity, "overlay created but not focused; waiting");
                                }
                            } catch (Throwable throwable) {
                                XposedBridge.log(LOG_TAG + ": ImGui surface attach failed: "
                                        + throwable);
                            }
                        }
                    });
                }
            });
        } catch (Throwable throwable) {
            XposedBridge.log(LOG_TAG + ": overlay attach failed: " + throwable);
        }
    }

    // Called from the Activity.onWindowFocusChanged Xposed hook.
    public static void onActivityWindowFocusChanged(final Activity activity, final boolean hasFocus) {
        if (activity == null) return;
        try {
            if (!TARGET.equals(activity.getPackageName())) return;
            activity.runOnUiThread(new Runnable() {
                @Override
                public void run() {
                    try {
                        NkLog.log(activity, "activityFocus=" + hasFocus + " cls="
                                + activity.getClass().getName());
                        if (hasFocus) {
                            sFocusedActivity = activity;
                            NkSurfaceView view = findViewForActivity(activity);
                            if (view != null) {
                                view.setAlpha(1.0f);
                                activateView(view);
                            } else {
                                attach(activity);
                            }
                        } else {
                            if (sFocusedActivity == activity) sFocusedActivity = null;
                            NkSurfaceView view = findViewForActivity(activity);
                            if (view != null && view == sActiveView) {
                                NkLog.log(activity, "hide active overlay (focus lost)");
                                view.setAlpha(0.0f);
                            }
                        }
                    } catch (Throwable throwable) {
                        XposedBridge.log(LOG_TAG + ": focus handling failed: " + throwable);
                    }
                }
            });
        } catch (Throwable throwable) {
            XposedBridge.log(LOG_TAG + ": focus callback failed: " + throwable);
        }
    }

    private static NkSurfaceView findViewForActivity(Activity activity) {
        for (int i = 0; i < sViews.size(); ++i) {
            NkSurfaceView view = sViews.get(i);
            if (view.activity == activity) return view;
        }
        return null;
    }

    private static void activateView(NkSurfaceView target) {
        if (target == null) return;
        if (!sViews.contains(target)) sViews.add(target);

        for (int i = 0; i < sViews.size(); ++i) {
            NkSurfaceView view = sViews.get(i);
            view.setAlpha(view == target ? 1.0f : 0.0f);
        }
        target.setAlpha(1.0f);
        ViewParent parent = target.getParent();
        if (parent instanceof ViewGroup) {
            ((ViewGroup) parent).bringChildToFront(target);
        }
        target.requestTopmost();

        if (sActiveView != target) {
            NkLog.log(target.activity, "activate active view");
            sActiveView = target;
            stopActiveRenderer();
        }
        target.startRendererIfReady();
    }

    private static void stopActiveRenderer() {
        if (sRendererOwner == null) return;
        NkSurfaceView oldOwner = sRendererOwner;
        sRendererOwner = null;
        try {
            NativeBridge.stop();
            NkLog.log(oldOwner.activity, "renderer stopped");
        } catch (Throwable throwable) {
            XposedBridge.log(LOG_TAG + ": native stop failed: " + throwable);
        }
    }

    private static boolean safeIsMenuOpen() {
        try {
            return NativeBridge.isMenuOpen();
        } catch (Throwable ignored) {
            return false;
        }
    }

    private static boolean safeHitTestBall(float x, float y) {
        try {
            return NativeBridge.hitTestBall(x, y);
        } catch (Throwable ignored) {
            return false;
        }
    }

    private static final class NkSurfaceView extends TextureView
            implements TextureView.SurfaceTextureListener {
        private final Activity activity;
        private Surface surface;
        private int surfaceWidth;
        private int surfaceHeight;
        private boolean capturing;
        private ViewGroup topmostParent;
        private ViewTreeObserver.OnGlobalLayoutListener topmostListener;
        private boolean topmostPostPending;

        NkSurfaceView(Activity activity) {
            super(activity);
            this.activity = activity;
            setOpaque(false);
            setFocusable(false);
            setFocusableInTouchMode(false);
            setClickable(true);
            // Game login layers can use elevation; a plain child-order bring-to-
            // front is not enough on Android. Keep this overlay above them.
            setElevation(10000.0f);
            setSurfaceTextureListener(this);
        }

        @Override
        public void onSurfaceTextureAvailable(SurfaceTexture surfaceTexture, int width, int height) {
            try {
                if (sRendererOwner == this) {
                    sRendererOwner = null;
                    NativeBridge.stop();
                }
                if (surface != null) surface.release();
                surface = new Surface(surfaceTexture);
                surfaceWidth = width;
                surfaceHeight = height;
                NkLog.log(activity, "surface available " + width + "x" + height
                        + " active=" + (this == sActiveView));
                if (this == sActiveView) startRendererIfReady();
            } catch (Throwable throwable) {
                XposedBridge.log(LOG_TAG + ": native start failed: " + throwable);
            }
        }

        @Override
        public void onSurfaceTextureSizeChanged(SurfaceTexture surfaceTexture, int width, int height) {
            surfaceWidth = width;
            surfaceHeight = height;
            if (sRendererOwner != this) return;
            try {
                NativeBridge.resize(width, height);
            } catch (Throwable throwable) {
                XposedBridge.log(LOG_TAG + ": native resize failed: " + throwable);
            }
        }

        @Override
        public boolean onSurfaceTextureDestroyed(SurfaceTexture surfaceTexture) {
            stopRendererIfOwner("surface destroyed");
            releaseSurface();
            return true;
        }

        @Override
        public void onSurfaceTextureUpdated(SurfaceTexture surfaceTexture) {
        }

        void installTopmost(final ViewGroup parent) {
            topmostParent = parent;
            topmostListener = new ViewTreeObserver.OnGlobalLayoutListener() {
                @Override
                public void onGlobalLayout() {
                    scheduleTopmost();
                }
            };
            parent.getViewTreeObserver().addOnGlobalLayoutListener(topmostListener);
            scheduleTopmost();
        }

        void requestTopmost() {
            scheduleTopmost();
        }

        private void scheduleTopmost() {
            final ViewGroup parent = topmostParent;
            if (parent == null || getParent() != parent) return;
            if (parent.getChildCount() == 0 ||
                    parent.getChildAt(parent.getChildCount() - 1) == this) return;
            if (topmostPostPending) return;
            topmostPostPending = true;
            parent.post(new Runnable() {
                @Override
                public void run() {
                    topmostPostPending = false;
                    if (getParent() == parent && parent.getChildCount() > 0 &&
                            parent.getChildAt(parent.getChildCount() - 1) != NkSurfaceView.this) {
                        parent.bringChildToFront(NkSurfaceView.this);
                        NkLog.log(activity, "overlay raised above new children");
                    }
                }
            });
        }

        private void startRendererIfReady() {
            if (this != sActiveView) return;
            if (surface == null || surfaceWidth <= 0 || surfaceHeight <= 0) return;
            if (sRendererOwner == this) return;
            stopActiveRenderer();
            try {
                NativeBridge.start(surface, surfaceWidth, surfaceHeight);
                sRendererOwner = this;
                NkLog.log(activity, "renderer start " + surfaceWidth + "x" + surfaceHeight);
            } catch (Throwable throwable) {
                sRendererOwner = null;
                XposedBridge.log(LOG_TAG + ": native start failed: " + throwable);
            }
        }

        private void stopRendererIfOwner(String reason) {
            if (sRendererOwner != this) return;
            sRendererOwner = null;
            try {
                NativeBridge.stop();
                NkLog.log(activity, "renderer stopped (" + reason + ")");
            } catch (Throwable throwable) {
                XposedBridge.log(LOG_TAG + ": native stop failed: " + throwable);
            }
        }

        private void releaseSurface() {
            if (surface == null) return;
            try {
                surface.release();
            } catch (Throwable ignored) {
            }
            surface = null;
            surfaceWidth = 0;
            surfaceHeight = 0;
        }

        @Override
        protected void onDetachedFromWindow() {
            super.onDetachedFromWindow();
            if (topmostListener != null && topmostParent != null) {
                ViewTreeObserver observer = topmostParent.getViewTreeObserver();
                if (observer.isAlive()) {
                    observer.removeOnGlobalLayoutListener(topmostListener);
                }
            }
            topmostListener = null;
            topmostParent = null;
            sViews.remove(this);
            stopRendererIfOwner("detached");
            if (sActiveView == this) sActiveView = null;
            if (sFocusedActivity == activity) sFocusedActivity = null;
            releaseSurface();
            NkLog.log(activity, "overlay detached");
        }

        @Override
        public void onWindowFocusChanged(boolean hasWindowFocus) {
            super.onWindowFocusChanged(hasWindowFocus);
            NkLog.log(activity, "viewFocus=" + hasWindowFocus
                    + " active=" + (this == sActiveView));
            if (hasWindowFocus) {
                sFocusedActivity = activity;
                if (sActiveView != this) {
                    activateView(this);
                } else {
                    setAlpha(1.0f);
                    requestTopmost();
                }
            } else {
                if (sFocusedActivity == activity) sFocusedActivity = null;
                if (sActiveView == this) setAlpha(0.0f);
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent event) {
            final int action = event.getActionMasked();
            final float x = event.getX();
            final float y = event.getY();
            if (action == MotionEvent.ACTION_DOWN && sActiveView != this) {
                NkLog.log(activity, "touch on inactive view; activating");
                activateView(this);
            }
            switch (action) {
                case MotionEvent.ACTION_DOWN: {
                    final boolean menuOpen = safeIsMenuOpen();
                    final boolean onBall = !menuOpen && safeHitTestBall(x, y);
                    NkLog.log(activity, "touch DOWN x=" + x + " y=" + y + " menu=" + menuOpen
                            + " hit=" + onBall + " active=" + (this == sActiveView));
                    if (!menuOpen && !onBall) {
                        capturing = false;
                        return false;
                    }
                    capturing = true;
                    if (getParent() != null) {
                        getParent().requestDisallowInterceptTouchEvent(true);
                    }
                    safeTouch(0, x, y);
                    return true;
                }
                case MotionEvent.ACTION_MOVE:
                    if (!capturing) return false;
                    safeTouch(2, x, y);
                    return true;
                case MotionEvent.ACTION_UP:
                    NkLog.log(activity, "touch UP x=" + x + " y=" + y);
                    if (!capturing) return false;
                    safeTouch(1, x, y);
                    capturing = false;
                    if (getParent() != null) {
                        getParent().requestDisallowInterceptTouchEvent(false);
                    }
                    return true;
                case MotionEvent.ACTION_CANCEL:
                    NkLog.log(activity, "touch CANCEL");
                    if (!capturing) return false;
                    safeTouch(3, x, y);
                    capturing = false;
                    if (getParent() != null) {
                        getParent().requestDisallowInterceptTouchEvent(false);
                    }
                    return true;
                default:
                    if (!capturing) return false;
                    safeTouch(2, x, y);
                    return true;
            }
        }

        private static void safeTouch(int action, float x, float y) {
            try {
                NativeBridge.touch(action, x, y);
            } catch (Throwable ignored) {
            }
        }
    }
}
