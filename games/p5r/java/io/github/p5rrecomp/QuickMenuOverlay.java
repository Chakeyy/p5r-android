package io.github.p5rrecomp;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ValueAnimator;
import android.app.Activity;
import android.app.Dialog;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.BitmapShader;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.text.TextUtils;
import android.util.Log;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewTreeObserver;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.animation.DecelerateInterpolator;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.lang.ref.WeakReference;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Lightweight, zero-overhead-when-closed in-game Quick Menu side drawer.
 * Features Eden-style 1:1 left-edge drag reveal/close, system gesture exclusion,
 * full sticky immersive mode (no bottom nav bar flash), rounded option pills,
 * and cohesive P5R Calling-Card / torn-zine print styling.
 */
public final class QuickMenuOverlay {

    private static native void nativeApplySetting(String key, String value);
    private static native String nativeGetTelemetry();
    private static native void nativeSaveAndExit();
    private static native void nativeOnClosed();
    private static native void nativeTakeScreenshot();

    private static final int SCRIM_MAX_ALPHA = 138;
    private static final int DRAWER_CONTENT_DP = 330;
    private static final int DRAWER_TEAR_DP = 56;
    private static final int OPEN_ANIM_MS = 180;
    private static final int CLOSE_ANIM_MS = 150;

    private static QuickMenuOverlay sActive;
    private static Dialog sDialog;
    private static Dialog sConfirmDialog;
    private static long sLastToggleMs = 0L;
    private static int sSavedScrollY = 0;
    private static WeakReference<View> sExcludedDecor = new WeakReference<>(null);
    private static BitmapShader sHalftoneShader;
    private static BitmapShader sRedHalftoneShader;

    private final Activity activity;
    private final File configFile;
    private final LinkedHashMap<String, String> config = new LinkedHashMap<>();
    private final boolean spanish;
    private final List<RowItem> focusItems = new ArrayList<>();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final int drawerWidthPx;
    private final int tearWidthPx;

    private Dialog dialog;
    private FrameLayout scrim;
    private P5DrawerBackdrop drawer;
    private ScrollView scrollView;
    private TextView telemetryView;
    private RowItem gyroSensRow;
    private RowItem opacityRow;
    private RowItem hapticsRow;
    private ValueAnimator slideAnim;
    private float currentProgress = 0f; // 0 = hidden (-drawerWidthPx), 1 = open (0)
    private boolean draggingFromEdge = false;
    private boolean peeking = false;
    private Runnable peekRetractRunnable;
    private boolean closing = false;
    private boolean isInteractive = false;

    // Swipe-left-to-close state when drawer is open
    private boolean closeDragTracking = false;
    private boolean closeDragActive = false;
    private float closeDragX0 = 0f;
    private float closeDragY0 = 0f;
    private float closeDragPrevX = 0f;
    private float closeDragVx = 0f;
    private long closeDragPrevMs = 0L;

    private int focusIndex = 0;
    private int qmKeyA = KeyEvent.KEYCODE_BUTTON_SELECT;
    private int qmKeyB = KeyEvent.KEYCODE_BUTTON_START;
    private boolean qmDownA = false;
    private boolean qmDownB = false;
    private boolean stickMovedVert = false;
    private boolean stickMovedHoriz = false;
    private boolean telemetryRunning = false;
    private boolean scrollRestored = false;

    private final Runnable telemetryTick = new Runnable() {
        @Override
        public void run() {
            if (!telemetryRunning || dialog == null || !dialog.isShowing()) return;
            updateTelemetryText();
            handler.postDelayed(this, 1000L);
        }
    };

    private static final class RowItem {
        final String labelEn;
        final String labelEs;
        final String[] values;
        final String[] labelsEn;
        final String[] labelsEs;
        final OnPick listener;
        final boolean isFooter;
        final boolean isPrimaryBtn;
        final Runnable onAction;
        int selected = 0;
        boolean enabled = true;
        LinearLayout container;
        TextView titleView;
        final List<TextView> pillViews = new ArrayList<>();

        RowItem(String labelEn, String labelEs, String[] values, String[] labelsEn, String[] labelsEs,
                int selected, boolean enabled, OnPick listener) {
            this.labelEn = labelEn;
            this.labelEs = labelEs;
            this.values = values;
            this.labelsEn = labelsEn;
            this.labelsEs = labelsEs;
            this.selected = Math.max(0, Math.min(selected, values.length - 1));
            this.enabled = enabled;
            this.listener = listener;
            this.isFooter = false;
            this.isPrimaryBtn = false;
            this.onAction = null;
        }

        RowItem(TextView btnView, boolean primary, Runnable onAction) {
            this.labelEn = "";
            this.labelEs = "";
            this.values = new String[0];
            this.labelsEn = new String[0];
            this.labelsEs = new String[0];
            this.listener = null;
            this.isFooter = true;
            this.isPrimaryBtn = primary;
            this.onAction = onAction;
            this.titleView = btnView;
        }
    }

    private interface OnPick {
        void onPick(int index, String value);
    }

    // ---- Static entry points called from native UI thread (platform_android.cpp) ----

    public static void installEdgeExclusion(final Activity act) {
        if (act == null || act.isFinishing() || Build.VERSION.SDK_INT < 29) return;
        final Window w = act.getWindow();
        if (w == null) return;
        final View decor = w.getDecorView();
        if (decor == null) return;
        if (sExcludedDecor.get() != decor) {
            sExcludedDecor = new WeakReference<>(decor);
            decor.addOnLayoutChangeListener(new View.OnLayoutChangeListener() {
                @Override
                public void onLayoutChange(View v, int l, int t, int r, int b,
                                           int ol, int ot, int or, int ob) {
                    applyEdgeExclusionToView(v);
                }
            });
        }
        applyEdgeExclusionToView(decor);
    }

    private static void applyEdgeExclusionToView(View view) {
        if (view == null || Build.VERSION.SDK_INT < 29) return;
        final int h = view.getHeight();
        if (h <= 0) return;
        final int width = P5Theme.dpx(view.getContext(), 48f);
        final int band = Math.min(h, P5Theme.dpx(view.getContext(), 200f));
        final int top = Math.max(0, (h - band) / 2);
        try {
            view.setSystemGestureExclusionRects(
                    Collections.singletonList(new Rect(0, top, width, top + band)));
        } catch (Throwable t) {
            Log.e("P5R-QM", "setSystemGestureExclusionRects failed", t);
        }
    }

    static void applyImmersive(Window w) {
        if (w == null) return;
        try {
            w.addFlags(WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS);
            w.setStatusBarColor(Color.TRANSPARENT);
            w.setNavigationBarColor(Color.TRANSPARENT);
            if (Build.VERSION.SDK_INT >= 29) {
                w.setNavigationBarContrastEnforced(false);
                w.setStatusBarContrastEnforced(false);
            }
        } catch (Throwable ignored) {
        }
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                w.setDecorFitsSystemWindows(false);
                WindowInsetsController ctl = w.getInsetsController();
                if (ctl != null) {
                    ctl.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                    ctl.hide(WindowInsets.Type.systemBars());
                }
                return;
            } catch (Throwable ignored) {
            }
        }
        try {
            View decor = w.getDecorView();
            if (decor != null) {
                decor.setSystemUiVisibility(0x1706);
            }
        } catch (Throwable ignored) {
        }
    }

    public static void toggle(final Activity act, final String dataRoot) {
        if (act == null || act.isFinishing()) return;
        final long now = System.currentTimeMillis();
        if (now - sLastToggleMs < 220L) return;
        sLastToggleMs = now;
        act.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (sConfirmDialog != null && sConfirmDialog.isShowing()) {
                    try {
                        sConfirmDialog.dismiss();
                    } catch (Throwable ignored) {
                    }
                    sConfirmDialog = null;
                    return;
                }
                if (sActive != null && sActive.dialog != null && sActive.dialog.isShowing()) {
                    sActive.animateClosed();
                    return;
                }
                try {
                    QuickMenuOverlay ov = new QuickMenuOverlay(act, dataRoot);
                    ov.showAnimatedOpen();
                } catch (Throwable t) {
                    Log.e("P5R-QM", "show failed", t);
                }
            }
        });
    }

    public static void maybeShowFirstRunPeek(final Activity act, final String dataRoot) {
        if (act == null || act.isFinishing()) return;
        final SharedPreferences prefs = act.getSharedPreferences("p5r_quickmenu", Context.MODE_PRIVATE);
        if (prefs.getBoolean("qm_edge_peek_shown_v2", false)) return;
        prefs.edit().putBoolean("qm_edge_peek_shown_v2", true).apply();
        new Handler(Looper.getMainLooper()).postDelayed(new Runnable() {
            @Override
            public void run() {
                if (act.isFinishing() || sActive != null) return;
                if (sConfirmDialog != null && sConfirmDialog.isShowing()) return;
                try {
                    QuickMenuOverlay ov = new QuickMenuOverlay(act, dataRoot);
                    ov.playEdgePeek();
                } catch (Throwable t) {
                    Log.e("P5R-QM", "first-run edge peek failed", t);
                }
            }
        }, 900L);
    }

    public static void onEdgeDrag(final Activity act, final String dataRoot, final float xPx) {
        if (act == null || act.isFinishing()) return;
        if (sConfirmDialog != null && sConfirmDialog.isShowing()) return;
        if (sActive == null || sActive.dialog == null || !sActive.dialog.isShowing()) {
            try {
                QuickMenuOverlay ov = new QuickMenuOverlay(act, dataRoot);
                ov.showForDrag(xPx);
            } catch (Throwable t) {
                Log.e("P5R-QM", "showForDrag failed", t);
            }
            return;
        }
        if (sActive.peeking) {
            if (sActive.peekRetractRunnable != null) {
                sActive.handler.removeCallbacks(sActive.peekRetractRunnable);
                sActive.peekRetractRunnable = null;
            }
            sActive.cancelSlideAnim();
            sActive.peeking = false;
            sActive.closing = false;
            sActive.draggingFromEdge = true;
            sActive.updateDragX(xPx);
            return;
        }
        if (sActive.draggingFromEdge) {
            sActive.updateDragX(xPx);
        }
    }

    public static void onEdgeRelease(final Activity act, final float xPx, final float vxPxPerSec) {
        if (act == null || sActive == null) return;
        if (sActive.draggingFromEdge) {
            sActive.finishEdgeDrag(xPx, vxPxPerSec);
        }
    }

    // ---- Instance lifecycle ----

    private QuickMenuOverlay(Activity act, String dataRoot) {
        this.activity = act;
        P5Theme.initFonts(act);
        this.tearWidthPx = P5Theme.dpx(act, DRAWER_TEAR_DP);
        this.drawerWidthPx = P5Theme.dpx(act, DRAWER_CONTENT_DP) + this.tearWidthPx;
        File root = (dataRoot != null && !dataRoot.isEmpty()) ? new File(dataRoot) : act.getExternalFilesDir(null);
        this.configFile = new File(root, "config.txt");
        loadConfig();
        refreshQmShortcut();
        String lang = config.get("language");
        if (lang != null && lang.toLowerCase(Locale.ROOT).startsWith("es")) {
            this.spanish = true;
        } else if (lang != null && lang.toLowerCase(Locale.ROOT).startsWith("en")) {
            this.spanish = false;
        } else {
            this.spanish = Locale.getDefault().getLanguage().toLowerCase(Locale.ROOT).startsWith("es");
        }
    }

    private String t(String es, String en) {
        return spanish ? es : en;
    }

    private int dp(float v) {
        return P5Theme.dpx(activity, v);
    }

    private float dpf(float v) {
        return P5Theme.dp(activity, v);
    }

    private static BitmapShader ensureHalftoneShader() {
        if (sHalftoneShader != null) return sHalftoneShader;
        final int size = 12;
        Bitmap bm = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888);
        Canvas cv = new Canvas(bm);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setColor(Color.WHITE);
        cv.drawCircle(3f, 3f, 1.45f, p);
        cv.drawCircle(9f, 9f, 1.45f, p);
        sHalftoneShader = new BitmapShader(bm, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT);
        return sHalftoneShader;
    }

    private static BitmapShader ensureRedHalftoneShader() {
        if (sRedHalftoneShader != null) return sRedHalftoneShader;
        final int size = 10;
        Bitmap bm = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888);
        Canvas cv = new Canvas(bm);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setColor(Color.argb(105, 60, 0, 8));
        cv.drawCircle(2.5f, 2.5f, 1.65f, p);
        cv.drawCircle(7.5f, 7.5f, 1.65f, p);
        sRedHalftoneShader = new BitmapShader(bm, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT);
        return sRedHalftoneShader;
    }

    private void loadConfig() {
        config.clear();
        if (!configFile.canRead()) return;
        BufferedReader br = null;
        try {
            br = new BufferedReader(new InputStreamReader(new FileInputStream(configFile), StandardCharsets.UTF_8));
            String line;
            while ((line = br.readLine()) != null) {
                String trimmed = line.trim();
                if (trimmed.isEmpty() || trimmed.startsWith("#")) continue;
                int eq = trimmed.indexOf('=');
                if (eq > 0) {
                    config.put(trimmed.substring(0, eq).trim(), trimmed.substring(eq + 1));
                }
            }
        } catch (Throwable ignored) {
        } finally {
            if (br != null) {
                try {
                    br.close();
                } catch (Throwable ignored) {
                }
            }
        }
    }

    private void persistKeys(Map<String, String> updates) {
        for (Map.Entry<String, String> e : updates.entrySet()) {
            config.put(e.getKey(), e.getValue());
        }
        List<String> lines = new ArrayList<>();
        Map<String, Boolean> written = new LinkedHashMap<>();
        if (configFile.canRead()) {
            BufferedReader br = null;
            try {
                br = new BufferedReader(new InputStreamReader(new FileInputStream(configFile), StandardCharsets.UTF_8));
                String line;
                while ((line = br.readLine()) != null) {
                    int eq = line.indexOf('=');
                    if (eq > 0) {
                        String k = line.substring(0, eq).trim();
                        if (updates.containsKey(k)) {
                            lines.add(k + "=" + updates.get(k));
                            written.put(k, Boolean.TRUE);
                            continue;
                        }
                    }
                    lines.add(line);
                }
            } catch (Throwable ignored) {
            } finally {
                if (br != null) {
                    try {
                        br.close();
                    } catch (Throwable ignored) {
                    }
                }
            }
        }
        for (Map.Entry<String, String> e : updates.entrySet()) {
            if (!written.containsKey(e.getKey())) {
                lines.add(e.getKey() + "=" + e.getValue());
            }
        }
        OutputStreamWriter ow = null;
        try {
            File parent = configFile.getParentFile();
            if (parent != null && !parent.exists()) parent.mkdirs();
            ow = new OutputStreamWriter(new FileOutputStream(configFile, false), StandardCharsets.UTF_8);
            for (String ln : lines) {
                ow.write(ln);
                ow.write('\n');
            }
            ow.flush();
        } catch (Throwable ignored) {
        } finally {
            if (ow != null) {
                try {
                    ow.close();
                } catch (Throwable ignored) {
                }
            }
        }
    }

    private void applySingle(String key, String value) {
        Map<String, String> m = new LinkedHashMap<>();
        m.put(key, value);
        persistKeys(m);
        try {
            nativeApplySetting(key, value);
        } catch (Throwable t) {
            Log.e("P5R-QM", "nativeApplySetting failed for " + key + "=" + value, t);
        }
    }

    private void applyMulti(String k1, String v1, String k2, String v2) {
        Map<String, String> m = new LinkedHashMap<>();
        m.put(k1, v1);
        m.put(k2, v2);
        applyMap(m);
    }

    private void applyMap(Map<String, String> m) {
        persistKeys(m);
        for (Map.Entry<String, String> e : m.entrySet()) {
            try {
                nativeApplySetting(e.getKey(), e.getValue());
            } catch (Throwable t) {
                Log.e("P5R-QM", "nativeApplySetting failed for " + e.getKey() + "=" + e.getValue(), t);
            }
        }
    }

    private int indexOf(String[] vals, String target, int defIdx) {
        if (target == null) return defIdx;
        for (int i = 0; i < vals.length; i++) {
            if (vals[i].equals(target)) return i;
        }
        return defIdx;
    }

    private void buildDialog() {
        dialog = new Dialog(activity) {
            @Override
            public boolean dispatchKeyEvent(KeyEvent event) {
                if (!isInteractive) return false;
                if (handleKey(event)) return true;
                return super.dispatchKeyEvent(event);
            }

            @Override
            public boolean dispatchGenericMotionEvent(MotionEvent event) {
                if (!isInteractive) return false;
                if (handleMotion(event)) return true;
                return super.dispatchGenericMotionEvent(event);
            }

            @Override
            public boolean dispatchTouchEvent(MotionEvent event) {
                if (isInteractive && !closing && handleSwipeToClose(event)) return true;
                return super.dispatchTouchEvent(event);
            }

            @Override
            public void onWindowFocusChanged(boolean hasFocus) {
                super.onWindowFocusChanged(hasFocus);
                if (hasFocus) applyImmersive(getWindow());
            }
        };
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE);
        dialog.setCancelable(true);
        dialog.setCanceledOnTouchOutside(true);

        scrim = new FrameLayout(activity);
        scrim.setBackgroundColor(Color.argb(0, 6, 6, 10));
        scrim.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (isInteractive && !closing) animateClosed();
            }
        });

        // Cohesive P5R Calling-Card / torn-zine drawer backdrop (chaotic jagged tear + halftone grain)
        drawer = new P5DrawerBackdrop(activity, tearWidthPx);
        drawer.setClickable(true);

        final LinearLayout body = new LinearLayout(activity);
        body.setOrientation(LinearLayout.VERTICAL);
        body.setPadding(dp(16), dp(14), dp(12) + tearWidthPx, dp(12));

        // Header (NO red square next to QUICK MENU; cut-paper ribbon + mono telemetry badge)
        LinearLayout header = new LinearLayout(activity);
        header.setOrientation(LinearLayout.VERTICAL);
        LinearLayout titleLine = new LinearLayout(activity);
        titleLine.setOrientation(LinearLayout.HORIZONTAL);
        titleLine.setGravity(Gravity.CENTER_VERTICAL);

        P5HeaderRibbon ribbon = new P5HeaderRibbon(activity, t("MENÚ RÁPIDO", "QUICK MENU"));
        titleLine.addView(ribbon, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, dp(30)));

        View spacer = new View(activity);
        titleLine.addView(spacer, new LinearLayout.LayoutParams(0, 1, 1f));

        telemetryView = new TextView(activity);
        telemetryView.setTextColor(P5Theme.PAPER_WHITE);
        telemetryView.setTextSize(9.5f);
        telemetryView.setTypeface(P5Theme.monoBold());
        telemetryView.setSingleLine(true);
        telemetryView.setPadding(dp(7), dp(3), dp(7), dp(3));
        GradientDrawable telBg = new GradientDrawable();
        telBg.setColor(Color.argb(210, 20, 20, 28));
        telBg.setCornerRadius(dp(4));
        telBg.setStroke(dp(1), Color.rgb(66, 66, 78));
        telemetryView.setBackground(telBg);
        titleLine.addView(telemetryView);
        header.addView(titleLine);

        P5SlashDivider hDiv = new P5SlashDivider(activity);
        LinearLayout.LayoutParams hDivLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(10));
        hDivLp.topMargin = dp(6);
        header.addView(hDiv, hDivLp);

        // Sticky top action bar (pinned above scroll list, completely separate from bottom EXIT TO LAUNCHER)
        LinearLayout quickBar = new LinearLayout(activity);
        quickBar.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams qbLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(34));
        qbLp.topMargin = dp(4);
        qbLp.bottomMargin = dp(4);

        final Runnable takeShotAction = new Runnable() {
            @Override
            public void run() {
                dismissImmediate();
                try {
                    nativeTakeScreenshot();
                } catch (Throwable t) {
                    Log.e("P5R-QM", "nativeTakeScreenshot failed", t);
                }
            }
        };
        TextView shotBtn = makeFooterButton(t("CAPTURA", "SCREENSHOT"), true);
        shotBtn.setTextSize(11f);
        shotBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (!isInteractive || closing) return;
                takeShotAction.run();
            }
        });
        LinearLayout.LayoutParams sbLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f);
        sbLp.rightMargin = dp(5);
        quickBar.addView(shotBtn, sbLp);
        focusItems.add(new RowItem(shotBtn, true, takeShotAction));

        final Runnable remapAction = new Runnable() {
            @Override
            public void run() {
                GamepadRemapper.show(activity, config, spanish, true, new GamepadRemapper.Callback() {
                    @Override
                    public void onApply(Map<String, String> updates) {
                        applyMap(updates);
                        refreshQmShortcut();
                    }
                });
            }
        };
        TextView remapBtn = makeFooterButton(t("REMAPEAR", "REMAP PAD"), false);
        remapBtn.setTextSize(11f);
        remapBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (!isInteractive || closing) return;
                remapAction.run();
            }
        });
        LinearLayout.LayoutParams rbLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f);
        rbLp.leftMargin = dp(5);
        quickBar.addView(remapBtn, rbLp);
        focusItems.add(new RowItem(remapBtn, false, remapAction));

        header.addView(quickBar, qbLp);
        body.addView(header);

        // Single scrollable page
        scrollView = new ScrollView(activity);
        scrollView.setOverScrollMode(View.OVER_SCROLL_NEVER);
        scrollView.setVerticalScrollBarEnabled(false);
        scrollView.setVerticalFadingEdgeEnabled(true);
        scrollView.setFadingEdgeLength(dp(10));

        LinearLayout list = new LinearLayout(activity);
        list.setOrientation(LinearLayout.VERTICAL);
        list.setPadding(0, dp(2), 0, dp(8));

        // ---- CONTROLS ----
        addSectionHeader(list, t("CONTROLES", "CONTROLS"));

        String touchShow = config.get("NX_TOUCH_SHOW");
        String touchHide = config.get("NX_TOUCH_HIDE");
        int touchIdx = "0".equals(touchShow) ? 2 : ("1".equals(touchHide) ? 1 : 0);
        addOptionRow(list, "On-Screen Controls", "Controles táctiles",
                new String[] {"on", "hide", "off"},
                new String[] {"SHOWN", "INVIS", "OFF"},
                new String[] {"VISIBLE", "INVIS", "NO"},
                touchIdx, true, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        if (idx == 0) applyMulti("NX_TOUCH_SHOW", "1", "NX_TOUCH_HIDE", "0");
                        else if (idx == 1) applyMulti("NX_TOUCH_SHOW", "1", "NX_TOUCH_HIDE", "1");
                        else applyMulti("NX_TOUCH_SHOW", "0", "NX_TOUCH_HIDE", "0");
                        boolean touchOn = (idx != 2);
                        setRowEnabled(opacityRow, touchOn);
                        setRowEnabled(hapticsRow, touchOn);
                    }
                });

        boolean touchEnabled = (touchIdx != 2);
        opacityRow = addOptionRow(list, "Button Opacity", "Opacidad",
                new String[] {"50", "85", "100"},
                new String[] {"50%", "85%", "100%"},
                new String[] {"50%", "85%", "100%"},
                indexOf(new String[] {"50", "85", "100"}, config.get("NX_TOUCH_OPACITY"), 1),
                touchEnabled, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        applySingle("NX_TOUCH_OPACITY", val);
                    }
                });

        hapticsRow = addOptionRow(list, "Touch Haptics", "Hápticos táctiles",
                new String[] {"0", "1", "2"},
                new String[] {"OFF", "LIGHT", "STRONG"},
                new String[] {"NO", "SUAVE", "FUERTE"},
                indexOf(new String[] {"0", "1", "2"}, config.get("NX_TOUCH_HAPTICS"), 0),
                touchEnabled, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        applySingle("NX_TOUCH_HAPTICS", val);
                    }
                });

        String gyroVal = config.get("NX_GYRO");
        int gyroIdx = indexOf(new String[] {"0", "1", "2"}, gyroVal, 0);
        addOptionRow(list, "Darts Motion", "Movimiento (Dardos)",
                new String[] {"0", "1", "2"},
                new String[] {"STICK", "GYRO", "BOTH"},
                new String[] {"PALANCA", "GIRO", "AMBOS"},
                gyroIdx, true, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        applySingle("NX_GYRO", val);
                        setRowEnabled(gyroSensRow, idx != 0);
                    }
                });

        gyroSensRow = addOptionRow(list, "Gyro Sensitivity", "Sensibilidad giroscopio",
                new String[] {"50", "100", "150"},
                new String[] {"LOW", "MED", "HIGH"},
                new String[] {"BAJA", "MEDIA", "ALTA"},
                indexOf(new String[] {"50", "100", "150"}, config.get("NX_GYRO_SENS"), 1),
                gyroIdx != 0, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        applySingle("NX_GYRO_SENS", val);
                    }
                });

        addOptionRow(list, "Game Vibration", "Vibración",
                new String[] {"0", "50", "100"},
                new String[] {"OFF", "50%", "100%"},
                new String[] {"NO", "50%", "100%"},
                indexOf(new String[] {"0", "50", "100"}, config.get("NX_VIBRATION"), 0),
                true, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        applySingle("NX_VIBRATION", val);
                    }
                });

        addOptionRow(list, "Gamepad Layout", "Orden de botones",
                new String[] {"0", "1"},
                new String[] {"NINTENDO", "XBOX"},
                new String[] {"NINTENDO", "XBOX"},
                indexOf(new String[] {"0", "1"}, config.get("NX_GAMEPAD_LAYOUT"), 0),
                true, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        applySingle("NX_GAMEPAD_LAYOUT", val);
                    }
                });

        // ---- DISPLAY ----
        addSectionHeader(list, t("PANTALLA", "DISPLAY"));

        String fpsMode = config.get("NX_FPS_MODE");
        if (fpsMode == null && "1".equals(config.get("NX_SHOW_FPS"))) fpsMode = "simple";
        addOptionRow(list, "Perf Overlay", "Overlay FPS",
                new String[] {"off", "simple", "compact", "full"},
                new String[] {"OFF", "FPS", "COMP", "FULL"},
                new String[] {"NO", "FPS", "COMP", "TODO"},
                indexOf(new String[] {"off", "simple", "compact", "full"}, fpsMode, 0),
                true, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        applySingle("NX_FPS_MODE", val);
                    }
                });

        String sharpMode = config.get("SHARPEN_MODE");
        if (sharpMode == null) {
            if ("1".equals(config.get("NX_SGSR"))) sharpMode = "sgsr";
            else if ("1".equals(config.get("NX_FSR"))) sharpMode = "fsr";
            else if ("1".equals(config.get("NX_CAS"))) sharpMode = "cas";
            else sharpMode = "off";
        }
        addOptionRow(list, "Upscale / Sharpen", "Reescalado / Nitidez",
                new String[] {"off", "cas", "fsr", "sgsr"},
                new String[] {"OFF", "CAS", "FSR", "SGSR"},
                new String[] {"NO", "CAS", "FSR", "SGSR"},
                indexOf(new String[] {"off", "cas", "fsr", "sgsr"}, sharpMode, 0),
                true, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        Map<String, String> m = new LinkedHashMap<>();
                        m.put("SHARPEN_MODE", val);
                        m.put("NX_SGSR", "sgsr".equals(val) ? "1" : "0");
                        m.put("NX_FSR", "fsr".equals(val) ? "1" : "0");
                        m.put("NX_CAS", "cas".equals(val) ? "1" : "0");
                        applyMap(m);
                    }
                });

        addOptionRow(list, "Sharpen Strength", "Intensidad nitidez",
                new String[] {"subtle", "med", "strong"},
                new String[] {"LOW", "MED", "HIGH"},
                new String[] {"SUAVE", "MED", "ALTA"},
                indexOf(new String[] {"subtle", "med", "strong"}, config.get("SHARPEN_STRENGTH"), 1),
                true, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        Map<String, String> m = new LinkedHashMap<>();
                        m.put("SHARPEN_STRENGTH", val);
                        if ("subtle".equals(val)) {
                            m.put("NX_CAS_STRENGTH", "0.42");
                            m.put("NX_FSR_SHARP", "0.60");
                            m.put("NX_SGSR_SHARP", "0.50");
                        } else if ("strong".equals(val)) {
                            m.put("NX_CAS_STRENGTH", "1.00");
                            m.put("NX_FSR_SHARP", "0.00");
                            m.put("NX_SGSR_SHARP", "1.45");
                        } else {
                            m.put("NX_CAS_STRENGTH", "0.72");
                            m.put("NX_FSR_SHARP", "0.25");
                            m.put("NX_SGSR_SHARP", "0.95");
                        }
                        applyMap(m);
                    }
                });

        String cpRaw = config.get("NX_COLOR_PROFILE");
        if ("1".equals(cpRaw) || "vivid".equals(cpRaw) || "pop".equals(cpRaw)) cpRaw = "2";
        else if ("5".equals(cpRaw) || "cinema".equals(cpRaw) || "film35".equals(cpRaw) || "film".equals(cpRaw)) cpRaw = "10";
        else if ("warm".equals(cpRaw) || "golden".equals(cpRaw) || "p4g".equals(cpRaw)) cpRaw = "4";
        else if ("default".equals(cpRaw)) cpRaw = "0";
        else if ("oled".equals(cpRaw)) cpRaw = "3";
        else if ("natural".equals(cpRaw)) cpRaw = "6";
        else if ("noir".equals(cpRaw)) cpRaw = "7";
        else if ("p3r".equals(cpRaw) || "reload".equals(cpRaw)) cpRaw = "8";
        else if ("shinkai".equals(cpRaw)) cpRaw = "9";
        else if ("neon".equals(cpRaw)) cpRaw = "11";
        else if ("duotone".equals(cpRaw)) cpRaw = "12";
        else if ("trinitron".equals(cpRaw) || "trini".equals(cpRaw) || "crt".equals(cpRaw)) cpRaw = "13";
        String[] cpValues = new String[] {"0", "3", "6", "2", "4", "8", "9", "11", "10", "7", "12", "13"};
        addOptionGridRow(list, "Color Profile", "Perfil de color", 4,
                cpValues,
                new String[] {"STD", "OLED", "NAT", "POP",
                        "P4G", "P3R", "SHINKAI", "NEON",
                        "FILM 35", "NOIR", "DUOTONE", "TRINI"},
                new String[] {"NORM", "OLED", "NAT", "POP",
                        "P4G", "P3R", "SHINKAI", "NEON",
                        "FILM 35", "NOIR", "DUOTONE", "TRINI"},
                indexOf(cpValues, cpRaw, 0),
                true, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        applySingle("NX_COLOR_PROFILE", val);
                    }
                });

        boolean uwOn = "1".equals(config.get("NX_ULTRAWIDE"));
        addOptionRow(list, "Aspect / Stretch", "Aspecto",
                new String[] {"0", "1"},
                new String[] {"16:9", "FULL"},
                new String[] {"16:9", "LLENO"},
                uwOn ? 0 : indexOf(new String[] {"0", "1"}, config.get("NX_STRETCH"), 0),
                !uwOn, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        applySingle("NX_STRETCH", val);
                    }
                });

        addOptionRow(list, "Achievement Popups", "Avisos de logros",
                new String[] {"0", "1"},
                new String[] {"OFF", "ON"},
                new String[] {"NO", "SÍ"},
                indexOf(new String[] {"0", "1"}, config.get("NX_ACHIEVEMENT_TOAST"), 1),
                true, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        applySingle("NX_ACHIEVEMENT_TOAST", val);
                    }
                });

        addOptionRow(list, "Screenshot HUD", "HUD en capturas",
                new String[] {"0", "1"},
                new String[] {"SHOW", "HIDE"},
                new String[] {"VER", "OCULTAR"},
                indexOf(new String[] {"0", "1"}, config.get("NX_SCREENSHOT_NO_HUD"), 0),
                true, new OnPick() {
                    @Override
                    public void onPick(int idx, String val) {
                        applySingle("NX_SCREENSHOT_NO_HUD", val);
                    }
                });

        scrollView.addView(list);
        scrollRestored = (sSavedScrollY <= 0);
        scrollView.getViewTreeObserver().addOnScrollChangedListener(
                new ViewTreeObserver.OnScrollChangedListener() {
                    @Override
                    public void onScrollChanged() {
                        if (scrollRestored && scrollView != null && dialog != null && dialog.isShowing()) {
                            sSavedScrollY = scrollView.getScrollY();
                        }
                    }
                });
        if (sSavedScrollY > 0) {
            final int restoreY = sSavedScrollY;
            scrollView.post(new Runnable() {
                @Override
                public void run() {
                    if (scrollView != null) {
                        scrollView.scrollTo(0, restoreY);
                    }
                    scrollRestored = true;
                }
            });
        }
        body.addView(scrollView, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        // Pinned footer: single full-width EXIT TO LAUNCHER (RESUME removed as redundant)
        P5SlashDivider fDiv = new P5SlashDivider(activity);
        LinearLayout.LayoutParams fDivLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(8));
        fDivLp.bottomMargin = dp(8);
        body.addView(fDiv, fDivLp);

        final Runnable exitAction = new Runnable() {
            @Override
            public void run() {
                showExitConfirm();
            }
        };
        TextView exitBtn = makeFooterButton(t("SALIR AL LANZADOR", "EXIT TO LAUNCHER"), false);
        exitBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                exitAction.run();
            }
        });
        body.addView(exitBtn, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(40)));
        focusItems.add(new RowItem(exitBtn, false, exitAction));

        drawer.addView(body, new FrameLayout.LayoutParams(
                drawerWidthPx, ViewGroup.LayoutParams.MATCH_PARENT));

        FrameLayout.LayoutParams dLp = new FrameLayout.LayoutParams(
                drawerWidthPx, ViewGroup.LayoutParams.MATCH_PARENT, Gravity.START);
        scrim.addView(drawer, dLp);

        if (Build.VERSION.SDK_INT >= 28) {
            scrim.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
                @Override
                public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
                    int leftPad = dp(16);
                    int topPad = dp(14);
                    int botPad = dp(12);
                    if (insets.getDisplayCutout() != null) {
                        leftPad += insets.getDisplayCutout().getSafeInsetLeft();
                        topPad = Math.max(topPad, insets.getDisplayCutout().getSafeInsetTop() + dp(4));
                        botPad = Math.max(botPad, insets.getDisplayCutout().getSafeInsetBottom() + dp(4));
                    }
                    body.setPadding(leftPad, topPad, dp(12) + tearWidthPx, botPad);
                    return insets;
                }
            });
        }

        dialog.setContentView(scrim);
        Window w = dialog.getWindow();
        if (w != null) {
            w.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            w.clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
            w.setLayout(WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT);
            w.setFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN, WindowManager.LayoutParams.FLAG_FULLSCREEN);
            w.setWindowAnimations(0);
            if (Build.VERSION.SDK_INT >= 28) {
                WindowManager.LayoutParams attr = w.getAttributes();
                attr.layoutInDisplayCutoutMode =
                        WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
                w.setAttributes(attr);
            }
        }

        dialog.setOnDismissListener(new DialogInterface.OnDismissListener() {
            @Override
            public void onDismiss(DialogInterface d) {
                if (peekRetractRunnable != null) {
                    handler.removeCallbacks(peekRetractRunnable);
                    peekRetractRunnable = null;
                }
                if (!peeking && scrollRestored && scrollView != null) {
                    sSavedScrollY = scrollView.getScrollY();
                }
                peeking = false;
                cancelSlideAnim();
                telemetryRunning = false;
                handler.removeCallbacks(telemetryTick);
                if (sDialog == dialog) sDialog = null;
                if (sActive == QuickMenuOverlay.this) sActive = null;
                try {
                    nativeOnClosed();
                } catch (Throwable t) {
                    Log.e("P5R-QM", "nativeOnClosed failed", t);
                }
            }
        });

        sDialog = dialog;
        sActive = this;
        focusIndex = 0;
        refreshFocusVisuals(false);
    }

    private void showForDrag(float xPx) {
        buildDialog();
        draggingFromEdge = true;
        isInteractive = false;
        closing = false;
        Window w = dialog.getWindow();
        if (w != null) {
            w.addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                    | WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE);
            applyImmersive(w);
        }
        setProgress(clampProgress(xPx / drawerWidthPx));
        dialog.show();
        if (w != null) {
            applyImmersive(w);
            applyEdgeExclusionToView(w.getDecorView());
        }
        updateTelemetryText();
    }

    private void updateDragX(float xPx) {
        cancelSlideAnim();
        setProgress(clampProgress(xPx / drawerWidthPx));
    }

    private void finishEdgeDrag(float xPx, float vxPxPerSec) {
        draggingFromEdge = false;
        float progress = clampProgress(xPx / drawerWidthPx);
        setProgress(progress);
        boolean shouldOpen = (progress >= 0.35f) || (vxPxPerSec >= dpf(520f));
        if (shouldOpen) {
            animateToProgress(1f, OPEN_ANIM_MS, new Runnable() {
                @Override
                public void run() {
                    becomeInteractive();
                }
            });
        } else {
            animateClosed();
        }
    }

    private void showAnimatedOpen() {
        buildDialog();
        draggingFromEdge = false;
        isInteractive = false;
        closing = false;
        Window w = dialog.getWindow();
        if (w != null) {
            w.addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            applyImmersive(w);
        }
        setProgress(0f);
        dialog.show();
        if (w != null) {
            applyImmersive(w);
            applyEdgeExclusionToView(w.getDecorView());
        }
        becomeInteractive();
        animateToProgress(1f, OPEN_ANIM_MS, null);
    }

    private void becomeInteractive() {
        if (dialog == null || !dialog.isShowing() || closing) return;
        isInteractive = true;
        Window w = dialog.getWindow();
        if (w != null) {
            w.clearFlags(WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE
                    | WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            applyImmersive(w);
        }
        if (!telemetryRunning) {
            telemetryRunning = true;
            updateTelemetryText();
            handler.postDelayed(telemetryTick, 1000L);
        }
    }

    private void animateClosed() {
        if (dialog == null || !dialog.isShowing() || closing) return;
        if (scrollRestored && scrollView != null) sSavedScrollY = scrollView.getScrollY();
        closing = true;
        isInteractive = false;
        draggingFromEdge = false;
        telemetryRunning = false;
        handler.removeCallbacks(telemetryTick);
        if (sConfirmDialog != null && sConfirmDialog.isShowing()) {
            try {
                sConfirmDialog.dismiss();
            } catch (Throwable ignored) {
            }
            sConfirmDialog = null;
        }
        animateToProgress(0f, CLOSE_ANIM_MS, new Runnable() {
            @Override
            public void run() {
                dismissImmediate();
            }
        });
    }

    private void setProgress(float p) {
        currentProgress = clampProgress(p);
        if (drawer != null) {
            drawer.setTranslationX((currentProgress - 1f) * drawerWidthPx);
        }
        if (scrim != null) {
            scrim.setBackgroundColor(Color.argb(Math.round(SCRIM_MAX_ALPHA * currentProgress), 6, 6, 10));
        }
    }

    private float clampProgress(float p) {
        if (p < 0f) return 0f;
        if (p > 1f) return 1f;
        return p;
    }

    private void cancelSlideAnim() {
        if (slideAnim != null) {
            slideAnim.cancel();
            slideAnim = null;
        }
    }

    private void animateToProgress(float target, int durationMs, final Runnable onEnd) {
        cancelSlideAnim();
        final float start = currentProgress;
        if (Math.abs(target - start) < 0.005f) {
            setProgress(target);
            if (onEnd != null) onEnd.run();
            return;
        }
        int scaledMs = Math.max(60, Math.round(durationMs * Math.abs(target - start)));
        final ValueAnimator anim = ValueAnimator.ofFloat(start, target);
        anim.setDuration(scaledMs);
        anim.setInterpolator(new DecelerateInterpolator(1.6f));
        anim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() {
            @Override
            public void onAnimationUpdate(ValueAnimator a) {
                setProgress((Float) a.getAnimatedValue());
            }
        });
        anim.addListener(new AnimatorListenerAdapter() {
            private boolean cancelled = false;

            @Override
            public void onAnimationCancel(Animator animation) {
                cancelled = true;
            }

            @Override
            public void onAnimationEnd(Animator animation) {
                if (slideAnim == anim) slideAnim = null;
                if (!cancelled && onEnd != null) onEnd.run();
            }
        });
        slideAnim = anim;
        anim.start();
    }

    private boolean handleSwipeToClose(MotionEvent e) {
        final int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            if (e.getX() <= drawerWidthPx) {
                closeDragTracking = true;
                closeDragActive = false;
                closeDragX0 = closeDragPrevX = e.getX();
                closeDragY0 = e.getY();
                closeDragVx = 0f;
                closeDragPrevMs = e.getEventTime();
            } else {
                closeDragTracking = false;
            }
            return false;
        }
        if (!closeDragTracking) return false;
        if (action == MotionEvent.ACTION_MOVE) {
            final float ex = e.getX();
            final float ey = e.getY();
            final float dx = ex - closeDragX0;
            final float dy = ey - closeDragY0;
            if (!closeDragActive) {
                if (Math.abs(dy) > dpf(24f) && Math.abs(dy) > Math.abs(dx) * 1.15f) {
                    closeDragTracking = false;
                    return false;
                }
                if (dx < -dpf(16f) && Math.abs(dx) > Math.abs(dy) * 1.4f) {
                    closeDragActive = true;
                    closeDragPrevX = ex;
                    closeDragPrevMs = e.getEventTime();
                    closeDragVx = 0f;
                    MotionEvent cancel = MotionEvent.obtain(e);
                    cancel.setAction(MotionEvent.ACTION_CANCEL);
                    dialog.getWindow().superDispatchTouchEvent(cancel);
                    cancel.recycle();
                    setProgress(clampProgress(1f + dx / drawerWidthPx));
                    return true;
                }
                return false;
            } else {
                long dtMs = e.getEventTime() - closeDragPrevMs;
                if (dtMs > 0) {
                    float instVx = ((ex - closeDragPrevX) / dtMs) * 1000f;
                    closeDragVx = 0.65f * closeDragVx + 0.35f * instVx;
                }
                closeDragPrevX = ex;
                closeDragPrevMs = e.getEventTime();
                setProgress(clampProgress(1f + dx / drawerWidthPx));
                return true;
            }
        }
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
            final boolean wasActive = closeDragActive;
            final float vx = closeDragVx;
            closeDragTracking = false;
            closeDragActive = false;
            if (wasActive) {
                if (action == MotionEvent.ACTION_CANCEL || currentProgress < 0.70f || vx < -dpf(450f)) {
                    animateClosed();
                } else {
                    animateToProgress(1f, OPEN_ANIM_MS, null);
                }
                return true;
            }
        }
        return false;
    }

    private void updateTelemetryText() {
        if (telemetryView == null) return;
        try {
            String s = nativeGetTelemetry();
            if (s != null && !s.isEmpty()) {
                telemetryView.setText(s);
                telemetryView.setVisibility(View.VISIBLE);
            } else {
                telemetryView.setVisibility(View.GONE);
            }
        } catch (Throwable t) {
            Log.e("P5R-QM", "nativeGetTelemetry failed", t);
        }
    }

    private void addSectionHeader(LinearLayout parent, String text) {
        P5SectionTag tag = new P5SectionTag(activity, text);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(22));
        lp.topMargin = parent.getChildCount() == 0 ? dp(2) : dp(9);
        lp.bottomMargin = dp(4);
        parent.addView(tag, lp);
    }

    private RowItem addOptionRow(LinearLayout parent, String labelEn, String labelEs,
                                 final String[] values, String[] labelsEn, String[] labelsEs,
                                 int selected, boolean enabled, final OnPick onPick) {
        final RowItem item = new RowItem(labelEn, labelEs, values, labelsEn, labelsEs, selected, enabled, onPick);
        final int idxInList = focusItems.size();

        LinearLayout row = new LinearLayout(activity);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(6), dp(5), dp(4), dp(5));

        TextView title = new TextView(activity);
        title.setText(t(labelEs, labelEn));
        title.setTextColor(P5Theme.PAPER_WHITE);
        title.setTextSize(12f);
        title.setTypeface(P5Theme.bodyRegular(), Typeface.BOLD);
        title.setSingleLine(true);
        title.setEllipsize(TextUtils.TruncateAt.END);
        LinearLayout.LayoutParams tLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        tLp.rightMargin = dp(8);
        row.addView(title, tLp);

        LinearLayout pills = new LinearLayout(activity);
        pills.setOrientation(LinearLayout.HORIZONTAL);
        GradientDrawable trackBg = new GradientDrawable();
        trackBg.setColor(Color.rgb(23, 23, 31));
        trackBg.setCornerRadius(dp(6));
        pills.setBackground(trackBg);
        pills.setPadding(dp(2), dp(2), dp(2), dp(2));

        String[] shownLabels = spanish ? labelsEs : labelsEn;
        for (int i = 0; i < values.length; i++) {
            final int pickIdx = i;
            TextView pv = new TextView(activity);
            pv.setText(shownLabels[i]);
            pv.setTextSize(9.5f);
            pv.setTypeface(P5Theme.condensedBold(), Typeface.BOLD);
            pv.setGravity(Gravity.CENTER);
            pv.setSingleLine(true);
            pv.setPadding(dp(7), dp(6), dp(7), dp(6));
            pv.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    if (!item.enabled || !isInteractive) return;
                    focusIndex = idxInList;
                    setItemSelection(item, pickIdx, true);
                    refreshFocusVisuals(false);
                }
            });
            pills.addView(pv, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            item.pillViews.add(pv);
        }

        row.addView(pills);
        item.container = row;
        item.titleView = title;
        updateRowPills(item);
        row.setAlpha(enabled ? 1.0f : 0.36f);

        LinearLayout.LayoutParams rLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        rLp.bottomMargin = dp(2);
        parent.addView(row, rLp);
        focusItems.add(item);
        return item;
    }

    private RowItem addOptionGridRow(LinearLayout parent, String labelEn, String labelEs, int cols,
                                     final String[] values, String[] labelsEn, String[] labelsEs,
                                     int selected, boolean enabled, final OnPick onPick) {
        final RowItem item = new RowItem(labelEn, labelEs, values, labelsEn, labelsEs, selected, enabled, onPick);
        final int idxInList = focusItems.size();

        LinearLayout row = new LinearLayout(activity);
        row.setOrientation(LinearLayout.VERTICAL);
        row.setPadding(dp(6), dp(5), dp(4), dp(5));

        TextView title = new TextView(activity);
        title.setText(t(labelEs, labelEn));
        title.setTextColor(P5Theme.PAPER_WHITE);
        title.setTextSize(12f);
        title.setTypeface(P5Theme.bodyRegular(), Typeface.BOLD);
        title.setSingleLine(true);
        title.setEllipsize(TextUtils.TruncateAt.END);
        LinearLayout.LayoutParams tLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        tLp.bottomMargin = dp(4);
        row.addView(title, tLp);

        LinearLayout track = new LinearLayout(activity);
        track.setOrientation(LinearLayout.VERTICAL);
        GradientDrawable trackBg = new GradientDrawable();
        trackBg.setColor(Color.rgb(23, 23, 31));
        trackBg.setCornerRadius(dp(6));
        track.setBackground(trackBg);
        track.setPadding(dp(2), dp(2), dp(2), dp(2));

        String[] shownLabels = spanish ? labelsEs : labelsEn;
        int numRows = (values.length + cols - 1) / cols;
        for (int r = 0; r < numRows; r++) {
            LinearLayout gridRow = new LinearLayout(activity);
            gridRow.setOrientation(LinearLayout.HORIZONTAL);
            for (int c = 0; c < cols; c++) {
                int i = r * cols + c;
                if (i >= values.length) {
                    View spacer = new View(activity);
                    gridRow.addView(spacer, new LinearLayout.LayoutParams(0, dp(1), 1f));
                    continue;
                }
                final int pickIdx = i;
                TextView pv = new TextView(activity);
                pv.setText(shownLabels[i]);
                pv.setTextSize(9.5f);
                pv.setTypeface(P5Theme.condensedBold(), Typeface.BOLD);
                pv.setGravity(Gravity.CENTER);
                pv.setSingleLine(true);
                pv.setPadding(dp(4), dp(6), dp(4), dp(6));
                pv.setOnClickListener(new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        if (!item.enabled || !isInteractive) return;
                        focusIndex = idxInList;
                        setItemSelection(item, pickIdx, true);
                        refreshFocusVisuals(false);
                    }
                });
                gridRow.addView(pv, new LinearLayout.LayoutParams(
                        0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
                item.pillViews.add(pv);
            }
            LinearLayout.LayoutParams grLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            if (r > 0) grLp.topMargin = dp(2);
            track.addView(gridRow, grLp);
        }

        row.addView(track, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        item.container = row;
        item.titleView = title;
        updateRowPills(item);
        row.setAlpha(enabled ? 1.0f : 0.36f);

        LinearLayout.LayoutParams rLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        rLp.bottomMargin = dp(2);
        parent.addView(row, rLp);
        focusItems.add(item);
        return item;
    }

    private TextView makeFooterButton(String text, boolean primary) {
        TextView tv = new TextView(activity);
        tv.setText(text);
        tv.setGravity(Gravity.CENTER);
        tv.setTextSize(12f);
        tv.setTypeface(P5Theme.condensedBold(), Typeface.BOLD);
        tv.setLetterSpacing(0.08f);
        tv.setTextColor(P5Theme.PAPER_WHITE);
        tv.setSingleLine(true);
        GradientDrawable bg = new GradientDrawable();
        bg.setCornerRadius(dp(6));
        if (primary) {
            bg.setColor(P5Theme.P5_RED);
        } else {
            bg.setColor(Color.rgb(22, 22, 30));
            bg.setStroke(dp(1), Color.argb(180, 228, 0, 18));
        }
        tv.setBackground(bg);
        return tv;
    }

    private void setRowEnabled(RowItem item, boolean enabled) {
        if (item == null) return;
        item.enabled = enabled;
        if (item.container != null) item.container.setAlpha(enabled ? 1.0f : 0.36f);
    }

    private void setItemSelection(RowItem item, int idx, boolean notify) {
        if (item == null || idx < 0 || idx >= item.values.length) return;
        item.selected = idx;
        updateRowPills(item);
        if (notify && item.listener != null) item.listener.onPick(idx, item.values[idx]);
    }

    private void updateRowPills(RowItem item) {
        for (int i = 0; i < item.pillViews.size(); i++) {
            TextView pv = item.pillViews.get(i);
            boolean active = (i == item.selected);
            GradientDrawable bg = new GradientDrawable();
            bg.setCornerRadius(dp(4.5f));
            bg.setColor(active ? P5Theme.P5_RED : Color.TRANSPARENT);
            pv.setBackground(bg);
            pv.setTextColor(active ? P5Theme.PAPER_WHITE : P5Theme.MUTED_TEXT);
        }
    }

    private void refreshFocusVisuals(boolean showRing) {
        for (int i = 0; i < focusItems.size(); i++) {
            RowItem item = focusItems.get(i);
            boolean focused = showRing && (i == focusIndex);
            if (!item.isFooter && item.container != null) {
                GradientDrawable bg = new GradientDrawable();
                bg.setCornerRadius(dp(6));
                if (focused) {
                    bg.setColor(Color.argb(38, 255, 255, 255));
                    bg.setStroke(dp(1), Color.argb(190, 246, 245, 240));
                } else {
                    bg.setColor(Color.TRANSPARENT);
                }
                item.container.setBackground(bg);
                if (focused && scrollView != null) {
                    final View target = item.container;
                    scrollView.post(new Runnable() {
                        @Override
                        public void run() {
                            if (scrollView == null) return;
                            int top = target.getTop();
                            int bot = target.getBottom();
                            int st = scrollView.getScrollY();
                            int h = scrollView.getHeight();
                            if (top < st) scrollView.smoothScrollTo(0, Math.max(0, top - dp(8)));
                            else if (bot > st + h) scrollView.smoothScrollTo(0, bot - h + dp(8));
                        }
                    });
                }
            } else if (item.isFooter && item.titleView != null) {
                GradientDrawable bg = new GradientDrawable();
                bg.setCornerRadius(dp(6));
                bg.setColor(item.isPrimaryBtn ? P5Theme.P5_RED : Color.rgb(22, 22, 30));
                if (focused) {
                    bg.setStroke(dp(2), P5Theme.PAPER_WHITE);
                } else if (!item.isPrimaryBtn) {
                    bg.setStroke(dp(1), Color.argb(180, 228, 0, 18));
                }
                item.titleView.setBackground(bg);
            }
        }
    }

    private void refreshQmShortcut() {
        int[] sc = GamepadRemapper.parseShortcut(config.get(GamepadRemapper.KEY_SHORTCUT_QM), GamepadRemapper.DEFAULT_QM);
        qmKeyA = sc[0];
        qmKeyB = sc[1];
        qmDownA = false;
        qmDownB = false;
    }

    private void moveFocus(int delta) {
        if (focusItems.isEmpty()) return;
        int n = focusItems.size();
        int cur = focusIndex;
        for (int step = 0; step < n; step++) {
            cur = (cur + delta + n) % n;
            if (focusItems.get(cur).enabled) {
                focusIndex = cur;
                break;
            }
        }
        refreshFocusVisuals(true);
    }

    private void cycleFocused(int delta) {
        if (focusIndex < 0 || focusIndex >= focusItems.size()) return;
        RowItem item = focusItems.get(focusIndex);
        if (!item.enabled || item.isFooter || item.values.length == 0) return;
        int next = (item.selected + delta + item.values.length) % item.values.length;
        setItemSelection(item, next, true);
        refreshFocusVisuals(true);
    }

    private void activateFocused() {
        if (focusIndex < 0 || focusIndex >= focusItems.size()) return;
        RowItem item = focusItems.get(focusIndex);
        if (!item.enabled) return;
        if (item.isFooter) {
            if (item.onAction != null) item.onAction.run();
        } else {
            cycleFocused(1);
        }
    }

    private boolean handleKey(KeyEvent e) {
        int code = e.getKeyCode();
        int act = e.getAction();
        if (qmKeyA > 0) {
            if (qmKeyB <= 0) {
                if (code == qmKeyA) {
                    if (act == KeyEvent.ACTION_DOWN) animateClosed();
                    return true;
                }
            } else {
                if (code == qmKeyA) {
                    qmDownA = (act == KeyEvent.ACTION_DOWN);
                    if (qmDownA && qmDownB) animateClosed();
                    return true;
                }
                if (code == qmKeyB) {
                    qmDownB = (act == KeyEvent.ACTION_DOWN);
                    if (qmDownA && qmDownB) animateClosed();
                    return true;
                }
            }
        }
        if (act != KeyEvent.ACTION_DOWN) return false;
        switch (code) {
            case KeyEvent.KEYCODE_DPAD_UP:
                moveFocus(-1);
                return true;
            case KeyEvent.KEYCODE_DPAD_DOWN:
                moveFocus(1);
                return true;
            case KeyEvent.KEYCODE_DPAD_LEFT:
                cycleFocused(-1);
                return true;
            case KeyEvent.KEYCODE_DPAD_RIGHT:
                cycleFocused(1);
                return true;
            case KeyEvent.KEYCODE_BUTTON_A:
            case KeyEvent.KEYCODE_BUTTON_3:
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_DPAD_CENTER:
                activateFocused();
                return true;
            case KeyEvent.KEYCODE_BUTTON_B:
            case KeyEvent.KEYCODE_BUTTON_2:
            case KeyEvent.KEYCODE_BACK:
            case KeyEvent.KEYCODE_ESCAPE:
                animateClosed();
                return true;
            default:
                return false;
        }
    }

    private boolean handleMotion(MotionEvent e) {
        if ((e.getSource() & InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK) return false;
        float x = e.getAxisValue(MotionEvent.AXIS_X);
        float y = e.getAxisValue(MotionEvent.AXIS_Y);
        if (Math.abs(y) > 0.65f) {
            if (!stickMovedVert) {
                stickMovedVert = true;
                moveFocus(y > 0 ? 1 : -1);
            }
        } else if (Math.abs(y) < 0.30f) {
            stickMovedVert = false;
        }
        if (Math.abs(x) > 0.65f) {
            if (!stickMovedHoriz) {
                stickMovedHoriz = true;
                cycleFocused(x > 0 ? 1 : -1);
            }
        } else if (Math.abs(x) < 0.30f) {
            stickMovedHoriz = false;
        }
        return true;
    }

    private void showExitConfirm() {
        if (activity.isFinishing()) return;
        final boolean[] pickExit = new boolean[] {false};
        final TextView[] btnRefs = new TextView[2];
        final Dialog c = new Dialog(activity) {
            @Override
            public boolean dispatchKeyEvent(KeyEvent event) {
                if (event.getAction() == KeyEvent.ACTION_DOWN) {
                    int k = event.getKeyCode();
                    if (k == KeyEvent.KEYCODE_DPAD_LEFT || k == KeyEvent.KEYCODE_DPAD_RIGHT) {
                        pickExit[0] = !pickExit[0];
                        styleConfirmButtons(btnRefs[0], btnRefs[1], pickExit[0]);
                        return true;
                    }
                    if (k == KeyEvent.KEYCODE_BUTTON_A || k == KeyEvent.KEYCODE_BUTTON_3
                            || k == KeyEvent.KEYCODE_ENTER || k == KeyEvent.KEYCODE_DPAD_CENTER) {
                        if (pickExit[0]) btnRefs[1].performClick();
                        else btnRefs[0].performClick();
                        return true;
                    }
                    if (k == KeyEvent.KEYCODE_BUTTON_B || k == KeyEvent.KEYCODE_BUTTON_2
                            || k == KeyEvent.KEYCODE_BACK || k == KeyEvent.KEYCODE_ESCAPE) {
                        btnRefs[0].performClick();
                        return true;
                    }
                }
                return super.dispatchKeyEvent(event);
            }

            @Override
            public void onWindowFocusChanged(boolean hasFocus) {
                super.onWindowFocusChanged(hasFocus);
                if (hasFocus) applyImmersive(getWindow());
            }
        };
        c.requestWindowFeature(Window.FEATURE_NO_TITLE);
        c.setCancelable(true);

        // Full-screen dimmed scrim with centered Calling-Card confirmation panel
        FrameLayout confirmScrim = new FrameLayout(activity);
        confirmScrim.setBackgroundColor(Color.argb(145, 6, 6, 10));
        confirmScrim.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                try {
                    c.dismiss();
                } catch (Throwable ignored) {
                }
                sConfirmDialog = null;
            }
        });

        P5ConfirmCard card = new P5ConfirmCard(activity);
        card.setClickable(true);

        P5HeaderRibbon title = new P5HeaderRibbon(activity, t("SALIR AL LANZADOR", "EXIT TO LAUNCHER"));
        card.addView(title, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, dp(28)));

        P5SlashDivider div = new P5SlashDivider(activity);
        LinearLayout.LayoutParams dLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(8));
        dLp.topMargin = dp(6);
        card.addView(div, dLp);

        TextView body = new TextView(activity);
        body.setText(t(
                "Se guardara el cache de shaders antes de salir. El progreso no guardado del juego se perdera.",
                "Shader cache will be saved before exiting. Any unsaved in-game progress will be lost."));
        body.setTextColor(P5Theme.MUTED_TEXT);
        body.setTextSize(12f);
        body.setTypeface(P5Theme.bodyRegular());
        LinearLayout.LayoutParams bLp = new LinearLayout.LayoutParams(dp(300), ViewGroup.LayoutParams.WRAP_CONTENT);
        bLp.topMargin = dp(8);
        bLp.bottomMargin = dp(16);
        card.addView(body, bLp);

        LinearLayout btns = new LinearLayout(activity);
        btns.setOrientation(LinearLayout.HORIZONTAL);
        TextView stayBtn = makeFooterButton(t("QUEDARSE", "STAY"), false);
        btnRefs[0] = stayBtn;
        stayBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                try {
                    c.dismiss();
                } catch (Throwable ignored) {
                }
                sConfirmDialog = null;
            }
        });
        LinearLayout.LayoutParams sLp = new LinearLayout.LayoutParams(0, dp(38), 1f);
        sLp.rightMargin = dp(6);
        btns.addView(stayBtn, sLp);

        TextView exitBtn = makeFooterButton(t("SALIR", "EXIT"), true);
        btnRefs[1] = exitBtn;
        exitBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                try {
                    c.dismiss();
                } catch (Throwable ignored) {
                }
                sConfirmDialog = null;
                dismissImmediate();
                try {
                    nativeSaveAndExit();
                } catch (Throwable t) {
                    Log.e("P5R-QM", "nativeSaveAndExit failed", t);
                }
                try {
                    Intent i = new Intent(activity, Launcher.class);
                    i.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_SINGLE_TOP);
                    activity.startActivity(i);
                } catch (Throwable t) {
                    Log.e("P5R-QM", "start Launcher failed", t);
                }
                activity.finish();
            }
        });
        LinearLayout.LayoutParams xLp = new LinearLayout.LayoutParams(0, dp(38), 1f);
        xLp.leftMargin = dp(6);
        btns.addView(exitBtn, xLp);
        styleConfirmButtons(stayBtn, exitBtn, false);
        card.addView(btns);

        confirmScrim.addView(card, new FrameLayout.LayoutParams(
                dp(344), ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
        c.setContentView(confirmScrim);
        Window w = c.getWindow();
        if (w != null) {
            w.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            w.clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
            w.setLayout(WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT);
            w.setFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN, WindowManager.LayoutParams.FLAG_FULLSCREEN);
            w.setWindowAnimations(0);
            if (Build.VERSION.SDK_INT >= 28) {
                WindowManager.LayoutParams attr = w.getAttributes();
                attr.layoutInDisplayCutoutMode =
                        WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
                w.setAttributes(attr);
            }
            w.addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            applyImmersive(w);
        }
        c.setOnDismissListener(new DialogInterface.OnDismissListener() {
            @Override
            public void onDismiss(DialogInterface di) {
                if (sConfirmDialog == c) sConfirmDialog = null;
            }
        });
        sConfirmDialog = c;
        c.show();
        if (w != null) {
            applyImmersive(w);
            w.clearFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
        }
    }

    private void styleConfirmButtons(TextView stayBtn, TextView exitBtn, boolean pickExit) {
        if (stayBtn != null) {
            GradientDrawable bg = new GradientDrawable();
            bg.setCornerRadius(dp(6));
            bg.setColor(Color.rgb(22, 22, 30));
            bg.setStroke(dp(!pickExit ? 2 : 1), !pickExit ? P5Theme.PAPER_WHITE : Color.rgb(66, 66, 78));
            stayBtn.setBackground(bg);
        }
        if (exitBtn != null) {
            GradientDrawable bg = new GradientDrawable();
            bg.setCornerRadius(dp(6));
            bg.setColor(P5Theme.P5_RED);
            if (pickExit) bg.setStroke(dp(2), P5Theme.PAPER_WHITE);
            exitBtn.setBackground(bg);
        }
    }

    private void playEdgePeek() {
        buildDialog();
        peeking = true;
        draggingFromEdge = false;
        isInteractive = false;
        closing = false;
        Window w = dialog.getWindow();
        if (w != null) {
            w.addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                    | WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE);
            applyImmersive(w);
        }
        setProgress(0f);
        dialog.show();
        if (w != null) {
            applyImmersive(w);
            applyEdgeExclusionToView(w.getDecorView());
        }
        try {
            Toast.makeText(activity,
                    t("Desliza desde el borde izquierdo para el Menu Rapido",
                      "Swipe from the left edge for Quick Menu"),
                    Toast.LENGTH_LONG).show();
        } catch (Throwable t) {
            Log.e("P5R-QM", "first-run toast failed", t);
        }
        final float peekProgress = Math.min(0.24f, dpf(78f) / Math.max(1f, drawerWidthPx));
        animateToProgress(peekProgress, 240, new Runnable() {
            @Override
            public void run() {
                if (!peeking || dialog == null || !dialog.isShowing()) return;
                peekRetractRunnable = new Runnable() {
                    @Override
                    public void run() {
                        peekRetractRunnable = null;
                        if (!peeking || dialog == null || !dialog.isShowing()) return;
                        peeking = false;
                        closing = true;
                        animateToProgress(0f, 220, new Runnable() {
                            @Override
                            public void run() {
                                dismissImmediate();
                            }
                        });
                    }
                };
                handler.postDelayed(peekRetractRunnable, 750L);
            }
        });
    }

    private void dismissImmediate() {
        if (peekRetractRunnable != null) {
            handler.removeCallbacks(peekRetractRunnable);
            peekRetractRunnable = null;
        }
        if (!peeking && scrollRestored && scrollView != null) {
            sSavedScrollY = scrollView.getScrollY();
        }
        peeking = false;
        cancelSlideAnim();
        if (sConfirmDialog != null && sConfirmDialog.isShowing()) {
            try {
                sConfirmDialog.dismiss();
            } catch (Throwable ignored) {
            }
            sConfirmDialog = null;
        }
        if (dialog != null && dialog.isShowing()) {
            try {
                dialog.dismiss();
            } catch (Throwable ignored) {
            }
        }
    }

    // ---- Custom cohesive P5R Calling-Card / torn-zine print views (zero per-frame allocations) ----

    private static final class P5ConfirmCard extends LinearLayout {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF rect = new RectF();

        P5ConfirmCard(Context ctx) {
            super(ctx);
            setWillNotDraw(false);
            setOrientation(VERTICAL);
            setPadding(P5Theme.dpx(ctx, 18f), P5Theme.dpx(ctx, 14f),
                    P5Theme.dpx(ctx, 22f), P5Theme.dpx(ctx, 20f));
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth();
            float h = getHeight();
            float sh = 4f * d;
            float rad = 6f * d;
            float stroke = 1.5f * d;
            float half = stroke * 0.5f;

            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.PAPER_WHITE);
            rect.set(sh, sh, w, h);
            c.drawRoundRect(rect, rad, rad, paint);

            paint.setColor(Color.rgb(12, 12, 16));
            rect.set(0f, 0f, w - sh, h - sh);
            c.drawRoundRect(rect, rad, rad, paint);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(stroke);
            paint.setColor(P5Theme.P5_RED);
            rect.set(half, half, w - sh - half, h - sh - half);
            c.drawRoundRect(rect, rad, rad, paint);
            super.onDraw(c);
        }
    }

    private static final class P5DrawerBackdrop extends FrameLayout {
        private final float tearW;
        private final Paint inkPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint whitePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint redPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint halftonePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint redHalftonePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path inkPath = new Path();
        private final Path whiteTearPath = new Path();
        private final Path redTearPath = new Path();
        private final Path wedgePath = new Path();

        P5DrawerBackdrop(Context ctx, int tearWidthPx) {
            super(ctx);
            this.tearW = Math.max(12f, tearWidthPx);
            setWillNotDraw(false);
            inkPaint.setStyle(Paint.Style.FILL);
            inkPaint.setColor(Color.argb(244, 10, 10, 13));
            whitePaint.setStyle(Paint.Style.FILL);
            whitePaint.setColor(P5Theme.PAPER_WHITE);
            redPaint.setStyle(Paint.Style.FILL);
            redPaint.setColor(P5Theme.P5_RED);
            halftonePaint.setStyle(Paint.Style.FILL);
            halftonePaint.setShader(ensureHalftoneShader());
            halftonePaint.setAlpha(24);
            redHalftonePaint.setStyle(Paint.Style.FILL);
            redHalftonePaint.setShader(ensureRedHalftoneShader());
        }

        @Override
        protected void onSizeChanged(int w, int h, int oldw, int oldh) {
            super.onSizeChanged(w, h, oldw, oldh);
            rebuildPaths(w, h);
        }

        private void rebuildPaths(int wi, int hi) {
            float w = wi;
            float h = hi;
            float d = P5Theme.dp(getContext(), 1f);
            float rt = w - 16.0f * d;  // top anchor (~370 dp)
            float rb = w - 60.0f * d;  // bottom anchor (~326 dp) -> bold 44 dp P5R diagonal sweep
            float rx0 = rt + 5.5f * d;
            float rx1 = rb + 8.5f * d;

            // Faceted inner/outer crimson cut-paper blade (3 sweeping shards breaking out of phase at 0.37 & 0.76)
            float rIn0  = rx0 - 0.5f * d;
            float rIn1  = rx0 + (rx1 - rx0) * 0.37f + 2.5f * d;
            float rIn2  = rx0 + (rx1 - rx0) * 0.395f - 3.5f * d;
            float rIn3  = rx0 + (rx1 - rx0) * 0.76f + 2.0f * d;
            float rIn4  = rx0 + (rx1 - rx0) * 0.785f - 3.0f * d;
            float rIn5  = rx1 - 1.0f * d;

            // Matte INK_BLACK body aligned cleanly to the crimson blade's inner edge (zero stray ink outside notches)
            inkPath.reset();
            inkPath.moveTo(0f, 0f);
            inkPath.lineTo(rIn0 + 2.0f * d, 0f);
            inkPath.lineTo(rIn1 + 2.0f * d, h * 0.37f);
            inkPath.lineTo(rIn2 + 2.0f * d, h * 0.395f);
            inkPath.lineTo(rIn3 + 2.0f * d, h * 0.76f);
            inkPath.lineTo(rIn4 + 2.0f * d, h * 0.785f);
            inkPath.lineTo(rIn5 + 2.0f * d, h);
            inkPath.lineTo(0f, h);
            inkPath.close();

            // Bold faceted white cut-paper lightning seam (deep cut-in at 0.24 & 0.64)
            whiteTearPath.reset();
            whiteTearPath.moveTo(rt - 3.0f * d, 0f);
            whiteTearPath.lineTo(rt + 5.0f * d, 0f);
            whiteTearPath.lineTo(rb + 12.0f * d, h * 0.24f);
            whiteTearPath.lineTo(rb + 4.0f * d, h * 0.265f);
            whiteTearPath.lineTo(rb + 22.0f * d, h * 0.64f);
            whiteTearPath.lineTo(rb + 6.0f * d, h * 0.665f);
            whiteTearPath.lineTo(rb + 8.0f * d, h);
            whiteTearPath.lineTo(rb - 2.0f * d, h);
            whiteTearPath.lineTo(rb - 1.0f * d, h * 0.665f);
            whiteTearPath.lineTo(rb + 11.0f * d, h * 0.645f);
            whiteTearPath.lineTo(rb - 4.0f * d, h * 0.265f);
            whiteTearPath.lineTo(rb + 4.0f * d, h * 0.245f);
            whiteTearPath.close();

            // Bold faceted crimson blade with 3 sweeping shards (out of phase with white cuts)
            redTearPath.reset();
            redTearPath.moveTo(rIn0, 0f);
            redTearPath.lineTo(rIn1, h * 0.37f);
            redTearPath.lineTo(rIn2, h * 0.395f);
            redTearPath.lineTo(rIn3, h * 0.76f);
            redTearPath.lineTo(rIn4, h * 0.785f);
            redTearPath.lineTo(rIn5, h);
            redTearPath.lineTo(Math.min(w, rx1 + 10.5f * d), h);
            redTearPath.lineTo(Math.min(w, rx0 + (rx1 - rx0) * 0.785f + 4.0f * d), h * 0.785f);
            redTearPath.lineTo(Math.min(w, rx0 + (rx1 - rx0) * 0.76f + 14.5f * d), h * 0.76f);
            redTearPath.lineTo(Math.min(w, rx0 + (rx1 - rx0) * 0.395f + 4.5f * d), h * 0.395f);
            redTearPath.lineTo(Math.min(w, rx0 + (rx1 - rx0) * 0.37f + 15.0f * d), h * 0.37f);
            redTearPath.lineTo(Math.min(w, rx0 + 9.0f * d), 0f);
            redTearPath.close();

            // Subtle Ben-Day halftone wedge tucked along the dark right margin
            wedgePath.reset();
            wedgePath.moveTo(rt - 42f * d, 0f);
            wedgePath.lineTo(rIn0 + 2f * d, 0f);
            wedgePath.lineTo(rIn5 + 2f * d, h);
            wedgePath.lineTo(rb - 78f * d, h);
            wedgePath.lineTo(rb - 46f * d, h * 0.60f);
            wedgePath.lineTo(rt - 66f * d, h * 0.26f);
            wedgePath.close();
        }

        @Override
        protected void onDraw(Canvas c) {
            if (getWidth() <= 0 || getHeight() <= 0) return;
            c.drawPath(inkPath, inkPaint);
            c.save();
            c.clipPath(inkPath);
            c.drawPath(wedgePath, halftonePaint);
            c.restore();
            c.drawPath(whiteTearPath, whitePaint);
            c.drawPath(redTearPath, redPaint);
            c.save();
            c.clipPath(redTearPath);
            c.drawPath(redTearPath, redHalftonePaint);
            c.restore();
            super.onDraw(c);
        }
    }

    private static final class P5HeaderRibbon extends View {
        private final String text;
        private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path shadowPoly = new Path();
        private final Path ribbonPoly = new Path();
        private float textWidth = 0f;

        P5HeaderRibbon(Context ctx, String text) {
            super(ctx);
            this.text = text;
            textPaint.setTypeface(P5Theme.titleCondensed());
            textPaint.setTextSize(P5Theme.dp(ctx, 16.5f));
            textPaint.setColor(P5Theme.PAPER_WHITE);
            textPaint.setLetterSpacing(0.06f);
            textPaint.setTextAlign(Paint.Align.LEFT);
            textWidth = textPaint.measureText(text);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            int padX = P5Theme.dpx(getContext(), 26f);
            int w = Math.round(textWidth) + padX;
            int h = P5Theme.dpx(getContext(), 30f);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth();
            float h = getHeight();

            shadowPoly.reset();
            shadowPoly.moveTo(4f * d, 5f * d);
            shadowPoly.lineTo(w - 1f * d, 2f * d);
            shadowPoly.lineTo(w - 8f * d, h - 1f * d);
            shadowPoly.lineTo(0.5f * d, h - 2.5f * d);
            shadowPoly.close();
            fillPaint.setColor(P5Theme.PAPER_WHITE);
            c.drawPath(shadowPoly, fillPaint);

            ribbonPoly.reset();
            ribbonPoly.moveTo(2f * d, 2.5f * d);
            ribbonPoly.lineTo(w - 4f * d, 0f);
            ribbonPoly.lineTo(w - 11f * d, h - 3.5f * d);
            ribbonPoly.lineTo(0f, h - 5f * d);
            ribbonPoly.close();
            fillPaint.setColor(P5Theme.P5_RED);
            c.drawPath(ribbonPoly, fillPaint);

            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float cy = (h - 3.5f * d) * 0.5f - (fm.ascent + fm.descent) * 0.5f;
            c.save();
            c.rotate(-1.2f, w * 0.5f, h * 0.5f);
            c.drawText(text, 10f * d, cy, textPaint);
            c.restore();
        }
    }

    private static final class P5SlashDivider extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path redSlash = new Path();
        private final Path whiteTick = new Path();

        P5SlashDivider(Context ctx) {
            super(ctx);
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth();
            float h = getHeight();
            float d = P5Theme.dp(getContext(), 1f);
            if (w <= 0 || h <= 0) return;

            redSlash.reset();
            redSlash.moveTo(0f, h * 0.42f);
            redSlash.lineTo(w * 0.62f, h * 0.25f);
            redSlash.lineTo(w, h * 0.68f);
            redSlash.lineTo(w * 0.58f, h * 0.56f);
            redSlash.lineTo(0f, h * 0.88f);
            redSlash.close();
            paint.setColor(P5Theme.P5_RED);
            c.drawPath(redSlash, paint);

            whiteTick.reset();
            whiteTick.moveTo(w * 0.60f, h * 0.14f);
            whiteTick.lineTo(w * 0.78f, h * 0.28f);
            whiteTick.lineTo(w * 0.75f, h * 0.28f + 1.4f * d);
            whiteTick.lineTo(w * 0.58f, h * 0.14f + 1.4f * d);
            whiteTick.close();
            paint.setColor(Color.argb(210, 246, 245, 240));
            c.drawPath(whiteTick, paint);
        }
    }

    private static final class P5SectionTag extends View {
        private final String text;
        private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path tagPoly = new Path();
        private final Path tagShadow = new Path();
        private final Path rulePoly = new Path();
        private float textWidth = 0f;

        P5SectionTag(Context ctx, String text) {
            super(ctx);
            this.text = text;
            textPaint.setTypeface(P5Theme.condensedBold());
            textPaint.setTextSize(P5Theme.dp(ctx, 10.2f));
            textPaint.setLetterSpacing(0.10f);
            textPaint.setColor(P5Theme.PAPER_WHITE);
            textWidth = textPaint.measureText(text);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth();
            float h = getHeight();
            if (w <= 0 || h <= 0) return;

            float tagW = textWidth + 16f * d;
            float t = 2f * d;
            float b = h - 3f * d;

            tagShadow.reset();
            tagShadow.moveTo(2.5f * d, t + 2f * d);
            tagShadow.lineTo(tagW + 3f * d, t + 1.5f * d);
            tagShadow.lineTo(tagW - 2f * d, b + 2f * d);
            tagShadow.lineTo(1.5f * d, b + 2f * d);
            tagShadow.close();
            fillPaint.setColor(Color.argb(210, 246, 245, 240));
            c.drawPath(tagShadow, fillPaint);

            tagPoly.reset();
            tagPoly.moveTo(1f * d, t);
            tagPoly.lineTo(tagW + 1f * d, t - 0.5f * d);
            tagPoly.lineTo(tagW - 4f * d, b);
            tagPoly.lineTo(0f, b);
            tagPoly.close();
            fillPaint.setColor(P5Theme.P5_RED);
            c.drawPath(tagPoly, fillPaint);

            // Tapered jagged hairline rule extending past the tag
            rulePoly.reset();
            rulePoly.moveTo(tagW - 2f * d, h * 0.52f);
            rulePoly.lineTo(w, h * 0.58f);
            rulePoly.lineTo(w, h * 0.58f + 1.2f * d);
            rulePoly.lineTo(tagW - 3f * d, h * 0.52f + 2.2f * d);
            rulePoly.close();
            fillPaint.setColor(Color.argb(145, 228, 0, 18));
            c.drawPath(rulePoly, fillPaint);

            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float ty = (t + b) * 0.5f - (fm.ascent + fm.descent) * 0.5f;
            c.drawText(text, 7f * d, ty, textPaint);
        }
    }
}
