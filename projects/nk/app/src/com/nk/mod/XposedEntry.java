package com.nk.mod;

import android.app.Activity;
import android.app.Application;

import de.robv.android.xposed.IXposedHookLoadPackage;
import de.robv.android.xposed.IXposedHookZygoteInit;
import de.robv.android.xposed.XC_MethodHook;
import de.robv.android.xposed.XposedBridge;
import de.robv.android.xposed.XposedHelpers;
import de.robv.android.xposed.callbacks.XC_LoadPackage;

public class XposedEntry implements IXposedHookLoadPackage, IXposedHookZygoteInit {
    public static final String TARGET_PACKAGE = "com.netease.x19";

    private static volatile String sModulePath;

    @Override
    public void initZygote(StartupParam startupParam) throws Throwable {
        if (startupParam != null && startupParam.modulePath != null) {
            sModulePath = startupParam.modulePath;
        }
    }

    public static String modulePath() {
        return sModulePath;
    }

    @Override
    public void handleLoadPackage(XC_LoadPackage.LoadPackageParam lpparam) throws Throwable {
        if (lpparam == null || !TARGET_PACKAGE.equals(lpparam.packageName)) return;

        XposedBridge.log("NK: injecting into " + lpparam.packageName + " / " + lpparam.processName);
        try {
            XposedHelpers.findAndHookMethod(
                    "android.app.Application",
                    lpparam.classLoader,
                    "onCreate",
                    new XC_MethodHook() {
                        @Override
                        protected void afterHookedMethod(MethodHookParam param) throws Throwable {
                            Object target = param.thisObject;
                            if (!(target instanceof Application)) return;
                            Application app = (Application) target;
                            if (!TARGET_PACKAGE.equals(app.getPackageName())) return;
                            XposedBridge.log("NK: early native load");
                            NativeLoader.ensureLoaded(app);
                        }
                    });
        } catch (Throwable throwable) {
            XposedBridge.log("NK: Application hook failed: " + throwable);
        }

        try {
            XposedHelpers.findAndHookMethod(
                    "android.app.Activity",
                    lpparam.classLoader,
                    "onResume",
                    new XC_MethodHook() {
                        @Override
                        protected void afterHookedMethod(MethodHookParam param) throws Throwable {
                            Object target = param.thisObject;
                            if (!(target instanceof Activity)) return;
                            Activity activity = (Activity) target;
                            if (!TARGET_PACKAGE.equals(activity.getPackageName())) return;
                            Overlay.attach(activity);
                        }
                    });
        } catch (Throwable throwable) {
            XposedBridge.log("NK: Activity hook failed: " + throwable);
        }

        try {
            XposedHelpers.findAndHookMethod(
                    "android.app.Activity",
                    lpparam.classLoader,
                    "onWindowFocusChanged",
                    boolean.class,
                    new XC_MethodHook() {
                        @Override
                        protected void afterHookedMethod(MethodHookParam param) throws Throwable {
                            Object target = param.thisObject;
                            if (!(target instanceof Activity)) return;
                            Activity activity = (Activity) target;
                            if (!TARGET_PACKAGE.equals(activity.getPackageName())) return;
                            boolean hasFocus = (Boolean) param.args[0];
                            Overlay.onActivityWindowFocusChanged(activity, hasFocus);
                        }
                    });
        } catch (Throwable throwable) {
            XposedBridge.log("NK: focus hook failed: " + throwable);
        }
    }
}
