#version 450
precision mediump float;
precision mediump int;
// Pre-HUD 3D scene 5-tap Luma-Preserving FP16 AMD FidelityFX CAS (substitutes P5R's opaque a9abaff78b92b1b4
// copy/rescale draw). Runs directly inside P5R's existing 1280x720/1920x1080 render pass with zero extra passes
// and zero warp-divergent branches, leaving all 2D HUD, dialogue text, and portraits 100% native and untouched.
layout(set = 2, binding = 128) uniform mediump sampler2D fp_t_tcb_8;
layout(location = 5) in highp vec4 in_uv;
layout(location = 0) out mediump vec4 color;

#ifndef SHARP_MODE
#define SHARP_MODE 1
#endif

mediump float luma(mediump vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

void main() {
    highp ivec2 texSz = textureSize(fp_t_tcb_8, 0);
    highp vec2 invSz = vec2(1.0) / vec2(texSz);
    highp vec2 lo = 0.5 * invSz;
    highp vec2 hi = vec2(1.0) - 0.5 * invSz;
    highp vec2 tc = clamp(in_uv.xy, lo, hi);
    highp vec2 dx = vec2(invSz.x, 0.0);
    highp vec2 dy = vec2(0.0, invSz.y);

    mediump vec3 cC = textureLod(fp_t_tcb_8, tc, 0.0).rgb;
    mediump vec3 cN = textureLod(fp_t_tcb_8, clamp(tc - dy, lo, hi), 0.0).rgb;
    mediump vec3 cS = textureLod(fp_t_tcb_8, clamp(tc + dy, lo, hi), 0.0).rgb;
    mediump vec3 cW = textureLod(fp_t_tcb_8, clamp(tc - dx, lo, hi), 0.0).rgb;
    mediump vec3 cE = textureLod(fp_t_tcb_8, clamp(tc + dx, lo, hi), 0.0).rgb;

    mediump float lC = luma(cC);
    mediump float lN = luma(cN);
    mediump float lS = luma(cS);
    mediump float lW = luma(cW);
    mediump float lE = luma(cE);

    mediump float mn = min(lC, min(min(lN, lS), min(lW, lE)));
    mediump float mx = max(lC, max(max(lN, lS), max(lW, lE)));

#if SHARP_MODE == 0
    const mediump float kPeak = -1.0 / 6.74;  // strength 0.42 -> mix(8.0, 5.0, 0.42)
#elif SHARP_MODE == 2
    const mediump float kPeak = -1.0 / 5.00;  // strength 1.00 -> mix(8.0, 5.0, 1.00)
#else
    const mediump float kPeak = -1.0 / 5.84;  // strength 0.72 -> mix(8.0, 5.0, 0.72)
#endif

    mediump float amp = sqrt(clamp(min(mn, 2.0 - mx) / max(mx, 1e-4), 0.0, 1.0));
    mediump float w = amp * kPeak;
    mediump float rcpW = 1.0 / (1.0 + 4.0 * w);
    mediump vec3 outC = clamp(((cN + cS + cW + cE) * w + cC) * rcpW, 0.0, 1.0);
    color = vec4(outC, 1.0);
}
