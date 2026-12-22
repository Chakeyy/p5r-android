#version 450
precision mediump float;
precision mediump int;
// Host pixel -> the picture: `rot` turns host uv into upright uv (the swapchain's preTransform undone), `box` is where
// the picture sits in the upright target (uv, fit with bars), `crop` the part of the texture shown. Alpha is 1.
// `post.yzw` optionally applies zero-cost Vivid or P5 Pop color grading (FP16 color math, highp UVs).
layout(set = 0, binding = 0) uniform mediump sampler2D src;
layout(push_constant) uniform P {
    highp vec4 rot;   // mat2 columns (x, y) (z, w)
    highp vec4 off;   // xy: rot offset; z: sharpness; w: target width / height (upright)
    highp vec4 box;   // x0 y0 w h
    highp vec4 crop;  // u0 v0 du dv
    mediump vec4 post;  // x: CAS strength, y: vibrance, z: contrast, w: style (1=pop, 2=oled, 3=p4g, 4=p3r, 5=natural, 6=noir, 7=shinkai, 8=film35, 9=neon, 10=duotone, 11=trinitron)
} p;
layout(location = 0) in highp vec2 uv;
layout(location = 0) out mediump vec4 color;

mediump vec3 apply_color(mediump vec3 c, mediump float vib, mediump float con, mediump float style, highp vec2 box_uv) {
    switch (int(style + 0.5)) {
    case 1: {
        // P5 POP: deep ink-black shadow toe, cool slate shadows, crisp highlights, selective crimson/gold pop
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
        // OLED: pure neutral true-black toe drop with AMOLED-safe vibrance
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
        // P4G: sunlit Inaba golden afternoon mids/highlights with olive-teal shadow floor (pure black gated)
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
        // P3R: Persona 3 Reload cool cobalt shadows (pure black gated), cerulean mids, ice-silver highs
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
        // NATURAL: sRGB calibration matrix to calm wide-gamut oversaturation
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
        // NOIR: high-contrast monochrome ink with selective P5R crimson red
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
        // SHINKAI: lifted airy anime daylight with luminous sky cyans and sakura highlights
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
        // FILM 35: 90s Japanese 35mm analog matte black floor, jade shadows, warm cream highlights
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
        // NEON: deep violet-indigo shadows (pure black gated), magenta-pushed reds, electric cyan highlights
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
        // DUOTONE: stark graphic ink & warm comic paper with tight P5R crimson and bright gold retention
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
        // TRINITRON: warm Sony phosphor matrix + phase-wrapped 240p scanlines + 426-triad RGB aperture grille + soft vignette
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

void main() {
    highp vec2 up = mat2(p.rot.xy, p.rot.zw) * uv + p.off.xy;
    highp vec2 b = (up - p.box.xy) / p.box.zw;
    mediump vec3 c = vec3(0.0);
    if (all(greaterThanEqual(b, vec2(0.0))) && all(lessThanEqual(b, vec2(1.0)))) {
        c = texture(src, p.crop.xy + b * p.crop.zw).rgb;
        if (p.post.w > 0.5)
            c = apply_color(c, p.post.y, p.post.z, p.post.w, b);
    }
    color = vec4(c, 1.0);
}
