package com.nk.mod;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.OutputStream;

// Temporary diagnostics for the in-game overlay. Writes only window/touch/state
// metadata, never screen contents or account data.
final class NkLog {
    private static OutputStream sOut;
    private static boolean sInitialized;

    private NkLog() {
    }

    static synchronized void log(Context context, String message) {
        try {
            if (!sInitialized) {
                sInitialized = true;
                open(context);
            }
            Log.i("NK", message);
            if (sOut != null) {
                try {
                    sOut.write(("NK " + System.currentTimeMillis() + " " + message + "\n").getBytes("UTF-8"));
                    sOut.flush();
                } catch (Throwable throwable) {
                    sOut = null;
                }
            }
        } catch (Throwable ignored) {
        }
    }

    private static void open(Context context) {
        final String name = "nk_debug_" + System.currentTimeMillis() + ".log";
        try {
            File directory = new File(
                    Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS),
                    "DSH-Go");
            if (!directory.exists()) directory.mkdirs();
            File file = new File(directory, name);
            sOut = new FileOutputStream(file, true);
            sOut.write(("NK debug log " + file.getAbsolutePath() + "\n").getBytes("UTF-8"));
            sOut.flush();
            return;
        } catch (Throwable ignored) {
        }

        try {
            if (Build.VERSION.SDK_INT >= 29) {
                ContentResolver resolver = context.getContentResolver();
                ContentValues values = new ContentValues();
                values.put("_display_name", name);
                values.put("mime_type", "text/plain");
                values.put("relative_path", Environment.DIRECTORY_DOWNLOADS + "/DSH-Go");
                Uri uri = resolver.insert(Uri.parse("content://media/external/downloads"), values);
                if (uri != null) {
                    sOut = resolver.openOutputStream(uri, "w");
                    if (sOut != null) {
                        sOut.write(("NK debug log " + uri + "\n").getBytes("UTF-8"));
                        sOut.flush();
                    }
                }
            }
        } catch (Throwable ignored) {
            sOut = null;
        }
    }
}
