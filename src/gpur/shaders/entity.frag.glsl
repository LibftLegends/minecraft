#version 330 core
in vec3 v_color;
in float v_view_distance;
uniform vec3 u_fog_color;
uniform vec2 u_fog_range;
out vec4 frag_color;

void main()
{
    float amount = smoothstep(u_fog_range.x, u_fog_range.y, v_view_distance);
    frag_color = vec4(mix(v_color, u_fog_color, amount), 1.0);
}
