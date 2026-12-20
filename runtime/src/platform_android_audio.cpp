#include <cstdlib>
// Android host (NativeActivity): memory (mmap at fixed addresses), pthreads, the app's window (ANativeWindow),
// game controllers + touch, AAudio, the Vulkan loader and android surface, a signal crash handler and
// android_main. Game data lives in the app's external files dir (see docs/ANDROID.md):
//   <files>/analysis/{main,sdk}.bin   module images (tools/nso2bin.py)
//   <files>/extract/romfs/...         the RomFS
//   <files>/user/...                  saves
//   <files>/config.txt                optional: resolution=WxH
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <jni.h>
#include <linux/futex.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>

#include <nx/game.h>
#include <nx/runtime.h>

#include "diagnostics.h"
#include "kernel.h"
#include "platform.h"
#include "platform_android.h"

// Android audio out: AAudio (split from platform_android.cpp).
namespace nx::plat {

// ---- audio: AAudio (callback pulls from a queue of submitted buffers) ------------------------------------------

namespace {
// The game's buffers are copied into a ring at submit and played from there. Each is handed back (done) when the
// device's read position reaches its end minus the A/V delay: with no delay, when it has played (as before); with a
// delay of D, D earlier, so the game queues D more sound ahead and what it mixes reaches the speaker D later, while
// its own audio clock keeps real time (audio_set_delay_ms, set from the frame rate: nvn_queue.cpp).
constexpr uint64_t kRingFrames = 1 << 16;  // ~1.4 s of 48 kHz stereo s16
constexpr uint64_t kRingMask = kRingFrames - 1;
constexpr uint32_t kPendCap = 256;
constexpr uint32_t kPendMask = kPendCap - 1;
constexpr uint32_t kDoneCap = 256;
constexpr uint32_t kDoneMask = kDoneCap - 1;

struct Pending {
    uint64_t end;  // ring position (frames) after its last frame
    void* ctx;
};

// Producer/lifecycle mutex only: NEVER acquired inside AAudio's real-time audio_cb().
std::mutex g_prod_lock;
uint32_t g_ring[kRingFrames];                    // one stereo s16 frame per element (lock-free SPSC)
std::atomic<uint64_t> g_written{0}, g_read{0};   // frames, since the stream opened
std::atomic<uint64_t> g_device{0};               // frames the callback gave the device (silence included)
std::atomic<uint64_t> g_latency_ns{0};           // audio_latency_ns
Pending g_pending[kPendCap];
std::atomic<uint32_t> g_pend_head{0}, g_pend_tail{0};
void* g_done_q[kDoneCap];
std::atomic<uint32_t> g_done_head{0}, g_done_tail{0};
std::atomic<uint32_t> g_done_futex{0};
static_assert(sizeof(std::atomic<uint32_t>) == sizeof(uint32_t) && std::atomic<uint32_t>::is_always_lock_free);

std::atomic<uint32_t> g_delay_frames{0};
std::atomic<uint64_t> g_occ_min{~uint64_t(0)}, g_occ_max{0};
std::atomic<uint64_t> g_truncations{0}, g_pending_max{0};
std::atomic<uint64_t> g_latency_ok{0}, g_latency_early{0};
std::atomic<uint64_t> g_cb_calls{0}, g_cb_underruns{0}, g_cb_silent_frames{0}, g_cb_max_gap_ns{0};
std::atomic<int32_t> g_cb_min_frames{1 << 30}, g_cb_max_frames{0};
uint64_t g_cb_last_ns = 0;  // audio_cb thread only
AudioDone g_done = nullptr;
AAudioStream* g_stream = nullptr;
std::atomic<AAudioStream*> g_active_stream{nullptr};
std::atomic<bool> g_done_thread_started{false};
std::atomic<bool> g_audio_opened{false};
std::atomic<bool> g_need_reopen{false};
std::atomic<bool> g_audio_paused{false};
std::atomic<uint64_t> g_next_reopen_ns{0};
std::atomic<uint64_t> g_cb_heartbeat_ns{0};

void audio_reopen_if_disconnected(bool force_now = false);

void audio_done_thread() {
    set_thread_name("audio-done");
    pin_current_thread_to_little_cores("audio-done");
    set_thread_priority(-2);
    static const bool log_always = std::getenv("NX_AUDIO_STATS") != nullptr;
    uint64_t stats_from = monotonic_ns();
    uint64_t state_check_from = stats_from;
    for (;;) {
        uint32_t dhead = g_done_head.load(std::memory_order_relaxed);
        const uint32_t dtail = g_done_tail.load(std::memory_order_acquire);
        if (dhead != dtail) {
            while (dhead != dtail) {
                void* ctx = g_done_q[dhead & kDoneMask];
                dhead++;
                if (g_done) g_done(ctx);
            }
            g_done_head.store(dhead, std::memory_order_release);
            continue;
        }
        const uint64_t now = monotonic_ns();
        const bool paused = g_audio_paused.load(std::memory_order_acquire);
        const bool want_reopen = !paused && g_need_reopen.load(std::memory_order_acquire);
        const uint64_t retry_at = g_next_reopen_ns.load(std::memory_order_relaxed);
        if ((want_reopen && now >= retry_at) || (!paused && now - state_check_from >= 500'000'000ull)) {
            state_check_from = now;
            {
                std::lock_guard lk(g_prod_lock);
                audio_reopen_if_disconnected(false);
            }
            if (g_done_head.load(std::memory_order_relaxed) != g_done_tail.load(std::memory_order_acquire)) continue;
        }
        if (now - stats_from >= 2'000'000'000ull) {
            const uint64_t calls = g_cb_calls.exchange(0, std::memory_order_relaxed);
            const uint64_t underruns = g_cb_underruns.exchange(0, std::memory_order_relaxed);
            const uint64_t silent = g_cb_silent_frames.exchange(0, std::memory_order_relaxed);
            const uint64_t max_gap = g_cb_max_gap_ns.exchange(0, std::memory_order_relaxed);
            const int32_t mn = g_cb_min_frames.exchange(1 << 30, std::memory_order_relaxed);
            const int32_t mx = g_cb_max_frames.exchange(0, std::memory_order_relaxed);
            if (calls && (underruns || log_always)) {
                nx::log("audio: device pulled %llu times in %.1f s (%d..%d frames, longest %.1f ms apart); %llu underruns, "
                        "%.0f ms of silence", (unsigned long long)calls, double(now - stats_from) / 1e9, mn, mx,
                        double(max_gap) / 1e6, (unsigned long long)underruns, double(silent) / 48.0);
            }
            stats_from = now;
        }
        const uint32_t seq = g_done_futex.load(std::memory_order_acquire);
        if (g_done_head.load(std::memory_order_relaxed) != g_done_tail.load(std::memory_order_acquire)) continue;
        const bool pending_retry = !g_audio_paused.load(std::memory_order_acquire) &&
                                   g_need_reopen.load(std::memory_order_acquire);
        if (pending_retry && monotonic_ns() >= g_next_reopen_ns.load(std::memory_order_relaxed)) continue;
        timespec ts{0, pending_retry ? 80'000'000 : 500'000'000};
        syscall(SYS_futex, reinterpret_cast<uint32_t*>(&g_done_futex), FUTEX_WAIT, seq, &ts, nullptr, 0);
    }
}

// Lock-free, allocation-free, log-free real-time AAudio callback.
aaudio_data_callback_result_t audio_cb(AAudioStream* stream, void*, void* out, int32_t frames) {
    auto* dst = static_cast<uint32_t*>(out);
    if (stream != g_active_stream.load(std::memory_order_acquire)) {
        if (frames > 0) std::memset(dst, 0, size_t(frames) * 4);
        return AAUDIO_CALLBACK_RESULT_STOP;
    }
    const uint64_t now = monotonic_ns();
    const uint64_t r = g_read.load(std::memory_order_relaxed);
    const uint64_t w = g_written.load(std::memory_order_acquire);
    const uint64_t occupancy = w >= r ? (w - r) : 0;
    const uint64_t prev_min = g_occ_min.load(std::memory_order_relaxed);
    if (occupancy < prev_min) g_occ_min.store(occupancy, std::memory_order_relaxed);
    const uint64_t prev_max = g_occ_max.load(std::memory_order_relaxed);
    if (occupancy > prev_max) g_occ_max.store(occupancy, std::memory_order_relaxed);

    const uint64_t n = std::min<uint64_t>(uint64_t(frames), occupancy);
    const uint64_t rpos = r & kRingMask;
    const uint64_t first = std::min(n, kRingFrames - rpos);
    if (first) std::memcpy(dst, &g_ring[rpos], first * 4);
    if (n > first) std::memcpy(dst + first, &g_ring[0], (n - first) * 4);
    const uint64_t new_r = r + n;
    g_read.store(new_r, std::memory_order_release);
    g_device.fetch_add(uint64_t(frames), std::memory_order_relaxed);

    const size_t missing = size_t(frames) - size_t(n);
    if (missing) std::memset(dst + n, 0, missing * 4);  // underrun: silence

    const uint64_t due = new_r + g_delay_frames.load(std::memory_order_relaxed);
    uint32_t phead = g_pend_head.load(std::memory_order_relaxed);
    const uint32_t ptail = g_pend_tail.load(std::memory_order_acquire);
    uint32_t dtail = g_done_tail.load(std::memory_order_relaxed);
    const uint32_t dhead = g_done_head.load(std::memory_order_acquire);
    uint32_t pushed = 0;
    while (phead != ptail && (dtail - dhead) < kDoneCap) {
        const Pending& pe = g_pending[phead & kPendMask];
        if (pe.end > due) break;
        g_done_q[dtail & kDoneMask] = pe.ctx;
        dtail++;
        phead++;
        pushed++;
    }
    if (pushed) {
        g_pend_head.store(phead, std::memory_order_release);
        g_done_tail.store(dtail, std::memory_order_release);
        g_done_futex.fetch_add(1, std::memory_order_release);
        syscall(SYS_futex, reinterpret_cast<uint32_t*>(&g_done_futex), FUTEX_WAKE, 1, nullptr, nullptr, 0);
    }

    if (g_cb_last_ns && now > g_cb_last_ns) {
        const uint64_t gap = now - g_cb_last_ns;
        const uint64_t mg = g_cb_max_gap_ns.load(std::memory_order_relaxed);
        if (gap > mg) g_cb_max_gap_ns.store(gap, std::memory_order_relaxed);
    }
    g_cb_last_ns = now;
    g_cb_heartbeat_ns.store(now, std::memory_order_relaxed);
    g_cb_calls.fetch_add(1, std::memory_order_relaxed);
    if (frames < g_cb_min_frames.load(std::memory_order_relaxed)) g_cb_min_frames.store(frames, std::memory_order_relaxed);
    if (frames > g_cb_max_frames.load(std::memory_order_relaxed)) g_cb_max_frames.store(frames, std::memory_order_relaxed);
    if (missing) {
        g_cb_underruns.fetch_add(1, std::memory_order_relaxed);
        g_cb_silent_frames.fetch_add(missing, std::memory_order_relaxed);
    }
#if NX_DIAGNOSTICS_ON
    diag::audio_callback(now, monotonic_ns(), frames, uint64_t(missing), occupancy, uint64_t(ptail - phead));
#endif
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
void audio_error_cb(AAudioStream* stream, void*, aaudio_result_t error) {
    if (stream != g_active_stream.load(std::memory_order_acquire)) return;
    nx::log("audio: AAudio stream error %d -> scheduling reopen", int(error));
    g_need_reopen.store(true, std::memory_order_release);
    g_next_reopen_ns.store(0, std::memory_order_relaxed);
    g_done_futex.fetch_add(1, std::memory_order_release);
    syscall(SYS_futex, reinterpret_cast<uint32_t*>(&g_done_futex), FUTEX_WAKE, 1, nullptr, nullptr, 0);
}

void flush_pending_while_stopped_locked() {
    // Caller holds g_prod_lock and g_stream == nullptr (old audio_cb thread already joined by AAudioStream_close).
    const uint64_t w = g_written.load(std::memory_order_relaxed);
    g_read.store(w, std::memory_order_release);
    uint32_t phead = g_pend_head.load(std::memory_order_relaxed);
    const uint32_t ptail = g_pend_tail.load(std::memory_order_relaxed);
    uint32_t dtail = g_done_tail.load(std::memory_order_relaxed);
    const uint32_t dhead = g_done_head.load(std::memory_order_acquire);
    uint32_t pushed = 0;
    while (phead != ptail && (dtail - dhead) < kDoneCap) {
        g_done_q[dtail & kDoneMask] = g_pending[phead & kPendMask].ctx;
        dtail++;
        phead++;
        pushed++;
    }
    if (pushed) {
        g_pend_head.store(phead, std::memory_order_release);
        g_done_tail.store(dtail, std::memory_order_release);
        g_done_futex.fetch_add(1, std::memory_order_release);
        syscall(SYS_futex, reinterpret_cast<uint32_t*>(&g_done_futex), FUTEX_WAKE, 1, nullptr, nullptr, 0);
    }
}

bool audio_stream_create_mode(aaudio_performance_mode_t perf_mode) {
    if (g_stream) {
        g_active_stream.store(nullptr, std::memory_order_release);
        AAudioStream_close(g_stream);
        g_stream = nullptr;
    }
    AAudioStreamBuilder* b = nullptr;
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return false;
    AAudioStreamBuilder_setDeviceId(b, AAUDIO_UNSPECIFIED);
    AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(b, 2);
    AAudioStreamBuilder_setSampleRate(b, 48000);
    AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setPerformanceMode(b, perf_mode);
    AAudioStreamBuilder_setDataCallback(b, audio_cb, nullptr);
    AAudioStreamBuilder_setErrorCallback(b, audio_error_cb, nullptr);
    AAudioStream* s = nullptr;
    const aaudio_result_t open_res = AAudioStreamBuilder_openStream(b, &s);
    AAudioStreamBuilder_delete(b);
    if (open_res != AAUDIO_OK || !s) return false;
    g_device.store(0, std::memory_order_relaxed);
    g_latency_ns.store(0, std::memory_order_relaxed);
    g_cb_last_ns = 0;
    g_cb_heartbeat_ns.store(monotonic_ns(), std::memory_order_relaxed);
    g_active_stream.store(s, std::memory_order_release);
    if (AAudioStream_requestStart(s) != AAUDIO_OK) {
        g_active_stream.store(nullptr, std::memory_order_release);
        AAudioStream_close(s);
        return false;
    }
    g_stream = s;
    nx::log("audio: AAudio stream: %d frames per burst, buffer %d of %d frames, performance mode %d, device %d",
            int(AAudioStream_getFramesPerBurst(g_stream)), int(AAudioStream_getBufferSizeInFrames(g_stream)),
            int(AAudioStream_getBufferCapacityInFrames(g_stream)), int(AAudioStream_getPerformanceMode(g_stream)),
            int(AAudioStream_getDeviceId(g_stream)));
    return true;
}

bool audio_stream_create() {
    if (audio_stream_create_mode(AAUDIO_PERFORMANCE_MODE_LOW_LATENCY)) return true;
    return audio_stream_create_mode(AAUDIO_PERFORMANCE_MODE_NONE);
}

void audio_reopen_if_disconnected(bool force_now) {
    if (!g_audio_opened.load(std::memory_order_acquire) || g_audio_paused.load(std::memory_order_acquire)) return;
    const uint64_t now = monotonic_ns();
    if (!force_now && !g_stream && now < g_next_reopen_ns.load(std::memory_order_relaxed)) return;
    const bool flagged = g_need_reopen.load(std::memory_order_acquire);
    bool broken = (g_stream == nullptr);
    if (g_stream) {
        const aaudio_stream_state_t st = AAudioStream_getState(g_stream);
        broken = (st != AAUDIO_STREAM_STATE_STARTED && st != AAUDIO_STREAM_STATE_STARTING);
        if (!broken && (g_pend_tail.load(std::memory_order_acquire) != g_pend_head.load(std::memory_order_acquire))) {
            const uint64_t hb = g_cb_heartbeat_ns.load(std::memory_order_relaxed);
            if (hb && now > hb && (now - hb) >= 1'000'000'000ull) {
                nx::log("audio: AAudio callback stalled for %.0f ms (state %d) -> reopening",
                        double(now - hb) / 1e6, int(st));
                broken = true;
            }
        }
    }
    if (!flagged && !broken) return;
    if (g_stream) {
        g_active_stream.store(nullptr, std::memory_order_release);
        AAudioStream_close(g_stream);
        g_stream = nullptr;
    }
    g_need_reopen.store(false, std::memory_order_release);
    if (audio_stream_create()) {
        g_next_reopen_ns.store(0, std::memory_order_relaxed);
    } else {
        // Release in-flight buffers so hle_audio falls back to timer pacing while BT/USB-C settles.
        flush_pending_while_stopped_locked();
        g_need_reopen.store(true, std::memory_order_release);
        g_next_reopen_ns.store(monotonic_ns() + 80'000'000ull, std::memory_order_relaxed);
    }
}
}  // namespace

bool audio_open(AudioDone done) {
    g_done = done;
    // NX_MUTE=1 (and headless test runs): no device, the callers pace themselves with a timer (as on Windows and macOS).
    if (headless() || std::getenv("NX_MUTE")) return false;
    std::lock_guard lk(g_prod_lock);
    g_audio_opened.store(true, std::memory_order_release);
    if (!g_done_thread_started.exchange(true, std::memory_order_acq_rel)) {
        std::thread(audio_done_thread).detach();
    }
    if (!g_audio_paused.load(std::memory_order_acquire) && !audio_stream_create()) {
        g_need_reopen.store(true, std::memory_order_release);
        g_next_reopen_ns.store(monotonic_ns() + 80'000'000ull, std::memory_order_relaxed);
    }
    return true;
}

void audio_pause(bool paused) {
    std::lock_guard lk(g_prod_lock);
    g_audio_paused.store(paused, std::memory_order_release);
    if (!g_audio_opened.load(std::memory_order_acquire)) return;
    if (paused) {
        if (g_stream) AAudioStream_requestPause(g_stream);
    } else {
        if (g_stream && !g_need_reopen.load(std::memory_order_acquire)) {
            const aaudio_stream_state_t st = AAudioStream_getState(g_stream);
            if (st == AAUDIO_STREAM_STATE_STARTED || st == AAUDIO_STREAM_STATE_STARTING) {
                g_cb_heartbeat_ns.store(monotonic_ns(), std::memory_order_relaxed);
                return;
            }
            if (st == AAUDIO_STREAM_STATE_PAUSED || st == AAUDIO_STREAM_STATE_PAUSING ||
                st == AAUDIO_STREAM_STATE_OPEN || st == AAUDIO_STREAM_STATE_STOPPED) {
                if (AAudioStream_requestStart(g_stream) == AAUDIO_OK) {
                    g_cb_heartbeat_ns.store(monotonic_ns(), std::memory_order_relaxed);
                    return;
                }
                g_need_reopen.store(true, std::memory_order_release);
            }
        }
        audio_reopen_if_disconnected(true);
    }
}

// When the buffer starting at ring position `start` reaches the speaker: AAudio's last timestamp (a frame the device
// presented and when) moved by the frames between, the ring's queue ahead of it and the device's own buffer included.
// Every 8th buffer, smoothed (A/V sync, nvn_queue.cpp).
static void measure_latency(uint64_t start, uint64_t read, uint64_t device) {
    static uint32_t n = 0;
    if (n++ % 8) return;
    int64_t pos = 0, at = 0;
    if (!g_stream || AAudioStream_getTimestamp(g_stream, CLOCK_MONOTONIC, &pos, &at) != AAUDIO_OK || at <= 0) {
        g_latency_early.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    const int64_t frame = int64_t(device + (start - read));  // the device's index of the buffer's first frame
    const int64_t when = at + (frame - pos) * 1000000000ll / 48000;
    const int64_t now = int64_t(monotonic_ns());
    if (when <= now || when - now > 2000000000ll) {
        g_latency_early.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    const uint64_t l = uint64_t(when - now), old = g_latency_ns.load(std::memory_order_relaxed);
    g_latency_ns.store(old ? old + (int64_t(l) - int64_t(old)) / 8 : l, std::memory_order_relaxed);
    g_latency_ok.fetch_add(1, std::memory_order_relaxed);
}

bool audio_submit(const void* data, size_t bytes, void* ctx) {
    uint64_t start = 0, read = 0, device = 0;
    bool overflow_ctx = false;
#if NX_DIAGNOSTICS_ON
    uint64_t diag_pending = 0;
    bool diag_truncated = false;
#endif
    {
        std::lock_guard lk(g_prod_lock);
        audio_reopen_if_disconnected();
        if (!g_stream) return false;
        start = g_written.load(std::memory_order_relaxed);
        read = g_read.load(std::memory_order_acquire);
        device = g_device.load(std::memory_order_relaxed);
        const uint64_t occ = start >= read ? (start - read) : 0;
        const uint64_t free_frames = occ < kRingFrames ? (kRingFrames - occ) : 0;
        const uint64_t want = bytes / 4;
        const uint64_t n = std::min<uint64_t>(want, free_frames);  // never more than a full ring
        if (n < want) g_truncations.fetch_add(1, std::memory_order_relaxed);
        const auto* src = static_cast<const uint8_t*>(data);
        const uint64_t wpos = start & kRingMask;
        const uint64_t first = std::min(n, kRingFrames - wpos);
        if (first) std::memcpy(&g_ring[wpos], src, first * 4);
        if (n > first) std::memcpy(&g_ring[0], src + first * 4, (n - first) * 4);
        const uint64_t new_w = start + n;
        g_written.store(new_w, std::memory_order_release);

        const uint32_t ptail = g_pend_tail.load(std::memory_order_relaxed);
        const uint32_t phead = g_pend_head.load(std::memory_order_acquire);
        if (ptail == phead) g_cb_heartbeat_ns.store(monotonic_ns(), std::memory_order_relaxed);
        if (ptail - phead < kPendCap) {
            g_pending[ptail & kPendMask] = {new_w, ctx};
            g_pend_tail.store(ptail + 1, std::memory_order_release);
            const uint64_t pcnt = uint64_t((ptail + 1) - phead);
            const uint64_t pmax = g_pending_max.load(std::memory_order_relaxed);
            if (pcnt > pmax) g_pending_max.store(pcnt, std::memory_order_relaxed);
#if NX_DIAGNOSTICS_ON
            diag_pending = pcnt;
#endif
        } else {
            overflow_ctx = true;
        }
#if NX_DIAGNOSTICS_ON
        diag_truncated = n < want;
#endif
        measure_latency(start, read, device);
    }
    if (overflow_ctx && g_done) g_done(ctx);
#if NX_DIAGNOSTICS_ON
    diag::audio_submit(diag_pending, diag_truncated);
#endif
    return true;
}

uint64_t audio_latency_ns() { return g_latency_ns.load(std::memory_order_relaxed); }

AudioDiagnostics audio_diagnostics() {
    const uint64_t mn = g_occ_min.load(std::memory_order_relaxed);
    return {mn == ~uint64_t(0) ? 0 : mn,
            g_occ_max.load(std::memory_order_relaxed),
            g_truncations.load(std::memory_order_relaxed),
            g_pending_max.load(std::memory_order_relaxed),
            g_latency_ok.load(std::memory_order_relaxed),
            g_latency_early.load(std::memory_order_relaxed)};
}

void audio_set_delay_ms(uint32_t ms) { g_delay_frames.store(std::min<uint32_t>(ms, 500) * 48, std::memory_order_relaxed); }

uint32_t audio_queued() {
    const uint32_t ptail = g_pend_tail.load(std::memory_order_acquire);
    const uint32_t phead = g_pend_head.load(std::memory_order_acquire);
    return ptail - phead;
}

}  // namespace nx::plat
