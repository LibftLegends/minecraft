#version 330 core
// Screen-space ambient occlusion. Reads the depth of the opaque scene, works
// out how much of the hemisphere above each surface is blocked by nearby
// geometry, and darkens the colour already in the framebuffer by that much
// (the blend multiplies destination by this output).
uniform sampler2D u_scene_depth;
uniform vec2 u_viewport;
uniform vec2 u_near_far;
// Half-extent of the view plane at distance 1 (tan of half the field of view).
uniform vec2 u_tan_extent;
uniform float u_radius;
uniform float u_strength;
// Occlusion fades out between these view distances.
uniform vec2 u_fade_range;
out vec4 frag_color;

const int SAMPLE_COUNT = 20;

float linear_depth(float depth)
{
    float ndc = depth * 2.0 - 1.0;
    return 2.0 * u_near_far.x * u_near_far.y
        / ((u_near_far.y + u_near_far.x) - ndc * (u_near_far.y - u_near_far.x));
}

// Mirrors GpuMvpBuilder::unproject.
vec3 view_position(vec2 uv, float depth)
{
    float z = linear_depth(depth);
    vec2 ndc = uv * 2.0 - 1.0;
    return vec3(ndc.x * u_tan_extent.x * z, ndc.y * u_tan_extent.y * z, z);
}

void main()
{
    vec2 uv = gl_FragCoord.xy / u_viewport;
    float depth = texture(u_scene_depth, uv).r;
    if (depth >= 1.0)
    {
        frag_color = vec4(1.0);
        return;
    }
    vec3 position = view_position(uv, depth);
    float fade = 1.0 - smoothstep(u_fade_range.x, u_fade_range.y, position.z);
    if (fade <= 0.0)
    {
        frag_color = vec4(1.0);
        return;
    }

    // Surface normal from the position's screen-space slope, facing the eye.
    vec3 normal = normalize(cross(dFdx(position), dFdy(position)));
    if (dot(normal, position) > 0.0)
        normal = -normal;

    // Tangent frame, spun by a per-pixel angle so the samples differ between
    // neighbouring pixels (interleaved gradient noise).
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    vec3 helper = abs(normal.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(helper, normal));
    vec3 bitangent = cross(normal, tangent);

    float occlusion = 0.0;
    for (int i = 0; i < SAMPLE_COUNT; ++i)
    {
        float t = (float(i) + 0.5) / float(SAMPLE_COUNT);
        float angle = float(i) * 2.399963 + noise * 6.2831853;
        float flat_radius = sqrt(t);
        vec3 direction = tangent * (cos(angle) * flat_radius)
            + bitangent * (sin(angle) * flat_radius)
            + normal * sqrt(1.0 - t);
        // Samples cluster near the surface, where occlusion matters most.
        float scale = mix(0.15, 1.0, t * t);
        vec3 sample_position = position + direction * (u_radius * scale);
        if (sample_position.z <= u_near_far.x)
            continue;
        vec2 sample_uv = vec2(sample_position.x / (sample_position.z * u_tan_extent.x),
            sample_position.y / (sample_position.z * u_tan_extent.y)) * 0.5 + 0.5;
        if (sample_uv.x < 0.0 || sample_uv.x > 1.0 || sample_uv.y < 0.0 || sample_uv.y > 1.0)
            continue;
        float scene_z = linear_depth(texture(u_scene_depth, sample_uv).r);
        // Blocked when the scene is in front of the sample, but ignore
        // geometry far in front of the surface (it is not a neighbour).
        float difference = sample_position.z - scene_z;
        float bias = 0.02 + 0.003 * position.z;
        float range = smoothstep(0.0, 1.0, u_radius / max(abs(position.z - scene_z), 0.0001));
        occlusion += (difference > bias ? 1.0 : 0.0) * range;
    }
    float visibility = 1.0 - (occlusion / float(SAMPLE_COUNT)) * u_strength;
    frag_color = vec4(vec3(mix(1.0, visibility, fade)), 1.0);
}
