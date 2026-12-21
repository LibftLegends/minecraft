#ifndef WORLD_COORDINATES_HPP
# define WORLD_COORDINATES_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif
# include "../ft_vox.hpp"

class WorldCoordinates
{
  public:
	/* The chunk cache is a square of (2 * CACHE_CHUNK_RADIUS + 1) chunks per
	 * side centred on the player. 17 chunks reach 272 blocks, which covers the
	 * 260 block render distance the subject asks for. */
	static constexpr int STREAM_CHUNK_RADIUS = 10;
	static constexpr int CACHE_CHUNK_RADIUS = 17;
	static constexpr int CHUNK_RADIUS = CACHE_CHUNK_RADIUS;
	static constexpr int CHUNK_COUNT = ((CACHE_CHUNK_RADIUS * 2 + 1)
			* (CACHE_CHUNK_RADIUS * 2 + 1));
	/* The playable world is a square of +-WORLD_LIMIT_BLOCKS blocks around the
	 * origin on X and Z: 10,000,000 blocks across, comfortably over the
	 * 5,000,000 the subject asks for. Camera-relative rendering keeps float
	 * precision exact out to this distance. Past it the player meets an
	 * invisible wall (see WorldCoordinates::clamp_to_world). */
	static constexpr int32_t WORLD_LIMIT_BLOCKS = 5000000;
	static constexpr int32_t WORLD_LIMIT_CHUNKS = WORLD_LIMIT_BLOCKS / 16;
	static constexpr int MIN_RENDER_DISTANCE = 14;
	/* Default render distance, in blocks (the subject requires at least 260),
	 * and the furthest the cache can serve. */
	static constexpr int REQUIRED_VISIBLE_DISTANCE = 260;
	static constexpr int MAX_RENDER_DISTANCE = CACHE_CHUNK_RADIUS * 16;

	WorldCoordinates();
	WorldCoordinates(const WorldCoordinates &other);
	~WorldCoordinates();
	WorldCoordinates &operator=(const WorldCoordinates &other);

	static int32_t floor_divide(int32_t value, int32_t divisor);
	static int32_t positive_modulo(int32_t value, int32_t divisor);
	static int32_t clamp_int(int32_t value, int32_t minimum, int32_t maximum);
	static int32_t chunk_distance_squared(int32_t chunk_x, int32_t chunk_z,
		int32_t center_chunk_x, int32_t center_chunk_z);
	static int32_t render_distance_to_chunk_radius(int32_t render_distance);
	/* Keep a position on one horizontal axis inside the playable world, with
	 * `margin` blocks left for the body (half the player's width). */
	static double clamp_to_world(double value, double margin);
};

#endif
