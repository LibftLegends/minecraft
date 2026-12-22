#ifndef VILLAGE_GENERATOR_HPP
# define VILLAGE_GENERATOR_HPP

# include "../../Libft/Modules/Game/game_voxel_chunk.hpp"
# include "../../Libft/Modules/Voxel/voxel_api.hpp"
# include <cstdint>
# include <vector>

/*
 * Villages, built into the terrain as it is generated. The world is cut into
 * regions of 12 by 12 chunks; a region has a village or not, and where, from
 * a hash of the world seed and the region alone, so every chunk can work out
 * by itself whether it belongs to a village and what its share is, without
 * looking at its neighbours. A village covers 3 by 3 chunks: a plaza with a
 * well in the middle, a road running through it in each direction, houses,
 * libraries and smithies on both sides of the roads, and farms and gardens in
 * the corners. Each building is levelled onto its own ground and skipped where
 * the land is too steep or wet, so a village on a coast or a mountain side has
 * gaps instead of floating walls.
 */
struct VillageSite
{
	bool exists;
	int32_t center_chunk_x;
	int32_t center_chunk_z;
	uint64_t hash;
};

enum class VillagePlotKind : uint32_t
{
	HOUSE = 0,
	LARGE_HOUSE,
	LIBRARY,
	SMITHY,
	FARM,
	GARDEN,
	HAYSTACKS
};

/* One building or field: its footprint in the chunk (local blocks), and the
 * side its door is on ('N' is toward smaller z, 'W' toward smaller x, 0 for
 * none). */
struct VillagePlot
{
	VillagePlotKind kind;
	int32_t x0;
	int32_t z0;
	int32_t width;
	int32_t depth;
	char door;
};

struct VillageChunkPlan
{
	bool in_village;
	bool plaza;
	/* A road runs north-south along local x 7..8 and/or east-west along
	 * local z 7..8 through this chunk. */
	bool road_north_south;
	bool road_east_west;
	VillageSite site;
	std::vector<VillagePlot> plots;
};

struct VillageBuildReport
{
	uint32_t buildings;
	uint32_t farms;
	uint32_t gardens;
	uint32_t wells;
	uint32_t road_blocks;
	uint32_t skipped_plots;
};

/* A place a villager can start the day: world block coordinates of the
 * standing cell (the height is found in the loaded world). */
struct VillageSpot
{
	int32_t x;
	int32_t z;
};

class VillageGenerator
{
  public:
	static constexpr int32_t REGION_CHUNKS = 12;
	/* How many of a hundred regions have a village. */
	static constexpr uint64_t VILLAGE_PERCENT = 55U;

	static uint64_t seed_hash(const char *seed_string) noexcept;
	static VillageSite site_for_region(uint64_t seed, int32_t region_x,
		int32_t region_z) noexcept;
	/* The village this chunk is part of, if it is. */
	static bool site_for_chunk(uint64_t seed, int32_t chunk_x, int32_t chunk_z,
		VillageSite *site_out) noexcept;
	/* The village whose centre is nearest to a world position (searching the
	 * regions around it), if there is one within about 200 blocks. */
	static bool nearest_site(uint64_t seed, double world_x, double world_z,
		VillageSite *site_out) noexcept;
	static void plan_chunk(uint64_t seed, int32_t chunk_x, int32_t chunk_z,
		VillageChunkPlan *plan_out);
	/* Where villagers stand in a whole village. */
	static void villager_spots(uint64_t seed, const VillageSite &site,
		std::vector<VillageSpot> *spots_out);
	/* Builds this chunk's share of its village into freshly generated
	 * terrain; a chunk that is not part of a village is left alone. */
	static int32_t apply(game_voxel_chunk &chunk, uint64_t seed,
		int32_t chunk_x, int32_t chunk_z,
		VillageBuildReport *report_out = nullptr) noexcept;

  private:
	VillageGenerator();
};

#endif
