#version 450
#extension GL_GOOGLE_include_directive : require
// One quad per control (instance = control): upright uv in, host clip space out.
#include "overlay.glsl"
layout(location = 0) out vec2 up;
layout(location = 1) flat out int index;
void main() {
    vec4 s = ov.shape[gl_InstanceIndex];
    uint id = uint(floor(s.w * 0.25));
    uint kind = (id >> 10u) & 15u;
    vec2 corner = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1)) * 2.0 - 1.0;
    float hx = s.z * ((kind >= 1u && kind <= 3u) ? 1.92 : (kind == 6u ? 1.52 : 1.05)) + 0.008;
    float hy = s.z * 1.08 + 0.008;
    up = s.xy + corner * vec2(hx / p.off.w, hy);
    // up = R * uv + off with R a quarter turn or a flip: uv = transpose(R) * (up - off).
    vec2 uv = transpose(mat2(p.rot.xy, p.rot.zw)) * (up - p.off.xy);
    index = gl_InstanceIndex;
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
