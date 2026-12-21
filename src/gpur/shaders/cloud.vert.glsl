#version 330 core
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_color;

uniform mat4 u_mvp;
// Cloud-space to camera-relative translation (anchor + wind drift - camera),
// computed in double precision on the CPU.
uniform vec3 u_offset;

out vec3 v_color;
out float v_distance;

void main()
{
    vec3 relative_position = a_position + u_offset;
    v_color = a_color;
    v_distance = length(relative_position);
    gl_Position = u_mvp * vec4(relative_position, 1.0);
}
