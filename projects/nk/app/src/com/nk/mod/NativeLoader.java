package com.nk.mod;

import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;

import de.robv.android.xposed.XposedBridge;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.reflect.Array;
import java.lang.reflect.Field;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

final class NativeLoader {
    private static boolean sLoaded;
    private static String sStatus = "未加载";

    private NativeLoader() {
    }

    static synchronized boolean ensureLoaded(Context context) {
        if (sLoaded) return true;
        try {
            if (context == null) {
                sStatus = "context is null";
                return false;
            }

            try {
                new File(context.getCacheDir(), "libnk.so").delete();
            } catch (Throwable ignored) {
            }

            String directPath = tryLoadModuleNative(context);
            if (directPath != null) {
                int ping = NativeBridge.ping();
                sLoaded = true;
                sStatus = "已加载(模块原生库)";
                String info = "module " + directPath + " ping=0x" + Integer.toHexString(ping);
                writeLoadInfo(context, info);
                XposedBridge.log("NK: native core loaded, " + info);
                try {
                    new File(context.getCacheDir(), "libnk.so").delete();
                } catch (Throwable ignored) {
                }
                return true;
            }

            String apk = findModuleApk(context);
            if (apk == null) {
                sStatus = "未找到 NK 模块 APK 路径";
                XposedBridge.log("NK: module APK path not found");
                return false;
            }

            File destination = new File(context.getCacheDir(), "libnk.so");
            ZipFile zip = new ZipFile(apk);
            try {
                ZipEntry entry = zip.getEntry("lib/arm64-v8a/libnk.so");
                if (entry == null) {
                    sStatus = "APK 内缺少 arm64 libnk.so";
                    XposedBridge.log("NK: lib/arm64-v8a/libnk.so missing in " + apk);
                    return false;
                }
                InputStream input = zip.getInputStream(entry);
                try {
                    OutputStream output = new FileOutputStream(destination);
                    try {
                        byte[] buffer = new byte[8192];
                        int read;
                        while ((read = input.read(buffer)) > 0) {
                            output.write(buffer, 0, read);
                        }
                    } finally {
                        output.close();
                    }
                } finally {
                    input.close();
                }
            } finally {
                zip.close();
            }

            System.load(destination.getAbsolutePath());
            int ping = NativeBridge.ping();
            sLoaded = true;
            sStatus = "已加载";
            String info = "cache " + destination.getAbsolutePath() +
                    " ping=0x" + Integer.toHexString(ping);
            writeLoadInfo(context, info);
            XposedBridge.log("NK: native core loaded, " + info);
            return true;
        } catch (Throwable throwable) {
            sStatus = "加载失败: " + throwable;
            writeLoadInfo(context, "failed: " + throwable);
            XposedBridge.log("NK: native core load failed: " + throwable);
            return false;
        }
    }

    private static String tryLoadModuleNative(Context context) {
        try {
            PackageManager packageManager = context.getPackageManager();
            ApplicationInfo info = packageManager.getApplicationInfo("com.nk.mod", 0);
            if (info != null && info.nativeLibraryDir != null) {
                File lib = new File(info.nativeLibraryDir, "libnk.so");
                if (lib.isFile()) {
                    System.load(lib.getAbsolutePath());
                    return "nativeLibraryDir:" + lib.getAbsolutePath();
                }
            }
        } catch (Throwable ignored) {
        }

        try {
            String apk = findModuleApk(context);
            if (apk != null && apk.endsWith("/base.apk")) {
                File lib = new File(apk.substring(0, apk.length() - "base.apk".length()) +
                        "lib/arm64/libnk.so");
                if (lib.isFile()) {
                    System.load(lib.getAbsolutePath());
                    return "moduleLib:" + lib.getAbsolutePath();
                }
            }
        } catch (Throwable ignored) {
        }

        try {
            System.loadLibrary("nk");
            return "loadLibrary:nk";
        } catch (Throwable ignored) {
        }
        return null;
    }

    private static void writeLoadInfo(Context context, String text) {
        if (context == null || text == null) return;
        try {
            File file = new File(context.getFilesDir(), "nk_loader.txt");
            FileOutputStream output = new FileOutputStream(file);
            try {
                output.write(text.getBytes());
            } finally {
                output.close();
            }
        } catch (Throwable ignored) {
        }
    }

    static boolean isLoaded() {
        return sLoaded;
    }

    static String status() {
        return sStatus;
    }

    private static String findModuleApk(Context context) {
        String path = XposedEntry.modulePath();
        if (exists(path)) return path;

        try {
            ClassLoader classLoader = XposedEntry.class.getClassLoader();
            if (classLoader != null) {
                Field pathListField = findField(classLoader.getClass(), "pathList");
                if (pathListField != null) {
                    Object pathList = pathListField.get(classLoader);
                    if (pathList != null) {
                        Field elementsField = findField(pathList.getClass(), "dexElements");
                        if (elementsField != null) {
                            Object elements = elementsField.get(pathList);
                            if (elements != null && elements.getClass().isArray()) {
                                int count = Array.getLength(elements);
                                for (int i = 0; i < count; ++i) {
                                    Object element = Array.get(elements, i);
                                    if (element == null) continue;
                                    Field elementPathField = findField(element.getClass(), "path");
                                    if (elementPathField != null) {
                                        Object value = elementPathField.get(element);
                                        if (value instanceof String) {
                                            String candidate = (String) value;
                                            if (candidate.endsWith(".apk") && exists(candidate)) {
                                                return candidate;
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        } catch (Throwable ignored) {
        }

        try {
            PackageManager packageManager = context.getPackageManager();
            ApplicationInfo info = packageManager.getApplicationInfo("com.nk.mod", 0);
            if (info != null && exists(info.sourceDir)) return info.sourceDir;
        } catch (Throwable ignored) {
        }

        try {
            java.security.CodeSource source =
                    XposedEntry.class.getProtectionDomain().getCodeSource();
            if (source != null && source.getLocation() != null) {
                String candidate = source.getLocation().getPath();
                if (exists(candidate)) return candidate;
            }
        } catch (Throwable ignored) {
        }

        return null;
    }

    private static Field findField(Class<?> type, String name) {
        for (Class<?> current = type; current != null; current = current.getSuperclass()) {
            try {
                Field field = current.getDeclaredField(name);
                field.setAccessible(true);
                return field;
            } catch (NoSuchFieldException ignored) {
            }
        }
        return null;
    }

    private static boolean exists(String path) {
        return path != null && new File(path).isFile();
    }
}
