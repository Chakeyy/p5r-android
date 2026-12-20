package io.github.p5rrecomp;

import android.app.Activity;
import android.app.Dialog;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.drawable.ColorDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.DisplayCutout;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.animation.AccelerateInterpolator;
import android.view.animation.DecelerateInterpolator;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.BaseAdapter;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.Date;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Full-screen two-zone P5R Calling-Card Achievements overlay mounted over Launcher's rootFrame.
 * Uses sharp cut-paper geometry (zero rounded corners inside this overlay or popups),
 * fixed-width right-stage controls, display-cutout safe insets, recycled ListView with
 * single-View Canvas cards, background PNG icon decoding, and non-extract landscape search.
 */
final class AchievementsOverlay extends FrameLayout {
    static final int CAT_TROPHIES = 0;
    static final int CAT_THIEVES_DEN = 1;
    static final int CAT_ALL = 2;

    static final int STATUS_ALL = 0;
    static final int STATUS_EARNED = 1;
    static final int STATUS_LOCKED = 2;

    static final int SORT_DEFAULT = 0;
    static final int SORT_RECENT = 1;
    static final int SORT_CLOSEST = 2;
    static final int SORT_TIER_REWARD = 3;

    static final int TD_ALL = -1;
    static final int TD_DAILY = 0;
    static final int TD_CONFIDANTS = 1;
    static final int TD_BATTLE = 2;
    static final int TD_PALACE = 3;

    private static final int TYPE_PLATINUM = 0;
    private static final int TYPE_PAIR = 1;

    interface Host {
        void onAchievementsClosed();
        void onAchievementsUpdated(int unlocked, int total);
        boolean hasStorageAccess();
        void requestStorageAccess();
        Uri getGameUri();
        String getGameName();
        File getKeysFile(String name);
        boolean isToastEnabled();
        String getToastSize();
        String getToastPos();
        boolean isToastSfxEnabled();
        int getToastVolume();
        void setPopupOption(String key, String value);
        void onControllerModeChanged(boolean active);
    }

    private static final class Entry {
        final AchievementsData.TrophyItem trophy;
        final AchievementsData.AwardItem award;
        final int order;

        Entry(AchievementsData.TrophyItem trophy, int order) {
            this.trophy = trophy;
            this.award = null;
            this.order = order;
        }

        Entry(AchievementsData.AwardItem award, int order) {
            this.trophy = null;
            this.award = award;
            this.order = order;
        }

        boolean isTrophy() { return trophy != null; }
        boolean isUnlocked() { return trophy != null ? trophy.isUnlocked() : award.isUnlocked(); }
        long unlockedAt() { return trophy != null ? trophy.unlockedAt : award.unlockedAt; }

        float progressFrac() {
            if (award == null || award.goal <= 0) return 0f;
            if (award.isUnlocked()) return 1f;
            return Math.min(1f, (float) award.progress / award.goal);
        }

        int tierOrRewardRank() {
            if (trophy != null) return (trophy.tier + 1) * 10000;
            return award.pMedals;
        }
    }

    private static final class Api30CutoutHelper {
        static void merge(WindowInsets insets, int[] lrtb) {
            android.graphics.Insets ci = insets.getInsets(WindowInsets.Type.displayCutout());
            if (ci != null) {
                lrtb[0] = Math.max(lrtb[0], ci.left);
                lrtb[1] = Math.max(lrtb[1], ci.right);
                lrtb[2] = Math.max(lrtb[2], ci.top);
                lrtb[3] = Math.max(lrtb[3], ci.bottom);
            }
        }
    }

    /** Sharp slanted P5R calling-card banner container (zero rounded corners). */
    private static final class SlantedBannerLayout extends LinearLayout {
        private int fillColor = Color.argb(242, 34, 14, 18);
        private int bladeColor = P5Theme.P5_RED;
        private int borderColor = P5Theme.ACID_YELLOW;
        private final float skewDp;
        private final float bladeDp;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private final Path shadowPoly = new Path();
        private final Path bladePath = new Path();

        SlantedBannerLayout(Context context, float skewDp, float bladeDp) {
            super(context);
            this.skewDp = skewDp;
            this.bladeDp = bladeDp;
            setWillNotDraw(false);
        }

        void setColors(int fill, int blade, int border) {
            this.fillColor = fill;
            this.bladeColor = blade;
            this.borderColor = border;
            invalidate();
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float skew = skewDp * d;
            float sh = 2f * d;
            float l = 1f * d, t = 1f * d, r = w - sh - 1f * d, b = h - sh - 1f * d;

            P5Theme.setSlantedQuad(shadowPoly, l + sh, t + sh, r + sh, b + sh, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(shadowPoly, paint);

            P5Theme.setSlantedQuad(poly, l, t, r, b, skew, skew);
            paint.setColor(fillColor);
            c.drawPath(poly, paint);

            if (bladeDp > 0f) {
                int save = c.save();
                c.clipPath(poly);
                float bw = bladeDp * d;
                bladePath.reset();
                bladePath.moveTo(l + skew, t);
                bladePath.lineTo(l + skew + bw, t);
                bladePath.lineTo(l + bw, b);
                bladePath.lineTo(l, b);
                bladePath.close();
                paint.setColor(bladeColor);
                c.drawPath(bladePath, paint);
                c.restoreToCount(save);
            }

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.5f * d);
            paint.setColor(borderColor);
            c.drawPath(poly, paint);
        }
    }

    /** Dialog wrapper with built-in D-Pad and stick/hat gamepad navigation so events never leak behind modals. */
    private static final class GamepadDialog extends Dialog {
        interface GamepadActionListener {
            void onMove(int dx, int dy);
            void onConfirm();
            void onBack();
        }

        private GamepadActionListener gpListener;
        private int stickX = 0;
        private int stickY = 0;

        GamepadDialog(Context context) {
            super(context);
        }

        void setGamepadActionListener(GamepadActionListener listener) {
            this.gpListener = listener;
        }

        @Override
        public boolean dispatchKeyEvent(KeyEvent event) {
            if (gpListener != null) {
                int k = event.getKeyCode();
                int action = event.getAction();
                boolean isDir = (k == KeyEvent.KEYCODE_DPAD_UP || k == KeyEvent.KEYCODE_DPAD_DOWN
                        || k == KeyEvent.KEYCODE_DPAD_LEFT || k == KeyEvent.KEYCODE_DPAD_RIGHT);
                boolean isOk = P5Views.isConfirmKey(k);
                boolean isBack = P5Views.isBackKey(k) || k == KeyEvent.KEYCODE_BACK;
                if (isDir || isOk || isBack) {
                    if (action == KeyEvent.ACTION_DOWN) {
                        if (isDir) {
                            if (k == KeyEvent.KEYCODE_DPAD_UP) gpListener.onMove(0, -1);
                            else if (k == KeyEvent.KEYCODE_DPAD_DOWN) gpListener.onMove(0, 1);
                            else if (k == KeyEvent.KEYCODE_DPAD_LEFT) gpListener.onMove(-1, 0);
                            else gpListener.onMove(1, 0);
                        } else if (event.getRepeatCount() == 0) {
                            if (isOk) gpListener.onConfirm();
                            else gpListener.onBack();
                        }
                    }
                    return true;
                }
            }
            return super.dispatchKeyEvent(event);
        }

        @Override
        public boolean onGenericMotionEvent(MotionEvent event) {
            if (gpListener != null
                    && ((event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                        || (event.getSource() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD)) {
                float hatX = event.getAxisValue(MotionEvent.AXIS_HAT_X);
                float hatY = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
                float lx = event.getAxisValue(MotionEvent.AXIS_X);
                float ly = event.getAxisValue(MotionEvent.AXIS_Y);
                float x = Math.abs(hatX) > 0.3f ? hatX : lx;
                float y = Math.abs(hatY) > 0.3f ? hatY : ly;

                int newY = (y > 0.55f) ? 1 : (y < -0.55f) ? -1 : (Math.abs(y) < 0.30f ? 0 : stickY);
                int newX = (x > 0.55f) ? 1 : (x < -0.55f) ? -1 : (Math.abs(x) < 0.30f ? 0 : stickX);

                if (newY != stickY) {
                    stickY = newY;
                    if (stickY != 0) gpListener.onMove(0, stickY);
                }
                if (newX != stickX) {
                    stickX = newX;
                    if (stickX != 0 && stickY == 0) gpListener.onMove(stickX, 0);
                }
                return true;
            }
            return super.onGenericMotionEvent(event);
        }
    }

    /** Recycled row adapter for 1 optional Platinum hero banner + 2-column P5AchievementCardView rows. */
    private final class AchievementListAdapter extends BaseAdapter {
        private Entry platEntry;
        private List<Entry> items = Collections.emptyList();
        private int focusedIndex = 0;

        void setData(Entry plat, List<Entry> list, boolean resetFocus) {
            this.platEntry = plat;
            this.items = list != null ? list : Collections.<Entry>emptyList();
            int total = getSelectableCount();
            if (resetFocus || total == 0) {
                focusedIndex = 0;
            } else if (focusedIndex >= total) {
                focusedIndex = total - 1;
            } else if (focusedIndex < 0) {
                focusedIndex = 0;
            }
            notifyDataSetChanged();
        }

        boolean hasPlat() { return platEntry != null; }
        int getGridItemCount() { return items.size(); }
        int getSelectableCount() { return (platEntry != null ? 1 : 0) + items.size(); }
        int getFocusedIndex() { return focusedIndex; }

        void setFocusedIndex(int idx) {
            int total = getSelectableCount();
            if (total <= 0) {
                focusedIndex = 0;
                return;
            }
            int clamped = Math.max(0, Math.min(total - 1, idx));
            if (clamped != focusedIndex) {
                focusedIndex = clamped;
                notifyDataSetChanged();
            }
        }

        Entry getFocusedEntry() {
            int total = getSelectableCount();
            if (total <= 0) return null;
            int idx = Math.max(0, Math.min(total - 1, focusedIndex));
            if (platEntry != null) {
                if (idx == 0) return platEntry;
                return items.get(idx - 1);
            }
            return items.get(idx);
        }

        int listRowForSelectable(int idx) {
            if (platEntry != null) {
                if (idx <= 0) return 0;
                return 1 + (idx - 1) / 2;
            }
            return Math.max(0, idx) / 2;
        }

        private int pairCount() {
            return (items.size() + 1) / 2;
        }

        @Override
        public int getViewTypeCount() {
            return 2;
        }

        @Override
        public int getItemViewType(int position) {
            if (platEntry != null && position == 0) return TYPE_PLATINUM;
            return TYPE_PAIR;
        }

        @Override
        public int getCount() {
            return (platEntry != null ? 1 : 0) + pairCount();
        }

        @Override
        public Object getItem(int position) {
            if (platEntry != null && position == 0) return platEntry;
            return position;
        }

        @Override
        public long getItemId(int position) {
            return position;
        }

        @Override
        public View getView(int position, View convertView, ViewGroup parent) {
            int type = getItemViewType(position);
            if (type == TYPE_PLATINUM) {
                P5Views.P5PlatinumBannerView banner;
                if (convertView instanceof LinearLayout && convertView.getTag() instanceof P5Views.P5PlatinumBannerView) {
                    banner = (P5Views.P5PlatinumBannerView) convertView.getTag();
                } else {
                    LinearLayout wrap = new LinearLayout(activity);
                    wrap.setOrientation(LinearLayout.VERTICAL);
                    wrap.setPadding(0, 0, 0, dp(7));
                    banner = new P5Views.P5PlatinumBannerView(activity);
                    wrap.addView(banner, new LinearLayout.LayoutParams(
                            LinearLayout.LayoutParams.MATCH_PARENT, dp(66)));
                    wrap.setTag(banner);
                    convertView = wrap;
                }
                final Entry pe = platEntry;
                final AchievementsData.TrophyItem plat = pe.trophy;
                final boolean unl = plat.isUnlocked();
                final int nonPlat = Math.max(0, data.trophiesUnlocked() - (unl ? 1 : 0));
                final float frac = unl ? 1f : Math.min(1f, nonPlat / 52f);
                final boolean isPinned = plat.pinKey().equals(cachedPinnedKey);
                final boolean isFocused = controllerMode && focusedIndex == 0;
                banner.bind(plat.title, unl ? t("LOGRADO", "EARNED") : (nonPlat + " / 52"),
                        unl, isPinned, frac, plat.emblemKind, isFocused);
                banner.setOnClickListener(new OnClickListener() {
                    @Override
                    public void onClick(View v) {
                        focusedIndex = 0;
                        P5Feedback.click(activity);
                        showDetailModal(pe);
                    }
                });
                return convertView;
            }

            PairHolder holder;
            if (convertView != null && convertView.getTag() instanceof PairHolder) {
                holder = (PairHolder) convertView.getTag();
            } else {
                LinearLayout row = new LinearLayout(activity);
                row.setOrientation(LinearLayout.HORIZONTAL);
                row.setPadding(0, 0, 0, dp(6));

                P5Views.P5AchievementCardView left = new P5Views.P5AchievementCardView(activity);
                LinearLayout.LayoutParams lpL = new LinearLayout.LayoutParams(0, dp(74), 1f);
                lpL.rightMargin = dp(4);
                row.addView(left, lpL);

                P5Views.P5AchievementCardView right = new P5Views.P5AchievementCardView(activity);
                LinearLayout.LayoutParams lpR = new LinearLayout.LayoutParams(0, dp(74), 1f);
                lpR.leftMargin = dp(4);
                row.addView(right, lpR);

                holder = new PairHolder(left, right);
                row.setTag(holder);
                convertView = row;
            }

            int baseOffset = platEntry != null ? 1 : 0;
            int pairIdx = position - baseOffset;
            int i0 = pairIdx * 2;
            int i1 = i0 + 1;

            bindCard(holder.left, items.get(i0), baseOffset + i0);
            if (i1 < items.size()) {
                holder.right.setVisibility(View.VISIBLE);
                bindCard(holder.right, items.get(i1), baseOffset + i1);
            } else {
                holder.right.setVisibility(View.INVISIBLE);
                holder.right.setOnClickListener(null);
            }
            return convertView;
        }

        private void bindCard(P5Views.P5AchievementCardView card, final Entry e, final int selectableIdx) {
            final boolean isTrophy = e.isTrophy();
            final boolean unl = e.isUnlocked();
            final boolean masked = isTrophy && isMaskedSpoiler(e.trophy);
            final int accent = isTrophy ? tierAccent(e.trophy.tier) : P5Theme.P5_RED;
            final String pinKey = isTrophy ? e.trophy.pinKey() : e.award.pinKey();
            final boolean isPinned = pinKey.equals(cachedPinnedKey);
            final boolean isFocused = controllerMode && focusedIndex == selectableIdx;

            String title = masked ? t("Trofeo oculto de historia", "Hidden Story Trophy")
                    : (isTrophy ? e.trophy.title : e.award.name);
            String desc = masked ? t("Pulsa para revelar este hito de la historia.", "Tap to reveal this story milestone.")
                    : (isTrophy ? e.trophy.desc : e.award.desc);
            String chip = isTrophy ? tierTag(e.trophy.tier) : awardCatTag(e.award.category);

            String rightBadge = "";
            if (isPinned) {
                rightBadge = "PIN";
            } else if (unl) {
                long ts = isTrophy ? e.trophy.unlockedAt : e.award.unlockedAt;
                rightBadge = ts > 1 ? formatShortDate(ts) : "";
            }

            String pMedal = (!isTrophy && e.award.pMedals > 0) ? ("+" + e.award.pMedals) : "";
            boolean hasProg = (!isTrophy && e.award.goal > 1);
            String progText = "";
            float progFrac = 0f;
            if (hasProg) {
                int clamped = unl ? e.award.goal : Math.min(e.award.progress, e.award.goal);
                progFrac = Math.max(0f, Math.min(1f, (float) clamped / e.award.goal));
                progText = clamped + "/" + e.award.goal;
            }

            Bitmap bmp = isTrophy ? null : getCachedIcon(e.award.iconFile);
            int emblem = isTrophy ? e.trophy.emblemKind : 0;

            card.bind(title, desc, chip, rightBadge, pMedal, progText, progFrac, hasProg,
                    accent, unl, isPinned, bmp, emblem, masked, !isTrophy, isFocused);
            card.setOnClickListener(new OnClickListener() {
                @Override
                public void onClick(View v) {
                    focusedIndex = selectableIdx;
                    P5Feedback.click(activity);
                    showDetailModal(e);
                }
            });
        }
    }

    private static final class PairHolder {
        final P5Views.P5AchievementCardView left;
        final P5Views.P5AchievementCardView right;

        PairHolder(P5Views.P5AchievementCardView left, P5Views.P5AchievementCardView right) {
            this.left = left;
            this.right = right;
        }
    }

    private final Activity activity;
    private final Host host;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final ConcurrentHashMap<String, Bitmap> iconCache = new ConcurrentHashMap<>();
    private final AtomicBoolean iconsLoading = new AtomicBoolean(false);
    private final Set<Integer> revealedSpoilers = new HashSet<>();
    private final AchievementListAdapter adapter = new AchievementListAdapter();

    private AchievementsData data = new AchievementsData();
    private int activeCat = CAT_TROPHIES;
    private int activeStatus = STATUS_ALL;
    private int activeSort = SORT_DEFAULT;
    private int activeTdCat = TD_ALL;
    private boolean showSpoilers = false;
    private boolean searchOpen = false;
    private String searchQuery = "";
    private String cachedPinnedKey = "";
    private volatile boolean syncing = false;
    private boolean autoSyncTried = false;
    private int previewStep = 0;
    private boolean previewFromBottom = false;
    private Dialog activeDetailDialog = null;
    private int topSafeInset = 0;
    private int leftSafeInset = 0;
    private int rightSafeInset = 0;
    private int botSafeInset = 0;

    // Layout root
    private LinearLayout deck;

    // Left rail views
    private final P5Views.NavTabView[] catTabs = new P5Views.NavTabView[3];
    private P5Views.P5ProgressSlabView progressSlab;
    private P5Views.SlashButton syncBtn;

    private boolean controllerMode = false;
    private int achStickDirX = 0;
    private int achStickDirY = 0;
    private boolean achLtDown = false;
    private boolean achRtDown = false;
    private long achLastTriggerMs = 0L;
    private final Runnable achStickRepeatTask = new Runnable() {
        @Override
        public void run() {
            if (getVisibility() != View.VISIBLE || (activeDetailDialog != null && activeDetailDialog.isShowing())) {
                return;
            }
            if (achStickDirY != 0) {
                moveFocus(0, achStickDirY);
                ui.postDelayed(this, 130L);
            } else if (achStickDirX != 0) {
                moveFocus(achStickDirX, 0);
                ui.postDelayed(this, 130L);
            }
        }
    };

    // Right stage views
    private P5Views.SegmentedControl filterSeg;
    private P5Views.SlantedSortButton sortBtn;
    private P5Views.SlantedSearchButton searchBtn;
    private SlantedBannerLayout searchBar;
    private EditText searchInput;
    private P5Views.SubTabBar tdSubBar;
    private P5Views.P5PinnedStripView pinnedStrip;
    private SlantedBannerLayout syncBanner;
    private TextView syncBannerTitle;
    private TextView syncBannerBody;
    private ListView listView;
    private TextView emptyText;
    private P5Views.ControllerHintBar hintBar;

    // Live slanted P5R toast preview
    private P5Views.AchievementToastView previewToast;
    private final Runnable hidePreviewTask = new Runnable() {
        @Override
        public void run() {
            hideToastPreview();
        }
    };

    AchievementsOverlay(Activity activity, Host host) {
        super(activity);
        this.activity = activity;
        this.host = host;
        P5Theme.initFonts(activity);
        this.showSpoilers = AchievementsData.getShowSpoilers(activity);
        setClickable(true);
        setFocusable(false);
        buildUi();
    }

    private String t(String es, String en) { return Lang.t(es, en); }
    private int dp(int v) { return P5Theme.dpx(activity, v); }

    private void buildUi() {
        // High-contrast full-screen P5 backdrop
        View bg = new View(activity) {
            private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
            private final Path slash = new Path();

            @Override
            protected void onDraw(Canvas c) {
                float w = getWidth(), h = getHeight();
                c.drawColor(Color.argb(248, 10, 10, 12));
                p.setStyle(Paint.Style.FILL);
                p.setColor(Color.argb(56, 228, 0, 18));
                slash.reset();
                slash.moveTo(w * 0.68f, 0);
                slash.lineTo(w * 0.85f, 0);
                slash.lineTo(w * 0.49f, h);
                slash.lineTo(w * 0.34f, h);
                slash.close();
                c.drawPath(slash, p);
                p.setColor(P5Theme.P5_RED);
                c.drawRect(0, 0, w, dp(2), p);
            }
        };
        addView(bg, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        deck = new LinearLayout(activity);
        deck.setOrientation(LinearLayout.HORIZONTAL);
        deck.setClipChildren(false);
        deck.setClipToPadding(false);
        addView(deck, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        deck.setOnApplyWindowInsetsListener(new OnApplyWindowInsetsListener() {
            @Override
            public WindowInsets onApplyWindowInsets(View v, WindowInsets insets) {
                applyCutoutInsets(insets);
                return insets;
            }
        });

        // ---- LEFT RAIL (218dp wide, non-scrolling) ----
        LinearLayout rail = buildLeftRail();
        deck.addView(rail, new LinearLayout.LayoutParams(dp(218), LinearLayout.LayoutParams.MATCH_PARENT));

        // Sharp 2dp crimson divider
        View div = new View(activity);
        div.setBackgroundColor(P5Theme.P5_RED);
        deck.addView(div, new LinearLayout.LayoutParams(dp(2), LinearLayout.LayoutParams.MATCH_PARENT));

        // ---- RIGHT STAGE ----
        LinearLayout stage = buildRightStage();
        deck.addView(stage, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f));

        // ---- TOP-CENTER SLANTED P5R TOAST PREVIEW ----
        previewToast = new P5Views.AchievementToastView(activity);
        previewToast.setVisibility(View.GONE);
        previewToast.setElevation(dp(12));
        LayoutParams ptLp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        ptLp.topMargin = topSafeInset + dp(10);
        addView(previewToast, ptLp);
    }

    private void applyCutoutInsets(WindowInsets insets) {
        if (deck == null || insets == null) return;
        int[] lrtb = {0, 0, 0, 0};
        if (Build.VERSION.SDK_INT >= 28) {
            DisplayCutout dc = insets.getDisplayCutout();
            if (dc != null) {
                lrtb[0] = Math.max(lrtb[0], dc.getSafeInsetLeft());
                lrtb[1] = Math.max(lrtb[1], dc.getSafeInsetRight());
                lrtb[2] = Math.max(lrtb[2], dc.getSafeInsetTop());
                lrtb[3] = Math.max(lrtb[3], dc.getSafeInsetBottom());
            }
        }
        if (Build.VERSION.SDK_INT >= 30) {
            Api30CutoutHelper.merge(insets, lrtb);
        }
        deck.setPadding(lrtb[0], lrtb[2], lrtb[1], lrtb[3]);
        leftSafeInset = lrtb[0];
        rightSafeInset = lrtb[1];
        topSafeInset = lrtb[2];
        botSafeInset = lrtb[3];
        if (previewToast != null && previewToast.getVisibility() == View.VISIBLE) {
            applyPreviewLayout();
        }
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        WindowInsets rootInsets = getRootWindowInsets();
        if (rootInsets != null) applyCutoutInsets(rootInsets);
        requestApplyInsets();
    }

    private LinearLayout buildLeftRail() {
        LinearLayout rail = new LinearLayout(activity);
        rail.setOrientation(LinearLayout.VERTICAL);
        rail.setClipChildren(false);
        rail.setClipToPadding(false);
        rail.setBackgroundColor(Color.argb(244, 12, 12, 16));
        rail.setPadding(dp(10), dp(8), dp(8), dp(8));

        // Top < BACK slanted button
        P5Views.SlashButton backBtn = new P5Views.SlashButton(activity, t("< VOLVER", "< BACK"), false, 34);
        backBtn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.cancel(activity);
                host.onAchievementsClosed();
            }
        });
        LinearLayout.LayoutParams bkLp = new LinearLayout.LayoutParams(dp(104), dp(34));
        rail.addView(backBtn, bkLp);

        // Compact crimson-slash header
        LinearLayout titleRow = new LinearLayout(activity);
        titleRow.setOrientation(LinearLayout.HORIZONTAL);
        titleRow.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams trLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(22));
        trLp.topMargin = dp(4);

        View redTick = new View(activity);
        redTick.setBackgroundColor(P5Theme.P5_RED);
        LinearLayout.LayoutParams rtLp = new LinearLayout.LayoutParams(dp(5), dp(16));
        rtLp.rightMargin = dp(6);
        titleRow.addView(redTick, rtLp);

        TextView title = new TextView(activity);
        title.setText(t("LOGROS", "ACHIEVEMENTS"));
        title.setTypeface(P5Theme.posterDisplay());
        title.setTextSize(19f);
        title.setTextColor(P5Theme.PAPER_WHITE);
        title.setSingleLine(true);
        titleRow.addView(title);
        rail.addView(titleRow, trLp);

        // 3 P5 slanted category tabs (matching Launcher's NavTabView aesthetic)
        final String[] catLabels = {t("TROFEOS", "TROPHIES"), t("GUARIDA", "THIEVES DEN"), t("TODOS", "ALL")};
        for (int i = 0; i < 3; i++) {
            final int c = i;
            P5Views.NavTabView tab = new P5Views.NavTabView(activity, catLabels[i], "0/0");
            tab.setOnClickListener(new OnClickListener() {
                @Override
                public void onClick(View v) {
                    P5Feedback.click(activity);
                    activeCat = c;
                    refreshUi(true);
                }
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(38));
            lp.topMargin = (i == 0) ? dp(4) : dp(2);
            rail.addView(tab, lp);
            catTabs[i] = tab;
        }

        // Single clean tab-specific slanted progress slab
        progressSlab = new P5Views.P5ProgressSlabView(activity);
        LinearLayout.LayoutParams psLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(60));
        psLp.topMargin = dp(6);
        psLp.rightMargin = dp(6);
        rail.addView(progressSlab, psLp);

        // Flex spacer anchors footer controls at bottom
        View spacer = new View(activity);
        rail.addView(spacer, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        // Footer: [SYNC DATA | TEST | GEAR] (Story Spoilers lives inside the Gear / START Settings modal)
        LinearLayout footRow = new LinearLayout(activity);
        footRow.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams frLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(30));
        frLp.topMargin = dp(4);
        frLp.rightMargin = dp(6);

        syncBtn = new P5Views.SlashButton(activity, t("DATOS", "SYNC DATA"), false, 30);
        syncBtn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.confirm(activity);
                startNspSync(true);
            }
        });
        LinearLayout.LayoutParams syLp = new LinearLayout.LayoutParams(0, dp(30), 1f);
        syLp.rightMargin = dp(4);
        footRow.addView(syncBtn, syLp);

        P5Views.SlashButton testBtn = new P5Views.SlashButton(activity, t("PROBAR", "TEST"), false, 30);
        testBtn.setSuppressClickSfx(true);
        testBtn.setSoundEffectsEnabled(false);
        testBtn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                showToastPreview();
            }
        });
        LinearLayout.LayoutParams tsLp = new LinearLayout.LayoutParams(0, dp(30), 0.85f);
        tsLp.rightMargin = dp(4);
        footRow.addView(testBtn, tsLp);

        P5Views.SlantedGearButton gearBtn = new P5Views.SlantedGearButton(activity);
        gearBtn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.click(activity);
                openPopupSettingsModal();
            }
        });
        footRow.addView(gearBtn, new LinearLayout.LayoutParams(dp(32), dp(30)));

        rail.addView(footRow, frLp);
        return rail;
    }

    private LinearLayout buildRightStage() {
        LinearLayout stage = new LinearLayout(activity);
        stage.setOrientation(LinearLayout.VERTICAL);
        stage.setPadding(dp(12), dp(8), dp(12), dp(4));

        // 1. Fixed-layout top command bar (40dp tall - zero horizontal shifting)
        LinearLayout topBar = new LinearLayout(activity);
        topBar.setOrientation(LinearLayout.HORIZONTAL);
        topBar.setGravity(Gravity.CENTER_VERTICAL);

        String[] filterLabels = {
            t("TODOS", "ALL"),
            t("LOGR.", "EARNED"),
            t("FALTA", "LOCKED")
        };
        filterSeg = new P5Views.SegmentedControl(activity, filterLabels, activeStatus, false,
                new P5Views.SegmentedControl.OnPickListener() {
                    @Override
                    public void onPick(int index) {
                        activeStatus = index;
                        refreshUi(true);
                    }
                });
        topBar.addView(filterSeg, new LinearLayout.LayoutParams(dp(210), dp(34)));

        View spacer = new View(activity);
        topBar.addView(spacer, new LinearLayout.LayoutParams(0, 1, 1f));

        sortBtn = new P5Views.SlantedSortButton(activity, sortShortLabel(activeSort));
        sortBtn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.click(activity);
                openSortPicker();
            }
        });
        LinearLayout.LayoutParams sbLp = new LinearLayout.LayoutParams(dp(124), dp(34));
        sbLp.rightMargin = dp(6);
        topBar.addView(sortBtn, sbLp);

        searchBtn = new P5Views.SlantedSearchButton(activity);
        searchBtn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.click(activity);
                setSearchOpen(!searchOpen);
            }
        });
        topBar.addView(searchBtn, new LinearLayout.LayoutParams(dp(40), dp(34)));

        stage.addView(topBar, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(40)));

        // 2. Expandable inline slanted search bar (no full-screen extract-UI backdrop)
        searchBar = new SlantedBannerLayout(activity, 6f, 4f);
        searchBar.setColors(Color.rgb(20, 20, 27), P5Theme.P5_RED, P5Theme.P5_RED);
        searchBar.setOrientation(LinearLayout.HORIZONTAL);
        searchBar.setGravity(Gravity.CENTER_VERTICAL);
        searchBar.setPadding(dp(14), dp(2), dp(8), dp(2));
        searchBar.setVisibility(View.GONE);
        LinearLayout.LayoutParams sbrLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(36));
        sbrLp.topMargin = dp(4);

        searchInput = new EditText(activity);
        searchInput.setHint(t("Buscar logro o premio...", "Search trophy or award..."));
        searchInput.setHintTextColor(Color.rgb(128, 128, 142));
        searchInput.setTextColor(P5Theme.PAPER_WHITE);
        searchInput.setTextSize(12.5f);
        searchInput.setTypeface(P5Theme.bodyRegular());
        searchInput.setBackground(null);
        searchInput.setSingleLine(true);
        searchInput.setImeOptions(EditorInfo.IME_ACTION_SEARCH
                | EditorInfo.IME_FLAG_NO_EXTRACT_UI
                | EditorInfo.IME_FLAG_NO_FULLSCREEN);
        searchInput.setPadding(dp(2), dp(2), dp(6), dp(2));
        searchInput.setOnEditorActionListener(new TextView.OnEditorActionListener() {
            @Override
            public boolean onEditorAction(TextView v, int actionId, KeyEvent event) {
                if (actionId == EditorInfo.IME_ACTION_SEARCH
                        || actionId == EditorInfo.IME_ACTION_DONE) {
                    hideSoftKeyboard();
                    return true;
                }
                return false;
            }
        });
        searchInput.addTextChangedListener(new TextWatcher() {
            @Override public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            @Override public void onTextChanged(CharSequence s, int start, int before, int count) {}
            @Override
            public void afterTextChanged(Editable s) {
                searchQuery = s != null ? s.toString().trim().toLowerCase(Locale.ROOT) : "";
                refreshListOnly(true);
            }
        });
        searchBar.addView(searchInput, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        P5Views.SlashButton clearBtn = new P5Views.SlashButton(activity, "X", false, 26);
        clearBtn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.cancel(activity);
                searchInput.setText("");
                setSearchOpen(false);
            }
        });
        searchBar.addView(clearBtn, new LinearLayout.LayoutParams(dp(42), dp(26)));
        stage.addView(searchBar, sbrLp);

        // 3. Thieves Den horizontal sub-tab strip (shown ONLY when activeCat == CAT_THIEVES_DEN)
        String[] tdLabels = {
            t("TODOS", "ALL"),
            t("VIDA", "DAILY"),
            t("CONF.", "CONFIDANT"),
            t("COMBATE", "BATTLE"),
            t("PALACIO", "PALACE")
        };
        tdSubBar = new P5Views.SubTabBar(activity, tdLabels, 0, new P5Views.SubTabBar.OnSubTabListener() {
            @Override
            public void onPick(int index) {
                activeTdCat = tdCatFromIndex(index);
                refreshUi(true);
            }
        });
        tdSubBar.setVisibility(View.GONE);
        LinearLayout.LayoutParams tdLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, dp(32));
        tdLp.topMargin = dp(4);
        stage.addView(tdSubBar, tdLp);

        // 4. Always-visible top Pinned Target strip (never buried by Thieves Den sub-tabs)
        pinnedStrip = new P5Views.P5PinnedStripView(activity);
        pinnedStrip.setVisibility(View.GONE);
        pinnedStrip.setOnStripActionListener(new Runnable() {
            @Override
            public void run() {
                AchievementsData.PinnedSummary ps = data.findPinnedSummary(activity);
                if (ps == null) return;
                P5Feedback.click(activity);
                if (ps.trophy != null) showDetailModal(new Entry(ps.trophy, ps.trophy.id));
                else if (ps.award != null) showDetailModal(new Entry(ps.award, ps.award.id));
            }
        }, new Runnable() {
            @Override
            public void run() {
                P5Feedback.cancel(activity);
                AchievementsData.setPinnedKey(activity, "");
                refreshUi();
            }
        });
        LinearLayout.LayoutParams pnLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(38));
        pnLp.topMargin = dp(4);
        stage.addView(pinnedStrip, pnLp);

        // 5. Prominent sharp slanted "LOAD A SAVE TO SYNC" notice card
        syncBanner = new SlantedBannerLayout(activity, 7f, 6f);
        syncBanner.setColors(Color.argb(244, 34, 14, 18), P5Theme.P5_RED, P5Theme.ACID_YELLOW);
        syncBanner.setOrientation(LinearLayout.VERTICAL);
        syncBanner.setPadding(dp(16), dp(6), dp(14), dp(7));
        syncBanner.setVisibility(View.GONE);
        LinearLayout.LayoutParams bnLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        bnLp.topMargin = dp(5);

        syncBannerTitle = new TextView(activity);
        syncBannerTitle.setTypeface(P5Theme.displayBold());
        syncBannerTitle.setTextSize(11.5f);
        syncBannerTitle.setTextColor(P5Theme.ACID_YELLOW);
        syncBanner.addView(syncBannerTitle);

        syncBannerBody = new TextView(activity);
        syncBannerBody.setTypeface(P5Theme.bodyRegular());
        syncBannerBody.setTextSize(10.5f);
        syncBannerBody.setTextColor(P5Theme.PAPER_WHITE);
        LinearLayout.LayoutParams bbLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        bbLp.topMargin = dp(1);
        syncBanner.addView(syncBannerBody, bbLp);
        stage.addView(syncBanner, bnLp);

        // 6. Recycled ListView + Empty State
        FrameLayout listHost = new FrameLayout(activity);
        LinearLayout.LayoutParams lhLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f);
        lhLp.topMargin = dp(5);

        listView = new ListView(activity);
        listView.setDivider(null);
        listView.setDividerHeight(0);
        listView.setCacheColorHint(Color.TRANSPARENT);
        listView.setSelector(new ColorDrawable(Color.TRANSPARENT));
        listView.setOverScrollMode(View.OVER_SCROLL_NEVER);
        listView.setVerticalFadingEdgeEnabled(true);
        listView.setFadingEdgeLength(dp(10));
        listView.setPadding(0, dp(2), 0, dp(10));
        listView.setClipToPadding(false);
        listView.setAdapter(adapter);
        listHost.addView(listView, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        emptyText = new TextView(activity);
        emptyText.setTypeface(P5Theme.condensedBold());
        emptyText.setTextSize(14f);
        emptyText.setTextColor(P5Theme.MUTED_TEXT);
        emptyText.setGravity(Gravity.CENTER);
        emptyText.setPadding(dp(16), dp(24), dp(16), dp(24));
        emptyText.setVisibility(View.GONE);
        listHost.addView(emptyText, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        stage.addView(listHost, lhLp);

        hintBar = new P5Views.ControllerHintBar(activity);
        hintBar.setVisibility(controllerMode ? View.VISIBLE : View.GONE);
        LinearLayout.LayoutParams hbLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(30));
        hbLp.topMargin = dp(4);
        stage.addView(hintBar, hbLp);
        return stage;
    }

    private int tdCatFromIndex(int idx) {
        switch (idx) {
            case 1: return TD_DAILY;
            case 2: return TD_CONFIDANTS;
            case 3: return TD_BATTLE;
            case 4: return TD_PALACE;
            default: return TD_ALL;
        }
    }

    private int tdIndexFromCat(int cat) {
        switch (cat) {
            case TD_DAILY: return 1;
            case TD_CONFIDANTS: return 2;
            case TD_BATTLE: return 3;
            case TD_PALACE: return 4;
            default: return 0;
        }
    }

    private String sortShortLabel(int sort) {
        switch (sort) {
            case SORT_RECENT:      return t("REC.", "RECENT");
            case SORT_CLOSEST:     return t("CERC.", "CLOSEST");
            case SORT_TIER_REWARD: return t("NIVEL / P", "TIER / P");
            default:               return t("BASE", "ORDER");
        }
    }

    private void applyPreviewLayout() {
        String pos = host.getToastPos();
        previewToast.setScaleMode(host.getToastSize());
        LayoutParams lp = (LayoutParams) previewToast.getLayoutParams();
        lp.leftMargin = 0;
        lp.rightMargin = 0;
        lp.topMargin = 0;
        lp.bottomMargin = 0;
        if ("tl".equals(pos)) {
            lp.gravity = Gravity.TOP | Gravity.START;
            lp.topMargin = topSafeInset + dp(10);
            lp.leftMargin = leftSafeInset + dp(14);
            previewFromBottom = false;
        } else if ("tr".equals(pos)) {
            lp.gravity = Gravity.TOP | Gravity.END;
            lp.topMargin = topSafeInset + dp(10);
            lp.rightMargin = rightSafeInset + dp(14);
            previewFromBottom = false;
        } else if ("bc".equals(pos)) {
            lp.gravity = Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL;
            lp.bottomMargin = botSafeInset + dp(12);
            previewFromBottom = true;
        } else {
            lp.gravity = Gravity.TOP | Gravity.CENTER_HORIZONTAL;
            lp.topMargin = topSafeInset + dp(10);
            previewFromBottom = false;
        }
        previewToast.setLayoutParams(lp);
    }

    private void showToastPreview() {
        ui.removeCallbacks(hidePreviewTask);
        applyPreviewLayout();
        boolean playSfx = host.isToastSfxEnabled();
        P5Feedback.setAchievementVolume(host.getToastVolume());
        int step = previewStep;
        previewStep = (previewStep + 1) % 2;

        if (step == 0) {
            previewToast.setContent(
                    t("TROFEO DE ORO", "GOLD TROPHY"),
                    t("Viaje completado", "Journey Completed"),
                    "GOLD",
                    P5Theme.ACID_YELLOW,
                    false,
                    AchievementsData.EMBLEM_CROWN,
                    null);
            P5Feedback.achievementUnlock(activity, P5Feedback.ACH_TROPHY, playSfx);
        } else {
            String awTitle = t("Trabajo en equipo ejemplar", "Exemplary Teamwork");
            String awSub = "+35 P-MEDALS";
            Bitmap awBmp = null;
            for (AchievementsData.AwardItem aw : data.awards) {
                Bitmap b = getCachedIcon(aw.iconFile);
                if (b != null && !b.isRecycled()) {
                    awTitle = aw.name;
                    awSub = aw.pMedals > 0 ? ("+" + aw.pMedals + " P-MEDALS") : "THIEVES DEN";
                    awBmp = b;
                    break;
                }
            }
            previewToast.setContent(
                    t("PREMIO DE GUARIDA", "THIEVES DEN AWARD"),
                    awTitle,
                    awSub,
                    P5Theme.P5_RED,
                    true,
                    AchievementsData.EMBLEM_STAR,
                    awBmp);
            P5Feedback.achievementUnlock(activity, P5Feedback.ACH_THIEVES_DEN, playSfx);
        }

        float off = previewFromBottom ? dp(84) : -dp(84);
        previewToast.setVisibility(View.VISIBLE);
        previewToast.setTranslationY(off);
        previewToast.setAlpha(0f);
        previewToast.animate()
                .translationY(0f)
                .alpha(1f)
                .setDuration(260L)
                .setInterpolator(new DecelerateInterpolator(2.2f))
                .start();
        ui.postDelayed(hidePreviewTask, 3200L);
    }

    private void hideToastPreview() {
        if (previewToast.getVisibility() != View.VISIBLE) return;
        float off = previewFromBottom ? dp(84) : -dp(84);
        previewToast.animate()
                .translationY(off)
                .alpha(0f)
                .setDuration(240L)
                .setInterpolator(new AccelerateInterpolator(2f))
                .withEndAction(new Runnable() {
                    @Override
                    public void run() {
                        previewToast.setVisibility(View.GONE);
                    }
                }).start();
    }

    private void hideSoftKeyboard() {
        InputMethodManager imm = (InputMethodManager) activity.getSystemService(Context.INPUT_METHOD_SERVICE);
        if (imm != null && searchInput != null) {
            imm.hideSoftInputFromWindow(searchInput.getWindowToken(), 0);
        }
    }

    private void setSearchOpen(boolean open) {
        searchOpen = open;
        searchBar.setVisibility(open ? View.VISIBLE : View.GONE);
        searchBtn.setActive(open);
        InputMethodManager imm = (InputMethodManager) activity.getSystemService(Context.INPUT_METHOD_SERVICE);
        if (open) {
            searchInput.requestFocus();
            if (imm != null) imm.showSoftInput(searchInput, InputMethodManager.SHOW_IMPLICIT);
        } else {
            hideSoftKeyboard();
            if (!searchQuery.isEmpty()) {
                searchInput.setText("");
                searchQuery = "";
                refreshListOnly(true);
            }
        }
    }

    private void openSortPicker() {
        String[] labels = {
            t("Orden predeterminado", "Default Order"),
            t("Desbloqueados recientemente", "Recently Unlocked"),
            t("Mas cerca de completar", "Closest to Unlock"),
            t("Nivel / Medallas P", "Tier / P-Medals")
        };
        P5Views.showPickerDialog(activity, t("Ordenar por", "Sort By"), labels, activeSort,
                new P5Views.OnModalPick() {
                    @Override
                    public void onPick(int index) {
                        activeSort = index;
                        refreshUi(true);
                    }
                });
    }

    private void resetStickState() {
        ui.removeCallbacks(achStickRepeatTask);
        achStickDirX = 0;
        achStickDirY = 0;
        achLtDown = false;
        achRtDown = false;
    }

    private void ensureControllerMode() {
        if (!controllerMode) {
            setControllerMode(true);
            host.onControllerModeChanged(true);
        }
    }

    void setControllerMode(boolean active) {
        this.controllerMode = active;
        if (hintBar != null) {
            hintBar.setVisibility(active ? View.VISIBLE : View.GONE);
            if (active) updateControllerHints();
        }
        adapter.notifyDataSetChanged();
    }

    private void updateControllerHints() {
        if (hintBar == null) return;
        String[] lk = activeCat == CAT_THIEVES_DEN
                ? new String[] {"A", "X", "Y"}
                : new String[] {"A", "X"};
        String[] ll = activeCat == CAT_THIEVES_DEN
                ? new String[] {t("VER", "OPEN"), t("ORDEN", "SORT"), t("SUBPEST.", "SUB-TAB")}
                : new String[] {t("VER", "OPEN"), t("ORDEN", "SORT")};
        String[] rk = {"LB/RB", "LT/RT", "START", "B"};
        String[] rl = {
            t("CAT.", "CAT"),
            t("FILTRO", "FILTER"),
            t("AJUSTES", "SETTINGS"),
            t("VOLVER", "BACK")
        };
        hintBar.setSplitHints(lk, ll, rk, rl);
    }

    private void moveFocus(int dx, int dy) {
        int total = adapter.getSelectableCount();
        if (total <= 0) return;
        int cur = adapter.getFocusedIndex();
        int next = cur;
        boolean hasPlat = adapter.hasPlat();

        if (hasPlat && cur == 0) {
            if (dy > 0 && adapter.getGridItemCount() > 0) next = 1;
        } else {
            int offset = hasPlat ? 1 : 0;
            int g = cur - offset;
            int col = g % 2;
            int row = g / 2;
            if (dy < 0) {
                if (row == 0) {
                    next = hasPlat ? 0 : cur;
                } else {
                    next = offset + (row - 1) * 2 + col;
                }
            } else if (dy > 0) {
                int cand = offset + (row + 1) * 2 + col;
                int rowStart = offset + (row + 1) * 2;
                if (cand < total) next = cand;
                else if (rowStart < total) next = total - 1;
            } else if (dx < 0) {
                if (col == 1) next = cur - 1;
            } else if (dx > 0) {
                if (col == 0 && cur + 1 < total) next = cur + 1;
            }
        }

        if (next != cur) {
            P5Feedback.tick(activity);
            adapter.setFocusedIndex(next);
            ensureRowVisible(adapter.listRowForSelectable(next));
        }
    }

    private void ensureRowVisible(int listRow) {
        if (listView == null) return;
        int first = listView.getFirstVisiblePosition();
        int last = listView.getLastVisiblePosition();
        if (listRow < first || listRow > last) {
            listView.smoothScrollToPositionFromTop(listRow, Math.max(0, listView.getHeight() / 3), 140);
        } else if (listRow == first) {
            View child = listView.getChildAt(0);
            if (child != null && child.getTop() < listView.getPaddingTop()) {
                listView.smoothScrollToPositionFromTop(listRow, dp(4), 140);
            }
        } else if (listRow == last) {
            View child = listView.getChildAt(listView.getChildCount() - 1);
            if (child != null && child.getBottom() > listView.getHeight() - listView.getPaddingBottom()) {
                listView.smoothScrollToPositionFromTop(listRow, Math.max(0, listView.getHeight() - child.getHeight() - dp(12)), 140);
            }
        }
    }

    private void fireFilterTrigger(int dir) {
        long now = android.os.SystemClock.uptimeMillis();
        if (now - achLastTriggerMs < 180L) return;
        achLastTriggerMs = now;
        P5Feedback.click(activity);
        activeStatus = (activeStatus + (dir > 0 ? 1 : 2)) % 3;
        filterSeg.setSelectedIndex(activeStatus);
        refreshUi(true);
    }

    void open() {
        resetStickState();
        setVisibility(View.VISIBLE);
        controllerMode = P5Views.isControllerModeActive();
        if (hintBar != null) {
            hintBar.setVisibility(controllerMode ? View.VISIBLE : View.GONE);
            if (controllerMode) updateControllerHints();
        }
        WindowInsets rootInsets = getRootWindowInsets();
        if (rootInsets != null) applyCutoutInsets(rootInsets);
        requestApplyInsets();
        setAlpha(0f);
        animate().alpha(1f).setDuration(140L).start();
        showSpoilers = AchievementsData.getShowSpoilers(activity);
        reloadData(true);
        String wantLang = AchievementsData.currentLangCode();
        if (!autoSyncTried && data.needsExtraction(wantLang) && host.getGameUri() != null
                && host.getKeysFile("prod.keys").length() > 0 && host.hasStorageAccess()) {
            autoSyncTried = true;
            startNspSync(false);
        }
    }

    void close() {
        resetStickState();
        ui.removeCallbacks(hidePreviewTask);
        previewToast.setVisibility(View.GONE);
        if (activeDetailDialog != null && activeDetailDialog.isShowing()) {
            activeDetailDialog.dismiss();
            activeDetailDialog = null;
        }
        if (searchOpen) setSearchOpen(false);
        setVisibility(View.GONE);
    }

    void reloadData() {
        reloadData(false);
    }

    private void reloadData(boolean resetScroll) {
        data = AchievementsData.load();
        host.onAchievementsUpdated(data.totalUnlocked(), data.totalCount());
        preloadIconsAsync();
        refreshUi(resetScroll);
    }

    void resetMemoryStateAndReload() {
        revealedSpoilers.clear();
        showSpoilers = AchievementsData.getShowSpoilers(activity);
        if (listView != null) listView.setAdapter(null);
        clearIconCache();
        if (listView != null) listView.setAdapter(adapter);
        reloadData(true);
    }

    boolean handleGenericMotionEvent(MotionEvent event) {
        if ((event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                || (event.getSource() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD) {
            if (activeDetailDialog != null && activeDetailDialog.isShowing()) {
                return true;
            }
            float hatX = event.getAxisValue(MotionEvent.AXIS_HAT_X);
            float hatY = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
            float lx = event.getAxisValue(MotionEvent.AXIS_X);
            float ly = event.getAxisValue(MotionEvent.AXIS_Y);
            float x = Math.abs(hatX) > 0.3f ? hatX : lx;
            float y = Math.abs(hatY) > 0.3f ? hatY : ly;

            int newY = (y > 0.55f) ? 1 : (y < -0.55f) ? -1 : (Math.abs(y) < 0.30f ? 0 : achStickDirY);
            int newX = (x > 0.55f) ? 1 : (x < -0.55f) ? -1 : (Math.abs(x) < 0.30f ? 0 : achStickDirX);

            if (newY != achStickDirY) {
                achStickDirY = newY;
                ui.removeCallbacks(achStickRepeatTask);
                if (achStickDirY != 0) {
                    ensureControllerMode();
                    moveFocus(0, achStickDirY);
                    ui.postDelayed(achStickRepeatTask, 320L);
                }
            }
            if (newX != achStickDirX) {
                achStickDirX = newX;
                if (achStickDirY == 0) {
                    ui.removeCallbacks(achStickRepeatTask);
                    if (achStickDirX != 0) {
                        ensureControllerMode();
                        moveFocus(achStickDirX, 0);
                        ui.postDelayed(achStickRepeatTask, 320L);
                    }
                }
            }

            float lt = Math.max(event.getAxisValue(MotionEvent.AXIS_LTRIGGER), event.getAxisValue(MotionEvent.AXIS_BRAKE));
            float rt = Math.max(event.getAxisValue(MotionEvent.AXIS_RTRIGGER), event.getAxisValue(MotionEvent.AXIS_GAS));
            if (lt > 0.55f && !achLtDown) {
                achLtDown = true;
                ensureControllerMode();
                fireFilterTrigger(-1);
            } else if (lt < 0.20f) {
                achLtDown = false;
            }
            if (rt > 0.55f && !achRtDown) {
                achRtDown = true;
                ensureControllerMode();
                fireFilterTrigger(1);
            } else if (rt < 0.20f) {
                achRtDown = false;
            }

            float rz = event.getAxisValue(MotionEvent.AXIS_RZ);
            if (Math.abs(rz) > 0.22f && listView != null) {
                ensureControllerMode();
                listView.scrollListBy(Math.round(rz * dp(18)));
            }
            return true;
        }
        return false;
    }

    boolean handleKeyEvent(KeyEvent event) {
        int k = event.getKeyCode();
        int action = event.getAction();
        boolean isBack = P5Views.isBackKey(k) || k == KeyEvent.KEYCODE_BACK;
        boolean isConfirm = P5Views.isConfirmKey(k);
        boolean allowRepeat = (k == KeyEvent.KEYCODE_DPAD_UP || k == KeyEvent.KEYCODE_DPAD_DOWN
                || k == KeyEvent.KEYCODE_DPAD_LEFT || k == KeyEvent.KEYCODE_DPAD_RIGHT);
        boolean handledKey = isBack || isConfirm || allowRepeat
                || k == KeyEvent.KEYCODE_BUTTON_L1 || k == KeyEvent.KEYCODE_BUTTON_R1
                || k == KeyEvent.KEYCODE_BUTTON_L2 || k == KeyEvent.KEYCODE_BUTTON_R2
                || k == KeyEvent.KEYCODE_BUTTON_X || k == KeyEvent.KEYCODE_BUTTON_Y
                || k == KeyEvent.KEYCODE_BUTTON_START || k == KeyEvent.KEYCODE_BUTTON_SELECT;
        if (!handledKey) return false;
        // When search is open, let typing/Backspace/Enter pass straight through to EditText
        if (searchOpen
                && !isBack
                && k != KeyEvent.KEYCODE_ESCAPE
                && k != KeyEvent.KEYCODE_BUTTON_L1
                && k != KeyEvent.KEYCODE_BUTTON_R1
                && k != KeyEvent.KEYCODE_BUTTON_L2
                && k != KeyEvent.KEYCODE_BUTTON_R2
                && !allowRepeat) {
            return false;
        }
        if (action == KeyEvent.ACTION_UP) {
            if (k == KeyEvent.KEYCODE_BUTTON_L2) achLtDown = false;
            if (k == KeyEvent.KEYCODE_BUTTON_R2) achRtDown = false;
            return true;
        }
        if (action != KeyEvent.ACTION_DOWN) return false;
        if (!allowRepeat && event.getRepeatCount() > 0) return true;

        boolean isGamepadKey = (k == KeyEvent.KEYCODE_BUTTON_L1 || k == KeyEvent.KEYCODE_BUTTON_R1
                || k == KeyEvent.KEYCODE_BUTTON_L2 || k == KeyEvent.KEYCODE_BUTTON_R2
                || k == KeyEvent.KEYCODE_BUTTON_A || k == KeyEvent.KEYCODE_BUTTON_B
                || k == KeyEvent.KEYCODE_BUTTON_X || k == KeyEvent.KEYCODE_BUTTON_Y
                || k == KeyEvent.KEYCODE_BUTTON_START || k == KeyEvent.KEYCODE_BUTTON_SELECT
                || allowRepeat);
        if (isGamepadKey) ensureControllerMode();

        if (isBack) {
            if (activeDetailDialog != null && activeDetailDialog.isShowing()) {
                activeDetailDialog.dismiss();
                activeDetailDialog = null;
                return true;
            }
            if (searchOpen) {
                setSearchOpen(false);
                return true;
            }
            P5Feedback.cancel(activity);
            host.onAchievementsClosed();
            return true;
        }
        if (k == KeyEvent.KEYCODE_BUTTON_L1) {
            P5Feedback.click(activity);
            activeCat = (activeCat + 2) % 3;
            refreshUi(true);
            return true;
        }
        if (k == KeyEvent.KEYCODE_BUTTON_R1) {
            P5Feedback.click(activity);
            activeCat = (activeCat + 1) % 3;
            refreshUi(true);
            return true;
        }
        if (k == KeyEvent.KEYCODE_BUTTON_L2) {
            if (!achLtDown) {
                achLtDown = true;
                fireFilterTrigger(-1);
            }
            return true;
        }
        if (k == KeyEvent.KEYCODE_BUTTON_R2) {
            if (!achRtDown) {
                achRtDown = true;
                fireFilterTrigger(1);
            }
            return true;
        }
        if (k == KeyEvent.KEYCODE_DPAD_UP) {
            moveFocus(0, -1);
            return true;
        }
        if (k == KeyEvent.KEYCODE_DPAD_DOWN) {
            moveFocus(0, 1);
            return true;
        }
        if (k == KeyEvent.KEYCODE_DPAD_LEFT) {
            moveFocus(-1, 0);
            return true;
        }
        if (k == KeyEvent.KEYCODE_DPAD_RIGHT) {
            moveFocus(1, 0);
            return true;
        }
        if (P5Views.isConfirmKey(k)) {
            Entry focused = adapter.getFocusedEntry();
            if (focused != null) {
                P5Feedback.confirm(activity);
                showDetailModal(focused);
            }
            return true;
        }
        if (k == KeyEvent.KEYCODE_BUTTON_X) {
            P5Feedback.click(activity);
            activeSort = (activeSort + 1) % 4;
            refreshUi(true);
            return true;
        }
        if (k == KeyEvent.KEYCODE_BUTTON_Y) {
            if (activeCat == CAT_THIEVES_DEN) {
                P5Feedback.click(activity);
                activeTdCat = (activeTdCat >= TD_PALACE) ? TD_ALL : activeTdCat + 1;
                refreshUi(true);
            }
            return true;
        }
        if (k == KeyEvent.KEYCODE_BUTTON_START) {
            P5Feedback.click(activity);
            openPopupSettingsModal();
            return true;
        }
        if (k == KeyEvent.KEYCODE_BUTTON_SELECT) {
            showToastPreview();
            return true;
        }
        return false;
    }

    private void startNspSync(final boolean manual) {
        if (syncing) return;
        if (!host.hasStorageAccess()) {
            host.requestStorageAccess();
            return;
        }
        final Uri uri = host.getGameUri();
        final File keys = host.getKeysFile("prod.keys");
        if (uri == null || keys.length() <= 0) {
            if (manual) {
                Toast.makeText(activity,
                        t("Elige el archivo del juego y prod.keys primero en Archivos.",
                                "Pick your game file and prod.keys first in Files."),
                        Toast.LENGTH_LONG).show();
            }
            return;
        }
        syncing = true;
        syncBtn.setEnabled(false);
        syncBtn.setAlpha(0.55f);
        syncBanner.setVisibility(View.VISIBLE);
        syncBannerTitle.setText(t("SINCRONIZANDO DATOS...", "SYNCING GAME DATA..."));
        syncBannerBody.setText(t("Cargando nombres e iconos de Thieves Den desde tu archivo del juego...",
                "Loading Thieves Den award names and icons from your game file..."));

        final String nspName = host.getGameName();
        final File tkeys = host.getKeysFile("title.keys");
        final String lang = AchievementsData.currentLangCode();
        new Thread(new Runnable() {
            @Override
            public void run() {
                final String err = AchievementsData.extractFromNsp(activity, uri, nspName, keys, tkeys, lang);
                ui.post(new Runnable() {
                    @Override
                    public void run() {
                        syncing = false;
                        syncBtn.setEnabled(true);
                        syncBtn.setAlpha(1f);
                        // Detach adapter before recycling old bitmaps so no frame draws a recycled bitmap
                        listView.setAdapter(null);
                        clearIconCache();
                        listView.setAdapter(adapter);
                        if (err != null) {
                            syncBanner.setVisibility(View.VISIBLE);
                            syncBannerTitle.setText(t("ERROR AL SINCRONIZAR", "SYNC ERROR"));
                            syncBannerBody.setText(err);
                        } else {
                            Toast.makeText(activity,
                                    t("Premios e iconos actualizados.", "Awards and icons synced."),
                                    Toast.LENGTH_SHORT).show();
                        }
                        reloadData();
                    }
                });
            }
        }, "ach-extract").start();
    }

    private void clearIconCache() {
        List<Bitmap> toRecycle = new ArrayList<>(iconCache.values());
        iconCache.clear();
        for (Bitmap b : toRecycle) {
            if (b != null && !b.isRecycled()) b.recycle();
        }
    }

    private Bitmap getCachedIcon(File f) {
        if (f == null) return null;
        return iconCache.get(f.getAbsolutePath());
    }

    private void preloadIconsAsync() {
        final List<File> missing = new ArrayList<>();
        for (AchievementsData.AwardItem aw : data.awards) {
            if (aw.iconFile != null && !iconCache.containsKey(aw.iconFile.getAbsolutePath())) {
                missing.add(aw.iconFile);
            }
        }
        if (missing.isEmpty() || !iconsLoading.compareAndSet(false, true)) return;

        Thread t = new Thread(new Runnable() {
            @Override
            public void run() {
                boolean loadedAny = false;
                try {
                    for (File f : missing) {
                        String key = f.getAbsolutePath();
                        if (iconCache.containsKey(key)) continue;
                        Bitmap b = AchievementsData.decodeIcon(f);
                        if (b != null) {
                            iconCache.put(key, b);
                            loadedAny = true;
                        }
                    }
                } finally {
                    iconsLoading.set(false);
                }
                if (loadedAny) {
                    ui.post(new Runnable() {
                        @Override
                        public void run() {
                            adapter.notifyDataSetChanged();
                        }
                    });
                }
            }
        }, "ach-icons");
        t.setDaemon(true);
        t.start();
    }

    private void refreshUi() {
        refreshUi(false);
    }

    private void refreshUi(boolean resetScroll) {
        cachedPinnedKey = AchievementsData.getPinnedKey(activity);

        // 1. Update left rail NavTabView counts + active highlights
        int tUnl = data.trophiesUnlocked();
        int aUnl = data.awardsUnlocked();
        int aTot = data.awardsTotal();
        int allUnl = data.totalUnlocked();
        int allTot = data.totalCount();

        catTabs[CAT_TROPHIES].setSubTag(tUnl + "/" + AchievementsData.TROPHY_COUNT);
        catTabs[CAT_THIEVES_DEN].setSubTag(aUnl + "/" + aTot);
        catTabs[CAT_ALL].setSubTag(allUnl + "/" + allTot);
        for (int i = 0; i < 3; i++) {
            catTabs[i].setActive(activeCat == i, true);
        }

        // 2. Update single tab-specific slanted progress slab
        if (activeCat == CAT_TROPHIES) {
            int tot = AchievementsData.TROPHY_COUNT;
            int pct = Math.round(100f * tUnl / tot);
            progressSlab.setProgress(tUnl + " / " + tot, (float) tUnl / tot,
                    pct + "%", Color.rgb(124, 232, 255));
        } else if (activeCat == CAT_THIEVES_DEN) {
            float frac = aTot > 0 ? (float) aUnl / aTot : 0f;
            String meta = data.hasAwardsMeta
                    ? String.format(Locale.US, "%d / %d P", data.totalPMedalsEarned(), data.totalPMedalsPossible())
                    : t("SIN DATOS", "NOT SYNCED");
            progressSlab.setProgress(aUnl + " / " + aTot, frac, meta, P5Theme.P5_RED);
        } else {
            float frac = allTot > 0 ? (float) allUnl / allTot : 0f;
            int pct = allTot > 0 ? Math.round(100f * allUnl / allTot) : 0;
            progressSlab.setProgress(allUnl + " / " + allTot, frac, pct + "%", P5Theme.P5_RED);
        }

        // 3. Footer buttons
        syncBtn.setWarningStyle(!data.hasAwardsMeta);

        // 4. Right-stage fixed controls
        filterSeg.setSelectedIndex(activeStatus);
        sortBtn.setLabel(sortShortLabel(activeSort));
        tdSubBar.setVisibility(activeCat == CAT_THIEVES_DEN ? View.VISIBLE : View.GONE);
        tdSubBar.setSelected(tdIndexFromCat(activeTdCat));

        // 5. Always-visible top Pinned Target strip across ALL tabs
        AchievementsData.PinnedSummary pin = data.findPinnedSummary(activity);
        if (pin != null) {
            pinnedStrip.setVisibility(View.VISIBLE);
            String pinTitle = (pin.trophy != null && isMaskedSpoiler(pin.trophy))
                    ? t("Trofeo oculto de historia", "Hidden Story Trophy")
                    : pin.title;
            pinnedStrip.setPinned(pinTitle, pin.progressText, pin.frac, pin.done);
        } else {
            pinnedStrip.setVisibility(View.GONE);
        }

        // 6. Prominent "LOAD A SAVE TO SYNC" notice card
        if (!syncing) {
            if (!AchievementsData.progressFile().canRead()) {
                syncBanner.setVisibility(View.VISIBLE);
                syncBannerTitle.setText(t("CARGA UNA PARTIDA PARA SINCRONIZAR", "LOAD A SAVE TO SYNC"));
                syncBannerBody.setText(t(
                        "Abre el juego y carga tu guardado una vez (no solo la pantalla de titulo) para sincronizar trofeos y Thieves Den.",
                        "Open the game and load your save data once (not just the title screen) to sync your earned Trophies and Thieves Den progress."));
            } else if (!data.hasAwardsMeta && (activeCat == CAT_THIEVES_DEN || activeCat == CAT_ALL)) {
                syncBanner.setVisibility(View.VISIBLE);
                syncBannerTitle.setText(t("SINCRONIZA LOS DATOS DEL JUEGO", "SYNC GAME DATA"));
                syncBannerBody.setText(t(
                        "Pulsa DATOS a la izquierda para cargar los nombres e iconos de Thieves Den desde tu archivo del juego.",
                        "Tap SYNC DATA on the left to load Thieves Den award names and icons from your game file."));
            } else {
                syncBanner.setVisibility(View.GONE);
            }
        }

        refreshListOnly(resetScroll);
        if (controllerMode) updateControllerHints();
    }

    private void refreshListOnly(boolean resetScroll) {
        cachedPinnedKey = AchievementsData.getPinnedKey(activity);
        Entry featuredPlat = null;
        List<Entry> entries = new ArrayList<>();
        int idx = 0;

        if (activeCat == CAT_TROPHIES || activeCat == CAT_ALL) {
            for (AchievementsData.TrophyItem tr : data.trophies) {
                Entry e = new Entry(tr, idx++);
                if (!matchesFilterAndSearch(e)) continue;
                if (activeCat == CAT_TROPHIES && tr.id == 0) {
                    featuredPlat = e;
                } else {
                    entries.add(e);
                }
            }
        }
        if (activeCat == CAT_THIEVES_DEN || activeCat == CAT_ALL) {
            for (AchievementsData.AwardItem aw : data.awards) {
                if (activeCat == CAT_THIEVES_DEN && activeTdCat != TD_ALL && aw.category != activeTdCat) continue;
                Entry e = new Entry(aw, idx++);
                if (!matchesFilterAndSearch(e)) continue;
                entries.add(e);
            }
        }

        Collections.sort(entries, new Comparator<Entry>() {
            @Override
            public int compare(Entry a, Entry b) {
                if (activeSort == SORT_RECENT) {
                    int cmp = Long.compare(b.unlockedAt(), a.unlockedAt());
                    if (cmp != 0) return cmp;
                    return a.order - b.order;
                }
                if (activeSort == SORT_CLOSEST) {
                    int ga = a.isUnlocked() ? 2 : (a.progressFrac() > 0f ? 0 : 1);
                    int gb = b.isUnlocked() ? 2 : (b.progressFrac() > 0f ? 0 : 1);
                    if (ga != gb) return ga - gb;
                    if (ga == 0) {
                        int cmp = Float.compare(b.progressFrac(), a.progressFrac());
                        if (cmp != 0) return cmp;
                    }
                    return a.order - b.order;
                }
                if (activeSort == SORT_TIER_REWARD) {
                    int cmp = Integer.compare(b.tierOrRewardRank(), a.tierOrRewardRank());
                    if (cmp != 0) return cmp;
                    return a.order - b.order;
                }
                return a.order - b.order;
            }
        });

        adapter.setData(featuredPlat, entries, resetScroll);
        if (entries.isEmpty() && featuredPlat == null) {
            emptyText.setVisibility(View.VISIBLE);
            if (activeCat == CAT_THIEVES_DEN && !data.hasAwardsMeta) {
                emptyText.setText(t("Aun no hay datos de Thieves Den. Pulsa DATOS.",
                        "No Thieves Den data loaded yet. Tap SYNC DATA."));
            } else if (!searchQuery.isEmpty()) {
                emptyText.setText(t("Sin resultados para \"" + searchQuery + "\".",
                        "No results for \"" + searchQuery + "\"."));
            } else {
                emptyText.setText(t("No hay logros en este filtro.", "No achievements match this filter."));
            }
        } else {
            emptyText.setVisibility(View.GONE);
            if (resetScroll) listView.setSelection(0);
        }
    }

    private boolean isMaskedSpoiler(AchievementsData.TrophyItem tr) {
        return tr != null && tr.isSpoiler && !tr.isUnlocked() && !showSpoilers && !revealedSpoilers.contains(tr.id);
    }

    private boolean matchesFilterAndSearch(Entry e) {
        if (activeStatus == STATUS_EARNED && !e.isUnlocked()) return false;
        if (activeStatus == STATUS_LOCKED && e.isUnlocked()) return false;
        if (!searchQuery.isEmpty()) {
            if (e.trophy != null) {
                if (isMaskedSpoiler(e.trophy)) return false;
                String tLow = e.trophy.title.toLowerCase(Locale.ROOT);
                String dLow = e.trophy.desc.toLowerCase(Locale.ROOT);
                return tLow.contains(searchQuery) || dLow.contains(searchQuery);
            } else {
                String nLow = e.award.name.toLowerCase(Locale.ROOT);
                String dLow = e.award.desc.toLowerCase(Locale.ROOT);
                return nLow.contains(searchQuery) || dLow.contains(searchQuery);
            }
        }
        return true;
    }

    private void showDetailModal(final Entry e) {
        final boolean isTrophy = e.isTrophy();
        final boolean unl = e.isUnlocked();
        final boolean masked = isTrophy && isMaskedSpoiler(e.trophy);
        final int accent = isTrophy ? tierAccent(e.trophy.tier) : P5Theme.P5_RED;
        final String pinKey = isTrophy ? e.trophy.pinKey() : e.award.pinKey();
        final boolean isPinned = pinKey.equals(AchievementsData.getPinnedKey(activity));

        final GamepadDialog dlg = new GamepadDialog(activity);
        dlg.requestWindowFeature(Window.FEATURE_NO_TITLE);
        P5Views.styleDialogWindow(dlg);
        activeDetailDialog = dlg;

        P5Views.DialogFrameLayout frame = new P5Views.DialogFrameLayout(activity);
        int screenW = activity.getResources().getDisplayMetrics().widthPixels;
        int w = Math.min(dp(470), screenW - dp(80));
        frame.setMinimumWidth(w);
        frame.setOrientation(LinearLayout.VERTICAL);

        LinearLayout header = new LinearLayout(activity);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);

        P5Views.TrophyIconView bigIcon = new P5Views.TrophyIconView(activity);
        bigIcon.setSharpMode(true);
        if (isTrophy) {
            bigIcon.setIcon(null, accent, unl, e.trophy.tier, e.trophy.emblemKind, masked);
        } else {
            bigIcon.setIcon(getCachedIcon(e.award.iconFile), accent, unl, -1, 0, false);
        }
        LinearLayout.LayoutParams biLp = new LinearLayout.LayoutParams(dp(72), dp(72));
        biLp.rightMargin = dp(14);
        header.addView(bigIcon, biLp);

        LinearLayout hcol = new LinearLayout(activity);
        hcol.setOrientation(LinearLayout.VERTICAL);

        TextView badge = new TextView(activity);
        String badgeStr = isTrophy ? tierTag(e.trophy.tier) : ("THIEVES DEN - " + awardCatTag(e.award.category));
        if (!isTrophy && e.award.pMedals > 0) badgeStr += "   +" + e.award.pMedals + " P";
        badge.setText(badgeStr);
        badge.setTypeface(P5Theme.monoBold());
        badge.setTextSize(10f);
        badge.setTextColor(accent);
        hcol.addView(badge);

        TextView tvTitle = new TextView(activity);
        tvTitle.setText(masked ? t("Trofeo oculto de historia", "Hidden Story Trophy")
                : (isTrophy ? e.trophy.title : e.award.name));
        tvTitle.setTypeface(P5Theme.displayBold());
        tvTitle.setTextSize(17f);
        tvTitle.setTextColor(P5Theme.PAPER_WHITE);
        hcol.addView(tvTitle);

        long ts = isTrophy ? e.trophy.unlockedAt : e.award.unlockedAt;
        TextView tvStatus = new TextView(activity);
        tvStatus.setText(unl
                ? (ts > 1 ? t("Desbloqueado el ", "Unlocked on ") + formatShortDate(ts)
                          : t("Sincronizado desde tu partida", "Synced from save data"))
                : t("Aun bloqueado", "Locked"));
        tvStatus.setTypeface(P5Theme.monoBold());
        tvStatus.setTextSize(10f);
        tvStatus.setTextColor(unl ? P5Theme.ACID_YELLOW : P5Theme.MUTED_TEXT);
        hcol.addView(tvStatus);

        header.addView(hcol, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        frame.addView(header);

        TextView tvDesc = new TextView(activity);
        tvDesc.setText(masked
                ? t("Este trofeo revela parte de la historia. Pulsa REVELAR para verlo.",
                    "This story trophy is hidden to avoid spoilers. Tap REVEAL to view it.")
                : (isTrophy ? e.trophy.desc : e.award.desc));
        tvDesc.setTypeface(P5Theme.bodyRegular());
        tvDesc.setTextSize(13f);
        tvDesc.setTextColor(Color.rgb(228, 228, 236));
        LinearLayout.LayoutParams dlLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        dlLp.topMargin = dp(12);
        frame.addView(tvDesc, dlLp);

        if (!isTrophy && e.award.goal > 1) {
            final int cur = unl ? e.award.goal : Math.min(e.award.progress, e.award.goal);
            final int rem = Math.max(0, e.award.goal - cur);
            final float frac = Math.max(0f, Math.min(1f, (float) cur / e.award.goal));

            TextView progLbl = new TextView(activity);
            progLbl.setText(unl
                    ? (e.award.goal + " / " + e.award.goal + "  (" + t("Completado", "Complete") + ")")
                    : (cur + " / " + e.award.goal + "  (" + rem + " " + t("restantes", "remaining") + ")"));
            progLbl.setTypeface(P5Theme.monoBold());
            progLbl.setTextSize(11f);
            progLbl.setTextColor(unl ? P5Theme.ACID_YELLOW : P5Theme.PAPER_WHITE);
            LinearLayout.LayoutParams plLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            plLp.topMargin = dp(12);
            frame.addView(progLbl, plLp);

            View bar = new View(activity) {
                private final Paint bp = new Paint(Paint.ANTI_ALIAS_FLAG);
                private final Path track = new Path();
                private final Path fill = new Path();

                @Override
                protected void onDraw(Canvas c) {
                    float d = P5Theme.dp(activity, 1f);
                    float bw = getWidth(), bh = getHeight();
                    if (bw <= 0 || bh <= 0) return;
                    float sk = 3.5f * d;
                    P5Theme.setSlantedQuad(track, 0, 0, bw, bh, sk, sk);
                    bp.setStyle(Paint.Style.FILL);
                    bp.setColor(Color.rgb(42, 42, 54));
                    c.drawPath(track, bp);
                    if (frac > 0.005f) {
                        float fr = Math.min(bw, Math.max(sk + 2f * d, bw * frac));
                        P5Theme.setSlantedQuad(fill, 0, 0, fr, bh, sk, sk);
                        bp.setColor(unl ? P5Theme.ACID_YELLOW : P5Theme.P5_RED);
                        c.drawPath(fill, bp);
                    }
                }
            };
            LinearLayout.LayoutParams bLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(10));
            bLp.topMargin = dp(5);
            frame.addView(bar, bLp);
        }

        // Sharp P5 SlashButton actions
        LinearLayout actions = new LinearLayout(activity);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        actions.setGravity(Gravity.END | Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams actLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        actLp.topMargin = dp(16);

        final List<P5Views.SlashButton> actionBtns = new ArrayList<>();
        int defaultFocus = -1;

        final boolean canRehideSpoiler = isTrophy && e.trophy.isSpoiler && !unl && !showSpoilers
                && revealedSpoilers.contains(e.trophy.id);
        if (masked) {
            P5Views.SlashButton revealBtn = new P5Views.SlashButton(activity, t("REVELAR", "REVEAL"), false, 36);
            revealBtn.setOnClickListener(new OnClickListener() {
                @Override
                public void onClick(View v) {
                    P5Feedback.click(activity);
                    revealedSpoilers.add(e.trophy.id);
                    dlg.dismiss();
                    refreshUi();
                    showDetailModal(e);
                }
            });
            LinearLayout.LayoutParams rvLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(36));
            rvLp.rightMargin = dp(8);
            actions.addView(revealBtn, rvLp);
            defaultFocus = actionBtns.size();
            actionBtns.add(revealBtn);
        } else if (canRehideSpoiler) {
            P5Views.SlashButton hideBtn = new P5Views.SlashButton(activity, t("OCULTAR", "HIDE SPOILER"), false, 36);
            hideBtn.setOnClickListener(new OnClickListener() {
                @Override
                public void onClick(View v) {
                    P5Feedback.cancel(activity);
                    revealedSpoilers.remove(e.trophy.id);
                    dlg.dismiss();
                    refreshUi();
                    showDetailModal(e);
                }
            });
            LinearLayout.LayoutParams hdLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(36));
            hdLp.rightMargin = dp(8);
            actions.addView(hideBtn, hdLp);
            actionBtns.add(hideBtn);
        }

        if (!unl || isPinned) {
            P5Views.SlashButton pinBtn = new P5Views.SlashButton(activity,
                    isPinned ? t("DESFIJAR", "UNPIN") : t("FIJAR", "PIN TARGET"), !isPinned, 36);
            pinBtn.setOnClickListener(new OnClickListener() {
                @Override
                public void onClick(View v) {
                    P5Feedback.confirm(activity);
                    AchievementsData.setPinnedKey(activity, isPinned ? "" : pinKey);
                    dlg.dismiss();
                    refreshUi();
                }
            });
            LinearLayout.LayoutParams pnLp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(36));
            pnLp.rightMargin = dp(8);
            actions.addView(pinBtn, pnLp);
            if (!isPinned || defaultFocus < 0) defaultFocus = actionBtns.size();
            actionBtns.add(pinBtn);
        }

        P5Views.SlashButton closeBtn = new P5Views.SlashButton(activity, t("CERRAR", "CLOSE"), false, 36);
        closeBtn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.cancel(activity);
                dlg.dismiss();
            }
        });
        actions.addView(closeBtn, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, dp(36)));
        actionBtns.add(closeBtn);
        if (defaultFocus < 0) defaultFocus = actionBtns.size() - 1;

        final int[] focused = {defaultFocus};
        final boolean[] focusVisible = {controllerMode};
        if (focusVisible[0] && !actionBtns.isEmpty()) {
            actionBtns.get(focused[0]).setControllerFocused(true);
        }
        dlg.setGamepadActionListener(new GamepadDialog.GamepadActionListener() {
            @Override
            public void onMove(int dx, int dy) {
                if (dx == 0 || actionBtns.isEmpty()) return;
                ensureControllerMode();
                if (!focusVisible[0]) {
                    focusVisible[0] = true;
                } else {
                    actionBtns.get(focused[0]).setControllerFocused(false);
                    focused[0] = (focused[0] + dx + actionBtns.size()) % actionBtns.size();
                }
                actionBtns.get(focused[0]).setControllerFocused(true);
                P5Feedback.tick(activity);
            }

            @Override
            public void onConfirm() {
                if (!actionBtns.isEmpty()) actionBtns.get(focused[0]).performClick();
            }

            @Override
            public void onBack() {
                P5Feedback.cancel(activity);
                dlg.dismiss();
            }
        });

        frame.addView(actions, actLp);
        dlg.setOnDismissListener(new android.content.DialogInterface.OnDismissListener() {
            @Override
            public void onDismiss(android.content.DialogInterface dialog) {
                if (activeDetailDialog == dlg) activeDetailDialog = null;
            }
        });
        dlg.setContentView(frame);
        dlg.show();
        frame.playPopIn();
    }

    private void openPopupSettingsModal() {
        final GamepadDialog dlg = new GamepadDialog(activity);
        dlg.requestWindowFeature(Window.FEATURE_NO_TITLE);
        P5Views.styleDialogWindow(dlg);
        activeDetailDialog = dlg;

        P5Views.DialogFrameLayout frame = new P5Views.DialogFrameLayout(activity);
        int screenW = activity.getResources().getDisplayMetrics().widthPixels;
        int contentW = Math.min(dp(450), screenW - dp(80));
        frame.setOrientation(LinearLayout.VERTICAL);

        P5Views.SectionHeaderView hdr = new P5Views.SectionHeaderView(
                activity, t("AJUSTES DE LOGROS", "ACHIEVEMENT SETTINGS"), "");
        frame.addView(hdr, new LinearLayout.LayoutParams(contentW, dp(34)));

        final List<View> subRows = new ArrayList<>();
        final View[] volRowRef = new View[1];
        final boolean[] popupOn = {host.isToastEnabled()};
        final boolean[] sfxOn = {host.isToastSfxEnabled()};

        final String[] onOffVals = {"0", "1"};
        final String[] onOffLbls = {t("NO", "OFF"), t("SI", "ON")};
        final String[] spoilerLbls = {t("OCULTOS", "HIDDEN"), t("VISIBLES", "SHOWN")};
        final String[] sizeVals = {"small", "medium", "large"};
        final String[] sizeLbls = {t("PEQ", "SMALL"), t("MEDIO", "MED"), t("GRANDE", "LARGE")};
        final String[] posVals = {"tc", "tl", "tr", "bc"};
        final String[] posLbls = {t("ARR C", "TOP C"), t("ARR I", "TOP L"), t("ARR D", "TOP R"), t("ABA C", "BOT C")};
        final String[] volVals = {"25", "50", "75", "100"};
        final String[] volLbls = {"25%", "50%", "75%", "100%"};

        LinearLayout list = new LinearLayout(activity);
        list.setOrientation(LinearLayout.VERTICAL);
        list.setPadding(0, dp(4), 0, dp(4));

        final Runnable[] updateFocusRef = new Runnable[1];
        final int[] focusedRow = {0};
        final boolean[] focusVisible = {controllerMode};

        final Runnable updateDim = new Runnable() {
            @Override
            public void run() {
                float a = popupOn[0] ? 1.0f : 0.36f;
                for (View r : subRows) {
                    r.setAlpha(a);
                    r.setEnabled(popupOn[0]);
                }
                boolean volEn = popupOn[0] && sfxOn[0];
                if (volRowRef[0] != null) {
                    volRowRef[0].setAlpha(volEn ? 1.0f : 0.36f);
                    volRowRef[0].setEnabled(volEn);
                }
                if (!popupOn[0] && focusedRow[0] >= 1 && focusedRow[0] <= 4) {
                    focusedRow[0] = 0;
                } else if (!volEn && focusedRow[0] == 4) {
                    focusedRow[0] = 3;
                }
                if (updateFocusRef[0] != null) updateFocusRef[0].run();
            }
        };

        // 1. Master Popups toggle
        final P5Views.SegmentedControl popupsSeg = new P5Views.SegmentedControl(
                activity, onOffLbls, popupOn[0] ? 1 : 0, true, new P5Views.SegmentedControl.OnPickListener() {
                    @Override
                    public void onPick(int index) {
                        popupOn[0] = (index == 1);
                        host.setPopupOption("NX_ACHIEVEMENT_TOAST", onOffVals[index]);
                        updateDim.run();
                    }
                });
        list.addView(wrapPopupOptRow(t("Avisos", "Popups"), popupsSeg, dp(136)), makePopupRowLp());

        // 2. Popup Size
        String curSize = host.getToastSize();
        int sizeIdx = "small".equals(curSize) ? 0 : ("large".equals(curSize) ? 2 : 1);
        final P5Views.SegmentedControl sizeSeg = new P5Views.SegmentedControl(
                activity, sizeLbls, sizeIdx, false, new P5Views.SegmentedControl.OnPickListener() {
                    @Override
                    public void onPick(int index) {
                        host.setPopupOption("NX_ACH_TOAST_SIZE", sizeVals[index]);
                    }
                });
        View sizeRow = wrapPopupOptRow(t("Tamano", "Size"), sizeSeg, dp(210));
        subRows.add(sizeRow);
        list.addView(sizeRow, makePopupRowLp());

        // 3. Popup Position
        String curPos = host.getToastPos();
        int posIdx = "tl".equals(curPos) ? 1 : ("tr".equals(curPos) ? 2 : ("bc".equals(curPos) ? 3 : 0));
        final P5Views.SegmentedControl posSeg = new P5Views.SegmentedControl(
                activity, posLbls, posIdx, false, new P5Views.SegmentedControl.OnPickListener() {
                    @Override
                    public void onPick(int index) {
                        host.setPopupOption("NX_ACH_TOAST_POS", posVals[index]);
                    }
                });
        View posRow = wrapPopupOptRow(t("Posicion", "Position"), posSeg, dp(248));
        subRows.add(posRow);
        list.addView(posRow, makePopupRowLp());

        // 4. Popup Sound
        final P5Views.SegmentedControl sfxSeg = new P5Views.SegmentedControl(
                activity, onOffLbls, sfxOn[0] ? 1 : 0, true, new P5Views.SegmentedControl.OnPickListener() {
                    @Override
                    public void onPick(int index) {
                        sfxOn[0] = (index == 1);
                        host.setPopupOption("NX_ACH_TOAST_SFX", onOffVals[index]);
                        updateDim.run();
                    }
                });
        View sfxRow = wrapPopupOptRow(t("Sonido", "Sound"), sfxSeg, dp(136));
        subRows.add(sfxRow);
        list.addView(sfxRow, makePopupRowLp());

        // 5. Popup Volume
        int curVol = host.getToastVolume();
        int volIdx = (curVol <= 25) ? 0 : (curVol <= 50) ? 1 : (curVol <= 75) ? 2 : 3;
        final P5Views.SegmentedControl volSeg = new P5Views.SegmentedControl(
                activity, volLbls, volIdx, false, new P5Views.SegmentedControl.OnPickListener() {
                    @Override
                    public void onPick(int index) {
                        int v = Integer.parseInt(volVals[index]);
                        P5Feedback.setAchievementVolume(v);
                        host.setPopupOption("NX_ACH_TOAST_VOL", volVals[index]);
                    }
                });
        View volRow = wrapPopupOptRow(t("Volumen", "Volume"), volSeg, dp(248));
        volRowRef[0] = volRow;
        list.addView(volRow, makePopupRowLp());

        // 6. Story Spoilers (always enabled, independent of popup toggle)
        final P5Views.SegmentedControl spoilersSeg = new P5Views.SegmentedControl(
                activity, spoilerLbls, showSpoilers ? 1 : 0, true, new P5Views.SegmentedControl.OnPickListener() {
                    @Override
                    public void onPick(int index) {
                        boolean show = (index == 1);
                        showSpoilers = show;
                        if (!show) revealedSpoilers.clear();
                        AchievementsData.setShowSpoilers(activity, show);
                        refreshUi();
                    }
                });
        list.addView(wrapPopupOptRow(t("Spoilers", "Story Spoilers"), spoilersSeg, dp(172)), makePopupRowLp());

        frame.addView(list, new LinearLayout.LayoutParams(contentW, LinearLayout.LayoutParams.WRAP_CONTENT));

        // Footer action: DONE
        LinearLayout actions = new LinearLayout(activity);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        actions.setGravity(Gravity.END | Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams actLp = new LinearLayout.LayoutParams(contentW, LinearLayout.LayoutParams.WRAP_CONTENT);
        actLp.topMargin = dp(6);

        final P5Views.SlashButton doneBtn = new P5Views.SlashButton(activity, t("LISTO", "DONE"), true, 34);
        doneBtn.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View v) {
                P5Feedback.confirm(activity);
                dlg.dismiss();
            }
        });
        actions.addView(doneBtn, new LinearLayout.LayoutParams(dp(130), dp(34)));
        frame.addView(actions, actLp);

        final P5Views.SegmentedControl[] segs = {popupsSeg, sizeSeg, posSeg, sfxSeg, volSeg, spoilersSeg};
        updateFocusRef[0] = new Runnable() {
            @Override
            public void run() {
                for (int i = 0; i < segs.length; i++) {
                    segs[i].setControllerFocused(focusVisible[0] && focusedRow[0] == i);
                }
                doneBtn.setControllerFocused(focusVisible[0] && focusedRow[0] == segs.length);
            }
        };
        updateDim.run();

        dlg.setGamepadActionListener(new GamepadDialog.GamepadActionListener() {
            @Override
            public void onMove(int dx, int dy) {
                ensureControllerMode();
                if (!focusVisible[0]) {
                    focusVisible[0] = true;
                    updateFocusRef[0].run();
                    P5Feedback.tick(activity);
                    return;
                }
                if (dy != 0) {
                    int totalRows = segs.length + 1;
                    int next = focusedRow[0];
                    for (int step = 0; step < totalRows; step++) {
                        next = (next + dy + totalRows) % totalRows;
                        boolean rowEnabled = (next == 0 || next == 5 || next == segs.length)
                                || (popupOn[0] && (next != 4 || sfxOn[0]));
                        if (rowEnabled) break;
                    }
                    if (next != focusedRow[0]) {
                        focusedRow[0] = next;
                        updateFocusRef[0].run();
                        P5Feedback.tick(activity);
                    }
                } else if (dx != 0 && focusedRow[0] >= 0 && focusedRow[0] < segs.length) {
                    segs[focusedRow[0]].step(dx);
                }
            }

            @Override
            public void onConfirm() {
                if (focusedRow[0] >= 0 && focusedRow[0] < segs.length) {
                    segs[focusedRow[0]].cycle();
                } else {
                    doneBtn.performClick();
                }
            }

            @Override
            public void onBack() {
                P5Feedback.cancel(activity);
                dlg.dismiss();
            }
        });

        dlg.setOnDismissListener(new android.content.DialogInterface.OnDismissListener() {
            @Override
            public void onDismiss(android.content.DialogInterface dialog) {
                if (activeDetailDialog == dlg) activeDetailDialog = null;
            }
        });
        dlg.setContentView(frame);
        dlg.show();
        frame.playPopIn();
    }

    private LinearLayout.LayoutParams makePopupRowLp() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(32));
        lp.bottomMargin = dp(2);
        return lp;
    }

    private View wrapPopupOptRow(String label, P5Views.SegmentedControl seg, int segWidthPx) {
        LinearLayout row = new LinearLayout(activity);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(4), 0, dp(4), 0);

        TextView tv = new TextView(activity);
        tv.setText(label);
        tv.setTypeface(P5Theme.titleCondensed());
        tv.setTextSize(13f);
        tv.setTextColor(P5Theme.PAPER_WHITE);
        row.addView(tv, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        row.addView(seg, new LinearLayout.LayoutParams(segWidthPx, dp(30)));
        return row;
    }

    private int tierAccent(int tier) {
        switch (tier) {
            case AchievementsData.TIER_PLATINUM: return Color.rgb(124, 232, 255);
            case AchievementsData.TIER_GOLD:     return P5Theme.ACID_YELLOW;
            case AchievementsData.TIER_SILVER:   return Color.rgb(216, 226, 236);
            default:                             return Color.rgb(228, 130, 75);
        }
    }

    private String tierTag(int tier) {
        switch (tier) {
            case AchievementsData.TIER_PLATINUM: return "PLATINUM";
            case AchievementsData.TIER_GOLD:     return "GOLD";
            case AchievementsData.TIER_SILVER:   return "SILVER";
            default:                             return "BRONZE";
        }
    }

    private String awardCatTag(int cat) {
        switch (cat) {
            case TD_DAILY:      return t("VIDA", "DAILY");
            case TD_CONFIDANTS: return t("CONF.", "CONFIDANT");
            case TD_BATTLE:     return t("COMBATE", "BATTLE");
            case TD_PALACE:     return t("PALACIO", "PALACE");
            default:            return "AWARD";
        }
    }

    private String formatShortDate(long ts) {
        try {
            return new SimpleDateFormat("MMM d", Locale.US).format(new Date(ts * 1000L));
        } catch (Exception e) {
            return "";
        }
    }
}
