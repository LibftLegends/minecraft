#include "../../src/validators/BowValidator.hpp"
#include "../../Libft/Modules/Game/game_character.hpp"
#include "../../Libft/Modules/Game/game_item.hpp"
#include "../../src/app/GameSessionPersistence.hpp"
#include "../../src/audio/SoundBank.hpp"
#include "../../src/coordinates/WorldCoordinates.hpp"
#include "../../src/entities/EntityModel.hpp"
#include "../../src/entities/FirstPersonArm.hpp"
#include "../../src/entities/HostileMobSimulation.hpp"
#include "../../src/entities/ProjectileClock.hpp"
#include "../../src/entities/WorldEntityStore.hpp"
#include "../../src/entities/WorldItemStore.hpp"
#include "../../src/entities/WorldProjectileSimulation.hpp"
#include "../../src/entities/WorldSpawnerStore.hpp"
#include "../../src/inventory/MinecraftItemCatalog.hpp"
#include "../../src/player/BowDraw.hpp"
#include "../../src/transactions/GameTransactionJournal.hpp"
#include "../../src/transactions/WorldProjectileLaunchTransaction.hpp"
#include "../../src/world/World.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <memory>
#include <thread>
#include <vector>

BowValidator::BowValidator()
{
}

BowValidator::BowValidator(const BowValidator &other) : IValidator(other)
{
	*this = other;
}

BowValidator::~BowValidator()
{
}

BowValidator &BowValidator::operator=(const BowValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	/* The snapshot goes in the system's temporary directory, whatever the
	 * platform calls it. */
	static const char *snapshot_path()
	{
		static const std::string path = (std::filesystem::temp_directory_path()
			/ "ft_vox_bow_validator.snapshot").string();

		return (path.c_str());
	}

	static int fail(const char *message)
	{
		std::fprintf(stderr, "bow: %s\n", message);
		return (1);
	}

	static bool nearly_equal(double left, double right, double tolerance = 1.0e-6)
	{
		return (std::fabs(left - right) <= tolerance);
	}

	static int check_draw_rules()
	{
		BowDraw draw;
		BowDraw::Result result;

		if (!nearly_equal(BowDraw::power_for(0.0), 0.0, 0.0) || !nearly_equal(BowDraw::power_for(1.0), 1.0)
			|| !nearly_equal(BowDraw::power_for(0.5), 5.0 / 12.0)
			|| BowDraw::power_for(0.6) <= BowDraw::power_for(0.5)
			|| !nearly_equal(BowDraw::power_for(2.0), 1.0))
			return (fail("power grows from 0 to 1 and a half pull is a bit "
					"under half the power"));
		if (draw.update(0.1, false, true).event != BowDraw::Event::NONE
			|| draw.drawing())
			return (fail("nothing happens without the button"));
		result = draw.update(0.016, true, true);
		if (result.event != BowDraw::Event::DRAW_STARTED || !draw.drawing())
			return (fail("pressing starts the pull"));
		(void)draw.update(0.484, true, true);
		if (!nearly_equal(draw.fraction(), 0.5, 0.05)
			|| draw.update(0.0, true, true).event != BowDraw::Event::NONE)
			return (fail("holding pulls the string back"));
		result = draw.update(0.0, false, true);
		if (result.event != BowDraw::Event::RELEASED
			|| !nearly_equal(result.power, BowDraw::power_for(0.5), 0.05)
			|| draw.drawing() || !nearly_equal(draw.fraction(), 0.0, 0.0))
			return (fail("letting go shoots with the power of the pull"));
		/* A pull that is too short is cancelled. */
		(void)draw.update(0.0, true, true);
		(void)draw.update(0.05, true, true);
		if (draw.update(0.0, false, true).event != BowDraw::Event::CANCELED)
			return (fail("a short pull is cancelled"));
		/* A long pull is as hard as the bow goes and no more. */
		(void)draw.update(0.0, true, true);
		(void)draw.update(5.0, true, true);
		if (!nearly_equal(draw.fraction(), 1.0, 0.0))
			return (fail("the pull stops at full"));
		result = draw.update(0.0, false, true);
		if (result.event != BowDraw::Event::RELEASED || !nearly_equal(result.power, 1.0))
			return (fail("a full pull shoots with full power"));
		/* Losing the bow or the arrows in the middle of a pull cancels it. */
		(void)draw.update(0.0, true, true);
		(void)draw.update(0.5, true, true);
		if (draw.update(0.016, true, false).event != BowDraw::Event::CANCELED
			|| draw.drawing())
			return (fail("losing the arrows cancels the pull"));
		/* Holding the button from before does not start a new pull. */
		if (draw.update(0.5, true, true).event != BowDraw::Event::NONE)
			return (fail("a held button does not start another pull"));
		(void)draw.update(0.016, false, true);
		if (draw.update(0.016, true, true).event != BowDraw::Event::DRAW_STARTED)
			return (fail("releasing and pressing again starts a pull"));
		/* No arrows: pressing does nothing. */
		draw.reset();
		if (draw.update(0.016, true, false).event != BowDraw::Event::NONE
			|| draw.drawing())
			return (fail("no arrows, no pull"));
		return (0);
	}

	struct Fixture
	{
		MinecraftItemCatalog items;
		MinecraftRecipeCatalog recipes;
		game_character character;
		WorldItemStore world_items;
		WorldEntityStore entities;
		GameTransactionJournal journal;
	};

	static int32_t write_snapshot(void *context) noexcept
	{
		Fixture *fixture = static_cast<Fixture *>(context);

		return (GameSessionPersistence::save_file(snapshot_path(),
			fixture->character, fixture->world_items, fixture->recipes,
			fixture->journal));
	}

	static int32_t setup(Fixture &fixture)
	{
		ft_sharedptr<game_item> bow;
		ft_sharedptr<game_item> arrows;
		int32_t result = fixture.items.initialize();

		if (result == FT_ERR_SUCCESS)
			result = fixture.recipes.initialize(fixture.items);
		if (result == FT_ERR_SUCCESS)
			result = fixture.character.initialize();
		if (result == FT_ERR_SUCCESS)
			result = fixture.world_items.initialize();
		if (result == FT_ERR_SUCCESS)
			result = fixture.entities.initialize();
		if (result == FT_ERR_SUCCESS)
			result = fixture.journal.initialize();
		if (result == FT_ERR_SUCCESS)
		{
			fixture.character.get_inventory().resize(40U);
			result = fixture.character.get_inventory().get_error();
		}
		if (result == FT_ERR_SUCCESS)
			fixture.character.get_inventory().set_weight_limit(1000000);
		if (result == FT_ERR_SUCCESS)
			result = fixture.items.create_item(
				MinecraftItemCatalog::BOW_ITEM_ID, 1, &bow);
		if (result == FT_ERR_SUCCESS)
		{
			bow->set_instance_id(9001U);
			result = fixture.character.equip_item(EQUIP_WEAPON, bow);
		}
		if (result == FT_ERR_SUCCESS)
			result = fixture.items.create_item(
				MinecraftItemCatalog::ARROW_ITEM_ID, 16, &arrows);
		if (result == FT_ERR_SUCCESS)
			result = fixture.character.get_inventory().add_item(arrows);
		return (result);
	}

	static int32_t launch(Fixture &fixture, uint64_t tick, double dx, double dy,
		double dz)
	{
		const GameSessionSnapshotWriter writer = {&write_snapshot, &fixture};
		uint64_t request_id = 0U;
		uint64_t revision = 0U;
		int32_t result = fixture.journal.next_request_id(
			WorldProjectileLaunchTransaction::journal_scope(0U), &request_id);

		if (result == FT_ERR_SUCCESS)
			result = fixture.character.get_inventory().get_revision(&revision);
		if (result != FT_ERR_SUCCESS)
			return (result);
		return (WorldProjectileLaunchTransaction::launch(snapshot_path(),
			fixture.character, fixture.entities, fixture.items,
			fixture.journal, 0U, request_id, revision, tick, 0.0, 100.0, 0.0,
			dx, dy, dz, &writer));
	}

	static int check_launch_power()
	{
		std::unique_ptr<Fixture> fixture(new (std::nothrow) Fixture());
		std::vector<WorldEntitySnapshot> arrows;

		if (!fixture || setup(*fixture) != FT_ERR_SUCCESS)
			return (fail("launch fixture"));
		if (launch(*fixture, 100U, 0.0, 0.0, 1.0) != FT_ERR_SUCCESS
			|| fixture->entities.snapshot_projectiles(8U, arrows)
				!= FT_ERR_SUCCESS || arrows.size() != 1U)
			return (fail("a full-power arrow is launched"));
		if (!nearly_equal(arrows[0].state.velocity_z, 1.25) || arrows[0].state.health != 5
			|| !nearly_equal(arrows[0].state.orientation_yaw, 0.0)
			|| !nearly_equal(arrows[0].state.orientation_pitch, 0.0)
			|| fixture->character.get_inventory().count_item(
				MinecraftItemCatalog::ARROW_ITEM_ID) != 15)
			return (fail("a full pull flies at full speed and damage and uses "
					"one arrow"));
		if (launch(*fixture, 101U, 0.0, 0.0, 1.0) != FT_ERR_INVALID_OPERATION)
			return (fail("the bow cools down between shots"));
		if (launch(*fixture, 200U, 0.5, 0.0, 0.0) != FT_ERR_SUCCESS
			|| fixture->entities.snapshot_projectiles(8U, arrows)
				!= FT_ERR_SUCCESS || arrows.size() != 2U)
			return (fail("a half-power arrow is launched"));
		const WorldEntitySnapshot &half = arrows[1];
		if (!nearly_equal(half.state.velocity_x, 0.625) || half.state.health != 3
			|| !nearly_equal(half.state.orientation_yaw, std::atan2(1.0, 0.0)))
			return (fail("a half pull flies slower and hits softer and the "
					"arrow points where it goes"));
		if (launch(*fixture, 300U, 0.0, 0.3, 0.4) != FT_ERR_SUCCESS
			|| fixture->entities.snapshot_projectiles(8U, arrows)
				!= FT_ERR_SUCCESS || arrows.size() != 3U
			|| !nearly_equal(arrows[2].state.orientation_pitch, std::atan2(0.3, 0.4),
				1.0e-9))
			return (fail("an arrow shot upwards points upwards"));
		if (launch(*fixture, 400U, 0.0, 0.0, 0.01) != FT_ERR_INVALID_ARGUMENT
			|| launch(*fixture, 400U, 0.0, 0.0, 1.5) != FT_ERR_INVALID_ARGUMENT
			|| fixture->character.get_inventory().count_item(
				MinecraftItemCatalog::ARROW_ITEM_ID) != 13)
			return (fail("a limp or overpowered pull is refused without "
					"costing an arrow"));
		std::remove(snapshot_path());
		return (0);
	}

	struct Sky
	{
		WorldEntityStore entities;
		WorldSpawnerStore spawners;
		WorldItemStore items;
		MinecraftItemCatalog catalog;
		std::unique_ptr<World> world;
		uint64_t tick = 10U;
		int32_t saves = 0;
	};

	static int32_t count_save(void *context) noexcept
	{
		++*static_cast<int32_t *>(context);
		return (FT_ERR_SUCCESS);
	}

	static uint32_t spawn_arrow(Sky &sky, double x, double y, double z,
		double vx, double vy, double vz, int32_t damage, uint64_t owner)
	{
		EntityState arrow;
		uint32_t id = 0U;

		arrow.type = static_cast<uint32_t>(EntityState::Kind::PROJECTILE);
		arrow.position_x = x;
		arrow.position_y = y;
		arrow.position_z = z;
		arrow.velocity_x = vx;
		arrow.velocity_y = vy;
		arrow.velocity_z = vz;
		arrow.health = damage;
		arrow.tick = 1U;
		if (sky.entities.spawn(arrow, owner, &id) != FT_ERR_SUCCESS)
			return (0U);
		return (id);
	}

	static uint32_t spawn_mob(Sky &sky, EntityState::Kind kind, double x,
		double y, double z, int32_t health)
	{
		EntityState mob;
		uint32_t id = 0U;

		mob.type = static_cast<uint32_t>(kind);
		mob.position_x = x;
		mob.position_y = y;
		mob.position_z = z;
		mob.health = health;
		mob.action_state = static_cast<uint32_t>(EntityState::ActionState::IDLE);
		if (sky.entities.spawn(mob, &id) != FT_ERR_SUCCESS)
			return (0U);
		return (id);
	}

	static int32_t step(Sky &sky, const WorldProjectileTarget *player,
		std::vector<WorldProjectileEvent> &events)
	{
		bool changed = false;
		const GameSessionSnapshotWriter writer = {&count_save, &sky.saves};

		sky.tick += 1U;
		return (WorldProjectileSimulation::tick(*sky.world, sky.entities,
			sky.spawners, sky.items, sky.catalog, sky.tick, &writer, &changed,
			player, &events));
	}

	static int check_flight()
	{
		Sky sky;
		std::vector<WorldProjectileEvent> events;
		const double top = GAME_VOXEL_CHUNK_HEIGHT - 12.0;
		WorldEntitySnapshot snapshot = {};

		sky.world.reset(new (std::nothrow) World());
		if (!sky.world || sky.world->initialize("bow-validator")
				!= FT_ERR_SUCCESS || sky.entities.initialize() != FT_ERR_SUCCESS
			|| sky.spawners.initialize() != FT_ERR_SUCCESS
			|| sky.items.initialize() != FT_ERR_SUCCESS
			|| sky.catalog.initialize() != FT_ERR_SUCCESS)
			return (fail("flight fixture"));
		/* An arrow flies, slows its climb under gravity and points the way it
		 * goes. */
		const uint32_t flier = spawn_arrow(sky, 5.5, top, 5.5, 0.3, 0.4, 0.0,
			4, 0U);
		if (flier == 0U || step(sky, nullptr, events) != FT_ERR_SUCCESS
			|| sky.entities.get(flier, &snapshot) != FT_ERR_SUCCESS
			|| !nearly_equal(snapshot.state.position_x, 5.8) || !nearly_equal(snapshot.state.position_y,
				top + 0.4) || !nearly_equal(snapshot.state.velocity_y, 0.38)
			|| !nearly_equal(snapshot.state.orientation_yaw, std::atan2(0.3, 0.0))
			|| snapshot.state.orientation_pitch <= 0.0 || !events.empty())
			return (fail("an arrow in flight moves, drops and turns"));
		/* It hits a mob in its path: damage, no drop, a sound event. */
		const uint32_t zombie = spawn_mob(sky, EntityState::Kind::ZOMBIE, 6.1,
			top, 5.5, 20);
		const int32_t hit_step = step(sky, nullptr, events);
		if (zombie == 0U || hit_step != FT_ERR_SUCCESS
			|| events.size() != 1U || events[0].kind != WorldProjectileEvent::HIT_MOB
			|| events[0].target_type != static_cast<uint32_t>(
				EntityState::Kind::ZOMBIE) || events[0].lethal
			|| sky.entities.get(flier, &snapshot) != FT_ERR_NOT_FOUND
			|| sky.entities.get(zombie, &snapshot) != FT_ERR_SUCCESS
			|| snapshot.state.health != 16)
			return (fail("an arrow hurts the mob it hits and is spent"));
		/* A lethal hit kills and says so. */
		const uint32_t weak = spawn_mob(sky, EntityState::Kind::ZOMBIE, 9.5,
			top - 0.8, 12.5, 2);
		const uint32_t lethal = spawn_arrow(sky, 9.5, top, 12.1, 0.0, 0.0,
			0.2, 5, 0U);
		const int32_t lethal_step = step(sky, nullptr, events);
		if (weak == 0U || lethal == 0U
			|| lethal_step != FT_ERR_SUCCESS || events.empty()
			|| events.back().kind != WorldProjectileEvent::HIT_MOB
			|| !events.back().lethal
			|| sky.entities.get(weak, &snapshot) != FT_ERR_NOT_FOUND)
			return (fail("a lethal arrow kills and reports it"));
		(void)sky.entities.get(zombie, &snapshot);
		(void)sky.entities.despawn(zombie, snapshot.revision);
		/* Flying out of the world ends the flight and drops the arrow. */
		const uint32_t lost = spawn_arrow(sky, 5.5, GAME_VOXEL_CHUNK_HEIGHT - 0.3,
			5.5, 0.0, 0.5, 0.0, 4, 0U);
		std::vector<WorldItemSnapshot> dropped;
		if (lost == 0U || step(sky, nullptr, events) != FT_ERR_SUCCESS
			|| events.empty() || events.back().kind != WorldProjectileEvent::HIT_BLOCK
			|| sky.entities.get(lost, &snapshot) != FT_ERR_NOT_FOUND
			|| sky.items.query_nearby(5.5, GAME_VOXEL_CHUNK_HEIGHT, 5.5, 4.0,
				0U, 0U, &dropped) != FT_ERR_SUCCESS || dropped.empty())
			return (fail("an arrow that hits something drops where it landed"));
		/* A monster's arrow ignores mobs and only hurts the player. */
		const uint64_t owner = WorldProjectileSimulation::hostile_owner_for(77U);
		if (!WorldProjectileSimulation::is_hostile_owner(owner)
			|| WorldProjectileSimulation::is_hostile_owner(0U)
			|| WorldProjectileSimulation::is_hostile_owner(12345U)
			|| WorldProjectileSimulation::shooter_of(owner) != 77U)
			return (fail("monster arrows carry their shooter"));
		const uint32_t bystander = spawn_mob(sky, EntityState::Kind::ZOMBIE,
			5.5, top - 0.8, 14.5, 20);
		const uint32_t skeleton_arrow = spawn_arrow(sky, 1.5, top, 14.5, 1.0,
			0.0, 0.0, 3, owner);
		WorldProjectileTarget player = {9.5, top - 1.0, 14.5, true};
		/* The arrow passes the zombie (not hurt) and then the player. */
		bool hurt_player = false;
		for (int index = 0; index < 12 && !hurt_player; ++index)
		{
			if (step(sky, &player, events) != FT_ERR_SUCCESS)
				return (fail("monster arrow flight"));
			for (const WorldProjectileEvent &event : events)
			{
				if (event.kind == WorldProjectileEvent::HIT_PLAYER)
				{
					hurt_player = event.damage == 3
						&& event.shooter_entity_id == 77U;
				}
				if (event.kind == WorldProjectileEvent::HIT_MOB)
					return (fail("a monster's arrow must not hurt monsters"));
			}
		}
		if (!hurt_player || skeleton_arrow == 0U
			|| sky.entities.get(skeleton_arrow, &snapshot) != FT_ERR_NOT_FOUND
			|| sky.entities.get(bystander, &snapshot) != FT_ERR_SUCCESS
			|| snapshot.state.health != 20)
			return (fail("a monster's arrow reaches the player past other "
					"monsters"));
		/* A dead player is not hit again, and one who is out of the way is
		 * missed. */
		const uint32_t missing = spawn_arrow(sky, 1.5, top, 3.5, 1.0, 0.0,
			0.0, 3, owner);
		WorldProjectileTarget dead = {4.5, top - 1.0, 3.5, false};
		WorldProjectileTarget aside = {4.5, top - 1.0, 9.5, true};
		if (missing == 0U || step(sky, &dead, events) != FT_ERR_SUCCESS
			|| step(sky, &aside, events) != FT_ERR_SUCCESS || !events.empty()
			|| sky.entities.get(missing, &snapshot) != FT_ERR_SUCCESS)
			return (fail("arrows miss a dead or distant player"));
		sky.world->destroy();
		return (0);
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

	static int check_skeleton_shots()
	{
		std::unique_ptr<World> world(new (std::nothrow) World());
		WorldEntityStore entities;
		HostileMobSimulation mobs;
		double top = 0.0;
		const double step_seconds = 1.0 / 30.0;
		std::vector<WorldHostileShot> all_shots;
		std::vector<WorldHostileAttackEvent> all_attacks;
		bool legacy_attacked = false;

		if (!world || world->initialize("integration-seed") != FT_ERR_SUCCESS
			|| entities.initialize() != FT_ERR_SUCCESS)
			return (fail("skeleton fixture"));
		mobs.reset(12345U);
		if (!load_arena(*world, 0.5, 0.5) || !world->surface_top_at(0, 0, &top)
			|| !world->surface_top_at(10, 0, &top))
			return (fail("the arena did not load"));
		const double feet_y = std::floor(top);
		(void)world->surface_top_at(0, 0, &top);
		const double camera_y = std::floor(top) + HostileMobSimulation::PLAYER_EYE_HEIGHT;
		EntityState skeleton;
		uint32_t skeleton_id = 0U;

		skeleton.type = static_cast<uint32_t>(EntityState::Kind::SKELETON);
		skeleton.position_x = 10.5;
		skeleton.position_y = feet_y;
		skeleton.position_z = 0.5;
		skeleton.health = 20;
		skeleton.action_state = static_cast<uint32_t>(EntityState::ActionState::IDLE);
		if (entities.spawn(skeleton, &skeleton_id) != FT_ERR_SUCCESS)
			return (fail("spawning the skeleton"));
		for (double elapsed = 0.0; elapsed < 10.0; elapsed += step_seconds)
		{
			std::vector<WorldHostileAttackEvent> attacks;
			std::vector<WorldHostileShot> shots;

			if (world->update_around(0.5, 0.5, 0, 96) != FT_ERR_SUCCESS
				|| mobs.update(*world, entities, 0.5, camera_y, 0.5,
					step_seconds, false, &attacks, &shots) != FT_ERR_SUCCESS)
				return (fail("simulating the skeleton"));
			all_shots.insert(all_shots.end(), shots.begin(), shots.end());
			all_attacks.insert(all_attacks.end(), attacks.begin(), attacks.end());
		}
		if (all_shots.empty())
			return (fail("a skeleton in sight shoots at the player"));
		for (const WorldHostileShot &shot : all_shots)
		{
			const double length = std::sqrt(shot.direction_x * shot.direction_x
				+ shot.direction_y * shot.direction_y
				+ shot.direction_z * shot.direction_z);
			const double to_player_x = 0.5 - shot.origin_x;
			const double to_player_z = 0.5 - shot.origin_z;
			const double flat = std::sqrt(to_player_x * to_player_x
				+ to_player_z * to_player_z);

			if (shot.shooter_entity_id != skeleton_id || shot.damage < 3
				|| !nearly_equal(length, 1.0, 1.0e-6) || flat < 1.0e-6
				|| (shot.direction_x * to_player_x
					+ shot.direction_z * to_player_z) / flat < 0.9)
				return (fail("shots are unit vectors aimed at the player "
						"from the skeleton"));
		}
		if (!all_attacks.empty())
			return (fail("with arrows there is no instant skeleton hit"));
		/* A shot every couple of seconds, not every frame. */
		if (all_shots.size() > 7U)
			return (fail("a skeleton shoots slowly"));
		/* Without a shot list the old instant attack stays. */
		for (double elapsed = 0.0; elapsed < 6.0 && !legacy_attacked;
			elapsed += step_seconds)
		{
			std::vector<WorldHostileAttackEvent> attacks;

			if (mobs.update(*world, entities, 0.5, camera_y, 0.5, step_seconds,
					false, &attacks) != FT_ERR_SUCCESS)
				return (fail("legacy skeleton"));
			legacy_attacked = !attacks.empty();
		}
		if (!legacy_attacked)
			return (fail("without arrows the skeleton still hits from range"));
		world->destroy();
		return (0);
	}

	static int check_models_and_sounds()
	{
		std::vector<EntityModelVertex> vertices;
		EntityState arrow;
		float right[3] = {1.0f, 0.0f, 0.0f};
		float up[3] = {0.0f, 1.0f, 0.0f};
		float forward[3] = {0.0f, 0.0f, 1.0f};
		std::vector<EntityModelVertex> rest;
		std::vector<EntityModelVertex> drawn;
		std::vector<EntityModelVertex> plain;
		ArmPose pose = {};

		arrow.type = static_cast<uint32_t>(EntityState::Kind::PROJECTILE);
		arrow.health = 5;
		arrow.position_x = 10.0;
		arrow.position_y = 20.0;
		arrow.position_z = 30.0;
		if (!EntityModel::is_modelled(arrow.type))
			return (fail("arrows are drawn"));
		EntityModel::build(vertices, arrow, 10.0, 20.0, 30.0, 0.0, 1.0f);
		if (vertices.empty() || vertices.size() % 36U != 0U)
			return (fail("an arrow is built from boxes"));
		/* A level arrow flying north is about 0.8 long along z and thin. */
		float min_z = 1.0e9f;
		float max_z = -1.0e9f;
		float max_x = 0.0f;
		for (const EntityModelVertex &vertex : vertices)
		{
			min_z = std::min(min_z, vertex.position[2]);
			max_z = std::max(max_z, vertex.position[2]);
			max_x = std::max(max_x, std::fabs(vertex.position[0]));
		}
		if (max_z - min_z < 0.7f || max_z - min_z > 1.0f || max_x > 0.1f)
			return (fail("an arrow is long and thin"));
		/* Pitched straight up, it is long in y instead. */
		vertices.clear();
		arrow.orientation_pitch = 1.5707963267948966;
		EntityModel::build(vertices, arrow, 10.0, 20.0, 30.0, 0.0, 1.0f);
		float min_y = 1.0e9f;
		float max_y = -1.0e9f;
		for (const EntityModelVertex &vertex : vertices)
		{
			min_y = std::min(min_y, vertex.position[1]);
			max_y = std::max(max_y, vertex.position[1]);
		}
		if (max_y - min_y < 0.7f)
			return (fail("an arrow shot upwards is drawn pointing up"));
		/* The held bow: more is drawn than the bare arm, and pulling the
		 * string back moves the right hand and the string toward the player. */
		pose.visible = true;
		FirstPersonArm::build(plain, pose, right, up, forward, 1.0f);
		pose.bow_held = true;
		pose.bow_draw = 0.0f;
		FirstPersonArm::build(rest, pose, right, up, forward, 1.0f);
		pose.bow_draw = 1.0f;
		FirstPersonArm::build(drawn, pose, right, up, forward, 1.0f);
		if (rest.empty() || rest.size() <= plain.size()
			|| drawn.size() <= rest.size())
			return (fail("a held bow shows the bow, both hands, and an arrow "
					"once drawn"));
		float rest_back = 1.0e9f;
		float drawn_back = 1.0e9f;
		for (const EntityModelVertex &vertex : rest)
			rest_back = std::min(rest_back, vertex.position[2]);
		for (const EntityModelVertex &vertex : drawn)
			drawn_back = std::min(drawn_back, vertex.position[2]);
		if (!(drawn_back < rest_back - 0.05f))
			return (fail("drawing pulls the string back toward the player"));
		pose.visible = false;
		rest.clear();
		FirstPersonArm::build(rest, pose, right, up, forward, 1.0f);
		if (!rest.empty())
			return (fail("a hidden arm hides the bow"));
		/* The arrow slides along between steps and never through a wall. */
		if (!nearly_equal(ProjectileClock::progress_between(1.0, 1.0), 0.0)
			|| !nearly_equal(ProjectileClock::progress_between(1.0, 1.025), 0.5, 1.0e-9)
			|| ProjectileClock::progress_between(1.0, 2.0) > 0.9
			|| !nearly_equal(ProjectileClock::progress_between(1.0, 0.5), 0.0, 0.0))
			return (fail("arrows are drawn between their steps"));
		/* The four bow sounds exist, are not silent, and differ. */
		const SoundId ids[4] = {SoundId::BOW_DRAW, SoundId::BOW_RELEASE,
			SoundId::ARROW_HIT_FLESH, SoundId::ARROW_HIT_BLOCK};
		std::vector<float> first_samples[4];
		for (int index = 0; index < 4; ++index)
		{
			std::shared_ptr<const SoundBuffer> sound = SoundBank::get(ids[index]);
			float peak = 0.0f;

			if (!sound || sound->samples.size() < 2000U)
				return (fail("a bow sound is missing"));
			for (float sample : sound->samples)
				peak = std::max(peak, std::fabs(sample));
			if (peak < 0.5f || peak > 0.81f)
				return (fail("a bow sound is silent or too loud"));
			first_samples[index] = sound->samples;
		}
		for (int left = 0; left < 4; ++left)
			for (int right_index = left + 1; right_index < 4; ++right_index)
				if (first_samples[left] == first_samples[right_index])
					return (fail("bow sounds must differ"));
		return (0);
	}
}

int BowValidator::validate() const
{
	int status = check_draw_rules();

	if (status == 0)
		status = check_launch_power();
	if (status == 0)
		status = check_flight();
	if (status == 0)
		status = check_skeleton_shots();
	if (status == 0)
		status = check_models_and_sounds();
	if (status == 0)
		std::printf("bow: draw, power, flight, hits, skeleton shots, models "
			"and sounds ok\n");
	return (status);
}
