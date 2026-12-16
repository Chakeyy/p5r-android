#version 450
// One upright HUD quad: upright uv rect in p.box (x0, y0, w, h), HUD texture sub-rect in p.crop (u0, v0, du, dv).
layout(push_constant) uniform P {
    vec4 rot;   // mat2 columns (x, y) (z, w)
    vec4 off;   // xy: rot offset
    vec4 box;   // x0 y0 w h (upright uv)
    vec4 crop;  // u0 v0 du dv
} p;
layout(location = 0) out vec2 hud_uv;
void main() {
    vec2 c = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
    vec2 up = p.box.xy + c * p.box.zw;
    vec2 uv = transpose(mat2(p.rot.xy, p.rot.zw)) * (up - p.off.xy);
    hud_uv = p.crop.xy + c * p.crop.zw;
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
