package io.github.p5rrecomp;

import android.content.Context;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;
import android.os.Build;
import android.os.VibrationAttributes;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.VibratorManager;

/**
 * Tactile haptics (Vibrator API 29+) and synthesized Persona 5-style UI sound effects
 * (zero external audio assets, instant AudioTrack MODE_STATIC playback).
 */
final class P5Feedback {
    static final int ACH_TROPHY = 0;
    static final int ACH_PLATINUM = 1;
    static final int ACH_THIEVES_DEN = 2;

    private static final int SAMPLE_RATE = 22050;
    private static final int ACH_SAMPLE_RATE = 48000;
    private static final int SFX_TICK = 0;
    private static final int SFX_TAB = 1;
    private static final int SFX_CONFIRM = 2;
    private static final int SFX_CANCEL = 3;
    private static final int SFX_TROPHY = 4;
    private static final int SFX_PLATINUM = 5;
    private static final int SFX_THIEVES_DEN = 6;
    private static final int SFX_COUNT = 7;

    private static boolean initialized = false;
    private static boolean sfxEnabled = true;
    private static boolean hapticsEnabled = false;
    private static float achievementVolume = 1.0f;
    private static final AudioTrack[] tracks = new AudioTrack[SFX_COUNT];
    private static Vibrator cachedVibrator;

    static void init(Context context) {
        if (context == null) return;
        Context app = context.getApplicationContext();
        if (cachedVibrator == null) {
            cachedVibrator = resolveVibrator(app);
        }
        if (initialized) return;
        initialized = true;
        try {
            tracks[SFX_TICK] = buildStaticTrack(synthTick());
            tracks[SFX_TAB] = buildStaticTrack(synthTab());
            tracks[SFX_CONFIRM] = buildStaticTrack(synthConfirm());
            tracks[SFX_CANCEL] = buildStaticTrack(synthCancel());
            tracks[SFX_TROPHY] = buildStaticTrack(synthTrophy(), ACH_SAMPLE_RATE);
            tracks[SFX_PLATINUM] = buildStaticTrack(synthPlatinum(), ACH_SAMPLE_RATE);
            tracks[SFX_THIEVES_DEN] = buildStaticTrack(synthThievesDen(), ACH_SAMPLE_RATE);
        } catch (Throwable ignored) {
        }
    }

    static void setSfxEnabled(boolean enabled) {
        sfxEnabled = enabled;
    }

    static boolean isSfxEnabled() {
        return sfxEnabled;
    }

    static void setHapticsEnabled(boolean enabled) {
        hapticsEnabled = enabled;
    }

    static boolean isHapticsEnabled() {
        return hapticsEnabled;
    }

    static void setAchievementVolume(int percent) {
        int clamped = Math.max(0, Math.min(100, percent));
        float lin = clamped / 100f;
        achievementVolume = (clamped == 0) ? 0f : (float) Math.pow(lin, 1.5);
        for (int i = SFX_TROPHY; i <= SFX_THIEVES_DEN; i++) {
            AudioTrack t = tracks[i];
            if (t != null && t.getState() == AudioTrack.STATE_INITIALIZED) {
                try {
                    t.setVolume(achievementVolume);
                } catch (Throwable ignored) {
                }
            }
        }
    }

    static void release() {
        for (int i = 0; i < SFX_COUNT; i++) {
            if (tracks[i] != null) {
                try {
                    tracks[i].release();
                } catch (Throwable ignored) {
                }
                tracks[i] = null;
            }
        }
        initialized = false;
    }

    static void tick(Context ctx) {
        init(ctx);
        vibrate(24, 190);
        playSfx(SFX_TICK);
    }

    static void click(Context ctx) {
        init(ctx);
        vibrate(30, 225);
        playSfx(SFX_TICK);
    }

    static void tab(Context ctx) {
        init(ctx);
        vibrate(28, 215);
        playSfx(SFX_TAB);
    }

    static void confirm(Context ctx) {
        init(ctx);
        vibrate(45, 255);
        playSfx(SFX_CONFIRM);
    }

    static void cancel(Context ctx) {
        init(ctx);
        vibrate(22, 180);
        playSfx(SFX_CANCEL);
    }

    static void achievementUnlock(Context ctx, int kind, boolean playSound) {
        init(ctx);
        vibrate(35, 175);
        if (!playSound) return;
        int clamped = Math.max(0, Math.min(2, kind));
        playTrackForce(SFX_TROPHY + clamped);
    }

    public static void playAchievementFromNative(Context ctx, int kind) {
        init(ctx);
        try {
            String envVol = System.getenv("NX_ACH_TOAST_VOL");
            if (envVol != null && !envVol.trim().isEmpty()) {
                setAchievementVolume(Integer.parseInt(envVol.trim()));
            }
        } catch (Throwable ignored) {
        }
        if (achievementVolume <= 0.001f) return;
        int clamped = Math.max(0, Math.min(2, kind));
        playTrackForce(SFX_TROPHY + clamped);
    }

    private static Vibrator resolveVibrator(Context ctx) {
        try {
            if (Build.VERSION.SDK_INT >= 31) {
                VibratorManager vm = (VibratorManager) ctx.getSystemService(Context.VIBRATOR_MANAGER_SERVICE);
                if (vm != null) return vm.getDefaultVibrator();
            }
            @SuppressWarnings("deprecation")
            Vibrator v = (Vibrator) ctx.getSystemService(Context.VIBRATOR_SERVICE);
            return v;
        } catch (Throwable ignored) {
            return null;
        }
    }

    private static void vibrate(long ms, int amplitude) {
        if (!hapticsEnabled) return;
        Vibrator v = cachedVibrator;
        if (v == null) return;
        try {
            if (!v.hasVibrator()) return;
            int amp = v.hasAmplitudeControl() ? amplitude : VibrationEffect.DEFAULT_AMPLITUDE;
            VibrationEffect eff = VibrationEffect.createOneShot(ms, amp);
            if (Build.VERSION.SDK_INT >= 33) {
                // USAGE_MEDIA ensures HyperOS/MIUI does not suppress game UI haptics when system Touch Feedback is off
                VibrationAttributes attrs = VibrationAttributes.createForUsage(VibrationAttributes.USAGE_MEDIA);
                v.vibrate(eff, attrs);
            } else {
                @SuppressWarnings("deprecation")
                AudioAttributes aa = new AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_GAME)
                        .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
                        .build();
                @SuppressWarnings("deprecation")
                boolean unused = true;
                v.vibrate(eff, aa);
            }
        } catch (Throwable ignored) {
        }
    }

    private static synchronized void playSfx(int id) {
        if (!sfxEnabled) return;
        playTrackForce(id);
    }

    private static synchronized void playTrackForce(int id) {
        if (id < 0 || id >= SFX_COUNT) return;
        AudioTrack t = tracks[id];
        if (t == null || t.getState() != AudioTrack.STATE_INITIALIZED) return;
        try {
            if (t.getPlayState() == AudioTrack.PLAYSTATE_PLAYING) {
                t.stop();
            }
            if (id >= SFX_TROPHY && id <= SFX_THIEVES_DEN) {
                t.setVolume(achievementVolume);
            }
            t.reloadStaticData();
            t.play();
        } catch (Throwable ignored) {
        }
    }

    private static AudioTrack buildStaticTrack(short[] pcm) {
        return buildStaticTrack(pcm, SAMPLE_RATE);
    }

    private static AudioTrack buildStaticTrack(short[] pcm, int sampleRate) {
        int byteLen = pcm.length * 2;
        AudioAttributes attrs = new AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_GAME)
                .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
                .build();
        AudioFormat fmt = new AudioFormat.Builder()
                .setSampleRate(sampleRate)
                .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
                .build();
        AudioTrack track = new AudioTrack(attrs, fmt, byteLen, AudioTrack.MODE_STATIC,
                android.media.AudioManager.AUDIO_SESSION_ID_GENERATE);
        track.write(pcm, 0, pcm.length);
        return track;
    }

    // Crisp percussive paper-click for toggles and buttons (~38ms)
    private static short[] synthTick() {
        int n = (int) (SAMPLE_RATE * 0.038f);
        short[] out = new short[n];
        long seed = 0x51A37B1DL;
        double phase = 0.0;
        for (int i = 0; i < n; i++) {
            float t = i / (float) SAMPLE_RATE;
            float env = (float) Math.exp(-t * 95.0);
            float attack = Math.min(1f, i / 28f);
            float freq = 1380f - 760f * Math.min(1f, t / 0.025f);
            phase += 2.0 * Math.PI * freq / SAMPLE_RATE;
            seed = seed * 6364136223846793005L + 1442695040888963407L;
            float noise = ((seed >> 33) / (float) Integer.MAX_VALUE) * (float) Math.exp(-t * 280.0);
            float sample = (0.68f * (float) Math.sin(phase) + 0.35f * noise) * env * attack;
            out[i] = clampSample(sample * 0.32f);
        }
        return out;
    }

    // Snappy P5 cut-paper blade swish + harmonic fifth tap for tab switches (~78ms)
    private static short[] synthTab() {
        int n = (int) (SAMPLE_RATE * 0.078f);
        short[] out = new short[n];
        long seed = 0x2F91C4A7L;
        double p1 = 0.0, p2 = 0.0;
        float prevNoise = 0f;
        for (int i = 0; i < n; i++) {
            float t = i / (float) SAMPLE_RATE;
            float attack = Math.min(1f, i / 36f);
            float toneEnv = (float) Math.exp(-t * 50.0);
            float swishEnv = (float) Math.exp(-t * 82.0);
            float f1 = 940f + 120f * Math.min(1f, t / 0.03f);
            float f2 = f1 * 1.5f;
            p1 += 2.0 * Math.PI * f1 / SAMPLE_RATE;
            p2 += 2.0 * Math.PI * f2 / SAMPLE_RATE;
            seed = seed * 6364136223846793005L + 1442695040888963407L;
            float rawNoise = ((seed >> 33) / (float) Integer.MAX_VALUE);
            // High-pass differentiated noise for crisp paper/blade air
            float hpNoise = (rawNoise - prevNoise) * 0.65f;
            prevNoise = rawNoise;
            float tone = (0.55f * (float) Math.sin(p1) + 0.28f * (float) Math.sin(p2)) * toneEnv;
            float sample = (tone + 0.45f * hpNoise * swishEnv) * attack;
            out[i] = clampSample(sample * 0.34f);
        }
        return out;
    }

    // Bold P5 confirm slash chord for PLAY launch (~195ms)
    private static short[] synthConfirm() {
        int n = (int) (SAMPLE_RATE * 0.195f);
        short[] out = new short[n];
        long seed = 0x7A4B91E3L;
        float prevNoise = 0f;
        for (int i = 0; i < n; i++) {
            float t = i / (float) SAMPLE_RATE;
            float attack = Math.min(1f, i / 70f);
            float chordEnv = (float) Math.exp(-t * 14.5);
            float slashEnv = (float) Math.exp(-Math.pow((t - 0.022f) / 0.020f, 2.0));
            double w = 2.0 * Math.PI * t;
            float chord = (float) (
                    0.42 * Math.sin(w * 440.0)
                            + 0.32 * Math.sin(w * 659.25)
                            + 0.24 * Math.sin(w * 880.0)
                            + 0.14 * Math.sin(w * 1318.5));
            seed = seed * 6364136223846793005L + 1442695040888963407L;
            float rawNoise = ((seed >> 33) / (float) Integer.MAX_VALUE);
            float hpNoise = (rawNoise - prevNoise) * 0.55f;
            prevNoise = rawNoise;
            float sample = (chord * chordEnv + 0.40f * hpNoise * slashEnv) * attack;
            out[i] = clampSample(sample * 0.36f);
        }
        return out;
    }

    // Subtle downward pop for cancel / dismiss (~48ms)
    private static short[] synthCancel() {
        int n = (int) (SAMPLE_RATE * 0.048f);
        short[] out = new short[n];
        double phase = 0.0;
        for (int i = 0; i < n; i++) {
            float t = i / (float) SAMPLE_RATE;
            float env = (float) Math.exp(-t * 72.0);
            float attack = Math.min(1f, i / 32f);
            float freq = 540f - 240f * Math.min(1f, t / 0.04f);
            phase += 2.0 * Math.PI * freq / SAMPLE_RATE;
            float sample = (float) Math.sin(phase) * env * attack;
            out[i] = clampSample(sample * 0.28f);
        }
        return out;
    }

    private static float tailFade(int i, int activeSamples, int fadeSamples) {
        if (i >= activeSamples) return 0f;
        int fadeStart = activeSamples - fadeSamples;
        if (i <= fadeStart) return 1f;
        float x = (i - fadeStart) / (float) fadeSamples;
        return 0.5f * (1f + (float) Math.cos(Math.PI * x));
    }

    private static short softClampSample(float v) {
        return clampSample((float) Math.tanh(v));
    }

    // Crystal Trophy double-ping: glassy celesta F#5 -> C#6 with natural 1.1s ring-out + 60ms silent pad (48 kHz)
    private static short[] synthTrophy() {
        int active = (int) (ACH_SAMPLE_RATE * 1.100f);
        int fade = (int) (ACH_SAMPLE_RATE * 0.240f);
        int pad = (int) (ACH_SAMPLE_RATE * 0.060f);
        short[] out = new short[active + pad];
        for (int i = 0; i < active; i++) {
            float t = i / (float) ACH_SAMPLE_RATE;
            float s = 0f;
            // First bell ping: F#5 (739.99 Hz)
            {
                float att = Math.min(1f, t / 0.004f);
                float env = (float) Math.exp(-t * 6.2);
                double w = 2.0 * Math.PI * 739.99 * t;
                float bell = (float) (Math.sin(w)
                        + 0.14 * Math.sin(w * 2.0)
                        + 0.28 * Math.sin(w * 3.0) * Math.exp(-t * 18.0));
                s += bell * env * att * 0.40f;
            }
            // Second shimmer ping: C#6 (1108.73 Hz) at +105ms with gentle detuned crystal shimmer
            if (t >= 0.105f) {
                float u = t - 0.105f;
                float att = Math.min(1f, u / 0.004f);
                float env = (float) Math.exp(-u * 4.8);
                double w = 2.0 * Math.PI * 1108.73 * u;
                double wDet = 2.0 * Math.PI * 1109.93 * u;
                float bell = (float) (Math.sin(w)
                        + 0.12 * Math.sin(wDet) * Math.exp(-u * 1.0)
                        + 0.16 * Math.sin(w * 2.0) * Math.exp(-u * 3.0)
                        + 0.26 * Math.sin(w * 3.0) * Math.exp(-u * 16.0));
                s += bell * env * att * 0.46f;
            }
            out[i] = softClampSample(s * 0.56f * tailFade(i, active, fade));
        }
        return out;
    }

    // Platinum 4-note ascending crystal cascade: F#5 -> A#5 -> C#6 -> F#6 with 1.5s ring-out + 60ms pad (48 kHz)
    private static short[] synthPlatinum() {
        int active = (int) (ACH_SAMPLE_RATE * 1.500f);
        int fade = (int) (ACH_SAMPLE_RATE * 0.300f);
        int pad = (int) (ACH_SAMPLE_RATE * 0.060f);
        short[] out = new short[active + pad];
        double[] freqs = {739.99, 932.33, 1108.73, 1479.98};
        float[] starts = {0.0f, 0.075f, 0.150f, 0.225f};
        float[] gains = {0.33f, 0.35f, 0.39f, 0.45f};
        for (int i = 0; i < active; i++) {
            float t = i / (float) ACH_SAMPLE_RATE;
            float s = 0f;
            // Subtle warm F#4 octave bloom pad underneath
            {
                float att = Math.min(1f, t / 0.030f);
                float env = (float) Math.exp(-t * 3.0);
                s += (float) Math.sin(2.0 * Math.PI * 369.99 * t) * env * att * 0.19f;
            }
            for (int k = 0; k < 4; k++) {
                if (t < starts[k]) continue;
                float u = t - starts[k];
                float att = Math.min(1f, u / 0.004f);
                float decay = (k == 3) ? 3.4f : 5.8f;
                float env = (float) Math.exp(-u * decay);
                double w = 2.0 * Math.PI * freqs[k] * u;
                float chime = (float) (Math.sin(w)
                        + 0.16 * Math.sin(w * 2.0) * Math.exp(-u * 2.5)
                        + 0.26 * Math.sin(w * 3.0) * Math.exp(-u * 15.0));
                if (k == 3) {
                    chime += (float) (0.12 * Math.sin(2.0 * Math.PI * (freqs[k] + 1.4) * u) * Math.exp(-u * 0.8));
                }
                s += chime * env * att * gains[k];
            }
            out[i] = softClampSample(s * 0.50f * tailFade(i, active, fade));
        }
        return out;
    }

    // Thieves Den: P-Medal metallic coin clink into warm Rhodes Dmaj7 chord with 1.1s ring-out + 60ms pad (48 kHz)
    private static short[] synthThievesDen() {
        int active = (int) (ACH_SAMPLE_RATE * 1.100f);
        int fade = (int) (ACH_SAMPLE_RATE * 0.240f);
        int pad = (int) (ACH_SAMPLE_RATE * 0.060f);
        short[] out = new short[active + pad];
        double[] chord = {587.33, 739.99, 880.00, 1108.73};  // D5, F#5, A5, C#6
        for (int i = 0; i < active; i++) {
            float t = i / (float) ACH_SAMPLE_RATE;
            float s = 0f;
            // Metallic P-Medal coin clink transient (smoothly tapered out by 180ms)
            if (t < 0.180f) {
                float att = Math.min(1f, t / 0.002f);
                float env = (float) Math.exp(-t * 36.0);
                float coinFade = (t < 0.150f) ? 1f : 0.5f * (1f + (float) Math.cos(Math.PI * (t - 0.150f) / 0.030f));
                double w = 2.0 * Math.PI * t;
                float coin = (float) (0.45 * Math.sin(w * 2630.0)
                        + 0.35 * Math.sin(w * 3985.0)
                        + 0.25 * Math.sin(w * 5210.0));
                s += coin * env * att * coinFade * 0.34f;
            }
            // Warm Rhodes electric-piano Dmaj7 chord at +48ms with gentle D4 sub-root body
            if (t >= 0.048f) {
                float u = t - 0.048f;
                float att = Math.min(1f, u / 0.008f);
                float env = (float) Math.exp(-u * 4.3);
                float trem = 0.90f + 0.10f * (float) Math.sin(2.0 * Math.PI * 5.0 * u);
                float ep = (float) (0.10 * Math.sin(2.0 * Math.PI * 293.66 * u) * Math.exp(-u * 1.0));
                for (int k = 0; k < chord.length; k++) {
                    double w = 2.0 * Math.PI * chord[k] * u;
                    float tine = (float) Math.sin(w * 2.0) * (float) Math.exp(-u * 22.0) * 0.22f;
                    ep += ((float) Math.sin(w) * 0.27f + tine);
                }
                s += ep * env * att * trem * 0.70f;
            }
            out[i] = softClampSample(s * 0.62f * tailFade(i, active, fade));
        }
        return out;
    }

    private static short clampSample(float v) {
        int s = Math.round(v * 32767f);
        if (s > 32767) return 32767;
        if (s < -32768) return -32768;
        return (short) s;
    }
}
