package io.github.p5rrecomp;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.util.ArrayDeque;
import java.util.Deque;
import java.util.HashSet;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/**
 * P5R-themed WYSIWYG on-screen controls layout editor (v2).
 * Features:
 * - Slim collapsible top toolbar (no blocking center modal).
 * - Group vs Free move toggle for A/B/X/Y (move diamond together or individual face buttons).
 * - Optional Grid Snap (OFF / FINE 2.5% / COARSE 5%) with alignment & 16:9 viewport guides.
 * - Tap-to-select bottom inspector: per-button Size (60%..150%), Show/Hide (NX_TOUCH_HIDDEN), Reset Item.
 * - Undo stack + Reset All + WYSIWYG shapes matching tools/shaders/present/overlay.frag 1:1.
 */
public class ControlsEditor extends Activity {
    static final int KIND_CIRCLE = 0;
    static final int KIND_BUMPER = 1;
    static final int KIND_TRIGGER_L = 2;
    static final int KIND_TRIGGER_R = 3;
    static final int KIND_DPAD = 4;
    static final int KIND_OCTAGON = 5;
    static final int KIND_UTILITY = 6;
    static final int KIND_STICK = 7;
    static final int KIND_CAMERA = 8;

    static final String[] NAMES = {
            "A", "B", "X", "Y",
            "R", "ZR", "L", "ZL",
            "MINUS", "PLUS",
            "DPAD", "STICK",
            "L3", "R3",
            "SHOT"
    };
    static final String[] LABELS = {
            "A", "B", "X", "Y",
            "R", "ZR", "L", "ZL",
            "-", "+",
            "D-PAD", "STICK",
            "L3", "R3",
            "SHOT"
    };
    static final int[] KINDS = {
            KIND_CIRCLE, KIND_CIRCLE, KIND_CIRCLE, KIND_CIRCLE,
            KIND_BUMPER, KIND_TRIGGER_R, KIND_BUMPER, KIND_TRIGGER_L,
            KIND_UTILITY, KIND_UTILITY,
            KIND_DPAD, KIND_STICK,
            KIND_OCTAGON, KIND_OCTAGON,
            KIND_CAMERA
    };
    static final int IDX_A = 0, IDX_B = 1, IDX_X = 2, IDX_Y = 3;
    static final int IDX_R = 4, IDX_ZR = 5, IDX_L = 6, IDX_ZL = 7;
    static final int IDX_DPAD = 10, IDX_STICK = 11, IDX_L3 = 12, IDX_R3 = 13, IDX_SHOT = 14;

    // P5R v2 Default (20:9 / 392dp reference, adapted to active device DPI & aspect ratio; right stick is floating-only)
    static final float[][] PRESET_DEFAULT = {
            {0.898f, 0.725f, 0.072f}, {0.842f, 0.849f, 0.072f}, {0.842f, 0.601f, 0.072f}, {0.786f, 0.725f, 0.072f},
            {0.918f, 0.303f, 0.074f}, {0.918f, 0.155f, 0.074f}, {0.082f, 0.303f, 0.074f}, {0.082f, 0.155f, 0.074f},
            {0.445f, 0.915f, 0.046f}, {0.555f, 0.915f, 0.046f},
            {0.295f, 0.775f, 0.142f}, {0.122f, 0.725f, 0.122f},
            {0.068f, 0.480f, 0.058f}, {0.932f, 0.480f, 0.058f},
            {0.775f, 0.145f, 0.046f}
    };

    static final class Snapshot {
        final float[][] pos;
        final boolean[] hidden;
        Snapshot(float[][] p, boolean[] h) {
            pos = new float[p.length][];
            for (int i = 0; i < p.length; i++) pos[i] = p[i].clone();
            hidden = h.clone();
        }
    }

    float[][] pos = new float[NAMES.length][];
    boolean[] hidden = new boolean[NAMES.length];
    int touchSizePct = 100;
    float sizeScale = 1f;
    boolean mirrored = false;
    boolean shotBtnEnabled = false;
    boolean groupAbxy = true;

    boolean isItemActive(int i) {
        return i != IDX_SHOT || shotBtnEnabled;
    }
    int snapMode = 0; // 0 = OFF, 1 = FINE (0.025), 2 = COARSE (0.05)
    int selected = -1;
    boolean topCollapsed = false;
    final Deque<Snapshot> undoStack = new ArrayDeque<>();

    EditorView view;
    LinearLayout topBar;
    LinearLayout topExpandedRow;
    TextView collapseBtn;
    TextView groupBtn;
    TextView snapBtn;
    TextView undoBtn;
    LinearLayout inspectorBar;
    TextView inspectorLabel;
    TextView hideBtn;

    String t(String spanish, String english) { return Lang.t(spanish, english); }
    File configFile() { return new File(Launcher.dataDir(), "config.txt"); }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        if (Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }
        Map<String, String> config = Launcher.readConfig(configFile());
        try {
            touchSizePct = Math.max(50, Math.min(160, Integer.parseInt(config.get("NX_TOUCH_SIZE"))));
            sizeScale = touchSizePct / 100f;
        } catch (Exception ignored) {
        }
        int layoutSizePct = 100;
        try {
            layoutSizePct = Math.max(50, Math.min(160, Integer.parseInt(config.get("NX_TOUCH_LAYOUT_SIZE"))));
        } catch (Exception ignored) {
        }
        mirrored = "1".equals(config.get("NX_TOUCH_MIRROR"));
        shotBtnEnabled = "1".equals(config.get("NX_SCREENSHOT_BTN"));
        applyDefault(false);
        parseLayout(config.get("NX_TOUCH_LAYOUT"), layoutSizePct / 100f);
        parseHidden(config.get("NX_TOUCH_HIDDEN"));

        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(P5Theme.INK_BLACK);
        view = new EditorView(this);
        root.addView(view, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        // Slim collapsible top toolbar
        topBar = makeSharpBar();
        topBar.setOrientation(LinearLayout.HORIZONTAL);
        topBar.setGravity(Gravity.CENTER_VERTICAL);
        topBar.setPadding(dp(10), dp(5), dp(8), dp(5));

        collapseBtn = makeChip(topCollapsed ? "v" : "^", false, false);
        collapseBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.tick(ControlsEditor.this);
                topCollapsed = !topCollapsed;
                topExpandedRow.setVisibility(topCollapsed ? View.GONE : View.VISIBLE);
                collapseBtn.setText(topCollapsed ? "v" : "^");
            }
        });
        topBar.addView(collapseBtn, chipLp());

        topExpandedRow = new LinearLayout(this);
        topExpandedRow.setOrientation(LinearLayout.HORIZONTAL);
        topExpandedRow.setGravity(Gravity.CENTER_VERTICAL);

        groupBtn = makeChip("", false, false);
        groupBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.tick(ControlsEditor.this);
                groupAbxy = !groupAbxy;
                refreshToolbar();
                view.invalidate();
            }
        });

        snapBtn = makeChip("", false, false);
        snapBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.tick(ControlsEditor.this);
                snapMode = (snapMode + 1) % 3;
                refreshToolbar();
                view.invalidate();
            }
        });

        undoBtn = makeChip(t("DESHACER", "UNDO"), false, false);
        undoBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (undoStack.isEmpty()) return;
                P5Feedback.tick(ControlsEditor.this);
                Snapshot s = undoStack.pop();
                for (int i = 0; i < NAMES.length; i++) pos[i] = s.pos[i].clone();
                System.arraycopy(s.hidden, 0, hidden, 0, NAMES.length);
                refreshToolbar();
                refreshInspector();
                view.invalidate();
            }
        });

        TextView resetAllBtn = makeChip(t("REINICIAR", "RESET"), false, false);
        resetAllBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.click(ControlsEditor.this);
                pushUndo();
                applyDefault(true);
                selected = -1;
                refreshToolbar();
                refreshInspector();
                view.invalidate();
            }
        });

        TextView cancelBtn = makeChip(t("SALIR", "CANCEL"), false, false);
        cancelBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.cancel(ControlsEditor.this);
                finish();
            }
        });

        TextView saveBtn = makeChip(t("GUARDAR", "SAVE"), true, false);
        saveBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.confirm(ControlsEditor.this);
                Map<String, String> cfg = Launcher.readConfig(configFile());
                cfg.put("NX_TOUCH_LAYOUT", serializeLayout());
                cfg.put("NX_TOUCH_LAYOUT_SIZE", String.valueOf(touchSizePct));
                String hid = serializeHidden();
                if (hid.isEmpty()) cfg.remove("NX_TOUCH_HIDDEN");
                else cfg.put("NX_TOUCH_HIDDEN", hid);
                if (Launcher.writeConfig(configFile(), cfg)) {
                    Toast.makeText(ControlsEditor.this, t("Controles guardados", "Controls saved"), Toast.LENGTH_SHORT).show();
                    finish();
                } else {
                    Toast.makeText(ControlsEditor.this, t("No se pudo guardar config.txt", "Could not write config.txt"),
                            Toast.LENGTH_LONG).show();
                }
            }
        });

        for (TextView tv : new TextView[]{groupBtn, snapBtn, undoBtn, resetAllBtn, cancelBtn, saveBtn}) {
            topExpandedRow.addView(tv, chipLp());
        }
        topBar.addView(topExpandedRow);

        FrameLayout.LayoutParams topLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        topLp.topMargin = dp(8);
        root.addView(topBar, topLp);

        // Compact per-button inspector strip (shown when a button is tapped)
        inspectorBar = makeSharpBar();
        inspectorBar.setOrientation(LinearLayout.HORIZONTAL);
        inspectorBar.setGravity(Gravity.CENTER_VERTICAL);
        inspectorBar.setPadding(dp(12), dp(5), dp(10), dp(5));
        inspectorBar.setVisibility(View.GONE);

        inspectorLabel = new TextView(this);
        inspectorLabel.setTypeface(P5Theme.monoBold());
        inspectorLabel.setTextColor(P5Theme.PAPER_WHITE);
        inspectorLabel.setTextSize(11.5f);
        inspectorLabel.setPadding(dp(4), 0, dp(8), 0);
        inspectorBar.addView(inspectorLabel);

        TextView smallerBtn = makeChip(" - ", false, false);
        smallerBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) { adjustSelectedSize(-0.05f); }
        });
        TextView biggerBtn = makeChip(" + ", false, false);
        biggerBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) { adjustSelectedSize(+0.05f); }
        });
        hideBtn = makeChip("", false, false);
        hideBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (selected < 0) return;
                P5Feedback.tick(ControlsEditor.this);
                pushUndo();
                hidden[selected] = !hidden[selected];
                refreshToolbar();
                refreshInspector();
                view.invalidate();
            }
        });
        TextView resetItemBtn = makeChip(t("BASE", "RESET"), false, false);
        resetItemBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (selected < 0) return;
                P5Feedback.tick(ControlsEditor.this);
                pushUndo();
                pos[selected] = adaptDefault(PRESET_DEFAULT[selected],
                        selected == IDX_STICK && mirrored);
                hidden[selected] = false;
                refreshToolbar();
                refreshInspector();
                view.invalidate();
            }
        });
        TextView doneItemBtn = makeChip("X", false, false);
        doneItemBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.tick(ControlsEditor.this);
                selected = -1;
                refreshInspector();
                view.invalidate();
            }
        });

        for (TextView tv : new TextView[]{smallerBtn, biggerBtn, hideBtn, resetItemBtn, doneItemBtn}) {
            inspectorBar.addView(tv, chipLp());
        }

        FrameLayout.LayoutParams inspLp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        inspLp.bottomMargin = dp(8);
        root.addView(inspectorBar, inspLp);

        refreshToolbar();
        refreshInspector();
        setContentView(root);
        hideSystemBars();
    }

    LinearLayout makeSharpBar() {
        LinearLayout bar = new LinearLayout(this) {
            final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
            final Paint sp = new Paint(Paint.ANTI_ALIAS_FLAG);
            @Override
            protected void onDraw(Canvas c) {
                float d = P5Theme.dp(ControlsEditor.this, 1f);
                float w = getWidth(), h = getHeight();
                p.setStyle(Paint.Style.FILL);
                p.setColor(P5Theme.INK_SURFACE);
                c.drawRect(0f, 0f, w, h, p);
                sp.setStyle(Paint.Style.STROKE);
                sp.setStrokeWidth(1.0f * d);
                sp.setColor(Color.argb(170, 184, 184, 194));
                c.drawRect(0.5f * d, 0.5f * d, w - 0.5f * d, h - 0.5f * d, sp);
                p.setColor(P5Theme.P5_RED);
                c.drawRect(0f, 0f, 2.5f * d, h, p);
            }
        };
        bar.setWillNotDraw(false);
        return bar;
    }

    TextView makeChip(String text, boolean primary, boolean accent) {
        TextView tv = new TextView(this);
        tv.setText(text);
        tv.setTypeface(P5Theme.condensedBold());
        tv.setTextSize(11f);
        tv.setLetterSpacing(0.05f);
        tv.setGravity(Gravity.CENTER);
        tv.setPadding(dp(9), dp(5), dp(9), dp(5));
        styleChip(tv, primary, accent);
        return tv;
    }

    void styleChip(TextView tv, boolean primary, boolean accent) {
        if (primary) {
            tv.setBackgroundColor(P5Theme.P5_RED);
            tv.setTextColor(P5Theme.PAPER_WHITE);
        } else if (accent) {
            tv.setBackgroundColor(P5Theme.PAPER_WHITE);
            tv.setTextColor(P5Theme.INK_BLACK);
        } else {
            tv.setBackgroundColor(P5Theme.INK_ELEVATED);
            tv.setTextColor(P5Theme.PAPER_WHITE);
        }
    }

    LinearLayout.LayoutParams chipLp() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.leftMargin = dp(3);
        lp.rightMargin = dp(3);
        return lp;
    }

    void pushUndo() {
        if (undoStack.size() >= 20) undoStack.removeLast();
        undoStack.push(new Snapshot(pos, hidden));
    }

    void adjustSelectedSize(float deltaPct) {
        if (selected < 0) return;
        P5Feedback.tick(this);
        pushUndo();
        float devScale = deviceScale();
        float baseR = PRESET_DEFAULT[selected][2] * devScale;
        float curPct = pos[selected][2] / baseR;
        float nextPct = Math.max(0.60f, Math.min(1.50f, Math.round((curPct + deltaPct) * 20f) / 20f));
        if (groupAbxy && isAbxy(selected)) {
            for (int k = IDX_A; k <= IDX_Y; k++) {
                pos[k][2] = PRESET_DEFAULT[k][2] * devScale * nextPct;
            }
        } else {
            pos[selected][2] = baseR * nextPct;
        }
        refreshToolbar();
        refreshInspector();
        view.invalidate();
    }

    void refreshToolbar() {
        groupBtn.setText(groupAbxy ? t("ABXY: GRUPO", "ABXY: GROUP") : t("ABXY: LIBRE", "ABXY: FREE"));
        styleChip(groupBtn, false, !groupAbxy);

        String snapTxt = snapMode == 0 ? t("REJILLA: NO", "SNAP: OFF")
                : snapMode == 1 ? t("REJILLA: FINA", "SNAP: FINE")
                : t("REJILLA: MEDIA", "SNAP: COARSE");
        snapBtn.setText(snapTxt);
        styleChip(snapBtn, false, snapMode != 0);

        undoBtn.setAlpha(undoStack.isEmpty() ? 0.38f : 1.0f);
    }

    void refreshInspector() {
        if (selected < 0 || selected >= NAMES.length) {
            inspectorBar.setVisibility(View.GONE);
            return;
        }
        inspectorBar.setVisibility(View.VISIBLE);
        int pct = Math.round((pos[selected][2] / (PRESET_DEFAULT[selected][2] * deviceScale())) * 100f);
        String name = (groupAbxy && isAbxy(selected)) ? "ABXY" : NAMES[selected];
        inspectorLabel.setText(String.format(Locale.US, "%s  %d%%", name, pct));
        hideBtn.setText(hidden[selected] ? t("MOSTRAR", "SHOW") : t("OCULTAR", "HIDE"));
        styleChip(hideBtn, false, hidden[selected]);

        // Flip inspector to top-below-toolbar if selected control is near bottom-center
        FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) inspectorBar.getLayoutParams();
        boolean nearBottomCenter = pos[selected][1] > 0.78f && pos[selected][0] > 0.25f && pos[selected][0] < 0.75f;
        int wantGravity = nearBottomCenter ? (Gravity.TOP | Gravity.CENTER_HORIZONTAL)
                : (Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        if (lp.gravity != wantGravity) {
            lp.gravity = wantGravity;
            lp.topMargin = nearBottomCenter ? dp(50) : 0;
            lp.bottomMargin = nearBottomCenter ? 0 : dp(8);
            inspectorBar.setLayoutParams(lp);
        }
    }

    static boolean isAbxy(int i) { return i >= IDX_A && i <= IDX_Y; }

    @Override
    public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) hideSystemBars();
    }

    @SuppressWarnings("deprecation")
    void hideSystemBars() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_FULLSCREEN);
    }

    float deviceScale() {
        int swDp = getResources().getConfiguration().smallestScreenWidthDp;
        if (swDp <= 0) swDp = 392;
        return Math.max(0.72f, Math.min(1.15f, 392f / Math.max(240f, (float) swDp)));
    }

    float screenAspect() {
        android.util.DisplayMetrics dm = getResources().getDisplayMetrics();
        float w = Math.max(dm.widthPixels, dm.heightPixels);
        float h = Math.min(dm.widthPixels, dm.heightPixels);
        return h > 0f ? Math.max(1.33f, w / h) : (20f / 9f);
    }

    // Matches runtime/src/touch_layout.cpp adapt_default_for_device() 1:1.
    float[] adaptDefault(float[] ref, boolean mirrorX) {
        float kRefAspect = 20f / 9f;
        float devScale = deviceScale();
        float sx = (kRefAspect / screenAspect()) * devScale;
        float x = mirrorX ? (1f - ref[0]) : ref[0];
        float y = ref[1];
        float r = ref[2] * devScale;
        if (Math.abs(x - 0.5f) < 0.12f) {
            x = Math.max(0.25f, Math.min(0.75f, 0.5f + (x - 0.5f) * sx));
        } else if (x < 0.5f) {
            x = Math.max(0.03f, Math.min(0.46f, x * sx));
        } else {
            x = Math.max(0.54f, Math.min(0.97f, 1f - (1f - x) * sx));
        }
        if (y < 0.35f) {
            y = Math.max(0.04f, Math.min(0.45f, y * devScale));
        } else if (y > 0.55f) {
            y = Math.max(0.50f, Math.min(0.96f, 1f - (1f - y) * devScale));
        }
        return new float[]{x, y, r};
    }

    void applyDefault(boolean resetHidden) {
        for (int i = 0; i < NAMES.length; i++) {
            pos[i] = adaptDefault(PRESET_DEFAULT[i], i == IDX_STICK && mirrored);
            if (resetHidden) hidden[i] = false;
        }
        if (Math.abs(sizeScale - 1f) > 0.005f) {
            float cx = (pos[IDX_A][0] + pos[IDX_B][0] + pos[IDX_X][0] + pos[IDX_Y][0]) * 0.25f;
            float cy = (pos[IDX_A][1] + pos[IDX_B][1] + pos[IDX_X][1] + pos[IDX_Y][1]) * 0.25f;
            for (int k = IDX_A; k <= IDX_Y; k++) {
                pos[k][0] = Math.max(0.03f, Math.min(0.97f, cx + (pos[k][0] - cx) * sizeScale));
                pos[k][1] = Math.max(0.04f, Math.min(0.96f, cy + (pos[k][1] - cy) * sizeScale));
            }
            float myL = 0.5f * (pos[IDX_ZL][1] + pos[IDX_L][1]);
            pos[IDX_ZL][1] = Math.max(0.04f, Math.min(0.45f, myL + (pos[IDX_ZL][1] - myL) * sizeScale));
            pos[IDX_L][1] = Math.max(0.04f, Math.min(0.45f, myL + (pos[IDX_L][1] - myL) * sizeScale));
            float myR = 0.5f * (pos[IDX_ZR][1] + pos[IDX_R][1]);
            pos[IDX_ZR][1] = Math.max(0.04f, Math.min(0.45f, myR + (pos[IDX_ZR][1] - myR) * sizeScale));
            pos[IDX_R][1] = Math.max(0.04f, Math.min(0.45f, myR + (pos[IDX_R][1] - myR) * sizeScale));
        }
    }

    void parseLayout(String layout, float savedScale) {
        // Legacy v1 layouts lack DPAD:; migrate cleanly to P5R v2 default.
        if (layout == null || !layout.contains("DPAD:")) return;
        boolean[] custom = new boolean[NAMES.length];
        for (String item : layout.split(";")) {
            int colon = item.indexOf(':');
            if (colon < 0) continue;
            String key = item.substring(0, colon);
            String[] v = item.substring(colon + 1).split(",");
            if (v.length != 3) continue;
            for (int i = 0; i < NAMES.length; i++) {
                if (NAMES[i].equals(key)) {
                    try {
                        float x = Float.parseFloat(v[0]);
                        float y = Float.parseFloat(v[1]);
                        float r = Float.parseFloat(v[2]);
                        if (x >= 0f && x <= 1f && y >= 0f && y <= 1f && r > 0.01f && r < 0.30f) {
                            pos[i] = new float[]{x, y, r};
                            custom[i] = true;
                        }
                    } catch (NumberFormatException ignored) {
                    }
                    break;
                }
            }
        }
        // Rescale saved ABXY and ZL/L, ZR/R group spacing when NX_TOUCH_SIZE changed since NX_TOUCH_LAYOUT was saved.
        float ratio = sizeScale / Math.max(0.50f, savedScale);
        if (Math.abs(ratio - 1f) > 0.005f) {
            if (custom[IDX_A] && custom[IDX_B] && custom[IDX_X] && custom[IDX_Y]) {
                float cx = (pos[IDX_A][0] + pos[IDX_B][0] + pos[IDX_X][0] + pos[IDX_Y][0]) * 0.25f;
                float cy = (pos[IDX_A][1] + pos[IDX_B][1] + pos[IDX_X][1] + pos[IDX_Y][1]) * 0.25f;
                for (int k = IDX_A; k <= IDX_Y; k++) {
                    pos[k][0] = Math.max(0.03f, Math.min(0.97f, cx + (pos[k][0] - cx) * ratio));
                    pos[k][1] = Math.max(0.04f, Math.min(0.96f, cy + (pos[k][1] - cy) * ratio));
                }
            }
            if (custom[IDX_ZL] && custom[IDX_L]) {
                float mx = 0.5f * (pos[IDX_ZL][0] + pos[IDX_L][0]);
                float my = 0.5f * (pos[IDX_ZL][1] + pos[IDX_L][1]);
                pos[IDX_ZL][0] = Math.max(0.03f, Math.min(0.97f, mx + (pos[IDX_ZL][0] - mx) * ratio));
                pos[IDX_L][0] = Math.max(0.03f, Math.min(0.97f, mx + (pos[IDX_L][0] - mx) * ratio));
                pos[IDX_ZL][1] = Math.max(0.04f, Math.min(0.96f, my + (pos[IDX_ZL][1] - my) * ratio));
                pos[IDX_L][1] = Math.max(0.04f, Math.min(0.96f, my + (pos[IDX_L][1] - my) * ratio));
            }
            if (custom[IDX_ZR] && custom[IDX_R]) {
                float mx = 0.5f * (pos[IDX_ZR][0] + pos[IDX_R][0]);
                float my = 0.5f * (pos[IDX_ZR][1] + pos[IDX_R][1]);
                pos[IDX_ZR][0] = Math.max(0.03f, Math.min(0.97f, mx + (pos[IDX_ZR][0] - mx) * ratio));
                pos[IDX_R][0] = Math.max(0.03f, Math.min(0.97f, mx + (pos[IDX_R][0] - mx) * ratio));
                pos[IDX_ZR][1] = Math.max(0.04f, Math.min(0.96f, my + (pos[IDX_ZR][1] - my) * ratio));
                pos[IDX_R][1] = Math.max(0.04f, Math.min(0.96f, my + (pos[IDX_R][1] - my) * ratio));
            }
        }
    }

    void parseHidden(String raw) {
        for (int i = 0; i < NAMES.length; i++) hidden[i] = false;
        if (raw == null || raw.trim().isEmpty()) return;
        Set<String> set = new HashSet<>();
        for (String tok : raw.split("[,;]")) {
            String k = tok.trim();
            if (!k.isEmpty()) set.add(k);
        }
        for (int i = 0; i < NAMES.length; i++) {
            hidden[i] = set.contains(NAMES[i]);
        }
    }

    String serializeLayout() {
        StringBuilder s = new StringBuilder();
        for (int i = 0; i < NAMES.length; i++) {
            if (s.length() > 0) s.append(';');
            s.append(String.format(Locale.US, "%s:%.4f,%.4f,%.4f", NAMES[i], pos[i][0], pos[i][1], pos[i][2]));
        }
        return s.toString();
    }

    String serializeHidden() {
        StringBuilder s = new StringBuilder();
        for (int i = 0; i < NAMES.length; i++) {
            if (!hidden[i]) continue;
            if (s.length() > 0) s.append(',');
            s.append(NAMES[i]);
        }
        return s.toString();
    }

    int dp(int v) { return Math.round(v * getResources().getDisplayMetrics().density); }

    final class EditorView extends View {
        final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        final Paint innerStroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        final Paint dashStroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        final Path tmpPath = new Path();
        final Path pipPath = new Path();
        final RectF tmpRect = new RectF();

        int dragIdx = -1;
        boolean draggingGroup = false;
        boolean movedDuringDrag = false;
        float lastX, lastY;
        float dragBaseX, dragBaseY;
        float[][] dragStartPos;

        EditorView(Context c) {
            super(c);
            dashStroke.setStyle(Paint.Style.STROKE);
            dashStroke.setPathEffect(new DashPathEffect(new float[]{10f, 8f}, 0f));
        }

        float radiusPx(int i) {
            return pos[i][2] * ((i == IDX_STICK || i == IDX_SHOT) ? 1f : sizeScale) * getHeight();
        }

        float halfW(int i) {
            float r = radiusPx(i);
            int k = KINDS[i];
            if (k == KIND_BUMPER || k == KIND_TRIGGER_L || k == KIND_TRIGGER_R) return r * 1.85f;
            if (k == KIND_UTILITY) return r * 1.42f;
            return r;
        }

        float halfH(int i) {
            float r = radiusPx(i);
            int k = KINDS[i];
            if (k == KIND_BUMPER) return r * 0.86f;
            if (k == KIND_TRIGGER_L || k == KIND_TRIGGER_R) return r * 0.88f;
            if (k == KIND_UTILITY) return r * 0.82f;
            return r;
        }

        boolean overlaps(int i) {
            if (!isItemActive(i) || hidden[i]) return false;
            float w = getWidth(), h = getHeight();
            float xi = pos[i][0] * w, yi = pos[i][1] * h;
            float hwi = halfW(i) * 0.94f, hhi = halfH(i) * 0.94f;
            for (int j = 0; j < NAMES.length; j++) {
                if (j == i || !isItemActive(j) || hidden[j]) continue;
                if (groupAbxy && isAbxy(i) && isAbxy(j)) continue;
                float xj = pos[j][0] * w, yj = pos[j][1] * h;
                float hwj = halfW(j) * 0.94f, hhj = halfH(j) * 0.94f;
                if (Math.abs(xi - xj) < (hwi + hwj) && Math.abs(yi - yj) < (hhi + hhj)) {
                    if (KINDS[i] == KIND_CIRCLE && KINDS[j] == KIND_CIRCLE) {
                        if (Math.hypot(xi - xj, yi - yj) < (radiusPx(i) + radiusPx(j)) * 0.96f) return true;
                    } else {
                        return true;
                    }
                }
            }
            return false;
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float d = P5Theme.dp(getContext(), 1f);

            // 1. Faint 16:9 game viewport frame so players see where 16:9 HUD sits on 20:9 displays
            float gameW = Math.min(w, h * (16f / 9f));
            float gx0 = (w - gameW) * 0.5f;
            dashStroke.setStrokeWidth(1.0f * d);
            dashStroke.setColor(Color.argb(46, 246, 245, 240));
            c.drawRect(gx0, 1f, gx0 + gameW, h - 1f, dashStroke);

            // 2. Subtle silver alignment grid (density matches snap mode)
            int cols = (snapMode == 1) ? 20 : 10;
            int rows = (snapMode == 1) ? 12 : 6;
            stroke.setStyle(Paint.Style.STROKE);
            stroke.setStrokeWidth(0.75f * d);
            stroke.setColor(Color.argb(snapMode == 0 ? 18 : 34, 184, 184, 194));
            for (int i = 1; i < cols; i++) c.drawLine(w * i / cols, 0, w * i / cols, h, stroke);
            for (int j = 1; j < rows; j++) c.drawLine(0, h * j / rows, w, h * j / rows, stroke);
            stroke.setColor(Color.argb(52, 184, 184, 194));
            c.drawLine(w * 0.5f, 0, w * 0.5f, h, stroke);
            c.drawLine(0, h * 0.5f, w, h * 0.5f, stroke);

            // Alignment guide highlight when dragging
            if (dragIdx >= 0) {
                float cx = pos[dragIdx][0] * w, cy = pos[dragIdx][1] * h;
                stroke.setColor(Color.argb(120, 190, 42, 54));
                stroke.setStrokeWidth(1.0f * d);
                if (Math.abs(pos[dragIdx][0] - 0.5f) < 0.008f) c.drawLine(w * 0.5f, 0, w * 0.5f, h, stroke);
                if (Math.abs(pos[dragIdx][1] - 0.5f) < 0.008f) c.drawLine(0, h * 0.5f, w, h * 0.5f, stroke);
                c.drawLine(cx, 0, cx, h, dashStroke);
                c.drawLine(0, cy, w, cy, dashStroke);
            }

            // 3. Draw every control with 1:1 WYSIWYG shapes matching overlay.frag
            for (int i = 0; i < NAMES.length; i++) {
                if (!isItemActive(i)) continue;
                drawControl(c, i, w, h, d);
            }
        }

        void drawControl(Canvas c, int i, float w, float h, float d) {
            float cx = pos[i][0] * w;
            float cy = pos[i][1] * h;
            float r = radiusPx(i);
            boolean isSel = (i == selected) || (groupAbxy && isAbxy(i) && isAbxy(selected));
            boolean isHeld = (i == dragIdx) || (draggingGroup && isAbxy(i));
            boolean isBad = overlaps(i);
            boolean isHid = hidden[i];

            float alphaMul = isHid ? 0.25f : 1.0f;
            int fillCol;
            if (isBad) {
                fillCol = Color.argb(Math.round(145 * alphaMul), 160, 128, 12);
            } else if (isHeld) {
                fillCol = Color.argb(Math.round(125 * alphaMul), 190, 42, 54);
            } else if (isSel) {
                fillCol = Color.argb(Math.round(165 * alphaMul), 34, 18, 22);
            } else {
                fillCol = Color.argb(Math.round(165 * alphaMul), 10, 10, 13);
            }
            int rimCol = isBad ? P5Theme.ACID_YELLOW
                    : isHeld ? P5Theme.PAPER_WHITE
                    : isSel ? Color.rgb(190, 42, 54)
                    : Color.argb(Math.round(200 * alphaMul), 184, 184, 194);
            int labelCol = Color.argb(Math.round(240 * alphaMul), 246, 245, 240);

            fill.setStyle(Paint.Style.FILL);
            fill.setColor(fillCol);
            stroke.setStyle(Paint.Style.STROKE);
            stroke.setStrokeWidth((isSel || isHeld ? 2.0f : 1.35f) * d);
            stroke.setColor(rimCol);

            int k = KINDS[i];
            if (k == KIND_BUMPER || k == KIND_TRIGGER_L || k == KIND_TRIGGER_R) {
                float hw = r * 1.85f;
                float hh = (k == KIND_BUMPER ? 0.86f : 0.88f) * r;
                tmpRect.set(cx - hw, cy - hh, cx + hw, cy + hh);
                float[] radii;
                if (k == KIND_BUMPER) {
                    float cr = 0.36f * r;
                    radii = new float[]{cr, cr, cr, cr, cr, cr, cr, cr};
                } else if (k == KIND_TRIGGER_L) {
                    radii = new float[]{0.88f * r, 0.88f * r, 0.32f * r, 0.32f * r,
                            0.24f * r, 0.24f * r, 0.24f * r, 0.24f * r};
                } else {
                    radii = new float[]{0.32f * r, 0.32f * r, 0.88f * r, 0.88f * r,
                            0.24f * r, 0.24f * r, 0.24f * r, 0.24f * r};
                }
                tmpPath.reset();
                tmpPath.addRoundRect(tmpRect, radii, Path.Direction.CW);
                c.drawPath(tmpPath, fill);
                c.drawPath(tmpPath, stroke);
                drawLabel(c, LABELS[i], cx, cy, r * 0.78f, labelCol);
            } else if (k == KIND_DPAD) {
                float armW = 0.37f * r;
                float armL = 0.96f * r;
                float cr = 0.14f * r;
                float gapY = 0.048f * 1.41421356f * r;
                float sideStart = armW + gapY;

                tmpPath.reset();
                tmpPath.moveTo(0f, -gapY);
                tmpPath.lineTo(-armW, -sideStart);
                tmpPath.lineTo(-armW, -armL + cr);
                tmpPath.quadTo(-armW, -armL, -armW + cr, -armL);
                tmpPath.lineTo(armW - cr, -armL);
                tmpPath.quadTo(armW, -armL, armW, -armL + cr);
                tmpPath.lineTo(armW, -sideStart);
                tmpPath.close();

                for (int arm = 0; arm < 4; arm++) {
                    c.save();
                    c.translate(cx, cy);
                    c.rotate(arm * 90f);
                    c.drawPath(tmpPath, fill);
                    c.drawPath(tmpPath, stroke);
                    pipPath.reset();
                    float py = -0.65f * r;
                    float ps = 0.095f * r;
                    pipPath.moveTo(0f, py - ps);
                    pipPath.lineTo(-ps * 0.88f, py + ps * 0.72f);
                    pipPath.lineTo(ps * 0.88f, py + ps * 0.72f);
                    pipPath.close();
                    textPaint.setStyle(Paint.Style.FILL);
                    textPaint.setColor(labelCol);
                    c.drawPath(pipPath, textPaint);
                    c.restore();
                }
            } else if (k == KIND_OCTAGON) {
                drawOctagonPath(tmpPath, cx, cy, r * 0.90f);
                c.drawPath(tmpPath, fill);
                c.drawPath(tmpPath, stroke);
                drawOctagonPath(tmpPath, cx, cy, r * 0.75f);
                innerStroke.setStyle(Paint.Style.STROKE);
                innerStroke.setStrokeWidth(0.85f * d);
                innerStroke.setColor(isSel ? Color.argb(Math.round(180 * alphaMul), 246, 245, 240)
                        : Color.argb(Math.round(135 * alphaMul), 184, 184, 194));
                c.drawPath(tmpPath, innerStroke);
                drawLabel(c, LABELS[i], cx, cy, r * 0.62f, labelCol);
            } else if (k == KIND_UTILITY) {
                float hw = r * 1.42f, hh = r * 0.82f;
                tmpRect.set(cx - hw, cy - hh, cx + hw, cy + hh);
                c.drawRoundRect(tmpRect, hh, hh, fill);
                c.drawRoundRect(tmpRect, hh, hh, stroke);
                textPaint.setStyle(Paint.Style.FILL);
                textPaint.setColor(labelCol);
                float barL = 0.46f * r, barT = 0.11f * r;
                c.drawRoundRect(cx - barL, cy - barT, cx + barL, cy + barT, barT * 0.3f, barT * 0.3f, textPaint);
                if ("+".equals(LABELS[i])) {
                    c.drawRoundRect(cx - barT, cy - barL, cx + barT, cy + barL, barT * 0.3f, barT * 0.3f, textPaint);
                }
            } else if (k == KIND_STICK) {
                fill.setColor(Color.argb(Math.round(95 * alphaMul), 10, 10, 13));
                c.drawCircle(cx, cy, r, fill);
                c.drawCircle(cx, cy, r, stroke);
                textPaint.setStyle(Paint.Style.FILL);
                textPaint.setColor(Color.argb(Math.round(195 * alphaMul), 246, 245, 240));
                float tkL = r * 0.10f, tkT = r * 0.018f, tkOff = r * 0.86f;
                c.drawRect(cx + tkOff - tkL, cy - tkT, cx + tkOff + tkL, cy + tkT, textPaint);
                c.drawRect(cx - tkOff - tkL, cy - tkT, cx - tkOff + tkL, cy + tkT, textPaint);
                c.drawRect(cx - tkT, cy + tkOff - tkL, cx + tkT, cy + tkOff + tkL, textPaint);
                c.drawRect(cx - tkT, cy - tkOff - tkL, cx + tkT, cy - tkOff + tkL, textPaint);
                float capR = r * 0.44f;
                fill.setColor(isHeld ? Color.argb(135, 190, 42, 54)
                        : Color.argb(Math.round(170 * alphaMul), 26, 26, 32));
                c.drawCircle(cx, cy, capR, fill);
                c.drawCircle(cx, cy, capR, stroke);
                innerStroke.setStyle(Paint.Style.STROKE);
                innerStroke.setStrokeWidth(0.85f * d);
                innerStroke.setColor(rimCol);
                c.drawCircle(cx, cy, capR * 0.60f, innerStroke);
            } else if (k == KIND_CAMERA) {
                float icx = Math.round(cx);
                float icy = Math.round(cy);
                c.drawCircle(icx, icy, r, fill);
                c.drawCircle(icx, icy, r, stroke);
                // 1:1 WYSIWYG camera silhouette matching overlay.frag kind == 9u
                textPaint.setStyle(Paint.Style.FILL);
                textPaint.setColor(labelCol);
                tmpRect.set(icx - 0.48f * r, icy + 0.04f * r - 0.29f * r,
                        icx + 0.48f * r, icy + 0.04f * r + 0.29f * r);
                c.drawRoundRect(tmpRect, 0.09f * r, 0.09f * r, textPaint);
                tmpRect.set(icx - 0.19f * r, icy - 0.25f * r - 0.09f * r,
                        icx + 0.19f * r, icy - 0.25f * r + 0.09f * r);
                c.drawRoundRect(tmpRect, 0.05f * r, 0.05f * r, textPaint);
                fill.setColor(Color.rgb(14, 14, 18));
                c.drawCircle(icx, icy + 0.04f * r, 0.18f * r, fill);
                c.drawCircle(icx, icy + 0.04f * r, 0.095f * r, textPaint);
            } else {
                c.drawCircle(cx, cy, r, fill);
                c.drawCircle(cx, cy, r, stroke);
                drawLabel(c, LABELS[i], cx, cy, r * 0.72f, labelCol);
            }
        }

        void drawOctagonPath(Path out, float cx, float cy, float a) {
            float k = a * 0.41421356f;
            out.reset();
            out.moveTo(cx - k, cy - a);
            out.lineTo(cx + k, cy - a);
            out.lineTo(cx + a, cy - k);
            out.lineTo(cx + a, cy + k);
            out.lineTo(cx + k, cy + a);
            out.lineTo(cx - k, cy + a);
            out.lineTo(cx - a, cy + k);
            out.lineTo(cx - a, cy - k);
            out.close();
        }

        void drawLabel(Canvas c, String label, float cx, float cy, float textSize, int color) {
            textPaint.setStyle(Paint.Style.FILL);
            textPaint.setTypeface(P5Theme.condensedBold());
            textPaint.setColor(color);
            textPaint.setTextAlign(Paint.Align.CENTER);
            textPaint.setTextSize(textSize);
            c.drawText(label, cx, cy - (textPaint.ascent() + textPaint.descent()) * 0.5f, textPaint);
        }

        int hitTest(float x, float y) {
            float w = getWidth(), h = getHeight();
            int best = -1;
            float bestScore = 1e9f;
            for (int i = 0; i < NAMES.length; i++) {
                if (!isItemActive(i)) continue;
                float cx = pos[i][0] * w, cy = pos[i][1] * h;
                float hw = halfW(i), hh = halfH(i);
                float dx = Math.abs(x - cx) / hw;
                float dy = Math.abs(y - cy) / hh;
                float score = (KINDS[i] == KIND_CIRCLE || KINDS[i] == KIND_STICK || KINDS[i] == KIND_DPAD
                        || KINDS[i] == KIND_OCTAGON || KINDS[i] == KIND_CAMERA)
                        ? (float) Math.hypot(dx, dy)
                        : Math.max(dx, dy);
                if (score < 1.25f && score < bestScore) {
                    bestScore = score;
                    best = i;
                }
            }
            return best;
        }

        float snapVal(float v) {
            if (snapMode == 0) return v;
            float step = (snapMode == 1) ? 0.025f : 0.05f;
            return Math.round(v / step) * step;
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return true;
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: {
                    dragIdx = hitTest(e.getX(), e.getY());
                    movedDuringDrag = false;
                    if (dragIdx >= 0) {
                        P5Feedback.tick(getContext());
                        selected = dragIdx;
                        draggingGroup = groupAbxy && isAbxy(dragIdx);
                        lastX = e.getX();
                        lastY = e.getY();
                        dragBaseX = pos[dragIdx][0];
                        dragBaseY = pos[dragIdx][1];
                        dragStartPos = new float[NAMES.length][];
                        for (int i = 0; i < NAMES.length; i++) dragStartPos[i] = pos[i].clone();
                    } else {
                        selected = -1;
                        draggingGroup = false;
                    }
                    refreshInspector();
                    invalidate();
                    return true;
                }
                case MotionEvent.ACTION_MOVE: {
                    if (dragIdx < 0) return true;
                    float rawDx = (e.getX() - lastX) / w;
                    float rawDy = (e.getY() - lastY) / h;
                    if (!movedDuringDrag && Math.hypot(e.getX() - lastX, e.getY() - lastY) > dp(4)) {
                        pushUndo();
                        movedDuringDrag = true;
                        refreshToolbar();
                    }
                    float targetX = snapVal(dragBaseX + rawDx);
                    float targetY = snapVal(dragBaseY + rawDy);
                    float dx = targetX - dragStartPos[dragIdx][0];
                    float dy = targetY - dragStartPos[dragIdx][1];

                    for (int i = 0; i < NAMES.length; i++) {
                        boolean inSet = draggingGroup ? isAbxy(i) : (i == dragIdx);
                        if (!inSet) continue;
                        float rx = halfW(i) / w;
                        float ry = halfH(i) / h;
                        dx = Math.max(rx - dragStartPos[i][0], Math.min(1f - rx - dragStartPos[i][0], dx));
                        dy = Math.max(ry - dragStartPos[i][1], Math.min(1f - ry - dragStartPos[i][1], dy));
                    }
                    for (int i = 0; i < NAMES.length; i++) {
                        boolean inSet = draggingGroup ? isAbxy(i) : (i == dragIdx);
                        if (!inSet) continue;
                        pos[i][0] = dragStartPos[i][0] + dx;
                        pos[i][1] = dragStartPos[i][1] + dy;
                    }
                    refreshInspector();
                    invalidate();
                    return true;
                }
                default:
                    dragIdx = -1;
                    draggingGroup = false;
                    invalidate();
                    return true;
            }
        }
    }
}
