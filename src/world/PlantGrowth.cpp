#include "PlantGrowth.hpp"
#include "World.hpp"
#include <algorithm>
#include <map>

namespace
{
	static uint64_t mix(uint64_t value)
	{
		value += 0x9E3779B97F4A7C15ULL;
		value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
		value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
		return (value ^ (value >> 31));
	}

	static uint64_t hash_position(int32_t x, int32_t y, int32_t z, uint64_t salt)
	{
		return (mix(mix(static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32
					| static_cast<uint64_t>(static_cast<uint32_t>(z)))
				^ mix(static_cast<uint64_t>(static_cast<uint32_t>(y)) + salt * 0x2545F4914F6CDD1DULL)));
	}

	static bool is_sapling(uint32_t block)
	{
		return (block == VOXEL_GENERATOR_SAPLING_OAK_BLOCK
			|| block == VOXEL_GENERATOR_SAPLING_BIRCH_BLOCK
			|| block == VOXEL_GENERATOR_SAPLING_PINE_BLOCK);
	}

	/* What a sapling can stand on. */
	static bool is_soil(uint32_t block)
	{
		return (block == VOXEL_GENERATOR_GRASS_BLOCK || block == VOXEL_GENERATOR_DIRT_BLOCK
			|| block == VOXEL_GENERATOR_PODZOL_BLOCK
			|| block == VOXEL_GENERATOR_COARSE_DIRT_BLOCK);
	}

	/* Air or something a growing tree pushes aside (never fluid). */
	static bool is_free(uint32_t block)
	{
		return (block == GAME_VOXEL_AIR_BLOCK
			|| (voxel_block_is_replaceable(block) == FT_TRUE
				&& voxel_block_is_liquid(block) == FT_FALSE));
	}

	static bool is_log(uint32_t block)
	{
		return (block == VOXEL_GENERATOR_OAK_LOG_BLOCK || block == VOXEL_GENERATOR_BIRCH_LOG_BLOCK
			|| block == VOXEL_GENERATOR_PINE_LOG_BLOCK);
	}

	static bool smothers_grass(uint32_t block)
	{
		return (voxel_block_is_solid(block) == FT_TRUE
			&& voxel_block_occludes_faces(block) == FT_TRUE);
	}

	class WorldPlantWorld : public PlantWorld
	{
	  public:
		explicit WorldPlantWorld(World &world) : _world(world)
		{
		}

		bool block_at(int32_t x, int32_t y, int32_t z, uint32_t *block) const override
		{
			return (_world.block_id_at(x, y, z, block));
		}

		bool light_at(int32_t x, int32_t y, int32_t z, uint8_t *level) const override
		{
			return (_world.light_level_at(x, y, z, level));
		}

		int32_t surface_at(int32_t x, int32_t z) const override
		{
			double top = 0.0;

			if (!_world.surface_top_at(x, z, &top))
				return (-1);
			return (static_cast<int32_t>(top) - 1);
		}

		std::size_t apply(const std::vector<FluidChange> &changes) override
		{
			std::map<std::pair<int32_t, int32_t>, std::vector<WorldChunkBlockEdit> > groups;
			std::size_t applied = 0U;

			for (const FluidChange &change : changes)
			{
				const int32_t chunk_x = WorldCoordinates::floor_divide(change.x, GAME_VOXEL_CHUNK_WIDTH);
				const int32_t chunk_z = WorldCoordinates::floor_divide(change.z, GAME_VOXEL_CHUNK_DEPTH);
				WorldChunkBlockEdit edit;

				edit.local_x = change.x - chunk_x * GAME_VOXEL_CHUNK_WIDTH;
				edit.local_y = change.y;
				edit.local_z = change.z - chunk_z * GAME_VOXEL_CHUNK_DEPTH;
				edit.expected_block_id = change.expected;
				edit.replacement_block_id = change.block;
				groups[std::make_pair(chunk_x, chunk_z)].push_back(edit);
			}
			for (std::map<std::pair<int32_t, int32_t>, std::vector<WorldChunkBlockEdit> >::iterator
				group = groups.begin(); group != groups.end(); ++group)
				for (std::size_t first = 0U; first < group->second.size();
					first += World::MAX_FLUID_CHUNK_EDITS)
				{
					const std::size_t count = std::min(World::MAX_FLUID_CHUNK_EDITS,
							group->second.size() - first);

					if (_world.apply_simulation_updates(group->first.first, group->first.second,
							&group->second[first], count) == FT_ERR_SUCCESS)
						applied += count;
				}
			return (applied);
		}

	  private:
		World &_world;
	};
}

PlantGrowth::PlantGrowth() : _tuning(default_tuning()), _clock(0.0), _second(0U),
	_trees_grown(0U), _saplings_withered(0U), _grass_spread(0U)
{
}

PlantGrowth::PlantGrowth(const PlantGrowth &other) : _tuning(default_tuning()),
	_clock(0.0), _second(0U), _trees_grown(0U), _saplings_withered(0U),
	_grass_spread(0U)
{
	(void)other;
}

PlantGrowth::~PlantGrowth()
{
}

PlantGrowth &PlantGrowth::operator=(const PlantGrowth &other)
{
	(void)other;
	return (*this);
}

PlantGrowth::Tuning PlantGrowth::default_tuning()
{
	Tuning tuning;

	tuning.sapling_seconds = 60.0;
	tuning.grass_samples_per_second = 24;
	tuning.minimum_light = 9U;
	tuning.radius = 24;
	return (tuning);
}

void PlantGrowth::set_tuning(const Tuning &tuning)
{
	_tuning = tuning;
}

void PlantGrowth::reset()
{
	_saplings.clear();
	_changed.clear();
	_scanned_chunks.clear();
	_clock = 0.0;
	_second = 0U;
}

void PlantGrowth::track(int32_t x, int32_t y, int32_t z)
{
	const Position position = {x, y, z};

	if (_saplings.size() < 4096U)
		_saplings.insert(position);
}

std::size_t PlantGrowth::tracked() const
{
	return (_saplings.size());
}

uint64_t PlantGrowth::trees_grown() const
{
	return (_trees_grown);
}

uint64_t PlantGrowth::saplings_withered() const
{
	return (_saplings_withered);
}

uint64_t PlantGrowth::grass_spread() const
{
	return (_grass_spread);
}

void PlantGrowth::note_change(int32_t x, int32_t y, int32_t z)
{
	if (_changed.size() < 8192U)
		_changed.push_back({x, y, z});
}

void PlantGrowth::block_changed(void *user_data, int32_t x, int32_t y, int32_t z)
{
	PlantGrowth *growth = static_cast<PlantGrowth *>(user_data);

	if (growth != nullptr)
		growth->note_change(x, y, z);
}

void PlantGrowth::attach(World &world)
{
	(void)world.add_block_change_observer(&PlantGrowth::block_changed, this);
}

void PlantGrowth::detach(World &world)
{
	world.remove_block_change_observer(&PlantGrowth::block_changed, this);
}

/* Reacts to cells that changed: new saplings are tracked, and a block put on
 * top of grass smothers it. */
void PlantGrowth::process_changes(PlantWorld &world, std::vector<FluidChange> &changes)
{
	std::vector<Position> queue;

	queue.swap(_changed);
	for (const Position &position : queue)
	{
		uint32_t block = 0U;
		uint32_t below = 0U;

		if (!world.block_at(position.x, position.y, position.z, &block))
			continue ;
		if (is_sapling(block))
			track(position.x, position.y, position.z);
		if (smothers_grass(block)
			&& world.block_at(position.x, position.y - 1, position.z, &below)
			&& below == VOXEL_GENERATOR_GRASS_BLOCK)
			changes.push_back({position.x, position.y - 1, position.z, below,
				VOXEL_GENERATOR_DIRT_BLOCK});
	}
}

/* The tree a sapling grows into, as changes; false when it cannot grow now
 * (no room for the trunk, or part of the tree is in an unloaded chunk). */
bool PlantGrowth::grow(PlantWorld &world, const Position &position, uint32_t sapling,
	uint64_t seed, std::vector<FluidChange> &changes) const
{
	voxel_tree_template_block blocks[VOXEL_GROWN_TREE_CAPACITY];
	uint32_t count = 0U;
	std::vector<FluidChange> staged;

	if (voxel_grow_tree(sapling, seed, blocks, VOXEL_GROWN_TREE_CAPACITY, &count)
		!= FT_ERR_SUCCESS)
		return (false);
	for (uint32_t index = 0U; index < count; ++index)
	{
		const int32_t x = position.x + blocks[index].offset_x;
		const int32_t y = position.y + blocks[index].offset_y;
		const int32_t z = position.z + blocks[index].offset_z;
		uint32_t current = 0U;
		const bool trunk = is_log(blocks[index].block_id);

		if (y >= GAME_VOXEL_CHUNK_HEIGHT)
		{
			if (trunk)
				return (false);
			continue ;
		}
		if (!world.block_at(x, y, z, &current))
		{
			/* Part of the tree would land in a chunk that is not here. */
			return (false);
		}
		const bool own_cell = is_sapling(current) && x == position.x && y == position.y
			&& z == position.z;

		if (!own_cell && !is_free(current) && !is_log(current))
		{
			/* Leaves settle around obstacles; a blocked trunk cannot grow. */
			if (trunk)
				return (false);
			continue ;
		}
		if (current == blocks[index].block_id)
			continue ;
		staged.push_back({x, y, z, current, blocks[index].block_id});
	}
	changes.insert(changes.end(), staged.begin(), staged.end());
	return (true);
}

void PlantGrowth::step(PlantWorld &world, int32_t centre_x, int32_t centre_z,
	uint64_t second)
{
	std::vector<FluidChange> changes;
	std::vector<Position> gone;
	std::size_t grown_trees = 0U;
	std::size_t withered = 0U;
	std::size_t spread = 0U;

	process_changes(world, changes);
	/* Saplings. */
	for (const Position &position : _saplings)
	{
		uint32_t block = 0U;
		uint32_t below = 0U;
		uint8_t light = 0U;
		const uint64_t roll = hash_position(position.x, position.y, position.z, second);

		if (!world.block_at(position.x, position.y, position.z, &block) || !is_sapling(block))
		{
			gone.push_back(position);
			continue ;
		}
		if (!world.block_at(position.x, position.y - 1, position.z, &below))
			continue ;
		if (!is_soil(below))
		{
			/* No soil, no sapling. */
			changes.push_back({position.x, position.y, position.z, block, GAME_VOXEL_AIR_BLOCK});
			gone.push_back(position);
			++withered;
			continue ;
		}
		if (!world.light_at(position.x, position.y, position.z, &light)
			|| light < _tuning.minimum_light)
			continue ;
		if (roll % static_cast<uint64_t>(std::max(1.0, _tuning.sapling_seconds)) != 0U)
			continue ;
		/* Each attempt draws a different tree, so a sapling whose first
		 * choice is blocked by a neighbour can still find a shape that fits. */
		if (grow(world, position, block, hash_position(position.x, position.y, position.z,
					second + 99U), changes))
		{
			gone.push_back(position);
			++grown_trees;
		}
	}
	for (const Position &position : gone)
		_saplings.erase(position);
	/* Grass. */
	for (int32_t sample = 0; sample < _tuning.grass_samples_per_second; ++sample)
	{
		const uint64_t pick = hash_position(centre_x, sample, 0, second + 7777U);
		const int32_t x = centre_x + static_cast<int32_t>(pick % static_cast<uint64_t>(2 * _tuning.radius + 1))
			- _tuning.radius;
		const int32_t z = centre_z + static_cast<int32_t>((pick >> 24) % static_cast<uint64_t>(2 * _tuning.radius + 1))
			- _tuning.radius;
		const int32_t y = world.surface_at(x, z);
		uint32_t block = 0U;
		uint32_t above = 0U;
		uint8_t light = 0U;
		bool near_grass = false;

		if (y < 1 || !world.block_at(x, y, z, &block) || block != VOXEL_GENERATOR_DIRT_BLOCK)
			continue ;
		if (!world.block_at(x, y + 1, z, &above) || smothers_grass(above)
			|| voxel_block_is_liquid(above) == FT_TRUE)
			continue ;
		if (!world.light_at(x, y + 1, z, &light) || light < _tuning.minimum_light)
			continue ;
		for (int32_t dy = -1; dy <= 1 && !near_grass; ++dy)
			for (int32_t dz = -1; dz <= 1 && !near_grass; ++dz)
				for (int32_t dx = -1; dx <= 1 && !near_grass; ++dx)
				{
					uint32_t neighbour = 0U;

					near_grass = world.block_at(x + dx, y + dy, z + dz, &neighbour)
						&& neighbour == VOXEL_GENERATOR_GRASS_BLOCK;
				}
		if (!near_grass)
			continue ;
		changes.push_back({x, y, z, block, VOXEL_GENERATOR_GRASS_BLOCK});
		++spread;
	}
	if (!changes.empty())
	{
		const std::size_t applied = world.apply(changes);

		/* Growing things only count when their changes went through. */
		if (applied > 0U)
		{
			_trees_grown += grown_trees;
			_saplings_withered += withered;
			_grass_spread += spread;
		}
	}
}

void PlantGrowth::scan_chunks(World &world, double camera_x, double camera_z)
{
	const int32_t centre_x = WorldCoordinates::floor_divide(static_cast<int32_t>(camera_x),
			GAME_VOXEL_CHUNK_WIDTH);
	const int32_t centre_z = WorldCoordinates::floor_divide(static_cast<int32_t>(camera_z),
			GAME_VOXEL_CHUNK_DEPTH);
	const int32_t radius = 6;
	int32_t scanned = 0;

	for (int32_t dz = -radius; dz <= radius && scanned < 4; ++dz)
		for (int32_t dx = -radius; dx <= radius && scanned < 4; ++dx)
		{
			const std::pair<int32_t, int32_t> key(centre_x + dx, centre_z + dz);
			const WorldChunk *chunk;

			if (_scanned_chunks.count(key) != 0U)
				continue ;
			chunk = world.find_chunk(key.first, key.second);
			if (chunk == nullptr || !chunk->initialized)
				continue ;
			_scanned_chunks.insert(key);
			++scanned;
			for (int32_t section_index = 0; section_index < GAME_VOXEL_CHUNK_SECTION_COUNT;
				++section_index)
			{
				const game_voxel_chunk_section &section = chunk->chunk.get_section(
						static_cast<uint8_t>(section_index));
				bool has_sapling = false;

				if (section.is_uniform() != FT_FALSE)
					has_sapling = is_sapling(section.get_uniform_block());
				else
					for (uint16_t palette = 0U; palette < section.get_palette_size() && !has_sapling;
						++palette)
						has_sapling = is_sapling(section.get_palette_block(
									static_cast<uint8_t>(palette)));
				if (!has_sapling)
					continue ;
				for (int32_t local_y = 0; local_y < GAME_VOXEL_SECTION_EDGE; ++local_y)
					for (int32_t local_z = 0; local_z < GAME_VOXEL_CHUNK_DEPTH; ++local_z)
						for (int32_t local_x = 0; local_x < GAME_VOXEL_CHUNK_WIDTH; ++local_x)
							if (is_sapling(section.get_block(static_cast<uint16_t>(
											(local_y * GAME_VOXEL_CHUNK_DEPTH + local_z)
											* GAME_VOXEL_CHUNK_WIDTH + local_x))))
								track(chunk->world_x + local_x,
									section_index * GAME_VOXEL_SECTION_EDGE + local_y,
									chunk->world_z + local_z);
			}
		}
}

void PlantGrowth::update(World &world, double camera_x, double camera_z,
	double delta_seconds)
{
	WorldPlantWorld adapter(world);

	scan_chunks(world, camera_x, camera_z);
	_clock += delta_seconds;
	if (_clock < 1.0)
		return ;
	/* One growth second at a time; a long pause does not make up all the
	 * time at once. */
	_clock = std::min(_clock - 1.0, 1.0);
	++_second;
	step(adapter, static_cast<int32_t>(camera_x), static_cast<int32_t>(camera_z), _second);
}
