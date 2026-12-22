#version 450
precision mediump float;
precision mediump int;
// Pre-HUD 3D scene FP16 SGSR v1 upscaler (substitutes P5R's opaque a9abaff78b92b1b4 rescale draw when dst > src).
// Runs directly inside the game's existing 1280x720/1920x1080 render pass with zero extra passes,
// leaving all 2D HUD, dialogue text, and character portraits 100% native and untouched.
layout(set = 2, binding = 128) uniform mediump sampler2D fp_t_tcb_8;
layout(location = 5) in highp vec4 in_uv;
layout(location = 0) out mediump vec4 color;

#ifndef SHARP_MODE
#define SHARP_MODE 1
#endif

mediump float luma(mediump vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

mediump float sgsr_weight(mediump vec2 off, mediump vec2 dir, mediump vec2 len2, mediump float lob, mediump float clp) {
    mediump vec2 v = vec2(off.x * dir.x + off.y * dir.y, off.x * (-dir.y) + off.y * dir.x);
    v *= len2;
    mediump float d2 = min(dot(v, v), clp);
    mediump float wB = (2.0 / 5.0) * d2 - 1.0;
    mediump float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = (25.0 / 16.0) * wB - (25.0 / 16.0 - 1.0);
    return wB * wA;
}

mediump float grad_edge(mediump float lenv, mediump float dirv) {
    return lenv > 1e-4 ? clamp(abs(dirv) / lenv, 0.0, 1.0) : 0.0;
}

void accum_dir(inout mediump vec2 dir, inout mediump float edgeLen, mediump float w,
               mediump float lU, mediump float lL, mediump float lC, mediump float lR, mediump float lD) {
    mediump float dirX = lR - lL;
    mediump float lenX = max(abs(lR - lC), abs(lC - lL));
    dir.x += dirX * w;
    mediump float ex = grad_edge(lenX, dirX);
    edgeLen += (ex * ex) * w;

    mediump float dirY = lD - lU;
    mediump float lenY = max(abs(lD - lC), abs(lC - lU));
    dir.y += dirY * w;
    mediump float ey = grad_edge(lenY, dirY);
    edgeLen += (ey * ey) * w;
}

mediump vec3 sgsr_sample(mediump sampler2D tex, highp vec2 src_uv, highp ivec2 lo_i, highp ivec2 hi_i,
                         highp vec2 sz, highp vec2 invSz, mediump float sharpGain) {
    highp vec2 imgCoord = src_uv * sz - 0.5;
    highp vec2 baseF = floor(imgCoord);
    mediump vec2 pl = clamp(imgCoord - baseF, vec2(0.0), vec2(1.0));
    highp ivec2 baseI = ivec2(baseF);

    highp vec2 gLo = (vec2(lo_i) + 1.0) * invSz;
    highp vec2 gHi = vec2(hi_i) * invSz;
    highp vec2 gatherUV = clamp((baseF + 1.0) * invSz, min(gLo, gHi), max(gLo, gHi));

    mediump vec4 cR = textureGather(tex, gatherUV, 0);
    mediump vec4 cG = textureGather(tex, gatherUV, 1);
    mediump vec4 cB = textureGather(tex, gatherUV, 2);

    mediump vec3 tl = vec3(cR.w, cG.w, cB.w);
    mediump vec3 tr = vec3(cR.z, cG.z, cB.z);
    mediump vec3 bl = vec3(cR.x, cG.x, cB.x);
    mediump vec3 br = vec3(cR.y, cG.y, cB.y);

    if (baseI.x < lo_i.x || baseI.y < lo_i.y || baseI.x >= hi_i.x || baseI.y >= hi_i.y) {
        tl = texelFetch(tex, clamp(baseI + ivec2(0, 0), lo_i, hi_i), 0).rgb;
        tr = texelFetch(tex, clamp(baseI + ivec2(1, 0), lo_i, hi_i), 0).rgb;
        bl = texelFetch(tex, clamp(baseI + ivec2(0, 1), lo_i, hi_i), 0).rgb;
        br = texelFetch(tex, clamp(baseI + ivec2(1, 1), lo_i, hi_i), 0).rgb;
        cR = vec4(bl.r, br.r, tr.r, tl.r);
        cG = vec4(bl.g, br.g, tr.g, tl.g);
        cB = vec4(bl.b, br.b, tr.b, tl.b);
    }

    mediump vec4 cL = cR * 0.299 + cG * 0.587 + cB * 0.114;
    mediump float lTL = cL.w, lTR = cL.z, lBL = cL.x, lBR = cL.y;
    mediump float lMin = min(min(lTL, lTR), min(lBL, lBR));
    mediump float lMax = max(max(lTL, lTR), max(lBL, lBR));

    if ((lMax - lMin) < (1.0 / 64.0)) {
        return mix(mix(tl, tr, pl.x), mix(bl, br, pl.x), pl.y);
    }

    mediump float lB = luma(texelFetch(tex, clamp(baseI + ivec2( 0, -1), lo_i, hi_i), 0).rgb);
    mediump float lC = luma(texelFetch(tex, clamp(baseI + ivec2( 1, -1), lo_i, hi_i), 0).rgb);
    mediump float lE = luma(texelFetch(tex, clamp(baseI + ivec2(-1,  0), lo_i, hi_i), 0).rgb);
    mediump float lH = luma(texelFetch(tex, clamp(baseI + ivec2( 2,  0), lo_i, hi_i), 0).rgb);
    mediump float lI = luma(texelFetch(tex, clamp(baseI + ivec2(-1,  1), lo_i, hi_i), 0).rgb);
    mediump float lL = luma(texelFetch(tex, clamp(baseI + ivec2( 2,  1), lo_i, hi_i), 0).rgb);
    mediump float lN = luma(texelFetch(tex, clamp(baseI + ivec2( 0,  2), lo_i, hi_i), 0).rgb);
    mediump float lO = luma(texelFetch(tex, clamp(baseI + ivec2( 1,  2), lo_i, hi_i), 0).rgb);

    mediump vec2 dir = vec2(0.0);
    mediump float edgeLen = 0.0;
    mediump float ix = 1.0 - pl.x, iy = 1.0 - pl.y;
    accum_dir(dir, edgeLen, ix * iy,     lB, lE, lTL, lTR, lBL);
    accum_dir(dir, edgeLen, pl.x * iy,   lC, lTL, lTR, lH, lBR);
    accum_dir(dir, edgeLen, ix * pl.y,   lTL, lI, lBL, lBR, lN);
    accum_dir(dir, edgeLen, pl.x * pl.y, lTR, lBL, lBR, lL, lO);

    mediump float dirR = dot(dir, dir);
    if (dirR < 1e-5) {
        dir = vec2(1.0, 0.0);
        edgeLen = 0.0;
    } else {
        dir *= inversesqrt(dirR);
    }
    edgeLen = clamp(edgeLen * 0.5, 0.0, 1.0);
    edgeLen *= edgeLen;

    mediump float stretch = 1.0 / max(abs(dir.x), abs(dir.y));
    mediump vec2 len2 = vec2(1.0 + (stretch - 1.0) * edgeLen, 1.0 - 0.5 * edgeLen);
    mediump float lob = 0.5 - 0.29 * edgeLen;
    mediump float clp = 1.0 / lob;

    mediump float wTL = sgsr_weight(vec2( 0.0,  0.0) - pl, dir, len2, lob, clp);
    mediump float wTR = sgsr_weight(vec2( 1.0,  0.0) - pl, dir, len2, lob, clp);
    mediump float wBL = sgsr_weight(vec2( 0.0,  1.0) - pl, dir, len2, lob, clp);
    mediump float wBR = sgsr_weight(vec2( 1.0,  1.0) - pl, dir, len2, lob, clp);

    mediump float wB  = sgsr_weight(vec2( 0.0, -1.0) - pl, dir, len2, lob, clp);
    mediump float wC  = sgsr_weight(vec2( 1.0, -1.0) - pl, dir, len2, lob, clp);
    mediump float wE  = sgsr_weight(vec2(-1.0,  0.0) - pl, dir, len2, lob, clp);
    mediump float wH  = sgsr_weight(vec2( 2.0,  0.0) - pl, dir, len2, lob, clp);
    mediump float wI  = sgsr_weight(vec2(-1.0,  1.0) - pl, dir, len2, lob, clp);
    mediump float wL  = sgsr_weight(vec2( 2.0,  1.0) - pl, dir, len2, lob, clp);
    mediump float wN  = sgsr_weight(vec2( 0.0,  2.0) - pl, dir, len2, lob, clp);
    mediump float wO  = sgsr_weight(vec2( 1.0,  2.0) - pl, dir, len2, lob, clp);

    mediump float aL = lTL * wTL + lTR * wTR + lBL * wBL + lBR * wBR +
                       lB * wB + lC * wC + lE * wE + lH * wH +
                       lI * wI + lL * wL + lN * wN + lO * wO;
    mediump float aW = wTL + wTR + wBL + wBR + wB + wC + wE + wH + wI + wL + wN + wO;
    mediump float reconL = clamp(aL / max(aW, 1e-4), lMin, lMax);

    mediump float pTL = max(wTL, 0.0), pTR = max(wTR, 0.0), pBL = max(wBL, 0.0), pBR = max(wBR, 0.0);
    mediump float pSum = pTL + pTR + pBL + pBR;
    mediump vec3 dirRGB = (pSum > 1e-4)
        ? (tl * pTL + tr * pTR + bl * pBL + br * pBR) / pSum
        : mix(mix(tl, tr, pl.x), mix(bl, br, pl.x), pl.y);

    mediump float avgOuter = 0.125 * (lB + lC + lE + lH + lI + lL + lN + lO);
    mediump float baseL = luma(dirRGB);
    mediump float edgeBoost = (reconL - baseL) * (1.0 + 0.55 * sharpGain);
    mediump float detailBoost = (reconL - avgOuter) * (0.45 * sharpGain * (1.0 - 0.30 * edgeLen));
    mediump float contrast = lMax - lMin;
    mediump float damp = clamp(1.0 - contrast * 0.40, 0.50, 1.0);
    mediump float dL = edgeBoost + detailBoost * damp;

    mediump vec3 minRGB = min(min(tl, tr), min(bl, br));
    mediump vec3 maxRGB = max(max(tl, tr), max(bl, br));
    mediump float ov = 0.13 * sharpGain * damp;
    mediump vec3 chHasEdge = smoothstep(vec3(0.01), vec3(0.06), maxRGB - minRGB);
    mediump vec3 loRGB = max(vec3(0.0), minRGB - chHasEdge * ov);
    mediump vec3 hiRGB = min(vec3(1.0), maxRGB + chHasEdge * ov);
    return clamp(dirRGB + vec3(dL), loRGB, hiRGB);
}

void main() {
    highp ivec2 sz_i = textureSize(fp_t_tcb_8, 0);
    highp vec2 sz = vec2(sz_i);
    highp vec2 invSz = vec2(1.0) / sz;
    highp ivec2 lo_i = ivec2(0);
    highp ivec2 hi_i = sz_i - 1;
#if SHARP_MODE == 0
    const mediump float kSharp = 0.60;
#elif SHARP_MODE == 2
    const mediump float kSharp = 1.50;
#else
    const mediump float kSharp = 1.05;
#endif
    mediump vec3 res = sgsr_sample(fp_t_tcb_8, clamp(in_uv.xy, vec2(0.0), vec2(1.0)), lo_i, hi_i, sz, invSz, kSharp);
    color = vec4(res, 1.0);
}
