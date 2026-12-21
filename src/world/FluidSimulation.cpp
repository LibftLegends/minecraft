#include "FluidSimulation.hpp"
#include "World.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>

namespace
{
	enum Kind
	{
		KIND_NONE = 0,
		KIND_WATER,
		KIND_LAVA
	};

	static const uint32_t UNLOADED = 0xFFFFFFFFU;

	/* What the rules know about the cells around the one being evaluated,
	 * read once per step. Unloaded cells count as solid walls: nothing
	 * flows into a chunk that is not there. */
	class View
	{
	  public:
		explicit View(const FluidWorld &world) : _world(world)
		{
		}

		uint32_t block(int32_t x, int32_t y, int32_t z)
		{
			std::map<std::array<int32_t, 3>, uint32_t>::iterator found;
			const std::array<int32_t, 3> key = {{x, y, z}};
			uint32_t id;

			if (y < 0)
				return (VOXEL_GENERATOR_BEDROCK_BLOCK);
			if (y >= GAME_VOXEL_CHUNK_HEIGHT)
				return (GAME_VOXEL_AIR_BLOCK);
			found = _cache.find(key);
			if (found != _cache.end())
				return (found->second);
			if (!_world.block_at(x, y, z, &id))
				id = UNLOADED;
			_cache[key] = id;
			return (id);
		}

	  private:
		const FluidWorld &_world;
		std::map<std::array<int32_t, 3>, uint32_t> _cache;
	};

	static Kind kind_of(uint32_t block)
	{
		if (block == UNLOADED)
			return (KIND_NONE);
		if (voxel_block_is_water_fluid(block) == FT_TRUE)
			return (KIND_WATER);
		if (voxel_block_is_lava_fluid(block) == FT_TRUE)
			return (KIND_LAVA);
		return (KIND_NONE);
	}

	static uint32_t source_level(Kind kind)
	{
		return (kind == KIND_WATER ? VOXEL_WATER_SOURCE_LEVEL : VOXEL_LAVA_SOURCE_LEVEL);
	}

	static uint32_t flow_maximum(Kind kind)
	{
		return (kind == KIND_WATER ? VOXEL_WATER_FLOW_LEVEL_MAXIMUM
			: VOXEL_LAVA_FLOW_LEVEL_MAXIMUM);
	}

	static uint32_t block_for_level(Kind kind, uint32_t level)
	{
		if (level >= source_level(kind))
			return (kind == KIND_WATER ? VOXEL_GENERATOR_WATER_BLOCK
				: VOXEL_GENERATOR_LAVA_BLOCK);
		if (kind == KIND_WATER)
			return (voxel_flowing_water_for_level(level));
		return (voxel_flowing_lava_for_level(level));
	}

	/* Air, or something a fluid washes away (plants). */
	static bool is_open(uint32_t block)
	{
		if (block == UNLOADED)
			return (false);
		if (block == GAME_VOXEL_AIR_BLOCK)
			return (true);
		return (voxel_block_is_replaceable(block) == FT_TRUE
			&& voxel_block_is_liquid(block) == FT_FALSE);
	}

	/* A fluid cell rests on something solid or on a source; over air, a plant
	 * or another flow it is still falling, and falling fluid does not spread
	 * sideways. */
	static bool supported(View &view, int32_t x, int32_t y, int32_t z)
	{
		const uint32_t below = view.block(x, y - 1, z);

		if (below == UNLOADED)
			return (true);
		if (is_open(below))
			return (false);
		if (kind_of(below) != KIND_NONE)
			return (below == VOXEL_GENERATOR_WATER_BLOCK
				|| below == VOXEL_GENERATOR_LAVA_BLOCK);
		return (true);
	}

	static const int32_t SIDES[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

	/* The level the neighbours would give this cell. */
	static uint32_t level_from_neighbours(View &view, Kind kind, int32_t x,
		int32_t y, int32_t z)
	{
		uint32_t level = 0U;

		if (kind_of(view.block(x, y + 1, z)) == kind)
			level = flow_maximum(kind);
		for (int32_t side = 0; side < 4; ++side)
		{
			const int32_t nx = x + SIDES[side][0];
			const int32_t nz = z + SIDES[side][1];
			const uint32_t neighbour = view.block(nx, y, nz);
			uint32_t neighbour_level;

			if (kind_of(neighbour) != kind)
				continue ;
			neighbour_level = voxel_fluid_level(neighbour);
			if (neighbour_level != source_level(kind)
				&& !supported(view, nx, y, nz))
				continue ;
			if (neighbour_level > 1U)
				level = std::max(level, neighbour_level - 1U);
		}
		return (level);
	}

	/* Lava in or next to the cell: its update has to wait for a lava turn. */
	static bool near_lava(View &view, int32_t x, int32_t y, int32_t z)
	{
		if (kind_of(view.block(x, y, z)) == KIND_LAVA
			|| kind_of(view.block(x, y + 1, z)) == KIND_LAVA)
			return (true);
		for (int32_t side = 0; side < 4; ++side)
			if (kind_of(view.block(x + SIDES[side][0], y, z + SIDES[side][1])) == KIND_LAVA)
				return (true);
		return (false);
	}

	static bool touches_water(View &view, int32_t x, int32_t y, int32_t z)
	{
		if (kind_of(view.block(x, y + 1, z)) == KIND_WATER)
			return (true);
		for (int32_t side = 0; side < 4; ++side)
			if (kind_of(view.block(x + SIDES[side][0], y, z + SIDES[side][1])) == KIND_WATER)
				return (true);
		return (false);
	}

	/* The block this cell should hold next, or the current one. */
	static uint32_t next_block(View &view, int32_t x, int32_t y, int32_t z,
		bool lava_turn)
	{
		const uint32_t current = view.block(x, y, z);
		const Kind kind = kind_of(current);
		uint32_t water_level;
		uint32_t lava_level = 0U;

		if (current == UNLOADED)
			return (current);
		if (kind == KIND_NONE && !is_open(current))
			return (current);
		/* Lava next to water sets: a source becomes obsidian, a flow
		 * cobblestone. */
		if (kind == KIND_LAVA && touches_water(view, x, y, z))
			return (current == VOXEL_GENERATOR_LAVA_BLOCK ? VOXEL_GENERATOR_OBSIDIAN_BLOCK
				: VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		if (kind == KIND_LAVA && !lava_turn)
			return (current);
		water_level = level_from_neighbours(view, KIND_WATER, x, y, z);
		if (lava_turn)
			lava_level = level_from_neighbours(view, KIND_LAVA, x, y, z);
		if (kind == KIND_LAVA && water_level > 0U)
			return (current == VOXEL_GENERATOR_LAVA_BLOCK ? VOXEL_GENERATOR_OBSIDIAN_BLOCK
				: VOXEL_GENERATOR_COBBLESTONE_BLOCK);
		/* When both claim an open cell the water gets it; the lava beside
		 * it then sets to stone on its own update. */
		if (water_level > 0U)
		{
			/* Two water sources beside a cell over solid ground make a new
			 * source there. */
			uint32_t sources = 0U;
			const uint32_t floor = view.block(x, y - 1, z);

			for (int32_t side = 0; side < 4; ++side)
				if (view.block(x + SIDES[side][0], y, z + SIDES[side][1])
					== VOXEL_GENERATOR_WATER_BLOCK)
					++sources;
			/* Solid ground, or another source, under it. */
			const bool firm = floor == VOXEL_GENERATOR_WATER_BLOCK
				|| (floor != UNLOADED && !is_open(floor) && kind_of(floor) == KIND_NONE);

			if (sources >= 2U && firm)
				water_level = VOXEL_WATER_SOURCE_LEVEL;
			if (current == VOXEL_GENERATOR_WATER_BLOCK)
				return (current);
			return (block_for_level(KIND_WATER, water_level));
		}
		if (lava_level > 0U)
		{
			if (current == VOXEL_GENERATOR_LAVA_BLOCK)
				return (current);
			return (block_for_level(KIND_LAVA, lava_level));
		}
		/* Nothing feeds this cell any more: a flow dries, a source stays. */
		if (kind == KIND_WATER && current != VOXEL_GENERATOR_WATER_BLOCK)
			return (GAME_VOXEL_AIR_BLOCK);
		if (kind == KIND_LAVA && current != VOXEL_GENERATOR_LAVA_BLOCK)
			return (GAME_VOXEL_AIR_BLOCK);
		return (current);
	}

	/* Adapter over the real world. */
	class WorldFluidWorld : public FluidWorld
	{
	  public:
		explicit WorldFluidWorld(World &world) : _world(world)
		{
		}

		bool block_at(int32_t x, int32_t y, int32_t z, uint32_t *block) const override
		{
			return (_world.block_id_at(x, y, z, block));
		}

		std::size_t apply(const std::vector<FluidChange> &changes) override
		{
			std::map<std::pair<int32_t, int32_t>, std::vector<WorldChunkBlockEdit> > groups;
			std::size_t applied = 0U;

			for (const FluidChange &change : changes)
			{
				const int32_t chunk_x = WorldCoordinates::floor_divide(change.x,
						GAME_VOXEL_CHUNK_WIDTH);
				const int32_t chunk_z = WorldCoordinates::floor_divide(change.z,
						GAME_VOXEL_CHUNK_DEPTH);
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
			{
				std::vector<WorldChunkBlockEdit> &edits = group->second;

				for (std::size_t first = 0U; first < edits.size();
					first += World::MAX_FLUID_CHUNK_EDITS)
				{
					const std::size_t count = std::min(World::MAX_FLUID_CHUNK_EDITS,
							edits.size() - first);

					if (_world.apply_simulation_updates(group->first.first, group->first.second,
							&edits[first], count) == FT_ERR_SUCCESS)
						applied += count;
				}
			}
			return (applied);
		}

	  private:
		World &_world;
	};
}

FluidSimulation::FluidSimulation() : _clock(0.0), _water_steps(0), _cells_changed(0U),
	_steps_taken(0U), _applying(false)
{
}

FluidSimulation::FluidSimulation(const FluidSimulation &other) : _clock(0.0),
	_water_steps(0), _cells_changed(0U), _steps_taken(0U), _applying(false)
{
	(void)other;
}

FluidSimulation::~FluidSimulation()
{
}

FluidSimulation &FluidSimulation::operator=(const FluidSimulation &other)
{
	(void)other;
	return (*this);
}

void FluidSimulation::reset()
{
	_queue.clear();
	_queued.clear();
	_scanned_chunks.clear();
	_clock = 0.0;
	_water_steps = 0;
}

void FluidSimulation::enqueue(const Position &position)
{
	if (_queued.size() >= MAXIMUM_PENDING || !_queued.insert(position).second)
		return ;
	_queue.push_back(position);
}

void FluidSimulation::wake(int32_t x, int32_t y, int32_t z)
{
	static const int32_t offsets[11][3] = {{0, 0, 0}, {1, 0, 0}, {-1, 0, 0},
		{0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
		/* Cells whose "is it supported" test looks at this cell. */
		{1, 1, 0}, {-1, 1, 0}, {0, 1, 1}, {0, 1, -1}};

	for (int32_t index = 0; index < 11; ++index)
	{
		Position position = {x + offsets[index][0], y + offsets[index][1],
			z + offsets[index][2]};

		if (position.y >= 0 && position.y < GAME_VOXEL_CHUNK_HEIGHT)
			enqueue(position);
	}
}

std::size_t FluidSimulation::pending() const
{
	return (_queue.size());
}

uint64_t FluidSimulation::cells_changed() const
{
	return (_cells_changed);
}

uint64_t FluidSimulation::steps_taken() const
{
	return (_steps_taken);
}

std::size_t FluidSimulation::step(FluidWorld &world, bool lava_turn)
{
	View view(world);
	std::vector<FluidChange> changes;
	std::vector<Position> deferred;
	const std::size_t count = std::min(_queue.size(), MAXIMUM_CELLS_PER_STEP);
	std::vector<Position> batch(_queue.begin(),
		_queue.begin() + static_cast<std::ptrdiff_t>(count));
	std::size_t applied;

	_queue.erase(_queue.begin(), _queue.begin() + static_cast<std::ptrdiff_t>(count));
	for (const Position &position : batch)
		_queued.erase(position);
	for (const Position &position : batch)
	{
		const uint32_t current = view.block(position.x, position.y, position.z);
		const uint32_t next = next_block(view, position.x, position.y, position.z,
				lava_turn);

		if (next == current)
		{
			/* Lava waits for its own turn. */
			if (!lava_turn && near_lava(view, position.x, position.y, position.z))
				deferred.push_back(position);
			continue ;
		}
		changes.push_back({position.x, position.y, position.z, current, next});
	}
	for (const Position &position : deferred)
		enqueue(position);
	++_steps_taken;
	if (changes.empty())
		return (0U);
	_applying = true;
	applied = world.apply(changes);
	_applying = false;
	_cells_changed += applied;
	for (const FluidChange &change : changes)
		wake(change.x, change.y, change.z);
	return (applied);
}

std::size_t FluidSimulation::settle(FluidWorld &world, std::size_t maximum_steps)
{
	std::size_t steps = 0U;

	while (steps < maximum_steps && !_queue.empty())
	{
		/* Lava moves on every fourth step, as in the game. */
		const bool lava_turn = (steps % static_cast<std::size_t>(LAVA_STEP_RATIO)) == 0U;

		step(world, lava_turn);
		++steps;
	}
	return (steps);
}

void FluidSimulation::block_changed(void *user_data, int32_t x, int32_t y, int32_t z)
{
	FluidSimulation *simulation = static_cast<FluidSimulation *>(user_data);

	if (simulation != nullptr && !simulation->_applying)
		simulation->wake(x, y, z);
}

void FluidSimulation::attach(World &world)
{
	(void)world.add_block_change_observer(&FluidSimulation::block_changed, this);
}

void FluidSimulation::detach(World &world)
{
	world.remove_block_change_observer(&FluidSimulation::block_changed, this);
}

/* Fluid left flowing in a chunk when it was saved (or never settled) is woken
 * as the chunk comes into range. Only sections whose palette holds a flowing
 * fluid are looked at, so ordinary terrain costs next to nothing. */
void FluidSimulation::scan_chunks(World &world, double camera_x, double camera_z)
{
	const int32_t centre_x = WorldCoordinates::floor_divide(
			static_cast<int32_t>(camera_x), GAME_VOXEL_CHUNK_WIDTH);
	const int32_t centre_z = WorldCoordinates::floor_divide(
			static_cast<int32_t>(camera_z), GAME_VOXEL_CHUNK_DEPTH);
	const int32_t radius = ACTIVE_RADIUS / GAME_VOXEL_CHUNK_WIDTH;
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
				bool has_flow = false;

				if (section.is_uniform() != FT_FALSE)
					has_flow = voxel_block_is_flowing_fluid(section.get_uniform_block()) == FT_TRUE;
				else
					for (uint16_t palette = 0U; palette < section.get_palette_size() && !has_flow;
						++palette)
						has_flow = voxel_block_is_flowing_fluid(section.get_palette_block(
									static_cast<uint8_t>(palette))) == FT_TRUE;
				if (!has_flow)
					continue ;
				for (int32_t local_y = 0; local_y < GAME_VOXEL_SECTION_EDGE; ++local_y)
					for (int32_t local_z = 0; local_z < GAME_VOXEL_CHUNK_DEPTH; ++local_z)
						for (int32_t local_x = 0; local_x < GAME_VOXEL_CHUNK_WIDTH; ++local_x)
						{
							const uint32_t block = section.get_block(static_cast<uint16_t>(
										(local_y * GAME_VOXEL_CHUNK_DEPTH + local_z)
										* GAME_VOXEL_CHUNK_WIDTH + local_x));

							if (voxel_block_is_flowing_fluid(block) == FT_TRUE)
								wake(chunk->world_x + local_x,
									section_index * GAME_VOXEL_SECTION_EDGE + local_y,
									chunk->world_z + local_z);
						}
			}
		}
}

void FluidSimulation::update(World &world, double camera_x, double camera_z,
	double delta_seconds)
{
	WorldFluidWorld adapter(world);
	int32_t budget = 3;

	scan_chunks(world, camera_x, camera_z);
	_clock += delta_seconds;
	/* A slow frame catches up in a few steps rather than all at once. */
	while (_clock >= WATER_STEP_SECONDS && budget > 0)
	{
		_clock -= WATER_STEP_SECONDS;
		++_water_steps;
		if (!_queue.empty())
			step(adapter, (_water_steps % LAVA_STEP_RATIO) == 0);
		--budget;
	}
	if (_clock > WATER_STEP_SECONDS * 4.0)
		_clock = WATER_STEP_SECONDS;
}
