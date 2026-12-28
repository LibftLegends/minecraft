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
	static void build(std::vector<EntityModelVertex> &out,
		const EntityState &state, double origin_x, double origin_y,
		double origin_z, double time_seconds, float brightness);
};

#endif
