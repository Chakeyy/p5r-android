#version 450
precision mediump float;
precision mediump int;
// Fast 5-tap AMD FidelityFX CAS (Contrast Adaptive Sharpening) + optional Vivid / P5 Pop color grading.
// Native FP16 color/sharpen math with highp UVs for 2x Mali ALU throughput and zero edge ringing.
layout(set = 0, binding = 0) uniform mediump sampler2D src;
layout(push_constant) uniform P {
    highp vec4 rot;   // mat2 columns (x, y) (z, w)
    highp vec4 off;   // xy: rot offset; z: sharpness; w: target width / height (upright)
    highp vec4 box;   // x0 y0 w h
    highp vec4 crop;  // u0 v0 du dv
    mediump vec4 post;  // x: CAS strength (0..1), y: vibrance, z: contrast, w: style (0 = vivid, 1 = p5 pop)
} p;
layout(location = 0) in highp vec2 uv;
layout(location = 0) out mediump vec4 color;

mediump vec3 apply_color(mediump vec3 c, mediump float vib, mediump float con, mediump float style) {
    if (style > 0.5) {
        c = max(c - vec3(0.028), vec3(0.0)) / 0.972;
        mediump vec3 s = c * c * (3.0 - 2.0 * c);
        c = mix(c, s, con);
        mediump float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float shadowW = clamp(1.0 - luma * 2.2, 0.0, 1.0);
        c += vec3(-0.015, -0.005, 0.028) * shadowW;
        mediump float redDom = clamp((c.r - max(c.g, c.b)) * 2.2, 0.0, 1.0);
        mediump float goldDom = clamp((min(c.r, c.g) - c.b) * 1.8, 0.0, 1.0);
        mediump float mx = max(c.r, max(c.g, c.b));
        mediump float mn = min(c.r, min(c.g, c.b));
        mediump float sat = mx - mn;
        c = mix(vec3(luma), c, 1.0 + vib * (1.0 - sat * 0.45));
        c.r += redDom * 0.09;
        c.rg += vec2(0.04, 0.025) * goldDom;
        return clamp(c, 0.0, 1.0);
    }
    if (vib > 0.001) {
        mediump float mx = max(c.r, max(c.g, c.b));
        mediump float mn = min(c.r, min(c.g, c.b));
        mediump float sat = mx - mn;
        mediump float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
        c = mix(vec3(luma), c, 1.0 + vib * (1.0 - sat * 0.65));
    }
    if (con > 0.001) {
        mediump vec3 s = c * c * (3.0 - 2.0 * c);
        c = mix(c, s, con);
    }
    return clamp(c, 0.0, 1.0);
}

void main() {
    highp vec2 up = mat2(p.rot.xy, p.rot.zw) * uv + p.off.xy;
    highp vec2 b = (up - p.box.xy) / p.box.zw;
    if (any(lessThan(b, vec2(0.0))) || any(greaterThan(b, vec2(1.0)))) {
        color = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    highp ivec2 texSz = textureSize(src, 0);
    highp vec2 invSz = vec2(1.0) / vec2(texSz);
    highp vec2 lo = p.crop.xy + 0.5 * invSz;
    highp vec2 hi = p.crop.xy + p.crop.zw - 0.5 * invSz;
    highp vec2 tc = clamp(p.crop.xy + b * p.crop.zw, lo, hi);
    highp vec2 dx = vec2(invSz.x, 0.0);
    highp vec2 dy = vec2(0.0, invSz.y);

    mediump vec3 cC = texture(src, tc).rgb;
    mediump vec3 cN = texture(src, clamp(tc - dy, lo, hi)).rgb;
    mediump vec3 cS = texture(src, clamp(tc + dy, lo, hi)).rgb;
    mediump vec3 cW = texture(src, clamp(tc - dx, lo, hi)).rgb;
    mediump vec3 cE = texture(src, clamp(tc + dx, lo, hi)).rgb;

    mediump vec3 mn = min(cC, min(min(cN, cS), min(cW, cE)));
    mediump vec3 mx = max(cC, max(max(cN, cS), max(cW, cE)));
    mediump vec3 amp = sqrt(clamp(min(mn, 2.0 - mx) / max(mx, vec3(1e-4)), 0.0, 1.0));
    mediump float peak = -1.0 / mix(8.0, 5.0, clamp(p.post.x, 0.0, 1.0));
    mediump vec3 w = amp * peak;
    mediump vec3 outC = clamp(((cN + cS + cW + cE) * w + cC) / (1.0 + 4.0 * w), 0.0, 1.0);

    if (p.post.y > 0.001 || p.post.z > 0.001 || p.post.w > 0.5)
        outC = apply_color(outC, p.post.y, p.post.z, p.post.w);
    color = vec4(outC, 1.0);
}
