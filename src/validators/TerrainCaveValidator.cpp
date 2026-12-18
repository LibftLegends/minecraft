#include "../../src/validators/TerrainCaveValidator.hpp"
#include <algorithm>
#include <new>
#include <vector>

TerrainCaveValidator::TerrainCaveValidator()
{
}

TerrainCaveValidator::TerrainCaveValidator(const TerrainCaveValidator &other)
	: IValidator(other)
{
	*this = other;
}

TerrainCaveValidator::~TerrainCaveValidator()
{
}

TerrainCaveValidator &TerrainCaveValidator::operator=(const TerrainCaveValidator &other)
{
	(void)other;
	return (*this);
}

bool TerrainCaveValidator::chunk_has_cave(const game_voxel_chunk &chunk)
{
	int32_t		local_x;
	int32_t		local_y;
	int32_t		local_z;
	int32_t		surface_y;
	uint32_t	block_id;

	local_z = 0;
	while (local_z < GAME_VOXEL_CHUNK_DEPTH)
	{
		local_x = 0;
		while (local_x < GAME_VOXEL_CHUNK_WIDTH)
		{
			surface_y = GAME_VOXEL_CHUNK_HEIGHT - 1;
			while (surface_y >= 0)
			{
				if (chunk.read_block(local_x, surface_y, local_z,
						&block_id) != FT_ERR_SUCCESS)
					return (false);
				if (block_id != GAME_VOXEL_AIR_BLOCK)
					break ;
				surface_y = surface_y - 1;
			}
			local_y = VOXEL_GENERATOR_SURFACE_HEIGHT / 4;
			while (local_y < surface_y - 8)
			{
				if (chunk.read_block(local_x, local_y, local_z,
						&block_id) != FT_ERR_SUCCESS)
					return (false);
				if (block_id == GAME_VOXEL_AIR_BLOCK)
					return (true);
				local_y = local_y + 1;
			}
			local_x = local_x + 1;
		}
		local_z = local_z + 1;
	}
	return (false);
}

int TerrainCaveValidator::validate_origin(int32_t world_x, int32_t world_z,
	bool *found_cave)
{
	game_voxel_chunk	chunk;
	int32_t				error_code;

	error_code = chunk.initialize();
	if (error_code == FT_ERR_SUCCESS)
		error_code = voxel_generate_chunk(chunk, world_x, world_z,
				"integration-seed");
	if (error_code == FT_ERR_SUCCESS && chunk_has_cave(chunk) == true)
		*found_cave = true;
	(void)chunk.destroy();
	if (error_code != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr, "terrain-caves: failed origin=(%d,%d) error=%d\n",
			world_x, world_z, error_code);
		return (1);
	}
	return (0);
}

/* Plants and trees stand on the ground; they are not part of its height. */
static bool cave_validator_is_vegetation(uint32_t block_id)
{
	return ((block_id >= 4U && block_id <= 7U)
		|| (block_id >= 32U && block_id <= 35U)
		|| (block_id >= 38U && block_id <= 47U));
}

/* Wormhole caves and natural entrances. In a window of the world, cave air is
 * what the cave stage removed from the base terrain. Wormholes show up as one
 * long, connected tunnel network; entrances are places where that carving
 * opened the natural surface. The entrances must be there, and must lead into
 * the network. */
int TerrainCaveValidator::validate_wormholes_and_entrances()
{
	static const int32_t WINDOW_CHUNKS = 40;
	static const int32_t WIDTH = WINDOW_CHUNKS * GAME_VOXEL_CHUNK_WIDTH;
	static const int32_t HEIGHT = 110;
	static const int32_t CENTER_CHUNK = 20;
	const char *seed = "integration-seed";
	voxel_generation_config config;
	std::vector<uint32_t> blocks;
	std::vector<uint32_t> base_blocks;
	std::vector<uint8_t> air;
	std::vector<uint8_t> mark;
	std::vector<int32_t> surface;
	std::vector<uint8_t> opened;
	std::vector<int32_t> stack;
	int32_t largest_start = -1;
	int32_t largest_size = 0;
	int32_t largest_extent_x = 0;
	int32_t largest_extent_z = 0;

	if (voxel_default_generation_config(config) != FT_ERR_SUCCESS)
		return (1);
	try
	{
		const std::size_t cells = static_cast<std::size_t>(GAME_VOXEL_CHUNK_WIDTH)
			* GAME_VOXEL_CHUNK_DEPTH * GAME_VOXEL_CHUNK_HEIGHT;

		blocks.resize(cells);
		base_blocks.resize(cells);
		air.assign(static_cast<std::size_t>(WIDTH) * WIDTH * HEIGHT, 0U);
		mark.assign(air.size(), 0U);
		surface.assign(static_cast<std::size_t>(WIDTH) * WIDTH, 0);
		opened.assign(static_cast<std::size_t>(WIDTH) * WIDTH, 0U);
	}
	catch (const std::bad_alloc &)
	{
		return (1);
	}
	for (int32_t chunk_z = 0; chunk_z < WINDOW_CHUNKS; ++chunk_z)
		for (int32_t chunk_x = 0; chunk_x < WINDOW_CHUNKS; ++chunk_x)
		{
			const int32_t world_x = (CENTER_CHUNK - WINDOW_CHUNKS / 2 + chunk_x)
				* GAME_VOXEL_CHUNK_WIDTH;
			const int32_t world_z = (CENTER_CHUNK - WINDOW_CHUNKS / 2 + chunk_z)
				* GAME_VOXEL_CHUNK_DEPTH;
			game_voxel_chunk full;
			game_voxel_chunk base;

			if (full.initialize() != FT_ERR_SUCCESS)
				return (1);
			if (base.initialize() != FT_ERR_SUCCESS)
			{
				(void)full.destroy();
				return (1);
			}
			if (voxel_generate_chunk(full, world_x, world_z, seed, config)
					!= FT_ERR_SUCCESS
				|| voxel_generate_chunk_with_stage_mask(base, world_x, world_z,
					seed, config, VOXEL_STAGE_BASE_TERRAIN) != FT_ERR_SUCCESS
				|| full.copy_blocks(blocks.data(),
					static_cast<uint32_t>(blocks.size())) != FT_ERR_SUCCESS
				|| base.copy_blocks(base_blocks.data(),
					static_cast<uint32_t>(base_blocks.size())) != FT_ERR_SUCCESS)
			{
				(void)full.destroy();
				(void)base.destroy();
				return (1);
			}
			(void)full.destroy();
			(void)base.destroy();
			for (int32_t local_z = 0; local_z < GAME_VOXEL_CHUNK_DEPTH; ++local_z)
				for (int32_t local_x = 0; local_x < GAME_VOXEL_CHUNK_WIDTH;
					++local_x)
				{
					const std::size_t column = static_cast<std::size_t>(
							chunk_z * GAME_VOXEL_CHUNK_DEPTH + local_z) * WIDTH
						+ static_cast<std::size_t>(chunk_x
							* GAME_VOXEL_CHUNK_WIDTH + local_x);
					int32_t ground = 0;

					for (int32_t y = 6; y < HEIGHT; ++y)
					{
						const std::size_t index = (static_cast<std::size_t>(
								local_z) * GAME_VOXEL_CHUNK_HEIGHT
								+ static_cast<std::size_t>(y))
							* GAME_VOXEL_CHUNK_WIDTH
							+ static_cast<std::size_t>(local_x);

						if (blocks[index] == GAME_VOXEL_AIR_BLOCK
							&& base_blocks[index] != GAME_VOXEL_AIR_BLOCK)
							air[column * HEIGHT + static_cast<std::size_t>(y)]
								= 1U;
					}
					for (int32_t y = GAME_VOXEL_CHUNK_HEIGHT - 1; y > 0; --y)
					{
						const std::size_t index = (static_cast<std::size_t>(
								local_z) * GAME_VOXEL_CHUNK_HEIGHT
								+ static_cast<std::size_t>(y))
							* GAME_VOXEL_CHUNK_WIDTH
							+ static_cast<std::size_t>(local_x);

						if (base_blocks[index] != GAME_VOXEL_AIR_BLOCK
							&& !cave_validator_is_vegetation(base_blocks[index]))
						{
							ground = y;
							if (ground > 74 && blocks[index]
								== GAME_VOXEL_AIR_BLOCK)
								opened[column] = 1U;
							break ;
						}
					}
					surface[column] = ground;
				}
		}
	/* Connected components of cave air; remember the biggest. */
	for (std::size_t start = 0U; start < air.size(); ++start)
	{
		int32_t size = 0;
		int32_t min_x = WIDTH;
		int32_t max_x = 0;
		int32_t min_z = WIDTH;
		int32_t max_z = 0;

		if (air[start] == 0U || mark[start] != 0U)
			continue ;
		stack.clear();
		stack.push_back(static_cast<int32_t>(start));
		mark[start] = 1U;
		while (!stack.empty())
		{
			const int32_t cell = stack.back();
			const int32_t y = cell % HEIGHT;
			const int32_t x = (cell / HEIGHT) % WIDTH;
			const int32_t z = cell / (HEIGHT * WIDTH);
			const int32_t neighbours[6][3] = {{x - 1, y, z}, {x + 1, y, z},
				{x, y - 1, z}, {x, y + 1, z}, {x, y, z - 1}, {x, y, z + 1}};

			stack.pop_back();
			size += 1;
			min_x = std::min(min_x, x);
			max_x = std::max(max_x, x);
			min_z = std::min(min_z, z);
			max_z = std::max(max_z, z);
			for (const auto &next : neighbours)
			{
				if (next[0] < 0 || next[0] >= WIDTH || next[1] < 0
					|| next[1] >= HEIGHT || next[2] < 0 || next[2] >= WIDTH)
					continue ;
				const std::size_t next_cell = (static_cast<std::size_t>(next[2])
						* WIDTH + static_cast<std::size_t>(next[0])) * HEIGHT
					+ static_cast<std::size_t>(next[1]);

				if (air[next_cell] != 0U && mark[next_cell] == 0U)
				{
					mark[next_cell] = 1U;
					stack.push_back(static_cast<int32_t>(next_cell));
				}
			}
		}
		if (size > largest_size)
		{
			largest_size = size;
			largest_start = static_cast<int32_t>(start);
			largest_extent_x = max_x - min_x + 1;
			largest_extent_z = max_z - min_z + 1;
		}
	}
	if (largest_size < 30000 || (largest_extent_x < 150
			&& largest_extent_z < 150))
	{
		std::fprintf(stderr, "terrain-caves: no long tunnel network "
			"(largest cave has %d voxels, %dx%d blocks across)\n", largest_size,
			largest_extent_x, largest_extent_z);
		return (1);
	}
	/* Mark the biggest component as 2 so entrances can be matched to it. */
	stack.clear();
	stack.push_back(largest_start);
	mark[static_cast<std::size_t>(largest_start)] = 2U;
	while (!stack.empty())
	{
		const int32_t cell = stack.back();
		const int32_t y = cell % HEIGHT;
		const int32_t x = (cell / HEIGHT) % WIDTH;
		const int32_t z = cell / (HEIGHT * WIDTH);
		const int32_t neighbours[6][3] = {{x - 1, y, z}, {x + 1, y, z},
			{x, y - 1, z}, {x, y + 1, z}, {x, y, z - 1}, {x, y, z + 1}};

		stack.pop_back();
		for (const auto &next : neighbours)
		{
			if (next[0] < 0 || next[0] >= WIDTH || next[1] < 0
				|| next[1] >= HEIGHT || next[2] < 0 || next[2] >= WIDTH)
				continue ;
			const std::size_t next_cell = (static_cast<std::size_t>(next[2])
					* WIDTH + static_cast<std::size_t>(next[0])) * HEIGHT
				+ static_cast<std::size_t>(next[1]);

			if (air[next_cell] != 0U && mark[next_cell] == 1U)
			{
				mark[next_cell] = 2U;
				stack.push_back(static_cast<int32_t>(next_cell));
			}
		}
	}
	/* Entrances: areas where the natural surface was opened. */
	{
		std::vector<uint8_t> seen(opened.size(), 0U);
		int32_t entrances = 0;
		int32_t connected = 0;

		for (std::size_t start = 0U; start < opened.size(); ++start)
		{
			int32_t size = 0;
			bool leads_to_network = false;

			if (opened[start] == 0U || seen[start] != 0U)
				continue ;
			stack.clear();
			stack.push_back(static_cast<int32_t>(start));
			seen[start] = 1U;
			while (!stack.empty())
			{
				const int32_t cell = stack.back();
				const int32_t x = cell % WIDTH;
				const int32_t z = cell / WIDTH;

				stack.pop_back();
				size += 1;
				for (int32_t y = std::max(6, surface[static_cast<std::size_t>(
							cell)] - 16);
					y <= surface[static_cast<std::size_t>(cell)]
						&& y < HEIGHT; ++y)
					if (mark[static_cast<std::size_t>(cell) * HEIGHT
							+ static_cast<std::size_t>(y)] == 2U)
						leads_to_network = true;
				for (int32_t dz = -1; dz <= 1; ++dz)
					for (int32_t dx = -1; dx <= 1; ++dx)
					{
						const int32_t next_x = x + dx;
						const int32_t next_z = z + dz;

						if (next_x < 0 || next_x >= WIDTH || next_z < 0
							|| next_z >= WIDTH)
							continue ;
						const std::size_t next_cell = static_cast<std::size_t>(
							next_z) * WIDTH + static_cast<std::size_t>(next_x);

						if (opened[next_cell] != 0U && seen[next_cell] == 0U)
						{
							seen[next_cell] = 1U;
							stack.push_back(static_cast<int32_t>(next_cell));
						}
					}
			}
			if (size >= 12)
			{
				entrances += 1;
				if (leads_to_network)
					connected += 1;
			}
		}
		if (entrances < 3 || connected < 2)
		{
			std::fprintf(stderr, "terrain-caves: %d cave entrances found, %d "
				"of them leading into the tunnel network (expected at least "
				"3 and 2)\n", entrances, connected);
			return (1);
		}
	}
	return (0);
}

int TerrainCaveValidator::validate() const
{
	bool found_cave;

	found_cave = false;
	if (validate_origin(0, 0, &found_cave) != 0 || validate_origin(512, 512,
			&found_cave) != 0 || validate_origin(-1024, 768, &found_cave) != 0
		|| validate_origin(4096, -4096, &found_cave) != 0)
		return (1);
	if (found_cave == false)
	{
		std::fprintf(stderr,
			"terrain-caves: failed no underground air found\n");
		return (1);
	}
	if (validate_wormholes_and_entrances() != 0)
		return (1);
	std::printf("terrain-caves: ok sampled_chunks=4, wormhole network and "
		"surface entrances\n");
	return (0);
}
