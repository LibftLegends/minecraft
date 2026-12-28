#version 330 core
layout(location = 0) in vec3 a_position;
layout(location = 1) in uvec2 a_texcoord;
layout(location = 2) in uint a_block_id;
layout(location = 3) in uint a_face;

out vec2 v_uv_tile;
flat out uint v_region;

// Light clip-space matrix for camera-relative positions.
uniform mat4 u_mvp;
uniform vec3 u_chunk_offset;

void main()
{
    v_uv_tile = vec2(a_texcoord);
    v_region = min(a_block_id, 255u) * 6u + min(a_face, 5u);
    gl_Position = u_mvp * vec4(a_position + u_chunk_offset, 1.0);
}
