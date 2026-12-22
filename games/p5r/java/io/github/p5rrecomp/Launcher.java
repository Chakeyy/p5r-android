package io.github.p5rrecomp;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.Icon;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.system.Os;
import android.view.DisplayCutout;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.animation.DecelerateInterpolator;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.FileWriter;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Persona 5 Royal Android Launcher — Reworked Landscape Command Deck (Direction A: P5 Pause / Calling Card).
 * Preserves 100% compatibility with config.txt, SaveFiles, ImportActivity, ControlsEditor, Lang, and NativeActivity.
 */
public class Launcher extends Activity {
    static final String DATA = "Persona 5 Royal";

    static final int TAB_PLAY = 0;
    static final int TAB_DISPLAY = 1;
    static final int TAB_PERFORMANCE = 2;
    static final int TAB_CONTROLS = 3;
    static final int TAB_FILES = 4;
    static final int TAB_COUNT = 5;

    static final int PICK_ZIP = 1, PICK_FOLDER = 2, PICK_GAME = 3, PICK_KEYS = 4,
            PICK_ICON = 5, PREPARE = 6, PICK_CPK = 7, PICK_DRIVER = 8, PICK_WALLPAPER = 9;

    static final class Option {
        final int tab;
        final String key, es, en;
        final String descEs, descEn;
        final String[] values, labelsEs, labelsEn;
        final boolean modal;
        int pick;
        View rowView;
        P5Views.SegmentedControl segView;
        P5Views.SlashButton modalBtn;

        Option(int tab, String key, String es, String en, String descEs, String descEn,
               String[] values, String[] labelsEs, String[] labelsEn, int pick, boolean modal) {
            this.tab = tab;
            this.key = key;
            this.es = es;
            this.en = en;
            this.descEs = descEs;
            this.descEn = descEn;
            this.values = values;
            this.labelsEs = labelsEs;
            this.labelsEn = labelsEn;
            this.pick = pick;
            this.modal = modal;
        }
    }

    final List<Option> options = new ArrayList<>();
    final Map<String, String> config = new LinkedHashMap<>();

    private FrameLayout rootFrame;
    private P5BackgroundView bgView;
    private LinearLayout foregroundRoot;
    private final P5Views.NavTabView[] navTabs = new P5Views.NavTabView[TAB_COUNT];
    private final View[] tabPanels = new View[TAB_COUNT];
    private final LinearLayout[] tabLists = new LinearLayout[TAB_COUNT];
    private final ScrollView[] tabScrolls = new ScrollView[TAB_COUNT];
    private final P5Views.SubTabBar[] subTabBars = new P5Views.SubTabBar[TAB_COUNT];
    private final int[] activeSubTab = new int[TAB_COUNT];
    private final int[] subTabCount = new int[TAB_COUNT];
    private final Map<View, Integer> rowSubTabs = new java.util.HashMap<>();
    private int activeTab = TAB_PLAY;

    // Physical controller navigation state
    private P5Views.ControllerHintBar controllerHintBar;
    private boolean controllerMode = false;
    private boolean homeFocusAch = false;
    private int focusedRowIdx = 0;
    private int focusedBtnIdx = 0;
    private int stickDirY = 0;
    private int stickDirX = 0;
    private boolean ltDown = false;
    private boolean rtDown = false;
    private long lastTriggerMs = 0L;
    private final Handler stickRepeatHandler = new Handler(Looper.getMainLooper());
    private final Runnable stickRepeatTask = new Runnable() {
        @Override
        public void run() {
            if (achievementsOverlay != null && achievementsOverlay.getVisibility() == View.VISIBLE) {
                return;
            }
            if (stickDirY != 0) {
                onControllerVertical(stickDirY);
                stickRepeatHandler.postDelayed(this, 125L);
            } else if (stickDirX != 0) {
                onControllerHorizontal(stickDirX);
                stickRepeatHandler.postDelayed(this, 145L);
            }
        }
    };

    // Hybrid PLAY buttons: heroPlay shown on TAB_PLAY, pinnedPlay shown on Settings tabs
    private P5Views.SlashButton heroPlay;
    private P5Views.SlashButton pinnedPlay;
    private TextView railStatusText;
    private TextView heroStatusTitle;
    private TextView heroStatusBody;
    private P5Views.AngledRowLayout heroStatusCard;

    // Live spec badges on Home screen
    private P5Views.SpecBadge specRes;
    private P5Views.SpecBadge specView;
    private P5Views.SpecBadge specFps;
    private P5Views.SpecBadge specGfx;
    private P5Views.SpecBadge specExtra;
    private P5Views.RoundedAchievementButton achievementsBtn;
    private AchievementsOverlay achievementsOverlay;

    // Live file-status subtitles on Files tab
    private TextView gameSub;
    private TextView keysSub;
    private TextView saveSub;
    private TextView saveBackupSub;
    private TextView achDataSub;
    private TextView fpsStyleSub;
    private View fpsStyleRow;
    private TextView achStyleSub;
    private View achStyleRow;
    private TextView touchStyleSub;
    private View touchStyleRow;
    private TextView stickVibSub;
    private TextView dartsMotionSub;
    private TextView gamepadRemapSub;
    private TextView driverSub;
    private TextView cacheSub;
    private TextView pakSub;
    private TextView wpSub;
    private View wpDimRow;
    private P5Views.SegmentedControl wpDimSeg;
    private View wpMotionRow;
    private P5Views.SegmentedControl wpMotionSeg;
    private View wpHalftoneRow;
    private P5Views.SegmentedControl wpHalftoneSeg;
    private P5Views.SegmentedControl sfxSeg;
    private P5Views.SegmentedControl hapticsSeg;

    private Bitmap currentWallpaperBmp;
    private static boolean sGameLaunchedInProcess = false;
    private boolean hasPausedOnce = false;
    private boolean launchingGame = false;
    private P5Views.IntroOverlayView introOverlay;
    private P5Views.LaunchSlashOverlayView launchOverlay;

    String t(String spanish, String english) { return Lang.t(spanish, english); }

    String label(Option o) { return t(o.labelsEs[o.pick], o.labelsEn[o.pick]); }

    String[] labelsOf(Option o) {
        String[] out = new String[o.values.length];
        for (int i = 0; i < o.values.length; i++) out[i] = t(o.labelsEs[i], o.labelsEn[i]);
        return out;
    }

    Option findOption(String key) {
        for (Option o : options) {
            if (key.equals(o.key)) return o;
        }
        return null;
    }

    static File dataDir() { return new File(Environment.getExternalStorageDirectory(), DATA); }

    static final class Api30Helper {
        static boolean isExternalStorageManager() {
            return Environment.isExternalStorageManager();
        }
    }

    static final class Api31Helper {
        static void hookSplashExit(Activity activity, final Runnable onReady) {
            try {
                activity.getSplashScreen().setOnExitAnimationListener(
                        new android.window.SplashScreen.OnExitAnimationListener() {
                            @Override
                            public void onSplashScreenExit(android.window.SplashScreenView splashView) {
                                splashView.remove();
                                onReady.run();
                            }
                        });
            } catch (Throwable ignored) {
            }
        }
    }

    boolean hasAccess() {
        if (Build.VERSION.SDK_INT < 30) {
            return checkSelfPermission(android.Manifest.permission.WRITE_EXTERNAL_STORAGE)
                    == android.content.pm.PackageManager.PERMISSION_GRANTED;
        }
        return Api30Helper.isExternalStorageManager();
    }

    // ---- game file & keys ----

    SharedPreferences prefs() { return getSharedPreferences("game", MODE_PRIVATE); }

    String gameUri() { return prefs().getString("uri", null); }

    String gameName() { return prefs().getString("name", ""); }

    static File keysFile(Context c, String name) { return new File(new File(c.getFilesDir(), "keys"), name); }

    boolean hasKeys() { return keysFile(this, "prod.keys").length() > 0; }

    boolean gameReadable() {
        try (ParcelFileDescriptor f = getContentResolver().openFileDescriptor(Uri.parse(gameUri()), "r")) {
            return f != null;
        } catch (Exception e) {
            return false;
        }
    }

    boolean prepared() {
        File sp = new File(dataDir(), "spirv");
        File note = new File(sp, "import.txt");
        if (!note.canRead()) return false;
        boolean hasShaders = new File(sp, "shaders.pak").length() > 64
                || new File(sp, "results.tsv").length() > 0;
        if (!hasShaders) return false;
        try (BufferedReader r = new BufferedReader(new FileReader(note))) {
            String first = r.readLine();
            String bid = r.readLine();
            if (gameName().equals(first)) return true;
            // Allow renamed/relocated NSPs of the same prepared build without forcing shader re-translation.
            return bid != null && bid.trim().matches("[0-9A-Fa-f]{16}");
        } catch (Exception e) {
            return false;
        }
    }

    String displayName(Uri uri) {
        try (Cursor c = getContentResolver().query(uri, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) return c.getString(0);
        } catch (Exception ignored) {
        }
        String last = uri.getLastPathSegment();
        return last == null ? "" : last.substring(last.lastIndexOf('/') + 1);
    }

    void pick(int request, String type, boolean multiple) {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType(type);
        if (multiple) i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        startActivityForResult(i, request);
    }

    void onGamePicked(Uri uri) {
        String name = displayName(uri);
        String lower = name.toLowerCase(Locale.ROOT);
        if (!lower.endsWith(".nsp") && !lower.endsWith(".xci")) {
            tell(t("Archivo no válido", "Not a game file"),
                    t("Elige el archivo .nsp o .xci del juego base (no el de la actualización).",
                            "Choose the base game's .nsp or .xci file (not the update's)."));
            return;
        }
        try {
            getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (Exception ignored) {
        }
        prefs().edit().putString("uri", uri.toString()).putString("name", name).apply();
    }

    void onKeysPicked(Intent data) {
        List<Uri> uris = new ArrayList<>();
        ClipData clip = data.getClipData();
        if (clip != null) {
            for (int k = 0; k < clip.getItemCount(); k++) uris.add(clip.getItemAt(k).getUri());
        } else if (data.getData() != null) {
            uris.add(data.getData());
        }
        boolean prod = false;
        for (Uri uri : uris) {
            String name = displayName(uri).toLowerCase(Locale.ROOT);
            String target = name.contains("title") ? "title.keys" : "prod.keys";
            try (InputStream in = getContentResolver().openInputStream(uri)) {
                byte[] buf = new byte[1 << 20];
                int n = 0, r;
                while (in != null && n < buf.length && (r = in.read(buf, n, buf.length - n)) > 0) n += r;
                String text = new String(buf, 0, n, "UTF-8");
                if (target.equals("prod.keys") && !text.contains("header_key") && !text.contains("master_key_00")) continue;
                File f = keysFile(this, target);
                f.getParentFile().mkdirs();
                try (OutputStream out = new FileOutputStream(f)) {
                    out.write(buf, 0, n);
                }
                prod |= target.equals("prod.keys");
            } catch (Exception ignored) {
            }
        }
        if (!prod && !hasKeys()) {
            tell(t("Claves no válidas", "Not a keys file"),
                    t("Ese archivo no tiene las claves (header_key). Elige el prod.keys de tu consola.",
                            "That file has no keys (header_key). Choose your console's prod.keys."));
        }
    }

    void prepare() {
        Intent i = new Intent(this, ImportActivity.class);
        i.putExtra(ImportActivity.EXTRA_URI, gameUri());
        i.putExtra(ImportActivity.EXTRA_NAME, gameName());
        startActivityForResult(i, PREPARE);
    }

    boolean openGameForRuntime() {
        try {
            ParcelFileDescriptor f = getContentResolver().openFileDescriptor(Uri.parse(gameUri()), "r");
            if (f == null) return false;
            Os.setenv("NX_GAME_FD", String.valueOf(f.detachFd()), true);
            Os.setenv("NX_GAME_NAME", gameName(), true);
            Os.setenv("NX_KEYS", keysFile(this, "prod.keys").getPath(), true);
            File tk = keysFile(this, "title.keys");
            if (tk.exists()) Os.setenv("NX_TITLE_KEYS", tk.getPath(), true);
            return true;
        } catch (Exception e) {
            return false;
        }
    }

    void onIconPicked(Uri uri) {
        try {
            Bitmap src;
            try (InputStream in = getContentResolver().openInputStream(uri)) {
                src = BitmapFactory.decodeStream(in);
            }
            if (src == null) throw new IllegalArgumentException("not a picture");
            int side = Math.min(src.getWidth(), src.getHeight());
            Bitmap square = Bitmap.createBitmap(src, (src.getWidth() - side) / 2, (src.getHeight() - side) / 2, side, side);
            Bitmap icon = Bitmap.createScaledBitmap(square, 432, 432, true);
            ShortcutManager sm = getSystemService(ShortcutManager.class);
            if (sm == null || !sm.isRequestPinShortcutSupported()) {
                tell(t("Icono", "Icon"), t("Tu pantalla de inicio no admite accesos directos.",
                        "Your home screen does not support shortcuts."));
                return;
            }
            Intent launch = new Intent(this, Launcher.class).setAction(Intent.ACTION_MAIN);
            ShortcutInfo info = new ShortcutInfo.Builder(this, "picture_" + System.currentTimeMillis())
                    .setShortLabel("P5R").setLongLabel("Persona 5 Royal").setIcon(Icon.createWithAdaptiveBitmap(icon))
                    .setIntent(launch).build();
            sm.requestPinShortcut(info, null);
            tell(t("Icono", "Icon"), t("Acepta el aviso para poner el acceso directo con tu imagen en la pantalla de inicio.",
                    "Accept the prompt to pin the shortcut with your picture to your home screen."));
        } catch (Exception e) {
            tell(t("Icono", "Icon"), t("No se pudo usar esa imagen.", "That picture could not be used."));
        }
    }

    // ---- custom launcher wallpaper ----

    File wallpaperFile() { return new File(getFilesDir(), "launcher_wallpaper.jpg"); }

    boolean hasCustomWallpaper() { return wallpaperFile().length() > 0; }

    int wallpaperDim() { return Math.max(0, Math.min(2, prefs().getInt("wp_dim", 1))); }

    void setWallpaperDim(int level) {
        int clamped = Math.max(0, Math.min(2, level));
        prefs().edit().putInt("wp_dim", clamped).apply();
        if (bgView != null) bgView.setWallpaperDim(clamped);
    }

    int halftoneMode() {
        return Math.max(P5BackgroundView.HALFTONE_RIBBONS,
                Math.min(P5BackgroundView.HALFTONE_OFF, prefs().getInt("wp_halftone", P5BackgroundView.HALFTONE_RIBBONS)));
    }

    void setHalftoneMode(int mode) {
        int clamped = Math.max(P5BackgroundView.HALFTONE_RIBBONS,
                Math.min(P5BackgroundView.HALFTONE_OFF, mode));
        prefs().edit().putInt("wp_halftone", clamped).apply();
        if (bgView != null) bgView.setHalftoneMode(clamped);
    }

    boolean animatedDefaultWallpaper() {
        return prefs().getBoolean("wp_animated", true);
    }

    void setAnimatedDefaultWallpaper(boolean animated) {
        prefs().edit().putBoolean("wp_animated", animated).apply();
        if (bgView != null) bgView.setAnimatedDefault(animated);
    }

    boolean launcherSfxEnabled() {
        return prefs().getBoolean("launcher_sfx", true);
    }

    void setLauncherSfxEnabled(boolean enabled) {
        prefs().edit().putBoolean("launcher_sfx", enabled).apply();
        P5Feedback.setSfxEnabled(enabled);
    }

    boolean launcherHapticsEnabled() {
        return prefs().getBoolean("launcher_haptics", false);
    }

    void setLauncherHapticsEnabled(boolean enabled) {
        prefs().edit().putBoolean("launcher_haptics", enabled).apply();
        P5Feedback.setHapticsEnabled(enabled);
    }

    void loadWallpaper() {
        if (bgView != null) {
            bgView.setWallpaperDim(wallpaperDim());
            bgView.setHalftoneMode(halftoneMode());
            bgView.setAnimatedDefault(animatedDefaultWallpaper());
        }
        File f = wallpaperFile();
        if (!f.canRead()) {
            if (currentWallpaperBmp != null) {
                currentWallpaperBmp.recycle();
                currentWallpaperBmp = null;
            }
            if (bgView != null) bgView.setWallpaper(null);
            return;
        }
        try {
            Bitmap bmp = BitmapFactory.decodeFile(f.getPath());
            if (currentWallpaperBmp != null && currentWallpaperBmp != bmp) currentWallpaperBmp.recycle();
            currentWallpaperBmp = bmp;
            if (bgView != null) bgView.setWallpaper(bmp);
        } catch (Exception ignored) {
        }
    }

    void onWallpaperPicked(Uri uri) {
        try {
            BitmapFactory.Options bounds = new BitmapFactory.Options();
            bounds.inJustDecodeBounds = true;
            try (InputStream in = getContentResolver().openInputStream(uri)) {
                BitmapFactory.decodeStream(in, null, bounds);
            }
            if (bounds.outWidth <= 0 || bounds.outHeight <= 0) {
                throw new IllegalArgumentException("unreadable image");
            }
            int sample = 1;
            while ((bounds.outWidth / sample) > 2048 || (bounds.outHeight / sample) > 2048) sample *= 2;
            BitmapFactory.Options opts = new BitmapFactory.Options();
            opts.inSampleSize = sample;
            Bitmap decoded;
            try (InputStream in = getContentResolver().openInputStream(uri)) {
                decoded = BitmapFactory.decodeStream(in, null, opts);
            }
            if (decoded == null) throw new IllegalArgumentException("decode failed");
            File dest = wallpaperFile();
            try (OutputStream out = new FileOutputStream(dest)) {
                decoded.compress(Bitmap.CompressFormat.JPEG, 92, out);
            }
            decoded.recycle();
            loadWallpaper();
            updateWallpaperUi();
            Toast.makeText(this, t("Fondo aplicado", "Wallpaper applied"), Toast.LENGTH_SHORT).show();
        } catch (Exception e) {
            tell(t("Fondo de pantalla", "Wallpaper"),
                    t("No se pudo cargar esa imagen.", "Could not load that image."));
        }
    }

    void resetLauncherWallpaper() {
        wallpaperFile().delete();
        loadWallpaper();
        updateWallpaperUi();
        Toast.makeText(this, t("Fondo por defecto restaurado", "Default wallpaper restored"), Toast.LENGTH_SHORT).show();
    }

    void updateWallpaperUi() {
        boolean custom = hasCustomWallpaper();
        if (wpSub != null) {
            wpSub.setText(custom
                    ? t("Imagen personalizada activa", "Custom image active")
                    : t("Fondo por defecto", "Default Wallpaper"));
        }
        if (wpDimRow != null) {
            float alpha = custom ? 1.0f : 0.36f;
            wpDimRow.setTag(alpha);
            wpDimRow.setAlpha(alpha);
        }
        if (wpDimSeg != null) {
            wpDimSeg.setEnabled(custom);
            wpDimSeg.setSelectedIndex(wallpaperDim());
        }
        if (wpMotionRow != null) {
            float alpha = custom ? 0.36f : 1.0f;
            wpMotionRow.setTag(alpha);
            wpMotionRow.setAlpha(alpha);
        }
        if (wpMotionSeg != null) {
            wpMotionSeg.setEnabled(!custom);
            wpMotionSeg.setSelectedIndex(animatedDefaultWallpaper() ? 1 : 0);
        }
        if (wpHalftoneRow != null) {
            float alpha = custom ? 0.36f : 1.0f;
            wpHalftoneRow.setTag(alpha);
            wpHalftoneRow.setAlpha(alpha);
        }
        if (wpHalftoneSeg != null) {
            wpHalftoneSeg.setEnabled(!custom);
            wpHalftoneSeg.setSelectedIndex(halftoneMode());
        }
        if (sfxSeg != null) {
            sfxSeg.setSelectedIndex(launcherSfxEnabled() ? 1 : 0);
        }
        if (hapticsSeg != null) {
            hapticsSeg.setSelectedIndex(launcherHapticsEnabled() ? 1 : 0);
        }
    }

    // ---- data validation ----

    boolean hasData() {
        return new File(dataDir(), "exefs/main").canRead() || new File(dataDir(), "analysis/main.bin").canRead();
    }

    static final String[] KNOWN_BUILDS = {
        "708BCACA873EA32B",  // US
        "B78A03E489E5BD92",  // EU
        "6E1F4CAE92A28C91",  // JP
        "2F2253ACD6BE5D87"   // Asia
    };

    String wrongBuild() {
        File main = new File(dataDir(), "exefs/main");
        if (!main.canRead()) return null;
        byte[] id = new byte[8];
        try (java.io.RandomAccessFile f = new java.io.RandomAccessFile(main, "r")) {
            f.seek(0x40);
            f.readFully(id);
        } catch (java.io.IOException e) {
            return "?";
        }
        StringBuilder hex = new StringBuilder();
        for (byte b : id) hex.append(String.format("%02X", b & 0xFF));
        String have = hex.toString();
        for (String k : KNOWN_BUILDS) {
            if (have.equals(k)) return null;
        }
        return have;
    }

    // ---- lifecycle ----

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING
                | WindowManager.LayoutParams.SOFT_INPUT_STATE_HIDDEN);
        if (Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }
        hideSystemBars();
        P5Theme.initFonts(this);
        P5Feedback.init(this);
        P5Feedback.setSfxEnabled(launcherSfxEnabled());
        P5Feedback.setHapticsEnabled(launcherHapticsEnabled());
        initOptions();
        boolean playIntro = (state == null);
        buildUi(playIntro);
        loadWallpaper();
        if (playIntro && Build.VERSION.SDK_INT >= 31) {
            Api31Helper.hookSplashExit(this, new Runnable() {
                @Override
                public void run() { startPendingIntro(); }
            });
        }
    }

    private void startPendingIntro() {
        if (introOverlay != null) {
            final P5Views.IntroOverlayView v = introOverlay;
            introOverlay = null;
            v.post(new Runnable() {
                @Override
                public void run() { v.play(); }
            });
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            hideSystemBars();
            if (introOverlay != null) {
                if (Build.VERSION.SDK_INT >= 31) {
                    // Fallback if OS skipped splash exit callback (e.g., warm launch)
                    introOverlay.postDelayed(new Runnable() {
                        @Override
                        public void run() { startPendingIntro(); }
                    }, 180);
                } else {
                    startPendingIntro();
                }
            }
        }
    }

    @Override
    protected void onPause() {
        super.onPause();
        hasPausedOnce = true;
        if (bgView != null) bgView.setHostResumed(false);
        stickDirX = 0;
        stickDirY = 0;
        stickRepeatHandler.removeCallbacks(stickRepeatTask);
    }

    @Override
    protected void onResume() {
        super.onResume();
        launchingGame = false;
        if (launchOverlay != null && rootFrame != null) {
            rootFrame.removeView(launchOverlay);
            launchOverlay = null;
        }
        hideSystemBars();
        refresh();
        refreshAchievementsBadge();
        if (hasPhysicalGamepad() && !controllerMode) {
            setControllerMode(true);
        }
        if (bgView != null) {
            bgView.setHostResumed(true);
            if (hasPausedOnce) bgView.triggerSlash();
        }
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        P5Feedback.release();
        if (currentWallpaperBmp != null) {
            currentWallpaperBmp.recycle();
            currentWallpaperBmp = null;
        }
    }

    private void hideSystemBars() {
        QuickMenuOverlay.applyImmersive(getWindow());
    }

    private void initOptions() {
        // DISPLAY (Resolution & Scaling -> Image Enhancement -> Widescreen & Framing -> Language)
        options.add(new Option(TAB_DISPLAY, "RESOLUTION",
                "Resolución 3D", "3D Resolution",
                "Calidad de imagen 3D del juego (los menus siempre se ven nitidos)",
                "How sharp the 3D world looks (menus and text always stay crisp)",
                new String[] {"360p", "480p", "540p", "720p", "1080p"},
                new String[] {"360P", "480P", "540P", "720P", "1080P"},
                new String[] {"360P", "480P", "540P", "720P", "1080P"}, 3, false));
        options.add(new Option(TAB_DISPLAY, "NX_DRS",
                "Resolución dinámica 3D", "Dynamic Resolution (3D)",
                "Baja un poco la nitidez 3D en escenas pesadas para mantener los FPS estables",
                "Slightly lowers 3D sharpness during heavy scenes to keep frame rate smooth",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 0, false));
        options.add(new Option(TAB_DISPLAY, "NX_HUD_1080",
                "Resolución de interfaz", "Interface Resolution",
                "720p va mas rapido; 1080p hace que los menus y retratos se vean mas nitidos",
                "720p is faster; 1080p makes menus, text, and character portraits sharper",
                new String[] {"0", "1"},
                new String[] {"720P", "1080P"},
                new String[] {"720P", "1080P"}, 0, false));
        options.add(new Option(TAB_DISPLAY, "SHARPEN_MODE",
                "Nitidez y reescalado", "Sharpening & Upscaling",
                "Realza nitidez y reescala 3D sin afectar menus: CAS, FSR 1.0 o SGSR (mejor para 540p/720p)",
                "Sharpens detail and upscales 3D pre-HUD: CAS, FSR 1.0, or SGSR (best for 540p/720p)",
                new String[] {"off", "cas", "fsr", "sgsr"},
                new String[] {"NO", "CAS", "FSR 1.0", "SGSR"},
                new String[] {"OFF", "CAS", "FSR 1.0", "SGSR"}, 0, false));
        options.add(new Option(TAB_DISPLAY, "SHARPEN_STRENGTH",
                "Intensidad de nitidez", "Sharpening Strength",
                "Controla que tan fuerte se aplica el efecto de nitidez",
                "Controls how strong the sharpening effect looks when turned on",
                new String[] {"subtle", "med", "strong"},
                new String[] {"SUAVE", "MEDIO", "FUERTE"},
                new String[] {"SUBTLE", "MED", "STRONG"}, 1, false));
        options.add(new Option(TAB_DISPLAY, "NX_FXAA",
                "Suavizado de bordes (FXAA)", "Anti-Aliasing (FXAA)",
                "Suaviza los bordes dentados en 3D con muy poco impacto en velocidad",
                "Smooths jagged 3D edges with very little impact on performance",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 0, false));
        options.add(new Option(TAB_DISPLAY, "NX_COLOR_PROFILE",
                "Perfil de color", "Color Profile",
                "Realza la intensidad del color y el contraste sin afectar los FPS",
                "Boosts color richness and contrast with zero performance cost",
                new String[] {"0", "3", "6", "2", "4", "8", "9", "11", "10", "7", "12", "13"},
                new String[] {"NORMAL", "OLED Negro Puro", "NATURAL sRGB", "P5 POP",
                        "P4G Dorado", "P3R Reload", "SHINKAI Día", "NEON Cyber",
                        "FILM 35mm", "NOIR Rojo", "DUOTONE Tinta", "TRINITRON CRT"},
                new String[] {"DEFAULT", "OLED True Black", "NATURAL sRGB", "P5 POP",
                        "P4G Golden", "P3R Reload", "SHINKAI Daylight", "NEON Cyber",
                        "FILM 35mm", "NOIR Red", "DUOTONE Ink", "TRINITRON CRT"}, 0, true));
        options.add(new Option(TAB_DISPLAY, "NX_ULTRAWIDE",
                "Pantalla ancha real (Hor+)", "True Widescreen (Hor+)",
                "Amplia la vista de la camara para llenar pantallas anchas (20:9 / 21:9) sin recortar",
                "Widens the camera view to fill tall phone screens (20:9 / 21:9) cleanly",
                new String[] {"0", "1"},
                new String[] {"NO", "HOR+"},
                new String[] {"OFF", "HOR+"}, 0, false));
        options.add(new Option(TAB_DISPLAY, "NX_UW_STRETCH_UI",
                "Interfaz en Hor+", "Hor+ UI Framing",
                "Mantiene los menus centrados en 16:9 o los extiende hasta los bordes",
                "Keeps menus centered at normal width or stretches them edge to edge",
                new String[] {"0", "1"},
                new String[] {"16:9", "COMPLETA"},
                new String[] {"16:9", "FULL"}, 0, false));
        options.add(new Option(TAB_DISPLAY, "NX_STRETCH",
                "Estirar imagen 16:9", "Fullscreen Stretch",
                "Estira la imagen para llenar toda la pantalla (no se usa si Pantalla ancha esta activa)",
                "Stretches the screen to fill the edges (off when True Widescreen is enabled)",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 0, false));
        options.add(new Option(TAB_DISPLAY, "language",
                "Idioma de textos y subtítulos", "Text & Subtitle Language",
                "Idioma de menus y subtitulos (el idioma de las voces se elige dentro del juego)",
                "Language for menus and subtitles (voice language is chosen inside the game)",
                new String[] {"auto", "en-US", "es", "fr", "de", "it", "ja", "ko", "zh-Hans", "zh-Hant"},
                new String[] {"Automático", "English", "Español", "Français", "Deutsch",
                        "Italiano", "日本語", "한국어", "简体中文", "繁體中文"},
                new String[] {"Automatic", "English", "Español", "Français", "Deutsch",
                        "Italiano", "日本語", "한국어", "简体中文", "繁體中文"}, 0, true));

        // PERFORMANCE (Engine & Pacing -> Visual Quality -> Diagnostics)
        options.add(new Option(TAB_PERFORMANCE, "NX_FPS_CAP",
                "Límite de FPS", "Frame Rate Cap",
                "30 FPS es lo mas estable; 60 FPS es experimental y usa mas bateria",
                "30 FPS is the most stable; 60 FPS is experimental and uses more power",
                new String[] {"30", "60"},
                new String[] {"30 FPS", "60 FPS"},
                new String[] {"30 FPS", "60 FPS"}, 0, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_REPLAY_THREAD",
                "Hilo de replay asíncrono", "Async Replay Thread",
                "Reparte el trabajo grafico entre varios nucleos del procesador para mejorar los FPS",
                "Splits graphics work across CPU cores for smoother frame rates",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 0, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_ASYNC_PIPELINES",
                "Compilación de shaders", "Shader Compilation",
                "Reduce tirones al cargar efectos: Inteligente carga menus al instante y efectos 3D en segundo plano (recomendado)",
                "Reduces stutter when loading new effects: Smart keeps menus instant and loads 3D effects in the background (recommended)",
                new String[] {"2", "1", "0"},
                new String[] {"INTELIG.", "TODO ASÍN.", "SÍNCRONO"},
                new String[] {"SMART", "ALL ASYNC", "SYNC"}, 0, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_PUSH_DESCRIPTORS",
                "Descriptores push (Vulkan)", "Vulkan Push Descriptors",
                "Acelera el envio de graficos en telefonos compatibles (dejalo en Auto salvo que veas fallos visuales)",
                "Speeds up graphics on supported phones (leave on Auto unless you see visual glitches)",
                new String[] {"auto", "1", "0"},
                new String[] {"AUTO", "SÍ", "NO"},
                new String[] {"AUTO", "ON", "OFF"}, 0, false));
        options.add(new Option(TAB_PERFORMANCE, "GRAPHICS",
                "Calidad de texturas", "Texture Quality",
                "Nivel de detalle de superficies, pisos y paredes (Nitido se ve mas claro)",
                "Controls how detailed surfaces, floors, and walls look (Sharp looks clearest)",
                new String[] {"low", "medium", "high", "sharp"},
                new String[] {"BAJO", "MEDIO", "ALTO", "NÍTIDO"},
                new String[] {"LOW", "MED", "HIGH", "SHARP"}, 0, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_MAX_ANISO",
                "Filtro anisotrópico", "Anisotropic Filtering",
                "Mantiene claros los suelos y calles vistos en angulo (4X es rapido en la mayoria de telefonos)",
                "Keeps floors, roads, and walls crisp when viewed at an angle (4X is fast on most phones)",
                new String[] {"auto", "2", "4", "8", "16"},
                new String[] {"AUTO", "2X", "4X", "8X", "16X"},
                new String[] {"AUTO", "2X", "4X", "8X", "16X"}, 0, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_MALI_TRILINEAR",
                "Filtro mipmap", "Mipmap Filtering",
                "Controla como se suavizan las superficies a distancia (Completo se ve mejor; Base/Bilineal ahorran bateria)",
                "Controls how smoothly textures blend into the distance (Full looks best; Base/Bilinear save battery)",
                new String[] {"1", "3", "0"},
                new String[] {"COMPLETO", "BASE", "BILINEAL"},
                new String[] {"FULL", "BASE", "BILINEAR"}, 0, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_SHADOWS",
                "Sombras dinámicas", "Dynamic Shadows",
                "Activa o desactiva las sombras de personajes y escenarios (desactivarlas da mas FPS)",
                "Turns character and world shadows on or off (turning off boosts speed)",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 0, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_MALI_LOW_SHADOWS",
                "Calidad de sombras", "Shadow Map Scale",
                "0.5X dibuja sombras mas suaves y rapidas cuando las sombras estan activas",
                "0.5X draws softer, faster shadows when Dynamic Shadows are on",
                new String[] {"1", "0"},
                new String[] {"0.5X", "1.0X"},
                new String[] {"0.5X", "1.0X"}, 0, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_DISABLE_BLOOM",
                "Post-procesado (Bloom)", "Bloom Post-Processing",
                "Brillo suave alrededor de luces y escenas brillantes (desactivarlo mejora la velocidad)",
                "Soft light glow around bright scenes and effects (turning off improves speed)",
                new String[] {"1", "0"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 1, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_NO_CROWD",
                "Densidad de multitudes", "Crowd Density",
                "Controla cuantos peatones aparecen en calles llenas como Shibuya (25%/50% mejora mucho los FPS)",
                "Controls how many background pedestrians appear in busy cities like Shibuya (25%/50% boosts FPS)",
                new String[] {"1", "25", "50", "0"},
                new String[] {"NO", "25%", "50%", "100%"},
                new String[] {"OFF", "25%", "50%", "100%"}, 3, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_FPS_MODE",
                "Superposición de rendimiento", "Performance Overlay",
                "Muestra FPS, temperatura y bateria en pantalla mientras juegas",
                "Shows live frame rate, temperature, and battery usage while playing",
                new String[] {"off", "simple", "compact", "full"},
                new String[] {"NO", "SIMPLE", "COMP.", "TODO"},
                new String[] {"OFF", "SIMPLE", "COMPACT", "FULL"}, 0, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_FPS_POS",
                "Posición de superposición", "Overlay Position",
                "Elige en que esquina o borde aparece el contador de rendimiento",
                "Chooses where the performance counter sits on screen",
                new String[] {"tl", "tc", "tr", "bl", "bc", "br"},
                new String[] {"Arriba izquierda", "Arriba centro", "Arriba derecha",
                        "Abajo izquierda", "Abajo centro", "Abajo derecha"},
                new String[] {"Top Left", "Top Center", "Top Right",
                        "Bottom Left", "Bottom Center", "Bottom Right"}, 0, true));
        options.add(new Option(TAB_PERFORMANCE, "NX_FPS_SIZE",
                "Tamaño de superposición", "Overlay Size",
                "Cambia el tamano del texto del contador de rendimiento",
                "Changes how large the performance counter text appears",
                new String[] {"small", "medium", "large"},
                new String[] {"PEQ", "MEDIO", "GRANDE"},
                new String[] {"SMALL", "MED", "LARGE"}, 1, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_FPS_BG",
                "Fondo de superposición", "Overlay Background",
                "Oscuro agrega una caja detras del texto; Transparente muestra solo las letras",
                "Dark adds a shaded box behind the numbers; Transparent shows text only",
                new String[] {"dark", "transparent"},
                new String[] {"OSCURO", "TRANSP."},
                new String[] {"DARK", "TRANSP."}, 0, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_ACHIEVEMENT_TOAST",
                "Notificación de logros", "Achievement Popups",
                "Muestra un aviso en pantalla cuando desbloqueas un trofeo o premio",
                "Shows a pop-up banner on screen when you unlock a trophy or award",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 1, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_ACH_TOAST_SIZE",
                "Tamaño de notificación", "Popup Size",
                "Cambia que tan grande se ve el aviso de logros en pantalla",
                "Changes how big achievement pop-ups look on screen",
                new String[] {"small", "medium", "large"},
                new String[] {"PEQ", "MEDIO", "GRANDE"},
                new String[] {"SMALL", "MED", "LARGE"}, 1, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_ACH_TOAST_POS",
                "Posición de notificación", "Popup Position",
                "Elige en que parte de la pantalla aparece el aviso de logros",
                "Chooses where achievement pop-ups appear on screen",
                new String[] {"tc", "tl", "tr", "bc"},
                new String[] {"Arriba centro", "Arriba izquierda", "Arriba derecha", "Abajo centro"},
                new String[] {"Top Center", "Top Left", "Top Right", "Bottom Center"}, 0, true));
        options.add(new Option(TAB_PERFORMANCE, "NX_ACH_TOAST_SFX",
                "Sonido de notificación", "Popup Sound",
                "Reproduce un sonido propio al desbloquear trofeos, platino o premios de Thieves Den",
                "Plays a unique sound when unlocking Trophies, Platinum, or Thieves Den awards",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 1, false));
        options.add(new Option(TAB_PERFORMANCE, "NX_ACH_TOAST_VOL",
                "Volumen de notificación", "Popup Volume",
                "Ajusta que tan fuerte suenan los avisos de logros",
                "Adjusts how loud achievement pop-up sounds play",
                new String[] {"25", "50", "75", "100"},
                new String[] {"25%", "50%", "75%", "100%"},
                new String[] {"25%", "50%", "75%", "100%"}, 3, false));
        options.add(new Option(TAB_CONTROLS, "NX_SCREENSHOT_BTN",
                "Botón de captura en pantalla", "On-Screen Screenshot Button",
                "Agrega un boton de camara editable en Editar Diseno; guarda PNG en Pictures/Persona 5 Royal",
                "Adds a movable camera button (customize in Edit Layout); saves PNGs to Pictures/Persona 5 Royal",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 0, false));
        options.add(new Option(TAB_CONTROLS, "NX_SCREENSHOT_FPS",
                "Incluir FPS en capturas", "Include FPS in Screenshots",
                "Dibuja el contador de rendimiento activo dentro de las capturas guardadas",
                "Includes the active FPS performance counter inside saved screenshots",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 0, false));
        options.add(new Option(TAB_CONTROLS, "NX_SCREENSHOT_NO_HUD",
                "Ocultar HUD en capturas", "Hide HUD in Screenshots",
                "Captura solo el mundo 3D sin la interfaz 2D (vuelve a normal en pantallas 2D/menus)",
                "Captures only the 3D world without the 2D HUD (auto-falls back on 2D/menu screens)",
                new String[] {"0", "1"},
                new String[] {"VER", "OCULTAR"},
                new String[] {"SHOW", "HIDE"}, 0, false));
        options.add(new Option(TAB_FILES, "NX_ENABLE_LOG",
                "Registro de depuración (nx.log)", "Debug Logging (nx.log)",
                "Guarda un archivo de diagnostico mientras juegas para reportar errores (los cierres siempre se guardan)",
                "Saves a diagnostic log while playing to help troubleshoot bugs (crashes are always saved)",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 1, false));
        options.add(new Option(TAB_FILES, "NX_DEBUG_TRACE_BTN",
                "Botón de captura de depuración (L0)", "Debug Trace Button (L0)",
                "Solo para depuracion: agrega un boton L0 arriba para capturar datos graficos y 1 imagen",
                "For troubleshooting only: adds a top L0 button to capture graphics diagnostics and 1 frame",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 0, false));
        options.add(new Option(TAB_FILES, "NX_DEBUG_TRACE_HUD",
                "Volcado de texturas HUD (.bin)", "HUD Texture Dump (.bin)",
                "Solo para depuracion: al pulsar L0 tambien guarda texturas sin comprimir (archivos grandes)",
                "For troubleshooting only: also saves raw game textures when tapping L0 (large files)",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 0, false));

        // CONTROLS (Touchscreen -> Gamepad)
        options.add(new Option(TAB_CONTROLS, "NX_TOUCH_SHOW",
                "Controles táctiles", "On-Screen Controls",
                "Muestra u oculta los botones tactiles en pantalla",
                "Turns the on-screen touch buttons on or off",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 1, false));
        options.add(new Option(TAB_CONTROLS, "NX_TOUCH_HIDE",
                "Ocultar controles táctiles", "Hide Touch Controls",
                "Vuelve invisibles los botones tactiles, pero siguen funcionando al tocarlos",
                "Makes touch buttons invisible while still letting you tap them",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 0, false));
        options.add(new Option(TAB_CONTROLS, "NX_TOUCH_SIZE",
                "Tamaño de botones", "Button Size",
                "Hace mas grandes o pequenos los botones tactiles",
                "Makes on-screen touch buttons larger or smaller",
                new String[] {"80", "100", "125"},
                new String[] {"PEQ", "NORMAL", "GRANDE"},
                new String[] {"SMALL", "NORMAL", "LARGE"}, 1, false));
        options.add(new Option(TAB_CONTROLS, "NX_TOUCH_OPACITY",
                "Opacidad de botones", "Button Opacity",
                "Controla que tan transparentes se ven los botones sobre el juego",
                "Controls how see-through the touch buttons look over the game",
                new String[] {"50", "85", "100"},
                new String[] {"50%", "85%", "100%"},
                new String[] {"50%", "85%", "100%"}, 1, false));
        options.add(new Option(TAB_CONTROLS, "NX_STICK_SMOOTH",
                "Suavizado de palanca táctil", "Joystick Smoothing",
                "Suaviza el movimiento de la palanca y la camara tactil para evitar saltos bruscos",
                "Smooths touch stick movement and camera turns so aiming feels less twitchy",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 1, false));
        options.add(new Option(TAB_CONTROLS, "NX_STICK_RECENTER",
                "Recentrado de palanca táctil", "Touch Stick Drag-Recenter",
                "La palanca izquierda tactil te sigue si deslizas el pulgar demasiado lejos",
                "Follows your thumb if you drag past the edge of the virtual left stick",
                new String[] {"0", "1"},
                new String[] {"NO", "SÍ"},
                new String[] {"OFF", "ON"}, 0, false));
        options.add(new Option(TAB_CONTROLS, "NX_TOUCH_HAPTICS",
                "Vibración táctil de botones", "Touch Button Haptics",
                "Vibracion breve del telefono cada vez que tocas un boton virtual",
                "Short phone vibration pulse whenever you tap an on-screen button",
                new String[] {"0", "1", "2"},
                new String[] {"NO", "SUAVE", "FUERTE"},
                new String[] {"OFF", "LIGHT", "STRONG"}, 0, false));
        options.add(new Option(TAB_CONTROLS, "NX_VIBRATION",
                "Vibración del juego", "Game Vibration",
                "Fuerza de la vibracion del juego en tu telefono o mando",
                "How strong in-game rumble feels on your phone or controller",
                new String[] {"0", "50", "100"},
                new String[] {"NO", "50%", "100%"},
                new String[] {"OFF", "50%", "100%"}, 0, false));
        options.add(new Option(TAB_CONTROLS, "NX_GYRO",
                "Controles de movimiento (Dardos)", "Motion Controls (Darts)",
                "Usa las palancas, el giroscopio del telefono o ambos para apuntar en los dardos",
                "Use sticks, your phone's gyroscope, or both to aim in the Darts minigame",
                new String[] {"0", "1", "2"},
                new String[] {"PALANCA", "GIROSCOPIO", "AMBOS"},
                new String[] {"STICK", "GYRO", "BOTH"}, 0, false));
        options.add(new Option(TAB_CONTROLS, "NX_GYRO_SENS",
                "Sensibilidad de giroscopio", "Gyro Sensitivity",
                "Ajusta que tan rapido responde el giroscopio al apuntar en los dardos",
                "Adjusts how fast gyroscope tilting moves your aim in Darts",
                new String[] {"50", "100", "150"},
                new String[] {"BAJA", "MEDIA", "ALTA"},
                new String[] {"LOW", "MED", "HIGH"}, 1, false));
        options.add(new Option(TAB_CONTROLS, "NX_STICK_SENSITIVITY",
                "Sensibilidad palanca táctil", "Touch Stick Sensitivity",
                "Que tan rapido responde la palanca izquierda tactil al moverte",
                "How fast the on-screen left stick responds when moving",
                new String[] {"50", "75", "100", "125", "150", "200"},
                new String[] {"50%", "75%", "100%", "125%", "150%", "200%"},
                new String[] {"50%", "75%", "100%", "125%", "150%", "200%"}, 2, true));
        options.add(new Option(TAB_CONTROLS, "NX_CAMERA_SENSITIVITY",
                "Sensibilidad cámara táctil", "Touch Camera Sensitivity",
                "Que tan rapido gira la camara al deslizar el dedo en pantalla",
                "How fast the camera turns when dragging your finger across the screen",
                new String[] {"50", "75", "100", "125", "150", "200", "250"},
                new String[] {"50%", "75%", "100%", "125%", "150%", "200%", "250%"},
                new String[] {"50%", "75%", "100%", "125%", "150%", "200%", "250%"}, 2, true));
        options.add(new Option(TAB_CONTROLS, "NX_GAMEPAD_LAYOUT",
                "Distribución del mando físico", "Physical Gamepad Layout",
                "Elige si los botones A/B/X/Y de tu mando Bluetooth o USB siguen el orden de Nintendo o Xbox",
                "Matches your Bluetooth or USB controller's A/B/X/Y buttons to Nintendo or Xbox order",
                new String[] {"0", "1"},
                new String[] {"NINTENDO", "XBOX / PC"},
                new String[] {"NINTENDO", "XBOX / PC"}, 0, false));
        options.add(new Option(TAB_CONTROLS, "NX_STICK_DEADZONE",
                "Zona muerta del mando", "Physical Stick Deadzone",
                "Ignora pequenos movimientos de palanca en mandos con desgaste o drift",
                "Ignores tiny thumbstick drift on worn physical controllers",
                new String[] {"5", "10", "15", "20"},
                new String[] {"5%", "10%", "15%", "20%"},
                new String[] {"5%", "10%", "15%", "20%"}, 1, false));
    }

    // ---- UI construction (Direction A: P5 Pause / Calling Card) ----

    private void buildUi(boolean playIntro) {
        FrameLayout root = new FrameLayout(this);
        rootFrame = root;
        root.setBackgroundColor(P5Theme.INK_BLACK);

        // Full-bleed background canvas
        bgView = new P5BackgroundView(this);
        root.addView(bgView, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        // Foreground two-zone landscape deck (respects display cutouts)
        foregroundRoot = new LinearLayout(this);
        foregroundRoot.setOrientation(LinearLayout.HORIZONTAL);
        foregroundRoot.setClipChildren(false);
        foregroundRoot.setClipToPadding(false);
        root.addView(foregroundRoot, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        foregroundRoot.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
            @Override
            public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
                int left = 0, right = 0, top = 0, bottom = 0;
                if (Build.VERSION.SDK_INT >= 28) {
                    DisplayCutout dc = insets.getDisplayCutout();
                    if (dc != null) {
                        left = dc.getSafeInsetLeft();
                        right = dc.getSafeInsetRight();
                        top = dc.getSafeInsetTop();
                        bottom = dc.getSafeInsetBottom();
                    }
                }
                v.setPadding(left, top, right, bottom);
                return insets;
            }
        });

        // LEFT COMMAND RAIL
        LinearLayout leftRail = buildLeftRail();
        foregroundRoot.addView(leftRail, new LinearLayout.LayoutParams(
                dp(236), LinearLayout.LayoutParams.MATCH_PARENT));

        // RIGHT DYNAMIC STAGE + ADAPTIVE CONTROLLER HINT BAR
        LinearLayout rightCol = new LinearLayout(this);
        rightCol.setOrientation(LinearLayout.VERTICAL);
        rightCol.setClipChildren(false);
        rightCol.setClipToPadding(false);
        rightCol.setPadding(dp(34), dp(14), dp(22), dp(10));
        foregroundRoot.addView(rightCol, new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.MATCH_PARENT, 1f));

        FrameLayout rightStage = new FrameLayout(this);
        rightStage.setClipChildren(false);
        rightStage.setClipToPadding(false);
        rightCol.addView(rightStage, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        controllerHintBar = new P5Views.ControllerHintBar(this);
        controllerHintBar.setVisibility(View.GONE);
        LinearLayout.LayoutParams hbLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(26));
        hbLp.topMargin = dp(4);
        rightCol.addView(controllerHintBar, hbLp);

        tabPanels[TAB_PLAY] = buildPlayPanel();
        tabPanels[TAB_DISPLAY] = buildSettingsPanel(TAB_DISPLAY, t("PANTALLA", "DISPLAY"), "");
        tabPanels[TAB_PERFORMANCE] = buildSettingsPanel(TAB_PERFORMANCE, t("RENDIMIENTO", "PERFORMANCE"), "");
        tabPanels[TAB_CONTROLS] = buildControlsPanel();
        tabPanels[TAB_FILES] = buildFilesPanel();

        for (int i = 0; i < TAB_COUNT; i++) {
            tabPanels[i].setVisibility(i == TAB_PLAY ? View.VISIBLE : View.GONE);
            rightStage.addView(tabPanels[i], new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        }

        if (playIntro) {
            introOverlay = new P5Views.IntroOverlayView(this);
            root.addView(introOverlay, new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        }

        setContentView(root);
        selectTab(TAB_PLAY, false);
    }

    private LinearLayout buildLeftRail() {
        LinearLayout rail = new LinearLayout(this);
        rail.setOrientation(LinearLayout.VERTICAL);
        rail.setClipChildren(false);
        rail.setClipToPadding(false);
        rail.setPadding(dp(12), dp(12), dp(12), dp(12));

        // Ransom-cut P5R Masthead
        P5Views.CutTitleView masthead = new P5Views.CutTitleView(this);
        LinearLayout.LayoutParams mhLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(58));
        mhLp.bottomMargin = dp(8);
        rail.addView(masthead, mhLp);

        // 5 Slanted Pause-Menu Tabs
        final String[] tabNames = {
            t("JUGAR", "PLAY"),
            t("PANTALLA", "DISPLAY"),
            t("RENDIMIENTO", "PERFORMANCE"),
            t("CONTROLES", "CONTROLS"),
            t("ARCHIVOS", "FILES")
        };
        final String[] tabNums = {"01", "02", "03", "04", "05"};

        LinearLayout navGroup = new LinearLayout(this);
        navGroup.setOrientation(LinearLayout.VERTICAL);
        navGroup.setClipChildren(false);
        for (int i = 0; i < TAB_COUNT; i++) {
            final int idx = i;
            P5Views.NavTabView tab = new P5Views.NavTabView(this, tabNames[i], tabNums[i]);
            tab.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    selectTab(idx, true);
                }
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(40));
            lp.bottomMargin = dp(3);
            navGroup.addView(tab, lp);
            navTabs[i] = tab;
        }
        // Wrap navGroup in a lightweight flex spacer so bottom pinned Play sits cleanly at the foot
        ScrollView navScroll = new ScrollView(this);
        navScroll.setVerticalScrollBarEnabled(false);
        navScroll.setOverScrollMode(View.OVER_SCROLL_NEVER);
        navScroll.setClipChildren(false);
        navScroll.addView(navGroup);
        rail.addView(navScroll, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        // Hybrid Pinned PLAY button (hidden on TAB_PLAY, visible on all other tabs)
        pinnedPlay = new P5Views.SlashButton(this, t("JUGAR", "PLAY"), true, 46);
        pinnedPlay.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) { onPlayClicked(); }
        });
        LinearLayout.LayoutParams ppLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(46));
        ppLp.topMargin = dp(6);
        ppLp.rightMargin = dp(18);
        rail.addView(pinnedPlay, ppLp);

        // Compact bottom version / alert stamp (tap opens FILES -> ABOUT, or FILES -> DATA when warning)
        railStatusText = new TextView(this);
        railStatusText.setTypeface(P5Theme.monoBold());
        railStatusText.setTextSize(10.5f);
        railStatusText.setTextColor(P5Theme.MUTED_TEXT);
        railStatusText.setSingleLine(true);
        railStatusText.setEllipsize(android.text.TextUtils.TruncateAt.END);
        railStatusText.setPadding(dp(6), dp(5), dp(14), dp(2));
        railStatusText.setClickable(true);
        railStatusText.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.tab(Launcher.this);
                CharSequence cur = railStatusText.getText();
                int targetSub = (cur != null && cur.toString().startsWith("! ")) ? 0 : 3;
                selectTab(TAB_FILES, true);
                selectSubTab(TAB_FILES, targetSub, true);
            }
        });
        rail.addView(railStatusText);

        return rail;
    }

    private View buildPlayPanel() {
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setClipChildren(false);

        // Top-right: Active Profile Spec Badges
        LinearLayout specBar = new LinearLayout(this);
        specBar.setOrientation(LinearLayout.HORIZONTAL);
        specBar.setGravity(Gravity.END | Gravity.CENTER_VERTICAL);
        specBar.setClipChildren(false);

        specRes = addSpecBadge(specBar, "RES", "540P", true, TAB_DISPLAY, 0);
        specView = addSpecBadge(specBar, "VIEW", "16:9", false, TAB_DISPLAY, 2);
        specFps = addSpecBadge(specBar, "FPS", "30", false, TAB_PERFORMANCE, 0);
        specGfx = addSpecBadge(specBar, "GFX", "LOW", false, TAB_PERFORMANCE, 1);
        specExtra = addSpecBadge(specBar, "ENH", "OFF", false, TAB_DISPLAY, 1);
        addSpecBadge(specBar, "LOGS", "EXPORT", false, TAB_FILES, 2);
        panel.addView(specBar, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        // Top-right rounded-corner Achievements button (Home screen only)
        LinearLayout achRow = new LinearLayout(this);
        achRow.setOrientation(LinearLayout.HORIZONTAL);
        achRow.setGravity(Gravity.END | Gravity.CENTER_VERTICAL);
        achRow.setClipChildren(false);
        achievementsBtn = new P5Views.RoundedAchievementButton(this, t("LOGROS", "ACHIEVEMENTS"));
        achievementsBtn.setShowKeyBadge(controllerMode);
        achievementsBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.confirm(Launcher.this);
                openAchievementsPage();
            }
        });
        LinearLayout.LayoutParams abLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, dp(38));
        abLp.topMargin = dp(8);
        achRow.addView(achievementsBtn, abLp);
        panel.addView(achRow, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        refreshAchievementsBadge();

        // Breathing space so procedural P5 art or custom wallpaper shines
        View spacer = new View(this);
        panel.addView(spacer, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        // Bottom Launch Bar: READY TO PLAY status box directly beside Hero PLAY Slash Button
        LinearLayout bottomRow = new LinearLayout(this);
        bottomRow.setOrientation(LinearLayout.HORIZONTAL);
        bottomRow.setGravity(Gravity.END | Gravity.CENTER_VERTICAL);
        bottomRow.setClipChildren(false);

        heroStatusCard = new P5Views.AngledRowLayout(this);
        heroStatusCard.setOrientation(LinearLayout.VERTICAL);
        heroStatusCard.setGravity(Gravity.CENTER_VERTICAL);
        heroStatusTitle = new TextView(this);
        heroStatusTitle.setTypeface(P5Theme.displayBold());
        heroStatusTitle.setTextSize(13f);
        heroStatusTitle.setSingleLine(true);
        heroStatusTitle.setTextColor(P5Theme.ACID_YELLOW);
        heroStatusCard.addView(heroStatusTitle);

        heroStatusBody = new TextView(this);
        heroStatusBody.setTypeface(P5Theme.bodyRegular());
        heroStatusBody.setTextSize(11.5f);
        heroStatusBody.setTextColor(P5Theme.PAPER_WHITE);
        heroStatusBody.setSingleLine(true);
        heroStatusBody.setEllipsize(android.text.TextUtils.TruncateAt.MIDDLE);
        heroStatusCard.addView(heroStatusBody);

        LinearLayout.LayoutParams stLp = new LinearLayout.LayoutParams(0, dp(58), 1f);
        stLp.rightMargin = dp(12);
        bottomRow.addView(heroStatusCard, stLp);

        heroPlay = new P5Views.SlashButton(this, t("JUGAR", "PLAY"), true, 62);
        heroPlay.enableHeroSheen(true);
        heroPlay.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) { onPlayClicked(); }
        });
        LinearLayout.LayoutParams hpLp = new LinearLayout.LayoutParams(dp(236), dp(62));
        bottomRow.addView(heroPlay, hpLp);

        panel.addView(bottomRow, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        return panel;
    }

    private P5Views.SpecBadge addSpecBadge(LinearLayout bar, String key, String val, boolean accent,
                                           final int targetTab, final int targetSubTab) {
        P5Views.SpecBadge b = new P5Views.SpecBadge(this, key, val, accent);
        b.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) { selectTab(targetTab, targetSubTab, true); }
        });
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, dp(28));
        lp.leftMargin = dp(6);
        bar.addView(b, lp);
        return b;
    }

    private void addGroupHeader(LinearLayout parent, String label, boolean topGap) {
        P5Views.GroupSubHeaderView gh = new P5Views.GroupSubHeaderView(this, label);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(22));
        lp.topMargin = topGap ? dp(8) : 0;
        lp.bottomMargin = dp(4);
        parent.addView(gh, lp);
    }

    private void addHeaderWithSubTabs(LinearLayout col, final int tab, String title, String[] subLabels) {
        FrameLayout headerRow = new FrameLayout(this);
        headerRow.setClipChildren(false);
        headerRow.setClipToPadding(false);

        P5Views.SectionHeaderView hdr = new P5Views.SectionHeaderView(this, title, "");
        headerRow.addView(hdr, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, dp(44)));

        P5Views.SubTabBar bar = new P5Views.SubTabBar(this, subLabels, 0, new P5Views.SubTabBar.OnSubTabListener() {
            @Override
            public void onPick(int index) {
                selectSubTab(tab, index, true);
            }
        });
        subTabBars[tab] = bar;
        subTabCount[tab] = subLabels.length;
        activeSubTab[tab] = 0;
        FrameLayout.LayoutParams bLp = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT, dp(32), Gravity.END | Gravity.CENTER_VERTICAL);
        bLp.bottomMargin = dp(2);
        headerRow.addView(bar, bLp);

        LinearLayout.LayoutParams hLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(44));
        hLp.bottomMargin = dp(6);
        col.addView(headerRow, hLp);
    }

    private void tagSubTabFrom(LinearLayout list, int startIndex, int subIdx) {
        for (int i = startIndex; i < list.getChildCount(); i++) {
            rowSubTabs.put(list.getChildAt(i), subIdx);
        }
    }

    private View buildSettingsPanel(int tab, String title, String subtitle) {
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);

        String[] subLabels = (tab == TAB_DISPLAY)
                ? new String[] {t("ESCALADO", "SCALING"), t("MEJORA", "ENHANCE"), t("ENCUADRE", "FRAMING")}
                : new String[] {t("MOTOR", "ENGINE"), t("CALIDAD", "QUALITY"), t("OVERLAY", "OVERLAY")};
        addHeaderWithSubTabs(col, tab, title, subLabels);

        ScrollView scroll = new ScrollView(this);
        scroll.setOverScrollMode(View.OVER_SCROLL_NEVER);
        scroll.setVerticalFadingEdgeEnabled(true);
        scroll.setFadingEdgeLength(dp(14));
        LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        list.setPadding(0, dp(4), 0, dp(16));

        int curSub = 0;
        if (tab == TAB_PERFORMANCE) {
            int pBefore = list.getChildCount();
            addActionRow(list,
                    t("Ajuste recomendado", "Recommended Preset"),
                    t("Aplica ajustes ideales segun la memoria RAM de tu telefono",
                            "Apply tuned settings matched to your device RAM tier"),
                    t("APLICAR", "APPLY"),
                    new View.OnClickListener() {
                        @Override
                        public void onClick(View v) {
                            showPresetPicker();
                        }
                    }, null, null, true);
            tagSubTabFrom(list, pBefore, 0);
        }
        for (Option o : options) {
            if (o.tab != tab) continue;
            if (tab == TAB_DISPLAY) {
                if ("RESOLUTION".equals(o.key)) curSub = 0;
                else if ("NX_FXAA".equals(o.key)) curSub = 1;
                else if ("NX_ULTRAWIDE".equals(o.key)) curSub = 2;
            } else if (tab == TAB_PERFORMANCE) {
                if ("NX_FPS_CAP".equals(o.key)) curSub = 0;
                else if ("GRAPHICS".equals(o.key)) curSub = 1;
                else if ("NX_FPS_MODE".equals(o.key)) curSub = 2;
                // Sub-options tucked cleanly into the Overlay Appearance / Popup Style & Sound modals
                if ("NX_FPS_POS".equals(o.key) || "NX_FPS_SIZE".equals(o.key) || "NX_FPS_BG".equals(o.key)
                        || "NX_ACH_TOAST_SIZE".equals(o.key) || "NX_ACH_TOAST_POS".equals(o.key)
                        || "NX_ACH_TOAST_SFX".equals(o.key) || "NX_ACH_TOAST_VOL".equals(o.key)) {
                    continue;
                }
            }
            int before = list.getChildCount();
            addOptionRow(list, o);
            if (tab == TAB_PERFORMANCE && "NX_FPS_MODE".equals(o.key)) {
                int sIdx = list.getChildCount();
                fpsStyleSub = addActionRow(list,
                        t("Estilo del contador FPS", "Overlay Appearance"),
                        "",
                        t("AJUSTAR", "CUSTOMIZE"),
                        new View.OnClickListener() {
                            @Override
                            public void onClick(View v) {
                                showOptionGroupDialog(
                                        t("Estilo del contador FPS", "Overlay Appearance"),
                                        new String[] {"NX_FPS_POS", "NX_FPS_SIZE", "NX_FPS_BG"});
                            }
                        }, null, null, false);
                if (list.getChildCount() > sIdx) fpsStyleRow = list.getChildAt(sIdx);
            } else if (tab == TAB_PERFORMANCE && "NX_ACHIEVEMENT_TOAST".equals(o.key)) {
                int sIdx = list.getChildCount();
                achStyleSub = addActionRow(list,
                        t("Estilo y sonido de avisos", "Popup Style & Sound"),
                        "",
                        t("AJUSTAR", "CUSTOMIZE"),
                        new View.OnClickListener() {
                            @Override
                            public void onClick(View v) {
                                showOptionGroupDialog(
                                        t("Estilo y sonido de avisos", "Popup Style & Sound"),
                                        new String[] {"NX_ACH_TOAST_POS", "NX_ACH_TOAST_SIZE", "NX_ACH_TOAST_SFX", "NX_ACH_TOAST_VOL"});
                            }
                        }, null, null, false);
                if (list.getChildCount() > sIdx) achStyleRow = list.getChildAt(sIdx);
            }
            tagSubTabFrom(list, before, curSub);
        }
        tabLists[tab] = list;
        tabScrolls[tab] = scroll;
        scroll.addView(list);
        col.addView(scroll, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
        applySubTabVisibility(tab, 0);
        return col;
    }

    private View buildControlsPanel() {
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);

        addHeaderWithSubTabs(col, TAB_CONTROLS, t("CONTROLES", "CONTROLS"),
                new String[] {t("TÁCTIL", "TOUCH"), t("MANDO", "GAMEPAD")});

        ScrollView scroll = new ScrollView(this);
        scroll.setOverScrollMode(View.OVER_SCROLL_NEVER);
        scroll.setVerticalFadingEdgeEnabled(true);
        scroll.setFadingEdgeLength(dp(14));
        LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        list.setPadding(0, dp(4), 0, dp(16));

        int before = list.getChildCount();
        Option touchShow = findOption("NX_TOUCH_SHOW");
        if (touchShow != null) addOptionRow(list, touchShow);

        // Move Controls Editor right beneath master On-Screen Controls toggle
        addActionRow(list,
                t("Posición de controles táctiles", "On-Screen Controls Layout"),
                t("Arrastra, mueve y acomoda los botones tactiles donde te resulte comodo",
                        "Drag and arrange touch buttons wherever they feel comfortable"),
                t("EDITAR", "EDIT LAYOUT"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        if (!hasAccess()) { askAccess(); return; }
                        save();
                        startActivity(new Intent(Launcher.this, ControlsEditor.class));
                    }
                }, null, null, true);
        tagSubTabFrom(list, before, 0);

        int touchGrpStart = list.getChildCount();
        int tsIdx = list.getChildCount();
        touchStyleSub = addActionRow(list,
                t("Apariencia de controles", "Touch Appearance"),
                "",
                t("AJUSTAR", "CUSTOMIZE"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        showOptionGroupDialog(
                                t("Apariencia de controles", "Touch Appearance"),
                                new String[] {"NX_TOUCH_HIDE", "NX_TOUCH_SIZE", "NX_TOUCH_OPACITY"});
                    }
                }, null, null, false);
        if (list.getChildCount() > tsIdx) touchStyleRow = list.getChildAt(tsIdx);

        stickVibSub = addActionRow(list,
                t("Palanca, cámara y vibración", "Stick, Camera & Vibration"),
                "",
                t("AJUSTAR", "CUSTOMIZE"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        showOptionGroupDialog(
                                t("Palanca, cámara y vibración", "Stick, Camera & Vibration"),
                                new String[] {"NX_STICK_SENSITIVITY", "NX_CAMERA_SENSITIVITY",
                                        "NX_STICK_SMOOTH", "NX_STICK_RECENTER",
                                        "NX_TOUCH_HAPTICS", "NX_VIBRATION"});
                    }
                }, null, null, false);

        dartsMotionSub = addActionRow(list,
                t("Controles de movimiento (Dardos)", "Darts Motion Controls"),
                "",
                t("AJUSTAR", "CUSTOMIZE"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        showOptionGroupDialog(
                                t("Controles de movimiento (Dardos)", "Darts Motion Controls"),
                                new String[] {"NX_GYRO", "NX_GYRO_SENS"});
                    }
                }, null, null, false);

        Option shotBtnOpt = findOption("NX_SCREENSHOT_BTN");
        if (shotBtnOpt != null) addOptionRow(list, shotBtnOpt);
        Option shotFpsOpt = findOption("NX_SCREENSHOT_FPS");
        if (shotFpsOpt != null) addOptionRow(list, shotFpsOpt);
        Option shotNoHudOpt = findOption("NX_SCREENSHOT_NO_HUD");
        if (shotNoHudOpt != null) addOptionRow(list, shotNoHudOpt);
        tagSubTabFrom(list, touchGrpStart, 0);

        int gpBefore = list.getChildCount();
        gamepadRemapSub = addActionRow(list,
                t("Remapear mando y atajos", "Controller Remapper & Shortcuts"),
                GamepadRemapper.formatSummary(config, "es".equals(Lang.device())),
                t("REMAPEAR", "REMAP"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        if (!hasAccess()) { askAccess(); return; }
                        save();
                        GamepadRemapper.show(Launcher.this, config, "es".equals(Lang.device()), true, new GamepadRemapper.Callback() {
                            @Override
                            public void onApply(Map<String, String> updates) {
                                config.putAll(updates);
                                writeConfig(new File(dataDir(), "config.txt"), config);
                                syncOptionViews();
                            }
                        });
                    }
                }, null, null, true);
        tagSubTabFrom(list, gpBefore, 1);

        for (Option o : options) {
            if (o.tab != TAB_CONTROLS) continue;
            if (!"NX_GAMEPAD_LAYOUT".equals(o.key) && !"NX_STICK_DEADZONE".equals(o.key)) continue;
            int b = list.getChildCount();
            addOptionRow(list, o);
            tagSubTabFrom(list, b, 1);
        }
        tabLists[TAB_CONTROLS] = list;
        tabScrolls[TAB_CONTROLS] = scroll;
        scroll.addView(list);
        col.addView(scroll, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        LinearLayout qmTip = new LinearLayout(this);
        qmTip.setOrientation(LinearLayout.HORIZONTAL);
        qmTip.setGravity(Gravity.CENTER_VERTICAL);
        qmTip.setFocusable(false);
        GradientDrawable tipBg = new GradientDrawable();
        tipBg.setColor(Color.argb(215, 16, 16, 22));
        tipBg.setCornerRadius(dp(4));
        tipBg.setStroke(dp(1), Color.argb(120, 90, 90, 108));
        qmTip.setBackground(tipBg);
        View tipBar = new View(this);
        tipBar.setBackgroundColor(P5Theme.P5_RED);
        qmTip.addView(tipBar, new LinearLayout.LayoutParams(dp(3), LinearLayout.LayoutParams.MATCH_PARENT));
        TextView tipTv = new TextView(this);
        tipTv.setText(t(
                "MENU RAPIDO  -  Desliza desde el borde izquierdo (tactil) o pulsa - y + juntos (mando)",
                "QUICK MENU  -  Swipe from the left edge (touch) or press - and + together (controller)"));
        tipTv.setTextColor(P5Theme.PAPER_WHITE);
        tipTv.setTextSize(11.5f);
        tipTv.setTypeface(P5Theme.condensedBold());
        tipTv.setSingleLine(true);
        tipTv.setEllipsize(android.text.TextUtils.TruncateAt.END);
        tipTv.setPadding(dp(10), dp(6), dp(10), dp(6));
        qmTip.addView(tipTv, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        LinearLayout.LayoutParams tipLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        tipLp.topMargin = dp(4);
        col.addView(qmTip, tipLp);

        applySubTabVisibility(TAB_CONTROLS, 0);
        return col;
    }

    private View buildFilesPanel() {
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);

        addHeaderWithSubTabs(col, TAB_FILES, t("ARCHIVOS", "FILES"),
                new String[] {t("DATOS", "DATA"), t("APARIENCIA", "APPEARANCE"), t("LOGS", "LOGS"), t("CRÉDITOS", "ABOUT")});

        ScrollView scroll = new ScrollView(this);
        scroll.setOverScrollMode(View.OVER_SCROLL_NEVER);
        scroll.setVerticalFadingEdgeEnabled(true);
        scroll.setFadingEdgeLength(dp(14));
        LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        list.setPadding(0, dp(4), 0, dp(16));

        int filesDataStart = list.getChildCount();

        gameSub = addActionRow(list,
                t("Archivo del juego (.nsp / .xci)", "Game File (.nsp / .xci)"),
                t("Elige tu archivo base de Persona 5 Royal 1.0.0", "Select your Persona 5 Royal 1.0.0 game file"),
                t("ELEGIR", "CHOOSE"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) { pick(PICK_GAME, "*/*", false); }
                }, null, null, false);

        keysSub = addActionRow(list,
                t("Claves (prod.keys)", "Console Keys (prod.keys)"),
                t("Archivo prod.keys necesario para abrir el juego", "Your prod.keys file needed to read the game file"),
                t("ELEGIR", "CHOOSE"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) { pick(PICK_KEYS, "*/*", true); }
                }, null, null, false);

        saveSub = addActionRow(list,
                t("Partidas guardadas", "Save Data"),
                t("Importa partidas (ZIP o carpeta) o guarda una copia en Descargas",
                        "Import saves from a ZIP or folder, or export a backup to Downloads"),
                t("IMPORTAR", "IMPORT"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        if (!hasAccess()) { askAccess(); return; }
                        askImport();
                    }
                },
                t("EXPORTAR", "EXPORT"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        if (!hasAccess()) { askAccess(); return; }
                        exportSaves();
                    }
                }, false);

        saveBackupSub = addActionRow(list,
                t("Copias de seguridad locales", "Quick Save Backup & Restore"),
                t("Guarda y restaura copias rapidas de tus partidas en este dispositivo",
                        "Save and restore quick local snapshots of your saves on this device"),
                t("RESPALDAR", "BACKUP"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        if (!hasAccess()) { askAccess(); return; }
                        quickBackupSaves();
                    }
                },
                t("RESTAURAR", "RESTORE"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        if (!hasAccess()) { askAccess(); return; }
                        askRestoreBackup();
                    }
                }, false);

        achDataSub = addActionRow(list,
                t("Datos de logros", "Achievements Data"),
                t("Sin sincronizar", "Not synced yet"),
                t("REINICIAR", "RESET"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        if (!hasAccess()) { askAccess(); return; }
                        askResetAchievements();
                    }
                },
                t("LIMPIAR ICONOS", "CLEAR ICONS"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        if (!hasAccess()) { askAccess(); return; }
                        askClearAchievementIcons();
                    }
                }, false);

        addActionRow(list,
                t("Traducción / Mod (.cpk)", "Translation / CPK Mod"),
                t("Instala un archivo PATCH1.CPK de traduccion o mod",
                        "Install a PATCH1.CPK translation patch or game mod"),
                t("IMPORTAR CPK", "IMPORT CPK"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        if (!hasAccess()) { askAccess(); return; }
                        pick(PICK_CPK, "*/*", false);
                    }
                }, null, null, false);

        driverSub = addActionRow(list,
                t("Driver de GPU personalizado", "Custom GPU Driver"),
                t("Driver del sistema", "System driver"),
                t("IMPORTAR", "IMPORT"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) { pick(PICK_DRIVER, "*/*", false); }
                },
                t("QUITAR", "REMOVE"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) { removeDriver(); }
                }, false);

        cacheSub = addActionRow(list,
                t("Caché de shaders", "Shader & Pipeline Cache"),
                t("Sin caché", "No cache files"),
                t("BORRAR", "CLEAR"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) { askClearShaderCache(); }
                }, null, null, false);

        pakSub = addActionRow(list,
                t("Paquete de shaders (shaders.pak)", "Shader Bundle (shaders.pak)"),
                t("Sin revisar", "Not checked"),
                t("EMPAQUETAR", "PACK"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) { askPackShaders(); }
                }, null, null, false);

        tagSubTabFrom(list, filesDataStart, 0);
        int filesAppStart = list.getChildCount();

        wpSub = addActionRow(list,
                t("Fondo del lanzador", "Launcher Wallpaper"),
                t("Fondo por defecto", "Default Wallpaper"),
                t("ELEGIR", "CHOOSE"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) { pick(PICK_WALLPAPER, "image/*", false); }
                },
                t("RESTAURAR", "RESET"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) { resetLauncherWallpaper(); }
                }, false);

        // Default Wallpaper Motion (Static / Animated — greyed out when a custom wallpaper is active)
        P5Views.AngledRowLayout motRow = new P5Views.AngledRowLayout(this);
        LinearLayout motTextCol = new LinearLayout(this);
        motTextCol.setOrientation(LinearLayout.VERTICAL);
        motTextCol.setPadding(dp(4), 0, dp(10), 0);
        TextView motTitle = new TextView(this);
        motTitle.setText(t("Movimiento del fondo", "Default Wallpaper Motion"));
        motTitle.setTypeface(P5Theme.condensedBold());
        motTitle.setTextSize(15.5f);
        motTitle.setTextColor(P5Theme.PAPER_WHITE);
        motTextCol.addView(motTitle);
        TextView motDesc = new TextView(this);
        motDesc.setText(t("Estatico ahorra bateria; Animado mueve el fondo con la inclinacion del telefono",
                "Static saves battery; Animated adds moving ribbons and tilt motion"));
        motDesc.setTypeface(P5Theme.bodyRegular());
        motDesc.setTextSize(11.5f);
        motDesc.setTextColor(P5Theme.MUTED_TEXT);
        motTextCol.addView(motDesc);
        motRow.addView(motTextCol, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        String[] motLabels = new String[] {
            t("ESTÁTICO", "STATIC"), t("ANIMADO", "ANIMATED")
        };
        wpMotionSeg = new P5Views.SegmentedControl(this, motLabels, animatedDefaultWallpaper() ? 1 : 0, true,
                new P5Views.SegmentedControl.OnPickListener() {
                    @Override
                    public void onPick(int index) { setAnimatedDefaultWallpaper(index == 1); }
                });
        motRow.addView(wpMotionSeg, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, dp(36)));
        wpMotionRow = motRow;
        LinearLayout.LayoutParams motLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        motLp.bottomMargin = dp(6);
        list.addView(motRow, motLp);

        // Default Wallpaper Halftone Style (active when Default Wallpaper is shown)
        P5Views.AngledRowLayout htRow = new P5Views.AngledRowLayout(this);
        LinearLayout htTextCol = new LinearLayout(this);
        htTextCol.setOrientation(LinearLayout.VERTICAL);
        htTextCol.setPadding(dp(4), 0, dp(10), 0);
        TextView htTitle = new TextView(this);
        htTitle.setText(t("Estilo de semitonos", "Halftone Style"));
        htTitle.setTypeface(P5Theme.condensedBold());
        htTitle.setTextSize(15.5f);
        htTitle.setTextColor(P5Theme.PAPER_WHITE);
        htTextCol.addView(htTitle);
        TextView htDesc = new TextView(this);
        htDesc.setText(t("Patron de puntos decorativos sobre el fondo por defecto",
                "Comic-style dot pattern shown on the default background"));
        htDesc.setTypeface(P5Theme.bodyRegular());
        htDesc.setTextSize(11.5f);
        htDesc.setTextColor(P5Theme.MUTED_TEXT);
        htTextCol.addView(htDesc);
        htRow.addView(htTextCol, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        String[] htLabels = new String[] {
            t("CINTAS", "RIBBONS"), t("ESTRELLA", "STAR HALO"), t("NO", "OFF")
        };
        wpHalftoneSeg = new P5Views.SegmentedControl(this, htLabels, halftoneMode(), false,
                new P5Views.SegmentedControl.OnPickListener() {
                    @Override
                    public void onPick(int index) { setHalftoneMode(index); }
                });
        htRow.addView(wpHalftoneSeg, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, dp(36)));
        wpHalftoneRow = htRow;
        LinearLayout.LayoutParams htLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        htLp.bottomMargin = dp(6);
        list.addView(htRow, htLp);

        // Wallpaper Dim control (active when a custom wallpaper image is applied)
        P5Views.AngledRowLayout dimRow = new P5Views.AngledRowLayout(this);
        LinearLayout dimTextCol = new LinearLayout(this);
        dimTextCol.setOrientation(LinearLayout.VERTICAL);
        dimTextCol.setPadding(dp(4), 0, dp(10), 0);
        TextView dimTitle = new TextView(this);
        dimTitle.setText(t("Oscurecer fondo personalizado", "Wallpaper Dim"));
        dimTitle.setTypeface(P5Theme.condensedBold());
        dimTitle.setTextSize(15.5f);
        dimTitle.setTextColor(P5Theme.PAPER_WHITE);
        dimTextCol.addView(dimTitle);
        TextView dimDesc = new TextView(this);
        dimDesc.setText(t("Oscurece tu imagen personalizada para que los menus sean faciles de leer",
                "Darkens your custom wallpaper so menu text stays easy to read"));
        dimDesc.setTypeface(P5Theme.bodyRegular());
        dimDesc.setTextSize(11.5f);
        dimDesc.setTextColor(P5Theme.MUTED_TEXT);
        dimTextCol.addView(dimDesc);
        dimRow.addView(dimTextCol, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        String[] dimLabels = new String[] {
            t("SUAVE", "LIGHT"), t("MEDIO", "MED"), t("OSCURO", "DARK")
        };
        wpDimSeg = new P5Views.SegmentedControl(this, dimLabels, wallpaperDim(), false,
                new P5Views.SegmentedControl.OnPickListener() {
                    @Override
                    public void onPick(int index) { setWallpaperDim(index); }
                });
        dimRow.addView(wpDimSeg, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, dp(36)));
        wpDimRow = dimRow;
        LinearLayout.LayoutParams dimLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        dimLp.bottomMargin = dp(6);
        list.addView(dimRow, dimLp);

        // Launcher UI Sound Effects toggle
        P5Views.AngledRowLayout sfxRow = new P5Views.AngledRowLayout(this);
        LinearLayout sfxTextCol = new LinearLayout(this);
        sfxTextCol.setOrientation(LinearLayout.VERTICAL);
        sfxTextCol.setPadding(dp(4), 0, dp(10), 0);
        TextView sfxTitle = new TextView(this);
        sfxTitle.setText(t("Sonidos del lanzador", "Launcher Sound Effects"));
        sfxTitle.setTypeface(P5Theme.condensedBold());
        sfxTitle.setTextSize(15.5f);
        sfxTitle.setTextColor(P5Theme.PAPER_WHITE);
        sfxTextCol.addView(sfxTitle);
        TextView sfxDesc = new TextView(this);
        sfxDesc.setText(t("Activa o silencia los sonidos de clic y menus del lanzador",
                "Turns menu clicks and navigation sound effects on or off"));
        sfxDesc.setTypeface(P5Theme.bodyRegular());
        sfxDesc.setTextSize(11.5f);
        sfxDesc.setTextColor(P5Theme.MUTED_TEXT);
        sfxTextCol.addView(sfxDesc);
        sfxRow.addView(sfxTextCol, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        String[] sfxLabels = new String[] { t("NO", "OFF"), t("SÍ", "ON") };
        sfxSeg = new P5Views.SegmentedControl(this, sfxLabels, launcherSfxEnabled() ? 1 : 0, true,
                new P5Views.SegmentedControl.OnPickListener() {
                    @Override
                    public void onPick(int index) { setLauncherSfxEnabled(index == 1); }
                });
        sfxRow.addView(sfxSeg, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, dp(36)));
        LinearLayout.LayoutParams sfxLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        sfxLp.bottomMargin = dp(6);
        list.addView(sfxRow, sfxLp);

        // Launcher Haptics toggle
        P5Views.AngledRowLayout hapRow = new P5Views.AngledRowLayout(this);
        LinearLayout hapTextCol = new LinearLayout(this);
        hapTextCol.setOrientation(LinearLayout.VERTICAL);
        hapTextCol.setPadding(dp(4), 0, dp(10), 0);
        TextView hapTitle = new TextView(this);
        hapTitle.setText(t("Vibración del lanzador", "Launcher Haptics"));
        hapTitle.setTypeface(P5Theme.condensedBold());
        hapTitle.setTextSize(15.5f);
        hapTitle.setTextColor(P5Theme.PAPER_WHITE);
        hapTextCol.addView(hapTitle);
        TextView hapDesc = new TextView(this);
        hapDesc.setText(t("Vibracion suave al tocar pestanas, opciones y el boton JUGAR",
                "Light vibration feedback when tapping tabs, options, and PLAY"));
        hapDesc.setTypeface(P5Theme.bodyRegular());
        hapDesc.setTextSize(11.5f);
        hapDesc.setTextColor(P5Theme.MUTED_TEXT);
        hapTextCol.addView(hapDesc);
        hapRow.addView(hapTextCol, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        String[] hapLabels = new String[] { t("NO", "OFF"), t("SÍ", "ON") };
        hapticsSeg = new P5Views.SegmentedControl(this, hapLabels, launcherHapticsEnabled() ? 1 : 0, true,
                new P5Views.SegmentedControl.OnPickListener() {
                    @Override
                    public void onPick(int index) { setLauncherHapticsEnabled(index == 1); }
                });
        hapRow.addView(hapticsSeg, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, dp(36)));
        LinearLayout.LayoutParams hapLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        hapLp.bottomMargin = dp(6);
        list.addView(hapRow, hapLp);

        addActionRow(list,
                t("Acceso directo con icono propio", "Custom Home Shortcut Icon"),
                t("Crea un acceso directo en tu pantalla de inicio usando la imagen que elijas",
                        "Adds a shortcut to your home screen using any picture you pick"),
                t("ELEGIR", "CHOOSE"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) { pick(PICK_ICON, "image/*", false); }
                }, null, null, false);

        tagSubTabFrom(list, filesAppStart, 1);
        int filesLogsStart = list.getChildCount();

        Option dbgLogOpt = findOption("NX_ENABLE_LOG");
        if (dbgLogOpt != null) addOptionRow(list, dbgLogOpt);
        Option dbgBtnOpt = findOption("NX_DEBUG_TRACE_BTN");
        if (dbgBtnOpt != null) addOptionRow(list, dbgBtnOpt);
        Option dbgHudOpt = findOption("NX_DEBUG_TRACE_HUD");
        if (dbgHudOpt != null) addOptionRow(list, dbgHudOpt);

        addActionRow(list,
                t("Registros de depuración", "Debug Logs"),
                t("Guarda informacion del telefono, ajustes y registros de errores en Download/p5r-log.txt",
                        "Saves device info, settings, and crash logs to Download/p5r-log.txt for bug reports"),
                t("EXPORTAR", "EXPORT LOGS"),
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) { exportLogs(); }
                }, null, null, true);

        tagSubTabFrom(list, filesLogsStart, 2);
        int filesAboutStart = list.getChildCount();

        addActionRow(list,
                t("Persona 5 Royal Android - Fork optimizado (", "Persona 5 Royal Android - Optimized Fork (")
                        + buildVersionShort() + ")",
                t("Mantenido y optimizado por Chakeyy · Licencia GPL-3.0 (Chakeyy/p5r-android)",
                        "Maintained & optimized by Chakeyy · GPL-3.0 License (Chakeyy/p5r-android)"),
                "GITHUB",
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        openExternalUrl("https://github.com/Chakeyy/p5r-android");
                    }
                }, null, null, true);

        addActionRow(list,
                t("Port original de P5R Android", "Upstream P5R Android Port"),
                t("Brandon04Gonzalez - Base original del port de Persona 5 Royal para Android (MIT)",
                        "Brandon04Gonzalez - Original Persona 5 Royal Android port base (MIT)"),
                "GITHUB",
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        openExternalUrl("https://github.com/Brandon04Gonzalez/p5r-android");
                    }
                }, null, null, false);

        addActionRow(list,
                t("Motor base de Nintendo Switch", "Switch Runtime Base"),
                t("BelmanteGu (Projeto Belmante) - Runtime base Super Mario Bros. Wonder Recomp (MIT)",
                        "BelmanteGu (Projeto Belmante) - Super Mario Bros. Wonder Recomp runtime (MIT)"),
                "GITHUB",
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        openExternalUrl("https://github.com/BelmanteGu/SuperMarioWonderRecomp");
                    }
                }, null, null, false);

        addActionRow(list,
                t("Traductor de shaders (Maxwell -> SPIR-V)", "Shader Translator (Maxwell -> SPIR-V)"),
                t("Ryujinx / Ryubing - Traductor de shaders compilado con .NET NativeAOT (MIT)",
                        "Ryujinx / Ryubing - Shader translator compiled via .NET NativeAOT (MIT)"),
                "GITHUB",
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        openExternalUrl("https://github.com/Ryubing/Ryujinx");
                    }
                }, null, null, false);

        addActionRow(list,
                t("Cargador de drivers Adreno", "Custom Adreno Driver Loader"),
                t("Billy Laws (bylaws) - libadrenotools para drivers Turnip/Vulkan personalizados (BSD-2)",
                        "Billy Laws (bylaws) - libadrenotools for custom Turnip/Vulkan drivers (BSD-2)"),
                "GITHUB",
                new View.OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        openExternalUrl("https://github.com/bylaws/libadrenotools");
                    }
                }, null, null, false);

        tagSubTabFrom(list, filesAboutStart, 3);
        tabLists[TAB_FILES] = list;
        tabScrolls[TAB_FILES] = scroll;
        scroll.addView(list);
        col.addView(scroll, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
        applySubTabVisibility(TAB_FILES, 0);
        return col;
    }

    private void addOptionRow(LinearLayout parent, final Option o) {
        P5Views.AngledRowLayout row = new P5Views.AngledRowLayout(this);
        o.rowView = row;

        LinearLayout textCol = new LinearLayout(this);
        textCol.setOrientation(LinearLayout.VERTICAL);
        textCol.setPadding(dp(4), 0, dp(10), 0);

        TextView title = new TextView(this);
        title.setText(t(o.es, o.en));
        title.setTypeface(P5Theme.condensedBold());
        title.setTextSize(15.5f);
        title.setTextColor(P5Theme.PAPER_WHITE);
        textCol.addView(title);

        TextView desc = new TextView(this);
        desc.setText(t(o.descEs, o.descEn));
        desc.setTypeface(P5Theme.bodyRegular());
        desc.setTextSize(11.5f);
        desc.setTextColor(P5Theme.MUTED_TEXT);
        textCol.addView(desc);

        row.addView(textCol, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        if (o.modal) {
            final P5Views.SlashButton btn = new P5Views.SlashButton(this, label(o) + " ▾", false, 38);
            btn.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    P5Views.showPickerDialog(Launcher.this, t(o.es, o.en), labelsOf(o), o.pick,
                            new P5Views.OnModalPick() {
                                @Override
                                public void onPick(int index) {
                                    o.pick = index;
                                    save();
                                    syncOptionViews();
                                }
                            });
                }
            });
            o.modalBtn = btn;
            row.addView(btn, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, dp(38)));
        } else {
            boolean isOffOn = (o.labelsEn.length == 2 && "OFF".equals(o.labelsEn[0]));
            P5Views.SegmentedControl seg = new P5Views.SegmentedControl(this, labelsOf(o), o.pick, isOffOn,
                    new P5Views.SegmentedControl.OnPickListener() {
                        @Override
                        public void onPick(int index) {
                            o.pick = index;
                            save();
                            syncOptionViews();
                        }
                    });
            o.segView = seg;
            row.addView(seg, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, dp(36)));
        }

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = dp(6);
        parent.addView(row, lp);
    }

    private TextView addActionRow(LinearLayout parent, String titleText, String subText,
                                  String btn1Label, View.OnClickListener click1,
                                  String btn2Label, View.OnClickListener click2, boolean highlight) {
        P5Views.AngledRowLayout row = new P5Views.AngledRowLayout(this);
        row.setHighlight(highlight);

        LinearLayout textCol = new LinearLayout(this);
        textCol.setOrientation(LinearLayout.VERTICAL);
        textCol.setPadding(dp(4), 0, dp(10), 0);

        TextView title = new TextView(this);
        title.setText(titleText);
        title.setTypeface(P5Theme.condensedBold());
        title.setTextSize(15.5f);
        title.setTextColor(P5Theme.PAPER_WHITE);
        textCol.addView(title);

        TextView sub = new TextView(this);
        sub.setText(subText);
        sub.setTypeface(P5Theme.bodyRegular());
        sub.setTextSize(11.5f);
        sub.setTextColor(P5Theme.MUTED_TEXT);
        textCol.addView(sub);

        row.addView(textCol, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        P5Views.SlashButton b1 = new P5Views.SlashButton(this, btn1Label, highlight, 38);
        b1.setOnClickListener(click1);
        LinearLayout.LayoutParams lp1 = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, dp(38));
        row.addView(b1, lp1);

        if (btn2Label != null && click2 != null) {
            P5Views.SlashButton b2 = new P5Views.SlashButton(this, btn2Label, false, 38);
            b2.setOnClickListener(click2);
            LinearLayout.LayoutParams lp2 = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(38));
            lp2.leftMargin = dp(6);
            row.addView(b2, lp2);
        }

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = dp(6);
        parent.addView(row, lp);
        return sub;
    }

    // ---- Tab switching & Hybrid Pinned Play logic ----

    private void applySubTabVisibility(int tab, int subIdx) {
        LinearLayout list = (tab >= 0 && tab < TAB_COUNT) ? tabLists[tab] : null;
        if (list == null) return;
        for (int i = 0; i < list.getChildCount(); i++) {
            View child = list.getChildAt(i);
            Integer s = rowSubTabs.get(child);
            if (s != null) {
                child.setVisibility(s == subIdx ? View.VISIBLE : View.GONE);
            }
        }
    }

    private void animateVisibleRows(int tab) {
        LinearLayout list = (tab >= 0 && tab < TAB_COUNT) ? tabLists[tab] : null;
        if (list == null) return;
        int vis = 0;
        for (int r = 0; r < list.getChildCount(); r++) {
            View row = list.getChildAt(r);
            if (row.getVisibility() != View.VISIBLE) continue;
            row.animate().cancel();
            Object tag = row.getTag();
            float targetAlpha = (tag instanceof Float) ? (Float) tag : 1.0f;
            if (vis < 8) {
                row.setAlpha(0f);
                row.setTranslationX(dp(20));
                row.animate().alpha(targetAlpha).translationX(0f)
                        .setStartDelay(vis * 22L)
                        .setDuration(145)
                        .setInterpolator(new DecelerateInterpolator())
                        .start();
            } else {
                row.setAlpha(targetAlpha);
                row.setTranslationX(0f);
            }
            vis++;
        }
    }

    private void selectSubTab(int tab, int subIdx, boolean animate) {
        if (tab < 0 || tab >= TAB_COUNT || subTabCount[tab] <= 0) return;
        int clamped = Math.max(0, Math.min(subTabCount[tab] - 1, subIdx));
        if (animate && clamped == activeSubTab[tab]) return;
        activeSubTab[tab] = clamped;
        if (subTabBars[tab] != null) subTabBars[tab].setSelected(clamped);
        applySubTabVisibility(tab, clamped);
        if (tabScrolls[tab] != null) tabScrolls[tab].scrollTo(0, 0);
        if (animate) animateVisibleRows(tab);
        focusedRowIdx = 0;
        focusedBtnIdx = 0;
        if (controllerMode && tab == activeTab) {
            refreshControllerFocus(false);
            updateControllerHints();
        }
    }

    private void selectTab(int idx, boolean animate) {
        selectTab(idx, 0, animate);
    }

    private void selectTab(int idx, int subIdx, boolean animate) {
        if (animate && idx == activeTab && (subTabCount[idx] == 0 || subIdx == activeSubTab[idx])) return;
        boolean sameTab = (idx == activeTab);
        activeTab = idx;
        if (idx == TAB_PLAY) homeFocusAch = false;
        if (subTabCount[idx] > 0) {
            int clamped = Math.max(0, Math.min(subTabCount[idx] - 1, subIdx));
            activeSubTab[idx] = clamped;
            if (subTabBars[idx] != null) subTabBars[idx].setSelected(clamped);
            applySubTabVisibility(idx, clamped);
        }
        if (sameTab && animate) {
            if (tabScrolls[idx] != null) tabScrolls[idx].scrollTo(0, 0);
            animateVisibleRows(idx);
            focusedRowIdx = 0;
            focusedBtnIdx = 0;
            if (controllerMode) {
                refreshControllerFocus(false);
                updateControllerHints();
            }
            return;
        }
        if (animate) {
            P5Feedback.tab(this);
        }
        for (int i = 0; i < TAB_COUNT; i++) {
            navTabs[i].setActive(i == idx, animate);
            boolean show = (i == idx);
            View panel = tabPanels[i];
            if (show) {
                panel.setVisibility(View.VISIBLE);
                if (tabScrolls[i] != null) tabScrolls[i].scrollTo(0, 0);
                LinearLayout list = tabLists[i];
                if (animate && list != null) {
                    panel.animate().cancel();
                    panel.setAlpha(1f);
                    panel.setTranslationX(0f);
                    // Crisp slide-in on the section header
                    if (panel instanceof ViewGroup && ((ViewGroup) panel).getChildCount() > 0) {
                        View hdr = ((ViewGroup) panel).getChildAt(0);
                        hdr.animate().cancel();
                        hdr.setAlpha(0f);
                        hdr.setTranslationX(dp(14));
                        hdr.animate().alpha(1f).translationX(0f)
                                .setDuration(140).setInterpolator(new DecelerateInterpolator()).start();
                    }
                    // Staggered kinetic entrance for visible settings rows in active sub-tab
                    animateVisibleRows(i);
                } else if (animate) {
                    panel.animate().cancel();
                    panel.setAlpha(0f);
                    panel.setTranslationX(dp(18));
                    panel.animate().alpha(1f).translationX(0f)
                            .setDuration(170).setInterpolator(new DecelerateInterpolator()).start();
                } else {
                    panel.setAlpha(1f);
                    panel.setTranslationX(0f);
                }
            } else {
                panel.setVisibility(View.GONE);
            }
        }

        // Hybrid Play button: hidden on TAB_PLAY (Hero Play is on stage), pinned on Settings tabs
        boolean showPinned = (idx != TAB_PLAY);
        if (showPinned) {
            boolean wasHidden = pinnedPlay.getVisibility() != View.VISIBLE;
            pinnedPlay.setVisibility(View.VISIBLE);
            if (animate && wasHidden) {
                pinnedPlay.setAlpha(0f);
                pinnedPlay.setTranslationY(dp(14));
                pinnedPlay.animate().alpha(1f).translationY(0f)
                        .setDuration(160).setInterpolator(new DecelerateInterpolator()).start();
            } else {
                pinnedPlay.setAlpha(1f);
                pinnedPlay.setTranslationY(0f);
            }
        } else {
            pinnedPlay.setVisibility(View.GONE);
        }

        bgView.setSettingsMode(idx != TAB_PLAY, animate);

        focusedRowIdx = 0;
        focusedBtnIdx = 0;
        if (controllerMode) {
            refreshControllerFocus(false);
            updateControllerHints();
        }
    }

    // ---- Physical Controller Navigation Engine ----

    private boolean hasPhysicalGamepad() {
        int[] ids = InputDevice.getDeviceIds();
        for (int id : ids) {
            InputDevice dev = InputDevice.getDevice(id);
            if (dev == null || dev.isVirtual()) continue;
            if ((dev.getSources() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD) {
                return true;
            }
        }
        return false;
    }

    private void resetLauncherStickState() {
        stickRepeatHandler.removeCallbacks(stickRepeatTask);
        stickDirX = 0;
        stickDirY = 0;
        ltDown = false;
        rtDown = false;
    }

    private void setControllerMode(boolean active) {
        if (controllerMode == active) return;
        controllerMode = active;
        P5Views.setControllerModeActive(active);
        for (int t = 0; t < TAB_COUNT; t++) {
            if (subTabBars[t] != null) subTabBars[t].setShowTriggers(active);
        }
        if (achievementsBtn != null) {
            achievementsBtn.setShowKeyBadge(active);
        }
        if (achievementsOverlay != null) {
            achievementsOverlay.setControllerMode(active);
        }
        if (controllerHintBar != null) {
            controllerHintBar.setVisibility(active ? View.VISIBLE : View.GONE);
        }
        if (active) {
            refreshControllerFocus(true);
            updateControllerHints();
        } else {
            clearControllerFocusVisuals();
        }
    }

    private void clearControllerFocusVisuals() {
        if (heroPlay != null) heroPlay.setControllerFocused(false);
        if (achievementsBtn != null) achievementsBtn.setControllerFocused(false);
        for (int t = 0; t < TAB_COUNT; t++) {
            LinearLayout list = tabLists[t];
            if (list == null) continue;
            for (int i = 0; i < list.getChildCount(); i++) {
                View child = list.getChildAt(i);
                if (child instanceof P5Views.AngledRowLayout) {
                    P5Views.AngledRowLayout row = (P5Views.AngledRowLayout) child;
                    row.setControllerFocused(false);
                    setRowChildFocusVisuals(row, false, -1);
                }
            }
        }
    }

    private boolean isRowInteractive(P5Views.AngledRowLayout row) {
        if (row.getVisibility() != View.VISIBLE) return false;
        Object tag = row.getTag();
        if (tag instanceof Float && ((Float) tag) < 0.7f) return false;
        if (row.getAlpha() < 0.7f && tag == null) return false;
        for (int i = 0; i < row.getChildCount(); i++) {
            View c = row.getChildAt(i);
            if ((c instanceof P5Views.SegmentedControl || c instanceof P5Views.SlashButton) && c.isEnabled()) {
                return true;
            }
        }
        return false;
    }

    private List<P5Views.AngledRowLayout> getInteractiveRows(int tab) {
        List<P5Views.AngledRowLayout> out = new ArrayList<>();
        LinearLayout list = (tab >= 0 && tab < TAB_COUNT) ? tabLists[tab] : null;
        if (list == null) return out;
        for (int i = 0; i < list.getChildCount(); i++) {
            View child = list.getChildAt(i);
            if (child instanceof P5Views.AngledRowLayout && isRowInteractive((P5Views.AngledRowLayout) child)) {
                out.add((P5Views.AngledRowLayout) child);
            }
        }
        return out;
    }

    private P5Views.SegmentedControl findSegmentedInRow(P5Views.AngledRowLayout row) {
        for (int i = 0; i < row.getChildCount(); i++) {
            View c = row.getChildAt(i);
            if (c instanceof P5Views.SegmentedControl && c.isEnabled()) return (P5Views.SegmentedControl) c;
        }
        return null;
    }

    private List<P5Views.SlashButton> findButtonsInRow(P5Views.AngledRowLayout row) {
        List<P5Views.SlashButton> out = new ArrayList<>();
        for (int i = 0; i < row.getChildCount(); i++) {
            View c = row.getChildAt(i);
            if (c instanceof P5Views.SlashButton && c.isEnabled()) out.add((P5Views.SlashButton) c);
        }
        return out;
    }

    private void setRowChildFocusVisuals(P5Views.AngledRowLayout row, boolean rowFocused, int btnIdx) {
        int seenBtn = 0;
        for (int i = 0; i < row.getChildCount(); i++) {
            View c = row.getChildAt(i);
            if (c instanceof P5Views.SegmentedControl) {
                ((P5Views.SegmentedControl) c).setControllerFocused(rowFocused);
            } else if (c instanceof P5Views.SlashButton) {
                boolean bf = rowFocused && (seenBtn == btnIdx);
                ((P5Views.SlashButton) c).setControllerFocused(bf);
                seenBtn++;
            }
        }
    }

    private void refreshControllerFocus(boolean scrollIntoView) {
        clearControllerFocusVisuals();
        if (!controllerMode) return;
        if (activeTab == TAB_PLAY) {
            if (homeFocusAch && achievementsBtn != null) {
                achievementsBtn.setControllerFocused(true);
            } else if (heroPlay != null) {
                heroPlay.setControllerFocused(true);
            }
            return;
        }
        List<P5Views.AngledRowLayout> rows = getInteractiveRows(activeTab);
        if (rows.isEmpty()) return;
        if (focusedRowIdx < 0) focusedRowIdx = 0;
        if (focusedRowIdx >= rows.size()) focusedRowIdx = rows.size() - 1;
        final P5Views.AngledRowLayout row = rows.get(focusedRowIdx);
        List<P5Views.SlashButton> btns = findButtonsInRow(row);
        if (focusedBtnIdx < 0 || focusedBtnIdx >= btns.size()) focusedBtnIdx = 0;
        row.setControllerFocused(true);
        setRowChildFocusVisuals(row, true, focusedBtnIdx);

        if (scrollIntoView && tabScrolls[activeTab] != null) {
            final ScrollView sc = tabScrolls[activeTab];
            sc.post(new Runnable() {
                @Override
                public void run() {
                    int targetY = Math.max(0, row.getTop() - sc.getHeight() / 2 + row.getHeight() / 2);
                    sc.smoothScrollTo(0, targetY);
                }
            });
        }
    }

    private void updateControllerHints() {
        if (controllerHintBar == null) return;
        String okLbl = "A";
        String backLbl = "B";
        if (activeTab == TAB_PLAY) {
            if (homeFocusAch) {
                controllerHintBar.setSplitHints(
                        new String[] {okLbl, "START"},
                        new String[] {t("ABRIR", "OPEN"), t("JUGAR", "PLAY")},
                        new String[] {"LB/RB"},
                        new String[] {t("PESTAÑAS", "TABS")});
            } else {
                controllerHintBar.setSplitHints(
                        new String[] {okLbl + " / START", "Y"},
                        new String[] {t("JUGAR", "PLAY"), t("LOGROS", "ACHIEVEMENTS")},
                        new String[] {"LB/RB"},
                        new String[] {t("PESTAÑAS", "TABS")});
            }
            return;
        }
        List<P5Views.AngledRowLayout> rows = getInteractiveRows(activeTab);
        P5Views.AngledRowLayout row = (!rows.isEmpty() && focusedRowIdx >= 0 && focusedRowIdx < rows.size())
                ? rows.get(focusedRowIdx) : null;
        boolean hasSeg = row != null && findSegmentedInRow(row) != null;
        List<P5Views.SlashButton> btns = row != null ? findButtonsInRow(row) : java.util.Collections.<P5Views.SlashButton>emptyList();

        // Fixed right-aligned global controls (never shift horizontally when moving Up/Down)
        String[] rk = (subTabCount[activeTab] > 1)
                ? new String[] {"LB/RB", "LT/RT", backLbl, "START"}
                : new String[] {"LB/RB", backLbl, "START"};
        String[] rl = (subTabCount[activeTab] > 1)
                ? new String[] {t("PESTAÑAS", "TABS"), t("SUBPEST.", "SUB-TABS"), t("INICIO", "HOME"), t("JUGAR", "PLAY")}
                : new String[] {t("PESTAÑAS", "TABS"), t("INICIO", "HOME"), t("JUGAR", "PLAY")};

        // Contextual left-aligned row action only
        if (hasSeg) {
            controllerHintBar.setSplitHints(
                    new String[] {"◀▶"},
                    new String[] {t("AJUSTAR", "ADJUST")},
                    rk, rl);
        } else if (btns.size() > 1) {
            controllerHintBar.setSplitHints(
                    new String[] {"◀▶", okLbl},
                    new String[] {t("BOTÓN", "BTN"), t("OK", "SELECT")},
                    rk, rl);
        } else {
            controllerHintBar.setSplitHints(
                    new String[] {okLbl},
                    new String[] {t("ABRIR", "OPEN")},
                    rk, rl);
        }
    }

    private void onControllerVertical(int dir) {
        setControllerMode(true);
        if (activeTab == TAB_PLAY) {
            boolean wantAch = (dir < 0);
            if (wantAch != homeFocusAch) {
                homeFocusAch = wantAch;
                P5Feedback.tick(this);
                refreshControllerFocus(false);
                updateControllerHints();
            }
            return;
        }
        List<P5Views.AngledRowLayout> rows = getInteractiveRows(activeTab);
        if (rows.isEmpty()) return;
        focusedRowIdx = (focusedRowIdx + dir + rows.size()) % rows.size();
        focusedBtnIdx = 0;
        P5Feedback.tick(this);
        refreshControllerFocus(true);
        updateControllerHints();
    }

    private void onControllerHorizontal(int dir) {
        setControllerMode(true);
        if (activeTab == TAB_PLAY) return;
        List<P5Views.AngledRowLayout> rows = getInteractiveRows(activeTab);
        if (rows.isEmpty() || focusedRowIdx >= rows.size()) return;
        P5Views.AngledRowLayout row = rows.get(focusedRowIdx);
        P5Views.SegmentedControl seg = findSegmentedInRow(row);
        if (seg != null) {
            seg.step(dir);
            return;
        }
        List<P5Views.SlashButton> btns = findButtonsInRow(row);
        if (btns.size() > 1) {
            int next = (focusedBtnIdx + dir + btns.size()) % btns.size();
            if (next != focusedBtnIdx) {
                focusedBtnIdx = next;
                P5Feedback.tick(this);
                refreshControllerFocus(false);
            }
        }
    }

    private void fireTriggerOnce(int dir) {
        long now = android.os.SystemClock.uptimeMillis();
        if (now - lastTriggerMs < 180L) return;
        lastTriggerMs = now;
        onControllerSectionJump(dir);
    }

    private void onControllerSectionJump(int dir) {
        setControllerMode(true);
        if (activeTab == TAB_PLAY || subTabCount[activeTab] <= 1) return;
        int count = subTabCount[activeTab];
        int next = (activeSubTab[activeTab] + dir + count) % count;
        P5Feedback.tab(this);
        selectSubTab(activeTab, next, true);
    }

    private void onControllerConfirm() {
        setControllerMode(true);
        if (activeTab == TAB_PLAY) {
            if (homeFocusAch) {
                P5Feedback.confirm(this);
                openAchievementsPage();
            } else {
                onPlayClicked();
            }
            return;
        }
        List<P5Views.AngledRowLayout> rows = getInteractiveRows(activeTab);
        if (rows.isEmpty() || focusedRowIdx >= rows.size()) return;
        P5Views.AngledRowLayout row = rows.get(focusedRowIdx);
        P5Views.SegmentedControl seg = findSegmentedInRow(row);
        if (seg != null) {
            seg.cycle();
            return;
        }
        List<P5Views.SlashButton> btns = findButtonsInRow(row);
        if (!btns.isEmpty()) {
            int bi = Math.max(0, Math.min(btns.size() - 1, focusedBtnIdx));
            btns.get(bi).performClick();
        }
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent ev) {
        if (ev.getAction() == MotionEvent.ACTION_DOWN && controllerMode) {
            setControllerMode(false);
        }
        return super.dispatchTouchEvent(ev);
    }

    @Override
    public void onBackPressed() {
        if (achievementsOverlay != null && achievementsOverlay.getVisibility() == View.VISIBLE) {
            resetLauncherStickState();
            P5Feedback.cancel(this);
            achievementsOverlay.close();
            refreshAchievementsBadge();
            if (controllerMode) {
                refreshControllerFocus(false);
                updateControllerHints();
            }
            return;
        }
        super.onBackPressed();
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (achievementsOverlay != null && achievementsOverlay.getVisibility() == View.VISIBLE) {
            if (achievementsOverlay.handleKeyEvent(event)) return true;
            return super.dispatchKeyEvent(event);
        }
        int keyCode = event.getKeyCode();
        int action = event.getAction();
        boolean handledKey =
                keyCode == KeyEvent.KEYCODE_BUTTON_L1 || keyCode == KeyEvent.KEYCODE_BUTTON_R1
                || keyCode == KeyEvent.KEYCODE_BUTTON_L2 || keyCode == KeyEvent.KEYCODE_BUTTON_R2
                || keyCode == KeyEvent.KEYCODE_BUTTON_START
                || keyCode == KeyEvent.KEYCODE_DPAD_UP || keyCode == KeyEvent.KEYCODE_DPAD_DOWN
                || keyCode == KeyEvent.KEYCODE_DPAD_LEFT || keyCode == KeyEvent.KEYCODE_DPAD_RIGHT
                || keyCode == KeyEvent.KEYCODE_DPAD_CENTER || keyCode == KeyEvent.KEYCODE_ENTER
                || keyCode == KeyEvent.KEYCODE_BUTTON_A || keyCode == KeyEvent.KEYCODE_BUTTON_B
                || keyCode == KeyEvent.KEYCODE_BUTTON_X || keyCode == KeyEvent.KEYCODE_BUTTON_Y;

        if (!handledKey) return super.dispatchKeyEvent(event);
        if (action == KeyEvent.ACTION_UP) {
            if (keyCode == KeyEvent.KEYCODE_BUTTON_L2) ltDown = false;
            if (keyCode == KeyEvent.KEYCODE_BUTTON_R2) rtDown = false;
            return true;
        }
        if (action != KeyEvent.ACTION_DOWN) return super.dispatchKeyEvent(event);

        // Never repeat bumpers, triggers, Start, Confirm, or Back on hold
        boolean allowRepeat = (keyCode == KeyEvent.KEYCODE_DPAD_UP || keyCode == KeyEvent.KEYCODE_DPAD_DOWN
                || keyCode == KeyEvent.KEYCODE_DPAD_LEFT || keyCode == KeyEvent.KEYCODE_DPAD_RIGHT);
        if (!allowRepeat && event.getRepeatCount() > 0) return true;

        if (keyCode == KeyEvent.KEYCODE_BUTTON_L1) {
            setControllerMode(true);
            selectTab((activeTab + TAB_COUNT - 1) % TAB_COUNT, true);
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_BUTTON_R1) {
            setControllerMode(true);
            selectTab((activeTab + 1) % TAB_COUNT, true);
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_BUTTON_L2) {
            if (!ltDown) {
                ltDown = true;
                fireTriggerOnce(-1);
            }
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_BUTTON_R2) {
            if (!rtDown) {
                rtDown = true;
                fireTriggerOnce(1);
            }
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_BUTTON_START) {
            setControllerMode(true);
            onPlayClicked();
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_DPAD_UP) {
            onControllerVertical(-1);
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_DPAD_DOWN) {
            onControllerVertical(1);
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_DPAD_LEFT) {
            onControllerHorizontal(-1);
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) {
            onControllerHorizontal(1);
            return true;
        }
        if (P5Views.isConfirmKey(keyCode)) {
            onControllerConfirm();
            return true;
        }
        if (P5Views.isBackKey(keyCode)) {
            setControllerMode(true);
            if (activeTab != TAB_PLAY) {
                P5Feedback.cancel(this);
                selectTab(TAB_PLAY, true);
            }
            return true;
        }
        if (keyCode == KeyEvent.KEYCODE_BUTTON_Y && activeTab == TAB_PLAY) {
            setControllerMode(true);
            P5Feedback.confirm(this);
            openAchievementsPage();
            return true;
        }
        return true;
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        if (achievementsOverlay != null && achievementsOverlay.getVisibility() == View.VISIBLE) {
            return achievementsOverlay.handleGenericMotionEvent(event);
        }
        if ((event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                || (event.getSource() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD) {
            float hatX = event.getAxisValue(MotionEvent.AXIS_HAT_X);
            float hatY = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
            float lx = event.getAxisValue(MotionEvent.AXIS_X);
            float ly = event.getAxisValue(MotionEvent.AXIS_Y);
            float x = Math.abs(hatX) > 0.3f ? hatX : lx;
            float y = Math.abs(hatY) > 0.3f ? hatY : ly;

            int newY = (y > 0.55f) ? 1 : (y < -0.55f) ? -1 : (Math.abs(y) < 0.30f ? 0 : stickDirY);
            int newX = (x > 0.55f) ? 1 : (x < -0.55f) ? -1 : (Math.abs(x) < 0.30f ? 0 : stickDirX);

            if (newY != stickDirY) {
                stickDirY = newY;
                stickRepeatHandler.removeCallbacks(stickRepeatTask);
                if (stickDirY != 0) {
                    onControllerVertical(stickDirY);
                    stickRepeatHandler.postDelayed(stickRepeatTask, 320L);
                }
            }
            if (newX != stickDirX) {
                stickDirX = newX;
                if (stickDirY == 0) {
                    stickRepeatHandler.removeCallbacks(stickRepeatTask);
                    if (stickDirX != 0) {
                        onControllerHorizontal(stickDirX);
                        stickRepeatHandler.postDelayed(stickRepeatTask, 320L);
                    }
                }
            }

            // Analog triggers L2 / R2 for sub-tab switching (strictly 1 step per pull, shared latch with digital L2/R2)
            float lt = Math.max(event.getAxisValue(MotionEvent.AXIS_LTRIGGER), event.getAxisValue(MotionEvent.AXIS_BRAKE));
            float rt = Math.max(event.getAxisValue(MotionEvent.AXIS_RTRIGGER), event.getAxisValue(MotionEvent.AXIS_GAS));
            if (lt > 0.55f && !ltDown) {
                ltDown = true;
                fireTriggerOnce(-1);
            } else if (lt < 0.20f) {
                ltDown = false;
            }
            if (rt > 0.55f && !rtDown) {
                rtDown = true;
                fireTriggerOnce(1);
            } else if (rt < 0.20f) {
                rtDown = false;
            }

            // Right stick vertical smooth scroll on active settings tab
            float rz = event.getAxisValue(MotionEvent.AXIS_RZ);
            if (Math.abs(rz) > 0.22f && activeTab != TAB_PLAY && tabScrolls[activeTab] != null) {
                tabScrolls[activeTab].scrollBy(0, Math.round(rz * dp(18)));
            }
            return true;
        }
        return super.onGenericMotionEvent(event);
    }

    // ---- Launch action ----

    private Intent buildGameIntent() {
        Intent i = new Intent(Launcher.this, GameActivity.class);
        String uri = gameUri();
        if (uri != null && !uri.isEmpty()) {
            i.putExtra(GameActivity.EXTRA_GAME_URI, uri);
            i.putExtra(GameActivity.EXTRA_GAME_NAME, gameName());
            i.putExtra(GameActivity.EXTRA_KEYS, keysFile(this, "prod.keys").getPath());
            File tk = keysFile(this, "title.keys");
            if (tk.exists()) i.putExtra(GameActivity.EXTRA_TITLE_KEYS, tk.getPath());
        }
        return i;
    }

    private void launchGameWithSlash() {
        if (launchingGame) return;
        launchingGame = true;
        P5Feedback.confirm(this);
        save();
        if (rootFrame == null) {
            startActivity(buildGameIntent());
            return;
        }
        if (launchOverlay != null) rootFrame.removeView(launchOverlay);
        launchOverlay = new P5Views.LaunchSlashOverlayView(this);
        rootFrame.addView(launchOverlay, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        launchOverlay.play(new Runnable() {
            @Override
            public void run() {
                startActivity(buildGameIntent());
                overridePendingTransition(0, 0);
            }
        });
    }

    private void onPlayClicked() {
        if (launchingGame) return;
        if (!hasAccess()) {
            askAccess();
            return;
        }
        if (gameUri() != null) {
            if (!gameReadable()) pick(PICK_GAME, "*/*", false);
            else if (!hasKeys()) pick(PICK_KEYS, "*/*", true);
            else if (!prepared()) prepare();
            else launchGameWithSlash();
            return;
        }
        if (!hasData()) {
            pick(PICK_GAME, "*/*", false);
            return;
        }
        if (wrongBuild() != null) {
            refresh();
            return;
        }
        launchGameWithSlash();
    }

    // ---- State sync ----

    void refresh() {
        load();
        if (!prefs().getBoolean("nx_log_default_on_v1", false)) {
            prefs().edit().putBoolean("nx_log_default_on_v1", true).apply();
            config.put("NX_ENABLE_LOG", "1");
            if (hasAccess() && dataDir().isDirectory()) {
                writeConfig(new File(dataDir(), "config.txt"), config);
            }
        }
        for (Option o : options) {
            String v = config.get(o.key);
            if ("RESOLUTION".equals(o.key) && v == null) {
                String hh = config.get("NX_HANDHELD");
                if ("0".equals(hh)) v = "1080p";
                else {
                    String r = config.get("resolution");
                    if (r != null && r.contains("360")) v = "360p";
                    else if (r != null && r.contains("480")) v = "480p";
                    else if (r != null && r.contains("540")) v = "540p";
                    else v = "720p";
                }
            }
            if ("SHARPEN_MODE".equals(o.key) && v == null) {
                if ("1".equals(config.get("NX_SGSR"))) v = "sgsr";
                else if ("1".equals(config.get("NX_FSR"))) v = "fsr";
                else if ("1".equals(config.get("NX_CAS"))) v = "cas";
                else v = "off";
            }
            if ("NX_MAX_ANISO".equals(o.key) && v == null) {
                v = "auto";
            }
            if ("NX_PUSH_DESCRIPTORS".equals(o.key) && v == null) {
                v = "auto";
            }
            if ("NX_STICK_SMOOTH".equals(o.key) && v == null) {
                v = "1";
            }
            if ("NX_STICK_RECENTER".equals(o.key) && v == null) {
                v = "0";
            }
            if ("NX_TOUCH_HAPTICS".equals(o.key) && v == null) {
                v = "0";
            }
            if ("NX_VIBRATION".equals(o.key) && v == null) {
                v = "0";
            }
            if ("NX_GYRO".equals(o.key) && v == null) {
                v = "0";
            }
            if ("NX_GYRO_SENS".equals(o.key) && v == null) {
                v = "100";
            }
            if ("NX_STICK_DEADZONE".equals(o.key) && v == null) {
                v = "10";
            }
            if ("NX_ACHIEVEMENT_TOAST".equals(o.key) && v == null) {
                v = "1";
            }
            if ("NX_ACH_TOAST_SIZE".equals(o.key) && v == null) {
                v = "medium";
            }
            if ("NX_ACH_TOAST_POS".equals(o.key) && v == null) {
                v = "tc";
            }
            if ("NX_ACH_TOAST_SFX".equals(o.key) && v == null) {
                v = "1";
            }
            if ("NX_ACH_TOAST_VOL".equals(o.key) && v == null) {
                v = "100";
            }
            if ("NX_SHADOWS".equals(o.key) && "2".equals(v)) {
                v = "1";
            }
            if ("NX_FPS_MODE".equals(o.key) && v == null && "1".equals(config.get("NX_SHOW_FPS"))) {
                v = "simple";
            }
            if ("NX_SCREENSHOT_BTN".equals(o.key) && v == null) {
                v = "0";
            }
            if ("NX_SCREENSHOT_FPS".equals(o.key) && v == null) {
                v = "0";
            }
            if ("NX_SCREENSHOT_NO_HUD".equals(o.key) && v == null) {
                v = "0";
            }
            if ("NX_COLOR_PROFILE".equals(o.key) && v != null) {
                if ("1".equals(v) || "vivid".equals(v) || "pop".equals(v)) v = "2";
                else if ("5".equals(v) || "cinema".equals(v) || "film35".equals(v) || "film".equals(v)) v = "10";
                else if ("warm".equals(v) || "golden".equals(v) || "p4g".equals(v)) v = "4";
                else if ("default".equals(v)) v = "0";
                else if ("oled".equals(v)) v = "3";
                else if ("natural".equals(v)) v = "6";
                else if ("noir".equals(v)) v = "7";
                else if ("p3r".equals(v) || "reload".equals(v)) v = "8";
                else if ("shinkai".equals(v)) v = "9";
                else if ("neon".equals(v)) v = "11";
                else if ("duotone".equals(v)) v = "12";
                else if ("trinitron".equals(v) || "trini".equals(v) || "crt".equals(v)) v = "13";
            }
            for (int k = 0; v != null && k < o.values.length; k++) {
                if (o.values[k].equals(v)) o.pick = k;
            }
        }
        syncOptionViews();
        updateWallpaperUi();
        showDriver();
        updateReadiness();
    }

    private void syncOptionViews() {
        Option resCheckOpt = findOption("RESOLUTION");
        boolean res720 = resCheckOpt == null || "720p".equals(resCheckOpt.values[resCheckOpt.pick]);
        Option shadows = findOption("NX_SHADOWS");
        boolean shadowsOn = shadows != null && "1".equals(shadows.values[shadows.pick]);
        Option uw = findOption("NX_ULTRAWIDE");
        boolean uwOn = uw != null && "1".equals(uw.values[uw.pick]);
        Option stretchOpt = findOption("NX_STRETCH");
        if (uwOn && stretchOpt != null) stretchOpt.pick = 0;
        Option touchShow = findOption("NX_TOUCH_SHOW");
        boolean touchOn = touchShow == null || "1".equals(touchShow.values[touchShow.pick]);
        Option gyroOpt = findOption("NX_GYRO");
        boolean gyroOn = gyroOpt != null && !"0".equals(gyroOpt.values[gyroOpt.pick]);
        Option sharpModeOpt = findOption("SHARPEN_MODE");
        boolean sharpenOn = sharpModeOpt != null && !"off".equals(sharpModeOpt.values[sharpModeOpt.pick]);
        Option fpsModeOpt = findOption("NX_FPS_MODE");
        boolean fpsOverlayOn = fpsModeOpt != null && !"off".equals(fpsModeOpt.values[fpsModeOpt.pick]);
        Option achToastOpt = findOption("NX_ACHIEVEMENT_TOAST");
        boolean achToastOn = achToastOpt == null || "1".equals(achToastOpt.values[achToastOpt.pick]);
        Option achSfxOpt = findOption("NX_ACH_TOAST_SFX");
        boolean achSfxOn = achToastOn && (achSfxOpt == null || "1".equals(achSfxOpt.values[achSfxOpt.pick]));
        Option achVolOpt = findOption("NX_ACH_TOAST_VOL");
        int achVol = 100;
        if (achVolOpt != null) {
            try {
                achVol = Integer.parseInt(achVolOpt.values[achVolOpt.pick]);
            } catch (Exception ignored) {
            }
        }
        P5Feedback.setAchievementVolume(achVol);
        Option gpLayoutOpt = findOption("NX_GAMEPAD_LAYOUT");
        P5Views.setXboxGamepadLayout(gpLayoutOpt != null && "1".equals(gpLayoutOpt.values[gpLayoutOpt.pick]));

        for (Option o : options) {
            if (o.segView != null) o.segView.setSelectedIndex(o.pick);
            if (o.modalBtn != null) o.modalBtn.setText(label(o) + " ▾");

            boolean enabled = true;
            if ("NX_DRS".equals(o.key)) enabled = res720;
            else if ("NX_MALI_LOW_SHADOWS".equals(o.key)) enabled = shadowsOn;
            else if ("SHARPEN_STRENGTH".equals(o.key)) enabled = sharpenOn;
            else if ("NX_FPS_POS".equals(o.key)
                    || "NX_FPS_SIZE".equals(o.key)
                    || "NX_FPS_BG".equals(o.key)) enabled = fpsOverlayOn;
            else if ("NX_ACH_TOAST_SIZE".equals(o.key)
                    || "NX_ACH_TOAST_POS".equals(o.key)
                    || "NX_ACH_TOAST_SFX".equals(o.key)) enabled = achToastOn;
            else if ("NX_ACH_TOAST_VOL".equals(o.key)) enabled = achSfxOn;
            else if ("NX_UW_STRETCH_UI".equals(o.key)) enabled = uwOn;
            else if ("NX_STRETCH".equals(o.key)) enabled = !uwOn;
            else if ("NX_TOUCH_HIDE".equals(o.key)
                    || "NX_TOUCH_SIZE".equals(o.key)
                    || "NX_TOUCH_OPACITY".equals(o.key)
                    || "NX_STICK_SMOOTH".equals(o.key)
                    || "NX_STICK_RECENTER".equals(o.key)
                    || "NX_TOUCH_HAPTICS".equals(o.key)
                    || "NX_STICK_SENSITIVITY".equals(o.key)
                    || "NX_CAMERA_SENSITIVITY".equals(o.key)) enabled = touchOn;
            else if ("NX_GYRO_SENS".equals(o.key)) enabled = gyroOn;

            if (o.rowView != null) {
                float alpha = enabled ? 1.0f : 0.36f;
                o.rowView.setTag(alpha);
                o.rowView.setAlpha(alpha);
            }
            if (o.segView != null) o.segView.setEnabled(enabled);
            if (o.modalBtn != null) o.modalBtn.setEnabled(enabled);
        }

        if (fpsStyleSub != null) {
            Option p = findOption("NX_FPS_POS");
            Option s = findOption("NX_FPS_SIZE");
            Option b = findOption("NX_FPS_BG");
            String summary = (p != null ? label(p) : "") + " - "
                    + (s != null ? label(s) : "") + " - "
                    + (b != null ? label(b) : "");
            fpsStyleSub.setText(summary);
        }
        if (fpsStyleRow != null) {
            float a = fpsOverlayOn ? 1.0f : 0.36f;
            fpsStyleRow.setTag(a);
            fpsStyleRow.setAlpha(a);
        }
        if (achStyleSub != null) {
            Option p = findOption("NX_ACH_TOAST_POS");
            Option s = findOption("NX_ACH_TOAST_SIZE");
            String sfxTxt = achSfxOn ? ("SFX " + achVol + "%") : (t("Sin sonido", "SFX Off"));
            String summary = (p != null ? label(p) : "") + " - "
                    + (s != null ? label(s) : "") + " - " + sfxTxt;
            achStyleSub.setText(summary);
        }
        if (achStyleRow != null) {
            float a = achToastOn ? 1.0f : 0.36f;
            achStyleRow.setTag(a);
            achStyleRow.setAlpha(a);
        }
        if (touchStyleSub != null) {
            Option hOpt = findOption("NX_TOUCH_HIDE");
            Option sOpt = findOption("NX_TOUCH_SIZE");
            Option oOpt = findOption("NX_TOUCH_OPACITY");
            boolean isInvis = hOpt != null && "1".equals(hOpt.values[hOpt.pick]);
            String visTxt = isInvis ? t("Invisible", "Invisible") : t("Visible", "Visible");
            touchStyleSub.setText(visTxt + " - "
                    + (sOpt != null ? label(sOpt) : "") + " - "
                    + (oOpt != null ? label(oOpt) : ""));
        }
        if (touchStyleRow != null) {
            float a = touchOn ? 1.0f : 0.36f;
            touchStyleRow.setTag(a);
            touchStyleRow.setAlpha(a);
        }
        if (stickVibSub != null) {
            Option ss = findOption("NX_STICK_SENSITIVITY");
            Option cs = findOption("NX_CAMERA_SENSITIVITY");
            Option sm = findOption("NX_STICK_SMOOTH");
            Option vb = findOption("NX_VIBRATION");
            String smoothTxt = (sm != null && "1".equals(sm.values[sm.pick]))
                    ? t("Suave", "Smooth") : t("Directo", "Raw");
            stickVibSub.setText(t("Palanca ", "Stick ") + (ss != null ? label(ss) : "100%")
                    + " - " + t("Cam ", "Cam ") + (cs != null ? label(cs) : "100%")
                    + " - " + smoothTxt
                    + " - " + t("Vib ", "Vib ") + (vb != null ? label(vb) : "OFF"));
        }
        if (dartsMotionSub != null) {
            Option gOpt = findOption("NX_GYRO");
            Option gsOpt = findOption("NX_GYRO_SENS");
            String gTxt = gOpt != null ? label(gOpt) : "STICK";
            if (gyroOn && gsOpt != null) gTxt += " - " + label(gsOpt);
            dartsMotionSub.setText(gTxt);
        }
        if (gamepadRemapSub != null) {
            gamepadRemapSub.setText(GamepadRemapper.formatSummary(config, "es".equals(Lang.device())));
        }

        // Update Home hero spec badges
        Option resOpt = findOption("RESOLUTION");
        Option fpsOpt = findOption("NX_FPS_CAP");
        Option gfxOpt = findOption("GRAPHICS");
        Option sharpOpt = findOption("SHARPEN_MODE");
        Option fxaaOpt = findOption("NX_FXAA");

        if (specRes != null && resOpt != null) {
            specRes.setValue(resOpt.values[resOpt.pick].toUpperCase(Locale.ROOT), true);
        }
        if (specView != null) {
            String viewVal = uwOn ? "HOR+" : (stretchOpt != null && "1".equals(stretchOpt.values[stretchOpt.pick]) ? "STRETCH" : "16:9");
            specView.setValue(viewVal, uwOn);
        }
        if (specFps != null && fpsOpt != null) {
            specFps.setValue(fpsOpt.values[fpsOpt.pick], false);
        }
        if (specGfx != null && gfxOpt != null) {
            specGfx.setValue(gfxOpt.values[gfxOpt.pick].toUpperCase(Locale.ROOT), false);
        }
        if (specExtra != null) {
            String sm = (sharpOpt != null) ? sharpOpt.values[sharpOpt.pick] : "off";
            boolean fxaaOn = fxaaOpt != null && "1".equals(fxaaOpt.values[fxaaOpt.pick]);
            String enhVal;
            if ("sgsr".equals(sm)) enhVal = fxaaOn ? "SGSR+AA" : "SGSR";
            else if ("fsr".equals(sm)) enhVal = fxaaOn ? "FSR+AA" : "FSR";
            else if ("cas".equals(sm) && fxaaOn) enhVal = "CAS+AA";
            else if ("cas".equals(sm)) enhVal = "CAS";
            else if (fxaaOn) enhVal = "FXAA";
            else enhVal = "OFF";
            specExtra.setValue(enhVal, !"OFF".equals(enhVal));
        }
    }

    private void refreshAchievementsBadge() {
        try {
            AchievementsData d = AchievementsData.load();
            if (achievementsBtn != null) achievementsBtn.setCount(d.totalUnlocked(), d.totalCount());
            if (achDataSub != null) {
                String state = d.totalUnlocked() + "/" + d.totalCount()
                        + t(" desbloqueados", " unlocked")
                        + " - "
                        + (d.hasAwardsMeta ? (d.awardsTotal() + " " + t("iconos NSP", "icons synced"))
                                           : t("sin iconos NSP", "no NSP icons"));
                achDataSub.setText(state);
            }
        } catch (Throwable ignored) {
        }
    }

    private void askResetAchievements() {
        P5Views.showMessageDialog(this,
                t("Reiniciar logros", "Reset Achievements"),
                t("Esto borra tu progreso de logros, el objetivo fijado y los spoilers mostrados. Tus partidas guardadas NO se modifican.",
                  "This clears saved achievement progress, pinned target, and revealed spoilers. Your game saves are NOT touched."),
                t("REINICIAR", "RESET"),
                new Runnable() {
                    @Override
                    public void run() {
                        File pf = AchievementsData.progressFile();
                        if (pf.exists()) pf.delete();
                        AchievementsData.achPrefs(Launcher.this).edit().clear().apply();
                        refreshAchievementsBadge();
                        if (achievementsOverlay != null) achievementsOverlay.resetMemoryStateAndReload();
                        Toast.makeText(Launcher.this,
                                t("Progreso de logros reiniciado", "Achievement progress reset"),
                                Toast.LENGTH_SHORT).show();
                    }
                },
                null, null,
                t("CANCELAR", "CANCEL"));
    }

    private void setOptionValue(String key, String value) {
        Option o = findOption(key);
        if (o == null) return;
        for (int i = 0; i < o.values.length; i++) {
            if (o.values[i].equals(value)) {
                o.pick = i;
                break;
            }
        }
    }

    private void showOptionGroupDialog(String title, final String[] keys) {
        final android.app.Dialog dlg = new android.app.Dialog(this);
        dlg.requestWindowFeature(android.view.Window.FEATURE_NO_TITLE);
        P5Views.styleDialogWindow(dlg);
        P5Views.DialogFrameLayout frame = new P5Views.DialogFrameLayout(this);

        int screenW = getResources().getDisplayMetrics().widthPixels;
        int screenH = getResources().getDisplayMetrics().heightPixels;
        int contentW = Math.min(dp(460), screenW - dp(72));
        int listH = (keys.length > 3)
                ? Math.min(Math.round(screenH * 0.56f), dp(248))
                : ViewGroup.LayoutParams.WRAP_CONTENT;

        P5Views.SectionHeaderView hdr = new P5Views.SectionHeaderView(this, title, "");
        frame.addView(hdr, new LinearLayout.LayoutParams(contentW, dp(42)));

        ScrollView sc = new ScrollView(this);
        sc.setOverScrollMode(View.OVER_SCROLL_NEVER);
        sc.setVerticalFadingEdgeEnabled(true);
        sc.setFadingEdgeLength(dp(10));
        LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        list.setPadding(0, dp(6), 0, dp(6));

        for (String key : keys) {
            Option o = findOption(key);
            if (o != null) addOptionRow(list, o);
        }
        syncOptionViews();

        sc.addView(list);
        frame.addView(sc, new LinearLayout.LayoutParams(contentW, listH));

        LinearLayout footer = new LinearLayout(this);
        footer.setOrientation(LinearLayout.HORIZONTAL);
        footer.setGravity(Gravity.END);
        P5Views.SlashButton doneBtn = new P5Views.SlashButton(this, t("LISTO", "DONE"), true, 38);
        doneBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                dlg.dismiss();
            }
        });
        footer.addView(doneBtn, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, dp(38)));
        LinearLayout.LayoutParams fLp = new LinearLayout.LayoutParams(contentW, ViewGroup.LayoutParams.WRAP_CONTENT);
        fLp.topMargin = dp(8);
        frame.addView(footer, fLp);

        dlg.setOnDismissListener(new DialogInterface.OnDismissListener() {
            @Override
            public void onDismiss(DialogInterface dialog) {
                for (String key : keys) {
                    Option o = findOption(key);
                    if (o != null) {
                        o.rowView = null;
                        o.segView = null;
                        o.modalBtn = null;
                    }
                }
                syncOptionViews();
            }
        });
        dlg.setContentView(frame);
        android.view.Window dw = dlg.getWindow();
        if (dw != null) {
            dw.addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            QuickMenuOverlay.applyImmersive(dw);
        }
        dlg.show();
        if (dw != null) {
            QuickMenuOverlay.applyImmersive(dw);
            dw.clearFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
        }
    }

    private void showPresetPicker() {
        String[] labels = new String[] {
                t("RAM Baja (4 GB) - Maxima estabilidad", "Low RAM (4 GB) - Max Stability"),
                t("Equilibrado (6-8 GB) - Recomendado", "Balanced (6-8 GB) - Recommended"),
                t("Alta Calidad (8+ GB) - 60 FPS / Visual", "High Quality (8+ GB) - 60 FPS / Visual")
        };
        P5Views.showPickerDialog(this, t("Ajuste recomendado", "Recommended Preset"), labels, 1,
                new P5Views.OnModalPick() {
                    @Override
                    public void onPick(int index) {
                        if (index == 0) {
                            setOptionValue("RESOLUTION", "720p");
                            setOptionValue("GRAPHICS", "low");
                            setOptionValue("NX_FPS_CAP", "30");
                            setOptionValue("NX_REPLAY_THREAD", "0");
                            setOptionValue("NX_ASYNC_PIPELINES", "2");
                            setOptionValue("NX_SHADOWS", "0");
                            setOptionValue("NX_DISABLE_BLOOM", "1");
                            setOptionValue("NX_NO_CROWD", "1");
                            setOptionValue("NX_FXAA", "0");
                            setOptionValue("SHARPEN_MODE", "off");
                            setOptionValue("NX_DRS", "1");
                        } else if (index == 1) {
                            setOptionValue("RESOLUTION", "720p");
                            setOptionValue("GRAPHICS", "high");
                            setOptionValue("NX_FPS_CAP", "30");
                            setOptionValue("NX_REPLAY_THREAD", "1");
                            setOptionValue("NX_ASYNC_PIPELINES", "2");
                            setOptionValue("NX_SHADOWS", "1");
                            setOptionValue("NX_MALI_LOW_SHADOWS", "1");
                            setOptionValue("NX_DISABLE_BLOOM", "1");
                            setOptionValue("NX_NO_CROWD", "25");
                            setOptionValue("NX_FXAA", "0");
                            setOptionValue("SHARPEN_MODE", "cas");
                            setOptionValue("NX_DRS", "1");
                        } else if (index == 2) {
                            setOptionValue("RESOLUTION", "720p");
                            setOptionValue("GRAPHICS", "high");
                            setOptionValue("NX_FPS_CAP", "60");
                            setOptionValue("NX_REPLAY_THREAD", "1");
                            setOptionValue("NX_ASYNC_PIPELINES", "2");
                            setOptionValue("NX_SHADOWS", "1");
                            setOptionValue("NX_MALI_LOW_SHADOWS", "0");
                            setOptionValue("NX_DISABLE_BLOOM", "0");
                            setOptionValue("NX_NO_CROWD", "0");
                            setOptionValue("NX_FXAA", "1");
                            setOptionValue("SHARPEN_MODE", "fsr");
                            setOptionValue("NX_DRS", "0");
                        }
                        syncOptionViews();
                        save();
                        Toast.makeText(Launcher.this,
                                t("Ajuste aplicado: ", "Preset applied: ") + labels[index],
                                Toast.LENGTH_SHORT).show();
                    }
                });
    }

    private void askClearAchievementIcons() {
        P5Views.showMessageDialog(this,
                t("Limpiar iconos NSP", "Clear NSP Icons"),
                t("Elimina los metadatos e iconos extraidos de Thieves Den para volver a sincronizar desde tu NSP. Tu progreso desbloqueado se conserva.",
                  "Removes extracted Thieves Den metadata and icons so you can re-sync cleanly from your NSP. Unlocked progress is kept."),
                t("LIMPIAR", "CLEAR"),
                new Runnable() {
                    @Override
                    public void run() {
                        File dir = new File(dataDir(), "achievements");
                        File meta = new File(dir, "awards_meta.json");
                        if (meta.exists()) meta.delete();
                        File icons = new File(dir, "icons");
                        File[] list = icons.listFiles();
                        if (list != null) {
                            for (File f : list) {
                                if (f.isFile()) f.delete();
                            }
                        }
                        refreshAchievementsBadge();
                        if (achievementsOverlay != null) achievementsOverlay.resetMemoryStateAndReload();
                        Toast.makeText(Launcher.this,
                                t("Iconos de Thieves Den eliminados", "Thieves Den icons cleared"),
                                Toast.LENGTH_SHORT).show();
                    }
                },
                null, null,
                t("CANCELAR", "CANCEL"));
    }

    private void openAchievementsPage() {
        if (rootFrame == null) return;
        resetLauncherStickState();
        if (achievementsOverlay == null) {
            achievementsOverlay = new AchievementsOverlay(this, new AchievementsOverlay.Host() {
                @Override
                public void onAchievementsClosed() {
                    resetLauncherStickState();
                    if (achievementsOverlay != null) achievementsOverlay.close();
                    refreshAchievementsBadge();
                    if (controllerMode) {
                        refreshControllerFocus(false);
                        updateControllerHints();
                    }
                }

                @Override
                public void onAchievementsUpdated(int unlocked, int total) {
                    if (achievementsBtn != null) achievementsBtn.setCount(unlocked, total);
                }

                @Override
                public boolean hasStorageAccess() {
                    return hasAccess();
                }

                @Override
                public void requestStorageAccess() {
                    askAccess();
                }

                @Override
                public Uri getGameUri() {
                    String u = gameUri();
                    return u != null ? Uri.parse(u) : null;
                }

                @Override
                public String getGameName() {
                    return gameName();
                }

                @Override
                public File getKeysFile(String name) {
                    return keysFile(Launcher.this, name);
                }

                @Override
                public boolean isToastEnabled() {
                    Option o = findOption("NX_ACHIEVEMENT_TOAST");
                    return o == null || "1".equals(o.values[o.pick]);
                }

                @Override
                public String getToastSize() {
                    Option o = findOption("NX_ACH_TOAST_SIZE");
                    return o != null ? o.values[o.pick] : "medium";
                }

                @Override
                public String getToastPos() {
                    Option o = findOption("NX_ACH_TOAST_POS");
                    return o != null ? o.values[o.pick] : "tc";
                }

                @Override
                public boolean isToastSfxEnabled() {
                    Option sOpt = findOption("NX_ACH_TOAST_SFX");
                    return sOpt == null || "1".equals(sOpt.values[sOpt.pick]);
                }

                @Override
                public int getToastVolume() {
                    Option o = findOption("NX_ACH_TOAST_VOL");
                    if (o == null) return 100;
                    try {
                        return Integer.parseInt(o.values[o.pick]);
                    } catch (Exception ignored) {
                        return 100;
                    }
                }

                @Override
                public void onControllerModeChanged(boolean active) {
                    setControllerMode(active);
                }

                @Override
                public void setPopupOption(String key, String value) {
                    Option o = findOption(key);
                    if (o == null || value == null) return;
                    for (int i = 0; i < o.values.length; i++) {
                        if (value.equals(o.values[i])) {
                            o.pick = i;
                            save();
                            syncOptionViews();
                            return;
                        }
                    }
                }
            });
            rootFrame.addView(achievementsOverlay, new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        }
        achievementsOverlay.bringToFront();
        achievementsOverlay.open();
    }

    private String buildVersionShort() {
        try {
            String ver = getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
            if (ver != null && !ver.isEmpty()) return "v" + ver;
        } catch (Exception ignored) {
        }
        return "P5R";
    }

    private String buildVersionStamp() {
        return buildVersionShort() + t(" · por Chakeyy", " · by Chakeyy");
    }

    private void openExternalUrl(String url) {
        try {
            Intent i = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
            i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            startActivity(i);
        } catch (Throwable ignored) {
            Toast.makeText(this, url, Toast.LENGTH_SHORT).show();
        }
    }

    private String cleanReadySummary() {
        String drv = activeDriverLabel();
        String drvLabel = drv.isEmpty() ? t("Driver del sistema", "System Driver") : drv;
        return "Persona 5 Royal 1.0.0 · " + drvLabel;
    }

    private void updateReadiness() {
        String playLabel;
        String title;
        String body;
        boolean warn = false;

        if (!hasAccess()) {
            warn = true;
            title = t("PERMISO REQUERIDO", "ACCESS REQUIRED");
            body = t("Hace falta acceso a todos los archivos para leer los datos del juego.",
                    "All-files access is required to read your Persona 5 Royal data.");
            playLabel = t("DAR PERMISO", "GRANT ACCESS");
        } else if (gameUri() != null && !gameReadable()) {
            warn = true;
            title = t("ARCHIVO NO LEGIBLE", "GAME FILE UNREADABLE");
            body = Lang.f("No se puede leer %s. Vuelve a elegir el archivo.",
                    "Cannot read %s. Please select the file again.", gameName());
            playLabel = t("ELEGIR JUEGO", "CHOOSE GAME");
        } else if (gameUri() != null && !hasKeys()) {
            warn = true;
            title = t("FALTA PROD.KEYS", "MISSING PROD.KEYS");
            body = t("Elige el archivo prod.keys de tu consola en Archivos.",
                    "Select your console's prod.keys file to decrypt the game.");
            playLabel = t("ELEGIR KEYS", "CHOOSE KEYS");
        } else if (gameUri() != null && !prepared()) {
            warn = true;
            title = t("PREPARACIÓN PENDIENTE", "PREPARATION NEEDED");
            body = Lang.f("Juego: %s. Falta traducir los shaders una sola vez.",
                    "Game: %s. One-time shader translation is needed.", gameName());
            playLabel = t("PREPARAR", "PREPARE GAME");
        } else if (gameUri() != null) {
            title = t("LISTO PARA JUGAR", "READY TO PLAY");
            body = cleanReadySummary();
            playLabel = t("JUGAR  ▶", "PLAY  ▶");
        } else if (!hasData()) {
            warn = true;
            title = t("SIN DATOS DE JUEGO", "NO GAME DATA");
            body = t("Elige tu archivo .nsp / .xci (Persona 5 Royal 1.0.0) y prod.keys.",
                    "Choose your Persona 5 Royal 1.0.0 .nsp / .xci and prod.keys.");
            playLabel = t("ELEGIR JUEGO", "CHOOSE GAME");
        } else if (wrongBuild() != null) {
            warn = true;
            title = t("VERSIÓN NO COMPATIBLE", "UNSUPPORTED BUILD");
            body = Lang.f("exefs/main build %s no es P5R 1.0.0 base.",
                    "exefs/main build %s is not base P5R 1.0.0.", wrongBuild());
            playLabel = t("REINTENTAR", "CHECK AGAIN");
        } else {
            title = t("LISTO PARA JUGAR", "READY TO PLAY");
            body = cleanReadySummary();
            playLabel = t("JUGAR  ▶", "PLAY  ▶");
        }

        heroPlay.setText(playLabel);
        heroPlay.setWarningStyle(warn);
        pinnedPlay.setText(playLabel);
        pinnedPlay.setWarningStyle(warn);

        heroStatusCard.setHighlight(warn);
        heroStatusTitle.setTextColor(warn ? P5Theme.ACID_YELLOW : P5Theme.PAPER_WHITE);
        heroStatusTitle.setText(title);
        heroStatusBody.setText(body);

        railStatusText.setTextColor(warn ? P5Theme.ACID_YELLOW : P5Theme.MUTED_TEXT);
        railStatusText.setText(warn ? ("! " + title) : buildVersionStamp());

        if (gameSub != null) {
            gameSub.setText(gameUri() != null ? gameName()
                    : (hasData() ? t("Carpeta de datos: " + dataDir().getName(), "Data folder: " + dataDir().getName())
                    : t("Ningún archivo elegido", "No game file selected")));
        }
        if (keysSub != null) {
            keysSub.setText(hasKeys() ? t("prod.keys instalado", "prod.keys installed")
                    : t("prod.keys no encontrado", "prod.keys not installed"));
        }
    }

    // ---- Dialogs & Activity results ----

    void tell(String title, String message) {
        P5Views.showMessageDialog(this, title, message, "OK", null, null, null, null);
    }

    void askImport() {
        P5Views.showMessageDialog(this,
                t("Importar partidas", "Import Saves"),
                t("Elige un archivo ZIP o una carpeta con partidas de Persona 5 Royal (DATA01, DATA02... y SYSTEM). Se guarda copia de seguridad de tus partidas actuales.",
                        "Pick a ZIP file or folder with Persona 5 Royal saves (DATA01, DATA02... and SYSTEM). Your current saves are backed up first."),
                t("ZIP", "ZIP FILE"),
                new Runnable() {
                    @Override
                    public void run() {
                        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                        i.addCategory(Intent.CATEGORY_OPENABLE);
                        i.setType("*/*");
                        i.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {
                                "application/zip", "application/x-zip-compressed", "application/octet-stream"});
                        startActivityForResult(i, PICK_ZIP);
                    }
                },
                t("CARPETA", "FOLDER"),
                new Runnable() {
                    @Override
                    public void run() {
                        startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), PICK_FOLDER);
                    }
                },
                t("CANCELAR", "CANCEL"));
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == PREPARE) {
            refresh();
            return;
        }
        if (result != RESULT_OK || data == null) return;
        if (request == PICK_KEYS) {
            onKeysPicked(data);
            refresh();
            return;
        }
        if (data.getData() == null) return;
        if (request == PICK_GAME) {
            onGamePicked(data.getData());
            refresh();
            return;
        }
        if (request == PICK_ICON) {
            onIconPicked(data.getData());
            return;
        }
        if (request == PICK_WALLPAPER) {
            onWallpaperPicked(data.getData());
            return;
        }
        if (request == PICK_DRIVER) {
            importDriver(data.getData());
            return;
        }
        if (request == PICK_CPK) {
            importCpk(data.getData());
            return;
        }
        try {
            SaveFiles.Result r = request == PICK_ZIP ? SaveFiles.importZip(getContentResolver(), data.getData())
                    : request == PICK_FOLDER ? SaveFiles.importTree(getContentResolver(), data.getData()) : null;
            if (r == null) {
                tell(t("No hay partidas", "No saves found"),
                        t("Ahí no encontré partidas de Persona 5 Royal: busca DATA01, DATA02... o SYSTEM.",
                                "No Persona 5 Royal saves found there: look for DATA01, DATA02... or SYSTEM."));
                return;
            }
            String slots = r.slots.isEmpty() ? t("solo ajustes del sistema", "system settings only")
                    : Lang.f("ranuras %s", "slots %s", android.text.TextUtils.join(", ", r.slots));
            String kept = r.backup == null ? "" : Lang.f("\n\nTus partidas anteriores quedaron en user/%s.",
                    "\n\nYour previous saves are in user/%s.", r.backup);
            tell(t("Partidas importadas", "Saves imported"),
                    Lang.f("%d archivos (%s). Ábrelas desde Cargar partida.", "%d files (%s). Open them from Load Game.",
                            r.files, slots) + kept);
            showSaveStatus();
        } catch (Exception e) {
            tell(t("No se pudo importar", "Import failed"), String.valueOf(e.getMessage()));
        }
    }

    void exportSaves() {
        try {
            final File out = SaveFiles.export();
            if (out != null) {
                android.media.MediaScannerConnection.scanFile(this, new String[] {out.getPath()}, null, null);
            }
            if (out == null) {
                tell(t("No hay partidas", "No saves"), t("Todavía no hay partidas guardadas.", "There are no saves yet."));
            } else {
                P5Views.showMessageDialog(this,
                        t("Partidas exportadas", "Saves exported"),
                        Lang.f("Guardadas en Descargas/%s. Se importan tal cual con el botón Importar.",
                                "Saved to Download/%s. Use Import to restore.", out.getName()),
                        t("COMPARTIR", "SHARE"),
                        new Runnable() {
                            @Override
                            public void run() {
                                shareSaveZip(out);
                            }
                        },
                        null, null,
                        "OK");
            }
        } catch (Exception e) {
            tell(t("No se pudo exportar", "Export failed"), String.valueOf(e.getMessage()));
        }
    }

    void shareSaveZip(File out) {
        try {
            Uri zipUri = Uri.parse("content://" + getPackageName() + ".logprovider" + out.getAbsolutePath());
            Intent share = new Intent(Intent.ACTION_SEND);
            share.setType("application/zip");
            share.putExtra(Intent.EXTRA_STREAM, zipUri);
            share.putExtra(Intent.EXTRA_SUBJECT, out.getName());
            share.setClipData(ClipData.newRawUri("Save Backup", zipUri));
            share.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            startActivity(Intent.createChooser(share, t("Compartir copia de partidas", "Share save backup")));
        } catch (Exception e) {
            Toast.makeText(this, t("Error al compartir: " + e.getMessage(),
                    "Error sharing: " + e.getMessage()), Toast.LENGTH_LONG).show();
        }
    }

    void showSaveStatus() {
        if (saveSub == null && saveBackupSub == null) return;
        if (!hasAccess()) {
            if (saveSub != null) saveSub.setText(t("Requiere permiso de almacenamiento", "Storage permission required"));
            if (saveBackupSub != null) saveBackupSub.setText(t("Requiere permiso de almacenamiento", "Storage permission required"));
            return;
        }
        int slots = SaveFiles.countSlots();
        List<File> backups = SaveFiles.listBackups();
        if (saveSub != null) {
            if (slots > 0) {
                saveSub.setText(Lang.f("%d ranura(s) guardadas · importar ZIP/carpeta o exportar",
                        "%d save slot(s) · import ZIP/folder or export to Download", slots));
            } else if (SaveFiles.hasFiles(SaveFiles.saveDir())) {
                saveSub.setText(t("Solo datos del sistema · importar ZIP/carpeta o exportar",
                        "System data only · import ZIP/folder or export to Download"));
            } else {
                saveSub.setText(t("Sin partidas todavía · importa desde ZIP/carpeta",
                        "No saves yet · import ZIP/folder (JKSV / Checkpoint)"));
            }
        }
        if (saveBackupSub != null) {
            if (backups.isEmpty()) {
                saveBackupSub.setText(t("Sin copias locales · guarda instantáneas en user/save_backup_*",
                        "No local backups · creates instant snapshots in user/save_backup_*"));
            } else {
                String latest = backups.get(0).getName().replace("save_backup_", "");
                saveBackupSub.setText(Lang.f("%d copia(s) local(es) · última %s",
                        "%d local backup(s) · latest %s", backups.size(), latest));
            }
        }
    }

    void quickBackupSaves() {
        try {
            String name = SaveFiles.backup();
            showSaveStatus();
            if (name == null) {
                tell(t("No hay partidas", "No saves"),
                        t("Todavía no hay partidas guardadas para respaldar.", "There are no saves to back up yet."));
            } else {
                Toast.makeText(this,
                        Lang.f("Copia guardada en user/%s", "Backup saved to user/%s", name),
                        Toast.LENGTH_LONG).show();
            }
        } catch (Exception e) {
            tell(t("Error al respaldar", "Backup failed"), String.valueOf(e.getMessage()));
        }
    }

    void askRestoreBackup() {
        final List<File> backups = SaveFiles.listBackups();
        if (backups.isEmpty()) {
            tell(t("Sin copias locales", "No local backups"),
                    t("No hay copias de seguridad en user/save_backup_*. Pulsa RESPALDAR primero.",
                            "No backups found in user/save_backup_*. Tap BACKUP first."));
            return;
        }
        String[] labels = new String[backups.size()];
        for (int i = 0; i < backups.size(); i++) {
            File b = backups.get(i);
            String stamp = b.getName().replace("save_backup_", "");
            int slots = SaveFiles.countSlots(b);
            labels[i] = stamp + "  (" + Lang.f("%d ranuras", "%d slots", slots) + ")";
        }
        P5Views.showPickerDialog(this, t("Restaurar copia local", "Restore Local Backup"), labels, 0,
                new P5Views.OnModalPick() {
                    @Override
                    public void onPick(int index) {
                        if (index < 0 || index >= backups.size()) return;
                        final File chosen = backups.get(index);
                        final String stamp = chosen.getName().replace("save_backup_", "");
                        P5Views.showMessageDialog(Launcher.this,
                                t("Confirmar restauración", "Confirm Restore"),
                                Lang.f("Restaurar la copia %s en user/save. Tus partidas actuales se respaldan automáticamente antes.",
                                        "Restore backup %s into user/save. Your current saves are automatically backed up first.", stamp),
                                t("RESTAURAR", "RESTORE"),
                                new Runnable() {
                                    @Override
                                    public void run() {
                                        try {
                                            SaveFiles.Result r = SaveFiles.restoreBackup(chosen);
                                            showSaveStatus();
                                            if (r == null) {
                                                tell(t("No se pudo restaurar", "Restore failed"),
                                                        t("La copia seleccionada está vacía.", "Selected backup is empty."));
                                                return;
                                            }
                                            String slots = r.slots.isEmpty()
                                                    ? t("solo ajustes del sistema", "system settings only")
                                                    : Lang.f("ranuras %s", "slots %s", android.text.TextUtils.join(", ", r.slots));
                                            String kept = r.backup == null ? ""
                                                    : Lang.f("\n\nTus partidas anteriores quedaron en user/%s.",
                                                            "\n\nYour previous saves were backed up to user/%s.", r.backup);
                                            tell(t("Copia restaurada", "Backup restored"),
                                                    Lang.f("%d archivos restaurados (%s).", "%d files restored (%s).",
                                                            r.files, slots) + kept);
                                        } catch (Exception e) {
                                            tell(t("No se pudo restaurar", "Restore failed"), String.valueOf(e.getMessage()));
                                        }
                                    }
                                },
                                null, null,
                                t("CANCELAR", "CANCEL"));
                    }
                });
    }

    void askAccess() {
        if (Build.VERSION.SDK_INT < 30) {
            requestPermissions(new String[] {
                    android.Manifest.permission.READ_EXTERNAL_STORAGE,
                    android.Manifest.permission.WRITE_EXTERNAL_STORAGE
            }, 100);
            return;
        }
        try {
            startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + getPackageName())));
        } catch (Exception e) {
            startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
        }
    }

    // ---- config.txt persistence (identical format to original Launcher) ----

    static Map<String, String> readConfig(File f) {
        Map<String, String> out = new LinkedHashMap<>();
        if (!f.canRead()) return out;
        try (BufferedReader r = new BufferedReader(new FileReader(f))) {
            for (String line; (line = r.readLine()) != null; ) {
                line = line.trim();
                int eq = line.indexOf('=');
                if (eq > 0) out.put(line.substring(0, eq), line.substring(eq + 1));
            }
        } catch (Exception ignored) {
        }
        return out;
    }

    static boolean writeConfig(File f, Map<String, String> config) {
        try (FileWriter w = new FileWriter(f)) {
            for (Map.Entry<String, String> e : config.entrySet()) w.write(e.getKey() + "=" + e.getValue() + "\n");
            return true;
        } catch (Exception e) {
            return false;
        }
    }

    void load() {
        config.clear();
        config.putAll(readConfig(new File(dataDir(), "config.txt")));
    }

    void save() {
        if (!hasAccess()) return;
        dataDir().mkdirs();
        if (!dataDir().isDirectory()) return;
        load();
        for (Option o : options) config.put(o.key, o.values[o.pick]);
        final String res = config.get("RESOLUTION");
        if ("360p".equals(res)) {
            config.put("NX_HANDHELD", "1");
            config.put("resolution", "360p");
            config.put("NX_RENDER_RES", "360p");
            config.put("NX_RES", "360p");
        } else if ("480p".equals(res)) {
            config.put("NX_HANDHELD", "1");
            config.put("resolution", "480p");
            config.put("NX_RENDER_RES", "480p");
            config.put("NX_RES", "480p");
        } else if ("540p".equals(res)) {
            config.put("NX_HANDHELD", "1");
            config.put("resolution", "540p");
            config.put("NX_RENDER_RES", "540p");
            config.put("NX_RES", "540p");
        } else if ("1080p".equals(res)) {
            config.put("NX_HANDHELD", "0");
            config.put("resolution", "1080p");
            config.put("NX_RENDER_RES", "1080p");
            config.put("NX_RES", "1080p");
        } else {
            config.put("NX_HANDHELD", "1");
            config.put("resolution", "720p");
            config.put("NX_RENDER_RES", "720p");
            config.put("NX_RES", "720p");
        }
        for (String k : new String[] {"RENDER_SCALE", "NX_ANISO_MAX", "NX_LOD_BIAS", "NX_SHOW_FPS", "NX_VOLUME", "NX_TOUCH_CAM_MODE", "NX_SKIP_INTRO"}) config.remove(k);
        if ("auto".equals(config.get("NX_MAX_ANISO"))) config.remove("NX_MAX_ANISO");
        if ("auto".equals(config.get("NX_MALI_TRILINEAR"))) config.remove("NX_MALI_TRILINEAR");
        if ("auto".equals(config.get("NX_PUSH_DESCRIPTORS"))) config.remove("NX_PUSH_DESCRIPTORS");
        final String sharpMode = config.get("SHARPEN_MODE");
        config.put("NX_SGSR", "sgsr".equals(sharpMode) ? "1" : "0");
        config.put("NX_FSR", "fsr".equals(sharpMode) ? "1" : "0");
        config.put("NX_CAS", "cas".equals(sharpMode) ? "1" : "0");
        final String sharpStr = config.get("SHARPEN_STRENGTH");
        if ("subtle".equals(sharpStr)) {
            config.put("NX_CAS_STRENGTH", "0.42");
            config.put("NX_FSR_SHARP", "0.60");
            config.put("NX_SGSR_SHARP", "0.50");
        } else if ("strong".equals(sharpStr)) {
            config.put("NX_CAS_STRENGTH", "1.00");
            config.put("NX_FSR_SHARP", "0.00");
            config.put("NX_SGSR_SHARP", "1.45");
        } else {
            config.put("NX_CAS_STRENGTH", "0.72");
            config.put("NX_FSR_SHARP", "0.25");
            config.put("NX_SGSR_SHARP", "0.95");
        }
        if ("1".equals(config.get("NX_ULTRAWIDE"))) config.put("NX_STRETCH", "0");
        final String preset = config.get("GRAPHICS");
        if ("low".equals(preset)) config.put("NX_LOD_BIAS", "1");
        else if ("medium".equals(preset)) config.put("NX_LOD_BIAS", "0.5");
        else if ("sharp".equals(preset)) config.put("NX_LOD_BIAS", "-0.5");
        writeConfig(new File(dataDir(), "config.txt"), config);
    }

    int dp(int v) { return Math.round(v * getResources().getDisplayMetrics().density); }

    // ---- custom GPU driver ----

    File driverDir() {
        File d = new File(getFilesDir(), "gpu_driver");
        if (!d.exists()) d.mkdirs();
        return d;
    }

    String activeDriver() {
        try (BufferedReader r = new BufferedReader(new FileReader(new File(driverDir(), "active.txt")))) {
            String line = r.readLine();
            return line == null ? "" : line.trim();
        } catch (Exception e) {
            return "";
        }
    }

    private static String readJsonString(String json, String key) {
        if (json == null || json.isEmpty()) return null;
        try {
            String val = new org.json.JSONObject(json).optString(key, "").trim();
            if (!val.isEmpty()) return val;
        } catch (Exception ignored) {}
        java.util.regex.Matcher m = java.util.regex.Pattern
                .compile("\"" + java.util.regex.Pattern.quote(key) + "\"\\s*:\\s*\"([^\"]+)\"")
                .matcher(json);
        return m.find() ? m.group(1).trim() : null;
    }

    String activeDriverLabel() {
        String active = activeDriver();
        if (active.isEmpty()) return "";
        File dir = driverDir();
        try (BufferedReader r = new BufferedReader(new FileReader(new File(dir, "label.txt")))) {
            String line = r.readLine();
            if (line != null && !line.trim().isEmpty()) return line.trim();
        } catch (Exception ignored) {}
        File meta = new File(dir, "meta.json");
        if (meta.isFile()) {
            try (InputStream in = new java.io.FileInputStream(meta)) {
                java.io.ByteArrayOutputStream bo = new java.io.ByteArrayOutputStream();
                byte[] buf = new byte[4096];
                int n;
                while ((n = in.read(buf)) > 0) bo.write(buf, 0, n);
                String name = readJsonString(bo.toString("UTF-8"), "name");
                if (name != null && !name.isEmpty()) return name;
            } catch (Exception ignored) {}
        }
        return active;
    }

    private void restartLauncherProcess() {
        Intent restart = Intent.makeRestartActivityTask(getComponentName());
        startActivity(restart);
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    void showDriver() {
        if (driverSub != null) {
            String a = activeDriverLabel();
            driverSub.setText(a.isEmpty() ? t("Driver del sistema", "System driver") : a);
        }
        showShaderCache();
        showShaderPakStatus();
        showSaveStatus();
    }

    void showShaderPakStatus() {
        if (pakSub == null) return;
        if (!hasAccess()) {
            pakSub.setText(t("Requiere permiso de almacenamiento", "Storage permission required"));
            return;
        }
        File sp = new File(dataDir(), "spirv");
        File pak = new File(sp, "shaders.pak");
        File tsv = new File(sp, "results.tsv");
        if (pak.isFile() && !tsv.isFile()) {
            double mb = pak.length() / (1024.0 * 1024.0);
            pakSub.setText(String.format(java.util.Locale.US,
                    t("Empaquetado (%.1f MB) - listo", "Packed (%.1f MB) - ready"), mb));
        } else if (pak.isFile()) {
            double mb = pak.length() / (1024.0 * 1024.0);
            pakSub.setText(String.format(java.util.Locale.US,
                    t("Empaquetado (%.1f MB) - pulsa EMPAQUETAR para limpiar restos",
                      "Packed (%.1f MB) - tap PACK to finish cleanup"), mb));
        } else if (tsv.isFile()) {
            pakSub.setText(t("Archivos .spv sueltos - pulsa EMPAQUETAR para optimizar",
                    "Loose .spv files - tap PACK to optimize & consolidate"));
        } else {
            pakSub.setText(t("Aún no hay shaders importados", "No shaders imported yet"));
        }
    }

    void askPackShaders() {
        if (!hasAccess()) { askAccess(); return; }
        File sp = new File(dataDir(), "spirv");
        File pak = new File(sp, "shaders.pak");
        File tsv = new File(sp, "results.tsv");
        if (pak.isFile() && !tsv.isFile()) {
            Toast.makeText(this, t("Los shaders ya están empaquetados en shaders.pak",
                    "Shaders are already packed into shaders.pak"), Toast.LENGTH_SHORT).show();
            return;
        }
        if (!tsv.isFile() && !new File(sp, "import.txt").isFile()) {
            Toast.makeText(this, t("No hay archivos de shaders sueltos para empaquetar",
                    "No loose shader files found to pack"), Toast.LENGTH_SHORT).show();
            return;
        }
        P5Views.showMessageDialog(this,
                t("Empaquetar y limpiar shaders", "Pack & Clean Shaders"),
                t("Optimiza, deduplica y consolida todos los archivos .spv sueltos y results.tsv en un solo shaders.pak (aprox. 1-2 min). Conserva tus partidas, claves (.keys) e import.txt. Necesita ~350 MB libres temporalmente.",
                  "Optimizes, deduplicates, and packs all loose .spv files and results.tsv into one shaders.pak (takes ~1-2 min). Keeps your saves, keys (.keys), and import.txt. Needs ~350 MB free temporarily."),
                t("EMPAQUETAR", "PACK"),
                new Runnable() {
                    @Override
                    public void run() {
                        Intent i = new Intent(Launcher.this, ImportActivity.class);
                        i.putExtra(ImportActivity.EXTRA_PACK_ONLY, true);
                        startActivityForResult(i, PREPARE);
                    }
                },
                null, null,
                t("CANCELAR", "CANCEL"));
    }

    long shaderCacheBytes() {
        long total = 0;
        File dir = dataDir();
        File[] list = dir.listFiles();
        if (list != null) {
            for (File f : list) {
                String n = f.getName();
                if (f.isFile() && n.startsWith("pipelines_") && (n.endsWith(".bin") || n.endsWith(".bin.tmp"))) {
                    total += f.length();
                }
            }
        }
        File pak = new File(new File(dir, "spirv"), "shaders_cache.pak");
        if (pak.isFile()) total += pak.length();
        return total;
    }

    void showShaderCache() {
        if (cacheSub == null) return;
        long bytes = shaderCacheBytes();
        if (bytes <= 0) {
            cacheSub.setText(t("Sin caché", "No cache files"));
        } else {
            double mb = bytes / (1024.0 * 1024.0);
            cacheSub.setText(String.format(java.util.Locale.US, t("%.1f MB en caché", "%.1f MB cached"), mb));
        }
    }

    void askClearShaderCache() {
        if (!hasAccess()) { askAccess(); return; }
        long bytes = shaderCacheBytes();
        if (bytes <= 0) {
            Toast.makeText(this, t("No hay caché de shaders para borrar", "No shader cache to clear"),
                    Toast.LENGTH_SHORT).show();
            return;
        }
        double mb = bytes / (1024.0 * 1024.0);
        String msg = String.format(java.util.Locale.US,
                t("Borrar %.1f MB de caché compilada de GPU (pipelines_*.bin y shaders_cache.pak). Conserva tus partidas, claves (.keys), shaders.pak y datos del juego.",
                  "Delete %.1f MB of compiled GPU cache (pipelines_*.bin and shaders_cache.pak). Keeps your saves, prewarm keys (.keys), shaders.pak, and game files."),
                mb);
        new AlertDialog.Builder(this)
                .setTitle(t("Borrar caché de shaders", "Clear Shader Cache"))
                .setMessage(msg)
                .setPositiveButton(t("BORRAR", "CLEAR"), new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface d, int w) {
                        long freed = 0;
                        File dir = dataDir();
                        File[] list = dir.listFiles();
                        if (list != null) {
                            for (File f : list) {
                                String n = f.getName();
                                if (f.isFile() && n.startsWith("pipelines_") &&
                                        (n.endsWith(".bin") || n.endsWith(".bin.tmp"))) {
                                    long sz = f.length();
                                    if (f.delete()) freed += sz;
                                }
                            }
                        }
                        File pak = new File(new File(dir, "spirv"), "shaders_cache.pak");
                        if (pak.isFile()) {
                            long sz = pak.length();
                            if (pak.delete()) freed += sz;
                        }
                        showShaderCache();
                        Toast.makeText(Launcher.this,
                                String.format(java.util.Locale.US,
                                        t("Caché borrada (%.1f MB liberados)", "Cache cleared (%.1f MB freed)"),
                                        freed / (1024.0 * 1024.0)),
                                Toast.LENGTH_LONG).show();
                    }
                })
                .setNegativeButton(t("CANCELAR", "CANCEL"), null)
                .show();
    }

    void removeDriver() {
        File[] files = driverDir().listFiles();
        if (files != null) for (File f : files) f.delete();
        showDriver();
        updateReadiness();
        if (sGameLaunchedInProcess) {
            P5Views.showMessageDialog(this,
                    t("Driver del sistema activado", "System driver restored"),
                    t("El juego ya se ejecutó en este proceso. Reinicia el lanzador para aplicar el cambio.",
                      "The game already ran in this process. Restart the launcher to apply the driver change."),
                    t("REINICIAR", "RESTART"),
                    new Runnable() {
                        @Override
                        public void run() { restartLauncherProcess(); }
                    },
                    null, null,
                    t("MÁS TARDE", "LATER"));
        } else {
            Toast.makeText(this, t("Driver del sistema activado", "System driver restored"), Toast.LENGTH_LONG).show();
        }
    }

    static void copy(InputStream in, File dest) throws java.io.IOException {
        try (OutputStream out = new FileOutputStream(dest)) {
            byte[] buf = new byte[65536];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        }
    }

    void importDriver(Uri uri) {
        try {
            String picked = displayName(uri);
            File dir = driverDir();
            File[] old = dir.listFiles();
            if (old != null) for (File f : old) f.delete();
            String libName = null;
            String metaName = null;
            if (picked.toLowerCase(Locale.ROOT).endsWith(".zip")) {
                String soEntry = null, wanted = null;
                try (java.util.zip.ZipInputStream zin = new java.util.zip.ZipInputStream(getContentResolver().openInputStream(uri))) {
                    java.util.zip.ZipEntry e;
                    while ((e = zin.getNextEntry()) != null) {
                        String base = new File(e.getName()).getName();
                        if (e.isDirectory()) continue;
                        if (base.equals("meta.json")) {
                            java.io.ByteArrayOutputStream bo = new java.io.ByteArrayOutputStream();
                            byte[] buf = new byte[8192];
                            int n;
                            while ((n = zin.read(buf)) > 0) bo.write(buf, 0, n);
                            byte[] metaBytes = bo.toByteArray();
                            try (OutputStream out = new FileOutputStream(new File(dir, "meta.json"))) {
                                out.write(metaBytes);
                            }
                            String metaText = new String(metaBytes, "UTF-8");
                            wanted = readJsonString(metaText, "libraryName");
                            metaName = readJsonString(metaText, "name");
                        } else if (base.endsWith(".so")) {
                            copy(zin, new File(dir, base));
                            if (soEntry == null) soEntry = base;
                        }
                    }
                }
                libName = wanted != null && new File(dir, wanted).exists() ? wanted : soEntry;
            } else {
                libName = picked.endsWith(".so") ? picked : picked + ".so";
                try (InputStream in = getContentResolver().openInputStream(uri)) {
                    if (in == null) throw new java.io.IOException("Cannot open selected file");
                    copy(in, new File(dir, libName));
                }
            }
            if (libName == null) throw new java.io.IOException(t("No hay ningun .so dentro", "No .so file inside"));
            String driverLabel = metaName;
            if (driverLabel == null || driverLabel.isEmpty()) {
                String lo = picked.toLowerCase(Locale.ROOT);
                if (lo.endsWith(".adpkg.zip")) driverLabel = picked.substring(0, picked.length() - 10);
                else if (lo.endsWith(".zip")) driverLabel = picked.substring(0, picked.length() - 4);
                else driverLabel = libName;
            }
            try (FileWriter w = new FileWriter(new File(dir, "active.txt"))) {
                w.write(libName + "\n");
            }
            try (FileWriter w = new FileWriter(new File(dir, "label.txt"))) {
                w.write(driverLabel + "\n");
            }
            showDriver();
            updateReadiness();
            if (sGameLaunchedInProcess) {
                P5Views.showMessageDialog(this,
                        t("Driver importado", "Driver imported"),
                        Lang.f("%s\n\nEl juego ya se ejecutó en este proceso. Reinicia el lanzador para aplicar el nuevo driver.",
                               "%s\n\nThe game already ran in this process. Restart the launcher to apply the new driver.", driverLabel),
                        t("REINICIAR", "RESTART"),
                        new Runnable() {
                            @Override
                            public void run() { restartLauncherProcess(); }
                        },
                        null, null,
                        t("MÁS TARDE", "LATER"));
            } else {
                Toast.makeText(this,
                        Lang.f("Driver activado: %s", "Driver active: %s", driverLabel),
                        Toast.LENGTH_LONG).show();
            }
        } catch (Exception e) {
            tell(t("No se pudo importar el driver", "Driver import failed"), String.valueOf(e.getMessage()));
        }
    }

    void importCpk(Uri uri) {
        try {
            File cpkDir = new File(dataDir(), "mods" + File.separator + "translation" + File.separator + "romfs" + File.separator + "CPK");
            if (!cpkDir.exists()) cpkDir.mkdirs();
            File dest = new File(cpkDir, "PATCH1.CPK");
            try (InputStream in = getContentResolver().openInputStream(uri);
                 OutputStream out = new FileOutputStream(dest)) {
                if (in == null) throw new java.io.IOException("Cannot open selected file");
                byte[] buf = new byte[65536];
                int n;
                while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            }
            Toast.makeText(this, t("Traducción instalada en mods/translation/ (PATCH1.CPK)",
                    "Translation installed to mods/translation/ (PATCH1.CPK)"), Toast.LENGTH_LONG).show();
        } catch (Exception e) {
            Toast.makeText(this, t("Error al importar CPK: " + e.getMessage(),
                    "Error importing CPK: " + e.getMessage()), Toast.LENGTH_LONG).show();
        }
    }

    private void appendCappedFile(StringBuilder sb, String title, File f, int maxHeadLines, int maxTailLines) {
        if (!f.exists() || !f.isFile()) return;
        sb.append("\n=== ").append(title)
                .append(" (").append(f.length()).append(" bytes, modified ")
                .append(new java.util.Date(f.lastModified())).append(") ===\n");
        try (BufferedReader br = new BufferedReader(new FileReader(f))) {
            java.util.ArrayList<String> head = new java.util.ArrayList<>(Math.min(maxHeadLines, 512));
            java.util.ArrayDeque<String> tail = new java.util.ArrayDeque<>(Math.min(maxTailLines, 2048));
            int total = 0;
            String line;
            while ((line = br.readLine()) != null) {
                total++;
                if (head.size() < maxHeadLines) {
                    head.add(line);
                } else {
                    if (tail.size() == maxTailLines) tail.removeFirst();
                    tail.addLast(line);
                }
            }
            for (String s : head) sb.append(s).append("\n");
            int skipped = total - head.size() - tail.size();
            if (skipped > 0) {
                sb.append("... [omitted ").append(skipped).append(" middle lines] ...\n");
            }
            for (String s : tail) sb.append(s).append("\n");
        } catch (Exception e) {
            sb.append("read error: ").append(e.getMessage()).append("\n");
        }
    }

    void exportLogs() {
        try {
            File dl = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS);
            if (!dl.exists()) dl.mkdirs();
            File out = new File(dl, "p5r-log.txt");
            StringBuilder sb = new StringBuilder();
            sb.append("=== Persona 5 Royal Recomp Log Export ===\n");
            try {
                android.content.pm.PackageInfo pi = getPackageManager().getPackageInfo(getPackageName(), 0);
                long vc = Build.VERSION.SDK_INT >= 28 ? pi.getLongVersionCode() : pi.versionCode;
                sb.append("App: ").append(pi.versionName).append(" (versionCode ").append(vc).append(")\n");
            } catch (Exception ignored) {}
            String soc = Build.HARDWARE + " / " + Build.BOARD;
            if (Build.VERSION.SDK_INT >= 31 && Build.SOC_MODEL != null && !Build.SOC_MODEL.isEmpty()) {
                soc = Build.SOC_MODEL + " (" + soc + ")";
            }
            sb.append("Device: ").append(Build.MANUFACTURER).append(" ").append(Build.MODEL).append("\n");
            sb.append("SoC / Board: ").append(soc).append("\n");
            sb.append("Android: ").append(Build.VERSION.RELEASE).append(" (API ").append(Build.VERSION.SDK_INT).append(")\n");
            try {
                android.app.ActivityManager am = (android.app.ActivityManager) getSystemService(Context.ACTIVITY_SERVICE);
                if (am != null) {
                    android.app.ActivityManager.MemoryInfo mi = new android.app.ActivityManager.MemoryInfo();
                    am.getMemoryInfo(mi);
                    sb.append("Memory: ").append(mi.availMem / (1024L * 1024L)).append(" MB free / ")
                            .append(mi.totalMem / (1024L * 1024L)).append(" MB total\n");
                }
            } catch (Exception ignored) {}
            String drv = activeDriver();
            String drvLbl = activeDriverLabel();
            String drvLine = drv.isEmpty() ? "System driver" : (drvLbl.equals(drv) ? drv : (drvLbl + " (" + drv + ")"));
            sb.append("GPU Driver: ").append(drvLine).append("\n");
            sb.append("Date: ").append(new java.util.Date().toString()).append("\n");

            sb.append("\n=== Active Settings ===\n");
            for (Option o : options) {
                String val = (o.pick >= 0 && o.pick < o.values.length) ? o.values[o.pick] : "?";
                String lbl = (o.pick >= 0 && o.pick < o.labelsEn.length) ? o.labelsEn[o.pick] : "?";
                sb.append(o.key).append("=").append(val).append(" (").append(lbl).append(")\n");
            }

            sb.append("\n=== Mods ===\n");
            File modsDir = new File(dataDir(), "mods");
            File[] modEntries = modsDir.isDirectory() ? modsDir.listFiles() : null;
            if (modEntries != null && modEntries.length > 0) {
                java.util.Arrays.sort(modEntries);
                for (File m : modEntries) {
                    sb.append("- ").append(m.getName()).append(m.isDirectory() ? "/" : "").append("\n");
                }
            } else {
                sb.append("(none)\n");
            }

            appendCappedFile(sb, "nx_crash.log", new File(dataDir(), "nx_crash.log"), 300, 300);
            appendCappedFile(sb, "nx.log", new File(dataDir(), "nx.log"), 120, 500);
            appendCappedFile(sb, "nx.log.prev", new File(dataDir(), "nx.log.prev"), 80, 300);

            sb.append("\n=== logcat (filtered, last 400 lines) ===\n");
            try {
                Process p = Runtime.getRuntime().exec(new String[] {
                        "logcat", "-d", "-t", "400", "-s",
                        "p5r:V", "AndroidRuntime:E", "DEBUG:V", "libc:F", "vulkan:W", "*:E"
                });
                try (BufferedReader br = new BufferedReader(new java.io.InputStreamReader(p.getInputStream()))) {
                    String line;
                    while ((line = br.readLine()) != null) sb.append(line).append("\n");
                }
            } catch (Exception e) {
                sb.append("logcat capture error: ").append(e.getMessage()).append("\n");
            }

            try (FileWriter fw = new FileWriter(out)) {
                fw.write(sb.toString());
            }

            Toast.makeText(this, t("Registros exportados a Download/p5r-log.txt",
                    "Logs exported to Download/p5r-log.txt"), Toast.LENGTH_SHORT).show();

            Uri logUri = Uri.parse("content://" + getPackageName() + ".logprovider" + out.getAbsolutePath());
            Intent share = new Intent(Intent.ACTION_SEND);
            share.setType("text/plain");
            share.putExtra(Intent.EXTRA_STREAM, logUri);
            share.putExtra(Intent.EXTRA_SUBJECT, "Persona 5 Royal Debug Log");
            share.setClipData(ClipData.newRawUri("Log", logUri));
            share.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            startActivity(Intent.createChooser(share, t("Compartir archivo de registros", "Share log file")));
        } catch (Exception e) {
            Toast.makeText(this, t("Error al exportar registros: " + e.getMessage(),
                    "Error exporting logs: " + e.getMessage()), Toast.LENGTH_LONG).show();
        }
    }
}
