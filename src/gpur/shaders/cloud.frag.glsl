#version 330 core
in vec3 v_color;
in float v_distance;
uniform float u_alpha;
uniform vec3 u_tint;
uniform vec2 u_fade_range;
out vec4 frag_color;

void main()
{
    float fade = 1.0 - smoothstep(u_fade_range.x, u_fade_range.y, v_distance);
    frag_color = vec4(v_color * u_tint, u_alpha * fade);
}
