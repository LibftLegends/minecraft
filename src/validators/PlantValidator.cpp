#include "../../src/validators/PlantValidator.hpp"
#include "../../src/coordinates/WorldCoordinates.hpp"
#include "../../src/inventory/MinecraftItemCatalog.hpp"
#include "../../src/inventory/MinecraftLootCatalog.hpp"
#include "../../src/world/PlantGrowth.hpp"
#include "../../src/world/World.hpp"
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <thread>

PlantValidator::PlantValidator()
{
}

PlantValidator::PlantValidator(const PlantValidator &other) : IValidator(other)
{
	*this = other;
}

PlantValidator::~PlantValidator()
{
}

PlantValidator &PlantValidator::operator=(const PlantValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	static int fail(const char *message)
	{
		std::fprintf(stderr, "plants: %s\n", message);
		return (1);
	}

	/* Grass over dirt over stone up to `ground` (the top block is at
	 * ground - 1), air above; light 15 unless something solid is overhead. */
	class GridPlantWorld : public PlantWorld
	{
	  public:
		explicit GridPlantWorld(int32_t ground) : _ground(ground)
		{
		}

		bool block_at(int32_t x, int32_t y, int32_t z, uint32_t *block) const override
		{
			std::map<std::array<int32_t, 3>, uint32_t>::const_iterator found;

			if (x < -64 || x > 64 || z < -64 || z > 64)
				return (false);
			found = _blocks.find({{x, y, z}});
			if (found != _blocks.end())
				*block = found->second;
			else if (y >= _ground)
				*block = GAME_VOXEL_AIR_BLOCK;
			else if (y == _ground - 1)
				*block = VOXEL_GENERATOR_GRASS_BLOCK;
			else if (y >= _ground - 4)
				*block = VOXEL_GENERATOR_DIRT_BLOCK;
			else
				*block = VOXEL_GENERATOR_STONE_BLOCK;
			return (true);
		}

		bool light_at(int32_t x, int32_t y, int32_t z, uint8_t *level) const override
		{
			uint32_t block = 0U;

			for (int32_t above = y + 1; above < y + 40; ++above)
				if (block_at(x, above, z, &block) && voxel_block_is_solid(block) == FT_TRUE
					&& voxel_block_occludes_faces(block) == FT_TRUE)
				{
					*level = 2U;
					return (true);
				}
			*level = 15U;
			return (true);
		}

		int32_t surface_at(int32_t x, int32_t z) const override
		{
			uint32_t block = 0U;

			for (int32_t y = 80; y > 0; --y)
				if (block_at(x, y, z, &block) && voxel_block_is_solid(block) == FT_TRUE)
					return (y);
			return (-1);
		}

		std::size_t apply(const std::vector<FluidChange> &changes) override
		{
			std::size_t applied = 0U;

			for (const FluidChange &change : changes)
			{
				uint32_t current = 0U;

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

		void set(PlantGrowth &growth, int32_t x, int32_t y, int32_t z, uint32_t block)
		{
			_blocks[{{x, y, z}}] = block;
			growth.note_change(x, y, z);
		}

		int32_t ground() const
		{
			return (_ground);
		}

		const std::map<std::array<int32_t, 3>, uint32_t> &blocks() const
		{
			return (_blocks);
		}

	  private:
		int32_t _ground;
		std::map<std::array<int32_t, 3>, uint32_t> _blocks;
	};

	/* Runs growth seconds until `done` or the limit; returns seconds used. */
	template <typename Done>
	static int32_t run_until(GridPlantWorld &world, PlantGrowth &growth, int32_t limit,
		Done done)
	{
		for (int32_t second = 1; second <= limit; ++second)
		{
			growth.step(world, 0, 0, static_cast<uint64_t>(second));
			if (done())
				return (second);
		}
		return (-1);
	}

	/* The shape of the tree standing on a sapling's cell, as sorted offsets. */
	static std::set<std::array<int32_t, 4> > tree_shape(const GridPlantWorld &world,
		int32_t base_x, int32_t base_y, int32_t base_z)
	{
		std::set<std::array<int32_t, 4> > shape;

		for (std::map<std::array<int32_t, 3>, uint32_t>::const_iterator entry = world.blocks().begin();
			entry != world.blocks().end(); ++entry)
			if (entry->second == VOXEL_GENERATOR_OAK_LOG_BLOCK
				|| entry->second == VOXEL_GENERATOR_OAK_LEAVES_BLOCK
				|| entry->second == VOXEL_GENERATOR_BIRCH_LOG_BLOCK
				|| entry->second == VOXEL_GENERATOR_BIRCH_LEAVES_BLOCK
				|| entry->second == VOXEL_GENERATOR_PINE_LOG_BLOCK
				|| entry->second == VOXEL_GENERATOR_PINE_LEAVES_BLOCK)
				shape.insert({{entry->first[0] - base_x, entry->first[1] - base_y,
					entry->first[2] - base_z, static_cast<int32_t>(entry->second)}});
		return (shape);
	}

	static int count_blocks(const GridPlantWorld &world, uint32_t block_id)
	{
		int count = 0;

		for (std::map<std::array<int32_t, 3>, uint32_t>::const_iterator entry = world.blocks().begin();
			entry != world.blocks().end(); ++entry)
			if (entry->second == block_id)
				++count;
		return (count);
	}

	static int check_saplings()
	{
		const uint32_t saplings[3] = {VOXEL_GENERATOR_SAPLING_OAK_BLOCK,
			VOXEL_GENERATOR_SAPLING_BIRCH_BLOCK, VOXEL_GENERATOR_SAPLING_PINE_BLOCK};
		const uint32_t logs[3] = {VOXEL_GENERATOR_OAK_LOG_BLOCK, VOXEL_GENERATOR_BIRCH_LOG_BLOCK,
			VOXEL_GENERATOR_PINE_LOG_BLOCK};
		const uint32_t leaves[3] = {VOXEL_GENERATOR_OAK_LEAVES_BLOCK,
			VOXEL_GENERATOR_BIRCH_LEAVES_BLOCK, VOXEL_GENERATOR_PINE_LEAVES_BLOCK};

		for (int species = 0; species < 3; ++species)
		{
			GridPlantWorld world(10);
			PlantGrowth growth;
			int32_t seconds;

			world.set(growth, 0, 10, 0, saplings[species]);
			if (growth.tracked() != 0U)
				return (fail("a sapling is tracked before the first step"));
			seconds = run_until(world, growth, 1200, [&]() { return (world.get(0, 10, 0) == logs[species]); });
			if (seconds < 0)
				return (fail("a sapling never grows into a tree"));
			if (growth.trees_grown() != 1U || growth.tracked() != 0U)
				return (fail("a grown sapling is still tracked or not counted"));
			if (count_blocks(world, logs[species]) < 3 || count_blocks(world, leaves[species]) < 8)
				return (fail("a grown tree has too few logs or leaves"));
			/* A tree of its own species only, with a straight trunk from the soil. */
			for (int32_t y = 10; y < 13; ++y)
				if (world.get(0, y, 0) != logs[species])
					return (fail("the trunk does not rise from the sapling's cell"));
			for (std::map<std::array<int32_t, 3>, uint32_t>::const_iterator entry = world.blocks().begin();
				entry != world.blocks().end(); ++entry)
				if ((entry->second == VOXEL_GENERATOR_OAK_LOG_BLOCK || entry->second == VOXEL_GENERATOR_BIRCH_LOG_BLOCK
						|| entry->second == VOXEL_GENERATOR_PINE_LOG_BLOCK) && entry->second != logs[species])
					return (fail("a sapling grew another species' wood"));
			if (world.get(0, 9, 0) != VOXEL_GENERATOR_GRASS_BLOCK)
				return (fail("growing a tree damaged the soil"));
		}
		return (0);
	}

	static int check_variety()
	{
		std::set<std::set<std::array<int32_t, 4> > > shapes;

		for (int32_t index = 0; index < 8; ++index)
		{
			GridPlantWorld world(10);
			PlantGrowth growth;
			const int32_t x = index * 7 - 25;

			world.set(growth, x, 10, 5, VOXEL_GENERATOR_SAPLING_OAK_BLOCK);
			if (run_until(world, growth, 2000, [&]() { return (growth.trees_grown() == 1U); }) < 0)
				return (fail("a sapling did not grow in the variety test"));
			shapes.insert(tree_shape(world, x, 10, 5));
		}
		if (shapes.size() < 6U)
			return (fail("saplings grow the same tree"));
		return (0);
	}

	static int check_conditions()
	{
		/* Light: under a roof nothing grows; with the roof gone it does. */
		{
			GridPlantWorld world(10);
			PlantGrowth growth;

			world.set(growth, 0, 10, 0, VOXEL_GENERATOR_SAPLING_OAK_BLOCK);
			world.set(growth, 0, 13, 0, VOXEL_GENERATOR_STONE_BLOCK);
			if (run_until(world, growth, 1500, [&]() { return (growth.trees_grown() > 0U); }) >= 0)
				return (fail("a sapling grows in the dark"));
			if (world.get(0, 10, 0) != VOXEL_GENERATOR_SAPLING_OAK_BLOCK)
				return (fail("a sapling in the dark was changed"));
			world.set(growth, 0, 13, 0, GAME_VOXEL_AIR_BLOCK);
			if (run_until(world, growth, 1500, [&]() { return (growth.trees_grown() > 0U); }) < 0)
				return (fail("a sapling does not grow once the light returns"));
		}
		/* Room: a block in the trunk's way stops it. */
		{
			GridPlantWorld world(10);
			PlantGrowth growth;

			world.set(growth, 0, 10, 0, VOXEL_GENERATOR_SAPLING_OAK_BLOCK);
			world.set(growth, 0, 11, 0, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
			if (run_until(world, growth, 1500, [&]() { return (growth.trees_grown() > 0U); }) >= 0)
				return (fail("a tree grows through solid stone"));
			world.set(growth, 0, 11, 0, GAME_VOXEL_AIR_BLOCK);
			/* Leaves settle around a block beside the trunk instead. */
			world.set(growth, 1, 12, 0, VOXEL_GENERATOR_COBBLESTONE_BLOCK);
			if (run_until(world, growth, 1500, [&]() { return (growth.trees_grown() > 0U); }) < 0)
				return (fail("a tree cannot grow around a block beside it"));
			if (world.get(1, 12, 0) != VOXEL_GENERATOR_COBBLESTONE_BLOCK)
				return (fail("a growing tree replaced a solid block"));
		}
		/* Soil: no soil, no sapling. */
		{
			GridPlantWorld world(10);
			PlantGrowth growth;

			world.set(growth, 0, 9, 0, VOXEL_GENERATOR_SAND_BLOCK);
			world.set(growth, 0, 10, 0, VOXEL_GENERATOR_SAPLING_BIRCH_BLOCK);
			growth.step(world, 0, 0, 1U);
			if (world.get(0, 10, 0) != GAME_VOXEL_AIR_BLOCK || growth.saplings_withered() != 1U)
				return (fail("a sapling on sand does not wither"));
			world.set(growth, 3, 9, 0, VOXEL_GENERATOR_DIRT_BLOCK);
			world.set(growth, 3, 10, 0, VOXEL_GENERATOR_SAPLING_BIRCH_BLOCK);
			growth.step(world, 0, 0, 2U);
			if (world.get(3, 10, 0) != VOXEL_GENERATOR_SAPLING_BIRCH_BLOCK)
				return (fail("a sapling on dirt withers"));
		}
		/* Edges: a tree near the loaded edge waits instead of being clipped. */
		{
			GridPlantWorld world(10);
			PlantGrowth growth;

			world.set(growth, 64, 10, 0, VOXEL_GENERATOR_SAPLING_OAK_BLOCK);
			if (run_until(world, growth, 800, [&]() { return (growth.trees_grown() > 0U); }) >= 0)
				return (fail("a tree grows into chunks that are not loaded"));
		}
		return (0);
	}

	static int check_grass()
	{
		GridPlantWorld world(10);
		PlantGrowth growth;
		PlantGrowth::Tuning tuning = PlantGrowth::default_tuning();

		/* Grass on the left, bare dirt on the right. */
		for (int32_t x = 1; x <= 24; ++x)
			for (int32_t z = -24; z <= 24; ++z)
				world.set(growth, x, 9, z, VOXEL_GENERATOR_DIRT_BLOCK);
		tuning.grass_samples_per_second = 400;
		growth.set_tuning(tuning);
		/* After one second the grass has not jumped more than a block. */
		growth.step(world, 0, 0, 1U);
		for (int32_t x = 3; x <= 24; ++x)
			if (world.get(x, 9, 0) == VOXEL_GENERATOR_GRASS_BLOCK)
				return (fail("grass jumps more than a block at a time"));
		for (int32_t second = 2; second <= 200; ++second)
			growth.step(world, 0, 0, static_cast<uint64_t>(second));
		for (int32_t x = 1; x <= 12; ++x)
			if (world.get(x, 9, 3) != VOXEL_GENERATOR_GRASS_BLOCK)
				return (fail("grass does not spread over bare dirt"));
		if (growth.grass_spread() < 100U)
			return (fail("too little grass spread"));
		/* Dirt under a roof stays dirt, whatever grass is next to it. */
		{
			GridPlantWorld shaded(10);
			PlantGrowth other;

			other.set_tuning(tuning);
			shaded.set(other, 1, 9, 0, VOXEL_GENERATOR_DIRT_BLOCK);
			shaded.set(other, 1, 12, 0, VOXEL_GENERATOR_STONE_BLOCK);
			for (int32_t second = 1; second <= 200; ++second)
				other.step(shaded, 0, 0, static_cast<uint64_t>(second));
			if (shaded.get(1, 9, 0) != VOXEL_GENERATOR_DIRT_BLOCK)
				return (fail("grass spreads in the dark"));
		}
		/* Grass with a block on top dies back to dirt. */
		{
			GridPlantWorld covered(10);
			PlantGrowth other;

			covered.set(other, 0, 10, 0, VOXEL_GENERATOR_OAK_PLANKS_BLOCK);
			other.step(covered, 0, 0, 1U);
			if (covered.get(0, 9, 0) != VOXEL_GENERATOR_DIRT_BLOCK)
				return (fail("grass under a block does not turn to dirt"));
			/* A torch, a flower or a sapling does not smother it. */
			covered.set(other, 5, 10, 0, VOXEL_GENERATOR_SAPLING_OAK_BLOCK);
			covered.set(other, 6, 10, 0, VOXEL_GENERATOR_TORCH_BLOCK);
			other.step(covered, 0, 0, 2U);
			if (covered.get(5, 9, 0) != VOXEL_GENERATOR_GRASS_BLOCK
				|| covered.get(6, 9, 0) != VOXEL_GENERATOR_GRASS_BLOCK)
				return (fail("a plant smothers the grass under it"));
		}
		return (0);
	}

	static int check_leaf_drops()
	{
		int32_t oak_saplings = 0;
		int32_t oak_fruit = 0;
		int32_t pine_saplings = 0;
		int32_t pine_other = 0;
		const int32_t trials = 20000;

		for (int32_t tick = 0; tick < trials; ++tick)
		{
			MinecraftLootDrop drop = {};

			if (MinecraftLootCatalog::resolve_tree_fruit(VOXEL_GENERATOR_OAK_LEAVES_BLOCK, tick % 97,
					60, tick / 97, static_cast<uint64_t>(tick), &drop) == FT_ERR_SUCCESS)
			{
				if (drop.item_id == MinecraftItemCatalog::BLOCK_ITEM_ID_BASE
					+ static_cast<int32_t>(VOXEL_GENERATOR_SAPLING_OAK_BLOCK))
					++oak_saplings;
				else if (drop.item_id == MinecraftItemCatalog::APPLE_ITEM_ID)
					++oak_fruit;
				else
					return (fail("oak leaves drop something unexpected"));
			}
			if (MinecraftLootCatalog::resolve_tree_fruit(VOXEL_GENERATOR_PINE_LEAVES_BLOCK, tick % 89,
					70, tick / 89, static_cast<uint64_t>(tick), &drop) == FT_ERR_SUCCESS)
			{
				if (drop.item_id == MinecraftItemCatalog::BLOCK_ITEM_ID_BASE
					+ static_cast<int32_t>(VOXEL_GENERATOR_SAPLING_PINE_BLOCK))
					++pine_saplings;
				else
					++pine_other;
			}
		}
		/* About an eighth each for apples and saplings from oak leaves. */
		if (oak_saplings < trials / 14 || oak_saplings > trials / 5
			|| oak_fruit < trials / 11 || oak_fruit > trials / 6)
			return (fail("oak leaves drop saplings and apples at the wrong rates"));
		if (pine_saplings < trials / 14 || pine_saplings > trials / 5 || pine_other != 0)
			return (fail("pine leaves drop the wrong things"));
		{
			MinecraftLootDrop drop = {};

			if (MinecraftLootCatalog::resolve_tree_fruit(VOXEL_GENERATOR_STONE_BLOCK, 0, 0, 0, 1U, &drop)
				== FT_ERR_SUCCESS)
				return (fail("stone drops a sapling"));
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
		PlantGrowth growth;
		PlantGrowth::Tuning tuning = PlantGrowth::default_tuning();
		int32_t sapling_x = 0;
		int32_t sapling_y = 0;
		int32_t sapling_z = 0;
		bool found = false;
		int result = 1;

		if (!world || world->initialize("integration-seed") != FT_ERR_SUCCESS
			|| !load_arena(*world, 0.5, 0.5))
			return (fail("the real world did not load"));
		/* Grass ground with open air around and above: a 9 x 9 x 12 box of
		 * free space over the sapling's cell. */
		for (int32_t z = -44; z <= 44 && !found; z += 3)
			for (int32_t x = -44; x <= 44 && !found; x += 3)
			{
				double top = 0.0;
				uint32_t ground = 0U;
				bool clear = true;

				if (!world->surface_top_at(x, z, &top))
					continue ;
				if (!world->block_id_at(x, static_cast<int32_t>(top) - 1, z, &ground)
					|| ground != VOXEL_GENERATOR_GRASS_BLOCK)
					continue ;
				for (int32_t dy = 0; dy < 12 && clear; ++dy)
					for (int32_t dz = -4; dz <= 4 && clear; ++dz)
						for (int32_t dx = -4; dx <= 4 && clear; ++dx)
						{
							uint32_t block = 0U;

							clear = world->block_id_at(x + dx, static_cast<int32_t>(top) + dy,
									z + dz, &block)
								&& (block == GAME_VOXEL_AIR_BLOCK
									|| voxel_block_is_replaceable(block) == FT_TRUE);
						}
				if (clear)
				{
					sapling_x = x;
					sapling_z = z;
					sapling_y = static_cast<int32_t>(top);
					found = true;
				}
			}
		if (!found)
		{
			world->destroy();
			return (fail("no open grass near the spawn"));
		}
		tuning.sapling_seconds = 4.0;
		growth.set_tuning(tuning);
		growth.attach(*world);
		if (world->place_block_at(sapling_x, sapling_y, sapling_z, VOXEL_GENERATOR_SAPLING_OAK_BLOCK)
			!= FT_ERR_SUCCESS)
		{
			world->destroy();
			return (fail("could not plant a sapling in the real world"));
		}
		/* Chunk light is computed in the background: wait until it covers the
		 * sapling, as it does within moments in the game. */
		{
			uint8_t light = 0U;
			const std::chrono::steady_clock::time_point deadline =
				std::chrono::steady_clock::now() + std::chrono::seconds(60);

			while (!world->light_level_at(sapling_x, sapling_y, sapling_z, &light)
				&& std::chrono::steady_clock::now() < deadline)
			{
				(void)world->update_around(0.5, 0.5, 0, 96);
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			}
			if (!world->light_level_at(sapling_x, sapling_y, sapling_z, &light) || light < 9U)
			{
				world->destroy();
				return (fail("the real world never lit the sapling"));
			}
		}
		for (int32_t second = 0; second < 240 && growth.trees_grown() == 0U; ++second)
		{
			growth.update(*world, 0.5, 0.5, 1.0);
			(void)world->update_around(0.5, 0.5, 0, 96);
		}
		{
			uint32_t base = 0U;
			uint32_t crown = 0U;

			world->block_id_at(sapling_x, sapling_y, sapling_z, &base);
			world->block_id_at(sapling_x, sapling_y + 3, sapling_z, &crown);
			if (growth.trees_grown() != 1U || base != VOXEL_GENERATOR_OAK_LOG_BLOCK
				|| (crown != VOXEL_GENERATOR_OAK_LOG_BLOCK && crown != VOXEL_GENERATOR_OAK_LEAVES_BLOCK))
				fail("the sapling did not grow into a tree in the real world");
			else
				result = 0;
		}
		growth.detach(*world);
		world->destroy();
		return (result);
	}
}

int PlantValidator::validate() const
{
	if (check_saplings() != 0 || check_variety() != 0 || check_conditions() != 0
		|| check_grass() != 0 || check_leaf_drops() != 0 || check_real_world() != 0)
		return (1);
	std::printf("plants: ok saplings to trees (3 species), variety, light, room, soil, "
		"grass spread and smothering, sapling drops, real world\n");
	return (0);
}
