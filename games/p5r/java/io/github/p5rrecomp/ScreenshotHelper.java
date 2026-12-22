package io.github.p5rrecomp;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.graphics.Bitmap;
import android.media.MediaScannerConnection;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.MediaStore;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * Saves upright RGBA8888 game screenshots as PNG into Pictures/Persona 5 Royal/
 * via MediaStore (with direct file + MediaScanner fallback), ensuring immediate
 * visibility in Android Gallery apps with zero .nomedia files.
 */
public final class ScreenshotHelper {
    private static final String TAG = "P5R-SHOT";
    private static final String SUBFOLDER = "Persona 5 Royal";

    private ScreenshotHelper() {}

    public static boolean savePng(Context ctx, byte[] rgba, int width, int height) {
        if (ctx == null || rgba == null || width <= 0 || height <= 0) return false;
        if (rgba.length < width * height * 4) return false;

        Bitmap bmp = null;
        try {
            bmp = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            bmp.copyPixelsFromBuffer(ByteBuffer.wrap(rgba));
            String fileName = "P5R_" + new SimpleDateFormat("yyyyMMdd_HHmmss_SSS", Locale.US).format(new Date()) + ".png";

            if (Build.VERSION.SDK_INT >= 29) {
                if (saveViaMediaStore(ctx, bmp, fileName)) {
                    return true;
                }
            }
            return saveDirectFallback(ctx, bmp, fileName);
        } catch (Throwable t) {
            Log.e(TAG, "savePng failed", t);
            return false;
        } finally {
            if (bmp != null) {
                try {
                    bmp.recycle();
                } catch (Throwable ignored) {
                }
            }
        }
    }

    private static boolean saveViaMediaStore(Context ctx, Bitmap bmp, String fileName) {
        ContentResolver cr = ctx.getContentResolver();
        ContentValues cv = new ContentValues();
        cv.put(MediaStore.MediaColumns.DISPLAY_NAME, fileName);
        cv.put(MediaStore.MediaColumns.MIME_TYPE, "image/png");
        cv.put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_PICTURES + "/" + SUBFOLDER);
        cv.put(MediaStore.MediaColumns.IS_PENDING, 1);

        Uri uri = null;
        try {
            uri = cr.insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, cv);
            if (uri == null) return false;
            OutputStream os = cr.openOutputStream(uri);
            if (os == null) {
                cr.delete(uri, null, null);
                return false;
            }
            try {
                if (!bmp.compress(Bitmap.CompressFormat.PNG, 100, os)) {
                    cr.delete(uri, null, null);
                    return false;
                }
                os.flush();
            } finally {
                try {
                    os.close();
                } catch (Throwable ignored) {
                }
            }
            ContentValues done = new ContentValues();
            done.put(MediaStore.MediaColumns.IS_PENDING, 0);
            cr.update(uri, done, null, null);
            return true;
        } catch (Throwable t) {
            Log.e(TAG, "MediaStore screenshot save failed, falling back", t);
            if (uri != null) {
                try {
                    cr.delete(uri, null, null);
                } catch (Throwable ignored) {
                }
            }
            return false;
        }
    }

    private static boolean saveDirectFallback(Context ctx, Bitmap bmp, String fileName) {
        FileOutputStream fos = null;
        try {
            File dir = new File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_PICTURES), SUBFOLDER);
            if (!dir.exists()) dir.mkdirs();
            File out = new File(dir, fileName);
            fos = new FileOutputStream(out);
            if (!bmp.compress(Bitmap.CompressFormat.PNG, 100, fos)) return false;
            fos.flush();
            fos.close();
            fos = null;
            MediaScannerConnection.scanFile(ctx, new String[] {out.getAbsolutePath()}, new String[] {"image/png"}, null);
            return true;
        } catch (Throwable t) {
            Log.e(TAG, "Direct screenshot fallback failed", t);
            return false;
        } finally {
            if (fos != null) {
                try {
                    fos.close();
                } catch (Throwable ignored) {
                }
            }
        }
    }
}
