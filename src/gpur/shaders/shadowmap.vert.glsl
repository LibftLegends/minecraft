#version 330 core
layout(location = 0) in vec3 a_position;

// Light clip-space matrix for camera-relative positions.
uniform mat4 u_mvp;
uniform vec3 u_chunk_offset;

void main()
{
    gl_Position = u_mvp * vec4(a_position + u_chunk_offset, 1.0);
}
