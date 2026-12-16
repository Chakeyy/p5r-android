#version 450
precision mediump float;
precision mediump int;
// Lightweight Mobile FXAA Console (5-tap with flat-pixel early exit) + optional zero-extra-tap CAS + Vivid / P5 Pop grade.
// Native FP16 color/luma math with highp UVs for 2x Mali ALU throughput without smearing anime linework or UI text.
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

mediump float luma(mediump vec3 rgb) {
    return dot(rgb, vec3(0.299, 0.587, 0.114));
}

mediump vec3 apply_color(mediump vec3 c, mediump float vib, mediump float con, mediump float style) {
    if (style > 0.5) {
        c = max(c - vec3(0.028), vec3(0.0)) / 0.972;
        mediump vec3 s = c * c * (3.0 - 2.0 * c);
        c = mix(c, s, con);
        mediump float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float shadowW = clamp(1.0 - l * 2.2, 0.0, 1.0);
        c += vec3(-0.015, -0.005, 0.028) * shadowW;
        mediump float redDom = clamp((c.r - max(c.g, c.b)) * 2.2, 0.0, 1.0);
        mediump float goldDom = clamp((min(c.r, c.g) - c.b) * 1.8, 0.0, 1.0);
        mediump float mx = max(c.r, max(c.g, c.b));
        mediump float mn = min(c.r, min(c.g, c.b));
        mediump float sat = mx - mn;
        c = mix(vec3(l), c, 1.0 + vib * (1.0 - sat * 0.45));
        c.r += redDom * 0.09;
        c.rg += vec2(0.04, 0.025) * goldDom;
        return clamp(c, 0.0, 1.0);
    }
    if (vib > 0.001) {
        mediump float mx = max(c.r, max(c.g, c.b));
        mediump float mn = min(c.r, min(c.g, c.b));
        mediump float sat = mx - mn;
        mediump float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
        c = mix(vec3(l), c, 1.0 + vib * (1.0 - sat * 0.65));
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
    highp vec2 hsz = 0.5 * invSz;
    highp vec2 hsz_flip = vec2(hsz.x, -hsz.y);

    mediump vec3 rgbM  = texture(src, tc).rgb;
    mediump vec3 rgbNW = texture(src, clamp(tc - hsz, lo, hi)).rgb;
    mediump vec3 rgbNE = texture(src, clamp(tc + hsz_flip, lo, hi)).rgb;
    mediump vec3 rgbSW = texture(src, clamp(tc - hsz_flip, lo, hi)).rgb;
    mediump vec3 rgbSE = texture(src, clamp(tc + hsz, lo, hi)).rgb;

    mediump float lM  = luma(rgbM);
    mediump float lNW = luma(rgbNW);
    mediump float lNE = luma(rgbNE);
    mediump float lSW = luma(rgbSW);
    mediump float lSE = luma(rgbSE);

    mediump float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
    mediump float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
    mediump float lRange = lMax - lMin;

    mediump vec3 outC = rgbM;
    if (lRange >= max(0.045, lMax * 0.125)) {
        mediump vec2 dir;
        dir.x = -((lNW + lNE) - (lSW + lSE));
        dir.y =  ((lNW + lSW) - (lNE + lSE));
        mediump float dirReduce = max((lNW + lNE + lSW + lSE) * (0.25 * 0.125), 1.0 / 128.0);
        mediump float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
        highp vec2 clampedDir = clamp(dir * rcpDirMin, vec2(-4.0), vec2(4.0));
        highp vec2 stepDir = clampedDir * invSz;

        mediump vec3 rgbA = 0.5 * (
            texture(src, clamp(tc + stepDir * (1.0 / 3.0 - 0.5), lo, hi)).rgb +
            texture(src, clamp(tc + stepDir * (2.0 / 3.0 - 0.5), lo, hi)).rgb);
        mediump vec3 rgbB = rgbA * 0.5 + 0.25 * (
            texture(src, clamp(tc + stepDir * -0.5, lo, hi)).rgb +
            texture(src, clamp(tc + stepDir *  0.5, lo, hi)).rgb);
        mediump float lB = luma(rgbB);
        outC = (lB < lMin || lB > lMax) ? rgbA : rgbB;
    }

    // Optional zero-extra-tap CAS using the 4 diagonal neighbors already in registers
    if (p.post.x > 0.001) {
        mediump vec3 mn = min(outC, min(min(rgbNW, rgbNE), min(rgbSW, rgbSE)));
        mediump vec3 mx = max(outC, max(max(rgbNW, rgbNE), max(rgbSW, rgbSE)));
        mediump vec3 amp = sqrt(clamp(min(mn, 2.0 - mx) / max(mx, vec3(1e-4)), 0.0, 1.0));
        mediump float peak = -1.0 / mix(8.5, 5.5, clamp(p.post.x, 0.0, 1.0));
        mediump vec3 w = amp * peak;
        outC = clamp(((rgbNW + rgbNE + rgbSW + rgbSE) * w + outC) / (1.0 + 4.0 * w), 0.0, 1.0);
    }

    if (p.post.y > 0.001 || p.post.z > 0.001 || p.post.w > 0.5)
        outC = apply_color(outC, p.post.y, p.post.z, p.post.w);
    color = vec4(outC, 1.0);
}
