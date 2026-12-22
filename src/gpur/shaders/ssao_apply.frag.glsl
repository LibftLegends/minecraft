#version 330 core
// Spreads the half-size ambient occlusion over the full-size image and
// darkens the colour already in the framebuffer by it (the blend multiplies
// destination by this output). The four nearest occlusion texels are weighted
// by distance and by how close their depth is to this pixel's, so the
// darkening stops at the edge of an object instead of bleeding over it.
uniform sampler2D u_ao;
uniform sampler2D u_scene_depth;
uniform vec2 u_near_far;
out vec4 frag_color;

float linear_depth(float depth)
{
    float ndc = depth * 2.0 - 1.0;
    return 2.0 * u_near_far.x * u_near_far.y
        / ((u_near_far.y + u_near_far.x) - ndc * (u_near_far.y - u_near_far.x));
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(u_scene_depth, pixel, 0).r;
    if (depth >= 1.0)
    {
        frag_color = vec4(1.0);
        return;
    }
    float z = linear_depth(depth);
    ivec2 ao_size = textureSize(u_ao, 0);
    // The half-size texel whose centre is nearest below-left of this pixel.
    vec2 position = (gl_FragCoord.xy - 1.0) * 0.5;
    ivec2 base = ivec2(floor(position));
    vec2 fraction = position - vec2(base);
    float total = 0.0;
    float weight_sum = 0.0;
    for (int y = 0; y <= 1; ++y)
    {
        for (int x = 0; x <= 1; ++x)
        {
            ivec2 texel = clamp(base + ivec2(x, y), ivec2(0), ao_size - 1);
            float ao = texelFetch(u_ao, texel, 0).r;
            // The depth under the middle of that texel, in full-size pixels.
            ivec2 depth_pixel = clamp(texel * 2 + 1, ivec2(0),
                ivec2(textureSize(u_scene_depth, 0)) - 1);
            float neighbour_z = linear_depth(texelFetch(u_scene_depth,
                depth_pixel, 0).r);
            float spatial = (x == 0 ? 1.0 - fraction.x : fraction.x)
                * (y == 0 ? 1.0 - fraction.y : fraction.y);
            float similar = exp(-abs(neighbour_z - z) / (0.04 * z + 0.05));
            float weight = spatial * similar + 1.0e-4;
            total += ao * weight;
            weight_sum += weight;
        }
    }
    frag_color = vec4(vec3(total / weight_sum), 1.0);
}
