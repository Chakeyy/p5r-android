package io.github.p5rrecomp;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ObjectAnimator;
import android.animation.ValueAnimator;
import android.app.Dialog;
import android.content.Context;
import android.content.DialogInterface;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorMatrix;
import android.graphics.ColorMatrixColorFilter;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.drawable.ColorDrawable;
import android.text.TextPaint;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.view.animation.DecelerateInterpolator;
import android.view.animation.LinearInterpolator;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.List;

/**
 * Custom Direction A (Persona 5 Pause / Calling Card) Canvas-drawn UI primitives:
 * sharp hand-cut paper polygons, 0px-blur offset ink shadows, zero rounded corners.
 */
final class P5Views {

    // Synced with Launcher's NX_GAMEPAD_LAYOUT ("1" = Xbox/PC: A=Confirm, B=Back; "0" = Nintendo: B=Confirm, A=Back)
    private static boolean sXboxGamepadLayout = false;
    private static boolean sControllerMode = false;

    static void setXboxGamepadLayout(boolean xbox) {
        sXboxGamepadLayout = xbox;
    }

    static boolean isXboxGamepadLayout() {
        return sXboxGamepadLayout;
    }

    static void setControllerModeActive(boolean active) {
        sControllerMode = active;
    }

    static boolean isControllerModeActive() {
        return sControllerMode;
    }

    static boolean isConfirmKey(int keyCode) {
        if (keyCode == KeyEvent.KEYCODE_DPAD_CENTER || keyCode == KeyEvent.KEYCODE_ENTER
                || keyCode == KeyEvent.KEYCODE_NUMPAD_ENTER) return true;
        return sXboxGamepadLayout ? (keyCode == KeyEvent.KEYCODE_BUTTON_A) : (keyCode == KeyEvent.KEYCODE_BUTTON_B);
    }

    static boolean isBackKey(int keyCode) {
        if (keyCode == KeyEvent.KEYCODE_BACK || keyCode == KeyEvent.KEYCODE_ESCAPE) return true;
        return sXboxGamepadLayout ? (keyCode == KeyEvent.KEYCODE_BUTTON_B) : (keyCode == KeyEvent.KEYCODE_BUTTON_A);
    }

    // ---- 1. Ransom-Cut / Calling-Card Masthead ("PERSONA 5" / "ROYAL") ----

    static final class CutTitleView extends View {
        private final Paint boxPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint borderPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path bgSlash = new Path();
        private final Path royalPoly = new Path();
        private static final float[] ANGLES = {-4.5f, 3.0f, -2.5f, 4.0f, -3.5f, 2.5f, -4.0f, 0f, 5.0f};

        CutTitleView(Context context) {
            super(context);
            textPaint.setTypeface(P5Theme.displayBold());
            textPaint.setTextAlign(Paint.Align.CENTER);
            borderPaint.setStyle(Paint.Style.STROKE);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            int w = MeasureSpec.getSize(wSpec);
            int h = P5Theme.dpx(getContext(), 58);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();

            // Red jagged backing slash behind the title
            bgSlash.reset();
            bgSlash.moveTo(2 * d, 12 * d);
            bgSlash.lineTo(w - 14 * d, 4 * d);
            bgSlash.lineTo(w - 22 * d, 36 * d);
            bgSlash.lineTo(0, 42 * d);
            bgSlash.close();
            boxPaint.setStyle(Paint.Style.FILL);
            boxPaint.setColor(P5Theme.P5_RED);
            c.drawPath(bgSlash, boxPaint);

            // Row 1: "PERSONA 5" in alternating cut-paper tiles
            String line1 = "PERSONA 5";
            float tileW = Math.min(22.5f * d, (w - 20 * d) / 9.2f);
            float tileH = 26f * d;
            float x = 6 * d;
            float y = 7 * d;
            textPaint.setTextSize(tileH * 0.72f);
            borderPaint.setStrokeWidth(1.8f * d);
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float textBaselineOff = -(fm.ascent + fm.descent) * 0.5f;

            for (int i = 0; i < line1.length(); i++) {
                char ch = line1.charAt(i);
                if (ch == ' ') {
                    x += tileW * 0.45f;
                    continue;
                }
                boolean isFive = (ch == '5');
                boolean whiteTile = (i % 2 == 0) && !isFive;
                float tw = isFive ? tileW * 1.18f : tileW;
                float th = isFive ? tileH * 1.15f : tileH;
                float ty = isFive ? y - 2 * d : y + ((i % 2 == 0) ? 0f : 2f * d);

                c.save();
                c.rotate(ANGLES[i % ANGLES.length], x + tw * 0.5f, ty + th * 0.5f);
                // Hard offset shadow
                boxPaint.setColor(P5Theme.INK_BLACK);
                c.drawRect(x + 2.5f * d, ty + 2.5f * d, x + tw + 2.5f * d, ty + th + 2.5f * d, boxPaint);
                // Tile fill
                boxPaint.setColor(isFive ? P5Theme.P5_RED : (whiteTile ? P5Theme.PAPER_WHITE : P5Theme.INK_BLACK));
                c.drawRect(x, ty, x + tw, ty + th, boxPaint);
                // Crisp border
                borderPaint.setColor(isFive ? P5Theme.PAPER_WHITE : (whiteTile ? P5Theme.INK_BLACK : P5Theme.PAPER_WHITE));
                c.drawRect(x, ty, x + tw, ty + th, borderPaint);
                // Letter
                textPaint.setColor(whiteTile ? P5Theme.INK_BLACK : P5Theme.PAPER_WHITE);
                c.drawText(String.valueOf(ch), x + tw * 0.5f, ty + th * 0.5f + textBaselineOff, textPaint);
                c.restore();
                x += tw + 1.2f * d;
            }

            // Row 2: Slanted "ROYAL" cut-paper ribbon optically centered underneath "PERSONA 5"
            float rw = 96 * d, rh = 18 * d;
            float wordStart = 6 * d;
            float wordEnd = x - 1.2f * d;
            float rx = (wordStart + wordEnd - rw) * 0.5f;
            float ry = 36 * d;
            P5Theme.setSlantedQuad(royalPoly, rx, ry, rx + rw, ry + rh, 5 * d, 5 * d);
            boxPaint.setColor(P5Theme.PAPER_WHITE);
            c.save();
            c.translate(2 * d, 2 * d);
            c.drawPath(royalPoly, boxPaint);
            c.restore();
            boxPaint.setColor(P5Theme.INK_BLACK);
            c.drawPath(royalPoly, boxPaint);

            textPaint.setTextSize(12.5f * d);
            textPaint.setColor(P5Theme.ACID_YELLOW);
            Paint.FontMetrics fm2 = textPaint.getFontMetrics();
            float b2 = -(fm2.ascent + fm2.descent) * 0.5f;
            c.drawText("R O Y A L", rx + rw * 0.5f, ry + rh * 0.5f + b2, textPaint);
        }
    }

    // ---- 2. Slanted Left-Rail Navigation Tab (P5 Pause Menu Style) ----

    static final class NavTabView extends View {
        private final String label;
        private String subTag;
        private boolean active = false;
        private boolean pressed = false;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path mainPoly = new Path();
        private final Path backSlash = new Path();
        private final Path tickPoly = new Path();

        NavTabView(Context context, String label, String subTag) {
            super(context);
            this.label = label;
            this.subTag = subTag;
            setClickable(true);
            setFocusable(false);
            textPaint.setTypeface(P5Theme.displayBold());
        }

        void setSubTag(String s) {
            String next = s == null ? "" : s;
            if (!next.equals(this.subTag)) {
                this.subTag = next;
                invalidate();
            }
        }

        void setActive(boolean a, boolean animate) {
            if (this.active == a && animate) return;
            this.active = a;
            float targetX = a ? P5Theme.dp(getContext(), 9f) : 0f;
            if (animate) {
                ObjectAnimator anim = ObjectAnimator.ofFloat(this, "translationX", targetX);
                anim.setDuration(150);
                anim.setInterpolator(new DecelerateInterpolator());
                anim.start();
            } else {
                setTranslationX(targetX);
            }
            invalidate();
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (e.getAction() == MotionEvent.ACTION_DOWN) {
                pressed = true;
                invalidate();
            } else if (e.getAction() == MotionEvent.ACTION_UP || e.getAction() == MotionEvent.ACTION_CANCEL) {
                pressed = false;
                invalidate();
            }
            return super.onTouchEvent(e);
        }

        @Override
        protected void onFocusChanged(boolean gainFocus, int direction, android.graphics.Rect previouslyFocusedRect) {
            super.onFocusChanged(gainFocus, direction, previouslyFocusedRect);
            invalidate();
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            int w = MeasureSpec.getSize(wSpec);
            int h = P5Theme.dpx(getContext(), 40);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            float skew = 11f * d;
            float padR = 14f * d;
            float padV = 3f * d;

            if (active) {
                // Jagged crimson backing slash behind active item
                P5Theme.setCallingCardQuad(backSlash, 2 * d, padV - 1 * d, w - padR + 5 * d, h - padV + 2 * d,
                        4 * d, -1 * d, 2 * d, 2 * d, -6 * d, 1 * d, -2 * d, -1 * d);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(P5Theme.P5_RED);
                c.drawPath(backSlash, paint);

                // Stark paper-white active polygon
                P5Theme.setSlantedQuad(mainPoly, 4 * d, padV, w - padR, h - padV, skew * 0.45f, skew);
                paint.setColor(pressed ? P5Theme.ACID_YELLOW : P5Theme.PAPER_WHITE);
                c.drawPath(mainPoly, paint);

                // Ink outline
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(2f * d);
                paint.setColor(P5Theme.INK_BLACK);
                c.drawPath(mainPoly, paint);
            } else if (isFocused()) {
                // Dark elevated slab with bold acid-yellow frame + white text (never white-on-white)
                P5Theme.setSlantedQuad(mainPoly, 4 * d, padV + 1 * d, w - padR - 4 * d, h - padV - 1 * d,
                        skew * 0.35f, skew * 0.85f);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.argb(225, 28, 26, 36));
                c.drawPath(mainPoly, paint);

                P5Theme.setSlantedQuad(tickPoly, 4 * d, padV + 1 * d, 11 * d, h - padV - 1 * d, 2 * d, 2 * d);
                paint.setColor(P5Theme.ACID_YELLOW);
                c.drawPath(tickPoly, paint);

                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(2.2f * d);
                paint.setColor(P5Theme.ACID_YELLOW);
                c.drawPath(mainPoly, paint);
            } else {
                // Subtle dark cut slab when idle
                P5Theme.setSlantedQuad(mainPoly, 4 * d, padV + 1 * d, w - padR - 6 * d, h - padV - 1 * d,
                        skew * 0.35f, skew * 0.85f);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(pressed ? P5Theme.P5_DEEP_RED : Color.argb(150, 22, 22, 28));
                c.drawPath(mainPoly, paint);

                // Sharp crimson left tick bar
                P5Theme.setSlantedQuad(tickPoly, 4 * d, padV + 1 * d, 10 * d, h - padV - 1 * d, 2 * d, 2 * d);
                paint.setColor(P5Theme.P5_RED);
                c.drawPath(tickPoly, paint);
            }

            // Tab label (auto-shrink slightly if needed so wide labels never collide with subTag)
            float subReserve = 0f;
            if (subTag != null && !subTag.isEmpty()) {
                textPaint.setTextSize(10f * d);
                subReserve = textPaint.measureText(subTag) + 18f * d;
            }
            float labelSize = (active ? 17.5f : 15.5f) * d;
            textPaint.setTextSize(labelSize);
            float availLabelW = Math.max(40f * d, (w - padR - 14f * d - subReserve) - 19f * d);
            float measuredLabelW = textPaint.measureText(label);
            if (measuredLabelW > availLabelW) {
                labelSize = Math.max(11.5f * d, labelSize * (availLabelW / measuredLabelW));
                textPaint.setTextSize(labelSize);
            }
            textPaint.setTextAlign(Paint.Align.LEFT);
            textPaint.setColor(active ? P5Theme.INK_BLACK : P5Theme.PAPER_WHITE);
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float base = h * 0.5f - (fm.ascent + fm.descent) * 0.5f;
            c.drawText(label, 19 * d, base, textPaint);

            // Optional compact right index tag ("01", "02"...)
            if (subTag != null && !subTag.isEmpty()) {
                textPaint.setTextSize(10f * d);
                textPaint.setTextAlign(Paint.Align.RIGHT);
                textPaint.setColor(active ? P5Theme.P5_RED : P5Theme.MUTED_TEXT);
                c.drawText(subTag, w - padR - 14 * d, base, textPaint);
            }
        }
    }

    // ---- 3. Signature Cut-Paper Slash Action Button (PLAY / Secondary Actions) ----

    static final class SlashButton extends View {
        private String text;
        private final boolean primary; // true = massive crimson/white PLAY slab, false = compact action button
        private boolean warningStyle = false;
        private boolean pressed = false;
        private boolean controllerFocused = false;
        private boolean heroSheenEnabled = false;
        private boolean suppressClickSfx = false;
        private float sheenPhase = 0f;
        private ValueAnimator sheenAnim;
        private int fixedHeightDp;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private final Path shadowPoly = new Path();
        private final Path accentPoly = new Path();
        private final Path sheenPoly = new Path();

        SlashButton(Context context, String text, boolean primary, int heightDp) {
            super(context);
            this.text = text;
            this.primary = primary;
            this.fixedHeightDp = heightDp;
            setClickable(true);
            setFocusable(false);
            textPaint.setTypeface(primary ? P5Theme.displayBold() : P5Theme.condensedBold());
            textPaint.setTextAlign(Paint.Align.CENTER);
        }

        void setText(String t) {
            this.text = t == null ? "" : t;
            invalidate();
        }

        void setWarningStyle(boolean warn) {
            if (this.warningStyle != warn) {
                this.warningStyle = warn;
                updateSheenAnim();
                invalidate();
            }
        }

        void setControllerFocused(boolean f) {
            if (this.controllerFocused == f) return;
            this.controllerFocused = f;
            animate().cancel();
            animate().scaleX(f ? 1.035f : 1f).scaleY(f ? 1.035f : 1f).setDuration(90).start();
            invalidate();
        }

        void enableHeroSheen(boolean enabled) {
            this.heroSheenEnabled = enabled;
            updateSheenAnim();
        }

        void setSuppressClickSfx(boolean suppress) {
            this.suppressClickSfx = suppress;
        }

        private void updateSheenAnim() {
            boolean want = heroSheenEnabled && primary && !warningStyle && isAttachedToWindow();
            if (want) {
                if (sheenAnim == null) {
                    sheenAnim = ValueAnimator.ofFloat(0f, 1f);
                    sheenAnim.setDuration(3400);
                    sheenAnim.setRepeatCount(ValueAnimator.INFINITE);
                    sheenAnim.setInterpolator(new LinearInterpolator());
                    sheenAnim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() {
                        @Override
                        public void onAnimationUpdate(ValueAnimator a) {
                            sheenPhase = (Float) a.getAnimatedValue();
                            invalidate();
                        }
                    });
                }
                if (!sheenAnim.isStarted()) sheenAnim.start();
            } else {
                if (sheenAnim != null) sheenAnim.cancel();
                sheenPhase = 0f;
            }
        }

        @Override
        protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            updateSheenAnim();
        }

        @Override
        protected void onDetachedFromWindow() {
            super.onDetachedFromWindow();
            if (sheenAnim != null) sheenAnim.cancel();
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (!isEnabled()) return false;
            if (e.getAction() == MotionEvent.ACTION_DOWN) {
                pressed = true;
                setScaleX(0.96f);
                setScaleY(0.96f);
                if (!heroSheenEnabled && !suppressClickSfx) P5Feedback.click(getContext());
                invalidate();
            } else if (e.getAction() == MotionEvent.ACTION_UP || e.getAction() == MotionEvent.ACTION_CANCEL) {
                pressed = false;
                setScaleX(1f);
                setScaleY(1f);
                invalidate();
            }
            return super.onTouchEvent(e);
        }

        @Override
        protected void onFocusChanged(boolean gainFocus, int direction, android.graphics.Rect previouslyFocusedRect) {
            super.onFocusChanged(gainFocus, direction, previouslyFocusedRect);
            invalidate();
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            int h = Math.round(fixedHeightDp * d);
            int wMode = MeasureSpec.getMode(wSpec);
            int wSize = MeasureSpec.getSize(wSpec);
            int w;
            if (wMode == MeasureSpec.EXACTLY) {
                w = wSize;
            } else {
                textPaint.setTextSize((primary ? 20f : 13.5f) * d);
                float tw = textPaint.measureText(text) + (primary ? 64 * d : 34 * d);
                int minW = Math.round((primary ? 170 : 88) * d);
                w = Math.max(minW, Math.round(tw));
                if (wMode == MeasureSpec.AT_MOST) w = Math.min(w, wSize);
            }
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            float breath = (heroSheenEnabled && primary && !warningStyle && !pressed)
                    ? (1.1f * d * (float) Math.sin(sheenPhase * Math.PI * 2.0)) : 0f;
            float sh = pressed ? 1.5f * d : (primary ? (5.2f * d + breath) : 3.5f * d);
            float skew = (primary ? 14f : 8f) * d;
            float l = 2 * d, t = 2 * d, r = w - 6.5f * d - 2 * d, b = h - 6.5f * d - 2 * d;
            if (!primary) {
                r = w - sh - 2 * d;
                b = h - sh - 2 * d;
            }

            // Hard 0px-blur offset shadow
            P5Theme.setSlantedQuad(shadowPoly, l + sh, t + sh, r + sh, b + sh, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(primary ? P5Theme.INK_BLACK : P5Theme.INK_BLACK);
            c.drawPath(shadowPoly, paint);

            // Main fill
            P5Theme.setSlantedQuad(poly, l, t, r, b, skew, skew);
            int fillColor;
            int txtColor;
            int strokeColor;
            if (primary) {
                if (warningStyle) {
                    fillColor = pressed ? P5Theme.PAPER_WHITE : P5Theme.ACID_YELLOW;
                    txtColor = P5Theme.INK_BLACK;
                    strokeColor = P5Theme.INK_BLACK;
                } else {
                    fillColor = pressed ? P5Theme.PAPER_WHITE : P5Theme.P5_RED;
                    txtColor = pressed ? P5Theme.INK_BLACK : P5Theme.PAPER_WHITE;
                    strokeColor = P5Theme.PAPER_WHITE;
                }
            } else {
                fillColor = pressed ? P5Theme.P5_RED : P5Theme.PAPER_WHITE;
                txtColor = pressed ? P5Theme.PAPER_WHITE : P5Theme.INK_BLACK;
                strokeColor = P5Theme.INK_BLACK;
            }
            if (isFocused() || controllerFocused) strokeColor = P5Theme.ACID_YELLOW;

            paint.setColor(fillColor);
            c.drawPath(poly, paint);

            // Bold diagonal corner slash inside primary PLAY button
            if (primary && !warningStyle) {
                accentPoly.reset();
                accentPoly.moveTo(l + skew + 6 * d, t);
                accentPoly.lineTo(l + skew + 16 * d, t);
                accentPoly.lineTo(l + 16 * d, b);
                accentPoly.lineTo(l + 6 * d, b);
                accentPoly.close();
                paint.setColor(pressed ? P5Theme.P5_RED : P5Theme.PAPER_WHITE);
                c.drawPath(accentPoly, paint);

                // Subtle periodic diagonal sheen sweep across hero PLAY button
                if (heroSheenEnabled && !pressed && sheenPhase < 0.28f) {
                    float u = sheenPhase / 0.28f;
                    float sx = l - 36f * d + (r - l + 72f * d) * u;
                    float sw = 24f * d;
                    c.save();
                    c.clipPath(poly);
                    sheenPoly.reset();
                    sheenPoly.moveTo(sx + skew, t);
                    sheenPoly.lineTo(sx + skew + sw, t);
                    sheenPoly.lineTo(sx + sw, b);
                    sheenPoly.lineTo(sx, b);
                    sheenPoly.close();
                    paint.setColor(Color.argb(62, 246, 245, 240));
                    c.drawPath(sheenPoly, paint);
                    c.restore();
                }
            }

            // Crisp border
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(((isFocused() || controllerFocused) ? 3.2f : (primary ? 2.8f : 1.8f)) * d);
            paint.setColor(strokeColor);
            c.drawPath(poly, paint);

            // Label
            textPaint.setTextSize((primary ? (fixedHeightDp >= 54 ? 21f : 16f) : 13f) * d);
            textPaint.setColor(txtColor);
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float base = (t + b) * 0.5f - (fm.ascent + fm.descent) * 0.5f;
            float cx = (l + r) * 0.5f + (primary && !warningStyle ? 4 * d : 0f);
            c.drawText(text.toUpperCase(java.util.Locale.ROOT), cx, base, textPaint);
        }
    }

    // ---- 4. Direct Segmented Angled Control (Tap exact option directly) ----

    static final class SegmentedControl extends View {
        interface OnPickListener {
            void onPick(int index);
        }

        private String[] labels;
        private int selected = 0;
        private final boolean offOnToggle;
        private boolean controllerFocused = false;
        private OnPickListener listener;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path segPath = new Path();

        SegmentedControl(Context context, String[] labels, int selected, boolean offOnToggle, OnPickListener listener) {
            super(context);
            this.labels = labels;
            this.selected = selected;
            this.offOnToggle = offOnToggle;
            this.listener = listener;
            setClickable(true);
            setFocusable(false);
            textPaint.setTypeface(P5Theme.condensedBold());
            textPaint.setTextAlign(Paint.Align.CENTER);
        }

        void setLabelsAndPick(String[] labels, int pick) {
            this.labels = labels;
            this.selected = pick;
            invalidate();
        }

        void setControllerFocused(boolean f) {
            if (this.controllerFocused == f) return;
            this.controllerFocused = f;
            invalidate();
        }

        boolean step(int delta) {
            if (!isEnabled() || labels.length <= 1) return false;
            int next;
            if (labels.length == 2) {
                next = (selected + 1) % 2;
            } else {
                next = Math.max(0, Math.min(labels.length - 1, selected + delta));
                if (next == selected) return false;
            }
            selected = next;
            P5Feedback.click(getContext());
            invalidate();
            if (listener != null) listener.onPick(selected);
            return true;
        }

        void cycle() {
            if (!isEnabled() || labels.length <= 1) return;
            selected = (selected + 1) % labels.length;
            P5Feedback.click(getContext());
            invalidate();
            if (listener != null) listener.onPick(selected);
        }

        void setSelectedIndex(int idx) {
            this.selected = idx;
            invalidate();
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (!isEnabled() || labels == null || labels.length == 0) return false;
            if (e.getAction() == MotionEvent.ACTION_UP) {
                float w = getWidth();
                if (w > 0) {
                    int idx = (int) ((e.getX() / w) * labels.length);
                    idx = Math.max(0, Math.min(labels.length - 1, idx));
                    if (idx != selected) {
                        selected = idx;
                        P5Feedback.tick(getContext());
                        invalidate();
                        if (listener != null) listener.onPick(idx);
                    } else if (labels.length == 2) {
                        // Tapping the already-active side of a 2-option toggle flips it cleanly
                        selected = 1 - selected;
                        P5Feedback.tick(getContext());
                        invalidate();
                        if (listener != null) listener.onPick(selected);
                    }
                }
                performClick();
                return true;
            }
            return true;
        }

        @Override
        public boolean performClick() {
            return super.performClick();
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            int count = labels != null ? labels.length : 2;
            int minSegW = (count <= 2) ? 74 : (count == 3 ? 62 : 52);
            int desiredW = Math.round((count * minSegW + 14) * d);
            int wMode = MeasureSpec.getMode(wSpec);
            int wSize = MeasureSpec.getSize(wSpec);
            int w = (wMode == MeasureSpec.EXACTLY) ? wSize
                    : (wMode == MeasureSpec.AT_MOST ? Math.min(desiredW, wSize) : desiredW);
            setMeasuredDimension(w, Math.round(36 * d));
        }

        @Override
        protected void onDraw(Canvas c) {
            if (labels == null || labels.length == 0) return;
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            float skew = 6f * d;
            float pad = 1.5f * d;
            float usableW = w - skew - pad * 2f;
            float segW = usableW / labels.length;

            // Outer dark ink frame
            P5Theme.setSlantedQuad(segPath, pad, pad, w - pad, h - pad, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(segPath, paint);

            // Draw inactive segments first, then the active segment LAST so its white border is never painted over
            for (int pass = 0; pass < 2; pass++) {
                boolean drawActive = (pass == 1);
                for (int i = 0; i < labels.length; i++) {
                    boolean act = (i == selected);
                    if (act != drawActive) continue;
                    float sl = pad + i * segW;
                    float sr = sl + segW + skew;
                    boolean actOff = act && offOnToggle && i == 0;
                    P5Theme.setSlantedQuad(segPath, sl, pad, sr, h - pad, skew, skew);
                    paint.setStyle(Paint.Style.FILL);
                    paint.setColor(actOff ? Color.rgb(46, 46, 56) : (act ? P5Theme.P5_RED : P5Theme.INK_ELEVATED));
                    c.drawPath(segPath, paint);

                    paint.setStyle(Paint.Style.STROKE);
                    paint.setStrokeWidth((act ? (controllerFocused ? 2.4f : 2.0f) : 1.3f) * d);
                    paint.setColor(act ? (controllerFocused ? P5Theme.ACID_YELLOW : P5Theme.PAPER_WHITE) : P5Theme.BORDER_SUBTLE);
                    c.drawPath(segPath, paint);

                    // Compact label
                    String txt = labels[i];
                    float ts = (labels.length >= 5 ? 11.5f : 12.5f) * d;
                    textPaint.setTextSize(ts);
                    textPaint.setColor(act ? P5Theme.PAPER_WHITE : P5Theme.MUTED_TEXT);
                    Paint.FontMetrics fm = textPaint.getFontMetrics();
                    float base = h * 0.5f - (fm.ascent + fm.descent) * 0.5f;
                    c.drawText(txt, sl + (segW + skew) * 0.5f, base, textPaint);
                }
            }
        }
    }

    // ---- 5. Compact Slanted Spec Tag (Hero Home Screen) ----

    static final class SpecBadge extends View {
        private String key;
        private String value;
        private boolean accent;
        private boolean pressed = false;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();

        SpecBadge(Context context, String key, String value, boolean accent) {
            super(context);
            this.key = key;
            this.value = value;
            this.accent = accent;
            setClickable(true);
            setFocusable(false);
            textPaint.setTypeface(P5Theme.monoBold());
        }

        void setValue(String v, boolean accent) {
            this.value = v;
            this.accent = accent;
            requestLayout();
            invalidate();
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (!isEnabled()) return false;
            if (e.getAction() == MotionEvent.ACTION_DOWN) {
                pressed = true;
                setScaleX(0.95f);
                setScaleY(0.95f);
                invalidate();
            } else if (e.getAction() == MotionEvent.ACTION_UP || e.getAction() == MotionEvent.ACTION_CANCEL) {
                pressed = false;
                setScaleX(1f);
                setScaleY(1f);
                invalidate();
            }
            return super.onTouchEvent(e);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            textPaint.setTextSize(11f * d);
            float kw = textPaint.measureText(key);
            float vw = textPaint.measureText(value);
            int w = Math.round(kw + vw + 28 * d);
            int h = Math.round(28 * d);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            float skew = 6f * d;

            // Shadow
            P5Theme.setSlantedQuad(poly, 2.5f * d, 2.5f * d, w, h, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(poly, paint);

            // Body
            P5Theme.setSlantedQuad(poly, 0, 0, w - 2.5f * d, h - 2.5f * d, skew, skew);
            int bg = pressed ? P5Theme.P5_RED : (accent ? P5Theme.PAPER_WHITE : P5Theme.INK_BLACK);
            paint.setColor(bg);
            c.drawPath(poly, paint);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.5f * d);
            paint.setColor(pressed ? P5Theme.PAPER_WHITE : (accent ? P5Theme.INK_BLACK : P5Theme.PAPER_WHITE));
            c.drawPath(poly, paint);

            textPaint.setTextSize(10.5f * d);
            textPaint.setTextAlign(Paint.Align.LEFT);
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float base = (h - 2.5f * d) * 0.5f - (fm.ascent + fm.descent) * 0.5f;
            float x = 10 * d;
            textPaint.setColor(pressed ? P5Theme.ACID_YELLOW : (accent ? P5Theme.P5_RED : P5Theme.MUTED_TEXT));
            c.drawText(key, x, base, textPaint);
            x += textPaint.measureText(key) + 5 * d;
            textPaint.setColor(pressed ? P5Theme.PAPER_WHITE : (accent ? P5Theme.INK_BLACK : P5Theme.PAPER_WHITE));
            c.drawText(value, x, base, textPaint);
        }
    }

    // ---- 6b. Compact P5 Category Group Sub-Header ----

    static final class GroupSubHeaderView extends View {
        private final String label;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path tickPoly = new Path();

        GroupSubHeaderView(Context context, String label) {
            super(context);
            this.label = label == null ? "" : label.toUpperCase(java.util.Locale.ROOT);
            textPaint.setTypeface(P5Theme.monoBold());
            textPaint.setTextAlign(Paint.Align.LEFT);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            setMeasuredDimension(MeasureSpec.getSize(wSpec), P5Theme.dpx(getContext(), 22));
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            float cy = h * 0.56f;

            // Slanted crimson tick mark
            P5Theme.setSlantedQuad(tickPoly, 2f * d, cy - 5f * d, 8.5f * d, cy + 5f * d, 2.5f * d, 2.5f * d);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.P5_RED);
            c.drawPath(tickPoly, paint);

            // Uppercase group label
            textPaint.setTextSize(10.5f * d);
            textPaint.setColor(Color.argb(215, 246, 245, 240));
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float base = cy - (fm.ascent + fm.descent) * 0.5f;
            float tx = 14f * d;
            c.drawText(label, tx, base, textPaint);

            // Subtle hairline rule extending to the right
            float ruleStart = tx + textPaint.measureText(label) + 8f * d;
            if (ruleStart < w - 8f * d) {
                paint.setColor(Color.argb(72, 246, 245, 240));
                c.drawRect(ruleStart, cy - 0.6f * d, w - 4f * d, cy + 0.6f * d, paint);
            }
        }
    }

    // ---- 6c. Slanted Inline Sub-Tab Bar (Placed beside SectionHeaderView, LT/RT navigable) ----

    static final class SubTabBar extends View {
        interface OnSubTabListener {
            void onPick(int index);
        }

        private final String[] labels;
        private int selected = 0;
        private boolean showTriggers = false;
        private final OnSubTabListener listener;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint trigPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private float[] pillLefts;
        private float[] pillRights;

        SubTabBar(Context context, String[] labels, int selected, OnSubTabListener listener) {
            super(context);
            this.labels = labels;
            this.selected = selected;
            this.listener = listener;
            this.pillLefts = new float[labels.length];
            this.pillRights = new float[labels.length];
            setClickable(true);
            setFocusable(false);
            textPaint.setTypeface(P5Theme.condensedBold());
            textPaint.setTextAlign(Paint.Align.CENTER);
            trigPaint.setTypeface(P5Theme.condensedBold());
            trigPaint.setTextAlign(Paint.Align.CENTER);
        }

        void setSelected(int idx) {
            if (idx >= 0 && idx < labels.length && idx != selected) {
                selected = idx;
                invalidate();
            }
        }

        void setShowTriggers(boolean show) {
            if (this.showTriggers != show) {
                this.showTriggers = show;
                requestLayout();
                invalidate();
            }
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            textPaint.setTextSize(11.5f * d);
            float total = 4 * d;
            if (showTriggers) total += 26 * d * 2f + 8 * d;
            for (int i = 0; i < labels.length; i++) {
                float pw = Math.max(54 * d, textPaint.measureText(labels[i]) + 22 * d);
                total += pw + (i > 0 ? 4 * d : 0f);
            }
            int w = Math.round(total + 6 * d);
            int h = P5Theme.dpx(getContext(), 32);
            setMeasuredDimension(resolveSize(w, wSpec), h);
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (e.getAction() == MotionEvent.ACTION_DOWN) {
                float tx = e.getX();
                for (int i = 0; i < labels.length; i++) {
                    if (tx >= pillLefts[i] && tx <= pillRights[i]) {
                        if (i != selected) {
                            selected = i;
                            P5Feedback.tab(getContext());
                            invalidate();
                            if (listener != null) listener.onPick(i);
                        }
                        return true;
                    }
                }
            }
            return super.onTouchEvent(e);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            float skew = 6f * d;
            float top = 3 * d, bot = h - 3 * d;

            textPaint.setTextSize(11.5f * d);
            trigPaint.setTextSize(9.5f * d);
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float base = (top + bot) * 0.5f - (fm.ascent + fm.descent) * 0.5f;
            Paint.FontMetrics tfm = trigPaint.getFontMetrics();
            float tBase = (top + bot) * 0.5f - (tfm.ascent + tfm.descent) * 0.5f;

            float x = 2 * d;
            if (showTriggers) {
                float tw = 22 * d;
                P5Theme.setSlantedQuad(poly, x, top + 3 * d, x + tw, bot - 3 * d, 3.5f * d, 3.5f * d);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(P5Theme.ACID_YELLOW);
                c.drawPath(poly, paint);
                trigPaint.setColor(P5Theme.INK_BLACK);
                c.drawText("LT", x + tw * 0.5f, tBase, trigPaint);
                x += tw + 5 * d;
            }

            for (int i = 0; i < labels.length; i++) {
                boolean act = (i == selected);
                float pw = Math.max(54 * d, textPaint.measureText(labels[i]) + 22 * d);
                pillLefts[i] = x;
                pillRights[i] = x + pw;

                P5Theme.setSlantedQuad(poly, x, top, x + pw, bot, skew, skew);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(act ? P5Theme.PAPER_WHITE : Color.argb(185, 20, 20, 26));
                c.drawPath(poly, paint);

                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth((act ? 2.0f : 1.2f) * d);
                paint.setColor(act ? P5Theme.P5_RED : P5Theme.BORDER_SUBTLE);
                c.drawPath(poly, paint);

                textPaint.setColor(act ? P5Theme.INK_BLACK : Color.argb(210, 246, 245, 240));
                c.drawText(labels[i], x + pw * 0.5f, base, textPaint);
                x += pw + 4 * d;
            }

            if (showTriggers) {
                x += 1 * d;
                float tw = 22 * d;
                P5Theme.setSlantedQuad(poly, x, top + 3 * d, x + tw, bot - 3 * d, 3.5f * d, 3.5f * d);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(P5Theme.ACID_YELLOW);
                c.drawPath(poly, paint);
                trigPaint.setColor(P5Theme.INK_BLACK);
                c.drawText("RT", x + tw * 0.5f, tBase, trigPaint);
            }
        }
    }

    // ---- 6. Angled Section Header Banner ----

    static final class SectionHeaderView extends View {
        private String title;
        private String subtitle;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();

        SectionHeaderView(Context context, String title, String subtitle) {
            super(context);
            this.title = title;
            this.subtitle = subtitle;
        }

        void setHeader(String title, String subtitle) {
            this.title = title;
            this.subtitle = subtitle;
            invalidate();
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            setMeasuredDimension(MeasureSpec.getSize(wSpec), P5Theme.dpx(getContext(), 44));
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();

            // Red accent bar on left
            P5Theme.setSlantedQuad(poly, 0, 5 * d, 10 * d, h - 7 * d, 4 * d, 4 * d);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.P5_RED);
            c.drawPath(poly, paint);

            // Subtitle on right (measure first so long titles never collide with it)
            float subReserve = 0f;
            if (subtitle != null && !subtitle.isEmpty()) {
                textPaint.setTypeface(P5Theme.monoBold());
                textPaint.setTextSize(10.5f * d);
                subReserve = textPaint.measureText(subtitle) + 14 * d;
            }

            // Title text in bold display italic (auto-fit if long)
            String upper = title.toUpperCase(java.util.Locale.ROOT);
            textPaint.setTypeface(P5Theme.displayBold());
            float titleSize = 21f * d;
            textPaint.setTextSize(titleSize);
            float availW = Math.max(40 * d, w - 22 * d - subReserve);
            float measured = textPaint.measureText(upper);
            if (measured > availW) {
                titleSize = Math.max(13f * d, titleSize * (availW / measured));
                textPaint.setTextSize(titleSize);
            }
            textPaint.setTextAlign(Paint.Align.LEFT);
            textPaint.setColor(P5Theme.PAPER_WHITE);
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float base = (h - 4 * d) * 0.5f - (fm.ascent + fm.descent) * 0.5f;
            c.drawText(upper, 17 * d, base, textPaint);

            // Subtitle on right
            if (subtitle != null && !subtitle.isEmpty()) {
                textPaint.setTypeface(P5Theme.monoBold());
                textPaint.setTextSize(10.5f * d);
                textPaint.setTextAlign(Paint.Align.RIGHT);
                textPaint.setColor(P5Theme.ACID_YELLOW);
                Paint.FontMetrics fmSub = textPaint.getFontMetrics();
                float subBase = (h - 4 * d) * 0.5f - (fmSub.ascent + fmSub.descent) * 0.5f;
                c.drawText(subtitle, w - 6 * d, subBase, textPaint);
            }

            // Sharp bottom cut rule
            paint.setColor(P5Theme.PAPER_WHITE);
            c.drawRect(0, h - 2.5f * d, w, h - 1f * d, paint);
        }
    }

    // ---- 7. Angled Ink Container Row Background ----

    static final class AngledRowLayout extends LinearLayout {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private final Path notch = new Path();
        private final Path ptr = new Path();
        private boolean highlight = false;
        private boolean controllerFocused = false;

        AngledRowLayout(Context context) {
            super(context);
            setWillNotDraw(false);
            setOrientation(HORIZONTAL);
            setGravity(Gravity.CENTER_VERTICAL);
            int hPad = P5Theme.dpx(context, 14);
            int vPad = P5Theme.dpx(context, 9);
            setPadding(hPad, vPad, hPad, vPad);
        }

        void setHighlight(boolean h) {
            this.highlight = h;
            invalidate();
        }

        void setControllerFocused(boolean f) {
            if (this.controllerFocused == f) return;
            this.controllerFocused = f;
            invalidate();
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            float skew = 7f * d;

            // Hard dark slab
            P5Theme.setSlantedQuad(poly, 0, 0, w - 3 * d, h - 2 * d, skew * 0.5f, skew);
            paint.setStyle(Paint.Style.FILL);
            if (controllerFocused) {
                paint.setColor(Color.argb(252, 38, 22, 28));
            } else {
                paint.setColor(highlight ? Color.argb(245, 28, 12, 14) : P5Theme.INK_SURFACE);
            }
            c.drawPath(poly, paint);

            // Crisp border
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth((controllerFocused ? 2.4f : 1.5f) * d);
            paint.setColor(controllerFocused ? P5Theme.ACID_YELLOW : (highlight ? P5Theme.P5_RED : P5Theme.BORDER_SUBTLE));
            c.drawPath(poly, paint);

            // Left notch bar + P5 focus pointer
            paint.setStyle(Paint.Style.FILL);
            paint.setColor((controllerFocused || highlight) ? P5Theme.ACID_YELLOW : P5Theme.P5_RED);
            P5Theme.setSlantedQuad(notch, 0, 0, (controllerFocused ? 7f : 5f) * d, h - 2 * d, skew * 0.5f, skew * 0.5f);
            c.drawPath(notch, paint);

            if (controllerFocused) {
                float cy = (h - 2 * d) * 0.5f;
                ptr.reset();
                ptr.moveTo(6.5f * d, cy - 5.5f * d);
                ptr.lineTo(13.5f * d, cy);
                ptr.lineTo(6.5f * d, cy + 5.5f * d);
                ptr.close();
                paint.setColor(P5Theme.ACID_YELLOW);
                c.drawPath(ptr, paint);
            }
        }
    }

    // ---- 7b. Adaptive P5 Controller Hint Bar (Auto-shown on gamepad input, hidden on touch) ----

    static final class ControllerHintBar extends View {
        private String[] leftKeys = new String[0];
        private String[] leftLabels = new String[0];
        private String[] rightKeys = new String[0];
        private String[] rightLabels = new String[0];
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint keyPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint lblPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path bgPoly = new Path();
        private final Path capPoly = new Path();

        ControllerHintBar(Context context) {
            super(context);
            keyPaint.setTypeface(P5Theme.condensedBold());
            keyPaint.setTextAlign(Paint.Align.CENTER);
            lblPaint.setTypeface(P5Theme.condensedBold());
            lblPaint.setTextAlign(Paint.Align.LEFT);
            setClickable(false);
            setFocusable(false);
        }

        void setSplitHints(String[] lk, String[] ll, String[] rk, String[] rl) {
            this.leftKeys = lk != null ? lk : new String[0];
            this.leftLabels = ll != null ? ll : new String[0];
            this.rightKeys = rk != null ? rk : new String[0];
            this.rightLabels = rl != null ? rl : new String[0];
            invalidate();
        }

        private float measureGroup(String[] ks, String[] ls, float d, float capPad) {
            float total = 0f;
            int n = Math.min(ks.length, ls.length);
            for (int i = 0; i < n; i++) {
                float kw = Math.max(18 * d, keyPaint.measureText(ks[i]) + capPad * 2f);
                float lw = lblPaint.measureText(ls[i]);
                total += kw + 5 * d + lw + (i + 1 < n ? 14 * d : 0f);
            }
            return total;
        }

        private void drawGroup(Canvas c, String[] ks, String[] ls, float startX, float maxX,
                               float d, float h, float capPad, float capV, float kBase, float lBase) {
            float x = startX;
            int n = Math.min(ks.length, ls.length);
            for (int i = 0; i < n; i++) {
                float kw = Math.max(18 * d, keyPaint.measureText(ks[i]) + capPad * 2f);
                float lw = lblPaint.measureText(ls[i]);
                if (x + kw + 5 * d + lw > maxX) break;

                P5Theme.setSlantedQuad(capPoly, x, capV, x + kw, h - capV, 3.5f * d, 3.5f * d);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(P5Theme.ACID_YELLOW);
                c.drawPath(capPoly, paint);

                keyPaint.setColor(P5Theme.INK_BLACK);
                c.drawText(ks[i], x + kw * 0.5f, kBase, keyPaint);

                lblPaint.setColor(P5Theme.PAPER_WHITE);
                c.drawText(ls[i], x + kw + 5 * d, lBase, lblPaint);

                x += kw + 5 * d + lw + 14 * d;
            }
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0 || (leftKeys.length == 0 && rightKeys.length == 0)) return;

            // Slanted ink strip
            P5Theme.setSlantedQuad(bgPoly, 0, 1 * d, w - 2 * d, h - 1 * d, 8 * d, 8 * d);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.argb(230, 14, 14, 18));
            c.drawPath(bgPoly, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.2f * d);
            paint.setColor(Color.argb(140, 230, 0, 18));
            c.drawPath(bgPoly, paint);

            keyPaint.setTextSize(10.5f * d);
            lblPaint.setTextSize(10.5f * d);
            Paint.FontMetrics kfm = keyPaint.getFontMetrics();
            Paint.FontMetrics lfm = lblPaint.getFontMetrics();
            float kBase = h * 0.5f - (kfm.ascent + kfm.descent) * 0.5f;
            float lBase = h * 0.5f - (lfm.ascent + lfm.descent) * 0.5f;

            float capPad = 5.5f * d;
            float capV = 4.5f * d;

            // Right-aligned fixed global hints (never shift when moving Up/Down)
            float rightW = measureGroup(rightKeys, rightLabels, d, capPad);
            float rightStart = Math.max(14 * d, w - 16 * d - rightW);
            drawGroup(c, rightKeys, rightLabels, rightStart, w - 8 * d, d, h, capPad, capV, kBase, lBase);

            // Left-aligned contextual row action (confined safely left of rightStart)
            drawGroup(c, leftKeys, leftLabels, 14 * d, rightStart - 10 * d, d, h, capPad, capV, kBase, lBase);
        }
    }

    // ---- 8. Slanted Cut-Paper Progress Bar (for ImportActivity) ----

    static final class SlashProgressBar extends View {
        private int max = 1000;
        private int progress = 0;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path trackPath = new Path();
        private final Path fillPath = new Path();
        private final Path edgePath = new Path();
        private final Path badgePath = new Path();

        SlashProgressBar(Context context) {
            super(context);
            textPaint.setTypeface(P5Theme.monoBold());
            textPaint.setTextAlign(Paint.Align.CENTER);
        }

        void setMax(int max) {
            this.max = Math.max(1, max);
            invalidate();
        }

        void setProgress(int progress) {
            this.progress = Math.max(0, Math.min(max, progress));
            invalidate();
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            int w = MeasureSpec.getSize(wSpec);
            int h = P5Theme.dpx(getContext(), 34);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            float skew = 9f * d;
            float sh = 3f * d;
            float badgeW = 64f * d;
            float gap = 8f * d;
            float trackL = 2f * d;
            float trackT = 2f * d;
            float trackR = Math.max(trackL + 40f * d, w - badgeW - gap - sh);
            float trackB = h - sh - 2f * d;

            // Track hard shadow
            P5Theme.setSlantedQuad(trackPath, trackL + sh, trackT + sh, trackR + sh, trackB + sh, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(trackPath, paint);

            // Track base fill
            P5Theme.setSlantedQuad(trackPath, trackL, trackT, trackR, trackB, skew, skew);
            paint.setColor(P5Theme.INK_ELEVATED);
            c.drawPath(trackPath, paint);

            // Crimson progress fill clipped cleanly inside the slanted track
            float frac = Math.max(0f, Math.min(1f, (float) progress / max));
            if (frac > 0.001f) {
                float usableW = (trackR - trackL) - skew;
                float fillRight = trackL + skew + usableW * frac;
                c.save();
                c.clipPath(trackPath);
                P5Theme.setSlantedQuad(fillPath, trackL - skew, trackT, fillRight, trackB, skew, skew);
                paint.setColor(P5Theme.P5_RED);
                c.drawPath(fillPath, paint);

                // Sharp white diagonal leading slash edge while in progress
                if (frac < 0.995f) {
                    edgePath.reset();
                    edgePath.moveTo(fillRight - 4f * d, trackT);
                    edgePath.lineTo(fillRight, trackT);
                    edgePath.lineTo(fillRight - skew, trackB);
                    edgePath.lineTo(fillRight - skew - 4f * d, trackB);
                    edgePath.close();
                    paint.setColor(P5Theme.PAPER_WHITE);
                    c.drawPath(edgePath, paint);
                }
                c.restore();
            }

            // Crisp track outline
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(2f * d);
            paint.setColor(P5Theme.PAPER_WHITE);
            c.drawPath(trackPath, paint);

            // Right-side slanted percentage readout badge
            float bL = trackR + gap - skew * 0.35f;
            float bR = w - sh - 2f * d;
            P5Theme.setSlantedQuad(badgePath, bL + sh, trackT + sh, bR + sh, trackB + sh, skew * 0.7f, skew * 0.7f);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(badgePath, paint);

            P5Theme.setSlantedQuad(badgePath, bL, trackT, bR, trackB, skew * 0.7f, skew * 0.7f);
            paint.setColor(frac >= 0.999f ? P5Theme.PAPER_WHITE : P5Theme.INK_BLACK);
            c.drawPath(badgePath, paint);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.8f * d);
            paint.setColor(frac >= 0.999f ? P5Theme.P5_RED : P5Theme.PAPER_WHITE);
            c.drawPath(badgePath, paint);

            int pct = Math.round(frac * 100f);
            textPaint.setTextSize(13f * d);
            textPaint.setColor(frac >= 0.999f ? P5Theme.INK_BLACK : P5Theme.ACID_YELLOW);
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float base = (trackT + trackB) * 0.5f - (fm.ascent + fm.descent) * 0.5f;
            c.drawText(pct + "%", (bL + bR) * 0.5f, base, textPaint);
        }
    }

    // ---- 9. Calling-Card Skewed Dialog Frame (Hard offset crimson shadow + cut paper polygon) ----

    static final class DialogFrameLayout extends LinearLayout {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path shadowPoly = new Path();
        private final Path bodyPoly = new Path();
        private final Path accentBar = new Path();

        DialogFrameLayout(Context context) {
            super(context);
            setWillNotDraw(false);
            setOrientation(VERTICAL);
            int padL = P5Theme.dpx(context, 22);
            int padT = P5Theme.dpx(context, 20);
            int padR = P5Theme.dpx(context, 26);
            int padB = P5Theme.dpx(context, 24);
            setPadding(padL, padT, padR, padB);
        }

        void playPopIn() {
            setScaleX(0.92f);
            setScaleY(0.92f);
            setAlpha(0f);
            animate().scaleX(1f).scaleY(1f).alpha(1f)
                    .setDuration(150)
                    .setInterpolator(new DecelerateInterpolator())
                    .start();
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            float sh = 6f * d;
            float l = 3f * d, t = 3f * d, r = w - sh - 2f * d, b = h - sh - 2f * d;

            // Hard 0px-blur offset crimson shadow
            P5Theme.setCallingCardQuad(shadowPoly, l + sh, t + sh, r + sh, b + sh,
                    5f * d, 1.5f * d, -2f * d, -1f * d, -5f * d, 0f, 1.5f * d, -1.5f * d);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.P5_RED);
            c.drawPath(shadowPoly, paint);

            // Cut-paper INK_BLACK body
            P5Theme.setCallingCardQuad(bodyPoly, l, t, r, b,
                    5f * d, 1.5f * d, -2f * d, -1f * d, -5f * d, 0f, 1.5f * d, -1.5f * d);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(bodyPoly, paint);

            // Top crimson accent strip clipped to the card body
            c.save();
            c.clipPath(bodyPoly);
            accentBar.reset();
            accentBar.moveTo(l, t);
            accentBar.lineTo(r, t - 2f * d);
            accentBar.lineTo(r, t + 5f * d);
            accentBar.lineTo(l, t + 7f * d);
            accentBar.close();
            paint.setColor(P5Theme.P5_RED);
            c.drawPath(accentBar, paint);
            c.restore();

            // Crisp paper-white outline
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(2.4f * d);
            paint.setColor(P5Theme.PAPER_WHITE);
            c.drawPath(bodyPoly, paint);
        }
    }

    // ---- 10. Custom P5 Modal Picker Dialog (Replaces stock Android AlertDialog for lists) ----

    interface OnModalPick {
        void onPick(int index);
    }

    static void styleDialogWindow(Dialog dlg) {
        Window win = dlg.getWindow();
        if (win != null) {
            win.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            win.addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
            WindowManager.LayoutParams lp = win.getAttributes();
            lp.dimAmount = 0.72f;
            win.setAttributes(lp);
        }
    }

    static void showPickerDialog(final Context ctx, String title, String[] labels, final int current, final OnModalPick cb) {
        final Dialog dlg = new Dialog(ctx);
        dlg.requestWindowFeature(Window.FEATURE_NO_TITLE);
        styleDialogWindow(dlg);
        DialogFrameLayout frame = new DialogFrameLayout(ctx);

        int screenW = ctx.getResources().getDisplayMetrics().widthPixels;
        int screenH = ctx.getResources().getDisplayMetrics().heightPixels;
        int contentW = Math.min(P5Theme.dpx(ctx, 390), screenW - P5Theme.dpx(ctx, 96));
        int maxListH = Math.min(Math.round(screenH * 0.54f), P5Theme.dpx(ctx, 240));

        SectionHeaderView hdr = new SectionHeaderView(ctx, title, "");
        frame.addView(hdr, new LinearLayout.LayoutParams(contentW, P5Theme.dpx(ctx, 42)));

        final ScrollView sc = new ScrollView(ctx);
        sc.setOverScrollMode(View.OVER_SCROLL_NEVER);
        sc.setVerticalScrollBarEnabled(false);
        sc.setVerticalFadingEdgeEnabled(true);
        sc.setFadingEdgeLength(P5Theme.dpx(ctx, 14));
        LinearLayout list = new LinearLayout(ctx);
        list.setOrientation(LinearLayout.VERTICAL);
        list.setPadding(0, P5Theme.dpx(ctx, 8), 0, P5Theme.dpx(ctx, 8));

        final List<SlashButton> buttons = new ArrayList<>();
        for (int i = 0; i < labels.length; i++) {
            final int idx = i;
            SlashButton btn = new SlashButton(ctx, labels[i], i == current, 42);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, P5Theme.dpx(ctx, 42));
            lp.bottomMargin = P5Theme.dpx(ctx, 6);
            btn.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    dlg.dismiss();
                    cb.onPick(idx);
                }
            });
            buttons.add(btn);
            list.addView(btn, lp);
        }
        sc.addView(list);
        LinearLayout.LayoutParams scLp = new LinearLayout.LayoutParams(
                contentW, Math.min(maxListH, labels.length * P5Theme.dpx(ctx, 48) + P5Theme.dpx(ctx, 14)));
        frame.addView(sc, scLp);

        final int[] focused = {Math.max(0, Math.min(labels.length - 1, current))};
        final boolean[] focusVisible = {sControllerMode};
        if (sControllerMode && !buttons.isEmpty()) {
            buttons.get(focused[0]).setControllerFocused(true);
        }
        dlg.setOnKeyListener(new DialogInterface.OnKeyListener() {
            @Override
            public boolean onKey(DialogInterface d, int keyCode, KeyEvent event) {
                if (event.getAction() != KeyEvent.ACTION_DOWN) return false;
                if (keyCode == KeyEvent.KEYCODE_DPAD_UP || keyCode == KeyEvent.KEYCODE_DPAD_DOWN) {
                    if (buttons.isEmpty()) return true;
                    if (!focusVisible[0]) {
                        focusVisible[0] = true;
                    } else {
                        buttons.get(focused[0]).setControllerFocused(false);
                        int dir = (keyCode == KeyEvent.KEYCODE_DPAD_DOWN) ? 1 : -1;
                        focused[0] = (focused[0] + dir + buttons.size()) % buttons.size();
                    }
                    buttons.get(focused[0]).setControllerFocused(true);
                    P5Feedback.tick(ctx);
                    int rowH = P5Theme.dpx(ctx, 48);
                    int targetY = Math.max(0, focused[0] * rowH - sc.getHeight() / 2 + rowH / 2);
                    sc.smoothScrollTo(0, targetY);
                    return true;
                }
                if (isConfirmKey(keyCode)) {
                    if (!buttons.isEmpty()) {
                        P5Feedback.confirm(ctx);
                        dlg.dismiss();
                        cb.onPick(focused[0]);
                    }
                    return true;
                }
                if (isBackKey(keyCode)) {
                    P5Feedback.cancel(ctx);
                    dlg.dismiss();
                    return true;
                }
                return false;
            }
        });

        dlg.setContentView(frame);
        dlg.show();
        frame.playPopIn();

        if (current > 0) {
            sc.post(new Runnable() {
                @Override
                public void run() {
                    int rowH = P5Theme.dpx(ctx, 48);
                    int targetY = Math.max(0, current * rowH - sc.getHeight() / 2 + rowH / 2);
                    sc.scrollTo(0, targetY);
                }
            });
        }
    }

    // ---- 11. Custom P5 Styled Info / Confirm Dialog ----

    static void showMessageDialog(Context ctx, String title, String message,
                                  String posLabel, final Runnable onPos,
                                  String neutralLabel, final Runnable onNeutral,
                                  String negLabel) {
        final Dialog dlg = new Dialog(ctx);
        dlg.requestWindowFeature(Window.FEATURE_NO_TITLE);
        styleDialogWindow(dlg);
        DialogFrameLayout frame = new DialogFrameLayout(ctx);

        int screenW = ctx.getResources().getDisplayMetrics().widthPixels;
        int contentW = Math.min(P5Theme.dpx(ctx, 430), screenW - P5Theme.dpx(ctx, 96));

        SectionHeaderView hdr = new SectionHeaderView(ctx, title, "");
        frame.addView(hdr, new LinearLayout.LayoutParams(contentW, P5Theme.dpx(ctx, 42)));

        TextView msg = new TextView(ctx);
        msg.setText(message);
        msg.setTextColor(P5Theme.PAPER_WHITE);
        msg.setTypeface(P5Theme.bodyRegular());
        msg.setTextSize(14);
        msg.setLineSpacing(P5Theme.dp(ctx, 3), 1f);
        msg.setPadding(P5Theme.dpx(ctx, 4), P5Theme.dpx(ctx, 12), P5Theme.dpx(ctx, 4), P5Theme.dpx(ctx, 16));
        frame.addView(msg, new LinearLayout.LayoutParams(contentW, LinearLayout.LayoutParams.WRAP_CONTENT));

        LinearLayout actions = new LinearLayout(ctx);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        actions.setGravity(Gravity.END);

        final List<SlashButton> actionBtns = new ArrayList<>();
        if (negLabel != null) {
            SlashButton neg = new SlashButton(ctx, negLabel, false, 40);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, P5Theme.dpx(ctx, 40));
            lp.rightMargin = P5Theme.dpx(ctx, 8);
            neg.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    P5Feedback.cancel(ctx);
                    dlg.dismiss();
                }
            });
            actionBtns.add(neg);
            actions.addView(neg, lp);
        }
        if (neutralLabel != null) {
            SlashButton neu = new SlashButton(ctx, neutralLabel, false, 40);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, P5Theme.dpx(ctx, 40));
            lp.rightMargin = P5Theme.dpx(ctx, 8);
            neu.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    dlg.dismiss();
                    if (onNeutral != null) onNeutral.run();
                }
            });
            actionBtns.add(neu);
            actions.addView(neu, lp);
        }
        SlashButton pos = new SlashButton(ctx, posLabel != null ? posLabel : "OK", true, 40);
        pos.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                dlg.dismiss();
                if (onPos != null) onPos.run();
            }
        });
        actionBtns.add(pos);
        actions.addView(pos, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, P5Theme.dpx(ctx, 40)));
        frame.addView(actions, new LinearLayout.LayoutParams(contentW, LinearLayout.LayoutParams.WRAP_CONTENT));

        final int[] focused = {actionBtns.size() - 1};
        final boolean[] focusVisible = {sControllerMode};
        if (sControllerMode && !actionBtns.isEmpty()) {
            actionBtns.get(focused[0]).setControllerFocused(true);
        }
        dlg.setOnKeyListener(new DialogInterface.OnKeyListener() {
            @Override
            public boolean onKey(DialogInterface d, int keyCode, KeyEvent event) {
                if (event.getAction() != KeyEvent.ACTION_DOWN) return false;
                if (keyCode == KeyEvent.KEYCODE_DPAD_LEFT || keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) {
                    if (actionBtns.size() <= 1) return true;
                    if (!focusVisible[0]) {
                        focusVisible[0] = true;
                    } else {
                        actionBtns.get(focused[0]).setControllerFocused(false);
                        int dir = (keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) ? 1 : -1;
                        focused[0] = (focused[0] + dir + actionBtns.size()) % actionBtns.size();
                    }
                    actionBtns.get(focused[0]).setControllerFocused(true);
                    P5Feedback.tick(ctx);
                    return true;
                }
                if (isConfirmKey(keyCode)) {
                    actionBtns.get(focused[0]).performClick();
                    return true;
                }
                if (isBackKey(keyCode)) {
                    P5Feedback.cancel(ctx);
                    dlg.dismiss();
                    return true;
                }
                return false;
            }
        });

        dlg.setContentView(frame);
        dlg.show();
        frame.playPopIn();
    }

    // ---- 12. Cold-Start Twin-Blade Diagonal Cut Intro Overlay ----

    static final class IntroOverlayView extends View {
        private float progress = 0f; // 0..1 across ~920ms
        private boolean started = false;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path bladePath = new Path();
        private final Path edgePath = new Path();
        private final Path starPath = new Path();
        private ValueAnimator anim;

        IntroOverlayView(Context context) {
            super(context);
        }

        void play() {
            if (started) return;
            started = true;
            if (anim != null) anim.cancel();
            progress = 0f;
            anim = ValueAnimator.ofFloat(0f, 1f);
            anim.setDuration(920);
            anim.setInterpolator(new LinearInterpolator());
            anim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() {
                @Override
                public void onAnimationUpdate(ValueAnimator a) {
                    progress = (Float) a.getAnimatedValue();
                    invalidate();
                }
            });
            anim.addListener(new AnimatorListenerAdapter() {
                @Override
                public void onAnimationEnd(Animator animation) {
                    setVisibility(View.GONE);
                    if (getParent() instanceof ViewGroup) {
                        ((ViewGroup) getParent()).removeView(IntroOverlayView.this);
                    }
                }
            });
            anim.start();
        }

        private void buildStar(Path p, float cx, float cy, float outerR, float innerR) {
            p.reset();
            for (int i = 0; i < 10; i++) {
                double a = Math.toRadians(-90.0 + i * 36.0);
                float r = (i % 2 == 0) ? outerR : innerR;
                float x = cx + (float) Math.cos(a) * r;
                float y = cy + (float) Math.sin(a) * r;
                if (i == 0) p.moveTo(x, y);
                else p.lineTo(x, y);
            }
            p.close();
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float d = P5Theme.dp(getContext(), 1f);

            // Diagonal cut seam from top-right-of-center to bottom-left-of-center
            float xTop = w * 0.59f;
            float xBot = w * 0.41f;
            float dx = xBot - xTop;
            float dy = h;
            float len = (float) Math.hypot(dx, dy);
            // Unit perpendicular pointing down-right
            float nx = dy / len;
            float ny = -dx / len;

            // Phase 1 split envelope (t = 0.48 -> 1.0)
            float splitRaw = Math.max(0f, Math.min(1f, (progress - 0.48f) / 0.52f));
            // Smooth cubic accelerate-out feel so the blades snap sharply open
            float splitEase = splitRaw * splitRaw * (1.8f - 0.8f * splitRaw);
            if (splitEase > 1f) splitEase = 1f;
            float maxSlide = (float) Math.hypot(w, h) * 0.68f;
            float slide = maxSlide * splitEase;
            float redW = 11f * d;
            float whiteW = 3f * d;

            // Left / Top diagonal blade (slides up-left)
            c.save();
            c.translate(-nx * slide, -ny * slide);
            bladePath.reset();
            bladePath.moveTo(-w, -h);
            bladePath.lineTo(xTop, -h);
            bladePath.lineTo(xTop, 0);
            bladePath.lineTo(xBot, h);
            bladePath.lineTo(xBot, h * 2f);
            bladePath.lineTo(-w, h * 2f);
            bladePath.close();
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(bladePath, paint);

            if (splitRaw > 0.001f) {
                // Bold P5 crimson + crisp white inner blade edge
                edgePath.reset();
                edgePath.moveTo(xTop - nx * redW, 0 - ny * redW);
                edgePath.lineTo(xTop, 0);
                edgePath.lineTo(xBot, h);
                edgePath.lineTo(xBot - nx * redW, h - ny * redW);
                edgePath.close();
                paint.setColor(P5Theme.P5_RED);
                c.drawPath(edgePath, paint);

                edgePath.reset();
                edgePath.moveTo(xTop - nx * whiteW, 0 - ny * whiteW);
                edgePath.lineTo(xTop, 0);
                edgePath.lineTo(xBot, h);
                edgePath.lineTo(xBot - nx * whiteW, h - ny * whiteW);
                edgePath.close();
                paint.setColor(P5Theme.PAPER_WHITE);
                c.drawPath(edgePath, paint);
            }
            c.restore();

            // Right / Bottom diagonal blade (slides down-right)
            c.save();
            c.translate(nx * slide, ny * slide);
            bladePath.reset();
            bladePath.moveTo(xTop, -h);
            bladePath.lineTo(w * 2f, -h);
            bladePath.lineTo(w * 2f, h * 2f);
            bladePath.lineTo(xBot, h * 2f);
            bladePath.lineTo(xBot, h);
            bladePath.lineTo(xTop, 0);
            bladePath.close();
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(bladePath, paint);

            if (splitRaw > 0.001f) {
                edgePath.reset();
                edgePath.moveTo(xTop, 0);
                edgePath.lineTo(xTop + nx * redW, 0 + ny * redW);
                edgePath.lineTo(xBot + nx * redW, h + ny * redW);
                edgePath.lineTo(xBot, h);
                edgePath.close();
                paint.setColor(P5Theme.P5_RED);
                c.drawPath(edgePath, paint);

                edgePath.reset();
                edgePath.moveTo(xTop, 0);
                edgePath.lineTo(xTop + nx * whiteW, 0 + ny * whiteW);
                edgePath.lineTo(xBot + nx * whiteW, h + ny * whiteW);
                edgePath.lineTo(xBot, h);
                edgePath.close();
                paint.setColor(P5Theme.PAPER_WHITE);
                c.drawPath(edgePath, paint);
            }
            c.restore();

            // Razor-thin seam flash right before the blades part (t = 0.41 -> 0.53)
            if (progress >= 0.41f && progress <= 0.53f) {
                float f = 1f - Math.abs((progress - 0.47f) / 0.06f);
                int flashA = Math.round(255 * Math.max(0f, Math.min(1f, f)));
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(3.5f * d);
                paint.setColor(Color.argb(flashA, 246, 245, 240));
                c.drawLine(xTop, 0, xBot, h, paint);
            }

            // Center P5 Star emblem + subtle "CHAKEYY'S VERSION" stamp (t = 0.0 -> 0.62)
            if (progress < 0.62f) {
                float emblemAlpha;
                float starScale;
                if (progress < 0.18f) {
                    float u = progress / 0.18f;
                    float ease = 1f - (1f - u) * (1f - u);
                    starScale = 0.72f + 0.32f * ease; // 0.72 -> 1.04
                    emblemAlpha = Math.min(1f, u * 1.6f);
                } else if (progress < 0.45f) {
                    float u = Math.min(1f, (progress - 0.18f) / 0.12f);
                    starScale = 1.04f - 0.04f * u; // settle to 1.0 and hold cleanly
                    emblemAlpha = 1f;
                } else {
                    float u = (progress - 0.45f) / 0.17f;
                    starScale = 1.0f + 0.14f * u;
                    emblemAlpha = Math.max(0f, 1f - u);
                }

                float cx = w * 0.5f;
                float cy = h * 0.50f;
                float outerR = Math.min(w, h) * 0.185f;
                float innerR = outerR * 0.42f;
                int a = Math.round(255 * emblemAlpha);

                c.save();
                c.translate(cx, cy);
                c.scale(starScale, starScale);
                c.rotate(-18f);

                // Sharp paper-white offset drop layer
                buildStar(starPath, 4.5f * d, 4.5f * d, outerR, innerR);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.argb(a, 246, 245, 240));
                c.drawPath(starPath, paint);

                // Bold P5 crimson star
                buildStar(starPath, 0, 0, outerR, innerR);
                paint.setColor(Color.argb(a, 228, 0, 18));
                c.drawPath(starPath, paint);

                // Crisp white outline
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(2.6f * d);
                paint.setColor(Color.argb(a, 246, 245, 240));
                c.drawPath(starPath, paint);

                // Inner ink core cutout
                buildStar(starPath, 0, 0, outerR * 0.46f, innerR * 0.46f);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.argb(a, 10, 10, 12));
                c.drawPath(starPath, paint);
                c.restore();
            }
        }
    }

    // ---- 13. Snappy Diagonal P5 Launch Wipe Overlay (on PLAY) ----

    static final class LaunchSlashOverlayView extends View {
        private float progress = 0f;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path fillPath = new Path();
        private final Path redPath = new Path();
        private final Path whitePath = new Path();
        private ValueAnimator anim;

        LaunchSlashOverlayView(Context context) {
            super(context);
            setClickable(true);
        }

        void play(final Runnable onComplete) {
            if (anim != null) anim.cancel();
            progress = 0f;
            anim = ValueAnimator.ofFloat(0f, 1f);
            anim.setDuration(185);
            anim.setInterpolator(new DecelerateInterpolator(1.6f));
            anim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() {
                @Override
                public void onAnimationUpdate(ValueAnimator a) {
                    progress = (Float) a.getAnimatedValue();
                    invalidate();
                }
            });
            anim.addListener(new AnimatorListenerAdapter() {
                @Override
                public void onAnimationEnd(Animator animation) {
                    if (onComplete != null) onComplete.run();
                }
            });
            anim.start();
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float d = P5Theme.dp(getContext(), 1f);
            float tilt = w * 0.28f;
            float redW = 28f * d;
            float whiteW = 5f * d;
            // Lead edge sweeps from left-of-screen all the way past right+tilt
            float leadTopX = -redW + (w + tilt + redW * 2f) * progress;
            float leadBotX = leadTopX - tilt;

            paint.setStyle(Paint.Style.FILL);

            // Solid INK_BLACK curtain behind the slash
            fillPath.reset();
            fillPath.moveTo(-tilt, 0);
            fillPath.lineTo(leadTopX, 0);
            fillPath.lineTo(leadBotX, h);
            fillPath.lineTo(-tilt, h);
            fillPath.close();
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(fillPath, paint);

            // Leading crimson blade
            redPath.reset();
            redPath.moveTo(leadTopX, 0);
            redPath.lineTo(leadTopX + redW, 0);
            redPath.lineTo(leadBotX + redW, h);
            redPath.lineTo(leadBotX, h);
            redPath.close();
            paint.setColor(P5Theme.P5_RED);
            c.drawPath(redPath, paint);

            // Razor-sharp paper-white edge
            whitePath.reset();
            whitePath.moveTo(leadTopX + redW, 0);
            whitePath.lineTo(leadTopX + redW + whiteW, 0);
            whitePath.lineTo(leadBotX + redW + whiteW, h);
            whitePath.lineTo(leadBotX + redW, h);
            whitePath.close();
            paint.setColor(P5Theme.PAPER_WHITE);
            c.drawPath(whitePath, paint);
        }
    }

    // ---- 15. Rounded-Corner Home Screen Achievements Button ----

    static final class RoundedAchievementButton extends View {
        private final String label;
        private String counterText = "0/105";
        private boolean pressed = false;
        private boolean controllerFocused = false;
        private boolean showKeyBadge = false;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF rect = new RectF();
        private final Path clipPath = new Path();
        private final Path slashPath = new Path();
        private final Path cupPath = new Path();

        RoundedAchievementButton(Context context, String label) {
            super(context);
            this.label = label;
            setClickable(true);
            setFocusable(false);
            textPaint.setTypeface(P5Theme.condensedBold());
        }

        void setCount(int unlocked, int total) {
            String next = unlocked + "/" + total;
            if (!next.equals(counterText)) {
                counterText = next;
                requestLayout();
                invalidate();
            }
        }

        void setControllerFocused(boolean f) {
            if (controllerFocused != f) {
                controllerFocused = f;
                invalidate();
            }
        }

        void setShowKeyBadge(boolean show) {
            if (showKeyBadge != show) {
                showKeyBadge = show;
                requestLayout();
                invalidate();
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (!isEnabled()) return false;
            if (e.getAction() == MotionEvent.ACTION_DOWN) {
                pressed = true;
                setScaleX(0.95f);
                setScaleY(0.95f);
                invalidate();
            } else if (e.getAction() == MotionEvent.ACTION_UP || e.getAction() == MotionEvent.ACTION_CANCEL) {
                pressed = false;
                setScaleX(1f);
                setScaleY(1f);
                invalidate();
            }
            return super.onTouchEvent(e);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            textPaint.setTypeface(P5Theme.condensedBold());
            textPaint.setTextSize(12.5f * d);
            float lw = textPaint.measureText(label);
            textPaint.setTypeface(P5Theme.monoBold());
            textPaint.setTextSize(10.5f * d);
            float cw = textPaint.measureText(counterText);
            float keyExtra = showKeyBadge ? 24f * d : 0f;
            int w = Math.round(14 * d + keyExtra + 18 * d + 8 * d + lw + 10 * d + cw + 14 * d + 14 * d);
            int h = Math.round(38 * d);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float r = 10f * d;
            float sh = 3f * d;

            // Offset hard drop shadow (rounded)
            rect.set(sh, sh, w, h);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawRoundRect(rect, r, r, paint);

            // Main rounded body
            float bw = w - sh;
            float bh = h - sh;
            rect.set(1f * d, 1f * d, bw, bh);
            paint.setColor(pressed ? P5Theme.P5_RED : (controllerFocused ? P5Theme.P5_DEEP_RED : P5Theme.INK_ELEVATED));
            c.drawRoundRect(rect, r, r, paint);

            // Clipped left diagonal crimson accent bar inside the rounded silhouette
            int save = c.save();
            clipPath.reset();
            clipPath.addRoundRect(rect, r, r, Path.Direction.CW);
            c.clipPath(clipPath);
            slashPath.reset();
            slashPath.moveTo(0, 0);
            slashPath.lineTo(14f * d, 0);
            slashPath.lineTo(6f * d, bh);
            slashPath.lineTo(0, bh);
            slashPath.close();
            paint.setColor(pressed ? P5Theme.INK_BLACK : P5Theme.P5_RED);
            c.drawPath(slashPath, paint);
            c.restoreToCount(save);

            // Crisp rounded border
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth((controllerFocused || pressed) ? 2.2f * d : 1.7f * d);
            paint.setColor(controllerFocused ? P5Theme.ACID_YELLOW : P5Theme.PAPER_WHITE);
            c.drawRoundRect(rect, r, r, paint);

            // Vector trophy cup icon (preceded by [Y] keycap when controller is active)
            float ix = 14f * d;
            if (showKeyBadge) {
                float kSz = 18f * d;
                float kTop = (bh - kSz) * 0.5f;
                rect.set(ix, kTop, ix + kSz, kTop + kSz);
                pillPaint.setStyle(Paint.Style.FILL);
                pillPaint.setColor(P5Theme.ACID_YELLOW);
                c.drawRoundRect(rect, 4f * d, 4f * d, pillPaint);

                textPaint.setTypeface(P5Theme.condensedBold());
                textPaint.setTextSize(10.5f * d);
                textPaint.setTextAlign(Paint.Align.CENTER);
                textPaint.setColor(P5Theme.INK_BLACK);
                Paint.FontMetrics kfm = textPaint.getFontMetrics();
                float kBase = (kTop + kTop + kSz) * 0.5f - (kfm.ascent + kfm.descent) * 0.5f;
                c.drawText("Y", ix + kSz * 0.5f, kBase, textPaint);
                ix += 24f * d;
            }
            float iy = (bh - 16f * d) * 0.5f;
            int iconColor = pressed ? P5Theme.PAPER_WHITE : P5Theme.ACID_YELLOW;
            drawMiniTrophy(c, ix, iy, 16f * d, iconColor, paint, cupPath);

            // Label
            textPaint.setTypeface(P5Theme.condensedBold());
            textPaint.setTextSize(12.5f * d);
            textPaint.setTextAlign(Paint.Align.LEFT);
            textPaint.setColor(P5Theme.PAPER_WHITE);
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float tx = ix + 22f * d;
            float base = bh * 0.5f - (fm.ascent + fm.descent) * 0.5f;
            c.drawText(label, tx, base, textPaint);

            // Rounded counter pill on the right
            float lw = textPaint.measureText(label);
            textPaint.setTypeface(P5Theme.monoBold());
            textPaint.setTextSize(10.5f * d);
            float cw = textPaint.measureText(counterText);
            float pillL = tx + lw + 9f * d;
            float pillR = pillL + cw + 12f * d;
            float pillT = (bh - 20f * d) * 0.5f;
            float pillB = pillT + 20f * d;
            rect.set(pillL, pillT, pillR, pillB);
            pillPaint.setStyle(Paint.Style.FILL);
            pillPaint.setColor(pressed ? P5Theme.INK_BLACK : P5Theme.P5_RED);
            c.drawRoundRect(rect, 6f * d, 6f * d, pillPaint);

            Paint.FontMetrics cfm = textPaint.getFontMetrics();
            float cbase = (pillT + pillB) * 0.5f - (cfm.ascent + cfm.descent) * 0.5f;
            textPaint.setColor(pressed ? P5Theme.ACID_YELLOW : P5Theme.PAPER_WHITE);
            c.drawText(counterText, pillL + 6f * d, cbase, textPaint);
        }
    }

    static void drawMiniTrophy(Canvas c, float x, float y, float s, int color, Paint p, Path path) {
        p.setStyle(Paint.Style.FILL);
        p.setColor(color);
        // Cup bowl
        path.reset();
        path.moveTo(x + s * 0.22f, y + s * 0.12f);
        path.lineTo(x + s * 0.78f, y + s * 0.12f);
        path.lineTo(x + s * 0.68f, y + s * 0.56f);
        path.lineTo(x + s * 0.50f, y + s * 0.66f);
        path.lineTo(x + s * 0.32f, y + s * 0.56f);
        path.close();
        c.drawPath(path, p);
        // Stem + base
        c.drawRect(x + s * 0.43f, y + s * 0.64f, x + s * 0.57f, y + s * 0.80f, p);
        c.drawRect(x + s * 0.28f, y + s * 0.80f, x + s * 0.72f, y + s * 0.92f, p);
        // Handles
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(Math.max(1.2f, s * 0.10f));
        c.drawArc(x + s * 0.06f, y + s * 0.18f, x + s * 0.34f, y + s * 0.46f, 90, 180, false, p);
        c.drawArc(x + s * 0.66f, y + s * 0.18f, x + s * 0.94f, y + s * 0.46f, -90, 180, false, p);
        p.setStyle(Paint.Style.FILL);
    }

    // ---- 16. Rounded Achievement Icon View (Bitmap or Tiered Vector Trophy) ----

    static final class TrophyIconView extends View {
        private android.graphics.Bitmap bitmap;
        private int accentColor = P5Theme.ACID_YELLOW;
        private boolean unlocked = false;
        private int tier = -1;
        private int emblemKind = 0;
        private boolean masked = false;
        private boolean sharpMode = false;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint bmpPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private final Paint qPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path clipPath = new Path();
        private final Path slashPath = new Path();
        private final Path trophyPath = new Path();
        private final RectF rect = new RectF();
        private static ColorMatrixColorFilter sLockedFilter;

        TrophyIconView(Context context) {
            super(context);
            ensureLockedFilter();
        }

        static ColorMatrixColorFilter ensureLockedFilter() {
            if (sLockedFilter == null) {
                ColorMatrix cm = new ColorMatrix();
                cm.setSaturation(0.30f);
                sLockedFilter = new ColorMatrixColorFilter(cm);
            }
            return sLockedFilter;
        }

        void setSharpMode(boolean sharp) {
            if (this.sharpMode != sharp) {
                this.sharpMode = sharp;
                invalidate();
            }
        }

        void setIcon(android.graphics.Bitmap bmp, int accentColor, boolean unlocked) {
            setIcon(bmp, accentColor, unlocked, -1, 0);
        }

        void setIcon(android.graphics.Bitmap bmp, int accentColor, boolean unlocked, int tier, int emblemKind) {
            setIcon(bmp, accentColor, unlocked, tier, emblemKind, false);
        }

        void setIcon(android.graphics.Bitmap bmp, int accentColor, boolean unlocked, int tier, int emblemKind,
                     boolean masked) {
            this.bitmap = bmp;
            this.accentColor = accentColor;
            this.unlocked = unlocked;
            this.tier = tier;
            this.emblemKind = emblemKind;
            this.masked = masked;
            invalidate();
        }

        static int blendColor(int c, float factor) {
            int r = Math.min(255, Math.round(Color.red(c) * factor));
            int g = Math.min(255, Math.round(Color.green(c) * factor));
            int b = Math.min(255, Math.round(Color.blue(c) * factor));
            return Color.rgb(r, g, b);
        }

        static void drawEmblemGlyph(Canvas c, float cx, float cy, float r, int emblemKind, int color,
                                    Paint paint, Path trophyPath) {
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(color);
            trophyPath.reset();
            if (emblemKind == 0) {
                // Crown
                trophyPath.moveTo(cx - r, cy + r * 0.55f);
                trophyPath.lineTo(cx - r * 0.90f, cy - r * 0.55f);
                trophyPath.lineTo(cx - r * 0.35f, cy - r * 0.02f);
                trophyPath.lineTo(cx, cy - r * 0.72f);
                trophyPath.lineTo(cx + r * 0.35f, cy - r * 0.02f);
                trophyPath.lineTo(cx + r * 0.90f, cy - r * 0.55f);
                trophyPath.lineTo(cx + r, cy + r * 0.55f);
                trophyPath.close();
                c.drawPath(trophyPath, paint);
            } else if (emblemKind == 1) {
                // Diamond / Palace jewel
                trophyPath.moveTo(cx, cy - r);
                trophyPath.lineTo(cx + r * 0.85f, cy);
                trophyPath.lineTo(cx, cy + r);
                trophyPath.lineTo(cx - r * 0.85f, cy);
                trophyPath.close();
                c.drawPath(trophyPath, paint);
            } else if (emblemKind == 2) {
                // Stylized mask chevron
                trophyPath.moveTo(cx, cy - r * 0.65f);
                trophyPath.lineTo(cx + r, cy - r * 0.20f);
                trophyPath.lineTo(cx + r * 0.65f, cy + r * 0.70f);
                trophyPath.lineTo(cx, cy + r * 0.30f);
                trophyPath.lineTo(cx - r * 0.65f, cy + r * 0.70f);
                trophyPath.lineTo(cx - r, cy - r * 0.20f);
                trophyPath.close();
                c.drawPath(trophyPath, paint);
            } else if (emblemKind == 3) {
                // Velvet arcane twin-triangle (hourglass)
                trophyPath.moveTo(cx - r * 0.80f, cy - r * 0.75f);
                trophyPath.lineTo(cx + r * 0.80f, cy - r * 0.75f);
                trophyPath.lineTo(cx, cy + r * 0.15f);
                trophyPath.close();
                c.drawPath(trophyPath, paint);
                trophyPath.reset();
                trophyPath.moveTo(cx, cy - r * 0.15f);
                trophyPath.lineTo(cx + r * 0.80f, cy + r * 0.75f);
                trophyPath.lineTo(cx - r * 0.80f, cy + r * 0.75f);
                trophyPath.close();
                c.drawPath(trophyPath, paint);
            } else {
                // 4-point P5 star
                for (int i = 0; i < 8; i++) {
                    double ang = i * (Math.PI / 4.0) - Math.PI / 2.0;
                    float rad = (i % 2 == 0) ? r : r * 0.38f;
                    float px = cx + (float) (Math.cos(ang) * rad);
                    float py = cy + (float) (Math.sin(ang) * rad);
                    if (i == 0) trophyPath.moveTo(px, py);
                    else trophyPath.lineTo(px, py);
                }
                trophyPath.close();
                c.drawPath(trophyPath, paint);
            }
        }

        static void drawTrophyTile(Canvas c, float l, float t, float r, float b, float density,
                                   boolean sharp, android.graphics.Bitmap bmp, int accentColor,
                                   boolean unlocked, int emblemKind, boolean masked,
                                   Paint paint, Paint bmpPaint, Paint qPaint,
                                   Path clipPath, Path slashPath, Path trophyPath, RectF rect) {
            float w = r - l;
            float h = b - t;
            if (w <= 0f || h <= 0f) return;
            float corner = sharp ? 0f : 8f * density;
            rect.set(l, t, r, b);

            paint.setStyle(Paint.Style.FILL);
            paint.setColor(unlocked ? P5Theme.INK_ELEVATED : Color.rgb(20, 20, 27));
            if (sharp) c.drawRect(rect, paint);
            else c.drawRoundRect(rect, corner, corner, paint);

            int save = c.save();
            if (sharp) {
                c.clipRect(rect);
            } else {
                clipPath.reset();
                clipPath.addRoundRect(rect, corner, corner, Path.Direction.CW);
                c.clipPath(clipPath);
            }

            if (masked) {
                slashPath.reset();
                slashPath.moveTo(l + w * 0.14f, b);
                slashPath.lineTo(l + w * 0.50f, t);
                slashPath.lineTo(l + w * 0.86f, t);
                slashPath.lineTo(l + w * 0.50f, b);
                slashPath.close();
                paint.setColor(Color.argb(80, 228, 0, 18));
                c.drawPath(slashPath, paint);

                qPaint.setTypeface(P5Theme.displayBold());
                qPaint.setTextAlign(Paint.Align.CENTER);
                qPaint.setTextSize(Math.min(w, h) * 0.56f);
                qPaint.setColor(P5Theme.MUTED_TEXT);
                Paint.FontMetrics fm = qPaint.getFontMetrics();
                float qy = (t + b) * 0.5f - (fm.ascent + fm.descent) * 0.5f;
                c.drawText("?", (l + r) * 0.5f, qy, qPaint);
            } else if (bmp != null && !bmp.isRecycled()) {
                bmpPaint.setColorFilter(unlocked ? null : ensureLockedFilter());
                bmpPaint.setAlpha(unlocked ? 255 : 165);
                c.drawBitmap(bmp, null, rect, bmpPaint);
            } else {
                slashPath.reset();
                slashPath.moveTo(l + w * 0.12f, b);
                slashPath.lineTo(l + w * 0.52f, t);
                slashPath.lineTo(l + w * 0.90f, t);
                slashPath.lineTo(l + w * 0.50f, b);
                slashPath.close();
                int bgTint = (emblemKind == 3) ? Color.rgb(34, 62, 168) : accentColor;
                paint.setColor(Color.argb(unlocked ? 120 : 65,
                        Color.red(bgTint), Color.green(bgTint), Color.blue(bgTint)));
                c.drawPath(slashPath, paint);

                float sz = Math.min(w, h) * 0.74f;
                int col = unlocked ? accentColor : blendColor(accentColor, 0.70f);
                float ox = l + (w - sz) * 0.5f;
                float oy = t + (h - sz) * 0.5f;
                drawMiniTrophy(c, ox, oy, sz, col, paint, trophyPath);

                paint.setColor(Color.argb(unlocked ? 115 : 65, 255, 255, 255));
                c.drawRect(ox + sz * 0.30f, oy + sz * 0.17f, ox + sz * 0.38f, oy + sz * 0.48f, paint);

                int innerCol = unlocked ? P5Theme.INK_BLACK : Color.argb(215, 16, 16, 22);
                drawEmblemGlyph(c, ox + sz * 0.50f, oy + sz * 0.34f, sz * 0.15f, emblemKind, innerCol, paint, trophyPath);
            }
            c.restoreToCount(save);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth((unlocked ? 1.8f : 1.3f) * density);
            paint.setColor(unlocked ? accentColor : blendColor(accentColor, 0.52f));
            if (sharp) c.drawRect(rect, paint);
            else c.drawRoundRect(rect, corner, corner, paint);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            drawTrophyTile(c, 1f * d, 1f * d, w - 1f * d, h - 1f * d, d, sharpMode, bitmap,
                    accentColor, unlocked, emblemKind, masked,
                    paint, bmpPaint, qPaint, clipPath, slashPath, trophyPath, rect);
        }
    }

    // ---- 17. Compact Dual-Identity P5R Calling-Card Achievement Toast (shared by Preview & JNI Vulkan) ----

    static void drawPMedalCoin(Canvas c, float cx, float cy, float r, Paint paint, Paint textPaint) {
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(P5Theme.INK_BLACK);
        c.drawCircle(cx + r * 0.14f, cy + r * 0.14f, r, paint);
        paint.setColor(P5Theme.ACID_YELLOW);
        c.drawCircle(cx, cy, r, paint);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(Math.max(1f, r * 0.22f));
        paint.setColor(P5Theme.INK_BLACK);
        c.drawCircle(cx, cy, r * 0.88f, paint);

        textPaint.setTypeface(P5Theme.posterDisplay());
        textPaint.setTextAlign(Paint.Align.CENTER);
        textPaint.setTextSize(r * 1.48f);
        textPaint.setColor(P5Theme.INK_BLACK);
        Paint.FontMetrics fm = textPaint.getFontMetrics();
        c.drawText("P", cx, cy - (fm.ascent + fm.descent) * 0.5f, textPaint);
        textPaint.setTextAlign(Paint.Align.LEFT);
    }

    static final class AchievementToastView extends View {
        private String badge = "GOLD TROPHY";
        private String title = "Journey Completed";
        private String subtitle = "GOLD";
        private int accentColor = P5Theme.ACID_YELLOW;
        private boolean isThievesDen = false;
        private int emblemKind = 0;
        private android.graphics.Bitmap awardBmp;
        private float scaleFactor = 1.0f;

        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint bmpPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private final Paint qPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final TextPaint titlePaint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        private final Paint badgePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint subPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path platePath = new Path();
        private final Path bandPath = new Path();
        private final Path tagPath = new Path();
        private final Path clipPath = new Path();
        private final Path slashPath = new Path();
        private final Path trophyPath = new Path();
        private final RectF rect = new RectF();

        AchievementToastView(Context context) {
            super(context);
            P5Theme.initFonts(context);
            configureToastPaints(badgePaint, titlePaint, subPaint);
        }

        private static void configureToastPaints(Paint badgePaint, TextPaint titlePaint, Paint subPaint) {
            badgePaint.setTypeface(P5Theme.posterDisplay());
            badgePaint.setTextAlign(Paint.Align.LEFT);
            if (android.os.Build.VERSION.SDK_INT >= 21) badgePaint.setLetterSpacing(0.08f);
            titlePaint.setTypeface(P5Theme.titleCondensed());
            titlePaint.setTextAlign(Paint.Align.LEFT);
            subPaint.setTypeface(P5Theme.posterDisplay());
            subPaint.setTextAlign(Paint.Align.LEFT);
            if (android.os.Build.VERSION.SDK_INT >= 21) subPaint.setLetterSpacing(0.06f);
        }

        void setScaleMode(String mode) {
            float next = "small".equals(mode) ? 0.82f : ("large".equals(mode) ? 1.18f : 1.0f);
            if (Math.abs(next - this.scaleFactor) > 0.01f) {
                this.scaleFactor = next;
                requestLayout();
                invalidate();
            }
        }

        void setContent(String badge, String title, String subtitle, int accentColor,
                        boolean isThievesDen, int emblemKind, android.graphics.Bitmap awardBmp) {
            this.badge = badge == null ? "" : badge;
            this.title = title == null ? "" : title;
            this.subtitle = subtitle == null ? "" : subtitle;
            this.accentColor = accentColor;
            this.isThievesDen = isThievesDen;
            this.emblemKind = emblemKind;
            this.awardBmp = awardBmp;
            requestLayout();
            invalidate();
        }

        private static float measureToastWidth(float d, String badge, String title, String subtitle,
                                               boolean isThievesDen, Paint badgePaint,
                                               TextPaint titlePaint, Paint subPaint,
                                               float minW, float maxW) {
            String bUp = badge.toUpperCase(java.util.Locale.ROOT);
            badgePaint.setTextSize(9.2f * d);
            float bw = badgePaint.measureText(bUp) + 12f * d;

            titlePaint.setTextSize(12.2f * d);
            float tw = titlePaint.measureText(title);

            subPaint.setTextSize(9.0f * d);
            float sw = subPaint.measureText(subtitle.toUpperCase(java.util.Locale.ROOT))
                    + (isThievesDen ? 15f * d : 0f);

            float textMax = Math.max(bw, Math.max(tw, sw));
            return Math.max(minW, Math.min(maxW, textMax + 79f * d));
        }

        private static void drawToastTextStack(Canvas c, float tx, float availW, float topY, float botY, float d,
                                               boolean compact, String badge, String title, String subtitle,
                                               int accentColor, boolean isThievesDen,
                                               Paint paint, Paint qPaint, Paint badgePaint,
                                               TextPaint titlePaint, Paint subPaint, Path tagPath) {
            int badgeCol = isThievesDen ? P5Theme.P5_RED : accentColor;
            boolean bright = (Color.red(badgeCol) * 299 + Color.green(badgeCol) * 587 + Color.blue(badgeCol) * 114) > 110000;

            String bUp = badge.toUpperCase(java.util.Locale.ROOT);
            badgePaint.setTextSize((compact ? 8.4f : 9.1f) * d);
            float bw = Math.min(availW, badgePaint.measureText(bUp) + 10f * d);
            float tagH = (compact ? 10.6f : 12.0f) * d;
            float tagT = topY + (compact ? 3.2f : 4.2f) * d;
            float tagB = tagT + tagH;
            P5Theme.setSlantedQuad(tagPath, tx, tagT, tx + bw, tagB, 3f * d, 3f * d);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(badgeCol);
            c.drawPath(tagPath, paint);

            badgePaint.setColor(bright ? P5Theme.INK_BLACK : P5Theme.PAPER_WHITE);
            Paint.FontMetrics bfm = badgePaint.getFontMetrics();
            c.drawText(bUp, tx + 5f * d, (tagT + tagB) * 0.5f - (bfm.ascent + bfm.descent) * 0.5f, badgePaint);

            titlePaint.setTextSize((compact ? 12.2f : 13f) * d);
            titlePaint.setColor(P5Theme.PAPER_WHITE);
            String ellTitle = TextUtils.ellipsize(title, titlePaint, availW, TextUtils.TruncateAt.END).toString();
            Paint.FontMetrics tfm = titlePaint.getFontMetrics();
            float tMid = (tagB + (botY - (compact ? 11.5f : 13f) * d)) * 0.5f + 0.8f * d;
            c.drawText(ellTitle, tx, tMid - (tfm.ascent + tfm.descent) * 0.5f, titlePaint);

            String subUp = subtitle.toUpperCase(java.util.Locale.ROOT);
            subPaint.setTextSize((compact ? 8.8f : 9.5f) * d);
            subPaint.setColor(isThievesDen ? P5Theme.ACID_YELLOW : P5Theme.MUTED_TEXT);
            float sx = tx;
            float sMidY = botY - (compact ? 6.2f : 7.2f) * d;
            if (isThievesDen) {
                float cr = (compact ? 4.0f : 4.5f) * d;
                drawPMedalCoin(c, sx + cr, sMidY, cr, paint, qPaint);
                sx += cr * 2f + 3.8f * d;
            }
            Paint.FontMetrics sfm = subPaint.getFontMetrics();
            c.drawText(subUp, sx, sMidY - (sfm.ascent + sfm.descent) * 0.5f, subPaint);
        }

        private static void drawToastCanvas(Canvas c, float w, float h, float d,
                                            String badge, String title, String subtitle,
                                            int accentColor, boolean isThievesDen,
                                            int emblemKind, android.graphics.Bitmap awardBmp,
                                            Paint paint, Paint bmpPaint, Paint qPaint,
                                            Paint badgePaint, TextPaint titlePaint, Paint subPaint,
                                            Path platePath, Path bandPath, Path tagPath, Path clipPath,
                                            Path slashPath, Path trophyPath, RectF rect) {
            // P5 Cut-Out Overhang Sticker (slim sharp ribbon + tilted badge breaking out left/top/bottom)
            float skew = 7f * d;
            float sh = 2.8f * d;
            float l = 16f * d;
            float t = 7.5f * d;
            float r = w - 4.5f * d;
            float b = h - 7.5f * d;

            P5Theme.setSlantedQuad(platePath, l + sh + 1.4f * d, t + sh + 1.4f * d,
                    r + sh + 1.4f * d, b + sh + 1.4f * d, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(isThievesDen ? P5Theme.P5_RED : accentColor);
            c.drawPath(platePath, paint);

            P5Theme.setSlantedQuad(platePath, l + sh, t + sh, r + sh, b + sh, skew, skew);
            paint.setColor(Color.argb(232, 10, 10, 12));
            c.drawPath(platePath, paint);

            P5Theme.setSlantedQuad(platePath, l, t, r, b, skew, skew);
            paint.setColor(isThievesDen ? Color.argb(246, 26, 10, 14) : Color.argb(244, 10, 10, 14));
            c.drawPath(platePath, paint);

            int save = c.save();
            c.clipPath(platePath);
            // Subtle graphic accent slashes near far right edge
            paint.setColor(isThievesDen ? Color.argb(140, 228, 0, 18) : Color.rgb(24, 24, 34));
            bandPath.reset();
            bandPath.moveTo(r - 19f * d, t);
            bandPath.lineTo(r - 10f * d, t);
            bandPath.lineTo(r - skew - 10f * d, b);
            bandPath.lineTo(r - skew - 19f * d, b);
            bandPath.close();
            c.drawPath(bandPath, paint);
            if (isThievesDen) {
                paint.setColor(Color.argb(95, 255, 230, 0));
                bandPath.reset();
                bandPath.moveTo(r - 8f * d, t);
                bandPath.lineTo(r - 4.5f * d, t);
                bandPath.lineTo(r - skew - 4.5f * d, b);
                bandPath.lineTo(r - skew - 8f * d, b);
                bandPath.close();
                c.drawPath(bandPath, paint);
            }
            c.restoreToCount(save);

            // Outer Paper-White outline on slim ribbon
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.8f * d);
            paint.setColor(P5Theme.PAPER_WHITE);
            c.drawPath(platePath, paint);

            // Text inside slim ribbon
            float tx = 53f * d;
            float availW = Math.max(36f * d, (r - skew * 0.55f - 9f * d) - tx);
            drawToastTextStack(c, tx, availW, t + 1f * d, b - 1f * d, d, true,
                    badge, title, subtitle, accentColor, isThievesDen,
                    paint, qPaint, badgePaint, titlePaint, subPaint, tagPath);

            // Rotated (-6 deg) cut-paper overhang sticker breaking past left/top/bottom of ribbon
            float scx = 26f * d;
            float scy = h * 0.5f;
            float stSz = 38f * d;
            float half = stSz * 0.5f;
            int rotSave = c.save();
            c.translate(scx, scy);
            c.rotate(-6f);

            // Hard offset drop shadow behind sticker
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.argb(230, 10, 10, 12));
            c.drawRect(-half + 2.8f * d, -half + 2.8f * d, half + 2.8f * d, half + 2.8f * d, paint);

            // Heavy Paper-White cut-paper sticker frame
            paint.setColor(P5Theme.PAPER_WHITE);
            c.drawRect(-half - 2.2f * d, -half - 2.2f * d, half + 2.2f * d, half + 2.2f * d, paint);

            int tileAccent = isThievesDen ? P5Theme.ACID_YELLOW : accentColor;
            TrophyIconView.drawTrophyTile(c, -half, -half, half, half,
                    d, true, isThievesDen ? awardBmp : null, tileAccent, true,
                    isThievesDen ? 4 : emblemKind, false,
                    paint, bmpPaint, qPaint, clipPath, slashPath, trophyPath, rect);

            c.restoreToCount(rotSave);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float baseD = P5Theme.dp(getContext(), 1f);
            float d = baseD * scaleFactor;
            int screenW = getResources().getDisplayMetrics().widthPixels;
            float minW = 194f * d;
            float maxW = Math.min(316f * d, Math.max(minW, screenW - 36f * baseD));
            int w = Math.round(measureToastWidth(d, badge, title, subtitle, isThievesDen,
                    badgePaint, titlePaint, subPaint, minW, maxW));
            int h = Math.round(56f * d);
            setMeasuredDimension(resolveSize(w, wSpec), h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f) * scaleFactor;
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            drawToastCanvas(c, w, h, d, badge, title, subtitle, accentColor, isThievesDen, emblemKind, awardBmp,
                    paint, bmpPaint, qPaint, badgePaint, titlePaint, subPaint,
                    platePath, bandPath, tagPath, clipPath, slashPath, trophyPath, rect);
        }
    }

    /** Called via JNI from runtime/src/platform_android.cpp to render the in-game toast identically to TEST preview. */
    public static int[] renderToastPixels(Context ctx, String badge, String title, String subtitle,
                                          int accentColor, boolean isThievesDen, int emblemKind,
                                          String iconPath, int maxW, int maxH) {
        if (ctx == null || maxW < 64 || maxH < 32) return null;
        android.graphics.Bitmap outBmp = null;
        android.graphics.Bitmap awardBmp = null;
        try {
            P5Theme.initFonts(ctx);
            float d = maxH / 56.0f;
            Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
            Paint bmpPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
            Paint qPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            Paint badgePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            TextPaint titlePaint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
            Paint subPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
            AchievementToastView.configureToastPaints(badgePaint, titlePaint, subPaint);

            String b = badge == null ? "" : badge;
            String t = title == null ? "" : title;
            String s = subtitle == null ? "" : subtitle;
            float minW = Math.min(maxW, 194f * d);
            int w = Math.round(AchievementToastView.measureToastWidth(
                    d, b, t, s, isThievesDen, badgePaint, titlePaint, subPaint, minW, (float) maxW));
            w = Math.max(64, Math.min(maxW, w));
            int h = maxH;

            if (isThievesDen && iconPath != null && !iconPath.isEmpty()) {
                java.io.File f = new java.io.File(iconPath);
                if (f.canRead()) {
                    awardBmp = android.graphics.BitmapFactory.decodeFile(iconPath);
                }
            }

            outBmp = android.graphics.Bitmap.createBitmap(w, h, android.graphics.Bitmap.Config.ARGB_8888);
            Canvas c = new Canvas(outBmp);
            AchievementToastView.drawToastCanvas(
                    c, w, h, d, b, t, s, accentColor, isThievesDen, emblemKind, awardBmp,
                    paint, bmpPaint, qPaint, badgePaint, titlePaint, subPaint,
                    new Path(), new Path(), new Path(), new Path(),
                    new Path(), new Path(), new RectF());

            int count = w * h;
            int[] argb = new int[count];
            outBmp.getPixels(argb, 0, w, 0, 0, w, h);

            int[] packed = new int[2 + count];
            packed[0] = w;
            packed[1] = h;
            for (int i = 0; i < count; i++) {
                int p = argb[i];
                int a = (p >>> 24) & 0xFF;
                if (a == 0) {
                    packed[2 + i] = 0;
                } else {
                    int r = (p >>> 16) & 0xFF;
                    int g = (p >>> 8) & 0xFF;
                    int bl = p & 0xFF;
                    int pr = (r * a + 127) / 255;
                    int pg = (g * a + 127) / 255;
                    int pb = (bl * a + 127) / 255;
                    packed[2 + i] = (a << 24) | (pb << 16) | (pg << 8) | pr;
                }
            }
            return packed;
        } catch (Throwable ignored) {
            return null;
        } finally {
            if (awardBmp != null && !awardBmp.isRecycled()) awardBmp.recycle();
            if (outBmp != null && !outBmp.isRecycled()) outBmp.recycle();
        }
    }

    // ---- 17b. Compact Slanted Vector Gear Button (Popup Settings trigger) ----

    static final class SlantedGearButton extends View {
        private boolean pressed = false;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private final Path shadowPoly = new Path();

        SlantedGearButton(Context context) {
            super(context);
            setClickable(true);
            setFocusable(false);
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (!isEnabled()) return false;
            if (e.getAction() == MotionEvent.ACTION_DOWN) {
                pressed = true;
                setScaleX(0.94f);
                setScaleY(0.94f);
                invalidate();
            } else if (e.getAction() == MotionEvent.ACTION_UP || e.getAction() == MotionEvent.ACTION_CANCEL) {
                pressed = false;
                setScaleX(1f);
                setScaleY(1f);
                invalidate();
            }
            return super.onTouchEvent(e);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            int w = MeasureSpec.getMode(wSpec) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(wSpec) : Math.round(32 * d);
            int h = MeasureSpec.getMode(hSpec) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(hSpec) : Math.round(30 * d);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float sh = pressed ? 1f * d : 2f * d;
            float skew = 5f * d;
            float l = 1f * d, t = 1f * d, r = w - 2.5f * d, b = h - 2.5f * d;

            P5Theme.setSlantedQuad(shadowPoly, l + sh, t + sh, r + sh, b + sh, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(shadowPoly, paint);

            P5Theme.setSlantedQuad(poly, l, t, r, b, skew, skew);
            paint.setColor(pressed ? P5Theme.P5_RED : P5Theme.PAPER_WHITE);
            c.drawPath(poly, paint);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.5f * d);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(poly, paint);

            // Crisp custom vector 8-tooth gear icon
            float cx = (l + r) * 0.5f;
            float cy = (t + b) * 0.5f;
            int gearCol = pressed ? P5Theme.PAPER_WHITE : P5Theme.INK_BLACK;
            int holeCol = pressed ? P5Theme.P5_RED : P5Theme.PAPER_WHITE;
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(gearCol);
            for (int i = 0; i < 8; i++) {
                c.save();
                c.translate(cx, cy);
                c.rotate(i * 45f);
                c.drawRect(-1.55f * d, -7.2f * d, 1.55f * d, -4.0f * d, paint);
                c.restore();
            }
            c.drawCircle(cx, cy, 5.2f * d, paint);
            paint.setColor(holeCol);
            c.drawCircle(cx, cy, 2.2f * d, paint);
        }
    }

    // ---- 18. Fixed-Width Slanted Sort Button (custom 3-bar vector icon, no "v") ----

    static final class SlantedSortButton extends View {
        private String label = "UNLOCKED";
        private boolean pressed = false;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private final Path shadowPoly = new Path();

        SlantedSortButton(Context context, String label) {
            super(context);
            this.label = label == null ? "" : label;
            setClickable(true);
            setFocusable(false);
            textPaint.setTypeface(P5Theme.condensedBold());
            textPaint.setTextAlign(Paint.Align.LEFT);
        }

        void setLabel(String text) {
            String next = text == null ? "" : text;
            if (!next.equals(this.label)) {
                this.label = next;
                invalidate();
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (!isEnabled()) return false;
            if (e.getAction() == MotionEvent.ACTION_DOWN) {
                pressed = true;
                setScaleX(0.96f);
                setScaleY(0.96f);
                invalidate();
            } else if (e.getAction() == MotionEvent.ACTION_UP || e.getAction() == MotionEvent.ACTION_CANCEL) {
                pressed = false;
                setScaleX(1f);
                setScaleY(1f);
                invalidate();
            }
            return super.onTouchEvent(e);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            int w = MeasureSpec.getMode(wSpec) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(wSpec) : Math.round(124 * d);
            int h = MeasureSpec.getMode(hSpec) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(hSpec) : Math.round(34 * d);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float sh = pressed ? 1f * d : 2f * d;
            float skew = 6f * d;
            float l = 1f * d, t = 1f * d, r = w - 2.5f * d, b = h - 2.5f * d;

            P5Theme.setSlantedQuad(shadowPoly, l + sh, t + sh, r + sh, b + sh, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(shadowPoly, paint);

            P5Theme.setSlantedQuad(poly, l, t, r, b, skew, skew);
            paint.setColor(pressed ? P5Theme.P5_RED : P5Theme.INK_ELEVATED);
            c.drawPath(poly, paint);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.5f * d);
            paint.setColor(pressed ? P5Theme.PAPER_WHITE : P5Theme.BORDER_SUBTLE);
            c.drawPath(poly, paint);

            // Custom-drawn 3-bar descending sort vector icon in Acid Yellow
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(pressed ? P5Theme.PAPER_WHITE : P5Theme.ACID_YELLOW);
            float ix = l + 13f * d;
            float cy = (t + b) * 0.5f;
            float barH = 2f * d;
            c.drawRect(ix, cy - 5.5f * d, ix + 12f * d, cy - 5.5f * d + barH, paint);
            c.drawRect(ix, cy - 1f * d, ix + 8.5f * d, cy - 1f * d + barH, paint);
            c.drawRect(ix, cy + 3.5f * d, ix + 5f * d, cy + 3.5f * d + barH, paint);

            // Fixed-left bold condensed uppercase sort label
            textPaint.setTextSize(11.5f * d);
            textPaint.setColor(P5Theme.PAPER_WHITE);
            Paint.FontMetrics fm = textPaint.getFontMetrics();
            float base = cy - (fm.ascent + fm.descent) * 0.5f;
            c.drawText(label.toUpperCase(java.util.Locale.ROOT), ix + 18f * d, base, textPaint);
        }
    }

    // ---- 19. Compact Slanted Search Icon Button ----

    static final class SlantedSearchButton extends View {
        private boolean active = false;
        private boolean pressed = false;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private final Path shadowPoly = new Path();

        SlantedSearchButton(Context context) {
            super(context);
            setClickable(true);
            setFocusable(false);
        }

        void setActive(boolean a) {
            if (this.active != a) {
                this.active = a;
                invalidate();
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (!isEnabled()) return false;
            if (e.getAction() == MotionEvent.ACTION_DOWN) {
                pressed = true;
                setScaleX(0.95f);
                setScaleY(0.95f);
                invalidate();
            } else if (e.getAction() == MotionEvent.ACTION_UP || e.getAction() == MotionEvent.ACTION_CANCEL) {
                pressed = false;
                setScaleX(1f);
                setScaleY(1f);
                invalidate();
            }
            return super.onTouchEvent(e);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            int w = MeasureSpec.getMode(wSpec) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(wSpec) : Math.round(40 * d);
            int h = MeasureSpec.getMode(hSpec) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(hSpec) : Math.round(34 * d);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float sh = pressed ? 1f * d : 2f * d;
            float skew = 6f * d;
            float l = 1f * d, t = 1f * d, r = w - 2.5f * d, b = h - 2.5f * d;

            P5Theme.setSlantedQuad(shadowPoly, l + sh, t + sh, r + sh, b + sh, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(shadowPoly, paint);

            P5Theme.setSlantedQuad(poly, l, t, r, b, skew, skew);
            paint.setColor((active || pressed) ? P5Theme.P5_RED : P5Theme.INK_ELEVATED);
            c.drawPath(poly, paint);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.5f * d);
            paint.setColor(active ? P5Theme.PAPER_WHITE : P5Theme.BORDER_SUBTLE);
            c.drawPath(poly, paint);

            // Vector magnifying glass
            float cx = (l + r) * 0.5f - 1.5f * d;
            float cy = (t + b) * 0.5f - 1.5f * d;
            float rad = 5.2f * d;
            paint.setStrokeWidth(2.0f * d);
            paint.setColor(P5Theme.PAPER_WHITE);
            paint.setStrokeCap(Paint.Cap.SQUARE);
            c.drawCircle(cx, cy, rad, paint);
            c.drawLine(cx + rad * 0.72f, cy + rad * 0.72f, cx + rad * 1.48f, cy + rad * 1.48f, paint);
            paint.setStrokeCap(Paint.Cap.BUTT);
        }
    }

    // ---- 20. Left-Rail Slanted Progress Slab ----

    static final class P5ProgressSlabView extends View {
        private String countText = "0 / 53";
        private String metaText = "0%";
        private float frac = 0f;
        private int fillColor = P5Theme.P5_RED;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint countPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint metaPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private final Path shadowPoly = new Path();
        private final Path barPath = new Path();
        private final Path fillPath = new Path();

        P5ProgressSlabView(Context context) {
            super(context);
            countPaint.setTypeface(P5Theme.displayBold());
            countPaint.setTextAlign(Paint.Align.LEFT);
            metaPaint.setTypeface(P5Theme.monoBold());
            metaPaint.setTextAlign(Paint.Align.RIGHT);
        }

        void setProgress(String countText, float frac, String metaText, int fillColor) {
            this.countText = countText == null ? "" : countText;
            this.frac = Math.max(0f, Math.min(1f, frac));
            this.metaText = metaText == null ? "" : metaText;
            this.fillColor = fillColor;
            invalidate();
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            int w = MeasureSpec.getSize(wSpec);
            int h = MeasureSpec.getMode(hSpec) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(hSpec) : Math.round(60 * d);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float skew = 6f * d;
            float sh = 2.5f * d;
            float l = 1f * d, t = 1f * d, r = w - sh - 1f * d, b = h - sh - 1f * d;

            P5Theme.setSlantedQuad(shadowPoly, l + sh, t + sh, r + sh, b + sh, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(shadowPoly, paint);

            P5Theme.setSlantedQuad(poly, l, t, r, b, skew, skew);
            paint.setColor(Color.rgb(20, 20, 27));
            c.drawPath(poly, paint);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.4f * d);
            paint.setColor(P5Theme.BORDER_SUBTLE);
            c.drawPath(poly, paint);

            // Top row: big displayBold count left + Acid-Yellow meta right
            countPaint.setTextSize(19.5f * d);
            countPaint.setColor(P5Theme.PAPER_WHITE);
            Paint.FontMetrics cfm = countPaint.getFontMetrics();
            float cBase = t + 26f * d - (cfm.ascent + cfm.descent) * 0.25f;
            c.drawText(countText, l + 12f * d, cBase, countPaint);

            metaPaint.setTextSize(10f * d);
            metaPaint.setColor(P5Theme.ACID_YELLOW);
            c.drawText(metaText, r - 11f * d, cBase - 2f * d, metaPaint);

            // Bottom sharp slanted progress bar
            float bl = l + 9f * d;
            float br = r - 11f * d;
            float bt = b - 15f * d;
            float bb = b - 7f * d;
            float bSkew = 3.5f * d;
            P5Theme.setSlantedQuad(barPath, bl, bt, br, bb, bSkew, bSkew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(38, 38, 48));
            c.drawPath(barPath, paint);

            if (frac > 0.005f) {
                float usable = Math.max(bSkew + 2f * d, (br - bl) * frac);
                float fr = Math.min(br, bl + usable);
                P5Theme.setSlantedQuad(fillPath, bl, bt, fr, bb, bSkew, bSkew);
                paint.setColor(fillColor);
                c.drawPath(fillPath, paint);
                // Crisp white leading edge tick
                if (frac < 0.99f) {
                    paint.setStyle(Paint.Style.STROKE);
                    paint.setStrokeWidth(1.6f * d);
                    paint.setColor(P5Theme.PAPER_WHITE);
                    c.drawLine(fr, bt, fr - bSkew, bb, paint);
                }
            }
        }
    }

    // ---- 21. Always-Visible Top Pinned Target Calling-Card Strip ----

    static final class P5PinnedStripView extends View {
        private String title = "";
        private String progressText = "";
        private float frac = 0f;
        private boolean done = false;
        private Runnable onOpen;
        private Runnable onUnpin;
        private boolean pressed = false;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint tagPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final TextPaint titlePaint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        private final Paint progPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private final Path shadowPoly = new Path();
        private final Path bladePath = new Path();
        private final Path barPath = new Path();
        private final Path fillPath = new Path();

        P5PinnedStripView(Context context) {
            super(context);
            setClickable(true);
            tagPaint.setTypeface(P5Theme.monoBold());
            tagPaint.setTextAlign(Paint.Align.LEFT);
            titlePaint.setTypeface(P5Theme.condensedBold());
            titlePaint.setTextAlign(Paint.Align.LEFT);
            progPaint.setTypeface(P5Theme.monoBold());
            progPaint.setTextAlign(Paint.Align.RIGHT);
        }

        void setPinned(String title, String progressText, float frac, boolean done) {
            this.title = title == null ? "" : title;
            this.progressText = progressText == null ? "" : progressText;
            this.frac = Math.max(0f, Math.min(1f, frac));
            this.done = done;
            invalidate();
        }

        void setOnStripActionListener(Runnable onOpen, Runnable onUnpin) {
            this.onOpen = onOpen;
            this.onUnpin = onUnpin;
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            float d = P5Theme.dp(getContext(), 1f);
            if (e.getAction() == MotionEvent.ACTION_DOWN) {
                pressed = true;
                invalidate();
                return true;
            } else if (e.getAction() == MotionEvent.ACTION_UP) {
                pressed = false;
                invalidate();
                if (e.getX() >= getWidth() - 36f * d) {
                    if (onUnpin != null) onUnpin.run();
                } else {
                    if (onOpen != null) onOpen.run();
                }
                performClick();
                return true;
            } else if (e.getAction() == MotionEvent.ACTION_CANCEL) {
                pressed = false;
                invalidate();
                return true;
            }
            return super.onTouchEvent(e);
        }

        @Override
        public boolean performClick() {
            return super.performClick();
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            int w = MeasureSpec.getSize(wSpec);
            int h = MeasureSpec.getMode(hSpec) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(hSpec) : Math.round(38 * d);
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float skew = 6f * d;
            float sh = 2f * d;
            float l = 1f * d, t = 1f * d, r = w - sh - 1f * d, b = h - sh - 1f * d;
            float cy = (t + b) * 0.5f;

            P5Theme.setSlantedQuad(shadowPoly, l + sh, t + sh, r + sh, b + sh, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(shadowPoly, paint);

            P5Theme.setSlantedQuad(poly, l, t, r, b, skew, skew);
            paint.setColor(pressed ? Color.rgb(42, 34, 24) : Color.rgb(24, 19, 20));
            c.drawPath(poly, paint);

            // Matched-angle Acid-Yellow left slash
            int save = c.save();
            c.clipPath(poly);
            bladePath.reset();
            bladePath.moveTo(l + skew, t);
            bladePath.lineTo(l + skew + 7f * d, t);
            bladePath.lineTo(l + 7f * d, b);
            bladePath.lineTo(l, b);
            bladePath.close();
            paint.setColor(P5Theme.ACID_YELLOW);
            c.drawPath(bladePath, paint);
            c.restoreToCount(save);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.5f * d);
            paint.setColor(P5Theme.ACID_YELLOW);
            c.drawPath(poly, paint);

            // Left "PINNED" label
            tagPaint.setTextSize(8.5f * d);
            tagPaint.setColor(P5Theme.ACID_YELLOW);
            Paint.FontMetrics tagFm = tagPaint.getFontMetrics();
            float tagBase = cy - (tagFm.ascent + tagFm.descent) * 0.5f;
            float x = l + 15f * d;
            c.drawText("PINNED", x, tagBase, tagPaint);
            x += tagPaint.measureText("PINNED") + 10f * d;

            // Right X unpin button
            float xr = r - 18f * d;
            float xs = 4.5f * d;
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.9f * d);
            paint.setColor(P5Theme.PAPER_WHITE);
            c.drawLine(xr - xs, cy - xs, xr + xs, cy + xs, paint);
            c.drawLine(xr + xs, cy - xs, xr - xs, cy + xs, paint);

            // Divider before X
            paint.setStrokeWidth(1f * d);
            paint.setColor(Color.argb(110, 255, 230, 0));
            c.drawLine(r - 32f * d, t + 6f * d, r - 35f * d, b - 6f * d, paint);

            // Right-side progress text + compact slanted bar
            progPaint.setTextSize(9.5f * d);
            progPaint.setColor(done ? P5Theme.ACID_YELLOW : P5Theme.PAPER_WHITE);
            Paint.FontMetrics pfm = progPaint.getFontMetrics();
            float pBase = cy - (pfm.ascent + pfm.descent) * 0.5f;
            float prX = r - 42f * d;
            c.drawText(progressText, prX, pBase, progPaint);
            float pw = progPaint.measureText(progressText);

            float barR = prX - pw - 8f * d;
            float barL = barR - 64f * d;
            if (barL > x + 60f * d) {
                float bt = cy - 3f * d;
                float bb = cy + 3f * d;
                P5Theme.setSlantedQuad(barPath, barL, bt, barR, bb, 2.5f * d, 2.5f * d);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.rgb(44, 40, 44));
                c.drawPath(barPath, paint);
                if (frac > 0.01f) {
                    float fr = Math.min(barR, barL + Math.max(4f * d, (barR - barL) * frac));
                    P5Theme.setSlantedQuad(fillPath, barL, bt, fr, bb, 2.5f * d, 2.5f * d);
                    paint.setColor(P5Theme.ACID_YELLOW);
                    c.drawPath(fillPath, paint);
                }
            } else {
                barL = prX - pw - 6f * d;
            }

            // Ellipsized title
            float availW = Math.max(24f * d, barL - x - 10f * d);
            titlePaint.setTextSize(12.5f * d);
            titlePaint.setColor(P5Theme.PAPER_WHITE);
            String ell = TextUtils.ellipsize(title, titlePaint, availW, TextUtils.TruncateAt.END).toString();
            Paint.FontMetrics fm = titlePaint.getFontMetrics();
            float base = cy - (fm.ascent + fm.descent) * 0.5f;
            c.drawText(ell, x, base, titlePaint);
        }
    }

    // ---- 22. Full-Width Slanted Platinum Hero Banner ----

    static final class P5PlatinumBannerView extends View {
        private static final int PLAT_CYAN = Color.rgb(124, 232, 255);
        private String title = "All Milestones Earned";
        private String countLabel = "0 / 52";
        private boolean unlocked = false;
        private boolean pinned = false;
        private boolean controllerFocused = false;
        private float frac = 0f;
        private int emblemKind = 0;
        private boolean pressed = false;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint bmpPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private final Paint qPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint tagPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final TextPaint titlePaint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        private final Paint cntPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private final Path shadowPoly = new Path();
        private final Path bladePath = new Path();
        private final Path tagPath = new Path();
        private final Path barPath = new Path();
        private final Path fillPath = new Path();
        private final Path clipPath = new Path();
        private final Path slashPath = new Path();
        private final Path trophyPath = new Path();
        private final RectF rect = new RectF();

        P5PlatinumBannerView(Context context) {
            super(context);
            setClickable(true);
            tagPaint.setTypeface(P5Theme.posterDisplay());
            tagPaint.setTextAlign(Paint.Align.LEFT);
            titlePaint.setTypeface(P5Theme.titleCondensed());
            titlePaint.setTextAlign(Paint.Align.LEFT);
            cntPaint.setTypeface(P5Theme.monoBold());
            cntPaint.setTextAlign(Paint.Align.RIGHT);
        }

        void bind(String title, String countLabel, boolean unlocked, boolean pinned, float frac, int emblemKind,
                  boolean controllerFocused) {
            this.title = title == null ? "" : title;
            this.countLabel = countLabel == null ? "" : countLabel;
            this.unlocked = unlocked;
            this.pinned = pinned;
            this.frac = Math.max(0f, Math.min(1f, frac));
            this.emblemKind = emblemKind;
            this.controllerFocused = controllerFocused;
            invalidate();
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (e.getAction() == MotionEvent.ACTION_DOWN) {
                pressed = true;
                setScaleX(0.985f);
                setScaleY(0.985f);
                invalidate();
            } else if (e.getAction() == MotionEvent.ACTION_UP || e.getAction() == MotionEvent.ACTION_CANCEL) {
                pressed = false;
                setScaleX(1f);
                setScaleY(1f);
                invalidate();
            }
            return super.onTouchEvent(e);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            setMeasuredDimension(MeasureSpec.getSize(wSpec), Math.round(66 * d));
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float skew = 8f * d;
            float sh = 2.5f * d;
            float l = 1f * d, t = 1f * d, r = w - sh - 1f * d, b = h - sh - 1f * d;

            P5Theme.setSlantedQuad(shadowPoly, l + sh, t + sh, r + sh, b + sh, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(shadowPoly, paint);

            P5Theme.setSlantedQuad(poly, l, t, r, b, skew, skew);
            paint.setColor(pressed ? Color.rgb(26, 42, 52)
                    : (controllerFocused ? Color.rgb(28, 38, 48)
                    : (unlocked ? Color.rgb(16, 32, 38) : Color.rgb(18, 22, 30))));
            c.drawPath(poly, paint);

            int save = c.save();
            c.clipPath(poly);
            bladePath.reset();
            bladePath.moveTo(l + skew, t);
            bladePath.lineTo(l + skew + 8f * d, t);
            bladePath.lineTo(l + 8f * d, b);
            bladePath.lineTo(l, b);
            bladePath.close();
            paint.setColor((controllerFocused || pinned) ? P5Theme.ACID_YELLOW : PLAT_CYAN);
            c.drawPath(bladePath, paint);
            c.restoreToCount(save);

            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth((controllerFocused ? 2.6f : (pinned ? 2.1f : 1.7f)) * d);
            paint.setColor((controllerFocused || pinned) ? P5Theme.ACID_YELLOW : PLAT_CYAN);
            c.drawPath(poly, paint);

            // Sharp 46dp Platinum emblem
            float tileSz = 46f * d;
            float tileL = l + 16f * d;
            float tileT = t + ((b - t) - tileSz) * 0.5f;
            TrophyIconView.drawTrophyTile(c, tileL, tileT, tileL + tileSz, tileT + tileSz,
                    d, true, null, PLAT_CYAN, unlocked, emblemKind, false,
                    paint, bmpPaint, qPaint, clipPath, slashPath, trophyPath, rect);

            float tx = tileL + tileSz + 12f * d;
            float tr = r - 16f * d;

            // Skewed PLATINUM tag
            float tagT = t + 11f * d;
            float tagB = tagT + 16f * d;
            tagPaint.setTextSize(8.5f * d);
            float tw = tagPaint.measureText("PLATINUM") + 14f * d;
            P5Theme.setSlantedQuad(tagPath, tx, tagT, tx + tw, tagB, 4f * d, 4f * d);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(PLAT_CYAN);
            c.drawPath(tagPath, paint);
            tagPaint.setColor(P5Theme.INK_BLACK);
            Paint.FontMetrics tagFm = tagPaint.getFontMetrics();
            c.drawText("PLATINUM", tx + 7f * d, (tagT + tagB) * 0.5f - (tagFm.ascent + tagFm.descent) * 0.5f, tagPaint);

            // Right counter
            cntPaint.setTextSize(11.5f * d);
            cntPaint.setColor(unlocked ? P5Theme.ACID_YELLOW : PLAT_CYAN);
            Paint.FontMetrics cfm = cntPaint.getFontMetrics();
            c.drawText(countLabel, tr, (tagT + tagB) * 0.5f - (cfm.ascent + cfm.descent) * 0.5f, cntPaint);
            float cw = cntPaint.measureText(countLabel);

            // Title beside tag
            float titleX = tx + tw + 10f * d;
            float availW = Math.max(40f * d, tr - cw - 12f * d - titleX);
            titlePaint.setTextSize(14.5f * d);
            titlePaint.setColor(P5Theme.PAPER_WHITE);
            String ell = TextUtils.ellipsize(title, titlePaint, availW, TextUtils.TruncateAt.END).toString();
            Paint.FontMetrics tfm = titlePaint.getFontMetrics();
            c.drawText(ell, titleX, (tagT + tagB) * 0.5f - (tfm.ascent + tfm.descent) * 0.5f, titlePaint);

            // Bottom slanted cyan progress bar
            float bt = b - 19f * d;
            float bb = b - 10f * d;
            P5Theme.setSlantedQuad(barPath, tx, bt, tr, bb, 3.5f * d, 3.5f * d);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.rgb(34, 44, 54));
            c.drawPath(barPath, paint);
            if (frac > 0.005f) {
                float fr = Math.min(tr, tx + Math.max(6f * d, (tr - tx) * frac));
                P5Theme.setSlantedQuad(fillPath, tx, bt, fr, bb, 3.5f * d, 3.5f * d);
                paint.setColor(PLAT_CYAN);
                c.drawPath(fillPath, paint);
            }
        }
    }

    // ---- 23. High-Performance Single-View Canvas Achievement Card (for recycled ListView) ----

    static final class P5AchievementCardView extends View {
        private String title = "";
        private String desc = "";
        private String chipLabel = "";
        private String rightBadge = "";
        private String pMedalText = "";
        private String progText = "";
        private float progFrac = 0f;
        private boolean hasProg = false;
        private int accentColor = P5Theme.P5_RED;
        private boolean unlocked = false;
        private boolean pinned = false;
        private android.graphics.Bitmap bmp;
        private int emblemKind = 0;
        private boolean masked = false;
        private boolean isThievesDen = false;
        private boolean controllerFocused = false;
        private boolean pressed = false;

        // Cached ellipsized strings to minimize per-frame allocations
        private float lastW = -1f;
        private String cachedTitle = "";
        private String cachedDesc1 = "";
        private String cachedDesc2 = "";

        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint bmpPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private final Paint qPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final TextPaint titlePaint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        private final TextPaint descPaint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        private final Paint badgePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint chipPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path poly = new Path();
        private final Path shadowPoly = new Path();
        private final Path bladePath = new Path();
        private final Path chipPath = new Path();
        private final Path barPath = new Path();
        private final Path fillPath = new Path();
        private final Path clipPath = new Path();
        private final Path slashPath = new Path();
        private final Path trophyPath = new Path();
        private final RectF rect = new RectF();

        P5AchievementCardView(Context context) {
            super(context);
            setClickable(true);
            titlePaint.setTypeface(P5Theme.titleCondensed());
            titlePaint.setTextAlign(Paint.Align.LEFT);
            descPaint.setTypeface(P5Theme.bodyRegular());
            descPaint.setTextAlign(Paint.Align.LEFT);
            badgePaint.setTypeface(P5Theme.monoBold());
            badgePaint.setTextAlign(Paint.Align.RIGHT);
            chipPaint.setTypeface(P5Theme.posterDisplay());
            chipPaint.setTextAlign(Paint.Align.LEFT);
        }

        void bind(String title, String desc, String chipLabel, String rightBadge,
                  String pMedalText, String progText, float progFrac, boolean hasProg,
                  int accentColor, boolean unlocked, boolean pinned,
                  android.graphics.Bitmap bmp, int emblemKind, boolean masked,
                  boolean isThievesDen, boolean controllerFocused) {
            this.title = title == null ? "" : title;
            this.desc = desc == null ? "" : desc;
            this.chipLabel = chipLabel == null ? "" : chipLabel;
            this.rightBadge = rightBadge == null ? "" : rightBadge;
            this.pMedalText = pMedalText == null ? "" : pMedalText;
            this.progText = progText == null ? "" : progText;
            this.progFrac = Math.max(0f, Math.min(1f, progFrac));
            this.hasProg = hasProg;
            this.accentColor = accentColor;
            this.unlocked = unlocked;
            this.pinned = pinned;
            this.bmp = bmp;
            this.emblemKind = emblemKind;
            this.masked = masked;
            this.isThievesDen = isThievesDen;
            this.controllerFocused = controllerFocused;
            this.lastW = -1f;
            invalidate();
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (e.getAction() == MotionEvent.ACTION_DOWN) {
                pressed = true;
                setScaleX(0.985f);
                setScaleY(0.985f);
                invalidate();
            } else if (e.getAction() == MotionEvent.ACTION_UP || e.getAction() == MotionEvent.ACTION_CANCEL) {
                pressed = false;
                setScaleX(1f);
                setScaleY(1f);
                invalidate();
            }
            return super.onTouchEvent(e);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            float d = P5Theme.dp(getContext(), 1f);
            setMeasuredDimension(MeasureSpec.getSize(wSpec), Math.round(74 * d));
        }

        private void rebuildTextCache(float d, float textW, float badgeReserve) {
            titlePaint.setTextSize(13f * d);
            float titleAvail = Math.max(24f * d, textW - badgeReserve);
            cachedTitle = TextUtils.ellipsize(title, titlePaint, titleAvail, TextUtils.TruncateAt.END).toString();

            descPaint.setTextSize(10.2f * d);
            int fit1 = descPaint.breakText(desc, true, textW, null);
            if (fit1 >= desc.length()) {
                cachedDesc1 = desc;
                cachedDesc2 = "";
            } else {
                // Break on last space for clean wrapping
                int cut = fit1;
                int sp = desc.lastIndexOf(' ', Math.max(0, fit1 - 1));
                if (sp > fit1 / 2) cut = sp;
                cachedDesc1 = desc.substring(0, cut).trim();
                String rest = desc.substring(cut).trim();
                cachedDesc2 = TextUtils.ellipsize(rest, descPaint, textW, TextUtils.TruncateAt.END).toString();
            }
            lastW = textW;
        }

        @Override
        protected void onDraw(Canvas c) {
            float d = P5Theme.dp(getContext(), 1f);
            float w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;

            float skew = 6f * d;
            float sh = 2.5f * d;
            float l = 1f * d, t = 1f * d, r = w - sh - 1f * d, b = h - sh - 1f * d;

            // Hard 0px-blur offset shadow
            P5Theme.setSlantedQuad(shadowPoly, l + sh, t + sh, r + sh, b + sh, skew, skew);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(P5Theme.INK_BLACK);
            c.drawPath(shadowPoly, paint);

            // Sharp slanted card body (crimson-charcoal tint for Thieves Den vs obsidian for Trophies)
            P5Theme.setSlantedQuad(poly, l, t, r, b, skew, skew);
            int bg;
            if (pressed) {
                bg = isThievesDen ? Color.rgb(52, 22, 30) : (unlocked ? Color.rgb(40, 34, 46) : Color.rgb(30, 26, 36));
            } else if (controllerFocused) {
                bg = isThievesDen ? Color.rgb(48, 22, 28) : Color.rgb(34, 34, 48);
            } else if (isThievesDen) {
                bg = unlocked ? Color.rgb(30, 17, 22) : Color.rgb(20, 14, 18);
            } else {
                bg = unlocked ? Color.rgb(23, 23, 32) : Color.rgb(16, 16, 22);
            }
            paint.setColor(bg);
            c.drawPath(poly, paint);

            // Matched-angle left accent blade clipped inside card
            int save = c.save();
            c.clipPath(poly);
            bladePath.reset();
            bladePath.moveTo(l + skew, t);
            bladePath.lineTo(l + skew + 5.5f * d, t);
            bladePath.lineTo(l + 5.5f * d, b);
            bladePath.lineTo(l, b);
            bladePath.close();
            int bladeColor = (controllerFocused || pinned) ? P5Theme.ACID_YELLOW
                    : (unlocked ? accentColor : TrophyIconView.blendColor(accentColor, 0.55f));
            paint.setColor(bladeColor);
            c.drawPath(bladePath, paint);
            c.restoreToCount(save);

            // Crisp border
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth((controllerFocused ? 2.5f : (pinned ? 2.0f : (unlocked ? 1.5f : 1.1f))) * d);
            paint.setColor((controllerFocused || pinned) ? P5Theme.ACID_YELLOW : (unlocked ? accentColor : P5Theme.BORDER_SUBTLE));
            c.drawPath(poly, paint);

            // Sharp 46dp icon tile
            float tileSz = 46f * d;
            float tileL = l + 13f * d;
            float tileT = t + ((b - t) - tileSz) * 0.5f;
            TrophyIconView.drawTrophyTile(c, tileL, tileT, tileL + tileSz, tileT + tileSz,
                    d, true, bmp, accentColor, unlocked, emblemKind, masked,
                    paint, bmpPaint, qPaint, clipPath, slashPath, trophyPath, rect);

            // Text column
            float tx = tileL + tileSz + 9f * d;
            float tr = r - 11f * d;
            float textW = Math.max(24f * d, tr - tx);

            badgePaint.setTextSize(8.5f * d);
            float badgeReserve = rightBadge.isEmpty() ? 0f : (badgePaint.measureText(rightBadge) + 6f * d);
            if (Math.abs(lastW - textW) > 0.5f) {
                rebuildTextCache(d, textW, badgeReserve);
            }

            // Row 1: Title + right Acid-Yellow badge
            titlePaint.setTextSize(13f * d);
            titlePaint.setColor(unlocked ? P5Theme.PAPER_WHITE : (masked ? Color.rgb(156, 156, 168) : Color.rgb(206, 206, 216)));
            Paint.FontMetrics tfm = titlePaint.getFontMetrics();
            float r1y = t + 16f * d - (tfm.ascent + tfm.descent) * 0.20f;
            c.drawText(cachedTitle, tx, r1y, titlePaint);

            if (!rightBadge.isEmpty()) {
                badgePaint.setColor(P5Theme.ACID_YELLOW);
                c.drawText(rightBadge, tr, r1y - 0.5f * d, badgePaint);
            }

            // Row 2: Description (1-2 clean lines)
            descPaint.setTextSize(10.2f * d);
            descPaint.setColor(unlocked ? Color.rgb(203, 203, 214) : Color.rgb(140, 140, 154));
            c.drawText(cachedDesc1, tx, t + 31f * d, descPaint);
            if (!cachedDesc2.isEmpty()) {
                c.drawText(cachedDesc2, tx, t + 43f * d, descPaint);
            }

            // Row 3: Skewed mini chip + optional Gold (P) coin + optional slanted progress bar & count
            float chipT = b - 19f * d;
            float chipB = b - 6.5f * d;
            float chipCy = (chipT + chipB) * 0.5f;
            chipPaint.setTextSize(9.2f * d);
            float cw = chipPaint.measureText(chipLabel) + 10f * d;
            P5Theme.setSlantedQuad(chipPath, tx, chipT, tx + cw, chipB, 3f * d, 3f * d);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(unlocked ? accentColor : Color.rgb(34, 34, 44));
            c.drawPath(chipPath, paint);
            chipPaint.setColor(unlocked ? P5Theme.INK_BLACK : P5Theme.MUTED_TEXT);
            Paint.FontMetrics cfm = chipPaint.getFontMetrics();
            float cBase = chipCy - (cfm.ascent + cfm.descent) * 0.5f;
            c.drawText(chipLabel, tx + 5f * d, cBase, chipPaint);

            float mx = tx + cw + 7f * d;
            if (!pMedalText.isEmpty()) {
                float cr = 4.5f * d;
                drawPMedalCoin(c, mx + cr, chipCy, cr, paint, qPaint);
                mx += cr * 2f + 4f * d;
                chipPaint.setTextSize(9.2f * d);
                chipPaint.setColor(unlocked ? P5Theme.ACID_YELLOW : Color.rgb(166, 166, 178));
                c.drawText(pMedalText, mx, cBase, chipPaint);
                mx += chipPaint.measureText(pMedalText) + 7f * d;
            }

            if (hasProg) {
                badgePaint.setTextSize(8.5f * d);
                badgePaint.setColor(unlocked ? P5Theme.ACID_YELLOW : P5Theme.MUTED_TEXT);
                c.drawText(progText, tr, cBase, badgePaint);
                float pw = badgePaint.measureText(progText);
                float barR = tr - pw - 6f * d;
                if (barR - mx > 18f * d) {
                    float bt = chipCy - 2.6f * d;
                    float bb = chipCy + 2.6f * d;
                    P5Theme.setSlantedQuad(barPath, mx, bt, barR, bb, 2.2f * d, 2.2f * d);
                    paint.setStyle(Paint.Style.FILL);
                    paint.setColor(Color.rgb(42, 42, 52));
                    c.drawPath(barPath, paint);
                    if (progFrac > 0.005f) {
                        float fr = Math.min(barR, mx + Math.max(4f * d, (barR - mx) * progFrac));
                        P5Theme.setSlantedQuad(fillPath, mx, bt, fr, bb, 2.2f * d, 2.2f * d);
                        paint.setColor(unlocked ? P5Theme.ACID_YELLOW : P5Theme.P5_RED);
                        c.drawPath(fillPath, paint);
                    }
                }
            }
        }
    }
}
