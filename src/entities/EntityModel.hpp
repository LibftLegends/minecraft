#ifndef ENTITY_MODEL_HPP
# define ENTITY_MODEL_HPP

# include "EntityState.hpp"
# include <cstdint>
# include <vector>

/*
 * Blocky, Minecraft-like models for the hostile mobs, built on the CPU as
 * coloured triangles. Positions are relative to a caller-supplied origin (the
 * camera), computed in double before narrowing to float, so models stay exact
 * far from the world origin. Limbs swing while a mob walks, a zombie holds its
 * arms out and flails when it attacks, and a creeper swells and flashes while
 * its fuse burns.
 */
struct EntityModelVertex
{
	float position[3];
	float color[3];
};

struct WorldItemRenderPosition;

class EntityModel
{
  public:
	static bool is_block_drop(int32_t item_id) noexcept;
	static void build_block_drop(std::vector<EntityModelVertex> &out,
		const WorldItemRenderPosition &item, double origin_x, double origin_y,
		double origin_z, double time_seconds);
	static bool is_modelled(uint32_t type) noexcept;
	/* Appends the triangles for one entity. `brightness` scales every colour
	 * (0..1), so mobs standing in a dark cave are dark. */
	/* `hurt` from 0 to 1 tints the model red, as Minecraft does for a
	 * moment after a creature takes damage. */
	static void build(std::vector<EntityModelVertex> &out,
		const EntityState &state, double origin_x, double origin_y,
		double origin_z, double time_seconds, float brightness,
		float hurt = 0.0f);
	/* A block lying on the ground as an item, as Minecraft draws it: a
	 * small block (a quarter of a block wide) that turns slowly and bobs.
	 * `faces` holds, in CHUNK_MESH_FACE order (west, east, down, up, north,
	 * south), each face's texture as grid by grid 0xRRGGBB colours, row 0
	 * at the top; `phase` staggers items so they do not bob together. */
	static void build_dropped_item(std::vector<EntityModelVertex> &out,
		double x, double y, double z, double origin_x, double origin_y,
		double origin_z, double time_seconds, float brightness,
		const uint32_t *const faces[6], int grid, double phase);
	/* An item that is not a block (a flower, a tool, food), as Minecraft
	 * draws it: its 16 by 16 icon (ARGB, row 0 at the top) extruded one
	 * pixel thick, half a block wide, turning and bobbing. */
	static void build_dropped_sprite(std::vector<EntityModelVertex> &out,
		double x, double y, double z, double origin_x, double origin_y,
		double origin_z, double time_seconds, float brightness,
		const uint32_t *icon, double phase);
};

#endif
