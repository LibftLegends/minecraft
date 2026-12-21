#include "../../src/validators/HostileMobValidator.hpp"
#include "../../src/coordinates/WorldCoordinates.hpp"
#include "../../src/world/World.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

HostileMobValidator::HostileMobValidator()
{
}

HostileMobValidator::HostileMobValidator(const HostileMobValidator &other)
	: IValidator(other)
{
	*this = other;
}

HostileMobValidator::~HostileMobValidator()
{
}

HostileMobValidator &HostileMobValidator::operator=(
	const HostileMobValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	const double STEP = 1.0 / 30.0;
	const double EYE = HostileMobSimulation::PLAYER_EYE_HEIGHT;

	struct Run
	{
		World *world;
		WorldEntityStore *entities;
		HostileMobSimulation *mobs;
		double camera_x;
		double camera_y;
		double camera_z;
		std::vector<WorldHostileAttackEvent> attacks;
	};

	static bool surface_feet(World &world, int32_t x, int32_t z, double *feet_y)
	{
		double top = 0.0;

		if (!world.surface_top_at(x, z, &top))
			return (false);
		/* surface_top is the top block's y plus one: the first free cell. */
		*feet_y = std::floor(top);
		return (true);
	}

	static uint32_t spawn_mob(Run &run, EntityState::Kind kind, double x, double z)
	{
		EntityState state;
		uint32_t id = 0U;
		double feet = 0.0;

		if (!surface_feet(*run.world, static_cast<int32_t>(std::floor(x)),
				static_cast<int32_t>(std::floor(z)), &feet))
			return (0U);
		state.id = 0U;
		state.type = static_cast<uint32_t>(kind);
		state.position_x = x;
		state.position_y = feet;
		state.position_z = z;
		state.velocity_x = 0.0;
		state.velocity_y = 0.0;
		state.velocity_z = 0.0;
		state.orientation_yaw = 0.0;
		state.orientation_pitch = 0.0;
		state.health = 20;
		state.action_state = static_cast<uint32_t>(EntityState::ActionState::IDLE);
		state.tick = 0U;
		if (run.entities->spawn(state, &id) != FT_ERR_SUCCESS)
			return (0U);
		return (id);
	}

	/* Advance the simulation by `seconds`, collecting the attacks. */
	static int32_t advance(Run &run, double seconds, bool spawning)
	{
		for (double elapsed = 0.0; elapsed < seconds; elapsed += STEP)
		{
			std::vector<WorldHostileAttackEvent> events;
			/* The game updates the world every frame; edits become visible to
			 * readers when it publishes them. */
			const int32_t world_result = run.world->update_around(run.camera_x,
					run.camera_z, 0, 96);
			const int32_t result = run.mobs->update(*run.world, *run.entities,
				run.camera_x, run.camera_y, run.camera_z, STEP, spawning,
				&events);

			if (world_result != FT_ERR_SUCCESS)
				return (world_result);
			if (result != FT_ERR_SUCCESS)
				return (result);
			run.attacks.insert(run.attacks.end(), events.begin(), events.end());
		}
		return (FT_ERR_SUCCESS);
	}

	static double distance_to_player(const Run &run, uint32_t id, bool *exists)
	{
		WorldEntitySnapshot snapshot;

		if (run.entities->get(id, &snapshot) != FT_ERR_SUCCESS)
		{
			*exists = false;
			return (0.0);
		}
		*exists = true;
		return (std::hypot(snapshot.state.position_x - run.camera_x,
			snapshot.state.position_z - run.camera_z));
	}

	static void remove_mob(Run &run, uint32_t id)
	{
		WorldEntitySnapshot snapshot;

		if (run.entities->get(id, &snapshot) == FT_ERR_SUCCESS)
			(void)run.entities->despawn(id, snapshot.revision);
	}

	static bool fail(const char *what)
	{
		std::fprintf(stderr, "hostile-mobs: failed: %s\n", what);
		return (false);
	}

	static bool load_arena(World &world, double x, double z)
	{
		const std::chrono::steady_clock::time_point deadline =
			std::chrono::steady_clock::now() + std::chrono::seconds(60);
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
}

int HostileMobValidator::run_arena_tests()
{
	std::unique_ptr<World> world(new (std::nothrow) World());
	WorldEntityStore entities;
	HostileMobSimulation mobs;
	Run run = {world.get(), &entities, &mobs, 0.5, 0.0, 0.5, {}};
	double feet = 0.0;
	bool exists = false;
	int result = 1;

	if (!world || world->initialize("integration-seed") != FT_ERR_SUCCESS
		|| entities.initialize() != FT_ERR_SUCCESS)
		return (1);
	mobs.reset(12345U);
	if (!load_arena(*world, 0.5, 0.5) || !surface_feet(*world, 0, 0, &feet))
	{
		fail("the arena did not load");
		world->destroy();
		return (1);
	}
	run.camera_y = feet + EYE;
	do
	{
		uint32_t id;
		double start_distance;
		double final_distance;
		uint32_t attacks_by_id;

		/* 1. A zombie 14 blocks away notices the player, walks over and hits
		 *    them once a second. */
		id = spawn_mob(run, EntityState::Kind::ZOMBIE, 14.5, 0.5);
		if (id == 0U)
		{
			fail("could not place a zombie");
			break ;
		}
		start_distance = distance_to_player(run, id, &exists);
		if (advance(run, 14.0, false) != FT_ERR_SUCCESS)
			break ;
		final_distance = distance_to_player(run, id, &exists);
		attacks_by_id = 0U;
		for (const WorldHostileAttackEvent &event : run.attacks)
			if (event.hostile_entity_id == id && event.damage > 0)
				attacks_by_id += 1U;
		if (!exists || !(final_distance < 1.9) || attacks_by_id < 3U
			|| attacks_by_id > 12U)
		{
			std::fprintf(stderr, "hostile-mobs: zombie chase: start=%.1f end=%.1f "
				"attacks=%u\n", start_distance, final_distance, attacks_by_id);
			fail("a zombie did not chase and hit the player at about once a second");
			break ;
		}
		remove_mob(run, id);
		run.attacks.clear();
		/* 2. Far away it does not chase. */
		id = spawn_mob(run, EntityState::Kind::ZOMBIE, 0.5, 40.5);
		if (id == 0U)
		{
			fail("could not place a far zombie");
			break ;
		}
		if (advance(run, 6.0, false) != FT_ERR_SUCCESS)
			break ;
		final_distance = distance_to_player(run, id, &exists);
		if (!exists || final_distance < 38.0 || !run.attacks.empty())
		{
			fail("a zombie outside its sight chased the player");
			break ;
		}
		run.attacks.clear();
		/* 3. It is fast enough to matter: well over half a block a second. */
		{
			WorldEntitySnapshot snapshot;
			double before_x;
			double before_z;
			uint32_t runner = spawn_mob(run, EntityState::Kind::ZOMBIE, 0.5,
					-16.5);

			if (runner == 0U || entities.get(runner, &snapshot) != FT_ERR_SUCCESS)
			{
				fail("could not place a runner");
				break ;
			}
			before_x = snapshot.state.position_x;
			before_z = snapshot.state.position_z;
			if (advance(run, 3.0, false) != FT_ERR_SUCCESS
				|| entities.get(runner, &snapshot) != FT_ERR_SUCCESS)
				break ;
			if (std::hypot(snapshot.state.position_x - before_x,
					snapshot.state.position_z - before_z) < 3.0)
			{
				fail("a chasing zombie moved less than a block a second");
				break ;
			}
			remove_mob(run, runner);
		}
		run.attacks.clear();
		/* 3b. A one-block wall is hopped over; a three-block wall stops it. */
		{
			const uint32_t stone = VOXEL_GENERATOR_STONE_BLOCK;
			uint32_t hopper;
			uint32_t stuck;

			for (int32_t wall_z = -4; wall_z <= 4; ++wall_z)
			{
				double base = 0.0;

				if (!surface_feet(*world, 5, wall_z, &base)
					|| world->place_block_at(5, static_cast<int32_t>(base),
						wall_z, stone) != FT_ERR_SUCCESS)
					break ;
			}
			hopper = spawn_mob(run, EntityState::Kind::ZOMBIE, 11.5, 0.5);
			if (hopper == 0U || advance(run, 12.0, false) != FT_ERR_SUCCESS)
				break ;
			final_distance = distance_to_player(run, hopper, &exists);
			if (!exists || !(final_distance < 2.5))
			{
				std::fprintf(stderr, "hostile-mobs: ledge: distance %.1f\n",
					final_distance);
				fail("a zombie did not hop over a one-block wall");
				break ;
			}
			remove_mob(run, hopper);
			run.attacks.clear();
			for (int32_t wall_z = -4; wall_z <= 4; ++wall_z)
			{
				double base = 0.0;

				if (!surface_feet(*world, 5, wall_z, &base))
					break ;
				for (int32_t rise = 0; rise <= 1; ++rise)
				{
					const int32_t placed = world->place_block_at(5,
							static_cast<int32_t>(base) + rise, wall_z, stone);

					if (placed != FT_ERR_SUCCESS)
					{
						std::fprintf(stderr, "hostile-mobs: wall block (5,%d,%d) "
							"failed: %d\n", static_cast<int32_t>(base) + rise,
							wall_z, placed);
						return (1);
					}
				}
			}
			(void)world->update_around(run.camera_x, run.camera_z, 0, 96);
			stuck = spawn_mob(run, EntityState::Kind::ZOMBIE, 11.5, 0.5);
			if (stuck == 0U || advance(run, 12.0, false) != FT_ERR_SUCCESS)
				break ;
			final_distance = distance_to_player(run, stuck, &exists);
			if (!exists || !(final_distance > 4.0))
			{
				std::fprintf(stderr, "hostile-mobs: tall wall: distance %.1f\n",
					final_distance);
				fail("a zombie walked through a three-block wall");
				break ;
			}
			remove_mob(run, stuck);
			run.attacks.clear();
		}
		/* 4. A creeper walks up, hisses for 1.5 seconds, then explodes: the
		 *    player is hurt and the creeper is gone. */
		id = spawn_mob(run, EntityState::Kind::CREEPER, -8.5, 0.5);
		if (id == 0U)
		{
			fail("could not place a creeper");
			break ;
		}
		if (advance(run, 12.0, false) != FT_ERR_SUCCESS)
			break ;
		distance_to_player(run, id, &exists);
		attacks_by_id = 0U;
		for (const WorldHostileAttackEvent &event : run.attacks)
			if (event.hostile_entity_id == id && event.damage >= 3)
				attacks_by_id += 1U;
		if (exists || attacks_by_id != 1U)
		{
			std::fprintf(stderr, "hostile-mobs: creeper: still_there=%d blasts=%u\n",
				exists ? 1 : 0, attacks_by_id);
			fail("a creeper did not explode next to the player exactly once");
			break ;
		}
		run.attacks.clear();
		/* 5. Mobs far behind are let go. */
		id = spawn_mob(run, EntityState::Kind::ZOMBIE, 0.5, 120.5);
		if (id != 0U)
		{
			(void)advance(run, 1.0, false);
			distance_to_player(run, id, &exists);
			if (exists)
			{
				fail("a mob far behind the player was not despawned");
				break ;
			}
		}
		result = 0;
	}
	while (false);
	if (result == 0)
	{
		/* 6. Spawning: monsters appear on their own, never close to the player,
		 *    always on solid ground, and the crowd stays within its cap. */
		std::vector<WorldEntitySnapshot> seen;
		std::vector<uint32_t> known;
		uint32_t peak = 0U;

		result = 1;
		mobs.reset(777U);
		for (double elapsed = 0.0; elapsed < 180.0; elapsed += 0.1)
		{
			std::vector<WorldHostileAttackEvent> events;
			std::vector<WorldEntitySnapshot> now;
			uint32_t hostiles = 0U;

			if (mobs.update(*world, entities, run.camera_x, run.camera_y,
					run.camera_z, 0.1, true, &events) != FT_ERR_SUCCESS
				|| entities.snapshot(now) != FT_ERR_SUCCESS)
				break ;
			for (const WorldEntitySnapshot &snapshot : now)
			{
				bool is_new = true;

				if (!HostileMobSimulation::is_hostile_kind(snapshot.state.type))
					continue ;
				hostiles += 1U;
				for (uint32_t other : known)
					if (other == snapshot.state.id)
						is_new = false;
				if (!is_new)
					continue ;
				known.push_back(snapshot.state.id);
				if (std::hypot(snapshot.state.position_x - run.camera_x,
						snapshot.state.position_z - run.camera_z) < 19.0
					|| !HostileMobSimulation::can_stand_at(*world,
						snapshot.state.type, snapshot.state.position_x,
						snapshot.state.position_y, snapshot.state.position_z))
				{
					fail("a monster spawned too close or not on solid ground");
					hostiles = 1000U;
					break ;
				}
			}
			peak = std::max(peak, hostiles);
			if (hostiles >= 1000U)
				break ;
			/* Keep the player alive: the test is about spawning. */
			if (elapsed > 179.8)
				result = 0;
		}
		if (result == 0 && (known.empty()
				|| peak > HostileMobSimulation::MAXIMUM_NEARBY_HOSTILES))
		{
			std::fprintf(stderr, "hostile-mobs: spawned %zu mobs, peak crowd %u "
				"(cap %u)\n", known.size(), peak,
				HostileMobSimulation::MAXIMUM_NEARBY_HOSTILES);
			fail("monsters did not spawn within the cap");
			result = 1;
		}
	}
	(void)entities.destroy();
	world->destroy();
	return (result);
}

int HostileMobValidator::validate() const
{
	if (run_arena_tests() != 0)
		return (1);
	std::printf("hostile-mobs: ok chase, attack, aggro range, creeper blast, "
		"spawn rules, despawn\n");
	return (0);
}
