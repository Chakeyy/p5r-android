#version 450
#extension GL_GOOGLE_include_directive : require
// Touch controls (P5R minimalist ink-black / cool-silver / subtle muted-crimson press wash) over the target.
// Pipeline blend is ONE + SRC_ALPHA (premultiplied color in .rgb, transmittance in .a; target alpha kept).
#include "overlay.glsl"
layout(location = 0) in vec2 up;
layout(location = 1) flat in int index;
layout(location = 0) out vec4 color;

// Glyph `g` at q (cells: x 0..5 left to right, y 0..7 top to bottom): 1 inside a lit cell.
float glyph(uint g, vec2 q) {
    if (g == 0u || g >= 25u || q.x < 0.0 || q.y < 0.0 || q.x >= 5.0 || q.y >= 7.0) return 0.0;
    uint f = g * 7u + uint(q.y);
    uint row = ov.font[f >> 2u][f & 3u];
    return float((row >> (4u - uint(q.x))) & 1u);
}

float label(uint g1, uint g2, vec2 q) {
    return max(glyph(g1, q), glyph(g2, q - vec2(6.0, 0.0)));
}

float sdRoundedBox(vec2 pt, vec2 b, float cr) {
    vec2 q = abs(pt) - b + cr;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - cr;
}

float sdRoundedBox4(vec2 pt, vec2 b, vec4 r) {
    vec2 rr = (pt.x > 0.0) ? r.xy : r.zw;
    float cr = (pt.y > 0.0) ? rr.y : rr.x;
    vec2 q = abs(pt) - b + cr;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - cr;
}

float mul = 1.0;
vec3 add = vec3(0.0);
void mix_rgb(vec3 c, float t) {
    float k = clamp(t, 0.0, 1.0);
    mul *= 1.0 - k;
    add = add * (1.0 - k) + c * k;
}

// Payload bits in floor(s.w * 0.25): [0..4] g1/arm_mask, [5..9] g2, [10..13] kind, [14] pressed.
void main() {
    // Minimalist P5R palette tokens (calm ink/silver at rest, crisp white rim + subtle muted crimson wash on press)
    const vec3 c_bg    = vec3(0.039, 0.039, 0.051);  // #0A0A0D P5 ink black
    const vec3 c_rule  = vec3(0.722, 0.722, 0.761);  // #B8B8C2 cool muted silver
    const vec3 c_white = vec3(0.965, 0.961, 0.941);  // #F6F5F0 P5 paper white
    const vec3 c_red   = vec3(0.745, 0.165, 0.212);  // #BE2A36 restrained muted crimson

    vec4 s = ov.shape[index];
    float id_f = floor(s.w * 0.25);
    uint id = uint(id_f);
    float a = s.w - id_f * 4.0;
    uint g1 = id & 31u;
    uint g2 = (id >> 5u) & 31u;
    uint kind = (id >> 10u) & 15u;
    bool pressed = (((id >> 14u) & 1u) != 0u) || (a > 0.34);

    vec2 v = vec2((up.x - s.x) * p.off.w, up.y - s.y);
    float sz = s.z;
    float aa = 0.0022;
    float bw = 0.0036;

    // Plain label-only mode (a == 0.0, kind == 0)
    if (a <= 0.0005 && kind == 0u) {
        if (length(v) >= sz || g1 == 0u) discard;
        vec2 q = v / (sz * 0.1) + vec2(g2 != 0u ? 5.5 : 2.5, 3.5);
        mix_rgb(vec3(0.03, 0.03, 0.04), 0.72 * label(g1, g2, q - vec2(0.35)));
        mix_rgb(c_white, label(g1, g2, q));
        color = vec4(add, mul);
        return;
    }

    float d = 0.0;
    float label_scale = sz * 0.10;
    bool draw_glyph = (g1 != 0u);

    if (kind == 1u) {
        // L / R rounded bumper pills
        float sc = pressed ? 0.96 : 1.0;
        d = sdRoundedBox(v, vec2(1.85, 0.86) * sz * sc, 0.36 * sz * sc);
        label_scale = sz * 0.094;
    } else if (kind == 2u) {
        // ZL swept top-left trigger
        float sc = pressed ? 0.96 : 1.0;
        d = sdRoundedBox4(v, vec2(1.85, 0.88) * sz * sc, vec4(0.32, 0.24, 0.88, 0.24) * sz * sc);
        label_scale = sz * 0.090;
    } else if (kind == 3u) {
        // ZR swept top-right trigger
        float sc = pressed ? 0.96 : 1.0;
        d = sdRoundedBox4(v, vec2(1.85, 0.88) * sz * sc, vec4(0.88, 0.24, 0.32, 0.24) * sz * sc);
        label_scale = sz * 0.090;
    } else if (kind == 4u) {
        // Joined Cross D-Pad with transparent blank-space X cut at center
        float dv = sdRoundedBox(v, vec2(0.37, 0.96) * sz, 0.14 * sz);
        float dh = sdRoundedBox(v, vec2(0.96, 0.37) * sz, 0.14 * sz);
        float d_cross = min(dv, dh);
        float d_diag = min(abs(v.x - v.y), abs(v.x + v.y)) * 0.70710678;
        float gap = 0.048 * sz;
        d = max(d_cross, gap - d_diag);

        uint arm_idx = (abs(v.y) >= abs(v.x)) ? (v.y < 0.0 ? 0u : 1u) : (v.x < 0.0 ? 2u : 3u);
        bool arm_hit = ((g1 >> arm_idx) & 1u) != 0u;
        float aa_eff = arm_hit ? min(1.0, a * 2.25) : a;

        if (d > bw + aa) discard;
        float fill_m = 1.0 - smoothstep(-aa, aa, d);
        float rim_m = 1.0 - smoothstep(bw - aa, bw + aa, abs(d));
        mix_rgb(c_bg, fill_m * min(0.58, aa_eff * 1.50));
        mix_rgb(arm_hit ? c_red : c_rule, fill_m * min(0.46, aa_eff * (arm_hit ? 0.72 : 0.18)));
        mix_rgb(arm_hit ? c_white : c_rule, rim_m * min(0.94, aa_eff * 2.55));

        // Vector SDF outward chevron pip on each arm
        vec2 ap = (arm_idx == 0u) ? vec2(v.x, -v.y)
                : (arm_idx == 1u) ? vec2(v.x, v.y)
                : (arm_idx == 2u) ? vec2(v.y, -v.x)
                                  : vec2(v.y, v.x);
        vec2 cp = ap - vec2(0.0, 0.65 * sz);
        float tri = max(abs(cp.x) * 0.866 + cp.y * 0.5 - 0.088 * sz, -cp.y - 0.072 * sz);
        float pip_m = (1.0 - smoothstep(-aa, aa, tri)) * fill_m;
        float pk = min(1.0, aa_eff * 3.2);
        mix_rgb(c_white, pip_m * pk * (arm_hit ? 0.98 : 0.88));
        color = vec4(add, mul);
        return;
    } else if (kind == 5u) {
        // L3 / R3 chamfered octagon plaque
        float sc = pressed ? 0.94 : 1.0;
        vec2 av = abs(v);
        d = max(max(av.x, av.y), (av.x + av.y) * 0.70710678) - sz * 0.90 * sc;
        label_scale = sz * 0.082;
    } else if (kind == 6u) {
        // - / + compact horizontal utility pill with crisp vector SDF stroke
        float sc = pressed ? 0.95 : 1.0;
        d = sdRoundedBox(v, vec2(1.42, 0.82) * sz * sc, 0.82 * sz * sc);
        if (d > bw + aa) discard;
        float fill_m = 1.0 - smoothstep(-aa, aa, d);
        float rim_m = 1.0 - smoothstep(bw - aa, bw + aa, abs(d));
        mix_rgb(c_bg, fill_m * min(0.56, a * 1.50));
        mix_rgb(pressed ? c_red : c_white, fill_m * min(0.46, a * (pressed ? 0.74 : 0.22)));
        mix_rgb(pressed ? c_white : c_rule, rim_m * min(0.92, a * 2.65));
        float sym = sdRoundedBox(v, vec2(0.46, 0.11) * sz * sc, 0.03 * sz);
        if (g1 == 8u) {  // kGlyphPlus
            sym = min(sym, sdRoundedBox(v, vec2(0.11, 0.46) * sz * sc, 0.03 * sz));
        }
        float sm = (1.0 - smoothstep(-aa, aa, sym)) * fill_m;
        mix_rgb(c_white, sm * min(1.0, a * 3.5));
        color = vec4(add, mul);
        return;
    } else if (kind == 7u) {
        // Analog Stick Compass Well (base ring + 4 cardinal compass ticks)
        d = length(v) - sz;
        if (d > bw + aa) discard;
        float fill_m = 1.0 - smoothstep(-aa, aa, d);
        float rim_m = 1.0 - smoothstep(bw - aa, bw + aa, abs(d));
        mix_rgb(c_bg, fill_m * min(0.36, a * 1.65));
        mix_rgb(pressed ? c_white : c_rule, rim_m * min(0.84, a * 3.3));
        vec2 av = abs(v);
        float tick_h = sdRoundedBox(av - vec2(sz * 0.86, 0.0), vec2(sz * 0.09, sz * 0.016), sz * 0.008);
        float tick_v = sdRoundedBox(av - vec2(0.0, sz * 0.86), vec2(sz * 0.016, sz * 0.09), sz * 0.008);
        float tm = (1.0 - smoothstep(-aa, aa, min(tick_h, tick_v))) * fill_m;
        mix_rgb(c_white, tm * min(0.78, a * 3.0));
        color = vec4(add, mul);
        return;
    } else if (kind == 8u) {
        // Analog Stick Tactile Thumb Cap (double-ring cap)
        float len = length(v);
        d = len - sz;
        if (d > bw + aa) discard;
        float fill_m = 1.0 - smoothstep(-aa, aa, d);
        float rim_m = 1.0 - smoothstep(bw - aa, bw + aa, abs(d));
        float inner_m = (1.0 - smoothstep(bw * 0.55 - aa, bw * 0.55 + aa, abs(len - sz * 0.60))) * fill_m;
        float dome = smoothstep(sz, 0.0, len);
        mix_rgb(c_bg, fill_m * min(0.66, a * 1.40));
        mix_rgb(pressed ? c_red : c_white, fill_m * min(0.42, a * (0.24 + 0.36 * dome)));
        mix_rgb(pressed ? c_red : c_rule, inner_m * min(0.76, a * 1.7));
        mix_rgb(c_white, rim_m * min(0.94, a * 2.2));
        color = vec4(add, mul);
        return;
    } else if (kind == 9u) {
        // Minimalist P5R Camera Screenshot button (circular badge + camera body/viewfinder/lens SDF)
        float sc = pressed ? 0.93 : 1.0;
        d = length(v) - sz * sc;
        if (d > bw + aa) discard;
        float fill_m = 1.0 - smoothstep(-aa, aa, d);
        float rim_m = 1.0 - smoothstep(bw - aa, bw + aa, abs(d));
        mix_rgb(c_bg, fill_m * min(0.58, a * 1.50));
        mix_rgb(pressed ? c_red : c_white, fill_m * min(0.50, a * (pressed ? 0.80 : 0.22)));
        mix_rgb(pressed ? c_white : c_rule, rim_m * min(0.95, a * 2.80));
        float s2 = sz * sc;
        float body = sdRoundedBox(v - vec2(0.0, 0.04 * s2), vec2(0.48, 0.29) * s2, 0.09 * s2);
        float top_bump = sdRoundedBox(v - vec2(0.0, -0.25 * s2), vec2(0.19, 0.09) * s2, 0.05 * s2);
        float cam = min(body, top_bump);
        float lens_hole = length(v - vec2(0.0, 0.04 * s2)) - 0.18 * s2;
        float lens_dot = length(v - vec2(0.0, 0.04 * s2)) - 0.095 * s2;
        float icon = min(max(cam, -lens_hole), lens_dot);
        float im = (1.0 - smoothstep(-aa, aa, icon)) * fill_m;
        mix_rgb(c_white, im * min(1.0, a * 3.5));
        color = vec4(add, mul);
        return;
    } else {
        // Standard anti-aliased circle (A/B/X/Y, L0 debug trace button)
        float sc = pressed ? 0.94 : 1.0;
        d = length(v) - sz * sc;
    }

    if (d > bw + aa) discard;
    float fill_m = 1.0 - smoothstep(-aa, aa, d);
    float rim_m = 1.0 - smoothstep(bw - aa, bw + aa, abs(d));
    mix_rgb(c_bg, fill_m * min(0.56, a * 1.50));
    float sheen = (kind >= 1u && kind <= 3u) ? clamp(0.5 - v.y / (sz * 1.6), 0.0, 1.0) * 0.14 : 0.0;
    mix_rgb(pressed ? c_red : c_white, fill_m * min(0.46, a * (pressed ? 0.74 : (0.22 + sheen))));

    if (kind == 5u) {
        float inner_m = (1.0 - smoothstep(bw * 0.5 - aa, bw * 0.5 + aa, abs(d + sz * 0.15))) * fill_m;
        mix_rgb(pressed ? c_red : c_rule, inner_m * min(0.78, a * 2.1));
    }

    mix_rgb(pressed ? c_white : c_rule, rim_m * min(0.95, a * 2.80));

    if (draw_glyph) {
        vec2 q = v / label_scale + vec2(g2 != 0u ? 5.5 : 2.5, 3.5);
        float k = min(1.0, a * 3.5) * fill_m;
        mix_rgb(vec3(0.03, 0.03, 0.04), 0.72 * k * label(g1, g2, q - vec2(0.35)));
        mix_rgb(c_white, k * label(g1, g2, q));
    }
    color = vec4(add, mul);
}
