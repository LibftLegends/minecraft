#version 330 core
layout(location = 0) in vec3 a_position;

uniform mat4 u_mvp;
// Camera position split into an exact whole part and a small fraction, so the
// subtraction stays accurate far from the origin.
uniform vec3 u_origin_whole;
uniform vec3 u_origin_fraction;

void main()
{
    vec3 relative_position = (a_position - u_origin_whole) - u_origin_fraction;
    gl_Position = u_mvp * vec4(relative_position, 1.0);
}
