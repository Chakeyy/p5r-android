#version 450
// Premultiplied RGBA8 HUD texture blended via ONE + SRC_ALPHA (dst_rgb * (1 - a)), preserving destination alpha = 1.
layout(set = 0, binding = 0) uniform sampler2D src;
layout(location = 0) in vec2 hud_uv;
layout(location = 0) out vec4 color;
void main() {
    vec4 t = texture(src, hud_uv);
    color = vec4(t.rgb, 1.0 - t.a);
}
