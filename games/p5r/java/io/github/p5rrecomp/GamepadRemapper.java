package io.github.p5rrecomp;

import android.animation.ValueAnimator;
import android.app.Activity;
import android.app.Dialog;
import android.content.Context;
import android.content.DialogInterface;
import android.graphics.Bitmap;
import android.graphics.BitmapShader;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.os.Build;
import android.text.TextUtils;
import android.view.DisplayCutout;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.animation.DecelerateInterpolator;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Dedicated full-screen AAA Persona 5 Royal themed Physical Controller Remapper & Shortcut Studio.
 * Features an authentic Nintendo Switch Pro Controller Canvas blueprint, multi-layer P5R tactical
 * shortcut combo link graphics, clean non-distracting selection highlighting (no live test clutter),
 * edge-to-edge sticky immersive display (zero navigation bar popup), and full controller navigation.
 */
final class GamepadRemapper {

    static final String KEY_MAP = "NX_GAMEPAD_MAP";
    static final String KEY_SHORTCUT_QM = "NX_SHORTCUT_QM";
    static final String KEY_SHORTCUT_SHOT = "NX_SHORTCUT_SHOT";

    static final String DEFAULT_QM = KeyEvent.KEYCODE_BUTTON_SELECT + "+" + KeyEvent.KEYCODE_BUTTON_START;
    static final String DEFAULT_SHOT = KeyEvent.KEYCODE_BUTTON_SELECT + "+" + KeyEvent.KEYCODE_BUTTON_R1;

    static final String[] ACTIONS = {
            "A", "B", "X", "Y",
            "L", "R", "ZL", "ZR",
            "PLUS", "MINUS", "L3", "R3",
            "UP", "DOWN", "LEFT", "RIGHT"
    };

    private static final String[] SHORT_TAGS = {
            "A", "B", "X", "Y",
            "L", "R", "ZL", "ZR",
            "+", "-", "L3", "R3",
            "UP", "DN", "LT", "RT"
    };

    private static final String[] ACTION_LABELS_EN = {
            "A - Confirm / Interact", "B - Back / Cancel", "X - Menu / Rush", "Y - Special / Persona",
            "L - Left Bumper", "R - Right Bumper", "ZL - Third Eye / Trigger", "ZR - Gun / Trigger",
            "+ (Start / Pause)", "- (Select / Assist)", "L3 - Left Stick Press", "R3 - Right Stick Press",
            "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right"
    };

    private static final String[] ACTION_LABELS_ES = {
            "A - Confirmar / Interactuar", "B - Atras / Cancelar", "X - Menu / Asalto", "Y - Especial / Persona",
            "L - Boton Superior Izq.", "R - Boton Superior Der.", "ZL - Tercer Ojo / Gatillo", "ZR - Disparo / Gatillo",
            "+ (Start / Pausa)", "- (Select / Asistencia)", "L3 - Pulsar Palanca Izq.", "R3 - Pulsar Palanca Der.",
            "Cruceta Arriba", "Cruceta Abajo", "Cruceta Izquierda", "Cruceta Derecha"
    };

    interface Callback {
        void onApply(Map<String, String> updates);
    }

    private static BitmapShader sRedHalftone;

    private GamepadRemapper() {}

    static int[] defaultCodes(boolean xboxLayout) {
        return new int[] {
                xboxLayout ? KeyEvent.KEYCODE_BUTTON_A : KeyEvent.KEYCODE_BUTTON_B,
                xboxLayout ? KeyEvent.KEYCODE_BUTTON_B : KeyEvent.KEYCODE_BUTTON_A,
                xboxLayout ? KeyEvent.KEYCODE_BUTTON_X : KeyEvent.KEYCODE_BUTTON_Y,
                xboxLayout ? KeyEvent.KEYCODE_BUTTON_Y : KeyEvent.KEYCODE_BUTTON_X,
                KeyEvent.KEYCODE_BUTTON_L1,
                KeyEvent.KEYCODE_BUTTON_R1,
                KeyEvent.KEYCODE_BUTTON_L2,
                KeyEvent.KEYCODE_BUTTON_R2,
                KeyEvent.KEYCODE_BUTTON_START,
                KeyEvent.KEYCODE_BUTTON_SELECT,
                KeyEvent.KEYCODE_BUTTON_THUMBL,
                KeyEvent.KEYCODE_BUTTON_THUMBR,
                KeyEvent.KEYCODE_DPAD_UP,
                KeyEvent.KEYCODE_DPAD_DOWN,
                KeyEvent.KEYCODE_DPAD_LEFT,
                KeyEvent.KEYCODE_DPAD_RIGHT
        };
    }

    static int[] parseMap(String mapStr, boolean xboxLayout) {
        int[] codes = defaultCodes(xboxLayout);
        if (mapStr == null || mapStr.trim().isEmpty()) return codes;
        String[] parts = mapStr.split(";");
        for (String p : parts) {
            int eq = p.indexOf('=');
            if (eq <= 0 || eq + 1 >= p.length()) continue;
            String act = p.substring(0, eq).trim();
            int code;
            try {
                code = Integer.parseInt(p.substring(eq + 1).trim());
            } catch (NumberFormatException ignored) {
                continue;
            }
            if (code <= 0) continue;
            for (int i = 0; i < ACTIONS.length; i++) {
                if (ACTIONS[i].equals(act)) {
                    codes[i] = code;
                    break;
                }
            }
        }
        return codes;
    }

    static String serializeMap(int[] codes) {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < ACTIONS.length && i < codes.length; i++) {
            if (i > 0) sb.append(';');
            sb.append(ACTIONS[i]).append('=').append(codes[i]);
        }
        return sb.toString();
    }

    static int[] parseShortcut(String val, String defVal) {
        String s = (val == null || val.trim().isEmpty()) ? defVal : val.trim();
        if ("none".equalsIgnoreCase(s) || "off".equalsIgnoreCase(s) || "0".equals(s)) {
            return new int[] {0, 0};
        }
        int plus = s.indexOf('+');
        try {
            if (plus > 0) {
                int a = Integer.parseInt(s.substring(0, plus).trim());
                int b = Integer.parseInt(s.substring(plus + 1).trim());
                if (a > 0 && b > 0 && a != b) return new int[] {a, b};
                if (a > 0) return new int[] {a, 0};
            } else {
                int a = Integer.parseInt(s);
                if (a > 0) return new int[] {a, 0};
            }
        } catch (NumberFormatException ignored) {
        }
        return parseShortcut(defVal, "none");
    }

    static String serializeShortcut(int a, int b) {
        if (a <= 0) return "none";
        if (b > 0 && b != a) return a + "+" + b;
        return String.valueOf(a);
    }

    static String keyName(int code) {
        switch (code) {
            case KeyEvent.KEYCODE_BUTTON_A: return "A";
            case KeyEvent.KEYCODE_BUTTON_B: return "B";
            case KeyEvent.KEYCODE_BUTTON_X: return "X";
            case KeyEvent.KEYCODE_BUTTON_Y: return "Y";
            case KeyEvent.KEYCODE_BUTTON_L1: return "L1";
            case KeyEvent.KEYCODE_BUTTON_R1: return "R1";
            case KeyEvent.KEYCODE_BUTTON_L2: return "L2";
            case KeyEvent.KEYCODE_BUTTON_R2: return "R2";
            case KeyEvent.KEYCODE_BUTTON_THUMBL: return "L3";
            case KeyEvent.KEYCODE_BUTTON_THUMBR: return "R3";
            case KeyEvent.KEYCODE_BUTTON_START: return "START";
            case KeyEvent.KEYCODE_BUTTON_SELECT: return "SELECT";
            case KeyEvent.KEYCODE_BUTTON_MODE: return "HOME";
            case KeyEvent.KEYCODE_DPAD_UP: return "D-UP";
            case KeyEvent.KEYCODE_DPAD_DOWN: return "D-DOWN";
            case KeyEvent.KEYCODE_DPAD_LEFT: return "D-LEFT";
            case KeyEvent.KEYCODE_DPAD_RIGHT: return "D-RIGHT";
            case KeyEvent.KEYCODE_BUTTON_C: return "BTN C";
            case KeyEvent.KEYCODE_BUTTON_Z: return "BTN Z";
            case KeyEvent.KEYCODE_MEDIA_RECORD: return "SHARE";
            case KeyEvent.KEYCODE_SYSRQ: return "CAPTURE";
            default: {
                String raw = KeyEvent.keyCodeToString(code);
                if (raw.startsWith("KEYCODE_BUTTON_")) return "BTN " + raw.substring("KEYCODE_BUTTON_".length());
                if (raw.startsWith("KEYCODE_")) return raw.substring("KEYCODE_".length());
                return "#" + code;
            }
        }
    }

    static String formatShortcut(String val, String defVal, boolean spanish) {
        int[] sc = parseShortcut(val, defVal);
        if (sc[0] <= 0) return spanish ? "DESACTIVADO" : "OFF";
        if (sc[1] > 0) return keyName(sc[0]) + " + " + keyName(sc[1]);
        return keyName(sc[0]);
    }

    static String formatSummary(Map<String, String> config, boolean spanish) {
        String qm = formatShortcut(config.get(KEY_SHORTCUT_QM), DEFAULT_QM, spanish);
        String shot = formatShortcut(config.get(KEY_SHORTCUT_SHOT), DEFAULT_SHOT, spanish);
        String customMap = config.get(KEY_MAP);
        boolean hasCustom = customMap != null && !customMap.trim().isEmpty();
        String base = (spanish ? "Menu: " : "Quick Menu: ") + qm
                + (spanish ? " | Captura: " : " | Shot: ") + shot;
        if (hasCustom) base += spanish ? " | Mapa personalizado" : " | Custom map";
        return base;
    }

    private static BitmapShader ensureRedHalftone() {
        if (sRedHalftone != null) return sRedHalftone;
        Bitmap bm = Bitmap.createBitmap(12, 12, Bitmap.Config.ARGB_8888);
        Canvas cv = new Canvas(bm);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setColor(Color.argb(92, 65, 0, 10));
        cv.drawCircle(3f, 3f, 1.8f, p);
        cv.drawCircle(9f, 9f, 1.8f, p);
        sRedHalftone = new BitmapShader(bm, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT);
        return sRedHalftone;
    }

    private static boolean isIgnoredCaptureKey(int code) {
        return code <= 0
                || code == KeyEvent.KEYCODE_VOLUME_UP
                || code == KeyEvent.KEYCODE_VOLUME_DOWN
                || code == KeyEvent.KEYCODE_VOLUME_MUTE
                || code == KeyEvent.KEYCODE_POWER
                || code == KeyEvent.KEYCODE_HOME
                || code == KeyEvent.KEYCODE_APP_SWITCH;
    }

    private static int detectAxisCode(MotionEvent e) {
        if ((e.getSource() & InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK) return 0;
        float lt = Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE));
        float rt = Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS));
        if (lt > 0.55f) return KeyEvent.KEYCODE_BUTTON_L2;
        if (rt > 0.55f) return KeyEvent.KEYCODE_BUTTON_R2;
        float hx = e.getAxisValue(MotionEvent.AXIS_HAT_X);
        float hy = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        if (hx < -0.55f) return KeyEvent.KEYCODE_DPAD_LEFT;
        if (hx > 0.55f) return KeyEvent.KEYCODE_DPAD_RIGHT;
        if (hy < -0.55f) return KeyEvent.KEYCODE_DPAD_UP;
        if (hy > 0.55f) return KeyEvent.KEYCODE_DPAD_DOWN;
        return 0;
    }

    static void show(final Activity act, final Map<String, String> config,
                     final boolean spanish, final boolean immersive, final Callback cb) {
        if (act == null || act.isFinishing()) return;
        new RemapperSession(act, config, spanish, cb).open();
    }

    // ---- Full-screen AAA Controller Remapper Page Session ----

    private static final class RemapperSession {
        private final Activity act;
        private final boolean spanish;
        private final boolean xboxLayout;
        private final Callback cb;

        private final int[] codes;
        private boolean mapCustomized;
        private final int[] qmSc;
        private final int[] shotSc;

        private Dialog dialog;
        private FrameLayout root;
        private LinearLayout stageContent;
        private P5TabButton tabButtons;
        private P5TabButton tabShortcuts;
        private SwitchProBlueprintView blueprint;
        private ScrollView listScroll;
        private LinearLayout listContainer;
        private TextView profileBadge;

        // Pulsing in-stage Awaiting-Input capture overlay
        private FrameLayout captureOverlay;
        private P5CaptureCard captureCard;
        private TextView captureTitleTv;
        private TextView captureTargetTv;
        private TextView captureHintTv;
        private TextView captureHeldBadge;
        private P5Views.SlashButton captureDisableBtn;
        private ValueAnimator pulseAnim;

        private final List<P5BindRowView> buttonRows = new ArrayList<>();
        private final List<P5BindRowView> shortcutRows = new ArrayList<>();

        private int activeTab = 0; // 0 = GAMEPAD BUTTONS, 1 = APP SHORTCUTS
        private int selectedBtnIdx = 0;
        private int selectedScIdx = 0;
        private boolean listening = false;
        private boolean listeningChord = false;
        private int listeningTargetIdx = -1;
        private int chordFirstCode = 0;
        private boolean stickNavLockY = false;

        RemapperSession(Activity act, Map<String, String> config, boolean spanish, Callback cb) {
            this.act = act;
            this.spanish = spanish;
            this.cb = cb;
            this.xboxLayout = "1".equals(config.get("NX_GAMEPAD_LAYOUT"));
            this.codes = parseMap(config.get(KEY_MAP), xboxLayout);
            this.mapCustomized = config.get(KEY_MAP) != null && !config.get(KEY_MAP).trim().isEmpty();
            this.qmSc = parseShortcut(config.get(KEY_SHORTCUT_QM), DEFAULT_QM);
            this.shotSc = parseShortcut(config.get(KEY_SHORTCUT_SHOT), DEFAULT_SHOT);
        }

        private String t(String es, String en) {
            return spanish ? es : en;
        }

        private int dp(float v) {
            return P5Theme.dpx(act, v);
        }

        void open() {
            P5Theme.initFonts(act);
            // Fullscreen no-title-bar theme eliminates default dialog padding and prevents the nav bar slip.
            dialog = new Dialog(act, android.R.style.Theme_Black_NoTitleBar_Fullscreen) {
                @Override
                public boolean dispatchKeyEvent(KeyEvent event) {
                    if (handleKeyEvent(event)) return true;
                    return super.dispatchKeyEvent(event);
                }

                @Override
                public boolean dispatchGenericMotionEvent(MotionEvent event) {
                    if (handleMotionEvent(event)) return true;
                    return super.dispatchGenericMotionEvent(event);
                }

                @Override
                public void onWindowFocusChanged(boolean hasFocus) {
                    super.onWindowFocusChanged(hasFocus);
                    if (hasFocus) QuickMenuOverlay.applyImmersive(getWindow());
                }
            };
            dialog.requestWindowFeature(Window.FEATURE_NO_TITLE);
            dialog.setCancelable(true);

            root = new FrameLayout(act);
            P5StageBackdrop backdrop = new P5StageBackdrop(act);
            root.addView(backdrop, new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

            stageContent = new LinearLayout(act);
            stageContent.setOrientation(LinearLayout.VERTICAL);
            stageContent.setPadding(dp(18), dp(12), dp(18), dp(10));

            // ---- Top Command Header ----
            LinearLayout topBar = new LinearLayout(act);
            topBar.setOrientation(LinearLayout.HORIZONTAL);
            topBar.setGravity(Gravity.CENTER_VERTICAL);

            P5TitleRibbon titleRibbon = new P5TitleRibbon(act,
                    t("CONFIGURAR MANDO", "CONTROLLER REMAPPER"));
            topBar.addView(titleRibbon, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, dp(36)));

            profileBadge = new TextView(act);
            profileBadge.setTextSize(10f);
            profileBadge.setTypeface(P5Theme.monoBold(), Typeface.BOLD);
            profileBadge.setLetterSpacing(0.06f);
            profileBadge.setPadding(dp(8), dp(3), dp(8), dp(3));
            LinearLayout.LayoutParams pbLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            pbLp.leftMargin = dp(10);
            topBar.addView(profileBadge, pbLp);

            View topSpacer = new View(act);
            topBar.addView(topSpacer, new LinearLayout.LayoutParams(0, 1, 1f));

            tabButtons = new P5TabButton(act, t("01 BOTONES", "01 BUTTONS"), true);
            tabButtons.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    P5Feedback.tab(act);
                    switchTab(0);
                }
            });
            LinearLayout.LayoutParams tbLp = new LinearLayout.LayoutParams(dp(122), dp(34));
            tbLp.rightMargin = dp(6);
            topBar.addView(tabButtons, tbLp);

            tabShortcuts = new P5TabButton(act, t("02 ATAJOS", "02 SHORTCUTS"), false);
            tabShortcuts.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    P5Feedback.tab(act);
                    switchTab(1);
                }
            });
            LinearLayout.LayoutParams tsLp = new LinearLayout.LayoutParams(dp(130), dp(34));
            tsLp.rightMargin = dp(10);
            topBar.addView(tabShortcuts, tsLp);

            P5Views.SlashButton backBtn = new P5Views.SlashButton(act, t("LISTO", "DONE"), true, 34);
            backBtn.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    P5Feedback.confirm(act);
                    dialog.dismiss();
                }
            });
            topBar.addView(backBtn, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, dp(34)));

            LinearLayout.LayoutParams topLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            topLp.bottomMargin = dp(8);
            stageContent.addView(topBar, topLp);

            // ---- Main Two-Zone Split Stage ----
            LinearLayout split = new LinearLayout(act);
            split.setOrientation(LinearLayout.HORIZONTAL);

            // Left Zone: Authentic Switch Pro Controller Interactive Blueprint
            blueprint = new SwitchProBlueprintView(act, new SwitchProBlueprintView.OnHotspotTap() {
                @Override
                public void onTapAction(int actionIdx) {
                    P5Feedback.click(act);
                    if (activeTab != 0) switchTab(0);
                    boolean already = (selectedBtnIdx == actionIdx);
                    selectedBtnIdx = actionIdx;
                    refreshAll();
                    scrollRowIntoView(actionIdx);
                    if (already) {
                        beginCapture(false, actionIdx);
                    }
                }
            });
            LinearLayout.LayoutParams leftLp = new LinearLayout.LayoutParams(
                    0, ViewGroup.LayoutParams.MATCH_PARENT, 0.48f);
            leftLp.rightMargin = dp(12);
            split.addView(blueprint, leftLp);

            // Right Zone: Angled Calling-Card Binding List + Action Footer
            LinearLayout rightCol = new LinearLayout(act);
            rightCol.setOrientation(LinearLayout.VERTICAL);

            listScroll = new ScrollView(act);
            listScroll.setOverScrollMode(View.OVER_SCROLL_NEVER);
            listScroll.setVerticalFadingEdgeEnabled(true);
            listScroll.setFadingEdgeLength(dp(12));

            listContainer = new LinearLayout(act);
            listContainer.setOrientation(LinearLayout.VERTICAL);
            listContainer.setPadding(dp(2), dp(2), dp(2), dp(8));
            listScroll.addView(listContainer);

            rightCol.addView(listScroll, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

            LinearLayout footer = new LinearLayout(act);
            footer.setOrientation(LinearLayout.HORIZONTAL);
            footer.setGravity(Gravity.CENTER_VERTICAL);
            LinearLayout.LayoutParams ftLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            ftLp.topMargin = dp(6);

            P5Views.SlashButton resetBtn = new P5Views.SlashButton(
                    act, t("RESTABLECER", "RESET DEFAULTS"), false, 34);
            resetBtn.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    P5Feedback.cancel(act);
                    int[] defs = defaultCodes(xboxLayout);
                    System.arraycopy(defs, 0, codes, 0, codes.length);
                    mapCustomized = false;
                    int[] dQm = parseShortcut(DEFAULT_QM, DEFAULT_QM);
                    int[] dShot = parseShortcut(DEFAULT_SHOT, DEFAULT_SHOT);
                    qmSc[0] = dQm[0]; qmSc[1] = dQm[1];
                    shotSc[0] = dShot[0]; shotSc[1] = dShot[1];
                    persistNow();
                    refreshAll();
                }
            });
            footer.addView(resetBtn, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, dp(34)));

            TextView hintTv = new TextView(act);
            hintTv.setText(t("Toca un boton o pulsa A para asignar", "Tap a button or press A to rebind"));
            hintTv.setTextColor(P5Theme.MUTED_TEXT);
            hintTv.setTextSize(10.5f);
            hintTv.setTypeface(P5Theme.condensedBold());
            hintTv.setGravity(Gravity.END | Gravity.CENTER_VERTICAL);
            hintTv.setSingleLine(true);
            hintTv.setEllipsize(TextUtils.TruncateAt.END);
            LinearLayout.LayoutParams htLp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
            htLp.leftMargin = dp(10);
            footer.addView(hintTv, htLp);

            rightCol.addView(footer, ftLp);
            split.addView(rightCol, new LinearLayout.LayoutParams(
                    0, ViewGroup.LayoutParams.MATCH_PARENT, 0.52f));

            stageContent.addView(split, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

            root.addView(stageContent, new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

            buildCaptureOverlay();
            root.addView(captureOverlay, new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

            if (Build.VERSION.SDK_INT >= 28) {
                root.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
                    @Override
                    public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
                        int l = dp(18), tPad = dp(12), r = dp(18), b = dp(10);
                        DisplayCutout dc = insets.getDisplayCutout();
                        if (dc != null) {
                            l += dc.getSafeInsetLeft();
                            r += dc.getSafeInsetRight();
                            tPad = Math.max(tPad, dc.getSafeInsetTop() + dp(6));
                            b = Math.max(b, dc.getSafeInsetBottom() + dp(6));
                        }
                        stageContent.setPadding(l, tPad, r, b);
                        return insets;
                    }
                });
            }

            dialog.setContentView(root);
            Window w = dialog.getWindow();
            if (w != null) {
                w.setBackgroundDrawable(new ColorDrawable(Color.rgb(9, 9, 13)));
                w.clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
                w.setLayout(WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT);
                w.setFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN, WindowManager.LayoutParams.FLAG_FULLSCREEN);
                w.addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
                w.setWindowAnimations(0);
                if (Build.VERSION.SDK_INT >= 28) {
                    WindowManager.LayoutParams attr = w.getAttributes();
                    attr.layoutInDisplayCutoutMode =
                            WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
                    w.setAttributes(attr);
                }
                QuickMenuOverlay.applyImmersive(w);
            }

            dialog.setOnDismissListener(new DialogInterface.OnDismissListener() {
                @Override
                public void onDismiss(DialogInterface d) {
                    stopPulse();
                    if (act != null && !act.isFinishing()) {
                        QuickMenuOverlay.applyImmersive(act.getWindow());
                    }
                }
            });

            rebuildList();
            refreshAll();

            stageContent.setAlpha(0f);
            stageContent.setTranslationY(dp(12));
            dialog.show();
            if (w != null) {
                QuickMenuOverlay.applyImmersive(w);
                w.clearFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            }
            stageContent.animate().alpha(1f).translationY(0f)
                    .setDuration(180L)
                    .setInterpolator(new DecelerateInterpolator(1.8f))
                    .start();
        }

        private void buildCaptureOverlay() {
            captureOverlay = new FrameLayout(act);
            captureOverlay.setBackgroundColor(Color.argb(188, 6, 6, 10));
            captureOverlay.setVisibility(View.GONE);
            captureOverlay.setClickable(true);
            captureOverlay.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    cancelCapture();
                }
            });

            captureCard = new P5CaptureCard(act);
            captureCard.setClickable(true);

            LinearLayout inner = new LinearLayout(act);
            inner.setOrientation(LinearLayout.VERTICAL);
            inner.setGravity(Gravity.CENTER_HORIZONTAL);
            inner.setPadding(dp(24), dp(18), dp(24), dp(18));

            captureTitleTv = new TextView(act);
            captureTitleTv.setText(t("ESPERANDO ENTRADA", "AWAITING INPUT"));
            captureTitleTv.setTextColor(P5Theme.ACID_YELLOW);
            captureTitleTv.setTextSize(12f);
            captureTitleTv.setTypeface(P5Theme.condensedBold(), Typeface.BOLD);
            captureTitleTv.setLetterSpacing(0.14f);
            inner.addView(captureTitleTv);

            captureTargetTv = new TextView(act);
            captureTargetTv.setTextColor(P5Theme.PAPER_WHITE);
            captureTargetTv.setTextSize(26f);
            captureTargetTv.setTypeface(P5Theme.posterDisplay());
            captureTargetTv.setLetterSpacing(0.05f);
            captureTargetTv.setGravity(Gravity.CENTER);
            LinearLayout.LayoutParams ttLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            ttLp.topMargin = dp(4);
            inner.addView(captureTargetTv, ttLp);

            captureHeldBadge = new TextView(act);
            captureHeldBadge.setTextColor(P5Theme.INK_BLACK);
            captureHeldBadge.setBackgroundColor(P5Theme.ACID_YELLOW);
            captureHeldBadge.setTextSize(13f);
            captureHeldBadge.setTypeface(P5Theme.monoBold(), Typeface.BOLD);
            captureHeldBadge.setPadding(dp(12), dp(4), dp(12), dp(4));
            captureHeldBadge.setVisibility(View.GONE);
            LinearLayout.LayoutParams hbLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            hbLp.topMargin = dp(8);
            inner.addView(captureHeldBadge, hbLp);

            captureHintTv = new TextView(act);
            captureHintTv.setTextColor(P5Theme.MUTED_TEXT);
            captureHintTv.setTextSize(12.5f);
            captureHintTv.setTypeface(P5Theme.bodyRegular());
            captureHintTv.setGravity(Gravity.CENTER);
            LinearLayout.LayoutParams chLp = new LinearLayout.LayoutParams(
                    dp(340), ViewGroup.LayoutParams.WRAP_CONTENT);
            chLp.topMargin = dp(10);
            chLp.bottomMargin = dp(16);
            inner.addView(captureHintTv, chLp);

            LinearLayout btns = new LinearLayout(act);
            btns.setOrientation(LinearLayout.HORIZONTAL);
            btns.setGravity(Gravity.CENTER);

            captureDisableBtn = new P5Views.SlashButton(act, t("DESACTIVAR", "DISABLE"), false, 36);
            captureDisableBtn.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    finishCapture(0, 0);
                }
            });
            LinearLayout.LayoutParams dbLp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, dp(36));
            dbLp.rightMargin = dp(10);
            btns.addView(captureDisableBtn, dbLp);

            P5Views.SlashButton cancelBtn = new P5Views.SlashButton(act, t("CANCELAR", "CANCEL"), false, 36);
            cancelBtn.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    cancelCapture();
                }
            });
            btns.addView(cancelBtn, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, dp(36)));

            inner.addView(btns);
            captureCard.addView(inner, new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            captureOverlay.addView(captureCard, new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
        }

        private void switchTab(int tab) {
            if (activeTab == tab) return;
            activeTab = tab;
            tabButtons.setActive(tab == 0);
            tabShortcuts.setActive(tab == 1);
            rebuildList();
            refreshAll();
            listScroll.scrollTo(0, 0);
        }

        private void addCategoryHeader(String text) {
            TextView tv = new TextView(act);
            tv.setText(text);
            tv.setTextColor(P5Theme.ACID_YELLOW);
            tv.setTextSize(10.5f);
            tv.setTypeface(P5Theme.condensedBold(), Typeface.BOLD);
            tv.setLetterSpacing(0.10f);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            lp.topMargin = listContainer.getChildCount() == 0 ? dp(1) : dp(8);
            lp.bottomMargin = dp(4);
            lp.leftMargin = dp(4);
            listContainer.addView(tv, lp);
        }

        private void rebuildList() {
            listContainer.removeAllViews();
            buttonRows.clear();
            shortcutRows.clear();

            if (activeTab == 0) {
                for (int i = 0; i < ACTIONS.length; i++) {
                    if (i == 0) addCategoryHeader(t("BOTONES FRONTALES", "FACE BUTTONS"));
                    else if (i == 4) addCategoryHeader(t("GATILLOS Y SUPERIORES", "SHOULDERS & TRIGGERS"));
                    else if (i == 8) addCategoryHeader(t("SISTEMA Y PALANCAS", "SYSTEM & STICKS"));
                    else if (i == 12) addCategoryHeader(t("CRUCETA DIRECCIONAL", "D-PAD"));

                    final int idx = i;
                    String label = spanish ? ACTION_LABELS_ES[i] : ACTION_LABELS_EN[i];
                    P5BindRowView row = new P5BindRowView(act, SHORT_TAGS[i], label, keyName(codes[i]), false);
                    row.setOnClickListener(new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            P5Feedback.click(act);
                            selectedBtnIdx = idx;
                            refreshAll();
                            beginCapture(false, idx);
                        }
                    });
                    LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                            ViewGroup.LayoutParams.MATCH_PARENT, dp(40));
                    lp.bottomMargin = dp(5);
                    listContainer.addView(row, lp);
                    buttonRows.add(row);
                }
            } else {
                addCategoryHeader(t("ATAJOS RAPIDOS (1 BOTON O COMBINACION DE 2)",
                                    "APP SHORTCUTS (SINGLE BUTTON OR 2-BUTTON CHORD)"));

                P5BindRowView qmRow = new P5BindRowView(
                        act, "QM",
                        t("Abrir / Cerrar Menu Rapido", "Toggle Quick Menu"),
                        formatShortcut(serializeShortcut(qmSc[0], qmSc[1]), DEFAULT_QM, spanish),
                        true);
                qmRow.setOnClickListener(new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        P5Feedback.click(act);
                        selectedScIdx = 0;
                        refreshAll();
                        beginCapture(true, 0);
                    }
                });
                LinearLayout.LayoutParams qLp = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, dp(48));
                qLp.bottomMargin = dp(8);
                listContainer.addView(qmRow, qLp);
                shortcutRows.add(qmRow);

                P5BindRowView shotRow = new P5BindRowView(
                        act, "CAM",
                        t("Guardar captura de pantalla", "Capture Screenshot"),
                        formatShortcut(serializeShortcut(shotSc[0], shotSc[1]), DEFAULT_SHOT, spanish),
                        true);
                shotRow.setOnClickListener(new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        P5Feedback.click(act);
                        selectedScIdx = 1;
                        refreshAll();
                        beginCapture(true, 1);
                    }
                });
                LinearLayout.LayoutParams sLp = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, dp(48));
                sLp.bottomMargin = dp(10);
                listContainer.addView(shotRow, sLp);
                shortcutRows.add(shotRow);

                TextView tip = new TextView(act);
                tip.setText(t(
                        "Consejo: Para una combinacion (ej. SELECT + R1), manten el primer boton y pulsa el segundo. Para un solo boton (ej. SHARE), pulsalo y sueltalo.\nLas capturas se guardan en Pictures/Persona 5 Royal.",
                        "Tip: For a 2-button chord (e.g. SELECT + R1), hold the first button then press the second. For a single button (e.g. SHARE), press and release it.\nScreenshots are saved directly to Pictures/Persona 5 Royal."));
                tip.setTextColor(P5Theme.MUTED_TEXT);
                tip.setTextSize(11.5f);
                tip.setTypeface(P5Theme.bodyRegular());
                tip.setPadding(dp(10), dp(10), dp(10), dp(10));
                tip.setBackgroundColor(Color.argb(185, 16, 16, 22));
                listContainer.addView(tip, new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            }
        }

        private void refreshAll() {
            if (profileBadge != null) {
                profileBadge.setText(mapCustomized
                        ? t("PERFIL PERSONALIZADO", "CUSTOM MAP")
                        : (xboxLayout ? "XBOX / PC" : "NINTENDO"));
                profileBadge.setTextColor(mapCustomized ? P5Theme.INK_BLACK : P5Theme.PAPER_WHITE);
                profileBadge.setBackgroundColor(mapCustomized ? P5Theme.ACID_YELLOW : Color.rgb(34, 34, 44));
            }
            if (activeTab == 0) {
                for (int i = 0; i < buttonRows.size(); i++) {
                    P5BindRowView r = buttonRows.get(i);
                    r.setValue(keyName(codes[i]));
                    r.setSelectedState(i == selectedBtnIdx);
                }
            } else {
                if (shortcutRows.size() >= 2) {
                    shortcutRows.get(0).setValue(formatShortcut(serializeShortcut(qmSc[0], qmSc[1]), DEFAULT_QM, spanish));
                    shortcutRows.get(0).setSelectedState(selectedScIdx == 0);
                    shortcutRows.get(1).setValue(formatShortcut(serializeShortcut(shotSc[0], shotSc[1]), DEFAULT_SHOT, spanish));
                    shortcutRows.get(1).setSelectedState(selectedScIdx == 1);
                }
            }
            if (blueprint != null) {
                int[] sc = (activeTab == 1) ? (selectedScIdx == 0 ? qmSc : shotSc) : null;
                String scName = (activeTab == 1)
                        ? (selectedScIdx == 0 ? t("MENU RAPIDO", "QUICK MENU") : t("CAPTURA", "SCREENSHOT"))
                        : "";
                blueprint.updateState(codes, activeTab == 0 ? selectedBtnIdx : -1, sc, scName, spanish);
            }
        }

        private void scrollRowIntoView(int idx) {
            List<P5BindRowView> list = (activeTab == 0) ? buttonRows : shortcutRows;
            if (idx < 0 || idx >= list.size() || listScroll == null) return;
            final View target = list.get(idx);
            listScroll.post(new Runnable() {
                @Override
                public void run() {
                    if (listScroll == null) return;
                    int top = target.getTop();
                    int bot = target.getBottom();
                    int sy = listScroll.getScrollY();
                    int h = listScroll.getHeight();
                    if (top < sy) listScroll.smoothScrollTo(0, Math.max(0, top - dp(12)));
                    else if (bot > sy + h) listScroll.smoothScrollTo(0, bot - h + dp(12));
                }
            });
        }

        private void persistNow() {
            Map<String, String> updates = new LinkedHashMap<>();
            updates.put(KEY_MAP, mapCustomized ? serializeMap(codes) : "");
            updates.put(KEY_SHORTCUT_QM, serializeShortcut(qmSc[0], qmSc[1]));
            updates.put(KEY_SHORTCUT_SHOT, serializeShortcut(shotSc[0], shotSc[1]));
            if (cb != null) cb.onApply(updates);
        }

        private void beginCapture(boolean isChord, int targetIdx) {
            listening = true;
            listeningChord = isChord;
            listeningTargetIdx = targetIdx;
            chordFirstCode = 0;

            if (isChord) {
                captureTargetTv.setText(targetIdx == 0
                        ? t("MENU RAPIDO", "QUICK MENU")
                        : t("CAPTURA DE PANTALLA", "SCREENSHOT"));
                captureHintTv.setText(t(
                        "Pulsa un boton del mando, o manten 2 botones juntos para crear una combinacion.",
                        "Press a controller button, or hold 2 buttons together to bind a chord."));
                captureDisableBtn.setVisibility(View.VISIBLE);
            } else {
                captureTargetTv.setText((spanish ? ACTION_LABELS_ES[targetIdx] : ACTION_LABELS_EN[targetIdx])
                        .toUpperCase(Locale.ROOT));
                captureHintTv.setText(t(
                        "Pulsa cualquier boton, gatillo o direccion en tu mando fisico...",
                        "Press any button, trigger, or D-pad direction on your physical controller..."));
                captureDisableBtn.setVisibility(View.GONE);
            }
            captureHeldBadge.setVisibility(View.GONE);
            captureOverlay.setVisibility(View.VISIBLE);
            startPulse();
        }

        private void finishCapture(int codeA, int codeB) {
            if (!listening) return;
            P5Feedback.confirm(act);
            if (listeningChord) {
                int[] dst = (listeningTargetIdx == 0) ? qmSc : shotSc;
                dst[0] = codeA;
                dst[1] = codeB;
            } else if (codeA > 0 && listeningTargetIdx >= 0 && listeningTargetIdx < codes.length) {
                int prev = codes[listeningTargetIdx];
                for (int j = 0; j < codes.length; j++) {
                    if (j != listeningTargetIdx && codes[j] == codeA) {
                        codes[j] = prev;
                    }
                }
                codes[listeningTargetIdx] = codeA;
                mapCustomized = true;
            }
            listening = false;
            chordFirstCode = 0;
            captureOverlay.setVisibility(View.GONE);
            stopPulse();
            persistNow();
            refreshAll();
        }

        private void cancelCapture() {
            if (!listening) return;
            P5Feedback.cancel(act);
            listening = false;
            chordFirstCode = 0;
            captureOverlay.setVisibility(View.GONE);
            stopPulse();
        }

        private void startPulse() {
            stopPulse();
            pulseAnim = ValueAnimator.ofFloat(0f, 1f);
            pulseAnim.setDuration(680L);
            pulseAnim.setRepeatMode(ValueAnimator.REVERSE);
            pulseAnim.setRepeatCount(ValueAnimator.INFINITE);
            pulseAnim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() {
                @Override
                public void onAnimationUpdate(ValueAnimator a) {
                    if (captureCard != null) captureCard.setPulse((Float) a.getAnimatedValue());
                }
            });
            pulseAnim.start();
        }

        private void stopPulse() {
            if (pulseAnim != null) {
                pulseAnim.cancel();
                pulseAnim = null;
            }
        }

        private boolean handleKeyEvent(KeyEvent e) {
            int code = e.getKeyCode();
            int actType = e.getAction();

            if (listening) {
                if (code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_ESCAPE) {
                    if (actType == KeyEvent.ACTION_DOWN) cancelCapture();
                    return true;
                }
                if (isIgnoredCaptureKey(code)) return false;
                if (actType == KeyEvent.ACTION_DOWN) {
                    if (e.getRepeatCount() > 0) return true;
                    if (!listeningChord) {
                        finishCapture(code, 0);
                        return true;
                    }
                    if (chordFirstCode == 0) {
                        chordFirstCode = code;
                        captureHeldBadge.setText(t("MANTENIENDO: ", "HOLDING: ") + keyName(code) + " + ...");
                        captureHeldBadge.setVisibility(View.VISIBLE);
                    } else if (code != chordFirstCode) {
                        finishCapture(chordFirstCode, code);
                    }
                    return true;
                } else if (actType == KeyEvent.ACTION_UP) {
                    if (listeningChord && chordFirstCode == code) {
                        finishCapture(code, 0);
                    }
                    return true;
                }
                return true;
            }

            if (isIgnoredCaptureKey(code)) return false;
            if (actType != KeyEvent.ACTION_DOWN) return true;

            if (code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_ESCAPE
                    || code == KeyEvent.KEYCODE_BUTTON_B || code == KeyEvent.KEYCODE_BUTTON_2) {
                P5Feedback.cancel(act);
                dialog.dismiss();
                return true;
            }
            if (code == KeyEvent.KEYCODE_BUTTON_L1 || code == KeyEvent.KEYCODE_BUTTON_R1) {
                P5Feedback.tab(act);
                switchTab(activeTab == 0 ? 1 : 0);
                return true;
            }
            if (code == KeyEvent.KEYCODE_DPAD_UP || code == KeyEvent.KEYCODE_DPAD_DOWN) {
                int dir = (code == KeyEvent.KEYCODE_DPAD_DOWN) ? 1 : -1;
                moveSelection(dir);
                return true;
            }
            if (code == KeyEvent.KEYCODE_BUTTON_A || code == KeyEvent.KEYCODE_BUTTON_3
                    || code == KeyEvent.KEYCODE_ENTER || code == KeyEvent.KEYCODE_DPAD_CENTER) {
                P5Feedback.click(act);
                if (activeTab == 0) beginCapture(false, selectedBtnIdx);
                else beginCapture(true, selectedScIdx);
                return true;
            }
            return true;
        }

        private boolean handleMotionEvent(MotionEvent e) {
            if ((e.getSource() & InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK) return false;
            int axisCode = detectAxisCode(e);
            if (listening) {
                if (axisCode > 0) {
                    if (!listeningChord) {
                        finishCapture(axisCode, 0);
                        return true;
                    }
                    if (chordFirstCode == 0) {
                        chordFirstCode = axisCode;
                        captureHeldBadge.setText(t("MANTENIENDO: ", "HOLDING: ") + keyName(axisCode) + " + ...");
                        captureHeldBadge.setVisibility(View.VISIBLE);
                    } else if (axisCode != chordFirstCode) {
                        finishCapture(chordFirstCode, axisCode);
                    }
                    return true;
                } else if (listeningChord && chordFirstCode > 0) {
                    int fc = chordFirstCode;
                    if (fc == KeyEvent.KEYCODE_BUTTON_L2 || fc == KeyEvent.KEYCODE_BUTTON_R2
                            || fc == KeyEvent.KEYCODE_DPAD_UP || fc == KeyEvent.KEYCODE_DPAD_DOWN
                            || fc == KeyEvent.KEYCODE_DPAD_LEFT || fc == KeyEvent.KEYCODE_DPAD_RIGHT) {
                        finishCapture(fc, 0);
                        return true;
                    }
                }
                return true;
            }

            float ly = e.getAxisValue(MotionEvent.AXIS_Y);
            if (Math.abs(ly) > 0.65f) {
                if (!stickNavLockY) {
                    stickNavLockY = true;
                    moveSelection(ly > 0 ? 1 : -1);
                }
            } else if (Math.abs(ly) < 0.30f) {
                stickNavLockY = false;
            }
            return true;
        }

        private void moveSelection(int delta) {
            P5Feedback.tick(act);
            if (activeTab == 0) {
                selectedBtnIdx = (selectedBtnIdx + delta + ACTIONS.length) % ACTIONS.length;
                refreshAll();
                scrollRowIntoView(selectedBtnIdx);
            } else {
                selectedScIdx = (selectedScIdx + delta + 2) % 2;
                refreshAll();
                scrollRowIntoView(selectedScIdx);
            }
        }
    }

    // ---- Custom P5R Calling-Card Stage Backdrop ----

    private static final class P5StageBackdrop extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();

        P5StageBackdrop(Context ctx) {
            super(ctx);
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            float d = P5Theme.dp(getContext(), 1f);

            c.drawColor(Color.rgb(9, 9, 13));

            path.reset();
            path.moveTo(0f, h * 0.62f);
            path.lineTo(w * 0.42f, h);
            path.lineTo(0f, h);
            path.close();
            paint.setShader(null);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.P5_RED);
            c.drawPath(path, paint);

            paint.setShader(ensureRedHalftone());
            c.drawPath(path, paint);
            paint.setShader(null);

            path.reset();
            path.moveTo(w * 0.72f, 0f);
            path.lineTo(w, 0f);
            path.lineTo(w, h * 0.34f);
            path.close();
            paint.setColor(Color.argb(190, 170, 0, 16));
            c.drawPath(path, paint);

            paint.setShader(ensureRedHalftone());
            c.drawPath(path, paint);
            paint.setShader(null);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1f * d);
            paint.setColor(Color.argb(22, 246, 245, 240));
            float step = 28f * d;
            float leftLimit = w * 0.49f;
            for (float x = step; x < leftLimit; x += step) {
                c.drawLine(x, 0f, x, h, paint);
            }
            for (float y = step; y < h; y += step) {
                c.drawLine(0f, y, leftLimit, y, paint);
            }

            float sxTop = w * 0.495f;
            float sxBot = w * 0.468f;
            paint.setStrokeWidth(2.4f * d);
            paint.setColor(Color.argb(180, 246, 245, 240));
            c.drawLine(sxTop, 0f, sxBot, h, paint);
            paint.setStrokeWidth(1.5f * d);
            paint.setColor(P5Theme.P5_RED);
            c.drawLine(sxTop + 4f * d, 0f, sxBot + 4f * d, h, paint);
        }
    }

    // ---- Custom Skewed P5R Title Ribbon ----

    private static final class P5TitleRibbon extends View {
        private final String title;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private final Path shadow = new Path();

        P5TitleRibbon(Context ctx, String title) {
            super(ctx);
            this.title = title;
            textPaint.setTypeface(P5Theme.posterDisplay());
            textPaint.setTextSize(P5Theme.dp(ctx, 20f));
            textPaint.setLetterSpacing(0.06f);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            int w = Math.round(textPaint.measureText(title) + 34f * d);
            int h = P5Theme.dpx(getContext(), 36f);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), d = P5Theme.dp(getContext(), 1f);
            float sk = 9f * d;
            P5Theme.setSlantedQuad(shadow, 3 * d, 3 * d, w, h, sk, sk);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.P5_RED);
            c.drawPath(shadow, paint);

            P5Theme.setSlantedQuad(poly, 0, 0, w - 3 * d, h - 3 * d, sk, sk);
            paint.setColor(P5Theme.PAPER_WHITE);
            c.drawPath(poly, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.8f * d);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(poly, paint);

            textPaint.setColor(P5Theme.INK_BLACK);
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float base = (h - 3 * d) * 0.5f - (fm.ascent + fm.descent) * 0.5f;
            c.drawText(title, 15f * d, base, textPaint);
        }
    }

    // ---- Custom Skewed P5R Top Mode Tab ----

    private static final class P5TabButton extends View {
        private final String label;
        private boolean active;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();

        P5TabButton(Context ctx, String label, boolean active) {
            super(ctx);
            this.label = label;
            this.active = active;
            textPaint.setTypeface(P5Theme.condensedBold());
            textPaint.setTextSize(P5Theme.dp(ctx, 13f));
            textPaint.setLetterSpacing(0.06f);
            textPaint.setTextAlign(Paint.Align.CENTER);
        }

        void setActive(boolean a) {
            if (active != a) {
                active = a;
                invalidate();
            }
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), d = P5Theme.dp(getContext(), 1f);
            float sk = 8f * d;
            P5Theme.setSlantedQuad(poly, 1 * d, 2 * d, w - 1 * d, h - 2 * d, sk, sk);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(active ? P5Theme.P5_RED : Color.argb(215, 22, 22, 30));
            c.drawPath(poly, paint);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth((active ? 2f : 1.2f) * d);
            paint.setColor(active ? P5Theme.PAPER_WHITE : P5Theme.BORDER_SUBTLE);
            c.drawPath(poly, paint);

            textPaint.setColor(active ? P5Theme.PAPER_WHITE : P5Theme.MUTED_TEXT);
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float base = h * 0.5f - (fm.ascent + fm.descent) * 0.5f;
            c.drawText(label, w * 0.5f, base, textPaint);
        }
    }

    // ---- Custom Sharp-Cut Calling-Card Binding Row ----

    private static final class P5BindRowView extends View {
        private final String tag;
        private final String label;
        private String value;
        private final boolean accent;
        private boolean selected;

        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private final Path tick = new Path();
        private final Path cap = new Path();

        P5BindRowView(Context ctx, String tag, String label, String value, boolean accent) {
            super(ctx);
            this.tag = tag;
            this.label = label;
            this.value = value;
            this.accent = accent;
        }

        void setValue(String v) {
            if (!TextUtils.equals(value, v)) {
                value = v;
                invalidate();
            }
        }

        void setSelectedState(boolean s) {
            if (selected != s) {
                selected = s;
                invalidate();
            }
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), d = P5Theme.dp(getContext(), 1f);
            float sk = 7f * d;

            P5Theme.setSlantedQuad(poly, 1 * d, 1 * d, w - 2 * d, h - 1 * d, sk * 0.45f, sk);
            paint.setStyle(Paint.Style.FILL);
            if (selected) {
                paint.setColor(Color.argb(240, 36, 18, 24));
            } else {
                paint.setColor(accent ? Color.argb(225, 24, 16, 22) : Color.argb(210, 18, 18, 25));
            }
            c.drawPath(poly, paint);

            P5Theme.setSlantedQuad(tick, 1 * d, 1 * d, (selected ? 8f : 5.5f) * d, h - 1 * d, sk * 0.45f, sk * 0.45f);
            paint.setColor(selected ? P5Theme.ACID_YELLOW : P5Theme.P5_RED);
            c.drawPath(tick, paint);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth((selected ? 1.8f : 1f) * d);
            paint.setColor(selected ? P5Theme.PAPER_WHITE : Color.rgb(52, 52, 64));
            c.drawPath(poly, paint);

            float tagL = 14f * d;
            float tagW = 34f * d;
            P5Theme.setSlantedQuad(cap, tagL, 8f * d, tagL + tagW, h - 8f * d, 3.5f * d, 3.5f * d);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(selected ? P5Theme.P5_RED : Color.rgb(34, 34, 46));
            c.drawPath(cap, paint);

            textPaint.setTypeface(P5Theme.monoBold());
            textPaint.setTextSize(10.5f * d);
            textPaint.setTextAlign(Paint.Align.CENTER);
            textPaint.setColor(P5Theme.PAPER_WHITE);
            Paint.FontMetrics fmTag = textPaint.getFontMetrics();
            c.drawText(tag, tagL + tagW * 0.5f, h * 0.5f - (fmTag.ascent + fmTag.descent) * 0.5f, textPaint);

            textPaint.setTypeface(P5Theme.monoBold());
            textPaint.setTextSize(11.5f * d);
            float valW = Math.max(58f * d, textPaint.measureText(value) + 22f * d);
            float valR = w - 12f * d;
            float valL = valR - valW;
            P5Theme.setSlantedQuad(cap, valL, 6f * d, valR, h - 6f * d, 5f * d, 5f * d);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(selected ? P5Theme.PAPER_WHITE : (accent ? P5Theme.P5_RED : Color.rgb(32, 32, 44)));
            c.drawPath(cap, paint);
            textPaint.setTextAlign(Paint.Align.CENTER);
            textPaint.setColor(selected ? P5Theme.INK_BLACK : P5Theme.PAPER_WHITE);
            Paint.FontMetrics fmVal = textPaint.getFontMetrics();
            c.drawText(value, (valL + valR) * 0.5f, h * 0.5f - (fmVal.ascent + fmVal.descent) * 0.5f, textPaint);

            float labelL = tagL + tagW + 10f * d;
            float avail = Math.max(40f * d, valL - labelL - 8f * d);
            textPaint.setTypeface(P5Theme.condensedBold());
            textPaint.setTextSize(13.5f * d);
            textPaint.setTextAlign(Paint.Align.LEFT);
            textPaint.setColor(P5Theme.PAPER_WHITE);
            CharSequence ellip = TextUtils.ellipsize(label, new android.text.TextPaint(textPaint),
                    avail, TextUtils.TruncateAt.END);
            Paint.FontMetrics fmLbl = textPaint.getFontMetrics();
            c.drawText(ellip, 0, ellip.length(), labelL, h * 0.5f - (fmLbl.ascent + fmLbl.descent) * 0.5f, textPaint);
        }
    }

    // ---- Custom Pulsing "Awaiting Input" Calling-Card Overlay ----

    private static final class P5CaptureCard extends FrameLayout {
        private float pulse = 0f;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path shadow = new Path();
        private final Path body = new Path();

        P5CaptureCard(Context ctx) {
            super(ctx);
            setWillNotDraw(false);
        }

        void setPulse(float p) {
            pulse = p;
            invalidate();
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), d = P5Theme.dp(getContext(), 1f);
            float sh = 6f * d;
            P5Theme.setCallingCardQuad(shadow, sh, sh, w, h, 8 * d, -2 * d, -4 * d, 2 * d, -8 * d, 0, 4 * d, -2 * d);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.P5_RED);
            c.drawPath(shadow, paint);

            P5Theme.setCallingCardQuad(body, 0, 0, w - sh, h - sh, 8 * d, 0, -4 * d, 2 * d, -8 * d, 0, 4 * d, -2 * d);
            paint.setColor(Color.rgb(14, 14, 20));
            c.drawPath(body, paint);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth((2.2f + 1.4f * pulse) * d);
            int glowA = Math.round(170 + 85 * pulse);
            paint.setColor(Color.argb(glowA, 255, 230, 0));
            c.drawPath(body, paint);
        }
    }

    // ---- Authentic Nintendo Switch Pro Controller (HAC-013) Interactive Blueprint Canvas ----

    private static final class SwitchProBlueprintView extends View {
        interface OnHotspotTap {
            void onTapAction(int actionIdx);
        }

        private final OnHotspotTap tapListener;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint linePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint dashLinePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path bodyPath = new Path();
        private final Path gripLeftPath = new Path();
        private final Path gripRightPath = new Path();
        private final Path dpadCrossPath = new Path();
        private final Path tmpPath = new Path();
        private final RectF tmpRect = new RectF();

        // Compact HAC-013 Switch Pro Controller (152 x 106 mm, 1.46 ratio) proportions
        // Order matches ACTIONS[0..15]: A, B, X, Y, L, R, ZL, ZR, PLUS, MINUS, L3, R3, UP, DOWN, LEFT, RIGHT
        private static final float[][] POS = {
                { 107.5f, -20.0f, 11.5f },  // 0: A (East)
                {  86.0f,   1.5f, 11.5f },  // 1: B (South)
                {  86.0f, -41.5f, 11.5f },  // 2: X (North)
                {  64.5f, -20.0f, 11.5f },  // 3: Y (West)
                { -82.0f, -74.0f, 14.0f },  // 4: L Bumper (faceted shoulder bar)
                {  82.0f, -74.0f, 14.0f },  // 5: R Bumper (faceted shoulder bar)
                { -81.0f, -91.0f, 15.0f },  // 6: ZL Trigger (accentuated rear paddle)
                {  81.0f, -91.0f, 15.0f },  // 7: ZR Trigger (accentuated rear paddle)
                {  32.0f, -39.0f,  7.8f },  // 8: + (Plus)
                { -32.0f, -39.0f,  7.8f },  // 9: - (Minus)
                { -80.0f, -22.0f, 23.5f },  // 10: L3 (Left Stick)
                {  38.0f,  13.0f, 23.5f },  // 11: R3 (Right Stick)
                { -42.0f,  -0.5f,  8.2f },  // 12: D-Up
                { -42.0f,  28.5f,  8.2f },  // 13: D-Down
                { -56.5f,  14.0f,  8.2f },  // 14: D-Left
                { -27.5f,  14.0f,  8.2f },  // 15: D-Right
        };

        private int[] mappedCodes = defaultCodes(false);
        private int selectedAction = 0;
        private int[] activeShortcut = null;
        private String shortcutLabel = "";
        private boolean spanish = false;

        private float lastCx = 0f, lastCy = 0f, lastSc = 1f;

        SwitchProBlueprintView(Context ctx, OnHotspotTap tapListener) {
            super(ctx);
            this.tapListener = tapListener;
            linePaint.setStyle(Paint.Style.STROKE);
            linePaint.setStrokeCap(Paint.Cap.ROUND);
            linePaint.setStrokeJoin(Paint.Join.ROUND);

            dashLinePaint.setStyle(Paint.Style.STROKE);
            dashLinePaint.setStrokeCap(Paint.Cap.BUTT);
            dashLinePaint.setStrokeJoin(Paint.Join.MITER);
            dashLinePaint.setPathEffect(new DashPathEffect(new float[]{5f, 3f}, 0f));

            buildSwitchProChassis(bodyPath);
            buildLeftGripMask(gripLeftPath);
            buildRightGripMask(gripRightPath);
            buildDpadCross(dpadCrossPath);
        }

        void updateState(int[] codes, int selAction, int[] shortcut, String scLabel, boolean es) {
            this.mappedCodes = codes;
            this.selectedAction = selAction;
            this.activeShortcut = shortcut;
            this.shortcutLabel = scLabel != null ? scLabel : "";
            this.spanish = es;
            invalidate();
        }

        private int findActionByCode(int code) {
            if (code <= 0 || mappedCodes == null) return -1;
            for (int i = 0; i < mappedCodes.length; i++) {
                if (mappedCodes[i] == code) return i;
            }
            return -1;
        }

        @Override
        public boolean onTouchEvent(MotionEvent event) {
            if (event.getAction() == MotionEvent.ACTION_UP && lastSc > 0.01f && tapListener != null) {
                float gx = (event.getX() - lastCx) / lastSc;
                float gy = (event.getY() - lastCy) / lastSc;
                int hit = -1;
                if (gx >= -122f && gx <= -46f && gy >= -112f && gy <= -81f) {
                    hit = 6; // ZL
                } else if (gx >= 46f && gx <= 122f && gy >= -112f && gy <= -81f) {
                    hit = 7; // ZR
                } else if (gx >= -136f && gx <= -42f && gy >= -81f && gy <= -38f
                        && Math.hypot(gx + 80f, gy + 22f) > 25f) {
                    hit = 4; // L
                } else if (gx >= 42f && gx <= 136f && gy >= -81f && gy <= -38f
                        && Math.hypot(gx - 86f, gy + 41.5f) > 14f) {
                    hit = 5; // R
                } else {
                    float bestDist = 1e9f;
                    for (int i = 0; i < POS.length; i++) {
                        if (i == 4 || i == 5 || i == 6 || i == 7) continue;
                        float dx = gx - POS[i][0];
                        float dy = gy - POS[i][1];
                        float dist = (float) Math.hypot(dx, dy);
                        float hitR = POS[i][2] * 1.45f;
                        if (dist <= hitR && dist < bestDist) {
                            bestDist = dist;
                            hit = i;
                        }
                    }
                }
                if (hit >= 0) {
                    tapListener.onTapAction(hit);
                    return true;
                }
            }
            return true;
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;

            float sc = Math.min(w / 380f, h / 318f);
            float cx = w * 0.50f;
            float cy = h * 0.50f;
            lastCx = cx;
            lastCy = cy;
            lastSc = sc;

            c.save();
            c.translate(cx, cy);
            c.scale(sc, sc);

            // 1. Accentuated Rear ZL / ZR Triggers
            drawCurvedTrigger(c, 6, true);
            drawCurvedTrigger(c, 7, false);

            // 2. Faceted Shoulder L / R Bumpers
            drawCurvedBumper(c, 4, true);
            drawCurvedBumper(c, 5, false);

            // 3. Flush top-center USB-C / top bezel rail
            tmpRect.set(-38f, -71.5f, 38f, -68.0f);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(32, 32, 44));
            c.drawRoundRect(tmpRect, 1.4f, 1.4f, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(0.9f);
            paint.setColor(Color.rgb(92, 92, 110));
            c.drawRoundRect(tmpRect, 1.4f, 1.4f, paint);

            // 4. Compact HAC-013 Switch Pro Controller Silhouette + Offset Crimson Echo
            c.save();
            c.translate(4.5f, 5.5f);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.argb(180, 228, 0, 18));
            c.drawPath(bodyPath, paint);
            c.restore();

            // Dark smoked faceplate shell
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(20, 20, 27));
            c.drawPath(bodyPath, paint);

            // Two-tone matte grip sleeves + top brow specular + straight diagonal grip seams
            c.save();
            c.clipPath(bodyPath);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(38, 38, 50));
            c.drawPath(gripLeftPath, paint);
            c.drawPath(gripRightPath, paint);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.15f);
            paint.setColor(Color.argb(38, 246, 245, 240));
            tmpPath.reset();
            tmpPath.moveTo(-80f, -65.5f);
            tmpPath.quadTo(0f, -67.8f, 80f, -65.5f);
            c.drawPath(tmpPath, paint);

            paint.setStrokeWidth(2.3f);
            paint.setColor(Color.rgb(8, 8, 12));
            c.drawLine(-131f, -18f, -69f, 44f, paint);
            c.drawLine(131f, -18f, 69f, 44f, paint);

            paint.setStrokeWidth(0.95f);
            paint.setColor(Color.argb(80, 184, 184, 204));
            c.drawLine(-130f, -16.3f, -68f, 45.5f, paint);
            c.drawLine(130f, -16.3f, 68f, 45.5f, paint);
            c.restore();

            // Crisp outer chassis rim
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(2.0f);
            paint.setColor(Color.rgb(206, 206, 216));
            c.drawPath(bodyPath, paint);

            // 5. Clean Center Details (Capture/Home + 4 Player LEDs, no center emblem)
            drawCenterEmblemAndDetails(c);

            // 6. Asymmetric Switch Pro Analog Sticks (L3 = idx 10 upper-left, R3 = idx 11 lower-right)
            drawProStick(c, 10);
            drawProStick(c, 11);

            // 7. Unified Classic Nintendo Plus D-Pad (UP=12, DOWN=13, LEFT=14, RIGHT=15)
            drawProDpad(c);

            // 8. Center Minus (idx 9) & Plus (idx 8) Circular Buttons
            drawProSystemButton(c, 9, false);
            drawProSystemButton(c, 8, true);

            // 9. A/B/X/Y Face Button Diamond (0..3)
            for (int i = 0; i < 4; i++) {
                drawProFaceButton(c, i);
            }

            // 10. Clean Zero-Glow Orthographic Blueprint Combo Indicator (02 SHORTCUTS) or Callout Tag
            if (activeShortcut != null && activeShortcut[0] > 0) {
                int idxA = findActionByCode(activeShortcut[0]);
                int idxB = activeShortcut[1] > 0 ? findActionByCode(activeShortcut[1]) : -1;
                if (idxA >= 0 && idxB >= 0) {
                    drawBlueprintComboLink(c, idxA, idxB);
                }
                drawBottomCalloutTag(c, shortcutLabel + "  ->  "
                        + formatShortcut(serializeShortcut(activeShortcut[0], activeShortcut[1]), "", spanish));
            } else if (selectedAction >= 0 && selectedAction < ACTIONS.length) {
                drawBottomCalloutTag(c, ACTIONS[selectedAction] + "  ->  " + keyName(mappedCodes[selectedAction]));
            }

            c.restore();
        }

        private void buildSwitchProChassis(Path p) {
            p.reset();
            // Compact HAC-013 Switch Pro silhouette (~292 x 200, true 1.46 aspect ratio)
            p.moveTo(-86f, -68f);
            p.cubicTo(-34f, -70f, 34f, -70f, 86f, -68f);
            // Crisp upper-right shoulder corner into outward-angled flank
            p.cubicTo(110f, -66f, 123f, -53f, 129f, -29f);
            p.cubicTo(137f, 5f, 144f, 42f, 146f, 70f);
            // Compact firmer rounded grip tip
            p.cubicTo(148f, 94f, 136f, 113f, 118f, 115f);
            p.cubicTo(103f, 116f, 92f, 102f, 85f, 84f);
            // Straighter inner grip wall climbing cleanly to flat lower bridge
            p.cubicTo(78f, 66f, 73f, 51f, 64f, 45f);
            p.cubicTo(58f, 42f, 42f, 42f, 26f, 42f);
            p.lineTo(-26f, 42f);
            p.cubicTo(-42f, 42f, -58f, 42f, -64f, 45f);
            // Symmetric left ergonomic grip back to top-left brow
            p.cubicTo(-73f, 51f, -78f, 66f, -85f, 84f);
            p.cubicTo(-92f, 102f, -103f, 116f, -118f, 115f);
            p.cubicTo(-136f, 113f, -148f, 94f, -146f, 70f);
            p.cubicTo(-144f, 42f, -137f, 5f, -129f, -29f);
            p.cubicTo(-123f, -53f, -110f, -66f, -86f, -68f);
            p.close();
        }

        private void buildLeftGripMask(Path p) {
            p.reset();
            p.moveTo(-160f, -24f);
            p.lineTo(-131f, -18f);
            p.lineTo(-69f, 44f);
            p.lineTo(-98f, 130f);
            p.lineTo(-160f, 130f);
            p.close();
        }

        private void buildRightGripMask(Path p) {
            p.reset();
            p.moveTo(160f, -24f);
            p.lineTo(131f, -18f);
            p.lineTo(69f, 44f);
            p.lineTo(98f, 130f);
            p.lineTo(160f, 130f);
            p.close();
        }

        private void buildDpadCross(Path p) {
            float dcx = -42f, dcy = 14f, aw = 7.6f, al = 20.6f, cr = 1.7f;
            p.reset();
            p.moveTo(dcx - aw, dcy - al + cr);
            p.quadTo(dcx - aw, dcy - al, dcx - aw + cr, dcy - al);
            p.lineTo(dcx + aw - cr, dcy - al);
            p.quadTo(dcx + aw, dcy - al, dcx + aw, dcy - al + cr);
            p.lineTo(dcx + aw, dcy - aw);
            p.lineTo(dcx + al - cr, dcy - aw);
            p.quadTo(dcx + al, dcy - aw, dcx + al, dcy - aw + cr);
            p.lineTo(dcx + al, dcy + aw - cr);
            p.quadTo(dcx + al, dcy + aw, dcx + al - cr, dcy + aw);
            p.lineTo(dcx + aw, dcy + aw);
            p.lineTo(dcx + aw, dcy + al - cr);
            p.quadTo(dcx + aw, dcy + al, dcx + aw - cr, dcy + al);
            p.lineTo(dcx - aw + cr, dcy + al);
            p.quadTo(dcx - aw, dcy + al, dcx - aw, dcy + al - cr);
            p.lineTo(dcx - aw, dcy + aw);
            p.lineTo(dcx - al + cr, dcy + aw);
            p.quadTo(dcx - al, dcy + aw, dcx - al, dcy + aw - cr);
            p.lineTo(dcx - al, dcy - aw + cr);
            p.quadTo(dcx - al, dcy - aw, dcx - al + cr, dcy - aw);
            p.lineTo(dcx - aw, dcy - aw);
            p.close();
        }

        private boolean isHighlighted(int actionIdx) {
            if (actionIdx == selectedAction) return true;
            if (activeShortcut != null && activeShortcut[0] > 0) {
                int c = mappedCodes[actionIdx];
                if (c == activeShortcut[0] || (activeShortcut[1] > 0 && c == activeShortcut[1])) return true;
            }
            return false;
        }

        private void drawCurvedTrigger(Canvas c, int idx, boolean left) {
            boolean hi = isHighlighted(idx);
            float dir = left ? -1f : 1f;
            tmpPath.reset();
            tmpPath.moveTo(dir * 50f, -78.0f);
            tmpPath.lineTo(dir * 56f, -98.0f);
            tmpPath.quadTo(dir * 58.5f, -104.0f, dir * 66f, -104.0f);
            tmpPath.lineTo(dir * 96f, -104.0f);
            tmpPath.quadTo(dir * 104f, -104.0f, dir * 108f, -98.0f);
            tmpPath.lineTo(dir * 116f, -74.0f);
            tmpPath.lineTo(dir * 106f, -71.0f);
            tmpPath.lineTo(dir * 50f, -74.0f);
            tmpPath.close();

            if (hi) {
                linePaint.setStrokeWidth(4.6f);
                linePaint.setColor(Color.argb(95, 246, 245, 240));
                c.drawPath(tmpPath, linePaint);
            }

            paint.setStyle(Paint.Style.FILL);
            paint.setColor(hi ? P5Theme.P5_RED : Color.rgb(30, 30, 42));
            c.drawPath(tmpPath, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(hi ? 2.0f : 1.45f);
            paint.setColor(hi ? P5Theme.PAPER_WHITE : Color.rgb(142, 142, 162));
            c.drawPath(tmpPath, paint);

            // Crisp top bevel highlight ridge accentuating trigger depth
            linePaint.setStrokeWidth(1.0f);
            linePaint.setColor(Color.argb(hi ? 150 : 62, 246, 245, 240));
            c.drawLine(dir * 64f, -99.5f, dir * 98f, -99.5f, linePaint);

            drawCenteredText(c, SHORT_TAGS[idx], dir * 81f, -91.0f, 9.2f, P5Theme.PAPER_WHITE);
        }

        private void drawCurvedBumper(Canvas c, int idx, boolean left) {
            boolean hi = isHighlighted(idx);
            float dir = left ? -1f : 1f;
            tmpPath.reset();
            tmpPath.moveTo(dir * 44f, -70.0f);
            tmpPath.quadTo(dir * 52f, -79.5f, dir * 60f, -80.5f);
            tmpPath.lineTo(dir * 94f, -79.5f);
            tmpPath.quadTo(dir * 111f, -78.5f, dir * 119f, -68.0f);
            tmpPath.lineTo(dir * 128f, -46.0f);
            tmpPath.lineTo(dir * 122.5f, -42.0f);
            tmpPath.quadTo(dir * 111f, -63.0f, dir * 90f, -67.5f);
            tmpPath.lineTo(dir * 44f, -68.5f);
            tmpPath.close();

            // Dark depth separation seam over the rear trigger
            linePaint.setStrokeWidth(3.8f);
            linePaint.setColor(P5Theme.INK_BLACK);
            c.drawPath(tmpPath, linePaint);

            if (hi) {
                linePaint.setStrokeWidth(4.6f);
                linePaint.setColor(Color.argb(95, 246, 245, 240));
                c.drawPath(tmpPath, linePaint);
            }

            paint.setStyle(Paint.Style.FILL);
            paint.setColor(hi ? P5Theme.P5_RED : Color.rgb(50, 50, 66));
            c.drawPath(tmpPath, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(hi ? 2.0f : 1.4f);
            paint.setColor(hi ? P5Theme.PAPER_WHITE : Color.rgb(178, 178, 196));
            c.drawPath(tmpPath, paint);

            drawCenteredText(c, SHORT_TAGS[idx], dir * 82f, -74.0f, 8.6f, P5Theme.PAPER_WHITE);
        }

        private void drawCenterEmblemAndDetails(Canvas c) {
            // Subtle recessed decorative Capture button (square with inner circle)
            tmpRect.set(-23.5f, -22.0f, -14.0f, -12.5f);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(28, 28, 37));
            c.drawRoundRect(tmpRect, 1.7f, 1.7f, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.05f);
            paint.setColor(Color.rgb(96, 96, 114));
            c.drawRoundRect(tmpRect, 1.7f, 1.7f, paint);
            paint.setStrokeWidth(0.95f);
            paint.setColor(Color.rgb(120, 120, 140));
            c.drawCircle(-18.75f, -17.25f, 2.5f, paint);

            // Subtle recessed decorative Home button (circle with ring + house icon)
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(28, 28, 37));
            c.drawCircle(18.75f, -17.25f, 6.0f, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.15f);
            paint.setColor(Color.rgb(112, 112, 132));
            c.drawCircle(18.75f, -17.25f, 6.0f, paint);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(140, 140, 162));
            tmpPath.reset();
            tmpPath.moveTo(18.75f, -20.3f);
            tmpPath.lineTo(21.9f, -17.3f);
            tmpPath.lineTo(20.95f, -17.3f);
            tmpPath.lineTo(20.95f, -14.7f);
            tmpPath.lineTo(16.55f, -14.7f);
            tmpPath.lineTo(16.55f, -17.3f);
            tmpPath.lineTo(15.6f, -17.3f);
            tmpPath.close();
            c.drawPath(tmpPath, paint);

            // 4 crisp micro-bar Player Indicator LEDs tucked flush along lower center bridge
            for (int k = 0; k < 4; k++) {
                float lx = -12.0f + k * 8.0f;
                tmpRect.set(lx - 1.9f, 34.8f, lx + 1.9f, 37.0f);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(k == 0 ? P5Theme.P5_RED : Color.rgb(56, 56, 70));
                c.drawRoundRect(tmpRect, 0.9f, 0.9f, paint);
            }
        }

        private void drawProStick(Canvas c, int idx) {
            float x = POS[idx][0], y = POS[idx][1], r = POS[idx][2];
            boolean hi = isHighlighted(idx);

            if (hi) {
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(1.5f);
                paint.setColor(Color.argb(200, 246, 245, 240));
                c.drawCircle(x, y, r + 3.0f, paint);
            }

            // Outer bevel well
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(11, 11, 15));
            c.drawCircle(x, y, r, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(hi ? 2.0f : 1.4f);
            paint.setColor(hi ? P5Theme.PAPER_WHITE : Color.rgb(86, 86, 104));
            c.drawCircle(x, y, r, paint);

            // Concave thumbstick cap
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(hi ? P5Theme.P5_RED : Color.rgb(38, 38, 50));
            c.drawCircle(x, y, 16.8f, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(hi ? 1.7f : 1.35f);
            paint.setColor(hi ? P5Theme.PAPER_WHITE : Color.rgb(152, 152, 172));
            c.drawCircle(x, y, 16.8f, paint);

            // Inner concave lip ring
            paint.setStrokeWidth(1.0f);
            paint.setColor(Color.argb(hi ? 166 : 64, 246, 245, 240));
            c.drawCircle(x, y, 11.8f, paint);

            drawCenteredText(c, SHORT_TAGS[idx], x, y, 9.0f, P5Theme.PAPER_WHITE);
        }

        private void drawProDpad(Canvas c) {
            float dcx = -42f, dcy = 14f, aw = 7.6f, al = 20.6f;

            // Subtle dark socket outline hugging the plus cross (no circular disc well)
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(3.0f);
            paint.setColor(Color.rgb(11, 11, 15));
            c.drawPath(dpadCrossPath, paint);

            // Unified one-piece classic Nintendo plus cross
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(38, 38, 50));
            c.drawPath(dpadCrossPath, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.25f);
            paint.setColor(Color.rgb(146, 146, 166));
            c.drawPath(dpadCrossPath, paint);

            // Highlight only active arm(s) cleanly inside the unified cross + directional triangles
            for (int k = 0; k < 4; k++) {
                int idx = 12 + k;
                boolean hi = isHighlighted(idx);
                if (k == 0) tmpRect.set(dcx - aw + 0.7f, dcy - al + 0.7f, dcx + aw - 0.7f, dcy - aw + 0.7f);
                else if (k == 1) tmpRect.set(dcx - aw + 0.7f, dcy + aw - 0.7f, dcx + aw - 0.7f, dcy + al - 0.7f);
                else if (k == 2) tmpRect.set(dcx - al + 0.7f, dcy - aw + 0.7f, dcx - aw + 0.7f, dcy + aw - 0.7f);
                else tmpRect.set(dcx + aw - 0.7f, dcy - aw + 0.7f, dcx + al - 0.7f, dcy + aw - 0.7f);

                if (hi) {
                    paint.setStyle(Paint.Style.FILL);
                    paint.setColor(P5Theme.P5_RED);
                    c.drawRoundRect(tmpRect, 1.5f, 1.5f, paint);
                    paint.setStyle(Paint.Style.STROKE);
                    paint.setStrokeWidth(1.5f);
                    paint.setColor(P5Theme.PAPER_WHITE);
                    c.drawRoundRect(tmpRect, 1.5f, 1.5f, paint);
                }

                // Authentic Switch Pro directional triangle pip on each arm
                tmpPath.reset();
                if (k == 0) {
                    tmpPath.moveTo(dcx, dcy - 16.5f);
                    tmpPath.lineTo(dcx - 2.4f, dcy - 12.2f);
                    tmpPath.lineTo(dcx + 2.4f, dcy - 12.2f);
                } else if (k == 1) {
                    tmpPath.moveTo(dcx, dcy + 16.5f);
                    tmpPath.lineTo(dcx - 2.4f, dcy + 12.2f);
                    tmpPath.lineTo(dcx + 2.4f, dcy + 12.2f);
                } else if (k == 2) {
                    tmpPath.moveTo(dcx - 16.5f, dcy);
                    tmpPath.lineTo(dcx - 12.2f, dcy - 2.4f);
                    tmpPath.lineTo(dcx - 12.2f, dcy + 2.4f);
                } else {
                    tmpPath.moveTo(dcx + 16.5f, dcy);
                    tmpPath.lineTo(dcx + 12.2f, dcy - 2.4f);
                    tmpPath.lineTo(dcx + 12.2f, dcy + 2.4f);
                }
                tmpPath.close();
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(hi ? P5Theme.PAPER_WHITE : Color.rgb(134, 134, 156));
                c.drawPath(tmpPath, paint);
            }

            // Subtle concave center thumb pivot dish
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(28, 28, 38));
            c.drawCircle(dcx, dcy, 4.2f, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(0.9f);
            paint.setColor(Color.rgb(72, 72, 90));
            c.drawCircle(dcx, dcy, 4.2f, paint);
        }

        private void drawProSystemButton(Canvas c, int idx, boolean isPlus) {
            float x = POS[idx][0], y = POS[idx][1], r = POS[idx][2];
            boolean hi = isHighlighted(idx);

            if (hi) {
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(1.4f);
                paint.setColor(Color.argb(200, 246, 245, 240));
                c.drawCircle(x, y, r + 2.8f, paint);
            }

            paint.setStyle(Paint.Style.FILL);
            paint.setColor(hi ? P5Theme.P5_RED : Color.rgb(38, 38, 50));
            c.drawCircle(x, y, r, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(hi ? 1.8f : 1.25f);
            paint.setColor(hi ? P5Theme.PAPER_WHITE : Color.rgb(152, 152, 172));
            c.drawCircle(x, y, r, paint);

            // Crisp vector - / + bar
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.PAPER_WHITE);
            c.drawRect(x - 3.6f, y - 0.95f, x + 3.6f, y + 0.95f, paint);
            if (isPlus) {
                c.drawRect(x - 0.95f, y - 3.6f, x + 0.95f, y + 3.6f, paint);
            }
        }

        private void drawProFaceButton(Canvas c, int idx) {
            float x = POS[idx][0], y = POS[idx][1], r = POS[idx][2];
            boolean hi = isHighlighted(idx);

            if (hi) {
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(1.5f);
                paint.setColor(Color.argb(200, 246, 245, 240));
                c.drawCircle(x, y, r + 3.0f, paint);
            }

            // Recessed bezel socket
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(11, 11, 15));
            c.drawCircle(x, y, r + 1.3f, paint);

            // Button cap
            paint.setColor(hi ? P5Theme.P5_RED : Color.rgb(38, 38, 50));
            c.drawCircle(x, y, r, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(hi ? 1.9f : 1.25f);
            paint.setColor(hi ? P5Theme.PAPER_WHITE : Color.rgb(160, 160, 180));
            c.drawCircle(x, y, r, paint);

            drawCenteredText(c, SHORT_TAGS[idx], x, y, 10.2f, P5Theme.PAPER_WHITE);
        }

        // ---- Clean Zero-Glow Orthographic Blueprint Combo Indicator ----

        private float[] upperComboAnchor(int idx, float[] out) {
            if (idx == 4) { out[0] = -121f; out[1] = -64f; return out; }  // L outer shoulder edge (clears ZL)
            if (idx == 5) { out[0] =  121f; out[1] = -64f; return out; }  // R outer shoulder edge (clears ZR)
            if (idx == 6) { out[0] =  -81f; out[1] = -106f; return out; } // ZL top crest
            if (idx == 7) { out[0] =   81f; out[1] = -106f; return out; } // ZR top crest
            out[0] = POS[idx][0];
            out[1] = POS[idx][1] - POS[idx][2] - 3.5f;
            return out;
        }

        private final float[] anchorA = new float[2];
        private final float[] anchorB = new float[2];

        private void drawBlueprintComboLink(Canvas c, int idxA, int idxB) {
            float x1 = POS[idxA][0], y1 = POS[idxA][1], r1 = POS[idxA][2];
            float x2 = POS[idxB][0], y2 = POS[idxB][1], r2 = POS[idxB][2];
            boolean bothUpper = (y1 <= -10f && y2 <= -10f);
            boolean bothLower = (y1 >= 0f && y2 >= 0f);

            if (bothUpper || bothLower) {
                float ax1, ay1, ax2, ay2, railY;
                if (bothUpper) {
                    upperComboAnchor(idxA, anchorA);
                    upperComboAnchor(idxB, anchorB);
                    ax1 = anchorA[0]; ay1 = anchorA[1];
                    ax2 = anchorB[0]; ay2 = anchorB[1];
                    boolean usesShoulder = (idxA >= 4 && idxA <= 7) || (idxB >= 4 && idxB <= 7);
                    railY = usesShoulder ? -120f : -105f;
                } else {
                    ax1 = x1; ay1 = y1 + r1 + 3.5f;
                    ax2 = x2; ay2 = y2 + r2 + 3.5f;
                    railY = 80f;
                }
                float chamfer = Math.min(9f, Math.abs(ax2 - ax1) * 0.25f);
                float sgn = (ax2 >= ax1) ? 1f : -1f;
                float cornerOff = bothUpper ? chamfer : -chamfer;

                tmpPath.reset();
                tmpPath.moveTo(ax1, ay1);
                tmpPath.lineTo(ax1, railY + cornerOff);
                tmpPath.lineTo(ax1 + sgn * chamfer, railY);
                tmpPath.lineTo(ax2 - sgn * chamfer, railY);
                tmpPath.lineTo(ax2, railY + cornerOff);
                tmpPath.lineTo(ax2, ay2);

                // Subtle matte ink backing over blueprint grid (zero glow)
                linePaint.setStrokeWidth(3.6f);
                linePaint.setColor(Color.argb(185, 10, 10, 13));
                c.drawPath(tmpPath, linePaint);

                // Flat crisp paper-white orthographic bracket
                linePaint.setStrokeWidth(1.6f);
                linePaint.setColor(P5Theme.PAPER_WHITE);
                c.drawPath(tmpPath, linePaint);

                drawAnchorDot(c, ax1, ay1);
                drawAnchorDot(c, ax2, ay2);
                drawMicroPlusTag(c, (ax1 + ax2) * 0.5f, railY);
            } else {
                // Mixed upper + lower buttons: flat dashed orthogonal step trace rim-to-rim (zero glow)
                float ax1, ay1, ax2, ay2;
                float dx = x2 - x1, dy = y2 - y1;
                float dist = (float) Math.hypot(dx, dy);
                if (dist < 1f) return;
                float ux = dx / dist, uy = dy / dist;

                if (idxA >= 4 && idxA <= 7) {
                    upperComboAnchor(idxA, anchorA);
                    ax1 = anchorA[0]; ay1 = anchorA[1];
                } else {
                    ax1 = x1 + ux * (r1 + 3.5f);
                    ay1 = y1 + uy * (r1 + 3.5f);
                }
                if (idxB >= 4 && idxB <= 7) {
                    upperComboAnchor(idxB, anchorB);
                    ax2 = anchorB[0]; ay2 = anchorB[1];
                } else {
                    ax2 = x2 - ux * (r2 + 3.5f);
                    ay2 = y2 - uy * (r2 + 3.5f);
                }

                float mx = (ax1 + ax2) * 0.5f;
                float my = (ay1 + ay2) * 0.5f;

                tmpPath.reset();
                tmpPath.moveTo(ax1, ay1);
                tmpPath.lineTo(mx, ay1);
                tmpPath.lineTo(mx, ay2);
                tmpPath.lineTo(ax2, ay2);

                linePaint.setStrokeWidth(3.6f);
                linePaint.setColor(Color.argb(175, 10, 10, 13));
                c.drawPath(tmpPath, linePaint);

                dashLinePaint.setStrokeWidth(1.5f);
                dashLinePaint.setColor(P5Theme.PAPER_WHITE);
                c.drawPath(tmpPath, dashLinePaint);

                drawAnchorDot(c, ax1, ay1);
                drawAnchorDot(c, ax2, ay2);
                drawMicroPlusTag(c, mx, my);
            }
        }

        private void drawAnchorDot(Canvas c, float x, float y) {
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.P5_RED);
            c.drawCircle(x, y, 2.4f, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.0f);
            paint.setColor(P5Theme.PAPER_WHITE);
            c.drawCircle(x, y, 2.4f, paint);
        }

        private void drawMicroPlusTag(Canvas c, float cx, float cy) {
            P5Theme.setSlantedQuad(tmpPath, cx - 10.5f, cy - 7f, cx + 10.5f, cy + 7f, 3f, 3f);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(tmpPath, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.3f);
            paint.setColor(P5Theme.PAPER_WHITE);
            c.drawPath(tmpPath, paint);

            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.P5_RED);
            c.drawRect(cx - 4.0f, cy - 0.95f, cx + 4.0f, cy + 0.95f, paint);
            c.drawRect(cx - 0.95f, cy - 4.0f, cx + 0.95f, cy + 4.0f, paint);
        }

        private void drawBottomCalloutTag(Canvas c, String text) {
            textPaint.setTypeface(P5Theme.monoBold());
            textPaint.setTextSize(11.2f);
            textPaint.setTextAlign(Paint.Align.CENTER);
            float tw = Math.max(155f, textPaint.measureText(text) + 30f);
            float y = 142f;

            P5Theme.setSlantedQuad(tmpPath, -tw * 0.5f + 3f, y - 10f, tw * 0.5f + 3f, y + 14f, 8f, 8f);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.P5_RED);
            c.drawPath(tmpPath, paint);

            P5Theme.setSlantedQuad(tmpPath, -tw * 0.5f, y - 12f, tw * 0.5f, y + 12f, 8f, 8f);
            paint.setColor(P5Theme.PAPER_WHITE);
            c.drawPath(tmpPath, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.7f);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(tmpPath, paint);

            Paint.FontMetrics fm = textPaint.getFontMetrics();
            textPaint.setColor(P5Theme.INK_BLACK);
            c.drawText(text, 0f, y - (fm.ascent + fm.descent) * 0.5f, textPaint);
        }

        private void drawCenteredText(Canvas c, String s, float x, float y, float size, int color) {
            textPaint.setTypeface(P5Theme.condensedBold());
            textPaint.setTextSize(size);
            textPaint.setTextAlign(Paint.Align.CENTER);
            textPaint.setColor(color);
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            c.drawText(s, x, y - (fm.ascent + fm.descent) * 0.5f, textPaint);
        }
    }
}
