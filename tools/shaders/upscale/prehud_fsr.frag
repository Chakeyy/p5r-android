#version 450
precision mediump float;
precision mediump int;
// Pre-HUD 3D scene FP16 Mobile FSR 1.0 upscaler (substitutes P5R's opaque a9abaff78b92b1b4 rescale draw when dst > src).
layout(set = 2, binding = 128) uniform mediump sampler2D fp_t_tcb_8;
layout(location = 5) in highp vec4 in_uv;
layout(location = 0) out mediump vec4 color;

#ifndef SHARP_MODE
#define SHARP_MODE 1
#endif

mediump float luma(mediump vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

void tap(inout mediump vec3 aC, inout mediump float aW, mediump vec2 off, mediump vec2 dir,
         mediump vec2 len2, mediump float lob, mediump float clp, mediump vec3 c) {
    mediump vec2 v = vec2(off.x * dir.x + off.y * dir.y, off.x * (-dir.y) + off.y * dir.x);
    v *= len2;
    mediump float d2 = min(dot(v, v), clp);
    mediump float wB = (2.0 / 5.0) * d2 - 1.0;
    mediump float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = (25.0 / 16.0) * wB - (25.0 / 16.0 - 1.0);
    mediump float w = wB * wA;
    aC += c * w;
    aW += w;
}

mediump float grad_dir(mediump float lenv, mediump float dirv) {
    return lenv > 1e-4 ? clamp(abs(dirv) / lenv, 0.0, 1.0) : 0.0;
}

void main() {
    highp ivec2 sz_i = textureSize(fp_t_tcb_8, 0);
    highp vec2 sz = vec2(sz_i);
    highp ivec2 lo_i = ivec2(0);
    highp ivec2 hi_i = sz_i - 1;

    highp vec2 raw_pos = clamp(in_uv.xy, vec2(0.0), vec2(1.0)) * sz;
    highp ivec2 ip = clamp(ivec2(floor(raw_pos)), lo_i, hi_i);
    mediump vec2 fp = raw_pos - (vec2(ip) + 0.5);

    mediump vec3 sC = texelFetch(fp_t_tcb_8, ip, 0).rgb;
    mediump vec3 sA = texelFetch(fp_t_tcb_8, clamp(ip + ivec2( 0, -1), lo_i, hi_i), 0).rgb;
    mediump vec3 sB = texelFetch(fp_t_tcb_8, clamp(ip + ivec2(-1,  0), lo_i, hi_i), 0).rgb;
    mediump vec3 sD = texelFetch(fp_t_tcb_8, clamp(ip + ivec2( 1,  0), lo_i, hi_i), 0).rgb;
    mediump vec3 sE = texelFetch(fp_t_tcb_8, clamp(ip + ivec2( 0,  1), lo_i, hi_i), 0).rgb;

#if SHARP_MODE == 0
    const mediump float kRcasGain = 0.60000;
    const mediump float kFlatDelta = 0.70;
    const mediump float kEdgeDelta = 0.75;
    const mediump float kFlatOv = 0.04;
    const mediump float kEdgeOv = 0.08;
#elif SHARP_MODE == 2
    const mediump float kRcasGain = 0.98000;
    const mediump float kFlatDelta = 0.90;
    const mediump float kEdgeDelta = 1.00;
    const mediump float kFlatOv = 0.09;
    const mediump float kEdgeOv = 0.15;
#else
    const mediump float kRcasGain = 0.80000;
    const mediump float kFlatDelta = 0.80;
    const mediump float kEdgeDelta = 0.90;
    const mediump float kFlatOv = 0.06;
    const mediump float kEdgeOv = 0.11;
#endif

    mediump vec3 mn4 = min(min(sA, sB), min(sD, sE));
    mediump vec3 mx4 = max(max(sA, sB), max(sD, sE));
    mediump vec3 hitMin = min(mn4, sC) / (4.0 * max(mx4, vec3(1e-4)));
    mediump vec3 hitMax = (1.0 - max(mx4, sC)) / min(4.0 * mn4 - 4.0, vec3(-1e-4));
    mediump vec3 lobeRGB = max(-hitMin, hitMax);
    mediump float lobe = max(-0.1875, min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * kRcasGain;
    mediump float rcpL = 1.0 / (4.0 * lobe + 1.0);
    mediump vec3 delta = ((sA + sB + sD + sE) * lobe + sC) * rcpL - sC;

    mediump float lA = luma(sA);
    mediump float lB = luma(sB);
    mediump float lC = luma(sC);
    mediump float lD = luma(sD);
    mediump float lE = luma(sE);

    mediump float lenX = max(abs(lD - lC), abs(lC - lB));
    mediump float dirX = lD - lB;
    mediump float dirY = lE - lA;
    mediump vec2 dir = vec2(dirX, dirY);
    mediump float dirR = dot(dir, dir);

    highp ivec2 q_off = ivec2(fp.x >= 0.0 ? 1 : -1, fp.y >= 0.0 ? 1 : -1);
    mediump vec3 sQ = texelFetch(fp_t_tcb_8, clamp(ip + q_off, lo_i, hi_i), 0).rgb;
    mediump vec3 sHx = (q_off.x > 0) ? sD : sB;
    mediump vec3 sVy = (q_off.y > 0) ? sE : sA;
    mediump vec3 minQ = min(min(sC, sHx), min(sVy, sQ));
    mediump vec3 maxQ = max(max(sC, sHx), max(sVy, sQ));

    if (dirR < (1.0 / 64.0)) {
        mediump vec2 afp = abs(fp);
        mediump vec3 base = mix(mix(sC, sHx, afp.x), mix(sVy, sQ, afp.x), afp.y);
        color = vec4(clamp(base + delta * kFlatDelta,
                           max(vec3(0.0), minQ - kFlatOv),
                           min(vec3(1.0), maxQ + kFlatOv)), 1.0);
        return;
    }

    lenX = grad_dir(lenX, dirX);
    lenX *= lenX;
    mediump float lenY = max(abs(lE - lC), abs(lC - lA));
    lenY = grad_dir(lenY, dirY);
    mediump float len = (lenY * lenY + lenX) * 0.5;

    dir *= inversesqrt(dirR);
    len *= len;
    mediump float stretch = 1.0 / max(abs(dir.x), abs(dir.y));
    mediump vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    mediump float lob = 0.5 - 0.29 * len;
    mediump float clp = 1.0 / lob;

    mediump vec3 aC = vec3(0.0);
    mediump float aW = 0.0;
    tap(aC, aW, vec2( 0.0, -1.0) - fp, dir, len2, lob, clp, sA);
    tap(aC, aW, vec2(-1.0,  0.0) - fp, dir, len2, lob, clp, sB);
    tap(aC, aW, vec2( 0.0,  0.0) - fp, dir, len2, lob, clp, sC);
    tap(aC, aW, vec2( 1.0,  0.0) - fp, dir, len2, lob, clp, sD);
    tap(aC, aW, vec2( 0.0,  1.0) - fp, dir, len2, lob, clp, sE);
    tap(aC, aW, vec2(q_off)      - fp, dir, len2, lob, clp, sQ);

    mediump vec3 upscaled = clamp(aC / max(aW, 1e-4), minQ, maxQ);
    color = vec4(clamp(upscaled + delta * kEdgeDelta,
                       max(vec3(0.0), minQ - kEdgeOv),
                       min(vec3(1.0), maxQ + kEdgeOv)), 1.0);
}
