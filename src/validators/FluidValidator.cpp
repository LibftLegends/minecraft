#include "../../src/validators/FluidValidator.hpp"
#include "../../src/coordinates/WorldCoordinates.hpp"
#include "../../src/movement/PlayerMovement.hpp"
#include "../../src/player/LavaBurn.hpp"
#include "../../src/world/FluidSimulation.hpp"
#include "../../src/world/World.hpp"
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <thread>

FluidValidator::FluidValidator()
{
}

FluidValidator::FluidValidator(const FluidValidator &other) : IValidator(other)
{
	*this = other;
}

FluidValidator::~FluidValidator()
{
}

FluidValidator &FluidValidator::operator=(const FluidValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	static int fail(const char *message)
	{
		std::fprintf(stderr, "fluids: %s\n", message);
		return (1);
	}

	/* A box of world: stone below `floor_y`, air above, and only the cells
	 * inside [-limit, limit] on X and Z loaded. */
	class GridWorld : public FluidWorld
	{
	  public:
		GridWorld(int32_t floor_y, int32_t limit) : _floor_y(floor_y), _limit(limit)
		{
		}

		bool block_at(int32_t x, int32_t y, int32_t z, uint32_t *block) const override
		{
			std::map<std::array<int32_t, 3>, uint32_t>::const_iterator found;

			if (x < -_limit || x > _limit || z < -_limit || z > _limit)
				return (false);
			found = _blocks.find({{x, y, z}});
			if (found != _blocks.end())
				*block = found->second;
			else
				*block = y < _floor_y ? VOXEL_GENERATOR_STONE_BLOCK : GAME_VOXEL_AIR_BLOCK;
			return (true);
		}

		std::size_t apply(const std::vector<FluidChange> &changes) override
		{
			std::size_t applied = 0U;

			for (const FluidChange &change : changes)
			{
				uint32_t current;

				if (block_at(change.x, change.y, change.z, &current) && current == change.expected)
				{
					_blocks[{{change.x, change.y, change.z}}] = change.block;
					++applied;
				}
			}
			return (applied);
		}

		uint32_t get(int32_t x, int32_t y, int32_t z) const
		{
			uint32_t block = 0U;

			block_at(x, y, z, &block);
			return (block);
		}

		void set(FluidSimulation &simulation, int32_t x, int32_t y, int32_t z, uint32_t block)
		{
			_blocks[{{x, y, z}}] = block;
			simulation.wake(x, y, z);
		}

		std::size_t fluid_cells() const
		{
			std::size_t count = 0U;

			for (std::map<std::array<int32_t, 3>, uint32_t>::const_iterator entry = _blocks.begin();
				entry != _blocks.end(); ++entry)
				if (voxel_block_is_water_fluid(entry->second) == FT_TRUE
					|| voxel_block_is_lava_fluid(entry->second) == FT_TRUE)
					++count;
			return (count);
		}

		const std::map<std::array<int32_t, 3>, uint32_t> &blocks() const
		{
			return (_blocks);
		}

	  private:
		int32_t _floor_y;
		int32_t _limit;
		std::map<std::array<int32_t, 3>, uint32_t> _blocks;
	};

	static uint32_t level(const GridWorld &world, int32_t x, int32_t y, int32_t z)
	{
		return (voxel_fluid_level(world.get(x, y, z)));
	}

	static int check_spreading()
	{
		GridWorld world(10, 40);
		FluidSimulation simulation;

		world.set(simulation, 0, 10, 0, VOXEL_GENERATOR_WATER_BLOCK);
		if (simulation.settle(world, 60) >= 60U || simulation.pending() != 0U)
			return (fail("a single source never settles"));
		/* Seven levels thinner with each block, in a diamond. */
		for (int32_t distance = 1; distance <= 7; ++distance)
			if (level(world, distance, 10, 0) != static_cast<uint32_t>(8 - distance)
				|| level(world, 0, 10, -distance) != static_cast<uint32_t>(8 - distance))
				return (fail("the flow does not thin by one level per block"));
		if (world.get(8, 10, 0) != GAME_VOXEL_AIR_BLOCK || level(world, 4, 10, 4) != 0U)
			return (fail("water spreads past its reach"));
		if (level(world, 3, 10, 4) != 1U)
			return (fail("the diamond has the wrong shape"));
		if (voxel_block_is_flowing_water(world.get(1, 10, 0)) != FT_TRUE
			|| world.get(0, 10, 0) != VOXEL_GENERATOR_WATER_BLOCK)
			return (fail("the source or its flow has the wrong block"));
		/* It never goes below the floor or above the source. */
		if (world.get(0, 9, 0) != VOXEL_GENERATOR_STONE_BLOCK || level(world, 1, 11, 0) != 0U)
			return (fail("water leaves its layer on flat ground"));
		/* Taking the source away dries everything up. */
		world.set(simulation, 0, 10, 0, GAME_VOXEL_AIR_BLOCK);
		if (simulation.settle(world, 80) >= 80U)
			return (fail("a cut-off flow never dries up"));
		if (world.fluid_cells() != 0U && [&]() {
				for (std::map<std::array<int32_t, 3>, uint32_t>::const_iterator entry
					= world.blocks().begin(); entry != world.blocks().end(); ++entry)
					if (voxel_block_is_water_fluid(entry->second) == FT_TRUE)
						return (true);
				return (false);
			}())
			return (fail("water is left after its source is removed"));
		return (0);
	}

	static int check_falling()
	{
		GridWorld world(0, 40);
		FluidSimulation simulation;

		/* A source on a pillar five blocks above the floor. */
		for (int32_t y = 0; y < 5; ++y)
			world.set(simulation, 0, y, 0, VOXEL_GENERATOR_STONE_BLOCK);
		world.set(simulation, 0, 5, 0, VOXEL_GENERATOR_STONE_BLOCK);
		world.set(simulation, 0, 6, 0, VOXEL_GENERATOR_WATER_BLOCK);
		/* Water beside the pillar top spreads off the edge and falls. */
		simulation.settle(world, 100);
		/* The cell beside the source (at the top) is full strength, the cell
		 * below it falls at full strength all the way to the floor. */
		if (level(world, 1, 6, 0) != 7U)
			return (fail("water does not leave the pillar top"));
		for (int32_t y = 0; y < 6; ++y)
			if (level(world, 2, y, 0) != 7U && level(world, 1, y, 0) != 7U)
				if (y > 0)
					return (fail("the waterfall is not a full-strength column"));
		/* The foot of the fall spreads along the floor. */
		if (level(world, 1, 0, 0) != 7U || level(world, 3, 0, 0) != 5U)
			return (fail("a waterfall does not spread where it lands"));
		return (0);
	}

	static int check_sources()
	{
		GridWorld world(10, 40);
		FluidSimulation simulation;

		/* Two sources with one cell between them make a third. */
		world.set(simulation, 0, 10, 0, VOXEL_GENERATOR_WATER_BLOCK);
		world.set(simulation, 2, 10, 0, VOXEL_GENERATOR_WATER_BLOCK);
		simulation.settle(world, 60);
		if (world.get(1, 10, 0) != VOXEL_GENERATOR_WATER_BLOCK)
			return (fail("water between two sources does not become a source"));
		/* Over a hole it must not. */
		{
			GridWorld hole(10, 40);
			FluidSimulation other;

			hole.set(other, 1, 9, 0, GAME_VOXEL_AIR_BLOCK);
			hole.set(other, 0, 10, 0, VOXEL_GENERATOR_WATER_BLOCK);
			hole.set(other, 2, 10, 0, VOXEL_GENERATOR_WATER_BLOCK);
			other.settle(hole, 80);
			if (hole.get(1, 10, 0) == VOXEL_GENERATOR_WATER_BLOCK)
				return (fail("a source forms over an open hole"));
		}
		/* A lone source never grows more sources. */
		{
			GridWorld lone(10, 40);
			FluidSimulation other;
			std::size_t sources = 0U;

			lone.set(other, 0, 10, 0, VOXEL_GENERATOR_WATER_BLOCK);
			other.settle(lone, 60);
			for (std::map<std::array<int32_t, 3>, uint32_t>::const_iterator entry
				= lone.blocks().begin(); entry != lone.blocks().end(); ++entry)
				if (entry->second == VOXEL_GENERATOR_WATER_BLOCK)
					++sources;
			if (sources != 1U)
				return (fail("a lone source multiplies"));
		}
		return (0);
	}

	static int check_lava()
	{
		GridWorld world(10, 40);
		FluidSimulation simulation;

		/* Lava spreads three blocks, slower than water. */
		world.set(simulation, 0, 10, 0, VOXEL_GENERATOR_LAVA_BLOCK);
		simulation.settle(world, 60);
		if (level(world, 1, 10, 0) != 3U || level(world, 3, 10, 0) != 1U
			|| world.get(4, 10, 0) != GAME_VOXEL_AIR_BLOCK)
			return (fail("lava does not spread three blocks"));
		/* Water arriving next to a lava source makes obsidian. */
		{
			GridWorld pair(10, 40);
			FluidSimulation other;

			pair.set(other, 0, 10, 0, VOXEL_GENERATOR_WATER_BLOCK);
			pair.set(other, 2, 10, 0, VOXEL_GENERATOR_LAVA_BLOCK);
			other.settle(pair, 60);
			if (pair.get(2, 10, 0) != VOXEL_GENERATOR_OBSIDIAN_BLOCK)
				return (fail("water beside a lava source does not make obsidian"));
		}
		/* Water onto flowing lava makes cobblestone. */
		{
			GridWorld pair(10, 40);
			FluidSimulation other;

			pair.set(other, 0, 10, 0, VOXEL_GENERATOR_LAVA_BLOCK);
			other.settle(pair, 30);
			pair.set(other, 5, 10, 0, VOXEL_GENERATOR_WATER_BLOCK);
			other.settle(pair, 80);
			if (pair.get(3, 10, 0) != VOXEL_GENERATOR_COBBLESTONE_BLOCK
				&& pair.get(2, 10, 0) != VOXEL_GENERATOR_COBBLESTONE_BLOCK)
				return (fail("water onto flowing lava does not make cobblestone"));
		}
		/* Water poured from above onto lava turns it to stone. */
		{
			GridWorld pair(10, 40);
			FluidSimulation other;

			pair.set(other, 0, 10, 0, VOXEL_GENERATOR_LAVA_BLOCK);
			pair.set(other, 0, 11, 0, VOXEL_GENERATOR_WATER_BLOCK);
			other.settle(pair, 60);
			if (pair.get(0, 10, 0) != VOXEL_GENERATOR_OBSIDIAN_BLOCK)
				return (fail("water above a lava source does not make obsidian"));
		}
		return (0);
	}

	static int check_obstacles()
	{
		GridWorld world(10, 40);
		FluidSimulation simulation;

		/* A wall stops the flow, glass included; a plant is washed away. */
		world.set(simulation, 1, 10, 0, VOXEL_GENERATOR_STONE_BLOCK);
		world.set(simulation, 0, 10, 1, VOXEL_GENERATOR_GLASS_BLOCK);
		world.set(simulation, -1, 10, 0, VOXEL_GENERATOR_SAPLING_OAK_BLOCK);
		world.set(simulation, 0, 10, -1, VOXEL_GENERATOR_TORCH_BLOCK);
		world.set(simulation, 0, 10, 0, VOXEL_GENERATOR_WATER_BLOCK);
		simulation.settle(world, 80);
		if (world.get(1, 10, 0) != VOXEL_GENERATOR_STONE_BLOCK
			|| world.get(0, 10, 1) != VOXEL_GENERATOR_GLASS_BLOCK)
			return (fail("water went through a solid block"));
		if (level(world, -1, 10, 0) != 7U)
			return (fail("a sapling is not washed away"));
		if (world.get(0, 10, -1) != VOXEL_GENERATOR_TORCH_BLOCK)
			return (fail("a torch was destroyed by water"));
		/* It flows around the wall. */
		if (level(world, 2, 10, 1) == 0U && level(world, 2, 10, -1) == 0U)
			return (fail("water does not flow around a wall"));
		return (0);
	}

	static int check_edges_and_order()
	{
		/* Only the loaded part of the world is touched. */
		{
			GridWorld world(10, 3);
			FluidSimulation simulation;

			world.set(simulation, 0, 10, 0, VOXEL_GENERATOR_WATER_BLOCK);
			simulation.settle(world, 60);
			for (std::map<std::array<int32_t, 3>, uint32_t>::const_iterator entry
				= world.blocks().begin(); entry != world.blocks().end(); ++entry)
				if (std::abs(entry->first[0]) > 3 || std::abs(entry->first[2]) > 3)
					return (fail("water was placed in an unloaded chunk"));
			if (level(world, 3, 10, 0) != 5U)
				return (fail("water does not reach the loaded edge"));
		}
		/* The result does not depend on the order cells are woken. */
		{
			GridWorld first(10, 30);
			GridWorld second(10, 30);
			FluidSimulation sim_first;
			FluidSimulation sim_second;
			const int32_t spots[4][2] = {{0, 0}, {6, 0}, {0, 6}, {6, 6}};

			for (int32_t index = 0; index < 4; ++index)
				first.set(sim_first, spots[index][0], 10, spots[index][1],
					VOXEL_GENERATOR_WATER_BLOCK);
			for (int32_t index = 3; index >= 0; --index)
				second.set(sim_second, spots[index][0], 10, spots[index][1],
					VOXEL_GENERATOR_WATER_BLOCK);
			sim_first.settle(first, 80);
			sim_second.settle(second, 80);
			if (first.blocks() != second.blocks())
				return (fail("the flow depends on the order of updates"));
		}
		/* A big flood stays bounded. */
		{
			GridWorld world(10, 60);
			FluidSimulation simulation;

			for (int32_t x = -20; x <= 20; x += 10)
				for (int32_t z = -20; z <= 20; z += 10)
					world.set(simulation, x, 10, z, VOXEL_GENERATOR_WATER_BLOCK);
			if (simulation.settle(world, 200) >= 200U)
				return (fail("a field of sources never settles"));
			if (world.fluid_cells() > 25U * 113U)
				return (fail("a field of sources makes too much water"));
		}
		return (0);
	}

	static int check_current_and_lava()
	{
		double push_x;
		double push_z;
		const uint32_t level7 = VOXEL_GENERATOR_FLOWING_WATER_BLOCK;
		const uint32_t level5 = voxel_flowing_water_for_level(5U);
		const uint32_t air = GAME_VOXEL_AIR_BLOCK;
		const uint32_t stone = VOXEL_GENERATOR_STONE_BLOCK;
		/* Neighbours: +x thinner, -x thicker, +z and -z solid. */
		const uint32_t slope[4] = {level5, VOXEL_GENERATOR_WATER_BLOCK, stone, stone};
		const uint32_t edge[4] = {air, stone, stone, stone};
		const uint32_t flat[4] = {level7, level7, level7, level7};

		PlayerMovement::current_push(level7, slope, &push_x, &push_z);
		if (push_x < PlayerMovement::CURRENT_SPEED * 0.99 || std::fabs(push_z) > 1e-9)
			return (fail("a current does not push towards thinner water"));
		PlayerMovement::current_push(level7, edge, &push_x, &push_z);
		if (push_x < PlayerMovement::CURRENT_SPEED * 0.99)
			return (fail("a current does not push towards an open edge"));
		PlayerMovement::current_push(level7, flat, &push_x, &push_z);
		if (std::fabs(push_x) > 1e-9 || std::fabs(push_z) > 1e-9)
			return (fail("level water pushes"));
		PlayerMovement::current_push(VOXEL_GENERATOR_WATER_BLOCK, edge, &push_x, &push_z);
		if (std::fabs(push_x) > 1e-9 || std::fabs(push_z) > 1e-9)
			return (fail("a source pushes"));
		/* Lava: an immediate burn, then one every half second, none outside. */
		{
			LavaBurn burn;
			int32_t total = 0;

			if (burn.update(0.016, false) != 0 || burn.update(0.016, true) != LavaBurn::DAMAGE)
				return (fail("lava does not burn at first touch"));
			for (int32_t frame = 0; frame < 125; ++frame)
				total += burn.update(1.0 / 60.0, true);
			if (total != 4 * LavaBurn::DAMAGE)
				return (fail("lava does not burn four times in two seconds"));
			if (burn.update(0.016, false) != 0 || burn.update(0.016, true) != LavaBurn::DAMAGE)
				return (fail("leaving lava does not reset the burn"));
		}
		return (0);
	}

	static bool load_arena(World &world, double x, double z)
	{
		const std::chrono::steady_clock::time_point deadline =
			std::chrono::steady_clock::now() + std::chrono::seconds(60);
		const int32_t chunk_x = WorldCoordinates::floor_divide(static_cast<int32_t>(std::floor(x)),
				GAME_VOXEL_CHUNK_WIDTH);
		const int32_t chunk_z = WorldCoordinates::floor_divide(static_cast<int32_t>(std::floor(z)),
				GAME_VOXEL_CHUNK_DEPTH);

		while (std::chrono::steady_clock::now() < deadline)
		{
			bool ready = true;

			if (world.update_around(x, z, 0, 96) != FT_ERR_SUCCESS)
				return (false);
			for (int32_t dz = -3; dz <= 3 && ready; ++dz)
				for (int32_t dx = -3; dx <= 3 && ready; ++dx)
				{
					const WorldChunk *chunk = world.find_chunk(chunk_x + dx, chunk_z + dz);

					if (chunk == nullptr || !chunk->initialized)
						ready = false;
				}
			if (ready)
				return (true);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		return (false);
	}

	static int check_real_world()
	{
		std::unique_ptr<World> world(new (std::nothrow) World());
		FluidSimulation simulation;
		std::vector<uint8_t> before;
		std::vector<uint8_t> after;
		int32_t source_x = 0;
		int32_t source_y = 0;
		int32_t source_z = 0;
		bool found = false;
		int result = 1;

		if (!world || world->initialize("integration-seed") != FT_ERR_SUCCESS
			|| !load_arena(*world, 0.5, 0.5))
			return (fail("the real world did not load"));
		/* A spot where all four neighbours are no higher than the ground at
		 * the source, so the flow has somewhere to go. */
		for (int32_t z = -20; z <= 20 && !found; z += 1)
			for (int32_t x = -20; x <= 20 && !found; x += 1)
			{
				double top = 0.0;
				double side = 0.0;
				bool open = true;
				const int32_t around[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

				if (!world->surface_top_at(x, z, &top))
					continue ;
				for (int32_t index = 0; index < 4 && open; ++index)
					open = world->surface_top_at(x + around[index][0], z + around[index][1],
							&side) && side <= top + 0.01 && side >= top - 0.01;
				if (open)
				{
					source_x = x;
					source_z = z;
					source_y = static_cast<int32_t>(std::floor(top));
					found = true;
				}
			}
		if (!found)
		{
			world->destroy();
			return (fail("no flat spot near the spawn"));
		}
		simulation.attach(*world);
		(void)world->serialize_fluid_state(before);
		{
			const WorldChunk *chunk = world->find_chunk(
					WorldCoordinates::floor_divide(source_x, GAME_VOXEL_CHUNK_WIDTH),
					WorldCoordinates::floor_divide(source_z, GAME_VOXEL_CHUNK_DEPTH));

			if (chunk == nullptr || world->replace_fluid_source_at(source_x, source_y,
					source_z, GAME_VOXEL_AIR_BLOCK, VOXEL_GENERATOR_WATER_BLOCK,
					chunk->voxel_revision) != FT_ERR_SUCCESS)
			{
				world->destroy();
				return (fail("could not place a source in the real world"));
			}
		}
		/* The edit woke the cells by itself; run the game loop's update. */
		if (simulation.pending() == 0U)
		{
			world->destroy();
			return (fail("a block edit did not wake the simulation"));
		}
		for (int32_t frame = 0; frame < 60; ++frame)
		{
			simulation.update(*world, 0.5, 0.5, 0.25);
			(void)world->update_around(0.5, 0.5, 0, 96);
		}
		{
			uint32_t east = 0U;
			uint32_t two_east = 0U;
			uint32_t west = 0U;

			world->block_id_at(source_x + 1, source_y, source_z, &east);
			world->block_id_at(source_x + 2, source_y, source_z, &two_east);
			world->block_id_at(source_x - 1, source_y, source_z, &west);
			if (voxel_block_is_flowing_water(east) != FT_TRUE
				|| voxel_fluid_level(east) != 7U || voxel_block_is_flowing_water(west) != FT_TRUE)
				fail("the real world's water does not flow beside the source");
			else if (voxel_fluid_level(two_east) != 0U && voxel_fluid_level(two_east) != 6U)
				fail("the real world's water thins unexpectedly");
			else
				result = 0;
		}
		/* Flow is stored in the chunks, not in the saved override list. */
		(void)world->serialize_fluid_state(after);
		if (result == 0 && before.size() + 64U < after.size())
			result = fail("flowing water used up the saved override list");
		/* Removing the source dries it all up again. */
		if (result == 0)
		{
			const WorldChunk *chunk = world->find_chunk(
					WorldCoordinates::floor_divide(source_x, GAME_VOXEL_CHUNK_WIDTH),
					WorldCoordinates::floor_divide(source_z, GAME_VOXEL_CHUNK_DEPTH));

			/* Sources are taken away like a bucket does. */
			if (chunk == nullptr || world->replace_fluid_source_at(source_x, source_y,
					source_z, VOXEL_GENERATOR_WATER_BLOCK, GAME_VOXEL_AIR_BLOCK,
					chunk->voxel_revision) != FT_ERR_SUCCESS)
				result = fail("could not remove the source");
			for (int32_t frame = 0; frame < 80 && result == 0; ++frame)
			{
				simulation.update(*world, 0.5, 0.5, 0.25);
				(void)world->update_around(0.5, 0.5, 0, 96);
			}
			if (result == 0)
			{
				uint32_t east = 1U;

				world->block_id_at(source_x + 1, source_y, source_z, &east);
				if (voxel_block_is_water_fluid(east) == FT_TRUE)
					result = fail("the real world's flow did not dry up");
			}
		}
		simulation.detach(*world);
		world->destroy();
		return (result);
	}
}

int FluidValidator::validate() const
{
	if (check_spreading() != 0 || check_falling() != 0 || check_sources() != 0
		|| check_lava() != 0 || check_current_and_lava() != 0 || check_obstacles() != 0 || check_edges_and_order() != 0
		|| check_real_world() != 0)
		return (1);
	std::printf("fluids: ok spreading, falling, drying, new sources, lava and water, "
		"obstacles, edges, order independence, currents, lava burn, real world\n");
	return (0);
}
