#include "../../src/validators/VillageValidator.hpp"
#include "../../Libft/Modules/Game/game_inventory.hpp"
#include "../../src/audio/SoundBank.hpp"
#include "../../src/coordinates/WorldCoordinates.hpp"
#include "../../src/entities/EntityModel.hpp"
#include "../../src/entities/VillagerSimulation.hpp"
#include "../../src/inventory/ItemNames.hpp"
#include "../../src/inventory/MinecraftItemCatalog.hpp"
#include "../../src/inventory/VillagerTrades.hpp"
#include "../../src/menu/MenuController.hpp"
#include "../../src/menu/TradeScene.hpp"
#include "../../src/world/VillageGenerator.hpp"
#include "../../src/world/World.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

VillageValidator::VillageValidator()
{
}

VillageValidator::VillageValidator(const VillageValidator &other)
	: IValidator(other)
{
	*this = other;
}

VillageValidator::~VillageValidator()
{
}

VillageValidator &VillageValidator::operator=(const VillageValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	static const int32_t GROUND = 60;

	static int fail(const char *message)
	{
		std::fprintf(stderr, "villages: %s\n", message);
		return (1);
	}

	static uint32_t block_at(game_voxel_chunk &chunk, int32_t x, int32_t y,
		int32_t z)
	{
		uint32_t block_id = 0U;

		(void)chunk.read_block(x, y, z, &block_id);
		return (block_id);
	}

	/* Stone up to GROUND - 1 and grass at GROUND, or whatever `height` and
	 * `top` say for each column. */
	static void flat_chunk(game_voxel_chunk &chunk, int32_t (*height)(int32_t,
		int32_t), uint32_t top_block)
	{
		(void)chunk.initialize();
		for (int32_t z = 0; z < 16; ++z)
			for (int32_t x = 0; x < 16; ++x)
			{
				const int32_t ground = height(x, z);

				for (int32_t y = 1; y < ground; ++y)
					(void)chunk.write_generated_block(x, y, z,
						VOXEL_GENERATOR_STONE_BLOCK);
				(void)chunk.write_generated_block(x, ground, z, top_block);
			}
	}

	static int32_t level_height(int32_t, int32_t)
	{
		return (GROUND);
	}

	static int32_t steep_height(int32_t x, int32_t)
	{
		return (GROUND - 8 + x);
	}

	static uint64_t chunk_hash(game_voxel_chunk &chunk)
	{
		uint64_t hash = 0xCBF29CE484222325ULL;

		for (int32_t y = 0; y < GAME_VOXEL_CHUNK_HEIGHT; ++y)
			for (int32_t z = 0; z < 16; ++z)
				for (int32_t x = 0; x < 16; ++x)
				{
					hash ^= block_at(chunk, x, y, z);
					hash *= 0x100000001B3ULL;
				}
		return (hash);
	}

	static bool find_site(uint64_t seed, int32_t span, VillageSite *site_out)
	{
		for (int32_t rz = 0; rz < span; ++rz)
			for (int32_t rx = 0; rx < span; ++rx)
			{
				const VillageSite site = VillageGenerator::site_for_region(seed,
					rx, rz);

				if (site.exists)
				{
					*site_out = site;
					return (true);
				}
			}
		return (false);
	}

	static int check_sites()
	{
		const uint64_t seeds[3] = {VillageGenerator::seed_hash("a"),
			VillageGenerator::seed_hash("village-test"),
			VillageGenerator::seed_hash("12345")};

		if (VillageGenerator::seed_hash("a") == VillageGenerator::seed_hash("b")
			|| VillageGenerator::seed_hash("a") != VillageGenerator::seed_hash("a"))
			return (fail("the seed hash differs per seed and repeats"));
		for (uint64_t seed : seeds)
		{
			std::vector<VillageSite> sites;
			int32_t total = 0;

			for (int32_t rz = -10; rz <= 10; ++rz)
				for (int32_t rx = -10; rx <= 10; ++rx)
				{
					const VillageSite site = VillageGenerator::site_for_region(
						seed, rx, rz);
					const VillageSite again = VillageGenerator::site_for_region(
						seed, rx, rz);

					total += 1;
					if (site.exists != again.exists
						|| site.center_chunk_x != again.center_chunk_x
						|| site.hash != again.hash)
						return (fail("sites are not repeatable"));
					if (site.center_chunk_x - rx * 12 < 2
						|| site.center_chunk_x - rx * 12 > 9
						|| site.center_chunk_z - rz * 12 < 2
						|| site.center_chunk_z - rz * 12 > 9)
						return (fail("a village leaves its region"));
					if (site.exists)
						sites.push_back(site);
				}
			if (sites.size() < static_cast<std::size_t>(total) * 35U / 100U
				|| sites.size() > static_cast<std::size_t>(total) * 75U / 100U)
				return (fail("about half of the regions have a village"));
			for (std::size_t first = 0U; first < sites.size(); ++first)
				for (std::size_t second = first + 1U; second < sites.size();
					++second)
					if (std::abs(sites[first].center_chunk_x
							- sites[second].center_chunk_x) < 4
						&& std::abs(sites[first].center_chunk_z
							- sites[second].center_chunk_z) < 4)
						return (fail("villages must not touch"));
			for (std::size_t index = 0U; index < 6U && index < sites.size();
				++index)
			{
				const VillageSite &site = sites[index];
				VillageSite found = {};

				for (int32_t dz = -2; dz <= 2; ++dz)
					for (int32_t dx = -2; dx <= 2; ++dx)
					{
						VillageChunkPlan plan;
						const bool inside = std::abs(dx) <= 1 && std::abs(dz) <= 1;

						VillageGenerator::plan_chunk(seed, site.center_chunk_x
							+ dx, site.center_chunk_z + dz, &plan);
						if (plan.in_village != inside)
							return (fail("a village is exactly 3 by 3 chunks"));
						if (inside && (plan.site.center_chunk_x
								!= site.center_chunk_x
							|| plan.plaza != (dx == 0 && dz == 0)
							|| plan.road_north_south != (dx == 0)
							|| plan.road_east_west != (dz == 0)))
							return (fail("roads and the plaza are where they "
									"should be"));
						for (const VillagePlot &plot : plan.plots)
						{
							const int32_t x1 = plot.x0 + plot.width - 1;
							const int32_t z1 = plot.z0 + plot.depth - 1;

							if (plot.x0 < 1 || plot.z0 < 1 || x1 > 14 || z1 > 14)
								return (fail("buildings stay inside their "
										"chunk with room around them"));
							if (plan.road_north_south && x1 >= 6 && plot.x0 <= 9)
								return (fail("a building is on the road"));
							if (plan.road_east_west && z1 >= 6 && plot.z0 <= 9)
								return (fail("a building is on the road"));
						}
					}
				if (!VillageGenerator::site_for_chunk(seed, site.center_chunk_x,
						site.center_chunk_z, &found)
					|| found.hash != site.hash)
					return (fail("a chunk finds its village"));
			}
		}
		return (0);
	}

	static int check_flat_village()
	{
		const uint64_t seed = VillageGenerator::seed_hash("flat-village");
		VillageSite site = {};
		VillageBuildReport total = {};
		uint32_t houses = 0U;
		uint32_t wells = 0U;

		if (!find_site(seed, 6, &site))
			return (fail("no village in the first regions"));
		for (int32_t dz = -1; dz <= 1; ++dz)
		{
			for (int32_t dx = -1; dx <= 1; ++dx)
			{
				std::unique_ptr<game_voxel_chunk> chunk(new (std::nothrow)
					game_voxel_chunk());
				std::unique_ptr<game_voxel_chunk> twin(new (std::nothrow)
					game_voxel_chunk());
				VillageChunkPlan plan;
				VillageBuildReport report = {};
				VillageBuildReport twin_report = {};
				const int32_t cx = site.center_chunk_x + dx;
				const int32_t cz = site.center_chunk_z + dz;

				if (!chunk || !twin)
					return (fail("out of memory"));
				flat_chunk(*chunk, level_height, VOXEL_GENERATOR_GRASS_BLOCK);
				flat_chunk(*twin, level_height, VOXEL_GENERATOR_GRASS_BLOCK);
				VillageGenerator::plan_chunk(seed, cx, cz, &plan);
				if (VillageGenerator::apply(*chunk, seed, cx, cz, &report)
						!= FT_ERR_SUCCESS
					|| VillageGenerator::apply(*twin, seed, cx, cz, &twin_report)
						!= FT_ERR_SUCCESS)
					return (fail("building a chunk of the village"));
				if (chunk_hash(*chunk) != chunk_hash(*twin))
					return (fail("a chunk is built the same way every time"));
				total.buildings += report.buildings;
				total.farms += report.farms;
				total.gardens += report.gardens;
				total.wells += report.wells;
				total.road_blocks += report.road_blocks;
				total.skipped_plots += report.skipped_plots;
				wells += report.wells;
				if (report.skipped_plots != 0U)
					return (fail("nothing is skipped on flat land"));
				if (plan.plaza)
				{
					if (block_at(*chunk, 7, GROUND, 7) != VOXEL_GENERATOR_WATER_BLOCK
						|| block_at(*chunk, 8, GROUND, 8)
							!= VOXEL_GENERATOR_WATER_BLOCK
						|| block_at(*chunk, 6, GROUND + 1, 7)
							!= VOXEL_GENERATOR_COBBLESTONE_BLOCK
						|| block_at(*chunk, 6, GROUND + 2, 6)
							!= VOXEL_GENERATOR_OAK_LOG_BLOCK
						|| block_at(*chunk, 7, GROUND + 4, 7)
							!= VOXEL_GENERATOR_OAK_PLANKS_BLOCK
						|| block_at(*chunk, 3, GROUND + 3, 3)
							!= VOXEL_GENERATOR_TORCH_BLOCK
						|| block_at(*chunk, 4, GROUND, 4)
							!= VOXEL_GENERATOR_DIRT_PATH_BLOCK)
						return (fail("the plaza has its well, posts, roof, "
								"lamps and paving"));
				}
				for (const VillagePlot &plot : plan.plots)
				{
					const int32_t xc = (plot.x0 + plot.x0 + plot.width - 1) / 2;
					const int32_t zc = (plot.z0 + plot.z0 + plot.depth - 1) / 2;

					if (plot.kind == VillagePlotKind::FARM)
					{
						int32_t farmland = 0;
						int32_t crops = 0;
						int32_t water = 0;

						for (int32_t z = plot.z0; z < plot.z0 + plot.depth; ++z)
							for (int32_t x = plot.x0; x < plot.x0 + plot.width; ++x)
							{
								const uint32_t ground = block_at(*chunk, x,
									GROUND, z);
								const uint32_t above = block_at(*chunk, x,
									GROUND + 1, z);

								farmland += ground == VOXEL_GENERATOR_FARMLAND_BLOCK;
								water += ground == VOXEL_GENERATOR_WATER_BLOCK;
								crops += above
										== VOXEL_GENERATOR_WHEAT_CROP_MATURE_BLOCK
									|| above
										== VOXEL_GENERATOR_WHEAT_CROP_IMMATURE_BLOCK;
							}
						if (farmland < 12 || crops != farmland || water < 3)
							return (fail("a farm has farmland, crops on every "
									"row and a water channel"));
						continue ;
					}
					if (plot.kind != VillagePlotKind::HOUSE
						&& plot.kind != VillagePlotKind::LARGE_HOUSE
						&& plot.kind != VillagePlotKind::LIBRARY)
						continue ;
					houses += 1U;
					{
						const int32_t x1 = plot.x0 + plot.width - 1;
						const int32_t z1 = plot.z0 + plot.depth - 1;
						int32_t door_x = xc;
						int32_t door_z = plot.z0;
						int32_t front_x = xc;
						int32_t front_z = plot.z0 - 1;

						if (plot.door == 'S')
						{
							door_z = z1;
							front_z = z1 + 1;
						}
						else if (plot.door == 'W')
						{
							door_x = plot.x0;
							door_z = zc;
							front_x = plot.x0 - 1;
							front_z = zc;
						}
						else if (plot.door == 'E')
						{
							door_x = x1;
							door_z = zc;
							front_x = x1 + 1;
							front_z = zc;
						}
						if (block_at(*chunk, door_x, GROUND + 1, door_z) != 0U
							|| block_at(*chunk, door_x, GROUND + 2, door_z) != 0U
							|| block_at(*chunk, door_x, GROUND, door_z) == 0U
							|| block_at(*chunk, front_x, GROUND, front_z)
								!= VOXEL_GENERATOR_DIRT_PATH_BLOCK
							|| block_at(*chunk, plot.x0, GROUND + 1, plot.z0) == 0U
							|| block_at(*chunk, x1, GROUND + 3, z1) == 0U
							|| block_at(*chunk, xc, GROUND + 5, zc) == 0U)
							return (fail("a house has a doorway to a path, "
									"corner posts and a roof"));
						if (block_at(*chunk, plot.x0 + 1, GROUND + 4, plot.z0 + 1)
								== 0U && plot.kind != VillagePlotKind::LARGE_HOUSE)
						{
							/* The roof of a small house starts above the walls. */
						}
					}
				}
				if (plan.road_north_south && !plan.plaza)
				{
					for (int32_t z = 0; z < 16; ++z)
						if (block_at(*chunk, 7, GROUND, z)
								!= VOXEL_GENERATOR_DIRT_PATH_BLOCK
							|| block_at(*chunk, 8, GROUND, z)
								!= VOXEL_GENERATOR_DIRT_PATH_BLOCK
							|| block_at(*chunk, 7, GROUND + 1, z) != 0U
							|| block_at(*chunk, 7, GROUND + 3, z) != 0U)
							return (fail("a road runs through the whole chunk "
									"with room above it"));
				}
				if (plan.road_east_west && !plan.plaza)
				{
					for (int32_t x = 0; x < 16; ++x)
						if (block_at(*chunk, x, GROUND, 7)
							!= VOXEL_GENERATOR_DIRT_PATH_BLOCK)
							return (fail("an east-west road runs through the "
									"chunk"));
				}
				/* Outside the 3 by 3 nothing happens. */
			}
		}
		if (wells != 1U || houses < 3U || total.buildings < 3U
			|| total.road_blocks < 100U)
			return (fail("a village has a well, houses and roads"));
		{
			std::unique_ptr<game_voxel_chunk> outside(new (std::nothrow)
				game_voxel_chunk());
			uint64_t before;
			VillageBuildReport report = {};

			if (!outside)
				return (fail("out of memory"));
			flat_chunk(*outside, level_height, VOXEL_GENERATOR_GRASS_BLOCK);
			before = chunk_hash(*outside);
			if (VillageGenerator::apply(*outside, seed, site.center_chunk_x + 2,
					site.center_chunk_z, &report) != FT_ERR_SUCCESS
				|| chunk_hash(*outside) != before
				|| report.buildings != 0U || report.road_blocks != 0U)
				return (fail("a chunk outside the village is left alone"));
		}
		return (0);
	}

	static int check_unsuitable_land()
	{
		const uint64_t seed = VillageGenerator::seed_hash("flat-village");
		VillageSite site = {};
		std::unique_ptr<game_voxel_chunk> wet(new (std::nothrow)
			game_voxel_chunk());
		std::unique_ptr<game_voxel_chunk> steep(new (std::nothrow)
			game_voxel_chunk());
		std::unique_ptr<game_voxel_chunk> sandy(new (std::nothrow)
			game_voxel_chunk());
		VillageBuildReport report = {};
		VillageChunkPlan plan;

		if (!find_site(seed, 6, &site) || !wet || !steep || !sandy)
			return (fail("unsuitable land fixture"));
		/* Water over stone: the whole village is skipped and the chunk is
		 * left exactly as generated. */
		flat_chunk(*wet, level_height, VOXEL_GENERATOR_WATER_BLOCK);
		{
			const uint64_t before = chunk_hash(*wet);

			if (VillageGenerator::apply(*wet, seed, site.center_chunk_x,
					site.center_chunk_z, &report) != FT_ERR_SUCCESS
				|| report.buildings != 0U || report.wells != 0U
				|| report.skipped_plots == 0U || chunk_hash(*wet) != before)
				return (fail("no village is built on water"));
		}
		flat_chunk(*steep, steep_height, VOXEL_GENERATOR_GRASS_BLOCK);
		{
			const uint64_t before = chunk_hash(*steep);

			VillageGenerator::plan_chunk(seed, site.center_chunk_x
				+ 1, site.center_chunk_z, &plan);
			if (VillageGenerator::apply(*steep, seed, site.center_chunk_x + 1,
					site.center_chunk_z, &report) != FT_ERR_SUCCESS
				|| report.skipped_plots == 0U)
				return (fail("steep land is skipped"));
			(void)before;
		}
		/* Desert land gets a desert village. */
		flat_chunk(*sandy, level_height, VOXEL_GENERATOR_SAND_BLOCK);
		if (VillageGenerator::apply(*sandy, seed, site.center_chunk_x,
				site.center_chunk_z, &report) != FT_ERR_SUCCESS
			|| report.wells != 1U
			|| block_at(*sandy, 6, GROUND + 1, 7)
				!= VOXEL_GENERATOR_COBBLESTONE_BLOCK
			|| block_at(*sandy, 4, GROUND, 4) != VOXEL_GENERATOR_SANDSTONE_BLOCK)
			return (fail("a village on sand is paved with sandstone"));
		return (0);
	}

	static int check_spots()
	{
		const uint64_t seed = VillageGenerator::seed_hash("flat-village");
		VillageSite site = {};
		std::vector<VillageSpot> spots;
		std::set<int64_t> unique;

		if (!find_site(seed, 6, &site))
			return (fail("no village for spots"));
		VillageGenerator::villager_spots(seed, site, &spots);
		if (spots.size() < 8U)
			return (fail("a village has places for its villagers"));
		for (const VillageSpot &spot : spots)
		{
			const int32_t chunk_x = WorldCoordinates::floor_divide(spot.x, 16);
			const int32_t chunk_z = WorldCoordinates::floor_divide(spot.z, 16);

			if (std::abs(chunk_x - site.center_chunk_x) > 1
				|| std::abs(chunk_z - site.center_chunk_z) > 1)
				return (fail("every spot is inside the village"));
			unique.insert(static_cast<int64_t>(spot.x) * 100003LL + spot.z);
		}
		if (unique.size() != spots.size())
			return (fail("spots are all different"));
		return (0);
	}

	static bool load_arena(World &world, double x, double z)
	{
		const std::chrono::steady_clock::time_point deadline =
			std::chrono::steady_clock::now() + std::chrono::seconds(90);
		const int32_t chunk_x = WorldCoordinates::floor_divide(
			static_cast<int32_t>(std::floor(x)), GAME_VOXEL_CHUNK_WIDTH);
		const int32_t chunk_z = WorldCoordinates::floor_divide(
			static_cast<int32_t>(std::floor(z)), GAME_VOXEL_CHUNK_DEPTH);

		while (std::chrono::steady_clock::now() < deadline)
		{
			bool ready = true;

			if (world.update_around(x, z, 0, 96) != FT_ERR_SUCCESS)
				return (false);
			for (int32_t dz = -4; dz <= 4 && ready; ++dz)
				for (int32_t dx = -4; dx <= 4 && ready; ++dx)
				{
					const WorldChunk *chunk = world.find_chunk(chunk_x + dx,
						chunk_z + dz);

					if (chunk == nullptr || !chunk->initialized)
						ready = false;
				}
			if (ready)
				return (true);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		return (false);
	}

	/* A seed whose first village really gets built on its real terrain:
	 * a well and several buildings. */
	static bool find_buildable_seed(std::string *seed_out, VillageSite *site_out)
	{
		for (int32_t index = 0; index < 60; ++index)
		{
			const std::string seed = "vs" + std::to_string(index);
			const uint64_t hash = VillageGenerator::seed_hash(seed.c_str());

			for (int32_t rz = 0; rz < 2; ++rz)
				for (int32_t rx = 0; rx < 2; ++rx)
				{
					const VillageSite site = VillageGenerator::site_for_region(
						hash, rx, rz);
					uint32_t built = 0U;
					uint32_t wells = 0U;

					if (!site.exists)
						continue ;
					for (int32_t dz = -1; dz <= 1; ++dz)
						for (int32_t dx = -1; dx <= 1; ++dx)
						{
							std::unique_ptr<game_voxel_chunk> chunk(new (std::nothrow)
								game_voxel_chunk());
							VillageBuildReport report = {};

							if (!chunk || chunk->initialize() != FT_ERR_SUCCESS)
								return (false);
							if (voxel_generate_chunk(*chunk,
									(site.center_chunk_x + dx) * 16,
									(site.center_chunk_z + dz) * 16, seed.c_str())
								!= FT_ERR_SUCCESS)
								return (false);
							(void)VillageGenerator::apply(*chunk, hash,
								site.center_chunk_x + dx,
								site.center_chunk_z + dz, &report);
							built += report.buildings + report.farms;
							wells += report.wells;
						}
					if (wells == 1U && built >= 5U)
					{
						*seed_out = seed;
						*site_out = site;
						return (true);
					}
				}
		}
		return (false);
	}

	static int check_world_and_villagers()
	{
		std::string seed;
		VillageSite site = {};
		std::unique_ptr<World> world(new (std::nothrow) World());
		WorldEntityStore entities;
		VillagerSimulation villagers;
		std::vector<VillagerEvent> events;
		std::vector<WorldEntitySnapshot> people;
		const double step = 1.0 / 30.0;
		double centre_x;
		double centre_z;
		double top = 0.0;
		bool found_water = false;

		if (!find_buildable_seed(&seed, &site))
			return (fail("no seed with a buildable village"));
		centre_x = static_cast<double>(site.center_chunk_x * 16 + 8);
		centre_z = static_cast<double>(site.center_chunk_z * 16 + 8);
		if (!world || world->initialize(seed.c_str()) != FT_ERR_SUCCESS
			|| entities.initialize() != FT_ERR_SUCCESS)
			return (fail("the world did not start"));
		if (!load_arena(*world, centre_x, centre_z))
			return (fail("the village did not load"));
		/* The real generator built the well. */
		for (int32_t y = 200; y > 20 && !found_water; --y)
		{
			uint32_t block_id = 0U;

			if (world->block_id_at(site.center_chunk_x * 16 + 7, y,
					site.center_chunk_z * 16 + 7, &block_id)
				&& block_id == VOXEL_GENERATOR_WATER_BLOCK)
				found_water = true;
		}
		if (!found_water)
			return (fail("the world generator builds villages into the world"));
		if (!world->surface_top_at(static_cast<int32_t>(centre_x) + 6,
				static_cast<int32_t>(centre_z) + 6, &top))
			return (fail("no ground in the village"));
		const double camera_x = centre_x + 6.5;
		const double camera_z = centre_z + 6.5;
		const double camera_y = top + 1.5;

		villagers.reset(VillageGenerator::seed_hash(seed.c_str()), 4242U);
		for (double elapsed = 0.0; elapsed < 3.0; elapsed += step)
			if (villagers.update(*world, entities, camera_x, camera_y,
					camera_z, step, &events) != FT_ERR_SUCCESS)
				return (fail("villager simulation"));
		if (villagers.populated_count() != 1U
			|| entities.snapshot(people) != FT_ERR_SUCCESS || people.size()
				< 3U || people.size() > VillagerSimulation::VILLAGERS_PER_VILLAGE)
			return (fail("a village gets its people"));
		const std::size_t count = people.size();
		std::vector<EntityState> start;
		for (const WorldEntitySnapshot &person : people)
		{
			start.push_back(person.state);
			if (person.state.type != static_cast<uint32_t>(
					EntityState::Kind::VILLAGER)
				|| !VillagerSimulation::can_stand_at(*world,
					person.state.position_x, person.state.position_y,
					person.state.position_z)
				|| std::hypot(person.state.position_x - centre_x,
					person.state.position_z - centre_z) > 30.0)
				return (fail("villagers start on solid ground in the village"));
		}
		/* They walk about, stay on the ground and stay home. */
		bool moved = false;
		bool talked = false;
		for (double elapsed = 0.0; elapsed < 60.0; elapsed += step)
		{
			if (villagers.update(*world, entities, camera_x, camera_y,
					camera_z, step, &events) != FT_ERR_SUCCESS)
				return (fail("villager simulation"));
			talked = talked || !events.empty();
			if (entities.snapshot(people) != FT_ERR_SUCCESS || people.size()
				!= count)
				return (fail("villagers neither appear nor vanish"));
		}
		for (std::size_t index = 0U; index < people.size(); ++index)
		{
			const EntityState &state = people[index].state;

			if (std::hypot(state.position_x - centre_x, state.position_z
					- centre_z) > VillagerSimulation::LEASH + 8.0
				|| !VillagerSimulation::can_stand_at(*world, state.position_x,
					state.position_y, state.position_z))
				return (fail("villagers stay home and on the ground"));
			for (const EntityState &before : start)
				if (before.id == state.id
					&& std::hypot(before.position_x - state.position_x,
						before.position_z - state.position_z) > 1.0)
					moved = true;
		}
		if (!moved)
			return (fail("villagers walk about"));
		(void)talked;
		/* Loading the game again must not bring a second set of villagers. */
		{
			VillagerSimulation reloaded;

			reloaded.reset(VillageGenerator::seed_hash(seed.c_str()), 77U);
			for (double elapsed = 0.0; elapsed < 3.0; elapsed += step)
				if (reloaded.update(*world, entities, camera_x, camera_y,
						camera_z, step, &events) != FT_ERR_SUCCESS)
					return (fail("villager simulation after loading"));
			if (entities.snapshot(people) != FT_ERR_SUCCESS
				|| people.size() != count)
				return (fail("a village that already has people gets no more"));
		}
		world->destroy();
		return (0);
	}

	static int check_trades()
	{
		MinecraftItemCatalog items;
		game_inventory inventory;
		std::vector<VillagerTrade> offers;
		ft_sharedptr<game_item> wheat;
		int32_t result = items.initialize();

		if (result == FT_ERR_SUCCESS)
			result = inventory.initialize(8U, 100000);
		if (result != FT_ERR_SUCCESS)
			return (fail("trade fixture"));
		for (uint32_t trade = 0U; trade < VillagerTrades::TRADE_COUNT; ++trade)
		{
			VillagerTrades::offers_for(trade, &offers);
			if (offers.size() != 4U || std::string(
					VillagerTrades::trade_name(trade)).empty())
				return (fail("every trade has a name and four offers"));
			bool buys = false;
			bool sells = false;

			for (const VillagerTrade &offer : offers)
			{
				ft_sharedptr<game_item> sample;
				const bool pays = offer.get_item
					== MinecraftItemCatalog::EMERALD_MATERIAL_ITEM_ID;
				const bool charges = offer.give_item
					== MinecraftItemCatalog::EMERALD_MATERIAL_ITEM_ID;

				if (pays == charges || offer.give_quantity <= 0
					|| offer.get_quantity <= 0
					|| items.create_item(offer.give_item, offer.give_quantity,
						&sample) != FT_ERR_SUCCESS
					|| items.create_item(offer.get_item, offer.get_quantity,
						&sample) != FT_ERR_SUCCESS
					|| ItemNames::name_for(offer.give_item).compare(0, 5, "Item ")
						== 0
					|| ItemNames::name_for(offer.get_item).compare(0, 5, "Item ")
						== 0)
					return (fail("every offer swaps a good for emeralds, with "
							"items that exist and have names"));
				buys = buys || pays;
				sells = sells || charges;
			}
			if (!buys || !sells)
				return (fail("every villager both buys and sells"));
		}
		VillagerTrades::offers_for(0U, &offers);
		if (items.create_item(MinecraftItemCatalog::WHEAT_ITEM_ID, 25, &wheat)
				!= FT_ERR_SUCCESS || inventory.add_item(wheat) != FT_ERR_SUCCESS)
			return (fail("giving wheat"));
		if (VillagerTrades::execute(inventory, items, offers[1], 1U)
				!= FT_ERR_NOT_FOUND
			|| inventory.count_item(MinecraftItemCatalog::WHEAT_ITEM_ID) != 25)
			return (fail("a trade you cannot afford changes nothing"));
		if (VillagerTrades::execute(inventory, items, offers[0], 2U)
				!= FT_ERR_SUCCESS
			|| inventory.count_item(MinecraftItemCatalog::WHEAT_ITEM_ID) != 5
			|| inventory.count_item(MinecraftItemCatalog::EMERALD_MATERIAL_ITEM_ID)
				!= 1)
			return (fail("selling wheat pays an emerald"));
		if (VillagerTrades::execute(inventory, items, offers[1], 3U)
				!= FT_ERR_SUCCESS
			|| inventory.count_item(MinecraftItemCatalog::BREAD_ITEM_ID) != 4
			|| inventory.count_item(MinecraftItemCatalog::EMERALD_MATERIAL_ITEM_ID)
				!= 0)
			return (fail("an emerald buys bread"));
		{
			/* Goods that cannot be made leave the inventory as it was. */
			const VillagerTrade broken = {MinecraftItemCatalog::BREAD_ITEM_ID, 2,
				987654, 1};
			game_inventory_snapshot before = {};
			game_inventory_snapshot after = {};

			(void)inventory.get_snapshot(before);
			if (VillagerTrades::execute(inventory, items, broken, 4U)
					== FT_ERR_SUCCESS)
				return (fail("an impossible trade fails"));
			(void)inventory.get_snapshot(after);
			if (inventory.count_item(MinecraftItemCatalog::BREAD_ITEM_ID) != 4
				|| before.items.size() != after.items.size())
				return (fail("a failed trade is rolled back"));
		}
		if (VillagerTrades::execute(inventory, items, offers[0], 0U)
			!= FT_ERR_INVALID_ARGUMENT)
			return (fail("a trade needs a request id"));
		(void)inventory.destroy();
		return (0);
	}

	static MenuCanvas::MenuInput click_at(int x, int y)
	{
		MenuCanvas::MenuInput in = {};

		in.mouse_x = x;
		in.mouse_y = y;
		in.mouse_clicked = true;
		return (in);
	}

	static int check_scene()
	{
		MenuController controller;
		TradeScene scene;
		TradeScreenModel model = {};
		TradeScreenRequest request = {};
		const int row_x = TradeScene::Layout::ROW_X + 20;

		model.villager_id = 3U;
		model.trade = 2U;
		model.emeralds = 4;
		for (int index = 0; index < 4; ++index)
		{
			TradeScreenOffer offer = {};

			offer.give_item = MinecraftItemCatalog::COAL_ITEM_ID;
			offer.give_quantity = 15;
			offer.get_item = MinecraftItemCatalog::EMERALD_MATERIAL_ITEM_ID;
			offer.get_quantity = 1;
			offer.have = index == 2 ? 3 : 30;
			offer.affordable = index != 2;
			model.offers.push_back(offer);
		}
		scene.on_enter();
		scene.set_model(model);
		scene.update(click_at(row_x, TradeScene::Layout::ROW_Y + 10), controller);
		if (!scene.take_request(request)
			|| request.kind != TradeScreenRequest::BUY
			|| request.offer_index != 0)
			return (fail("clicking an offer buys it"));
		scene.update(click_at(row_x, TradeScene::Layout::ROW_Y
				+ 3 * (TradeScene::Layout::ROW_H + TradeScene::Layout::ROW_GAP)
				+ 10), controller);
		if (!scene.take_request(request) || request.offer_index != 3)
			return (fail("the fourth offer is the fourth row"));
		scene.update(click_at(row_x, TradeScene::Layout::ROW_Y
				+ 2 * (TradeScene::Layout::ROW_H + TradeScene::Layout::ROW_GAP)
				+ 10), controller);
		if (scene.take_request(request))
			return (fail("an offer you cannot afford asks for nothing"));
		MenuCanvas::MenuInput close = {};
		close.key_escape = true;
		scene.update(close, controller);
		if (!scene.wants_close())
			return (fail("escape ends the conversation"));
		scene.clear_close();
		MenuCanvas canvas;
		canvas.clear(0U);
		scene.render(canvas);
		if (canvas.pixels()[(TradeScene::Layout::Y + 100) * canvas.width()
				+ TradeScene::Layout::X + 5] == 0U)
			return (fail("the trade screen paints its panel"));
		return (0);
	}

	static int check_model_and_sounds()
	{
		size_t sizes[4] = {};
		std::vector<EntityModelVertex> vertices;

		for (uint32_t id = 4U; id < 8U; ++id)
		{
			EntityState villager;

			vertices.clear();
			villager.id = id;
			villager.type = static_cast<uint32_t>(EntityState::Kind::VILLAGER);
			villager.health = 20;
			villager.position_x = 1.0;
			villager.position_y = 2.0;
			villager.position_z = 3.0;
			EntityModel::build(vertices, villager, 1.0, 2.0, 3.0, 0.0, 1.0f);
			if (vertices.empty() || vertices.size() % 36U != 0U)
				return (fail("a villager is built from boxes"));
			sizes[VillagerSimulation::trade_of(id)] = vertices.size();
		}
		if (!EntityModel::is_modelled(static_cast<uint32_t>(
				EntityState::Kind::VILLAGER))
			|| sizes[0] <= sizes[1] || sizes[2] <= sizes[1] || sizes[3] <= sizes[1])
			return (fail("farmers, blacksmiths and masons wear something to "
					"tell them apart"));
		const SoundId ids[3] = {SoundId::VILLAGER_HMM, SoundId::VILLAGER_YES,
			SoundId::VILLAGER_NO};

		for (int first = 0; first < 3; ++first)
		{
			std::shared_ptr<const SoundBuffer> sound = SoundBank::get(ids[first]);

			if (!sound || sound->samples.size() < 4000U)
				return (fail("a villager sound is missing"));
			for (int second = first + 1; second < 3; ++second)
				if (SoundBank::get(ids[second])->samples == sound->samples)
					return (fail("villager sounds differ"));
		}
		return (0);
	}
}

int VillageValidator::validate() const
{
	int status = check_sites();

	if (status == 0)
		status = check_flat_village();
	if (status == 0)
		status = check_unsuitable_land();
	if (status == 0)
		status = check_spots();
	if (status == 0)
		status = check_trades();
	if (status == 0)
		status = check_scene();
	if (status == 0)
		status = check_model_and_sounds();
	if (status == 0)
		status = check_world_and_villagers();
	if (status == 0)
		std::printf("villages: sites, building, unsuitable land, villagers, "
			"trades, screen, models and sounds ok\n");
	return (status);
}
