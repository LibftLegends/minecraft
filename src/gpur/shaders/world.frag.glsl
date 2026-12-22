#version 330 core
in vec2 v_uv_tile;
in float v_ambient;
in float v_sun;
flat in vec3 v_face_normal;
in float v_light;
in float v_view_distance;
in vec3 v_relative_position;
flat in uint v_block_id;
flat in uint v_face;

uniform sampler2D u_atlas;
uniform int u_atlas_loaded;
// One row of atlas regions per block face, and a row of per-block data
// (fallback colour, water flag); see GpuTextureAtlas::build_block_table.
uniform sampler2D u_block_table;
uniform int u_sky_darkening;
uniform vec3 u_fog_color;
// Distance where fog starts and where it is total.
uniform vec2 u_fog_range;

// Water: the depth of the opaque scene, the sky for reflections, and waves.
uniform sampler2D u_scene_depth;
uniform vec2 u_viewport;
uniform vec2 u_near_far;
uniform float u_time;
uniform vec2 u_wave_origin;
uniform vec3 u_sky_zenith;
uniform vec3 u_sky_horizon;
uniform vec3 u_sun_dir;
uniform float u_daylight;

// Sun shadow map: matrix from camera-relative positions to light clip space,
// and (enabled, texel size in blocks, fade distance, 1 / resolution).
uniform sampler2DShadow u_shadow_map;
uniform mat4 u_shadow_matrix;
uniform vec4 u_shadow_params;

out vec4 frag_color;

float linear_depth(float depth)
{
    float ndc = depth * 2.0 - 1.0;
    return 2.0 * u_near_far.x * u_near_far.y
        / ((u_near_far.y + u_near_far.x) - ndc * (u_near_far.y - u_near_far.x));
}

// Slope of the water surface: four travelling sine waves whose wave vectors
// are whole multiples of 2*pi/64, so the pattern tiles seamlessly when the
// position is taken modulo 64 blocks (which keeps floats exact far away).
vec2 wave_slope(vec2 p, float t)
{
    const float K = 6.28318531 / 64.0;
    const float S = 6.28318531 / 60.0;
    vec2 slope = vec2(0.0);
    slope += vec2(3.0, 1.0) * cos(K * dot(p, vec2(3.0, 1.0)) + S * 5.0 * t) * 0.35;
    slope += vec2(-2.0, 4.0) * cos(K * dot(p, vec2(-2.0, 4.0)) + S * 7.0 * t) * 0.25;
    slope += vec2(7.0, -3.0) * cos(K * dot(p, vec2(7.0, -3.0)) + S * 9.0 * t) * 0.15;
    slope += vec2(-5.0, -6.0) * cos(K * dot(p, vec2(-5.0, -6.0)) + S * 11.0 * t) * 0.10;
    return slope * K * 0.9;
}

// Seen through a transparent surface: the further the scene behind the water,
// the more of the light is absorbed and replaced by the water's own colour;
// glancing views and the sun reflect the sky.
// Fraction of the sun that reaches this point (1 = fully lit). Looks the
// point up in the shadow map with a 3x3 filter, pushed out along the face
// normal so a surface does not shadow itself.
float shadow_visibility()
{
    if (u_shadow_params.x < 0.5)
        return 1.0;
    vec3 biased = v_relative_position + v_face_normal * (u_shadow_params.y * 1.6);
    vec3 clip = (u_shadow_matrix * vec4(biased, 1.0)).xyz * 0.5 + 0.5;
    if (clip.x < 0.0 || clip.x > 1.0 || clip.y < 0.0 || clip.y > 1.0 || clip.z > 1.0)
        return 1.0;
    // Four taps half a texel off the point: each is already a bilinear
    // comparison of four texels, so together they filter a 3x3 area.
    float lit = 0.0;
    float half_texel = u_shadow_params.w * 0.5;
    for (int y = -1; y <= 1; y += 2)
        for (int x = -1; x <= 1; x += 2)
            lit += texture(u_shadow_map, vec3(clip.xy + vec2(x, y) * half_texel * 1.5,
                clip.z - 0.0004));
    lit *= 0.25;
    float fade = 1.0 - smoothstep(u_shadow_params.z * 0.7, u_shadow_params.z,
        length(v_relative_position.xz));
    return mix(1.0, lit, fade);
}

vec4 shade_water(float light, float v_shade)
{
    vec3 view_dir = -normalize(v_relative_position);
    vec3 normal = vec3(0.0, 1.0, 0.0);
    if (v_face == 3u)
    {
        vec2 slope = wave_slope(v_relative_position.xz + u_wave_origin, u_time);
        normal = normalize(vec3(-slope.x, 1.0, -slope.y));
    }
    // Seen from below, the surface faces down.
    if (!gl_FrontFacing)
        normal = -normal;
    float facing = clamp(dot(normal, view_dir), 0.0, 1.0);
    float fresnel = 0.02 + 0.98 * pow(1.0 - facing, 5.0);
    vec3 reflected_dir = reflect(-view_dir, normal);
    vec3 reflected = mix(u_sky_horizon, u_sky_zenith,
        pow(clamp(reflected_dir.y, 0.0, 1.0), 0.55));
    float glint = pow(max(dot(reflected_dir, u_sun_dir), 0.0), 400.0)
        * u_daylight * 3.0;

    // How much water the view ray crosses before hitting the scene behind.
    vec2 uv = gl_FragCoord.xy / u_viewport;
    float scene_z = linear_depth(texture(u_scene_depth, uv).r);
    float water_z = max(linear_depth(gl_FragCoord.z), 0.001);
    float thickness = max(scene_z - water_z, 0.0) * v_view_distance / water_z;
    thickness = min(thickness, 48.0);
    float opacity = 1.0 - exp(-thickness * 0.16);

    vec3 shallow = vec3(0.16, 0.52, 0.62);
    vec3 deep = vec3(0.02, 0.17, 0.30);
    vec3 body = mix(shallow, deep, smoothstep(0.0, 12.0, thickness)) * v_shade * light;
    vec3 color = mix(body, reflected, fresnel) + vec3(glint);
    return vec4(color, clamp(max(opacity, fresnel), 0.22, 0.96));
}

vec4 apply_fog(vec4 color)
{
    float amount = smoothstep(u_fog_range.x, u_fog_range.y, v_view_distance);
    return vec4(mix(color.rgb, u_fog_color, amount), color.a);
}

void main()
{
    uint bid = min(v_block_id, 255u);
    uint fid = min(v_face, 5u);
    float light = v_light;
    vec4 block_data = texelFetch(u_block_table, ivec2(int(bid), 1), 0);
    // Source and flowing water, at every level, share the water shading.
    if (block_data.a > 0.5)
    {
        frag_color = apply_fog(shade_water(light, min(v_ambient + v_sun, 1.0)));
        return;
    }
    float v_shade = min(v_ambient + v_sun * shadow_visibility(), 1.0);
    if (u_atlas_loaded == 1)
    {
        vec4 region = texelFetch(u_block_table, ivec2(int(bid * 6u + fid), 0), 0);
        // Mesh V rises from the bottom of a face; atlas rows start at the top.
        vec2 tile_uv = vec2(fract(v_uv_tile.x), 1.0 - fract(v_uv_tile.y));
        vec2 uv = region.xy + tile_uv * region.zw;
        // Derivatives of fract() jump at each block boundary and select an
        // excessively blurry mip. Derive the footprint before wrapping.
        vec2 uv_scale = vec2(region.z, -region.w);
        vec4 texel = textureGrad(u_atlas, uv,
            dFdx(v_uv_tile) * uv_scale, dFdy(v_uv_tile) * uv_scale);
        // Plants, glass and ladders are cut out of their tile.
        if (texel.a < 0.5)
            discard;
        frag_color = apply_fog(vec4(texel.rgb * v_shade * light, 1.0));
    }
    else
    {
        frag_color = apply_fog(vec4(block_data.rgb * v_shade * light, 1.0));
    }
}
