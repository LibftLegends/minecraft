#version 330 core
layout(location = 0) in vec3 a_position;
layout(location = 1) in uvec2 a_texcoord;
layout(location = 2) in uint a_block_id;
layout(location = 3) in uint a_face;
layout(location = 4) in uint a_packed_light;

uniform mat4 u_mvp;
uniform vec3 u_chunk_offset;

out vec2 v_uv_tile;
out float v_ambient;
out float v_sun;
flat out vec3 v_face_normal;
out float v_light;
out float v_view_distance;
out vec3 v_relative_position;
flat out uint v_block_id;
flat out uint v_face;

// Outward normals of the mesh faces: west, east, down, up, north, south.
const vec3 FACE_NORMAL[6] = vec3[6](
    vec3(-1.0, 0.0, 0.0), vec3(1.0, 0.0, 0.0), vec3(0.0, -1.0, 0.0),
    vec3(0.0, 1.0, 0.0), vec3(0.0, 0.0, -1.0), vec3(0.0, 0.0, 1.0));
const float LIGHT_BRIGHTNESS[16] = float[16](
    0.05, 0.08, 0.11, 0.15, 0.20, 0.27, 0.35, 0.44,
    0.54, 0.64, 0.73, 0.81, 0.87, 0.92, 0.97, 1.0);

uniform int u_sky_darkening;
uniform vec3 u_sun_dir;
uniform float u_daylight;

// Mirrors GpuAtmosphere::face_shade, split in two so the fragment shader can
// remove the sun's part where the ground is in shadow: ambient light that
// favours upward faces (dimmer at night, plus a faint moonlight) and the
// sun's direct light.
void face_light(vec3 normal, out float ambient, out float sun_light)
{
    float sun = dot(normal, u_sun_dir);
    float sun_term = max(sun, 0.0) * u_daylight;
    float moon_term = max(-sun, 0.0) * (1.0 - u_daylight);
    ambient = (0.58 + 0.12 * (normal.y * 0.5 + 0.5)) * (0.5 + 0.5 * u_daylight)
        + 0.08 * moon_term;
    sun_light = 0.38 * sun_term;
}

void main()
{
    vec3 relative_position = a_position + u_chunk_offset;
    v_view_distance = length(relative_position);
    v_relative_position = relative_position;
    gl_Position = u_mvp * vec4(relative_position, 1.0);
    v_uv_tile = vec2(a_texcoord);
    vec3 normal = FACE_NORMAL[min(a_face, 5u)];
    v_face_normal = normal;
    face_light(normal, v_ambient, v_sun);
    v_block_id = a_block_id;
    v_face = a_face;
    uint sky = a_packed_light & 15u;
    uint block = (a_packed_light >> 4u) & 15u;
    uint darkening = uint(max(u_sky_darkening, 0));
    sky = sky > darkening ? sky - darkening : 0u;
    v_light = LIGHT_BRIGHTNESS[max(sky, block)];
}
