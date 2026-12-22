// Drawn touch controls (docs/nvn/ANDROID-PORT.md A4): procedural SDF button layouts per game, hit-tested by
// platform_android_input.cpp and drawn by the NVN present pass (nvn_present.cpp, tools/shaders/present/overlay.frag)
// over the picture.
#include "touch_layout.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <nx/game.h>

namespace nx::plat {

namespace {

struct Named {
    const char* name;  // for NX_TOUCH_LAYOUT
    TouchButton b;
};

// x, y: 0..1 across the landscape screen; r: a fraction of the screen height.
const Named kWonder[] = {
    {"A", {0.905f, 0.74f, 0.105f, kA, touch_label(kGlyphA)}},
    {"B", {0.775f, 0.86f, 0.085f, kB, touch_label(kGlyphB)}},
    {"Y", {0.775f, 0.60f, 0.085f, kY, touch_label(kGlyphY)}},
    {"X", {0.905f, 0.47f, 0.075f, kX, touch_label(kGlyphX)}},
    {"ZR", {0.955f, 0.25f, 0.055f, kZR, touch_label(kGlyphZ, kGlyphR)}},
    {"R", {0.955f, 0.07f, 0.045f, kR, touch_label(kGlyphR)}},
    {"L", {0.045f, 0.07f, 0.045f, kL, touch_label(kGlyphL)}},
    {"PLUS", {0.545f, 0.07f, 0.040f, kPlus, touch_label(kGlyphPlus)}},
    {"MINUS", {0.455f, 0.07f, 0.040f, kMinus, touch_label(kGlyphMinus)}},
};

// P5R v2 ergonomic layout (20:9 / 392 dp reference; automatically adapted by DPI & aspect ratio):
// contoured swept ZL/ZR over rounded L/R bumper pills (clearing top-left FPS HUD), joined X-gap cross D-pad,
// symmetric chamfered-octagon L3/R3 badges, bottom-center -/+ pills, tight A/B/X/Y diamond, visible left stick,
// and floating-only right camera stick (invisible until dragging the right side of the screen).
const Named kP5R[] = {
    {"A", {0.898f, 0.725f, 0.072f, kA, touch_label(kGlyphA), kOverlayCircle}},
    {"B", {0.842f, 0.849f, 0.072f, kB, touch_label(kGlyphB), kOverlayCircle}},
    {"X", {0.842f, 0.601f, 0.072f, kX, touch_label(kGlyphX), kOverlayCircle}},
    {"Y", {0.786f, 0.725f, 0.072f, kY, touch_label(kGlyphY), kOverlayCircle}},
    {"R", {0.918f, 0.303f, 0.074f, kR, touch_label(kGlyphR), kOverlayBumper}},
    {"ZR", {0.918f, 0.155f, 0.074f, kZR, touch_label(kGlyphZ, kGlyphR), kOverlayTriggerR}},
    {"L", {0.082f, 0.303f, 0.074f, kL, touch_label(kGlyphL), kOverlayBumper}},
    {"ZL", {0.082f, 0.155f, 0.074f, kZL, touch_label(kGlyphZ, kGlyphL), kOverlayTriggerL}},
    {"MINUS", {0.445f, 0.915f, 0.046f, kMinus, touch_label(kGlyphMinus), kOverlayUtilityPill}},
    {"PLUS", {0.555f, 0.915f, 0.046f, kPlus, touch_label(kGlyphPlus), kOverlayUtilityPill}},
    {"DPAD", {0.295f, 0.775f, 0.142f, kUp | kDown | kLeft | kRight, 0u, kOverlayDpadCross}},
    {"L3", {0.068f, 0.480f, 0.058f, kStickL, touch_label(kGlyphL, kGlyph3), kOverlayOctagon}},
    {"R3", {0.932f, 0.480f, 0.058f, kStickR, touch_label(kGlyphR, kGlyph3), kOverlayOctagon}},
};

struct Layout {
    const char* game;
    const Named* buttons;
    size_t count;
    bool right_stick;
    uint64_t stick_full;
    float stick_x, stick_y;  // where the left stick's ring is drawn at rest (radius kStickRing)
    bool require_v2_dpad;    // ignore legacy v1 NX_TOUCH_LAYOUT strings lacking DPAD:
    float rstick_x = 0.0f, rstick_y = 0.0f, rstick_r = 0.0f;  // optional drawn right stick (> 0 to show)
};

const Layout kLayouts[] = {
    {"wonder", kWonder, std::size(kWonder), false, kY, 0.15f, 0.72f, false},
    {"p5r", kP5R, std::size(kP5R), true, 0, 0.122f, 0.725f, true},
};

const Layout* layout() {
    static const Layout* l = [] () -> const Layout* {
        for (const auto& k : kLayouts)
            if (std::strcmp(game::kInfo.id, k.game) == 0) return &k;
        return nullptr;
    }();
    return l;
}

bool is_button_hidden(const char* name) {
    const char* e = std::getenv("NX_TOUCH_HIDDEN");
    if (!e || !*e) return false;
    const std::string all = e;
    const size_t len = std::strlen(name);
    size_t pos = 0;
    while (pos < all.size()) {
        size_t end = all.find_first_of(",;", pos);
        if (end == std::string::npos) end = all.size();
        size_t lo = pos, hi = end;
        while (lo < hi && all[lo] == ' ') lo++;
        while (hi > lo && all[hi - 1] == ' ') hi--;
        if (hi - lo == len && all.compare(lo, len, name) == 0) return true;
        pos = end + 1;
    }
    return false;
}

// NX_TOUCH_LAYOUT=A:x,y,r;B:...: the launcher's place for `name` (x, y across the screen, r a fraction of its height).
bool layout_entry(const char* name, float& x, float& y, float& r) {
    const char* e = std::getenv("NX_TOUCH_LAYOUT");
    if (!e) return false;
    const Layout* l = layout();
    if (l && l->require_v2_dpad && std::strstr(e, "DPAD:") == nullptr) return false;
    const std::string all = e;
    const size_t len = std::strlen(name);
    size_t pos = 0;
    while (pos < all.size()) {
        size_t end = all.find(';', pos);
        if (end == std::string::npos) end = all.size();
        const std::string item = all.substr(pos, end - pos);
        pos = end + 1;
        float ix, iy, ir;
        if (item.size() <= len || item.compare(0, len, name) != 0 || item[len] != ':' ||
            std::sscanf(item.c_str() + len + 1, "%f,%f,%f", &ix, &iy, &ir) != 3)
            continue;
        if (ix < 0 || ix > 1 || iy < 0 || iy > 1 || ir <= 0.01f || ir >= 0.3f) return false;
        x = ix, y = iy, r = ir;
        return true;
    }
    return false;
}

int env_int(const char* name, int fallback) {
    const char* e = std::getenv(name);
    return e && *e ? std::atoi(e) : fallback;
}

// Adapt 20:9 / 392dp reference coordinates to the active device's physical screen height (DPI) and aspect ratio
// (matches ControlsEditor.java adaptDefault() 1:1). Applied only to default positions without saved v2 overrides.
void adapt_default_for_device(float& x, float& y, float& r) {
    static constexpr float kRefAspect = 20.0f / 9.0f;
    uint32_t sw = 0, sh = 0;
    screen_size(sw, sh);
    const float aspect = (sw > 0 && sh > 0) ? std::max(1.33f, float(sw) / float(sh)) : kRefAspect;
    const float sw_dp = std::max(240.0f, screen_smallest_width_dp());
    const float dev_scale = std::clamp(392.0f / sw_dp, 0.72f, 1.15f);
    const float sx = (kRefAspect / aspect) * dev_scale;

    r *= dev_scale;
    if (std::abs(x - 0.5f) < 0.12f) {
        x = std::clamp(0.5f + (x - 0.5f) * sx, 0.25f, 0.75f);
    } else if (x < 0.5f) {
        x = std::clamp(x * sx, 0.03f, 0.46f);
    } else {
        x = std::clamp(1.0f - (1.0f - x) * sx, 0.54f, 0.97f);
    }
    if (y < 0.35f) {
        y = std::clamp(y * dev_scale, 0.04f, 0.45f);
    } else if (y > 0.55f) {
        y = std::clamp(1.0f - (1.0f - y) * dev_scale, 0.50f, 0.96f);
    }
}

// The layout as the launcher set it (config.txt, which becomes the environment): NX_TOUCH_LAYOUT replaces the positions
// and radii of the named buttons, NX_TOUCH_SIZE (50..160, percent) scales every radius and group spacing (rescaling
// saved ABXY and ZL/L, ZR/R layouts from NX_TOUCH_LAYOUT_SIZE so users don't have to hit Reset on size changes).
const std::vector<TouchButton>& buttons() {
    static const std::vector<TouchButton> v = [] {
        std::vector<TouchButton> all;
        std::vector<bool> is_default;
        std::vector<bool> hidden;
        const Layout* l = layout();
        if (!l) return all;
        all.reserve(l->count);
        is_default.reserve(l->count);
        hidden.reserve(l->count);
        for (size_t k = 0; k < l->count; k++) {
            TouchButton tb = l->buttons[k].b;
            const bool custom = layout_entry(l->buttons[k].name, tb.x, tb.y, tb.r);
            if (!custom && l->require_v2_dpad) {
                adapt_default_for_device(tb.x, tb.y, tb.r);
            }
            all.push_back(tb);
            is_default.push_back(!custom);
            hidden.push_back(is_button_hidden(l->buttons[k].name));
        }
        const float scale = float(std::clamp(env_int("NX_TOUCH_SIZE", 100), 50, 160)) / 100.0f;
        const float saved_scale = float(std::clamp(env_int("NX_TOUCH_LAYOUT_SIZE", 100), 50, 160)) / 100.0f;
        const float saved_ratio = scale / saved_scale;
        if (l->require_v2_dpad) {
            // Keep ABXY diamond and ZL/L, ZR/R stacks tight and gap-free across 80% / 100% / 125% sizes for both
            // default layouts (from 100%) and saved ControlsEditor layouts (from NX_TOUCH_LAYOUT_SIZE).
            float def_cx = 0.0f, def_cy = 0.0f, cust_cx = 0.0f, cust_cy = 0.0f;
            int def_n = 0, cust_n = 0;
            for (size_t i = 0; i < all.size(); i++) {
                if (all[i].button & (kA | kB | kX | kY)) {
                    if (is_default[i]) {
                        def_cx += all[i].x, def_cy += all[i].y, def_n++;
                    } else {
                        cust_cx += all[i].x, cust_cy += all[i].y, cust_n++;
                    }
                }
            }
            if (def_n == 4 && std::abs(scale - 1.0f) > 0.005f) {
                def_cx *= 0.25f, def_cy *= 0.25f;
                for (size_t i = 0; i < all.size(); i++) {
                    if (is_default[i] && (all[i].button & (kA | kB | kX | kY))) {
                        all[i].x = std::clamp(def_cx + (all[i].x - def_cx) * scale, 0.03f, 0.97f);
                        all[i].y = std::clamp(def_cy + (all[i].y - def_cy) * scale, 0.04f, 0.96f);
                    }
                }
            } else if (cust_n == 4 && std::abs(saved_ratio - 1.0f) > 0.005f) {
                cust_cx *= 0.25f, cust_cy *= 0.25f;
                for (size_t i = 0; i < all.size(); i++) {
                    if (!is_default[i] && (all[i].button & (kA | kB | kX | kY))) {
                        all[i].x = std::clamp(cust_cx + (all[i].x - cust_cx) * saved_ratio, 0.03f, 0.97f);
                        all[i].y = std::clamp(cust_cy + (all[i].y - cust_cy) * saved_ratio, 0.04f, 0.96f);
                    }
                }
            }
            auto scale_pair = [&](uint64_t b1, uint64_t b2) {
                int i1 = -1, i2 = -1;
                for (size_t i = 0; i < all.size(); i++) {
                    if (all[i].button == b1) i1 = int(i);
                    if (all[i].button == b2) i2 = int(i);
                }
                if (i1 < 0 || i2 < 0) return;
                if (is_default[i1] && is_default[i2]) {
                    if (std::abs(scale - 1.0f) > 0.005f) {
                        const float my = 0.5f * (all[i1].y + all[i2].y);
                        all[i1].y = std::clamp(my + (all[i1].y - my) * scale, 0.04f, 0.45f);
                        all[i2].y = std::clamp(my + (all[i2].y - my) * scale, 0.04f, 0.45f);
                    }
                } else if (!is_default[i1] && !is_default[i2]) {
                    if (std::abs(saved_ratio - 1.0f) > 0.005f) {
                        const float mx = 0.5f * (all[i1].x + all[i2].x);
                        const float my = 0.5f * (all[i1].y + all[i2].y);
                        all[i1].x = std::clamp(mx + (all[i1].x - mx) * saved_ratio, 0.03f, 0.97f);
                        all[i2].x = std::clamp(mx + (all[i2].x - mx) * saved_ratio, 0.03f, 0.97f);
                        all[i1].y = std::clamp(my + (all[i1].y - my) * saved_ratio, 0.04f, 0.96f);
                        all[i2].y = std::clamp(my + (all[i2].y - my) * saved_ratio, 0.04f, 0.96f);
                    }
                }
            };
            scale_pair(kZL, kL);
            scale_pair(kZR, kR);
        }
        std::vector<TouchButton> out;
        out.reserve(all.size());
        for (size_t i = 0; i < all.size(); i++) {
            if (hidden[i]) continue;
            all[i].r *= scale;
            out.push_back(all[i]);
        }
        return out;
    }();
    return v;
}

}  // namespace

std::atomic<int> g_touch_enabled_live{-1};
std::atomic<int> g_touch_hidden_live{-1};
std::atomic<int> g_touch_opacity_live{-1};

bool compute_touch_enabled() {
    const char* e = std::getenv("NX_TOUCH_SHOW");
    return !(e && e[0] == '0');
}

bool compute_touch_hidden() {
    const char* e_hide = std::getenv("NX_TOUCH_HIDE");
    if (e_hide && e_hide[0] == '1') return true;
    const char* e_show = std::getenv("NX_TOUCH_SHOW");
    if (e_show && (e_show[0] == '2' || std::strcmp(e_show, "hide") == 0 || std::strcmp(e_show, "hidden") == 0)) return true;
    const char* e_op = std::getenv("NX_TOUCH_OPACITY");
    if (e_op && std::strcmp(e_op, "0") == 0) return true;
    return false;
}

int compute_touch_opacity_pct() {
    return std::clamp(env_int("NX_TOUCH_OPACITY", 85), 10, 100);
}

void touch_reload_live_settings() {
    g_touch_enabled_live.store(compute_touch_enabled() ? 1 : 0, std::memory_order_relaxed);
    g_touch_hidden_live.store(compute_touch_hidden() ? 1 : 0, std::memory_order_relaxed);
    g_touch_opacity_live.store(compute_touch_opacity_pct(), std::memory_order_relaxed);
}

// NX_TOUCH_SHOW=0 (launcher: On-screen buttons off): nothing is drawn and touches are ignored.
bool touch_enabled() {
    int v = g_touch_enabled_live.load(std::memory_order_relaxed);
    if (v < 0) {
        v = compute_touch_enabled() ? 1 : 0;
        g_touch_enabled_live.store(v, std::memory_order_relaxed);
    }
    return v != 0;
}

// NX_TOUCH_HIDE=1: on-screen controls are invisible (not drawn), but touch inputs continue to register.
bool touch_hidden() {
    int v = g_touch_hidden_live.load(std::memory_order_relaxed);
    if (v < 0) {
        v = compute_touch_hidden() ? 1 : 0;
        g_touch_hidden_live.store(v, std::memory_order_relaxed);
    }
    return v != 0;
}

// NX_TOUCH_MIRROR=1 (left-handed): the stick takes the right half of the screen instead of the left.
bool touch_mirrored() {
    static const bool on = [] {
        const char* e = std::getenv("NX_TOUCH_MIRROR");
        return e && e[0] == '1';
    }();
    return on;
}

bool touch_stick_visible() {
    static const bool vis = !is_button_hidden("STICK");
    return vis;
}

bool touch_rstick_visible() {
    static const bool vis = [] {
        const Layout* l = layout();
        return l && l->right_stick && l->rstick_r > 0.0f && !is_button_hidden("RSTICK");
    }();
    return vis;
}

// NX_TOUCH_OPACITY (10..100, default 85): the drawn buttons' brightness relative to the original look.
float touch_opacity_scale() {
    int v = g_touch_opacity_live.load(std::memory_order_relaxed);
    if (v < 0) {
        v = compute_touch_opacity_pct();
        g_touch_opacity_live.store(v, std::memory_order_relaxed);
    }
    return float(v) / 85.0f;
}

const TouchButton* touch_buttons(size_t& count) {
    count = buttons().size();
    return count ? buttons().data() : nullptr;
}

bool touch_right_stick() { return layout() && layout()->right_stick; }

// The stick's ring at rest: the layout's place (NX_TOUCH_MIRROR=1: mirrored), or the launcher's (STICK:x,y,r).
void touch_stick_rest(float& x, float& y, float& r) {
    struct Rest {
        float x, y, r;
    };
    static const Rest rest = [] {
        const Layout* l = layout();
        Rest v{l ? l->stick_x : 0.15f, l ? l->stick_y : 0.72f, kStickRing};
        if (touch_mirrored()) v.x = 1 - v.x;
        if (!layout_entry("STICK", v.x, v.y, v.r) && l && l->require_v2_dpad) {
            adapt_default_for_device(v.x, v.y, v.r);
        }
        return v;
    }();
    x = rest.x, y = rest.y, r = rest.r;
}

void touch_rstick_rest(float& x, float& y, float& r) {
    struct Rest {
        float x, y, r;
    };
    static const Rest rest = [] {
        const Layout* l = layout();
        Rest v{l && l->rstick_r > 0.0f ? l->rstick_x : 0.665f,
               l && l->rstick_r > 0.0f ? l->rstick_y : 0.785f,
               l && l->rstick_r > 0.0f ? l->rstick_r : 0.105f};
        if (touch_mirrored()) v.x = 1 - v.x;
        if (!layout_entry("RSTICK", v.x, v.y, v.r) && l && l->require_v2_dpad) {
            adapt_default_for_device(v.x, v.y, v.r);
        }
        return v;
    }();
    x = rest.x, y = rest.y, r = rest.r;
}

bool touch_shot_hidden() {
    static const bool hid = is_button_hidden("SHOT");
    return hid;
}

void touch_shot_rest(float& x, float& y, float& r) {
    struct Rest {
        float x, y, r;
    };
    static const Rest rest = [] {
        Rest v{0.775f, 0.145f, 0.046f};
        const Layout* l = layout();
        if (!layout_entry("SHOT", v.x, v.y, v.r) && l && l->require_v2_dpad) {
            adapt_default_for_device(v.x, v.y, v.r);
        }
        return v;
    }();
    x = rest.x, y = rest.y, r = rest.r;
}

bool touch_stick_side(float x) {
    float sx, sy, sr;
    touch_stick_rest(sx, sy, sr);
    return sx < 0.5f ? x < 0.5f : x >= 0.5f;
}

uint64_t touch_stick_full_button() { return layout() ? layout()->stick_full : 0; }

namespace {
uint64_t dpad_cross_dir(float vx, float vy) {
    const float ax = std::abs(vx), ay = std::abs(vy);
    uint64_t dir = 0;
    // 8-way sector split (tan 22.5 deg = 0.4142): clean cardinals + smooth diagonals.
    if (ax > 0.4142f * ay) dir |= (vx < 0.0f ? kLeft : kRight);
    if (ay > 0.4142f * ax) dir |= (vy < 0.0f ? kUp : kDown);
    if (!dir) dir = (ax >= ay) ? (vx < 0.0f ? kLeft : kRight) : (vy < 0.0f ? kUp : kDown);
    return dir;
}
}  // namespace

uint64_t touch_hit(float x, float y, float aspect) {
    size_t n = 0;
    const TouchButton* b = touch_buttons(n);
    uint64_t best = 0;
    float best_d = 1e9f;
    constexpr uint64_t kDpadMask = kUp | kDown | kLeft | kRight;
    uint64_t dpad_hits = 0;
    for (size_t k = 0; k < n; k++) {
        const float vx = (x - b[k].x) * aspect;
        const float vy = y - b[k].y;
        const float r = b[k].r;
        if (b[k].kind == kOverlayDpadCross) {
            const float d = std::hypot(vx, vy) / r;
            if (d < 1.28f && d < best_d) {
                best = dpad_cross_dir(vx, vy);
                best_d = d;
            }
            continue;
        }
        if (b[k].kind == kOverlayBumper || b[k].kind == kOverlayTriggerL || b[k].kind == kOverlayTriggerR) {
            const float d = std::max(std::abs(vx) / (1.85f * r), std::abs(vy) / (0.88f * r));
            if (d < 1.22f && d < best_d) best = b[k].button, best_d = d;
            continue;
        }
        if (b[k].kind == kOverlayUtilityPill) {
            const float d = std::max(std::abs(vx) / (1.42f * r), std::abs(vy) / (0.82f * r));
            if (d < 1.30f && d < best_d) best = b[k].button, best_d = d;
            continue;
        }
        float d = std::hypot(vx, vy) / r;
        if ((b[k].button & kDpadMask) && d < 1.45f) dpad_hits |= b[k].button;
        if (d < 1.25f && d < best_d) best = b[k].button, best_d = d;  // a little past the drawn edge still counts
    }
    if ((best & kDpadMask) && dpad_hits) {
        if ((dpad_hits & (kUp | kDown)) == (kUp | kDown)) dpad_hits &= (best & (kUp | kDown)) | kLeft | kRight;
        if ((dpad_hits & (kLeft | kRight)) == (kLeft | kRight)) dpad_hits &= (best & (kLeft | kRight)) | kUp | kDown;
        return dpad_hits;
    }
    return best;
}

uint64_t touch_hit_dpad_slide(float x, float y, float aspect) {
    size_t n = 0;
    const TouchButton* b = touch_buttons(n);
    for (size_t k = 0; k < n; k++) {
        if (b[k].kind != kOverlayDpadCross) continue;
        const float vx = (x - b[k].x) * aspect;
        const float vy = y - b[k].y;
        const float d = std::hypot(vx, vy) / b[k].r;
        if (d < 1.85f) return d < 0.14f ? 0u : dpad_cross_dir(vx, vy);
        return 0u;
    }
    return touch_hit(x, y, aspect);
}

#if !defined(__ANDROID__)
size_t touch_overlay(OverlayShape* out, size_t max) {
    static const bool demo = std::getenv("NX_OVERLAY_DEMO") != nullptr;
    if (!demo) return 0;
    size_t n = 0, k = 0;
    const TouchButton* b = touch_buttons(n);
    for (; k < n && k < max; k++)
        out[k] = {b[k].x, b[k].y, b[k].r, 0.22f, touch_shape_payload(b[k].label, b[k].kind, false)};
    float sx, sy, sr;
    touch_stick_rest(sx, sy, sr);
    if (k + 2 <= max) {
        out[k++] = {sx, sy, sr, 0.16f, touch_shape_payload(0u, kOverlayStickWell, false)};
        out[k++] = {sx, sy, sr * 0.44f, 0.24f, touch_shape_payload(0u, kOverlayStickCap, false)};
    }
    return k;
}
#endif

}  // namespace nx::plat
