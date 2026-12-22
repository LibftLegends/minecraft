#include "VillageGenerator.hpp"
#include "../coordinates/WorldCoordinates.hpp"
#include <algorithm>
#include <cmath>
#include <new>

namespace
{
	static const int32_t CHUNK_SIZE = 16;
	static const int32_t ROAD_LOW = 7;
	static const int32_t ROAD_HIGH = 8;
	/* How steep the ground under a building may be, in blocks. */
	static const int32_t MAXIMUM_SLOPE = 4;
	static const int32_t CLEAR_HEIGHT = 10;

	static uint64_t mix64(uint64_t value) noexcept
	{
		value += 0x9E3779B97F4A7C15ULL;
		value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
		value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
		return (value ^ (value >> 31U));
	}

	static uint64_t mix_pair(uint64_t seed, int32_t first, int32_t second) noexcept
	{
		return (mix64(seed ^ mix64(static_cast<uint64_t>(
			static_cast<int64_t>(first)) * 0x632BE59BD9B4E019ULL
			^ mix64(static_cast<uint64_t>(static_cast<int64_t>(second))
				+ 0x2545F4914F6CDD1DULL))));
	}

	static int32_t floor_div(int32_t value, int32_t divisor) noexcept
	{
		return (WorldCoordinates::floor_divide(value, divisor));
	}

	/* Everything a theme changes about how a village looks. */
	struct Theme
	{
		uint32_t top;
		uint32_t fill;
		uint32_t wall;
		uint32_t post;
		uint32_t roof;
		uint32_t floor;
		uint32_t road;
	};

	static Theme theme_for_ground(uint32_t ground_block, uint64_t hash) noexcept
	{
		Theme theme;

		theme.top = VOXEL_GENERATOR_GRASS_BLOCK;
		theme.fill = VOXEL_GENERATOR_DIRT_BLOCK;
		theme.wall = VOXEL_GENERATOR_OAK_PLANKS_BLOCK;
		theme.post = VOXEL_GENERATOR_OAK_LOG_BLOCK;
		theme.roof = (hash & 4U) != 0U ? VOXEL_GENERATOR_COBBLESTONE_BLOCK
			: VOXEL_GENERATOR_OAK_PLANKS_BLOCK;
		theme.floor = VOXEL_GENERATOR_OAK_PLANKS_BLOCK;
		theme.road = VOXEL_GENERATOR_DIRT_PATH_BLOCK;
		if (ground_block == VOXEL_GENERATOR_SAND_BLOCK
			|| ground_block == VOXEL_GENERATOR_RED_SAND_BLOCK
			|| ground_block == VOXEL_GENERATOR_WET_SAND_BLOCK
			|| ground_block == VOXEL_GENERATOR_SALT_BLOCK)
		{
			theme.top = VOXEL_GENERATOR_SAND_BLOCK;
			theme.fill = VOXEL_GENERATOR_SANDSTONE_BLOCK;
			theme.wall = VOXEL_GENERATOR_SANDSTONE_BLOCK;
			theme.roof = VOXEL_GENERATOR_SANDSTONE_BLOCK;
			theme.floor = VOXEL_GENERATOR_SANDSTONE_BLOCK;
			theme.road = VOXEL_GENERATOR_SANDSTONE_BLOCK;
		}
		else if (ground_block == VOXEL_GENERATOR_SNOW_BLOCK
			|| ground_block == VOXEL_GENERATOR_PACKED_SNOW_BLOCK
			|| ground_block == VOXEL_GENERATOR_PERMAFROST_BLOCK)
		{
			theme.top = VOXEL_GENERATOR_SNOW_BLOCK;
			theme.post = VOXEL_GENERATOR_PINE_LOG_BLOCK;
			theme.roof = VOXEL_GENERATOR_PACKED_SNOW_BLOCK;
		}
		else if (ground_block != VOXEL_GENERATOR_GRASS_BLOCK
			&& ground_block != VOXEL_GENERATOR_PODZOL_BLOCK)
			theme.top = VOXEL_GENERATOR_DIRT_BLOCK;
		return (theme);
	}

	/* A chunk with bounds-checked writes that remembers the first failure. */
	struct Builder
	{
		game_voxel_chunk &chunk;
		int32_t error;

		explicit Builder(game_voxel_chunk &target) : chunk(target),
			error(FT_ERR_SUCCESS)
		{
		}

		static bool inside(int32_t x, int32_t y, int32_t z)
		{
			return (x >= 0 && x < CHUNK_SIZE && z >= 0 && z < CHUNK_SIZE
				&& y >= 1 && y < GAME_VOXEL_CHUNK_HEIGHT - 1);
		}

		uint32_t get(int32_t x, int32_t y, int32_t z)
		{
			uint32_t block_id = GAME_VOXEL_AIR_BLOCK;

			if (!inside(x, y, z))
				return (GAME_VOXEL_AIR_BLOCK);
			if (this->chunk.read_block(x, y, z, &block_id) != FT_ERR_SUCCESS)
			{
				if (this->error == FT_ERR_SUCCESS)
					this->error = FT_ERR_INVALID_STATE;
				return (GAME_VOXEL_AIR_BLOCK);
			}
			return (block_id);
		}

		void set(int32_t x, int32_t y, int32_t z, uint32_t block_id)
		{
			int32_t result;

			if (!inside(x, y, z) || this->error != FT_ERR_SUCCESS)
				return ;
			result = this->chunk.write_generated_block(x, y, z, block_id);
			if (result != FT_ERR_SUCCESS)
				this->error = result;
		}

		void fill(int32_t x0, int32_t y0, int32_t z0, int32_t x1, int32_t y1,
			int32_t z1, uint32_t block_id)
		{
			for (int32_t y = y0; y <= y1; ++y)
				for (int32_t z = z0; z <= z1; ++z)
					for (int32_t x = x0; x <= x1; ++x)
						this->set(x, y, z, block_id);
		}
	};

	static bool is_foliage(uint32_t block_id) noexcept
	{
		return (block_id == VOXEL_GENERATOR_OAK_LOG_BLOCK
			|| block_id == VOXEL_GENERATOR_PINE_LOG_BLOCK
			|| block_id == VOXEL_GENERATOR_BIRCH_LOG_BLOCK
			|| block_id == VOXEL_GENERATOR_OAK_LEAVES_BLOCK
			|| block_id == VOXEL_GENERATOR_PINE_LEAVES_BLOCK
			|| block_id == VOXEL_GENERATOR_BIRCH_LEAVES_BLOCK
			|| block_id == VOXEL_GENERATOR_CACTUS_BLOCK
			|| block_id == VOXEL_GENERATOR_MUSHROOM_STEM_BLOCK
			|| voxel_block_is_solid(block_id) == FT_FALSE);
	}

	enum ColumnKind
	{
		COLUMN_NONE = 0,
		COLUMN_GROUND,
		COLUMN_WET
	};

	struct Column
	{
		ColumnKind kind;
		int32_t y;
		uint32_t block;
	};

	/* The natural ground of a column: the first solid block from the top that
	 * is not part of a tree or a plant. Water, lava and ice count as wet. */
	static Column column_ground(Builder &builder, int32_t x, int32_t z)
	{
		Column column = {COLUMN_NONE, 0, GAME_VOXEL_AIR_BLOCK};

		for (int32_t y = GAME_VOXEL_CHUNK_HEIGHT - 2; y >= 1; --y)
		{
			const uint32_t block_id = builder.get(x, y, z);

			if (block_id == GAME_VOXEL_AIR_BLOCK)
				continue ;
			if (voxel_block_is_liquid(block_id) != FT_FALSE
				|| block_id == VOXEL_GENERATOR_ICE_BLOCK
				|| block_id == VOXEL_GENERATOR_PACKED_ICE_BLOCK)
			{
				column.kind = COLUMN_WET;
				column.y = y;
				column.block = block_id;
				return (column);
			}
			if (is_foliage(block_id))
				continue ;
			column.kind = COLUMN_GROUND;
			column.y = y;
			column.block = block_id;
			return (column);
		}
		return (column);
	}

	/* The ground level of a rectangle: its average height, or -1 when part of
	 * it is wet or missing or the slope is too steep to build on. */
	static int32_t site_level(Builder &builder, int32_t x0, int32_t z0,
		int32_t x1, int32_t z1, uint32_t *ground_block_out)
	{
		int32_t lowest = GAME_VOXEL_CHUNK_HEIGHT;
		int32_t highest = 0;
		int32_t total = 0;
		int32_t count = 0;

		x0 = std::max(0, x0);
		z0 = std::max(0, z0);
		x1 = std::min(CHUNK_SIZE - 1, x1);
		z1 = std::min(CHUNK_SIZE - 1, z1);
		for (int32_t z = z0; z <= z1; ++z)
		{
			for (int32_t x = x0; x <= x1; ++x)
			{
				const Column column = column_ground(builder, x, z);

				if (column.kind != COLUMN_GROUND)
					return (-1);
				lowest = std::min(lowest, column.y);
				highest = std::max(highest, column.y);
				total += column.y;
				count += 1;
				if (ground_block_out != nullptr && x == (x0 + x1) / 2
					&& z == (z0 + z1) / 2)
					*ground_block_out = column.block;
			}
		}
		if (count == 0 || highest - lowest > MAXIMUM_SLOPE
			|| highest + CLEAR_HEIGHT >= GAME_VOXEL_CHUNK_HEIGHT - 2)
			return (-1);
		return ((total + count / 2) / count);
	}

	/* Cuts or fills every column of the rectangle to the level, puts the
	 * surface block on top and clears the air above (trees included). */
	static void level_site(Builder &builder, int32_t x0, int32_t z0, int32_t x1,
		int32_t z1, int32_t level, const Theme &theme)
	{
		for (int32_t z = std::max(0, z0); z <= std::min(CHUNK_SIZE - 1, z1); ++z)
		{
			for (int32_t x = std::max(0, x0); x <= std::min(CHUNK_SIZE - 1, x1); ++x)
			{
				const Column column = column_ground(builder, x, z);

				for (int32_t y = column.y + 1; y < level; ++y)
					builder.set(x, y, z, theme.fill);
				builder.set(x, level, z, theme.top);
				for (int32_t y = level + 1; y <= level + CLEAR_HEIGHT; ++y)
				{
					if (builder.get(x, y, z) != GAME_VOXEL_AIR_BLOCK)
						builder.set(x, y, z, GAME_VOXEL_AIR_BLOCK);
				}
				if (column.y > level + CLEAR_HEIGHT)
					for (int32_t y = level + CLEAR_HEIGHT + 1; y <= column.y; ++y)
						builder.set(x, y, z, GAME_VOXEL_AIR_BLOCK);
			}
		}
	}

	struct DoorCells
	{
		int32_t x;
		int32_t z;
		int32_t front_x;
		int32_t front_z;
		int32_t inside_x;
		int32_t inside_z;
	};

	static DoorCells door_cells(const VillagePlot &plot)
	{
		DoorCells cells = {0, 0, 0, 0, 0, 0};
		const int32_t x1 = plot.x0 + plot.width - 1;
		const int32_t z1 = plot.z0 + plot.depth - 1;
		const int32_t xc = (plot.x0 + x1) / 2;
		const int32_t zc = (plot.z0 + z1) / 2;

		if (plot.door == 'N')
			cells = {xc, plot.z0, xc, plot.z0 - 1, xc, plot.z0 + 1};
		else if (plot.door == 'S')
			cells = {xc, z1, xc, z1 + 1, xc, z1 - 1};
		else if (plot.door == 'W')
			cells = {plot.x0, zc, plot.x0 - 1, zc, plot.x0 + 1, zc};
		else if (plot.door == 'E')
			cells = {x1, zc, x1 + 1, zc, x1 - 1, zc};
		return (cells);
	}

	static void build_roof(Builder &builder, int32_t x0, int32_t z0, int32_t x1,
		int32_t z1, int32_t y, uint32_t block_id)
	{
		while (x0 <= x1 && z0 <= z1)
		{
			builder.fill(x0, y, z0, x1, y, z1, block_id);
			x0 += 1;
			z0 += 1;
			x1 -= 1;
			z1 -= 1;
			y += 1;
		}
	}

	static void build_house(Builder &builder, const VillagePlot &plot,
		int32_t level, const Theme &theme, uint64_t hash)
	{
		const int32_t x0 = plot.x0;
		const int32_t z0 = plot.z0;
		const int32_t x1 = plot.x0 + plot.width - 1;
		const int32_t z1 = plot.z0 + plot.depth - 1;
		const bool large = plot.kind == VillagePlotKind::LARGE_HOUSE;
		const bool library = plot.kind == VillagePlotKind::LIBRARY;
		const int32_t wall_height = large ? 4 : 3;
		const DoorCells door = door_cells(plot);
		const int32_t xc = (x0 + x1) / 2;
		const int32_t zc = (z0 + z1) / 2;

		builder.fill(x0, level, z0, x1, level, z1, theme.floor);
		for (int32_t x = x0; x <= x1; ++x)
		{
			builder.set(x, level, z0, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
			builder.set(x, level, z1, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		}
		for (int32_t z = z0; z <= z1; ++z)
		{
			builder.set(x0, level, z, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
			builder.set(x1, level, z, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		}
		for (int32_t y = level + 1; y <= level + wall_height; ++y)
		{
			for (int32_t x = x0; x <= x1; ++x)
			{
				builder.set(x, y, z0, theme.wall);
				builder.set(x, y, z1, theme.wall);
			}
			for (int32_t z = z0; z <= z1; ++z)
			{
				builder.set(x0, y, z, theme.wall);
				builder.set(x1, y, z, theme.wall);
			}
			/* A log post in every corner. */
			builder.set(x0, y, z0, theme.post);
			builder.set(x1, y, z0, theme.post);
			builder.set(x0, y, z1, theme.post);
			builder.set(x1, y, z1, theme.post);
			builder.fill(x0 + 1, y, z0 + 1, x1 - 1, y, z1 - 1,
				GAME_VOXEL_AIR_BLOCK);
		}
		/* Windows in the middle of the walls without the door. */
		if (plot.door != 'N')
			builder.set(xc, level + 2, z0, VOXEL_GENERATOR_GLASS_BLOCK);
		if (plot.door != 'S')
			builder.set(xc, level + 2, z1, VOXEL_GENERATOR_GLASS_BLOCK);
		if (plot.door != 'W')
			builder.set(x0, level + 2, zc, VOXEL_GENERATOR_GLASS_BLOCK);
		if (plot.door != 'E')
			builder.set(x1, level + 2, zc, VOXEL_GENERATOR_GLASS_BLOCK);
		/* The doorway: two blocks of air, and a path to the road. */
		if (plot.door != 0)
		{
			builder.set(door.x, level + 1, door.z, GAME_VOXEL_AIR_BLOCK);
			builder.set(door.x, level + 2, door.z, GAME_VOXEL_AIR_BLOCK);
			builder.set(door.front_x, level, door.front_z, theme.road);
		}
		build_roof(builder, x0, z0, x1, z1, level + wall_height + 1,
			(hash & 8U) != 0U && theme.roof == VOXEL_GENERATOR_OAK_PLANKS_BLOCK
				? VOXEL_GENERATOR_HAY_BALE_BLOCK : theme.roof);
		/* Furnishings. */
		if (library)
		{
			for (int32_t z = z0 + 1; z <= z1 - 1; ++z)
				for (int32_t x = x0 + 1; x <= x1 - 1; ++x)
				{
					const bool ring = x == x0 + 1 || x == x1 - 1
						|| z == z0 + 1 || z == z1 - 1;
					const bool lane = x == door.inside_x && z == door.inside_z;

					if (ring && !lane)
					{
						builder.set(x, level + 1, z, VOXEL_GENERATOR_BOOKSHELF_BLOCK);
						builder.set(x, level + 2, z, VOXEL_GENERATOR_BOOKSHELF_BLOCK);
					}
				}
			builder.set(xc, level + 1, zc, VOXEL_GENERATOR_WORKBENCH_BLOCK);
		}
		else
		{
			builder.set(x0 + 1, level + 1, z0 + 1, VOXEL_GENERATOR_WORKBENCH_BLOCK);
			builder.set(x1 - 1, level + 1, z1 - 1, VOXEL_GENERATOR_TORCH_BLOCK);
			if ((hash & 1U) != 0U || large)
				builder.set(x1 - 1, level + 1, z0 + 1, VOXEL_GENERATOR_FURNACE_BLOCK);
			else
				builder.set(x0 + 1, level + 1, z1 - 1, VOXEL_GENERATOR_BOOKSHELF_BLOCK);
		}
		if (library)
			builder.set(x1 - 1, level + 3, z1 - 1, VOXEL_GENERATOR_TORCH_BLOCK);
		if (large)
		{
			/* A chimney in the far corner. */
			builder.fill(x1, level + 1, z1, x1, level + 7, z1,
				VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		}
	}

	static void build_smithy(Builder &builder, const VillagePlot &plot,
		int32_t level, const Theme &theme)
	{
		const int32_t x0 = plot.x0;
		const int32_t z0 = plot.z0;
		const int32_t x1 = plot.x0 + plot.width - 1;
		const int32_t z1 = plot.z0 + plot.depth - 1;
		const DoorCells door = door_cells(plot);

		builder.fill(x0, level, z0, x1, level, z1, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		builder.fill(x0, level + 1, z0, x1, level + 4, z1, GAME_VOXEL_AIR_BLOCK);
		builder.fill(x0, level + 1, z0, x0, level + 3, z0, theme.post);
		builder.fill(x1, level + 1, z0, x1, level + 3, z0, theme.post);
		builder.fill(x0, level + 1, z1, x0, level + 3, z1, theme.post);
		builder.fill(x1, level + 1, z1, x1, level + 3, z1, theme.post);
		builder.fill(x0, level + 4, z0, x1, level + 4, z1, theme.roof);
		/* The forge sits against the wall opposite the open side. */
		if (plot.door == 'E' || plot.door == 'W')
		{
			const int32_t back = plot.door == 'E' ? x0 + 1 : x1 - 1;

			builder.set(back, level + 1, z0 + 1, VOXEL_GENERATOR_FURNACE_BLOCK);
			builder.set(back, level + 1, z1 - 1, VOXEL_GENERATOR_FURNACE_BLOCK);
			builder.set(back, level + 1, (z0 + z1) / 2, VOXEL_GENERATOR_WORKBENCH_BLOCK);
		}
		else
		{
			const int32_t back = plot.door == 'S' ? z0 + 1 : z1 - 1;

			builder.set(x0 + 1, level + 1, back, VOXEL_GENERATOR_FURNACE_BLOCK);
			builder.set(x1 - 1, level + 1, back, VOXEL_GENERATOR_FURNACE_BLOCK);
			builder.set((x0 + x1) / 2, level + 1, back, VOXEL_GENERATOR_WORKBENCH_BLOCK);
		}
		builder.set(x0, level + 4, z0, VOXEL_GENERATOR_TORCH_BLOCK);
		if (plot.door != 0)
			builder.set(door.front_x, level, door.front_z, theme.road);
	}

	static void build_farm(Builder &builder, const VillagePlot &plot,
		int32_t level, const Theme &theme, uint64_t hash)
	{
		const int32_t x0 = plot.x0;
		const int32_t z0 = plot.z0;
		const int32_t x1 = plot.x0 + plot.width - 1;
		const int32_t z1 = plot.z0 + plot.depth - 1;
		const int32_t water_row = (z0 + z1) / 2;

		for (int32_t z = z0; z <= z1; ++z)
		{
			for (int32_t x = x0; x <= x1; ++x)
			{
				const bool border = x == x0 || x == x1 || z == z0 || z == z1;

				if (border)
				{
					builder.set(x, level, z, theme.road);
					continue ;
				}
				if (z == water_row)
				{
					builder.set(x, level - 1, z, VOXEL_GENERATOR_STONE_BLOCK);
					builder.set(x, level, z, VOXEL_GENERATOR_WATER_BLOCK);
					continue ;
				}
				builder.set(x, level, z, VOXEL_GENERATOR_FARMLAND_BLOCK);
				builder.set(x, level + 1, z, mix_pair(hash, x, z) % 3U != 0U
					? VOXEL_GENERATOR_WHEAT_CROP_MATURE_BLOCK
					: VOXEL_GENERATOR_WHEAT_CROP_IMMATURE_BLOCK);
			}
		}
		builder.set(x0, level + 1, z0, theme.post);
		builder.set(x1, level + 1, z0, theme.post);
		builder.set(x0, level + 1, z1, theme.post);
		builder.set(x1, level + 1, z1, theme.post);
		builder.set(x0, level + 2, z0, VOXEL_GENERATOR_TORCH_BLOCK);
		builder.set(x1, level + 2, z1, VOXEL_GENERATOR_TORCH_BLOCK);
	}

	static void build_garden(Builder &builder, const VillagePlot &plot,
		int32_t level, const Theme &theme, uint64_t hash)
	{
		const int32_t x0 = plot.x0;
		const int32_t z0 = plot.z0;
		const int32_t x1 = plot.x0 + plot.width - 1;
		const int32_t z1 = plot.z0 + plot.depth - 1;

		for (int32_t z = z0; z <= z1; ++z)
		{
			for (int32_t x = x0; x <= x1; ++x)
			{
				const bool border = x == x0 || x == x1 || z == z0 || z == z1;
				const uint64_t roll = mix_pair(hash, x, z) % 5U;

				if (border)
				{
					builder.set(x, level, z, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
					continue ;
				}
				if (roll == 0U)
					builder.set(x, level + 1, z, VOXEL_GENERATOR_RED_FLOWER_BLOCK);
				else if (roll == 1U)
					builder.set(x, level + 1, z, VOXEL_GENERATOR_YELLOW_FLOWER_BLOCK);
			}
		}
		/* A bench in the middle and lamps in the corners. */
		builder.set((x0 + x1) / 2, level + 1, (z0 + z1) / 2, theme.wall);
		builder.set((x0 + x1) / 2 + 1, level + 1, (z0 + z1) / 2, theme.wall);
		builder.fill(x0, level + 1, z0, x0, level + 2, z0, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		builder.fill(x1, level + 1, z1, x1, level + 2, z1, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		builder.set(x0, level + 3, z0, VOXEL_GENERATOR_TORCH_BLOCK);
		builder.set(x1, level + 3, z1, VOXEL_GENERATOR_TORCH_BLOCK);
	}

	static void build_haystacks(Builder &builder, const VillagePlot &plot,
		int32_t level, const Theme &theme, uint64_t hash)
	{
		const int32_t x0 = plot.x0;
		const int32_t z0 = plot.z0;
		const int32_t x1 = plot.x0 + plot.width - 1;
		const int32_t z1 = plot.z0 + plot.depth - 1;

		for (int32_t z = z0; z <= z1; ++z)
		{
			for (int32_t x = x0; x <= x1; ++x)
			{
				const uint64_t roll = mix_pair(hash, x, z) % 4U;
				const bool border = x == x0 || x == x1 || z == z0 || z == z1;

				if (border)
				{
					builder.set(x, level, z, theme.road);
					continue ;
				}
				if (roll == 0U)
				{
					builder.set(x, level + 1, z, VOXEL_GENERATOR_HAY_BALE_BLOCK);
					if (mix_pair(hash, z, x) % 2U == 0U)
						builder.set(x, level + 2, z, VOXEL_GENERATOR_HAY_BALE_BLOCK);
				}
			}
		}
		builder.fill(x0, level + 1, z0, x0, level + 2, z0, theme.post);
		builder.set(x0, level + 3, z0, VOXEL_GENERATOR_TORCH_BLOCK);
	}

	static void build_lamp(Builder &builder, int32_t x, int32_t z)
	{
		const Column column = column_ground(builder, x, z);

		if (column.kind != COLUMN_GROUND)
			return ;
		builder.fill(x, column.y + 1, z, x, column.y + 2, z,
			VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		builder.set(x, column.y + 3, z, VOXEL_GENERATOR_TORCH_BLOCK);
	}

	static bool build_plaza(Builder &builder, int32_t *level_out, Theme *theme_out,
		uint64_t hash)
	{
		uint32_t ground_block = GAME_VOXEL_AIR_BLOCK;
		const int32_t level = site_level(builder, 1, 1, 14, 14, &ground_block);
		Theme theme;

		if (level < 0)
			return (false);
		theme = theme_for_ground(ground_block, hash);
		level_site(builder, 1, 1, 14, 14, level, theme);
		for (int32_t z = 2; z <= 13; ++z)
		{
			for (int32_t x = 2; x <= 13; ++x)
			{
				const bool edge = x == 2 || x == 13 || z == 2 || z == 13;

				builder.set(x, level, z, edge ? VOXEL_GENERATOR_COBBLESTONE_BLOCK
					: theme.road);
			}
		}
		/* The well: a ring of stone around two blocks of water, four posts and
		 * a roof. */
		for (int32_t z = 6; z <= 9; ++z)
		{
			for (int32_t x = 6; x <= 9; ++x)
			{
				const bool inner = x >= 7 && x <= 8 && z >= 7 && z <= 8;

				if (inner)
				{
					builder.set(x, level - 1, z, VOXEL_GENERATOR_STONE_BLOCK);
					builder.set(x, level, z, VOXEL_GENERATOR_WATER_BLOCK);
				}
				else
				{
					builder.set(x, level, z, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
					builder.set(x, level + 1, z, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
				}
			}
		}
		builder.fill(6, level + 2, 6, 6, level + 3, 6, theme.post);
		builder.fill(9, level + 2, 6, 9, level + 3, 6, theme.post);
		builder.fill(6, level + 2, 9, 6, level + 3, 9, theme.post);
		builder.fill(9, level + 2, 9, 9, level + 3, 9, theme.post);
		builder.fill(6, level + 4, 6, 9, level + 4, 9, theme.wall);
		builder.set(3, level + 1, 3, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		builder.set(3, level + 2, 3, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		builder.set(3, level + 3, 3, VOXEL_GENERATOR_TORCH_BLOCK);
		builder.fill(12, level + 1, 3, 12, level + 2, 3, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		builder.set(12, level + 3, 3, VOXEL_GENERATOR_TORCH_BLOCK);
		builder.fill(3, level + 1, 12, 3, level + 2, 12, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		builder.set(3, level + 3, 12, VOXEL_GENERATOR_TORCH_BLOCK);
		builder.fill(12, level + 1, 12, 12, level + 2, 12, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		builder.set(12, level + 3, 12, VOXEL_GENERATOR_TORCH_BLOCK);
		*level_out = level;
		*theme_out = theme;
		return (true);
	}

	/* One column of road: the path block on the natural ground, a clear
	 * passage above it. Water and lava are left alone. */
	static bool build_road_column(Builder &builder, int32_t x, int32_t z,
		const Theme &theme)
	{
		const Column column = column_ground(builder, x, z);

		if (column.kind != COLUMN_GROUND || column.y + 4 >= GAME_VOXEL_CHUNK_HEIGHT - 2)
			return (false);
		builder.set(x, column.y, z, theme.road);
		for (int32_t y = column.y + 1; y <= column.y + 3; ++y)
		{
			if (builder.get(x, y, z) != GAME_VOXEL_AIR_BLOCK)
				builder.set(x, y, z, GAME_VOXEL_AIR_BLOCK);
		}
		return (true);
	}

	static VillagePlotKind edge_kind(uint64_t hash) noexcept
	{
		const uint64_t roll = hash % 10U;

		if (roll <= 4U)
			return (VillagePlotKind::HOUSE);
		if (roll <= 6U)
			return (VillagePlotKind::LARGE_HOUSE);
		if (roll == 7U)
			return (VillagePlotKind::LIBRARY);
		if (roll == 8U)
			return (VillagePlotKind::SMITHY);
		return (VillagePlotKind::GARDEN);
	}
}

uint64_t VillageGenerator::seed_hash(const char *seed_string) noexcept
{
	uint64_t hash = 0xCBF29CE484222325ULL;

	if (seed_string == nullptr)
		return (mix64(0U));
	while (*seed_string != '\0')
	{
		hash ^= static_cast<uint8_t>(*seed_string);
		hash *= 0x100000001B3ULL;
		++seed_string;
	}
	return (mix64(hash));
}

VillageSite VillageGenerator::site_for_region(uint64_t seed, int32_t region_x,
	int32_t region_z) noexcept
{
	VillageSite site = {false, 0, 0, 0U};
	const uint64_t hash = mix_pair(seed ^ 0x56494C4C41474531ULL, region_x,
		region_z);

	site.hash = hash;
	site.exists = (hash % 100U) < VILLAGE_PERCENT;
	/* Keep the whole 3 by 3 inside the region, with room to spare between
	 * neighbouring villages. */
	site.center_chunk_x = region_x * REGION_CHUNKS + 2
		+ static_cast<int32_t>((hash >> 8U) % 8U);
	site.center_chunk_z = region_z * REGION_CHUNKS + 2
		+ static_cast<int32_t>((hash >> 16U) % 8U);
	return (site);
}

bool VillageGenerator::site_for_chunk(uint64_t seed, int32_t chunk_x,
	int32_t chunk_z, VillageSite *site_out) noexcept
{
	const VillageSite site = site_for_region(seed,
		floor_div(chunk_x, REGION_CHUNKS), floor_div(chunk_z, REGION_CHUNKS));

	if (!site.exists || std::abs(chunk_x - site.center_chunk_x) > 1
		|| std::abs(chunk_z - site.center_chunk_z) > 1)
		return (false);
	if (site_out != nullptr)
		*site_out = site;
	return (true);
}

bool VillageGenerator::nearest_site(uint64_t seed, double world_x,
	double world_z, VillageSite *site_out) noexcept
{
	const int32_t region_x = floor_div(static_cast<int32_t>(std::floor(world_x)),
		REGION_CHUNKS * CHUNK_SIZE);
	const int32_t region_z = floor_div(static_cast<int32_t>(std::floor(world_z)),
		REGION_CHUNKS * CHUNK_SIZE);
	double best = 200.0 * 200.0;
	bool found = false;

	for (int32_t dz = -1; dz <= 1; ++dz)
	{
		for (int32_t dx = -1; dx <= 1; ++dx)
		{
			const VillageSite site = site_for_region(seed, region_x + dx,
				region_z + dz);
			const double offset_x = static_cast<double>(site.center_chunk_x
				* CHUNK_SIZE + 8) - world_x;
			const double offset_z = static_cast<double>(site.center_chunk_z
				* CHUNK_SIZE + 8) - world_z;
			const double distance = offset_x * offset_x + offset_z * offset_z;

			if (site.exists && distance < best)
			{
				best = distance;
				found = true;
				if (site_out != nullptr)
					*site_out = site;
			}
		}
	}
	return (found);
}

void VillageGenerator::plan_chunk(uint64_t seed, int32_t chunk_x,
	int32_t chunk_z, VillageChunkPlan *plan_out)
{
	VillageSite site = {false, 0, 0, 0U};
	int32_t dx;
	int32_t dz;
	uint64_t chunk_hash;

	if (plan_out == nullptr)
		return ;
	*plan_out = VillageChunkPlan();
	plan_out->in_village = false;
	plan_out->plaza = false;
	plan_out->road_north_south = false;
	plan_out->road_east_west = false;
	plan_out->site = site;
	if (!site_for_chunk(seed, chunk_x, chunk_z, &site))
		return ;
	dx = chunk_x - site.center_chunk_x;
	dz = chunk_z - site.center_chunk_z;
	chunk_hash = mix_pair(site.hash, dx + 1, dz + 1);
	plan_out->in_village = true;
	plan_out->site = site;
	plan_out->plaza = dx == 0 && dz == 0;
	plan_out->road_north_south = dx == 0;
	plan_out->road_east_west = dz == 0;
	if (plan_out->plaza)
		return ;
	if (dx == 0)
	{
		/* North and south arms: buildings on both sides of the road. */
		for (int32_t side = 0; side < 2; ++side)
		{
			const uint64_t hash = mix_pair(chunk_hash, side, 7);
			VillagePlot plot;
			const VillagePlotKind kind = edge_kind(hash);
			const int32_t depth = kind == VillagePlotKind::LARGE_HOUSE ? 7
				: 5 + static_cast<int32_t>((hash >> 12U) % 2U);

			plot.kind = kind;
			plot.width = 5;
			plot.depth = depth;
			plot.x0 = side == 0 ? 1 : 10;
			plot.z0 = 2 + static_cast<int32_t>((hash >> 20U) % static_cast<uint64_t>(
				12 - depth + 1));
			plot.door = side == 0 ? 'E' : 'W';
			plan_out->plots.push_back(plot);
		}
		return ;
	}
	if (dz == 0)
	{
		/* East and west arms. */
		for (int32_t side = 0; side < 2; ++side)
		{
			const uint64_t hash = mix_pair(chunk_hash, side, 11);
			VillagePlot plot;
			const VillagePlotKind kind = edge_kind(hash);
			const int32_t width = kind == VillagePlotKind::LARGE_HOUSE ? 7
				: 5 + static_cast<int32_t>((hash >> 12U) % 2U);

			plot.kind = kind;
			plot.width = width;
			plot.depth = 5;
			plot.x0 = 2 + static_cast<int32_t>((hash >> 20U) % static_cast<uint64_t>(
				12 - width + 1));
			plot.z0 = side == 0 ? 1 : 10;
			plot.door = side == 0 ? 'S' : 'N';
			plan_out->plots.push_back(plot);
		}
		return ;
	}
	{
		/* Corners: a field, a garden or a pile of hay. */
		const uint64_t roll = chunk_hash % 6U;
		VillagePlot plot;

		plot.kind = roll <= 2U ? VillagePlotKind::FARM
			: (roll <= 4U ? VillagePlotKind::GARDEN : VillagePlotKind::HAYSTACKS);
		plot.width = 9;
		plot.depth = 7;
		plot.x0 = 3 + static_cast<int32_t>((chunk_hash >> 8U) % 3U);
		plot.z0 = 4 + static_cast<int32_t>((chunk_hash >> 16U) % 3U);
		plot.door = 0;
		plan_out->plots.push_back(plot);
	}
}

void VillageGenerator::villager_spots(uint64_t seed, const VillageSite &site,
	std::vector<VillageSpot> *spots_out)
{
	if (spots_out == nullptr)
		return ;
	spots_out->clear();
	for (int32_t dz = -1; dz <= 1; ++dz)
	{
		for (int32_t dx = -1; dx <= 1; ++dx)
		{
			VillageChunkPlan plan;
			const int32_t origin_x = (site.center_chunk_x + dx) * CHUNK_SIZE;
			const int32_t origin_z = (site.center_chunk_z + dz) * CHUNK_SIZE;

			plan_chunk(seed, site.center_chunk_x + dx, site.center_chunk_z + dz,
				&plan);
			if (plan.plaza)
			{
				spots_out->push_back({origin_x + 5, origin_z + 5});
				spots_out->push_back({origin_x + 10, origin_z + 5});
				spots_out->push_back({origin_x + 5, origin_z + 10});
				spots_out->push_back({origin_x + 10, origin_z + 10});
			}
			for (const VillagePlot &plot : plan.plots)
			{
				const DoorCells door = door_cells(plot);

				if (plot.door != 0)
					spots_out->push_back({origin_x + door.front_x,
						origin_z + door.front_z});
				else if (plot.kind == VillagePlotKind::FARM)
					spots_out->push_back({origin_x + plot.x0,
						origin_z + plot.z0 + plot.depth / 2});
			}
		}
	}
}

int32_t VillageGenerator::apply(game_voxel_chunk &chunk, uint64_t seed,
	int32_t chunk_x, int32_t chunk_z, VillageBuildReport *report_out) noexcept
{
	VillageChunkPlan plan;
	VillageBuildReport report = {0U, 0U, 0U, 0U, 0U, 0U};
	Builder builder(chunk);
	Theme theme = theme_for_ground(VOXEL_GENERATOR_GRASS_BLOCK, 0U);
	bool have_theme = false;

	try
	{
		plan_chunk(seed, chunk_x, chunk_z, &plan);
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	if (report_out != nullptr)
		*report_out = report;
	if (!plan.in_village)
		return (FT_ERR_SUCCESS);
	if (plan.plaza)
	{
		int32_t level = 0;

		if (build_plaza(builder, &level, &theme, plan.site.hash))
		{
			report.wells += 1U;
			have_theme = true;
		}
		else
			report.skipped_plots += 1U;
	}
	for (const VillagePlot &plot : plan.plots)
	{
		uint32_t ground_block = GAME_VOXEL_AIR_BLOCK;
		const uint64_t hash = mix_pair(plan.site.hash, plot.x0 + chunk_x * 31,
			plot.z0 + chunk_z * 17);
		/* Levelled area: the plot and one block around it. */
		const int32_t level = site_level(builder, plot.x0 - 1, plot.z0 - 1,
			plot.x0 + plot.width, plot.z0 + plot.depth, &ground_block);
		Theme plot_theme;

		if (level < 0)
		{
			report.skipped_plots += 1U;
			continue ;
		}
		plot_theme = theme_for_ground(ground_block, hash);
		level_site(builder, plot.x0 - 1, plot.z0 - 1, plot.x0 + plot.width,
			plot.z0 + plot.depth, level, plot_theme);
		if (!have_theme)
		{
			theme = plot_theme;
			have_theme = true;
		}
		if (plot.kind == VillagePlotKind::FARM)
		{
			build_farm(builder, plot, level, plot_theme, hash);
			report.farms += 1U;
		}
		else if (plot.kind == VillagePlotKind::GARDEN)
		{
			build_garden(builder, plot, level, plot_theme, hash);
			report.gardens += 1U;
		}
		else if (plot.kind == VillagePlotKind::HAYSTACKS)
		{
			build_haystacks(builder, plot, level, plot_theme, hash);
			report.gardens += 1U;
		}
		else if (plot.kind == VillagePlotKind::SMITHY)
		{
			build_smithy(builder, plot, level, plot_theme);
			report.buildings += 1U;
		}
		else
		{
			build_house(builder, plot, level, plot_theme, hash);
			report.buildings += 1U;
		}
	}
	if (!plan.plaza)
	{
		/* A road passes through the chunk's own ground, whatever theme it
		 * ended up with. */
		const Column probe = column_ground(builder, plan.road_north_south
			? ROAD_LOW : 4, plan.road_north_south ? 4 : ROAD_LOW);

		if (!have_theme && probe.kind == COLUMN_GROUND)
			theme = theme_for_ground(probe.block, plan.site.hash);
	}
	if (plan.road_north_south && !plan.plaza)
	{
		for (int32_t z = 0; z < CHUNK_SIZE; ++z)
		{
			for (int32_t x = ROAD_LOW; x <= ROAD_HIGH; ++x)
				if (build_road_column(builder, x, z, theme))
					report.road_blocks += 1U;
		}
		build_lamp(builder, ROAD_LOW - 1, 3);
		build_lamp(builder, ROAD_HIGH + 1, 12);
	}
	if (plan.road_east_west && !plan.plaza)
	{
		for (int32_t x = 0; x < CHUNK_SIZE; ++x)
		{
			for (int32_t z = ROAD_LOW; z <= ROAD_HIGH; ++z)
				if (build_road_column(builder, x, z, theme))
					report.road_blocks += 1U;
		}
		build_lamp(builder, 3, ROAD_LOW - 1);
		build_lamp(builder, 12, ROAD_HIGH + 1);
	}
	if (plan.plaza)
	{
		/* The plaza reaches the roads at its edges. */
		for (int32_t index = 0; index < CHUNK_SIZE; ++index)
		{
			if (index < 2 || index > 13)
			{
				for (int32_t width = ROAD_LOW; width <= ROAD_HIGH; ++width)
				{
					if (build_road_column(builder, width, index, theme))
						report.road_blocks += 1U;
					if (build_road_column(builder, index, width, theme))
						report.road_blocks += 1U;
				}
			}
		}
	}
	if (report_out != nullptr)
		*report_out = report;
	return (builder.error);
}
