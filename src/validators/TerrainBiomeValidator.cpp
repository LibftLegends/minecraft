#include "../../src/validators/TerrainBiomeValidator.hpp"
#include "../../src/chunks/WorldChunkLoader.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

namespace
{
	const char *BIOME_NAMES[VOXEL_BIOME_DEFAULT_COUNT] = {"plains", "hills",
		"desert", "snow", "mountains", "canyon", "swamp", "sequoia-forest",
		"savanna", "island"};
	const char *SAMPLE_SEEDS[3] = {"integration-seed", "another-seed", "42"};
	/* Each biome must cover at least this share of a large sample. */
	const uint32_t MINIMUM_SHARE_PERMILLE = 20U;
}

TerrainBiomeValidator::TerrainBiomeValidator()
{
}

TerrainBiomeValidator::TerrainBiomeValidator(
	const TerrainBiomeValidator &other)
	: IValidator(other)
{
	*this = other;
}

TerrainBiomeValidator::~TerrainBiomeValidator()
{
}

TerrainBiomeValidator &TerrainBiomeValidator::operator=(
	const TerrainBiomeValidator &other)
{
	(void)other;
	return (*this);
}

/* The world must contain every built-in biome in real proportion, for several
 * seeds, over an area much larger than the 5,000,000 block requirement's
 * smallest interpretation of a "region". */
int TerrainBiomeValidator::validate_distribution(
	const voxel_generation_config &config)
{
	for (const char *seed : SAMPLE_SEEDS)
	{
		uint32_t counts[VOXEL_BIOME_DEFAULT_COUNT] = {};
		uint32_t total = 0U;
		uint32_t distinct = 0U;

		for (int32_t z_index = -200; z_index < 200; ++z_index)
			for (int32_t x_index = -200; x_index < 200; ++x_index)
			{
				const uint32_t biome = voxel_get_biome_index(config,
						x_index * 160, z_index * 160, seed);

				if (biome >= VOXEL_BIOME_DEFAULT_COUNT)
				{
					std::fprintf(stderr,
						"biomes: seed=%s selected biome %u out of range\n",
						seed, biome);
					return (1);
				}
				counts[biome] += 1U;
				total += 1U;
			}
		for (uint32_t biome = 0U; biome < VOXEL_BIOME_DEFAULT_COUNT; ++biome)
		{
			const uint32_t permille = counts[biome] * 1000U / total;

			if (counts[biome] != 0U)
				distinct += 1U;
			if (permille < MINIMUM_SHARE_PERMILLE)
			{
				std::fprintf(stderr, "biomes: seed=%s %s covers only %u.%u%% "
					"(minimum %u.%u%%)\n", seed, BIOME_NAMES[biome],
					permille / 10U, permille % 10U,
					MINIMUM_SHARE_PERMILLE / 10U,
					MINIMUM_SHARE_PERMILLE % 10U);
				return (1);
			}
		}
		if (distinct < 5U)
			return (1);
	}
	return (0);
}

/* "Unique geography, elevation, vegetation": no two biomes may share the same
 * height profile, block palette and tree set. */
int TerrainBiomeValidator::validate_distinct_definitions(
	const voxel_generation_config &config)
{
	for (uint32_t first = 0U; first < VOXEL_BIOME_DEFAULT_COUNT; ++first)
		for (uint32_t second = first + 1U; second < VOXEL_BIOME_DEFAULT_COUNT;
			++second)
		{
			const voxel_biome_definition &a = config.biomes[first];
			const voxel_biome_definition &b = config.biomes[second];
			const bool same_profile = a.profile.surface_height
				== b.profile.surface_height
				&& a.profile.height_variation == b.profile.height_variation;
			const bool same_palette = a.surface_block_id == b.surface_block_id
				&& a.subsurface_block_id == b.subsurface_block_id
				&& a.deep_block_id == b.deep_block_id;
			const bool same_trees = a.tree_template_count
					== b.tree_template_count
				&& std::memcmp(a.tree_template_indices,
					b.tree_template_indices,
					sizeof(uint32_t) * a.tree_template_count) == 0
				&& a.tree_chance_percent == b.tree_chance_percent;

			if (same_palette && (same_profile || same_trees))
			{
				std::fprintf(stderr, "biomes: %s and %s are not distinct "
					"(profile=%d palette=%d trees=%d)\n", BIOME_NAMES[first],
					BIOME_NAMES[second], same_profile, same_palette,
					same_trees);
				return (1);
			}
		}
	/* Elevation: the surface heights must actually spread out. */
	int32_t lowest = config.biomes[0].profile.surface_height;
	int32_t highest = lowest;

	for (uint32_t biome = 1U; biome < VOXEL_BIOME_DEFAULT_COUNT; ++biome)
	{
		if (config.biomes[biome].profile.surface_height < lowest)
			lowest = config.biomes[biome].profile.surface_height;
		if (config.biomes[biome].profile.surface_height > highest)
			highest = config.biomes[biome].profile.surface_height;
	}
	if (highest - lowest < 30)
	{
		std::fprintf(stderr, "biomes: elevation range %d..%d is too flat\n",
			lowest, highest);
		return (1);
	}
	return (0);
}

/* Players spawn at the origin: it must be ordinary temperate land for every
 * seed, never open sea, snow, desert or mountains. */
int TerrainBiomeValidator::validate_spawn(
	const voxel_generation_config &config)
{
	char seed[32];

	for (uint32_t seed_index = 0U; seed_index < 24U; ++seed_index)
	{
		std::snprintf(seed, sizeof(seed), "spawn-seed-%u", seed_index);
		for (int32_t z = -200; z <= 200; z += 25)
			for (int32_t x = -200; x <= 200; x += 25)
			{
				const uint32_t biome = voxel_get_biome_index(config, x, z,
						seed);

				if (biome != VOXEL_BIOME_PLAINS && biome != VOXEL_BIOME_HILLS)
				{
					std::fprintf(stderr, "biomes: seed=%s spawn area (%d,%d) "
						"is %s, not plains or hills\n", seed, x, z,
						BIOME_NAMES[biome]);
					return (1);
				}
			}
	}
	return (0);
}

/* The island biome has to produce open sea with land standing in it. */
int TerrainBiomeValidator::validate_island_has_sea(
	const voxel_generation_config &config)
{
	const char *seed = "integration-seed";

	/* Walk outwards from the origin for the centre of a uniform island area. */
	for (int32_t radius = 0; radius < 1200; radius += 4)
		for (int32_t z = -radius; z <= radius; z += 4)
			for (int32_t x = -radius; x <= radius; x += 4)
			{
				bool uniform = true;

				if (x != -radius && x != radius && z != -radius
					&& z != radius)
					continue ;
				for (int32_t dz = -6; dz <= 6 && uniform; dz += 3)
					for (int32_t dx = -6; dx <= 6 && uniform; dx += 3)
						if (voxel_get_biome_index(config, (x + dx) * 16,
								(z + dz) * 16, seed) != VOXEL_BIOME_ISLAND)
							uniform = false;
				if (!uniform)
					continue ;
				uint32_t water_columns = 0U;
				uint32_t land_columns = 0U;

				for (int32_t chunk_z = -3; chunk_z <= 3; ++chunk_z)
					for (int32_t chunk_x = -3; chunk_x <= 3; ++chunk_x)
					{
						game_voxel_chunk chunk;

						if (chunk.initialize() != FT_ERR_SUCCESS)
							return (1);
						if (voxel_generate_chunk(chunk,
								(x + chunk_x) * 16, (z + chunk_z) * 16, seed,
								config) != FT_ERR_SUCCESS)
						{
							(void)chunk.destroy();
							return (1);
						}
						for (int32_t local_z = 0; local_z < 16; local_z += 2)
							for (int32_t local_x = 0; local_x < 16;
								local_x += 2)
							{
								uint32_t top = GAME_VOXEL_AIR_BLOCK;

								for (int32_t y = GAME_VOXEL_CHUNK_HEIGHT - 1;
									y > 0; --y)
								{
									uint32_t block = GAME_VOXEL_AIR_BLOCK;

									if (chunk.read_block(local_x, y, local_z,
											&block) != FT_ERR_SUCCESS)
										break ;
									if (block != GAME_VOXEL_AIR_BLOCK)
									{
										top = block;
										break ;
									}
								}
								if (top == VOXEL_GENERATOR_WATER_BLOCK)
									water_columns += 1U;
								else if (top != GAME_VOXEL_AIR_BLOCK)
									land_columns += 1U;
							}
						(void)chunk.destroy();
					}
				if (water_columns < 400U || land_columns < 40U)
				{
					std::fprintf(stderr, "biomes: island area has water=%u "
						"land=%u columns; expected open sea with islands\n",
						water_columns, land_columns);
					return (1);
				}
				return (0);
			}
	std::fprintf(stderr, "biomes: no island area found\n");
	return (1);
}

/* Trees, plants and the like do not count towards the ground height. */
static bool biome_validator_is_vegetation(uint32_t block_id)
{
	return ((block_id >= 4U && block_id <= 7U)
		|| (block_id >= 32U && block_id <= 35U)
		|| (block_id >= 38U && block_id <= 47U));
}

/* "Biomes should transition smoothly": walk long lines across the world and
 * look at the ground height of neighbouring columns. No cliff may stand where
 * one biome meets another, and steep steps must be rare everywhere. The only
 * deliberate risers are the canyon's mesa terraces, which stay below the cap. */
int TerrainBiomeValidator::validate_smooth_transitions(
	const voxel_generation_config &config)
{
	static const int32_t BORDER_STEP_LIMIT = 4;
	static const int32_t ANY_STEP_LIMIT = 14;
	static const int32_t LINE_CHUNKS = 500;
	const char *seed = "integration-seed";
	uint32_t border_crossings = 0U;
	std::vector<uint32_t> blocks;

	try
	{
		blocks.resize(static_cast<std::size_t>(GAME_VOXEL_CHUNK_WIDTH)
			* GAME_VOXEL_CHUNK_DEPTH * GAME_VOXEL_CHUNK_HEIGHT);
	}
	catch (const std::bad_alloc &)
	{
		return (1);
	}
	for (int32_t line = -3; line <= 3; ++line)
	{
		const int32_t world_z = line * 1700 + 3;
		const int32_t chunk_z = (world_z >= 0)
			? world_z / GAME_VOXEL_CHUNK_DEPTH
			: -((-world_z + GAME_VOXEL_CHUNK_DEPTH - 1)
				/ GAME_VOXEL_CHUNK_DEPTH);
		const int32_t local_z = world_z - chunk_z * GAME_VOXEL_CHUNK_DEPTH;
		int32_t previous_height = -1;
		uint32_t previous_biome = 0U;

		for (int32_t chunk_x = -LINE_CHUNKS / 2; chunk_x < LINE_CHUNKS / 2;
			++chunk_x)
		{
			game_voxel_chunk chunk;

			if (chunk.initialize() != FT_ERR_SUCCESS)
				return (1);
			/* Natural terrain only: a cave mouth is a hole in the surface on
			 * purpose and must not count as a cliff. */
			if (voxel_generate_chunk_with_stage_mask(chunk,
					chunk_x * GAME_VOXEL_CHUNK_WIDTH,
					chunk_z * GAME_VOXEL_CHUNK_DEPTH, seed, config,
					VOXEL_STAGE_BASE_TERRAIN) != FT_ERR_SUCCESS
				|| chunk.copy_blocks(blocks.data(),
					static_cast<uint32_t>(blocks.size())) != FT_ERR_SUCCESS)
			{
				(void)chunk.destroy();
				return (1);
			}
			(void)chunk.destroy();
			for (int32_t local_x = 0; local_x < GAME_VOXEL_CHUNK_WIDTH;
				++local_x)
			{
				int32_t height = 0;
				const int32_t world_x = chunk_x * GAME_VOXEL_CHUNK_WIDTH
					+ local_x;
				const uint32_t biome = voxel_get_biome_index(config, world_x,
						world_z, seed);

				for (int32_t y = GAME_VOXEL_CHUNK_HEIGHT - 1; y > 0; --y)
				{
					const uint32_t block = blocks[(static_cast<std::size_t>(
							local_z) * GAME_VOXEL_CHUNK_HEIGHT
							+ static_cast<std::size_t>(y))
						* GAME_VOXEL_CHUNK_WIDTH
						+ static_cast<std::size_t>(local_x)];

					if (block != GAME_VOXEL_AIR_BLOCK
						&& !biome_validator_is_vegetation(block))
					{
						height = y;
						break ;
					}
				}
				if (previous_height >= 0)
				{
					const int32_t step = height > previous_height
						? height - previous_height : previous_height - height;

					if (step > ANY_STEP_LIMIT || (biome != previous_biome
							&& step > BORDER_STEP_LIMIT))
					{
						std::fprintf(stderr, "biomes: cliff of %d blocks at "
							"x=%d z=%d between %s and %s\n", step, world_x,
							world_z, BIOME_NAMES[previous_biome % 10U],
							BIOME_NAMES[biome % 10U]);
						return (1);
					}
					if (biome != previous_biome)
						border_crossings += 1U;
				}
				previous_height = height;
				previous_biome = biome;
			}
		}
	}
	if (border_crossings < 100U)
	{
		std::fprintf(stderr, "biomes: only %u biome borders were checked\n",
			border_crossings);
		return (1);
	}
	return (0);
}

/* The ground type of one column: 0 = nothing, 1 = land, 2 = water. */
static uint8_t biome_validator_column_kind(const std::vector<uint32_t> &blocks,
	int32_t local_x, int32_t local_z)
{
	for (int32_t y = GAME_VOXEL_CHUNK_HEIGHT - 1; y > 0; --y)
	{
		const uint32_t block = blocks[(static_cast<std::size_t>(local_z)
				* GAME_VOXEL_CHUNK_HEIGHT + static_cast<std::size_t>(y))
			* GAME_VOXEL_CHUNK_WIDTH + static_cast<std::size_t>(local_x)];

		if (block == GAME_VOXEL_AIR_BLOCK || biome_validator_is_vegetation(block))
			continue ;
		if (block == VOXEL_GENERATOR_WATER_BLOCK
			|| block == VOXEL_GENERATOR_ICE_BLOCK)
			return (2U);
		return (1U);
	}
	return (0U);
}

/* Players spawn near the origin, so it must be dry land for every seed. */
int TerrainBiomeValidator::validate_dry_spawn(
	const voxel_generation_config &config)
{
	std::vector<uint32_t> blocks;
	char seed[32];

	try
	{
		blocks.resize(static_cast<std::size_t>(GAME_VOXEL_CHUNK_WIDTH)
			* GAME_VOXEL_CHUNK_DEPTH * GAME_VOXEL_CHUNK_HEIGHT);
	}
	catch (const std::bad_alloc &)
	{
		return (1);
	}
	for (uint32_t seed_index = 0U; seed_index < 12U; ++seed_index)
	{
		std::snprintf(seed, sizeof(seed), "dry-spawn-seed-%u", seed_index);
		for (int32_t chunk_z = -4; chunk_z < 4; ++chunk_z)
			for (int32_t chunk_x = -4; chunk_x < 4; ++chunk_x)
			{
				game_voxel_chunk chunk;

				if (chunk.initialize() != FT_ERR_SUCCESS)
					return (1);
				if (voxel_generate_chunk(chunk, chunk_x * 16, chunk_z * 16,
						seed, config) != FT_ERR_SUCCESS
					|| chunk.copy_blocks(blocks.data(),
						static_cast<uint32_t>(blocks.size())) != FT_ERR_SUCCESS)
				{
					(void)chunk.destroy();
					return (1);
				}
				(void)chunk.destroy();
				for (int32_t local_z = 0; local_z < 16; ++local_z)
					for (int32_t local_x = 0; local_x < 16; ++local_x)
					{
						const int32_t world_x = chunk_x * 16 + local_x;
						const int32_t world_z = chunk_z * 16 + local_z;

						if (world_x * world_x + world_z * world_z > 44 * 44)
							continue ;
						if (biome_validator_column_kind(blocks, local_x,
								local_z) != 1U)
						{
							std::fprintf(stderr, "biomes: seed=%s has water at "
								"(%d,%d), next to spawn\n", seed, world_x,
								world_z);
							return (1);
						}
					}
			}
	}
	return (0);
}

/* "Lakes and rivers meandering across the world": in a window of the world,
 * find the connected bodies of water and require both long, thin, river-like
 * ones and compact, lake-like ones. */
int TerrainBiomeValidator::validate_rivers_and_lakes(
	const voxel_generation_config &config)
{
	static const int32_t WINDOW_CHUNKS = 60;
	static const int32_t CELLS = WINDOW_CHUNKS * GAME_VOXEL_CHUNK_WIDTH / 2;
	const char *seed = "integration-seed";
	std::vector<uint32_t> blocks;
	std::vector<uint8_t> water;
	std::vector<int32_t> label;
	std::vector<int32_t> stack;
	uint32_t river_like = 0U;
	uint32_t lake_like = 0U;
	int32_t next_label = 0;

	try
	{
		blocks.resize(static_cast<std::size_t>(GAME_VOXEL_CHUNK_WIDTH)
			* GAME_VOXEL_CHUNK_DEPTH * GAME_VOXEL_CHUNK_HEIGHT);
		water.assign(static_cast<std::size_t>(CELLS) * CELLS, 0U);
		label.assign(static_cast<std::size_t>(CELLS) * CELLS, -1);
	}
	catch (const std::bad_alloc &)
	{
		return (1);
	}
	for (int32_t chunk_z = 0; chunk_z < WINDOW_CHUNKS; ++chunk_z)
		for (int32_t chunk_x = 0; chunk_x < WINDOW_CHUNKS; ++chunk_x)
		{
			game_voxel_chunk chunk;

			if (chunk.initialize() != FT_ERR_SUCCESS)
				return (1);
			if (voxel_generate_chunk(chunk, (chunk_x - WINDOW_CHUNKS / 2) * 16,
					(chunk_z - WINDOW_CHUNKS / 2) * 16, seed, config)
					!= FT_ERR_SUCCESS
				|| chunk.copy_blocks(blocks.data(),
					static_cast<uint32_t>(blocks.size())) != FT_ERR_SUCCESS)
			{
				(void)chunk.destroy();
				return (1);
			}
			(void)chunk.destroy();
			for (int32_t local_z = 0; local_z < 16; local_z += 2)
				for (int32_t local_x = 0; local_x < 16; local_x += 2)
				{
					const std::size_t cell = static_cast<std::size_t>(
							chunk_z * 8 + local_z / 2) * CELLS
						+ static_cast<std::size_t>(chunk_x * 8 + local_x / 2);

					water[cell] = (biome_validator_column_kind(blocks, local_x,
							local_z) == 2U) ? 1U : 0U;
				}
		}
	for (int32_t start = 0; start < CELLS * CELLS; ++start)
	{
		int32_t min_x = CELLS;
		int32_t max_x = 0;
		int32_t min_z = CELLS;
		int32_t max_z = 0;
		int32_t area = 0;

		if (water[static_cast<std::size_t>(start)] == 0U
			|| label[static_cast<std::size_t>(start)] >= 0)
			continue ;
		stack.clear();
		stack.push_back(start);
		label[static_cast<std::size_t>(start)] = next_label;
		while (!stack.empty())
		{
			const int32_t cell = stack.back();
			const int32_t cell_x = cell % CELLS;
			const int32_t cell_z = cell / CELLS;
			const int32_t neighbours[4][2] = {{cell_x - 1, cell_z},
				{cell_x + 1, cell_z}, {cell_x, cell_z - 1},
				{cell_x, cell_z + 1}};

			stack.pop_back();
			area += 1;
			min_x = std::min(min_x, cell_x);
			max_x = std::max(max_x, cell_x);
			min_z = std::min(min_z, cell_z);
			max_z = std::max(max_z, cell_z);
			for (const auto &next : neighbours)
			{
				if (next[0] < 0 || next[0] >= CELLS || next[1] < 0
					|| next[1] >= CELLS)
					continue ;
				const std::size_t next_cell = static_cast<std::size_t>(
						next[1]) * CELLS + static_cast<std::size_t>(next[0]);

				if (water[next_cell] != 0U && label[next_cell] < 0)
				{
					label[next_cell] = next_label;
					stack.push_back(static_cast<int32_t>(next_cell));
				}
			}
		}
		next_label += 1;
		/* Cells are two blocks wide. A river is long and thin, a lake is a
		 * compact blob. */
		{
			const int32_t length = std::max(max_x - min_x, max_z - min_z) + 1;
			const int32_t box_area = (max_x - min_x + 1) * (max_z - min_z + 1);

			if (length >= 90 && area * 100 < box_area * 30)
				river_like += 1U;
			else if (area >= 150 && length <= 90
				&& area * 100 >= box_area * 40)
				lake_like += 1U;
		}
	}
	if (river_like == 0U || lake_like == 0U)
	{
		std::fprintf(stderr, "biomes: found %u river-like and %u lake-like "
			"water bodies; expected at least one of each\n", river_like,
			lake_like);
		return (1);
	}
	return (0);
}

/* "Each tree should be generated with varying parameters like shape, height,
 * width and leaf density": in a sequoia forest, trees must differ in height,
 * trunk girth and crown width, and the forest must hold both short and very
 * tall trees. */
int TerrainBiomeValidator::validate_tree_variety(
	const voxel_generation_config &config)
{
	static const uint32_t PINE_LOG = VOXEL_GENERATOR_PINE_LOG_BLOCK;
	static const uint32_t PINE_LEAVES = VOXEL_GENERATOR_PINE_LEAVES_BLOCK;
	const char *seed = "integration-seed";
	std::vector<uint32_t> blocks;
	bool heights_seen[64] = {};
	bool crowns_seen[16] = {};
	uint32_t distinct_heights = 0U;
	uint32_t distinct_crowns = 0U;
	uint32_t thick_trunks = 0U;
	uint32_t thin_trunks = 0U;
	int32_t shortest = 1000;
	int32_t tallest = 0;
	int32_t forest_x = 0;
	int32_t forest_z = 0;
	bool found = false;

	for (int32_t radius = 0; radius < 1200 && !found; radius += 4)
		for (int32_t z = -radius; z <= radius && !found; z += 4)
			for (int32_t x = -radius; x <= radius && !found; x += 4)
			{
				bool uniform = true;

				if (x != -radius && x != radius && z != -radius && z != radius)
					continue ;
				for (int32_t dz = -3; dz <= 3 && uniform; dz += 3)
					for (int32_t dx = -3; dx <= 3 && uniform; dx += 3)
						if (voxel_get_biome_index(config, (x + dx) * 16,
								(z + dz) * 16, seed) != VOXEL_BIOME_SEQUOIA_FOREST)
							uniform = false;
				if (uniform)
				{
					found = true;
					forest_x = x;
					forest_z = z;
				}
			}
	if (!found)
	{
		std::fprintf(stderr, "biomes: no sequoia forest area found\n");
		return (1);
	}
	try
	{
		blocks.resize(static_cast<std::size_t>(GAME_VOXEL_CHUNK_WIDTH)
			* GAME_VOXEL_CHUNK_DEPTH * GAME_VOXEL_CHUNK_HEIGHT);
	}
	catch (const std::bad_alloc &)
	{
		return (1);
	}
	for (int32_t chunk_z = -3; chunk_z <= 3; ++chunk_z)
		for (int32_t chunk_x = -3; chunk_x <= 3; ++chunk_x)
		{
			game_voxel_chunk chunk;

			if (chunk.initialize() != FT_ERR_SUCCESS)
				return (1);
			if (voxel_generate_chunk(chunk, (forest_x + chunk_x) * 16,
					(forest_z + chunk_z) * 16, seed, config) != FT_ERR_SUCCESS
				|| chunk.copy_blocks(blocks.data(),
					static_cast<uint32_t>(blocks.size())) != FT_ERR_SUCCESS)
			{
				(void)chunk.destroy();
				return (1);
			}
			(void)chunk.destroy();
			for (int32_t local_z = 1; local_z < 15; ++local_z)
				for (int32_t local_x = 1; local_x < 15; ++local_x)
				{
					int32_t log_count = 0;
					int32_t lowest_log = 1000;
					int32_t crown_width = 0;

					for (int32_t y = 0; y < GAME_VOXEL_CHUNK_HEIGHT; ++y)
					{
						const std::size_t index = (static_cast<std::size_t>(
								local_z) * GAME_VOXEL_CHUNK_HEIGHT
								+ static_cast<std::size_t>(y))
							* GAME_VOXEL_CHUNK_WIDTH
							+ static_cast<std::size_t>(local_x);

						if (blocks[index] == PINE_LOG)
						{
							log_count += 1;
							lowest_log = std::min(lowest_log, y);
						}
					}
					/* A trunk column is a vertical run of logs, 8 or more. */
					if (log_count < 8)
						continue ;
					/* Crown width: leaves in the row 2/3 up the trunk. */
					{
						const int32_t row = lowest_log + log_count * 2 / 3;

						for (int32_t offset = -6; offset <= 6; ++offset)
						{
							const int32_t other = local_x + offset;

							if (other < 0 || other >= GAME_VOXEL_CHUNK_WIDTH)
								continue ;
							if (blocks[(static_cast<std::size_t>(local_z)
									* GAME_VOXEL_CHUNK_HEIGHT
									+ static_cast<std::size_t>(row))
								* GAME_VOXEL_CHUNK_WIDTH
								+ static_cast<std::size_t>(other)] == PINE_LEAVES)
								crown_width += 1;
						}
					}
					if (log_count < 64 && !heights_seen[log_count])
					{
						heights_seen[log_count] = true;
						distinct_heights += 1U;
					}
					if (crown_width >= 0 && crown_width < 16
						&& !crowns_seen[crown_width])
					{
						crowns_seen[crown_width] = true;
						distinct_crowns += 1U;
					}
					shortest = std::min(shortest, log_count);
					tallest = std::max(tallest, log_count);
					/* Thick trunks: a log directly beside another at the base. */
					{
						const std::size_t base = (static_cast<std::size_t>(
								local_z) * GAME_VOXEL_CHUNK_HEIGHT
								+ static_cast<std::size_t>(lowest_log))
							* GAME_VOXEL_CHUNK_WIDTH;

						if (blocks[base + static_cast<std::size_t>(local_x + 1)]
								== PINE_LOG
							|| blocks[base + static_cast<std::size_t>(local_x - 1)]
								== PINE_LOG)
							thick_trunks += 1U;
						else
							thin_trunks += 1U;
					}
				}
		}
	if (distinct_heights < 6U || distinct_crowns < 3U || tallest < 24
		|| shortest > 22 || thick_trunks == 0U || thin_trunks == 0U)
	{
		std::fprintf(stderr, "biomes: trees are too alike: %u heights, %u crown "
			"widths, height range %d..%d, %u thick and %u thin trunk columns\n",
			distinct_heights, distinct_crowns, shortest, tallest, thick_trunks,
			thin_trunks);
		return (1);
	}
	return (0);
}

int TerrainBiomeValidator::validate() const
{
	voxel_generation_config config;

	if (voxel_default_generation_config(config) != FT_ERR_SUCCESS)
		return (1);
	if (config.biome_count != VOXEL_BIOME_DEFAULT_COUNT
		|| validate_distribution(config) != 0
		|| validate_distinct_definitions(config) != 0
		|| validate_spawn(config) != 0
		|| validate_island_has_sea(config) != 0
		|| validate_smooth_transitions(config) != 0
		|| validate_dry_spawn(config) != 0
		|| validate_rivers_and_lakes(config) != 0
		|| validate_tree_variety(config) != 0)
		return (1);
	std::printf("biomes: ok count=%u each>=%u.%u%% of the world, distinct "
		"definitions, temperate spawn, island sea, cliff-free borders, dry spawn, rivers and lakes, varied trees\n", config.biome_count,
		MINIMUM_SHARE_PERMILLE / 10U, MINIMUM_SHARE_PERMILLE % 10U);
	return (0);
}
