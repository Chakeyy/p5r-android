#version 450
precision mediump float;
precision mediump int;
// Single-pass FP16 Snapdragon GSR v1 (SGSR) present-pass upscaler + color profiles.
// Flat cel-shaded interiors exit in 3 textureGather taps; edge pixels run full 12-tap directional
// Lanczos-2 luma reconstruction + directional 4-tap RGB chroma + halo-damped edge sharpening.
// p.off.z carries SGSR sharpness gain (0.0..1.5, default 0.95).
layout(set = 0, binding = 0) uniform mediump sampler2D src;
layout(push_constant) uniform P {
    highp vec4 rot;   // mat2 columns (x, y) (z, w)
    highp vec4 off;   // xy: rot offset; z: SGSR sharp gain; w: target width / height (upright)
    highp vec4 box;   // x0 y0 w h
    highp vec4 crop;  // u0 v0 du dv
    mediump vec4 post;  // x: CAS strength, y: vibrance, z: contrast, w: style (1=pop, 2=oled, 3=p4g, 4=p3r, 5=natural, 6=noir, 7=shinkai, 8=film35, 9=neon, 10=duotone, 11=trinitron)
} p;
layout(location = 0) in highp vec2 uv;
layout(location = 0) out mediump vec4 color;

mediump vec3 apply_color(mediump vec3 c, mediump float vib, mediump float con, mediump float style, highp vec2 box_uv) {
    switch (int(style + 0.5)) {
    case 1: {
        c = max(c - vec3(0.028), vec3(0.0)) / 0.972;
        mediump vec3 sc = c * c * (3.0 - 2.0 * c);
        c = mix(c, sc, con);
        mediump float lm = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float shadowW = clamp(1.0 - lm * 2.2, 0.0, 1.0);
        c += vec3(-0.015, -0.005, 0.028) * shadowW;
        mediump float redDom = clamp((c.r - max(c.g, c.b)) * 2.2, 0.0, 1.0);
        mediump float goldDom = clamp((min(c.r, c.g) - c.b) * 1.8, 0.0, 1.0);
        mediump float mx = max(c.r, max(c.g, c.b));
        mediump float mn = min(c.r, min(c.g, c.b));
        c = mix(vec3(lm), c, 1.0 + vib * (1.0 - (mx - mn) * 0.45));
        c.r += redDom * 0.09;
        c.rg += vec2(0.04, 0.025) * goldDom;
        return clamp(c, 0.0, 1.0);
    }
    case 2: {
        c = clamp((c - vec3(0.042)) / 0.958, 0.0, 1.0);
        mediump vec3 sc = c * c * (3.0 - 2.0 * c);
        c = mix(c, sc, con);
        mediump float lm = dot(c, vec3(0.2126, 0.7152, 0.0722));
        c *= 1.0 + 0.055 * smoothstep(0.55, 0.98, lm);
        mediump float mx = max(c.r, max(c.g, c.b));
        mediump float mn = min(c.r, min(c.g, c.b));
        c = mix(vec3(lm), c, 1.0 + vib * (1.0 - (mx - mn) * 0.85));
        return clamp(c, 0.0, 1.0);
    }
    case 3: {
        c = clamp((c - vec3(0.012)) / 0.988, 0.0, 1.0);
        mediump float lm = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float shW = clamp(1.0 - lm * 2.3, 0.0, 1.0) * smoothstep(0.0, 0.055, lm);
        mediump float midW = 4.0 * lm * (1.0 - lm);
        mediump float hiW = smoothstep(0.42, 0.95, lm);
        c *= vec3(1.08, 1.05, 0.78);
        c += vec3(-0.014, 0.014, 0.022) * shW
           + vec3(0.062, 0.052, -0.042) * midW
           + vec3(0.042, 0.036, -0.012) * hiW;
        c = clamp(c, 0.0, 1.0);
        mediump vec3 sc = c * c * (3.0 - 2.0 * c);
        c = mix(c, sc, con);
        mediump float lm2 = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float mx = max(c.r, max(c.g, c.b));
        mediump float mn = min(c.r, min(c.g, c.b));
        c = mix(vec3(lm2), c, 1.0 + vib * (1.0 - (mx - mn) * 0.45));
        return clamp(c, 0.0, 1.0);
    }
    case 4: {
        c = clamp((c - vec3(0.020)) / 0.980, 0.0, 1.0);
        c = clamp(vec3(
            dot(c, vec3(0.78, 0.12, 0.10)),
            dot(c, vec3(0.04, 0.88, 0.12)),
            dot(c, vec3(0.04, 0.20, 0.96))
        ), 0.0, 1.0);
        mediump float lm = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float shW = clamp(1.0 - lm * 1.9, 0.0, 1.0) * smoothstep(0.0, 0.055, lm);
        mediump float midW = 4.0 * lm * (1.0 - lm);
        mediump float hiW = smoothstep(0.55, 0.98, lm);
        c += vec3(-0.030, 0.008, 0.075) * shW
           + vec3(-0.035, 0.024, 0.080) * midW
           + vec3(0.005, 0.025, 0.045) * hiW;
        c = clamp(c, 0.0, 1.0);
        mediump vec3 sc = c * c * (3.0 - 2.0 * c);
        c = mix(c, sc, con);
        mediump float lm2 = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float mx = max(c.r, max(c.g, c.b));
        mediump float mn = min(c.r, min(c.g, c.b));
        c = mix(vec3(lm2), c, 1.0 + vib * (1.0 - (mx - mn) * 0.45));
        return clamp(c, 0.0, 1.0);
    }
    case 5: {
        mediump vec3 cal = vec3(
            dot(c, vec3(0.88, 0.10, 0.02)),
            dot(c, vec3(0.04, 0.92, 0.04)),
            dot(c, vec3(0.02, 0.07, 0.91))
        );
        cal = mix(cal, sqrt(max(cal, vec3(0.0))), 0.05);
        cal = max(cal - vec3(0.008), vec3(0.0)) / 0.992;
        return clamp(cal, 0.0, 1.0);
    }
    case 6: {
        mediump float rg = c.r - c.g * 1.65;
        mediump float rb = c.r - c.b * 1.35;
        mediump float redMask = smoothstep(0.08, 0.28, min(rg, rb)) * smoothstep(0.14, 0.30, c.r);
        mediump float g = dot(c, vec3(0.299, 0.587, 0.114));
        g = clamp((g - 0.035) / 0.965, 0.0, 1.0);
        mediump float gs = g * g * (3.0 - 2.0 * g);
        mediump float mono = mix(g, gs, con);
        mediump vec3 crimson = clamp((c - vec3(0.02)) / 0.98, 0.0, 1.0);
        mediump float cl = dot(crimson, vec3(0.2126, 0.7152, 0.0722));
        crimson = mix(vec3(cl), crimson, 1.35);
        crimson.r = min(crimson.r * 1.08, 1.0);
        return clamp(mix(vec3(mono), crimson, redMask), 0.0, 1.0);
    }
    case 7: {
        c = mix(c, sqrt(max(c, vec3(0.0))), 0.22);
        mediump float lm = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float shW = clamp(1.0 - lm * 2.0, 0.0, 1.0);
        mediump float hiW = smoothstep(0.42, 0.95, lm);
        c = c * 0.95 + vec3(0.035);
        c += vec3(0.008, 0.022, 0.052) * shW + vec3(0.035, 0.025, 0.020) * hiW;
        c = clamp(c, 0.0, 1.0);
        mediump float lm2 = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float mx = max(c.r, max(c.g, c.b));
        mediump float mn = min(c.r, min(c.g, c.b));
        c = mix(vec3(lm2), c, 1.0 + vib * (1.0 - (mx - mn) * 0.35));
        return clamp(c, 0.0, 1.0);
    }
    case 8: {
        mediump vec3 sc = c * c * (3.0 - 2.0 * c);
        c = mix(c, sc, con);
        mediump vec3 over = max(c - vec3(0.72), vec3(0.0));
        c = min(c, vec3(0.72)) + over / (vec3(1.0) + over * 1.4);
        mediump float lm = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float shW = clamp(1.0 - lm * 1.9, 0.0, 1.0);
        mediump float hiW = smoothstep(0.45, 0.92, lm);
        c = c * 0.88 + vec3(0.058);
        c += vec3(-0.028, 0.030, 0.016) * shW + vec3(0.038, 0.022, -0.032) * hiW;
        mediump float lm2 = dot(c, vec3(0.2126, 0.7152, 0.0722));
        c = mix(vec3(lm2), c, 0.86);
        return clamp(c, 0.0, 1.0);
    }
    case 9: {
        c = clamp((c - vec3(0.032)) / 0.968, 0.0, 1.0);
        mediump vec3 sc = c * c * (3.0 - 2.0 * c);
        c = mix(c, sc, con);
        mediump float lm = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float shW = clamp(1.0 - lm * 2.1, 0.0, 1.0) * smoothstep(0.0, 0.055, lm);
        mediump float hiW = smoothstep(0.50, 0.96, lm);
        c += vec3(0.032, -0.026, 0.078) * shW + vec3(-0.025, 0.042, 0.065) * hiW;
        mediump float redDom = clamp((c.r - max(c.g, c.b)) * 2.0, 0.0, 1.0);
        c += vec3(0.06, -0.03, 0.08) * redDom;
        c = clamp(c, 0.0, 1.0);
        mediump float lm2 = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float mx = max(c.r, max(c.g, c.b));
        mediump float mn = min(c.r, min(c.g, c.b));
        c = mix(vec3(lm2), c, 1.0 + vib * (1.0 - (mx - mn) * 0.30));
        return clamp(c, 0.0, 1.0);
    }
    case 10: {
        mediump float rg = c.r - c.g * 2.10;
        mediump float rb = c.r - c.b * 1.85;
        mediump float redMask = smoothstep(0.10, 0.28, min(rg, rb)) * smoothstep(0.42, 0.65, c.r);
        mediump float goldDiff = min(c.r, c.g) - c.b * 1.75;
        mediump float goldBal = 1.0 - smoothstep(0.14, 0.34, abs(c.r - c.g));
        mediump float goldMask = smoothstep(0.14, 0.32, goldDiff) * goldBal * smoothstep(0.50, 0.72, c.r);
        mediump float keepMask = clamp(max(redMask, goldMask * 0.90), 0.0, 1.0);
        mediump float g = dot(c, vec3(0.299, 0.587, 0.114));
        g = clamp((g - 0.08) / 0.84, 0.0, 1.0);
        g = g * g * (3.0 - 2.0 * g);
        g = mix(g, g * g * (3.0 - 2.0 * g), 0.70);
        mediump vec3 duo = mix(vec3(0.035, 0.035, 0.048), vec3(0.975, 0.950, 0.900), g);
        mediump vec3 acc = clamp((c - vec3(0.02)) / 0.98, 0.0, 1.0);
        mediump float al = dot(acc, vec3(0.2126, 0.7152, 0.0722));
        mediump float amx = max(acc.r, max(acc.g, acc.b));
        mediump float amn = min(acc.r, min(acc.g, acc.b));
        acc = mix(vec3(al), acc, 1.0 + vib * (1.0 - (amx - amn) * 0.20));
        acc = clamp(acc * vec3(1.10, 1.02, 0.94), 0.0, 1.0);
        return clamp(mix(duo, acc, keepMask), 0.0, 1.0);
    }
    case 11: {
        c = clamp((c - vec3(0.018)) / 0.982, 0.0, 1.0);
        mediump vec3 sc = c * c * (3.0 - 2.0 * c);
        c = mix(c, sc, con);
        c = clamp(c * vec3(1.05, 1.01, 0.95), 0.0, 1.0);
        mediump float lm = dot(c, vec3(0.2126, 0.7152, 0.0722));
        mediump float mx = max(c.r, max(c.g, c.b));
        mediump float mn = min(c.r, min(c.g, c.b));
        c = clamp(mix(vec3(lm), c, 1.0 + vib * (1.0 - (mx - mn) * 0.40)), 0.0, 1.0);
        mediump float lm2 = dot(c, vec3(0.2126, 0.7152, 0.0722));
        highp float sph = fract(box_uv.y * 240.0) * 6.2831853;
        mediump float scanWave = 0.5 - 0.5 * cos(sph);
        mediump float scanDepth = 0.28 * (1.0 - 0.55 * lm2);
        mediump float scanMul = (1.0 - scanDepth) + scanDepth * scanWave;
        highp float gph = fract(box_uv.x * 426.0) * 6.2831853;
        mediump vec3 grille = vec3(
            1.0 + 0.042 * cos(gph),
            1.0 + 0.042 * cos(gph - 2.0943951),
            1.0 + 0.042 * cos(gph - 4.1887902)
        );
        highp vec2 d = (box_uv - 0.5) * 2.0;
        mediump float vig = clamp(1.0 - 0.14 * (d.x * d.x * d.y * d.y + 0.175 * (d.x * d.x + d.y * d.y)), 0.78, 1.0);
        return clamp(c * 1.12 * scanMul * grille * vig, 0.0, 1.0);
    }
    default:
        return c;
    }
}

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

    // GLSL textureGather(tex, gatherUV, c): .w=(0,0) TL, .z=(1,0) TR, .x=(0,1) BL, .y=(1,1) BR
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
    mediump float edgeBoost = (reconL - baseL) * (1.0 + 0.35 * sharpGain);
    mediump float detailBoost = (reconL - avgOuter) * (0.16 * sharpGain * (1.0 - 0.5 * edgeLen));
    mediump float contrast = lMax - lMin;
    mediump float damp = clamp(1.0 - contrast * 0.65, 0.25, 1.0);
    mediump float dL = edgeBoost + detailBoost * damp;

    mediump vec3 minRGB = min(min(tl, tr), min(bl, br));
    mediump vec3 maxRGB = max(max(tl, tr), max(bl, br));
    mediump float ov = 0.035 * sharpGain * damp;
    mediump vec3 chHasEdge = smoothstep(vec3(0.01), vec3(0.06), maxRGB - minRGB);
    mediump vec3 loRGB = max(vec3(0.0), minRGB - chHasEdge * ov);
    mediump vec3 hiRGB = min(vec3(1.0), maxRGB + chHasEdge * ov);
    return clamp(dirRGB + vec3(dL), loRGB, hiRGB);
}

void main() {
    highp vec2 up = mat2(p.rot.xy, p.rot.zw) * uv + p.off.xy;
    highp vec2 bx = (up - p.box.xy) / p.box.zw;
    if (any(lessThan(bx, vec2(0.0))) || any(greaterThan(bx, vec2(1.0)))) {
        color = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    highp ivec2 sz_i = textureSize(src, 0);
    highp vec2 sz = vec2(sz_i);
    highp vec2 invSz = vec2(1.0) / sz;
    highp ivec2 lo_i = clamp(ivec2(floor(p.crop.xy * sz + 0.5)), ivec2(0), sz_i - 1);
    highp ivec2 hi_i = clamp(ivec2(floor((p.crop.xy + p.crop.zw) * sz + 0.5)) - 1, lo_i, sz_i - 1);
    highp vec2 src_uv = p.crop.xy + bx * p.crop.zw;

    mediump float sharpGain = p.off.z;
    mediump vec3 res = sgsr_sample(src, src_uv, lo_i, hi_i, sz, invSz, sharpGain);
    if (p.post.w > 0.5)
        res = apply_color(res, p.post.y, p.post.z, p.post.w, bx);
    color = vec4(res, 1.0);
}
