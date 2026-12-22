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
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>

#include <nx/game.h>
#include <nx/runtime.h>

#include "kernel.h"
#include "platform.h"
#include "platform_android.h"
#include "touch_layout.h"

namespace nx::nvn {
void debug_request_capture();
void request_screenshot(int delay_frames = 0);
}  // namespace nx::nvn

// Android input: game controllers and touch (split from platform_android.cpp).
namespace nx::plat {

// ---- input: game controllers + touch --------------------------------------------------------------------------
// Touch: left half = virtual stick (relative to where the finger went down); right half = four buttons in a
// diamond around the thumb (Y attack up-left, X special up-right, B dash down-left, A interact down-right), top
// corners L / R, top centre +. Games with a drawn layout (touch_layout.cpp) use its buttons instead, and may make the
// rest of the right half a second stick (P5R: the camera).

namespace {
std::mutex g_in;
PadState g_pad_buttons;      // controller stick state
uint64_t g_key_buttons = 0;  // digital controller/keyboard button state (KeyEvent)
uint64_t g_axis_buttons = 0; // analog hat/trigger button state (MotionEvent)
enum Stick : uint8_t { kNoStick, kLeftStick, kRightStick };
struct Touch {
    int32_t id;
    float x0, y0, x, y;
    float sx, sy;
    uint64_t last_ns;
    Stick stick;
    uint64_t button;
    uint64_t down_ns;
    bool is_dpad = false;
};
std::vector<Touch> g_touches;
// A quick tap still reaches the game: a button let go sooner than kMinHoldNs after it went down stays held until
// then (some P5R menus missed taps of 100-200 ms that the game had read on several frames).
struct Latch {
    uint64_t button, until_ns;
};
std::vector<Latch> g_latched;
constexpr uint64_t kMinHoldNs = 25'000'000;  // 25 ms (~1.5 frames at 60 fps) so rapid taps never coalesce into a hold

void release_touch(const Touch& t, uint64_t now) {
    if (t.button && now < t.down_ns + kMinHoldNs) g_latched.push_back({t.button, t.down_ns + kMinHoldNs});
}
float g_w = 1, g_h = 1;
bool g_gamepad = false;  // the last input came from a controller: the drawn touch controls hide
uint64_t g_last_touch_ns = 0;  // the drawn controls dim after kTouchIdleNs without a touch
constexpr uint64_t kTouchIdleNs = 8'000'000'000;

constexpr float kDebugTraceBtnX = 0.500f;
constexpr float kDebugTraceBtnY = 0.055f;
constexpr float kDebugTraceBtnR = 0.030f;
std::atomic<uint64_t> g_debug_trace_flash_until_ns{0};
std::atomic<uint64_t> g_shot_flash_until_ns{0};
std::atomic<uint64_t> g_last_qm_ns{0};
std::atomic<uint64_t> g_last_shot_ns{0};

int32_t g_edge_id = -1;
bool g_edge_active = false;
float g_edge_x0 = 0.f, g_edge_y0 = 0.f;
float g_edge_prev_x = 0.f, g_edge_vx = 0.f;
uint64_t g_edge_prev_ns = 0;

std::atomic<int> g_swap_abxy_live{-1};
std::atomic<int> g_stick_smooth_live{-1};
std::atomic<int> g_touch_haptics_live{-1};
std::atomic<int> g_stick_deadzone_live{-1};
std::atomic<int> g_stick_recenter_live{-1};
std::atomic<int> g_shot_btn_live{-1};
std::atomic<uint32_t> g_remap_gen{1};
uint32_t g_remap_seen = 0;

struct GamepadShortcut {
    int32_t a = 0;
    int32_t b = 0;
    bool disabled = false;
};
struct MapEntry {
    int32_t code = 0;
    uint64_t button = 0;
};
bool g_custom_map_active = false;
std::vector<MapEntry> g_custom_map;
GamepadShortcut g_qm_shortcut{AKEYCODE_BUTTON_SELECT, AKEYCODE_BUTTON_START, false};
GamepadShortcut g_shot_shortcut{AKEYCODE_BUTTON_SELECT, AKEYCODE_BUTTON_R1, false};
std::vector<int32_t> g_held_key_codes;
std::vector<int32_t> g_held_axis_codes;

bool debug_trace_button_enabled() {
    static const bool on = [] {
        const char* en = std::getenv("NX_DEBUG_TRACE_BTN");
        return en && en[0] == '1';
    }();
    return on;
}

bool screenshot_button_enabled() {
    int v = g_shot_btn_live.load(std::memory_order_relaxed);
    if (v < 0) {
        const char* en = std::getenv("NX_SCREENSHOT_BTN");
        v = (en && en[0] == '1') ? 1 : 0;
        g_shot_btn_live.store(v, std::memory_order_relaxed);
    }
    return v != 0;
}

bool hit_debug_trace_button(float nx, float ny, float aspect) {
    const float dx = (nx - kDebugTraceBtnX) * aspect;
    const float dy = ny - kDebugTraceBtnY;
    const float r = kDebugTraceBtnR * 1.45f;
    return dx * dx + dy * dy <= r * r;
}

bool hit_shot_button(float nx, float ny, float aspect) {
    if (touch_shot_hidden()) return false;
    float sx = 0.775f, sy = 0.145f, sr = 0.046f;
    touch_shot_rest(sx, sy, sr);
    const float dx = (nx - sx) * aspect;
    const float dy = ny - sy;
    const float r = sr * 1.45f;
    return dx * dx + dy * dy <= r * r;
}

void trigger_screenshot_capture() {
    const uint64_t now = monotonic_ns();
    const uint64_t prev = g_last_shot_ns.load(std::memory_order_relaxed);
    if (now < prev + 600'000'000ull) return;
    g_last_shot_ns.store(now, std::memory_order_relaxed);
    g_shot_flash_until_ns.store(now + 350'000'000ull, std::memory_order_relaxed);
    nx::nvn::request_screenshot(0);
}

GamepadShortcut parse_shortcut_env(const char* name, int32_t def_a, int32_t def_b) {
    GamepadShortcut s{def_a, def_b, false};
    const char* e = std::getenv(name);
    if (!e || !*e) return s;
    if (std::strcmp(e, "none") == 0 || std::strcmp(e, "off") == 0 || std::strcmp(e, "0") == 0) {
        s.a = 0;
        s.b = 0;
        s.disabled = true;
        return s;
    }
    int a = 0, b = 0;
    int n = std::sscanf(e, "%d+%d", &a, &b);
    if (n == 2 && a > 0 && b > 0 && a != b) {
        s.a = a;
        s.b = b;
        s.disabled = false;
    } else if (n >= 1 && a > 0) {
        s.a = a;
        s.b = 0;
        s.disabled = false;
    }
    return s;
}

uint64_t action_name_to_bit(const std::string& name) {
    if (name == "A") return kA;
    if (name == "B") return kB;
    if (name == "X") return kX;
    if (name == "Y") return kY;
    if (name == "L") return kL;
    if (name == "R") return kR;
    if (name == "ZL") return kZL;
    if (name == "ZR") return kZR;
    if (name == "PLUS") return kPlus;
    if (name == "MINUS") return kMinus;
    if (name == "L3") return kStickL;
    if (name == "R3") return kStickR;
    if (name == "UP") return kUp;
    if (name == "DOWN") return kDown;
    if (name == "LEFT") return kLeft;
    if (name == "RIGHT") return kRight;
    return 0;
}

void ensure_remap_loaded_locked() {
    const uint32_t gen = g_remap_gen.load(std::memory_order_acquire);
    if (gen == g_remap_seen) return;
    g_remap_seen = gen;
    g_qm_shortcut = parse_shortcut_env("NX_SHORTCUT_QM", AKEYCODE_BUTTON_SELECT, AKEYCODE_BUTTON_START);
    g_shot_shortcut = parse_shortcut_env("NX_SHORTCUT_SHOT", AKEYCODE_BUTTON_SELECT, AKEYCODE_BUTTON_R1);
    g_custom_map.clear();
    g_custom_map_active = false;
    const char* m = std::getenv("NX_GAMEPAD_MAP");
    if (!m || !*m) return;
    const std::string s(m);
    size_t pos = 0;
    while (pos < s.size()) {
        size_t end = s.find(';', pos);
        if (end == std::string::npos) end = s.size();
        const std::string tok = s.substr(pos, end - pos);
        pos = end + 1;
        size_t eq = tok.find('=');
        if (eq == std::string::npos || eq == 0 || eq + 1 >= tok.size()) continue;
        const uint64_t bit = action_name_to_bit(tok.substr(0, eq));
        const int32_t code = int32_t(std::atoi(tok.c_str() + eq + 1));
        if (bit && code > 0) g_custom_map.push_back({code, bit});
    }
    g_custom_map_active = !g_custom_map.empty();
}

bool is_code_held_locked(int32_t code) {
    if (code <= 0) return false;
    for (int32_t c : g_held_key_codes) if (c == code) return true;
    for (int32_t c : g_held_axis_codes) if (c == code) return true;
    return false;
}

bool code_used_by_shortcut_locked(int32_t code, const GamepadShortcut& sc) {
    if (sc.disabled || code <= 0) return false;
    return code == sc.a || (sc.b > 0 && code == sc.b);
}

bool shortcut_triggered_locked(int32_t pressed_code, const GamepadShortcut& sc) {
    if (sc.disabled || sc.a <= 0 || pressed_code <= 0) return false;
    if (sc.b <= 0) return pressed_code == sc.a;
    if (pressed_code == sc.a) return is_code_held_locked(sc.b);
    if (pressed_code == sc.b) return is_code_held_locked(sc.a);
    return false;
}

void clear_held_inputs_locked() {
    g_touches.clear();
    g_latched.clear();
    g_held_key_codes.clear();
    g_held_axis_codes.clear();
    g_key_buttons = 0;
    g_axis_buttons = 0;
    g_pad_buttons.lx = 0;
    g_pad_buttons.ly = 0;
    g_pad_buttons.rx = 0;
    g_pad_buttons.ry = 0;
}

void trigger_debug_trace() {
    static uint64_t s_last_trace_ns = 0;
    const uint64_t now = monotonic_ns();
    if (now < s_last_trace_ns + 2'000'000'000ull) return;
    s_last_trace_ns = now;
    g_debug_trace_flash_until_ns.store(now + 400'000'000ull, std::memory_order_relaxed);
    nx::nvn::debug_request_capture();
    const char* hud_e = std::getenv("NX_DEBUG_TRACE_HUD");
    const bool hud_on = hud_e && hud_e[0] == '1';
    nx::log("debug trace button: armed 1-frame draw trace + 1 aligned PPM%s + gpu pass-ms",
            hud_on ? " + HUD .bin dump" : "");
    show_toast("Debug trace captured");
}

bool gamepad_swap_abxy() {
    int v = g_swap_abxy_live.load(std::memory_order_relaxed);
    if (v < 0) {
        const char* e = std::getenv("NX_GAMEPAD_LAYOUT");
        v = (e && std::strcmp(e, "1") == 0) ? 1 : 0;
        g_swap_abxy_live.store(v, std::memory_order_relaxed);
    }
    return v != 0;
}

float stick_sens() {
    static const float s = [] {
        const char* e = std::getenv("NX_STICK_SENSITIVITY");
        int v = e ? std::atoi(e) : 100;
        if (v < 25) v = 25;
        if (v > 300) v = 300;
        return float(v) / 100.0f;
    }();
    return s;
}

float camera_sens() {
    static const float s = [] {
        const char* e = std::getenv("NX_CAMERA_SENSITIVITY");
        int v = e ? std::atoi(e) : 100;
        if (v < 25) v = 25;
        if (v > 300) v = 300;
        return float(v) / 100.0f;
    }();
    return s;
}

bool stick_smooth_enabled() {
    int v = g_stick_smooth_live.load(std::memory_order_relaxed);
    if (v < 0) {
        const char* e = std::getenv("NX_STICK_SMOOTH");
        v = (e && e[0] == '0') ? 0 : 1;
        g_stick_smooth_live.store(v, std::memory_order_relaxed);
    }
    return v != 0;
}

int touch_haptics_level() {
    int v = g_touch_haptics_live.load(std::memory_order_relaxed);
    if (v < 0) {
        const char* e = std::getenv("NX_TOUCH_HAPTICS");
        v = e ? std::clamp(std::atoi(e), 0, 2) : 0;
        g_touch_haptics_live.store(v, std::memory_order_relaxed);
    }
    return v;
}

float gamepad_deadzone() {
    int v = g_stick_deadzone_live.load(std::memory_order_relaxed);
    if (v < 0) {
        const char* e = std::getenv("NX_STICK_DEADZONE");
        v = e ? std::clamp(std::atoi(e), 2, 35) : 10;
        g_stick_deadzone_live.store(v, std::memory_order_relaxed);
    }
    return float(v) / 100.0f;
}

bool stick_recenter_enabled() {
    int v = g_stick_recenter_live.load(std::memory_order_relaxed);
    if (v < 0) {
        const char* e = std::getenv("NX_STICK_RECENTER");
        v = (e && e[0] == '1') ? 1 : 0;
        g_stick_recenter_live.store(v, std::memory_order_relaxed);
    }
    return v != 0;
}

void fire_touch_haptic(bool subtle) {
    const int lvl = touch_haptics_level();
    if (lvl <= 0) return;
    if (lvl == 1) touch_haptic(subtle ? 12u : 16u, subtle ? 130 : 155);
    else touch_haptic(subtle ? 18u : 26u, subtle ? 185 : 225);
}

// Velocity-adaptive dt-invariant EMA (One-Euro style): smooths capacitive thumb jitter at slow/steady
// motion (tau = 32 ms) while snapping near-instantly on fast flicks/reversals (tau = 6 ms).
void advance_touch_smooth(Touch& t, uint64_t now, float radius) {
    if (t.stick == kNoStick || !stick_smooth_enabled()) {
        t.sx = t.x;
        t.sy = t.y;
        t.last_ns = now;
        return;
    }
    if (now <= t.last_ns) return;
    const float dt_raw = float(now - t.last_ns) * 1e-9f;
    if (dt_raw < 0.00025f) return;
    const float dt = std::min(dt_raw, 0.050f);
    const float ex = t.x - t.sx;
    const float ey = t.y - t.sy;
    const float err = std::hypot(ex, ey);
    if (err < 0.01f) {
        t.sx = t.x;
        t.sy = t.y;
        t.last_ns = now;
        return;
    }
    const float speed = err / (std::max(1.f, radius) * dt);  // stick radii / second
    const float u = std::clamp((speed - 1.5f) / 4.5f, 0.0f, 1.0f);
    const float tau = 0.032f + (0.006f - 0.032f) * u;
    const float alpha = 1.0f - std::exp(-dt / tau);
    t.sx += ex * alpha;
    t.sy += ey * alpha;
    t.last_ns = now;
}

// Circular radial deadzone (rescaled seamlessly to 0..1) + circular clamping + optional power curve.
void shape_stick_axis(float dx, float dy, float sens, float deadzone, float curve, float& ox, float& oy) {
    const float raw_len = std::hypot(dx, dy);
    if (raw_len <= deadzone) {
        ox = 0.0f;
        oy = 0.0f;
        return;
    }
    const float eff = std::min(1.0f, ((raw_len - deadzone) / (1.0f - deadzone)) * sens);
    const float mag = (curve > 1.0f) ? std::pow(eff, curve) : eff;
    const float s = mag / raw_len;
    ox = std::clamp(dx * s, -1.0f, 1.0f);
    oy = std::clamp(-dy * s, -1.0f, 1.0f);
}

uint64_t key_to_button(int32_t k) {
    if (gamepad_swap_abxy()) {
        switch (k) {
            case AKEYCODE_BUTTON_A:
            case AKEYCODE_BUTTON_3: return kA;  // bottom face button (Cross / A)
            case AKEYCODE_BUTTON_B:
            case AKEYCODE_BUTTON_2: return kB;  // right face button (Circle / B)
            case AKEYCODE_BUTTON_X:
            case AKEYCODE_BUTTON_4: return kX;  // left face button (Square / X)
            case AKEYCODE_BUTTON_Y:
            case AKEYCODE_BUTTON_1: return kY;  // top face button (Triangle / Y)
            default: break;
        }
    } else {
        switch (k) {
            case AKEYCODE_BUTTON_A:
            case AKEYCODE_BUTTON_3: return kB;  // bottom face button = Nintendo B
            case AKEYCODE_BUTTON_B:
            case AKEYCODE_BUTTON_2: return kA;  // right face button = Nintendo A
            case AKEYCODE_BUTTON_X:
            case AKEYCODE_BUTTON_4: return kY;  // left face button = Nintendo Y
            case AKEYCODE_BUTTON_Y:
            case AKEYCODE_BUTTON_1: return kX;  // top face button = Nintendo X
            default: break;
        }
    }
    switch (k) {
        case AKEYCODE_BUTTON_L1:
        case AKEYCODE_BUTTON_7: return kL;
        case AKEYCODE_BUTTON_R1:
        case AKEYCODE_BUTTON_8: return kR;
        case AKEYCODE_BUTTON_L2:
        case AKEYCODE_BUTTON_5:
        case AKEYCODE_BUTTON_C: return kZL;
        case AKEYCODE_BUTTON_R2:
        case AKEYCODE_BUTTON_6:
        case AKEYCODE_BUTTON_Z: return kZR;
        case AKEYCODE_BUTTON_START:
        case AKEYCODE_BUTTON_10:
        case AKEYCODE_BUTTON_MODE: return kPlus;
        case AKEYCODE_BUTTON_SELECT:
        case AKEYCODE_BUTTON_9: return kMinus;
        case AKEYCODE_BUTTON_THUMBL:
        case AKEYCODE_BUTTON_11: return kStickL;
        case AKEYCODE_BUTTON_THUMBR:
        case AKEYCODE_BUTTON_12: return kStickR;
        case AKEYCODE_DPAD_LEFT: return kLeft;
        case AKEYCODE_DPAD_UP: return kUp;
        case AKEYCODE_DPAD_RIGHT: return kRight;
        case AKEYCODE_DPAD_DOWN: return kDown;
        case AKEYCODE_BACK: return kMinus;
        // A keyboard: Enter / Space confirm (A), Escape goes back (B). (Some tablets keep BUTTON_B for their stylus.)
        case AKEYCODE_ENTER: case AKEYCODE_NUMPAD_ENTER: case AKEYCODE_SPACE: case AKEYCODE_DPAD_CENTER: return kA;
        case AKEYCODE_ESCAPE: return kB;
        default: return 0;
    }
}

uint64_t touch_button(float x, float y) {
    float nx_ = x / g_w, ny = y / g_h;
    if (ny < 0.2f) return nx_ < 0.6f ? (nx_ < 0.45f ? kL : kPlus) : (nx_ > 0.85f ? kR : kZR);
    bool up = ny < 0.6f, right = nx_ > 0.8f;
    if (up) return right ? kX : kY;
    return right ? kA : kB;
}

}  // namespace

uint64_t code_to_button_locked(int32_t code) {
    ensure_remap_loaded_locked();
    if (g_custom_map_active) {
        uint64_t out = 0;
        for (const auto& entry : g_custom_map) {
            if (entry.code == code) out |= entry.button;
        }
        if (out) return out;
        // Keep keyboard/system fallbacks working even with a custom gamepad map.
        switch (code) {
            case AKEYCODE_BACK: return kMinus;
            case AKEYCODE_ENTER: case AKEYCODE_NUMPAD_ENTER: case AKEYCODE_SPACE: case AKEYCODE_DPAD_CENTER: return kA;
            case AKEYCODE_ESCAPE: return kB;
            default: return 0;
        }
    }
    return key_to_button(code);
}

void rebuild_key_buttons_locked() {
    uint64_t mask = 0;
    for (int32_t c : g_held_key_codes) mask |= code_to_button_locked(c);
    g_key_buttons = mask;
}

int32_t on_input(android_app*, AInputEvent* e) {
    std::lock_guard lk(g_in);
    ensure_remap_loaded_locked();
    int32_t type = AInputEvent_getType(e);
    int32_t src = AInputEvent_getSource(e);
    if (type == AINPUT_EVENT_TYPE_KEY) {
        const int32_t code = AKeyEvent_getKeyCode(e);
        if (code == AKEYCODE_VOLUME_UP || code == AKEYCODE_VOLUME_DOWN || code == AKEYCODE_VOLUME_MUTE ||
            code == AKEYCODE_POWER) {
            return 0;
        }
        const uint64_t b = code_to_button_locked(code);
        const bool is_sc = code_used_by_shortcut_locked(code, g_qm_shortcut) ||
                           code_used_by_shortcut_locked(code, g_shot_shortcut);
        if (!b && !is_sc) return 0;
        g_gamepad = true;
        const bool real_gamepad =
            code != AKEYCODE_BACK &&
            ((src & AINPUT_SOURCE_GAMEPAD) == AINPUT_SOURCE_GAMEPAD ||
             (src & AINPUT_SOURCE_JOYSTICK) == AINPUT_SOURCE_JOYSTICK);
        if (real_gamepad) {
            note_controller(AInputEvent_getDeviceId(e));
            maybe_show_controller_toast();
        }
        const int32_t act = AKeyEvent_getAction(e);
        if (act == AKEY_EVENT_ACTION_DOWN) {
            const bool newly_down = std::find(g_held_key_codes.begin(), g_held_key_codes.end(), code) == g_held_key_codes.end();
            if (newly_down && g_held_key_codes.size() < 32) g_held_key_codes.push_back(code);
            if (newly_down && shortcut_triggered_locked(code, g_qm_shortcut)) {
                const uint64_t now = monotonic_ns();
                const uint64_t prev = g_last_qm_ns.load(std::memory_order_relaxed);
                if (now >= prev + 400'000'000ull) {
                    g_last_qm_ns.store(now, std::memory_order_relaxed);
                    clear_held_inputs_locked();
                    request_quick_menu();
                    return 1;
                }
            }
            if (newly_down && shortcut_triggered_locked(code, g_shot_shortcut)) {
                trigger_screenshot_capture();
                return 1;
            }
            rebuild_key_buttons_locked();
        } else if (act == AKEY_EVENT_ACTION_UP) {
            g_held_key_codes.erase(std::remove(g_held_key_codes.begin(), g_held_key_codes.end(), code),
                                   g_held_key_codes.end());
            rebuild_key_buttons_locked();
        }
        return 1;
    }
    if (type != AINPUT_EVENT_TYPE_MOTION) return 0;
    if ((src & AINPUT_SOURCE_JOYSTICK) == AINPUT_SOURCE_JOYSTICK) {
        g_gamepad = true;
        note_controller(AInputEvent_getDeviceId(e));
        maybe_show_controller_toast();
        const float kDeadzone = gamepad_deadzone();
        // Radial 2D deadzone so circular physical sticks still reach 100% magnitude on diagonals.
        auto stick_axes = [&](int32_t ax, int32_t ay, int32_t& out_x, int32_t& out_y) {
            float x = AMotionEvent_getAxisValue(e, ax, 0);
            float y = -AMotionEvent_getAxisValue(e, ay, 0);
            constexpr float kOuter = 0.95f;
            float mag = std::hypot(x, y);
            if (mag <= kDeadzone) {
                out_x = 0;
                out_y = 0;
                return;
            }
            float scaled = std::min(1.0f, (mag - kDeadzone) / (kOuter - kDeadzone));
            float inv = scaled / mag;
            out_x = int32_t(std::clamp(x * inv, -1.f, 1.f) * kStickMax);
            out_y = int32_t(std::clamp(y * inv, -1.f, 1.f) * kStickMax);
        };
        stick_axes(AMOTION_EVENT_AXIS_X, AMOTION_EVENT_AXIS_Y, g_pad_buttons.lx, g_pad_buttons.ly);
        int32_t rx = 0, ry = 0;
        stick_axes(AMOTION_EVENT_AXIS_Z, AMOTION_EVENT_AXIS_RZ, rx, ry);
        if (!rx && !ry) stick_axes(AMOTION_EVENT_AXIS_RX, AMOTION_EVENT_AXIS_RY, rx, ry);
        g_pad_buttons.rx = rx;
        g_pad_buttons.ry = ry;

        const std::vector<int32_t> prev_axes = g_held_axis_codes;
        auto was_axis = [&](int32_t c) {
            return std::find(prev_axes.begin(), prev_axes.end(), c) != prev_axes.end();
        };
        g_held_axis_codes.clear();
        float hx = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_HAT_X, 0);
        float hy = AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_HAT_Y, 0);
        if (hx < -0.5f) g_held_axis_codes.push_back(AKEYCODE_DPAD_LEFT);
        if (hx > 0.5f) g_held_axis_codes.push_back(AKEYCODE_DPAD_RIGHT);
        if (hy < -0.5f) g_held_axis_codes.push_back(AKEYCODE_DPAD_UP);
        if (hy > 0.5f) g_held_axis_codes.push_back(AKEYCODE_DPAD_DOWN);
        // Hysteresis prevents analog trigger chatter near the threshold, and keeping g_held_axis_codes separate from
        // g_held_key_codes prevents stick MotionEvents from clearing digital KeyEvent presses (Third Eye flicker).
        constexpr float kTrigPress = 0.35f;
        constexpr float kTrigRelease = 0.20f;
        const float l_trig = std::max(AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_LTRIGGER, 0),
                                      AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_BRAKE, 0));
        const float r_trig = std::max(AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_RTRIGGER, 0),
                                      AMotionEvent_getAxisValue(e, AMOTION_EVENT_AXIS_GAS, 0));
        if (l_trig > (was_axis(AKEYCODE_BUTTON_L2) ? kTrigRelease : kTrigPress))
            g_held_axis_codes.push_back(AKEYCODE_BUTTON_L2);
        if (r_trig > (was_axis(AKEYCODE_BUTTON_R2) ? kTrigRelease : kTrigPress))
            g_held_axis_codes.push_back(AKEYCODE_BUTTON_R2);

        for (int32_t c : g_held_axis_codes) {
            if (!was_axis(c)) {
                if (shortcut_triggered_locked(c, g_qm_shortcut)) {
                    const uint64_t now = monotonic_ns();
                    const uint64_t prev = g_last_qm_ns.load(std::memory_order_relaxed);
                    if (now >= prev + 400'000'000ull) {
                        g_last_qm_ns.store(now, std::memory_order_relaxed);
                        clear_held_inputs_locked();
                        request_quick_menu();
                        return 1;
                    }
                }
                if (shortcut_triggered_locked(c, g_shot_shortcut)) {
                    trigger_screenshot_capture();
                }
            }
        }
        uint64_t axis_buttons = 0;
        for (int32_t c : g_held_axis_codes) axis_buttons |= code_to_button_locked(c);
        g_axis_buttons = axis_buttons;
        return 1;
    }
    if ((src & AINPUT_SOURCE_TOUCHSCREEN) != AINPUT_SOURCE_TOUCHSCREEN) return 0;
    const uint64_t now = monotonic_ns();
    if (ANativeWindow* w = android_window()) {
        g_w = float(ANativeWindow_getWidth(w));
        g_h = float(ANativeWindow_getHeight(w));
    }
    int32_t action = AMotionEvent_getAction(e);
    int32_t kind = action & AMOTION_EVENT_ACTION_MASK;
    size_t index = size_t((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
    // Eden-style interactive left-edge swipe works even when controls are INVIS or OFF (prevents softlock).
    if (kind == AMOTION_EVENT_ACTION_DOWN || kind == AMOTION_EVENT_ACTION_POINTER_DOWN) {
        if (g_edge_id < 0 && g_w > 0.f && g_h > 0.f) {
            const float x = AMotionEvent_getX(e, index);
            const float y = AMotionEvent_getY(e, index);
            const float edge_slop = std::clamp(g_w * 0.048f, 36.0f, 120.0f);
            if (x <= edge_slop && y >= 0.05f * g_h && y <= 0.95f * g_h) {
                g_edge_id = AMotionEvent_getPointerId(e, index);
                g_edge_active = false;
                g_edge_x0 = g_edge_prev_x = x;
                g_edge_y0 = y;
                g_edge_vx = 0.f;
                g_edge_prev_ns = now;
                if (!touch_enabled()) return 1;
            }
        }
    } else if (kind == AMOTION_EVENT_ACTION_MOVE) {
        if (g_edge_id >= 0) {
            const size_t count = AMotionEvent_getPointerCount(e);
            bool found = false;
            float ex = 0.f, ey = 0.f;
            for (size_t k = 0; k < count; k++) {
                if (AMotionEvent_getPointerId(e, k) == g_edge_id) {
                    ex = AMotionEvent_getX(e, k);
                    ey = AMotionEvent_getY(e, k);
                    found = true;
                    break;
                }
            }
            if (!found) {
                const bool was_active = g_edge_active;
                const float final_x = g_edge_prev_x;
                const float final_vx = g_edge_vx;
                g_edge_id = -1;
                g_edge_active = false;
                if (was_active) {
                    request_quick_menu_release(final_x, final_vx);
                    return 1;
                }
            } else {
                const float dx = ex - g_edge_x0;
                const float dy = ey - g_edge_y0;
                if (!g_edge_active) {
                    if (std::abs(dy) > 36.f && std::abs(dy) > dx * 1.2f) {
                        g_edge_id = -1;
                    } else if (dx > 22.f && dx > std::abs(dy) * 1.35f) {
                        g_edge_active = true;
                        clear_held_inputs_locked();
                        g_edge_prev_x = ex;
                        g_edge_prev_ns = now;
                        g_edge_vx = 0.f;
                        request_quick_menu_drag(ex);
                        return 1;
                    }
                    if (!touch_enabled()) return 1;
                } else {
                    const double dt = double(now - g_edge_prev_ns) * 1e-9;
                    if (dt > 1e-4) {
                        g_edge_vx = 0.65f * g_edge_vx + 0.35f * float((ex - g_edge_prev_x) / dt);
                    }
                    g_edge_prev_x = ex;
                    g_edge_prev_ns = now;
                    request_quick_menu_drag(ex);
                    return 1;
                }
            }
        }
    } else if (kind == AMOTION_EVENT_ACTION_UP || kind == AMOTION_EVENT_ACTION_POINTER_UP ||
               kind == AMOTION_EVENT_ACTION_CANCEL) {
        if (g_edge_id >= 0 &&
            (kind == AMOTION_EVENT_ACTION_UP || kind == AMOTION_EVENT_ACTION_CANCEL ||
             AMotionEvent_getPointerId(e, index) == g_edge_id)) {
            const bool was_active = g_edge_active;
            const float final_x = (kind == AMOTION_EVENT_ACTION_CANCEL) ? 0.0f : AMotionEvent_getX(e, index);
            const float final_vx = (kind == AMOTION_EVENT_ACTION_CANCEL) ? -1000.0f : g_edge_vx;
            g_edge_id = -1;
            g_edge_active = false;
            if (was_active) {
                request_quick_menu_release(final_x, final_vx);
                return 1;
            }
            if (!touch_enabled()) return 1;
        }
    }
    if ((debug_trace_button_enabled() || screenshot_button_enabled()) &&
        (kind == AMOTION_EVENT_ACTION_DOWN || kind == AMOTION_EVENT_ACTION_POINTER_DOWN)) {
        if (g_w > 0.f && g_h > 0.f) {
            const float x = AMotionEvent_getX(e, index), y = AMotionEvent_getY(e, index);
            const float nx = x / g_w, ny = y / g_h, asp = g_w / g_h;
            if (debug_trace_button_enabled() && hit_debug_trace_button(nx, ny, asp)) {
                trigger_debug_trace();
                return 1;
            }
            if (screenshot_button_enabled() && hit_shot_button(nx, ny, asp)) {
                fire_touch_haptic(false);
                trigger_screenshot_capture();
                return 1;
            }
        }
    }
    if (!touch_enabled()) return 0;  // NX_TOUCH_SHOW=0
    g_last_touch_ns = now;
    if (kind == AMOTION_EVENT_ACTION_DOWN || kind == AMOTION_EVENT_ACTION_POINTER_DOWN) {
        if (kind == AMOTION_EVENT_ACTION_DOWN) g_touches.clear();  // primary touch start guarantees no prior fingers remain
        float x = AMotionEvent_getX(e, index), y = AMotionEvent_getY(e, index);
        int32_t id = AMotionEvent_getPointerId(e, index);
        g_touches.erase(std::remove_if(g_touches.begin(), g_touches.end(), [&](const Touch& t) { return t.id == id; }),
                        g_touches.end());
        g_gamepad = false;
        size_t drawn = 0;
        touch_buttons(drawn);
        if (drawn) {  // a drawn layout (touch_layout.cpp): its buttons first, stick rings, then drag
            const float nx = x / g_w, ny = y / g_h, aspect = g_w / g_h;
            uint64_t b = touch_hit(nx, ny, aspect);
            Stick stick = kNoStick;
            if (!b) {
                if (touch_rstick_visible()) {
                    float rx, ry, rr;
                    touch_rstick_rest(rx, ry, rr);
                    if (std::hypot((nx - rx) * aspect, ny - ry) <= rr * 1.25f) stick = kRightStick;
                }
                if (stick == kNoStick && touch_stick_visible()) {
                    float sx, sy, sr;
                    touch_stick_rest(sx, sy, sr);
                    if (std::hypot((nx - sx) * aspect, ny - sy) <= sr * 1.25f) stick = kLeftStick;
                }
                if (stick == kNoStick) {
                    bool left = touch_stick_side(nx);
                    stick = left ? kLeftStick : touch_right_stick() ? kRightStick : kNoStick;
                }
            }
            const bool is_dpad = (b & (kUp | kDown | kLeft | kRight)) != 0;
            if (b) fire_touch_haptic(false);
            if (b || stick) g_touches.push_back({id, x, y, x, y, x, y, now, stick, b, now, is_dpad});
        } else {
            bool left = x < g_w * 0.5f;
            const uint64_t b = left ? 0 : touch_button(x, y);
            if (b) fire_touch_haptic(false);
            g_touches.push_back({id, x, y, x, y, x, y, now, left ? kLeftStick : kNoStick, b, now, false});
        }
    } else if (kind == AMOTION_EVENT_ACTION_UP || kind == AMOTION_EVENT_ACTION_POINTER_UP ||
               kind == AMOTION_EVENT_ACTION_CANCEL) {
        int32_t id = AMotionEvent_getPointerId(e, index);
        const bool all = kind == AMOTION_EVENT_ACTION_UP || kind == AMOTION_EVENT_ACTION_CANCEL;
        g_touches.erase(std::remove_if(g_touches.begin(), g_touches.end(),
                                       [&](const Touch& t) {
                                           if (!all && t.id != id) return false;
                                           release_touch(t, now);
                                           return true;
                                       }),
                        g_touches.end());
    } else if (kind == AMOTION_EVENT_ACTION_MOVE) {
        size_t drawn = 0;
        touch_buttons(drawn);
        size_t count = AMotionEvent_getPointerCount(e);
        // Prune any touch whose pointer id is no longer reported by Android (prevents stuck ZR/buttons).
        g_touches.erase(std::remove_if(g_touches.begin(), g_touches.end(),
                                       [&](const Touch& t) {
                                           for (size_t k = 0; k < count; k++)
                                               if (AMotionEvent_getPointerId(e, k) == t.id) return false;
                                           return true;
                                       }),
                        g_touches.end());
        const float radius = std::max(1.f, g_h * 0.12f);
        for (size_t k = 0; k < count; k++) {
            int32_t id = AMotionEvent_getPointerId(e, k);
            for (auto& t : g_touches)
                if (t.id == id) {
                    t.x = AMotionEvent_getX(e, k);
                    t.y = AMotionEvent_getY(e, k);
                    if (t.stick != kNoStick) {
                        if (t.stick == kLeftStick && stick_recenter_enabled() && g_w > 0.f && g_h > 0.f) {
                            const float dx = t.x - t.x0;
                            const float dy = t.y - t.y0;
                            const float dist = std::hypot(dx, dy);
                            const float max_d = radius * 1.15f;
                            if (dist > max_d) {
                                const float s = max_d / dist;
                                const float min_x = touch_mirrored() ? (0.52f * g_w) : (0.04f * g_w);
                                const float max_x = touch_mirrored() ? (0.96f * g_w) : (0.48f * g_w);
                                t.x0 = std::clamp(t.x - dx * s, min_x, max_x);
                                t.y0 = std::clamp(t.y - dy * s, 0.12f * g_h, 0.92f * g_h);
                            }
                        }
                        advance_touch_smooth(t, now, radius);
                    } else {
                        const uint64_t prev_b = t.button;
                        if (drawn) {
                            t.button = t.is_dpad ? touch_hit_dpad_slide(t.x / g_w, t.y / g_h, g_w / g_h)
                                                 : touch_hit(t.x / g_w, t.y / g_h, g_w / g_h);
                        } else {
                            t.button = touch_button(t.x, t.y);
                        }
                        if (t.is_dpad && t.button != prev_b && t.button != 0) fire_touch_haptic(true);
                    }
                }
        }
    }
    return 1;
}

bool headless() {  // NX_HEADLESS (platform.h)
    static const bool on = std::getenv("NX_HEADLESS") != nullptr;
    return on;
}

void read_pad(PadState& p) {
    std::lock_guard lk(g_in);
    p.buttons |= g_key_buttons | g_axis_buttons;
    if (g_pad_buttons.lx || g_pad_buttons.ly) {
        p.lx = g_pad_buttons.lx;
        p.ly = g_pad_buttons.ly;
    }
    p.rx = g_pad_buttons.rx;
    p.ry = g_pad_buttons.ry;
    float radius = std::max(1.f, g_h * 0.12f);
    size_t drawn = 0;
    touch_buttons(drawn);
    const uint64_t now = monotonic_ns();
    g_latched.erase(std::remove_if(g_latched.begin(), g_latched.end(), [&](const Latch& l) { return now >= l.until_ns; }),
                    g_latched.end());
    for (const auto& l : g_latched) p.buttons |= l.button;
    const bool smooth = stick_smooth_enabled();
    for (auto& t : g_touches) {
        if (t.stick != kNoStick) advance_touch_smooth(t, now, radius);
        float dx = (t.sx - t.x0) / radius, dy = (t.sy - t.y0) / radius;
        if (t.stick == kLeftStick) {
            if (smooth) {
                float ox = 0.f, oy = 0.f;
                shape_stick_axis(dx, dy, stick_sens(), 0.04f, 1.0f, ox, oy);
                p.lx = int32_t(ox * kStickMax);
                p.ly = int32_t(oy * kStickMax);
            } else {
                float sx = dx * stick_sens();
                float sy = -dy * stick_sens();
                p.lx = int32_t(std::clamp(sx, -1.f, 1.f) * kStickMax);
                p.ly = int32_t(std::clamp(sy, -1.f, 1.f) * kStickMax);
            }
            // A drawn layout's stick pushed nearly all the way may hold a button too (Wonder: Y, dash), so running
            // needs no second thumb on the right side.
            if (drawn && std::abs(dx) > 0.85f) p.buttons |= touch_stick_full_button();
        } else if (t.stick == kRightStick) {
            if (smooth) {
                float ox = 0.f, oy = 0.f;
                shape_stick_axis(dx, dy, camera_sens(), 0.04f, 1.35f, ox, oy);
                p.rx = int32_t(ox * kStickMax);
                p.ry = int32_t(oy * kStickMax);
            } else {
                float sx = dx * camera_sens();
                float sy = -dy * camera_sens();
                p.rx = int32_t(std::clamp(sx, -1.f, 1.f) * kStickMax);
                p.ry = int32_t(std::clamp(sy, -1.f, 1.f) * kStickMax);
            }
        } else {
            p.buttons |= t.button;
        }
    }
    input_script(p);  // NX_INPUT_SCRIPT (config.txt): scripted runs on the phone, as on the Mac
}

// The drawn layout's buttons (brighter while pressed) and the stick under the thumb; nothing while a controller is
// in use or for games without a drawn layout.
size_t touch_overlay(OverlayShape* out, size_t max) {
    size_t n = 0, k = 0;
    const TouchButton* b = touch_buttons(n);
    std::lock_guard lk(g_in);
    const uint64_t now = monotonic_ns();
    auto append_debug_btn = [&](float shade, bool hide_unless_flashed) {
        if (debug_trace_button_enabled() && k < max) {
            const bool flashed = now < g_debug_trace_flash_until_ns.load(std::memory_order_relaxed);
            if (!hide_unless_flashed || flashed) {
                out[k++] = {kDebugTraceBtnX, kDebugTraceBtnY, kDebugTraceBtnR,
                            flashed ? 0.85f : std::min(1.0f, 0.22f * shade),
                            touch_shape_payload(touch_label(kGlyphL, kGlyphDigit0), kOverlayCircle, flashed)};
            }
        }
        if (screenshot_button_enabled() && !touch_shot_hidden() && k < max) {
            const bool flashed = now < g_shot_flash_until_ns.load(std::memory_order_relaxed);
            if (!hide_unless_flashed || flashed) {
                float sx = 0.775f, sy = 0.145f, sr = 0.046f;
                touch_shot_rest(sx, sy, sr);
                out[k++] = {sx, sy, sr,
                            flashed ? 0.90f : std::min(1.0f, 0.22f * shade),
                            touch_shape_payload(0u, kOverlayCamera, flashed)};
            }
        }
    };
    if (!n || g_gamepad || !touch_enabled() || touch_hidden()) {
        // Auto-hide completely while using a controller (or after 8 s idle when touch controls are hidden);
        // tapping top-center directly still captures and briefly flashes the button without waking touch UI.
        const bool recently_touched = (!g_gamepad && g_last_touch_ns != 0 && now - g_last_touch_ns <= kTouchIdleNs);
        append_debug_btn(touch_opacity_scale(), !recently_touched);
        return k;
    }
    // Dimmed to a third while nobody touches the screen (cutscenes, videos), back at once on the next touch.
    const bool idle = g_touches.empty() && now - g_last_touch_ns > kTouchIdleNs;
    const float shade = touch_opacity_scale() * (idle ? 0.35f : 1.0f);
    Touch* stick = nullptr;
    Touch* camera = nullptr;
    uint64_t held = 0;
    for (auto& t : g_touches) {
        if (t.stick == kLeftStick) stick = &t;
        if (t.stick == kRightStick) camera = &t;
        held |= t.button;
    }
    const float smooth_radius = std::max(1.f, g_h * 0.12f);
    if (stick) advance_touch_smooth(*stick, now, smooth_radius);
    if (camera) advance_touch_smooth(*camera, now, smooth_radius);
    for (const auto& l : g_latched) held |= l.button;
    for (size_t i = 0; i < n && k < max; i++) {
        if (b[i].kind == kOverlayDpadCross) {
            const uint32_t arm_mask = ((held & kUp) ? 1u : 0u) | ((held & kDown) ? 2u : 0u) |
                                      ((held & kLeft) ? 4u : 0u) | ((held & kRight) ? 8u : 0u);
            out[k++] = {b[i].x, b[i].y, b[i].r, std::min(1.0f, 0.22f * shade),
                        touch_shape_payload(arm_mask, kOverlayDpadCross, arm_mask != 0u)};
        } else {
            const bool is_held = (held & b[i].button) != 0;
            out[k++] = {b[i].x, b[i].y, b[i].r, std::min(1.0f, (is_held ? 0.50f : 0.22f) * shade),
                        touch_shape_payload(b[i].label, b[i].kind, is_held)};
        }
    }
    // Left analog stick: compass well + tactile double-ring thumb cap.
    if (touch_stick_visible()) {
        float sx, sy, sr;
        touch_stick_rest(sx, sy, sr);
        if (stick && k + 2 <= max) {
            const float dx = (stick->sx - stick->x0) / g_h;
            const float dy = (stick->sy - stick->y0) / g_h;
            const float len = std::hypot(dx, dy);
            const float s = len > sr ? sr / len : 1.f;
            out[k++] = {stick->x0 / g_w, stick->y0 / g_h, sr, std::min(1.0f, 0.24f * shade),
                        touch_shape_payload(0u, kOverlayStickWell, true)};
            out[k++] = {(stick->x0 / g_h + dx * s) * g_h / g_w, stick->y0 / g_h + dy * s, sr * 0.45f,
                        std::min(1.0f, 0.50f * shade), touch_shape_payload(0u, kOverlayStickCap, true)};
        } else if (k + 2 <= max) {
            out[k++] = {sx, sy, sr, std::min(1.0f, 0.16f * shade),
                        touch_shape_payload(0u, kOverlayStickWell, false)};
            out[k++] = {sx, sy, sr * 0.44f, std::min(1.0f, 0.24f * shade),
                        touch_shape_payload(0u, kOverlayStickCap, false)};
        }
    }
    // Right analog stick (camera): drawn at rest and floating under active drag.
    if (touch_rstick_visible()) {
        float rx, ry, rr;
        touch_rstick_rest(rx, ry, rr);
        if (camera && k + 2 <= max) {
            const float dx = (camera->sx - camera->x0) / g_h;
            const float dy = (camera->sy - camera->y0) / g_h;
            const float len = std::hypot(dx, dy);
            const float s = len > rr ? rr / len : 1.f;
            out[k++] = {camera->x0 / g_w, camera->y0 / g_h, rr, std::min(1.0f, 0.24f * shade),
                        touch_shape_payload(0u, kOverlayStickWell, true)};
            out[k++] = {(camera->x0 / g_h + dx * s) * g_h / g_w, camera->y0 / g_h + dy * s, rr * 0.45f,
                        std::min(1.0f, 0.50f * shade), touch_shape_payload(0u, kOverlayStickCap, true)};
        } else if (k + 2 <= max) {
            out[k++] = {rx, ry, rr, std::min(1.0f, 0.16f * shade),
                        touch_shape_payload(0u, kOverlayStickWell, false)};
            out[k++] = {rx, ry, rr * 0.44f, std::min(1.0f, 0.24f * shade),
                        touch_shape_payload(0u, kOverlayStickCap, false)};
        }
    } else if (camera && k + 2 <= max) {
        const float rr = 0.12f;
        const float dx = (camera->sx - camera->x0) / g_h;
        const float dy = (camera->sy - camera->y0) / g_h;
        const float len = std::hypot(dx, dy);
        const float s = len > rr ? rr / len : 1.f;
        out[k++] = {camera->x0 / g_w, camera->y0 / g_h, rr, std::min(1.0f, 0.24f * shade),
                    touch_shape_payload(0u, kOverlayStickWell, true)};
        out[k++] = {(camera->x0 / g_h + dx * s) * g_h / g_w, camera->y0 / g_h + dy * s, rr * 0.45f,
                    std::min(1.0f, 0.50f * shade), touch_shape_payload(0u, kOverlayStickCap, true)};
    }
    append_debug_btn(shade, false);
    return k;
}

void set_touch_active_from_menu() {
    std::lock_guard lk(g_in);
    g_gamepad = false;
    g_last_touch_ns = monotonic_ns();
}

void input_reload_live_settings() {
    g_swap_abxy_live.store(-1, std::memory_order_relaxed);
    g_stick_smooth_live.store(-1, std::memory_order_relaxed);
    g_touch_haptics_live.store(-1, std::memory_order_relaxed);
    g_stick_deadzone_live.store(-1, std::memory_order_relaxed);
    g_stick_recenter_live.store(-1, std::memory_order_relaxed);
    g_shot_btn_live.store(-1, std::memory_order_relaxed);
    g_remap_gen.fetch_add(1, std::memory_order_release);
}

void clear_held_inputs() {
    std::lock_guard lk(g_in);
    clear_held_inputs_locked();
}

}  // namespace nx::plat
