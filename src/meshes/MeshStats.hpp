#ifndef MESH_STATS_HPP
# define MESH_STATS_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif
# include "../ft_vox.hpp"
# include <cstdint>

/*
 * What a chunk mesh costs to draw, for the on-screen counters: how many
 * triangles it has and how many cubes show at least one face. Faces are
 * merged into larger quads by the mesher, so cubes are counted by mapping
 * every quad back to the blocks behind it, not by counting quads.
 */
struct MeshStats
{
	uint32_t triangles;
	uint32_t cubes;
};

MeshStats mesh_stats_of(const chunk_mesh &mesh) noexcept;

#endif
