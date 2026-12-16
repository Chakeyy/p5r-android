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
    mediump vec4 post;  // x: CAS strength, y: vibrance, z: contrast, w: style (0 = vivid, 1 = p5 pop)
} p;
layout(location = 0) in highp vec2 uv;
layout(location = 0) out mediump vec4 color;

mediump vec3 apply_color(mediump vec3 c, mediump float vib, mediump float con, mediump float style) {
    if (style > 0.5) {
        // P5 POP: deep ink-black shadow toe, cool slate shadows, crisp highlights, selective crimson/gold pop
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
    mediump vec3 c = vec3(0.0);
    if (all(greaterThanEqual(b, vec2(0.0))) && all(lessThanEqual(b, vec2(1.0)))) {
        c = texture(src, p.crop.xy + b * p.crop.zw).rgb;
        if (p.post.y > 0.001 || p.post.z > 0.001 || p.post.w > 0.5)
            c = apply_color(c, p.post.y, p.post.z, p.post.w);
    }
    color = vec4(c, 1.0);
}
