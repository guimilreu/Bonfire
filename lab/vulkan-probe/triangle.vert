#version 450
layout(push_constant) uniform Push { vec4 color; };
layout(location = 0) out vec4 out_color;
void main() {
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
    out_color = color;
}
