#ifndef CLOUD_FIELD_HPP
# define CLOUD_FIELD_HPP

# include <cstdint>
# include <vector>

/*
 * Blocky 3D clouds: a layer of slabs high above the terrain, built from a
 * smooth noise field on a coarse grid of cells and drifting slowly with the
 * wind. Geometry is generated in "cloud space" relative to an anchor cell so
 * the vertices stay small and exact; the renderer adds the drift and the
 * camera offset when drawing. Faces shared by two neighbouring cells are not
 * emitted.
 */
struct CloudVertex
{
	float position[3];
	float color[3];
};

class CloudField
{
  public:
	static constexpr int32_t CELL_SIZE = 12;
	static constexpr double BASE_HEIGHT = 200.0;
	static constexpr double THICKNESS = 4.0;
	/* Cells generated on each side of the anchor, and how far the camera may
	 * stray from it (in cells) before the geometry is rebuilt. */
	static constexpr int32_t BUILD_RADIUS_CELLS = 20;
	static constexpr int32_t REBUILD_DISTANCE_CELLS = 6;
	/* Blocks per second the whole layer moves along +X. */
	static constexpr double DRIFT_SPEED = 1.6;

	static bool covered(uint64_t seed, int32_t cell_x, int32_t cell_z) noexcept;
	static double drift(double time_seconds) noexcept;
	/* Vertices are relative to the anchor cell's corner in X/Z and to
	 * BASE_HEIGHT in Y. */
	static void build(std::vector<CloudVertex> &out, uint64_t seed,
		int32_t anchor_cell_x, int32_t anchor_cell_z);
};

#endif
