#include "MeshStats.hpp"
#include <algorithm>
#include <vector>

namespace
{
	/* x and z run 0..15 within a chunk, y runs 0..255. */
	static const int32_t WIDTH = 16;
	static const int32_t HEIGHT = 256;
	static const int32_t DEPTH = 16;

	static std::size_t cell_index(int32_t x, int32_t y, int32_t z)
	{
		return (static_cast<std::size_t>((y * DEPTH + z) * WIDTH + x));
	}

	/* Marks the blocks behind one quad: `first` is the position of its six
	 * indices (two triangles over four vertices) in `indices`. */
	static void mark_quad(std::vector<uint8_t> &seen, const chunk_mesh &mesh,
		const ft_vector<uint32_t> &indices, ft_size_t first)
	{
		int32_t from[3] = {1 << 20, 1 << 20, 1 << 20};
		int32_t to[3] = {-(1 << 20), -(1 << 20), -(1 << 20)};
		uint32_t face = 0U;
		int32_t flat_axis;
		bool high_side;

		for (ft_size_t corner = 0; corner < 6U; ++corner)
		{
			const chunk_mesh_vertex &vertex = mesh.vertices[indices[first + corner]];
			const int32_t position[3] = {vertex.coordinate_x, vertex.coordinate_y,
				vertex.coordinate_z};

			face = vertex.face;
			for (int axis = 0; axis < 3; ++axis)
			{
				from[axis] = std::min(from[axis], position[axis]);
				to[axis] = std::max(to[axis], position[axis]);
			}
		}
		/* Faces: 0 west, 1 east, 2 down, 3 up, 4 north, 5 south. A face on
		 * the low side of its block lies on the block's own coordinate, one
		 * on the high side lies one past it. */
		flat_axis = 2;
		if (face <= 1U)
			flat_axis = 0;
		else if (face <= 3U)
			flat_axis = 1;
		high_side = (face == 1U || face == 3U || face == 5U);
		if (high_side)
			from[flat_axis] -= 1;
		to[flat_axis] = from[flat_axis] + 1;
		for (int32_t y = std::max(0, from[1]); y < std::min(HEIGHT, to[1]); ++y)
			for (int32_t z = std::max(0, from[2]); z < std::min(DEPTH, to[2]); ++z)
				for (int32_t x = std::max(0, from[0]); x < std::min(WIDTH, to[0]); ++x)
					seen[cell_index(x, y, z)] = 1U;
	}
}

MeshStats mesh_stats_of(const chunk_mesh &mesh) noexcept
{
	MeshStats stats;
	std::vector<uint8_t> seen;

	stats.triangles = static_cast<uint32_t>((mesh.solid_indices.size()
				+ mesh.water_indices.size()) / 3U);
	stats.cubes = 0U;
	if (mesh.solid_indices.size() + mesh.water_indices.size() == 0U)
		return (stats);
	seen.assign(static_cast<std::size_t>(WIDTH) * HEIGHT * DEPTH, 0U);
	for (ft_size_t first = 0; first + 6U <= mesh.solid_indices.size(); first += 6U)
		mark_quad(seen, mesh, mesh.solid_indices, first);
	for (ft_size_t first = 0; first + 6U <= mesh.water_indices.size(); first += 6U)
		mark_quad(seen, mesh, mesh.water_indices, first);
	for (uint8_t cell : seen)
		stats.cubes += cell;
	return (stats);
}
