#version 330 core
in vec2 v_uv_tile;
flat in uint v_region;
uniform sampler2D u_atlas;
uniform sampler2D u_block_table;
uniform int u_atlas_loaded;

void main()
{
    if (u_atlas_loaded == 0)
        return;
    // Match the visible cutout in world.frag.glsl, including tiled faces.
    vec4 region = texelFetch(u_block_table, ivec2(int(v_region), 0), 0);
    vec2 tile_uv = vec2(fract(v_uv_tile.x), 1.0 - fract(v_uv_tile.y));
    vec2 uv = region.xy + tile_uv * region.zw;
    vec2 scale = vec2(region.z, -region.w);
    if (textureGrad(u_atlas, uv, dFdx(v_uv_tile) * scale, dFdy(v_uv_tile) * scale).a < 0.5)
        discard;
}
