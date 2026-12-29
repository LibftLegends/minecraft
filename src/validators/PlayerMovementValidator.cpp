#include <cstdlib>
#include "../../src/player/PlayerVitals.hpp"
#include "../../src/physics/PlayerGeometry.hpp"
#include "../../src/validators/PlayerMovementValidator.hpp"
#include "../../src/coordinates/WorldCoordinates.hpp"
#include "../../src/platform/InputReader.hpp"
#include "../../src/player/PlayerController.hpp"
#include "../../src/world/World.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <thread>

PlayerMovementValidator::PlayerMovementValidator()
{
}

PlayerMovementValidator::PlayerMovementValidator(
	const PlayerMovementValidator &other) : IValidator(other)
{
	*this = other;
}

PlayerMovementValidator::~PlayerMovementValidator()
{
}

PlayerMovementValidator &PlayerMovementValidator::operator=(
	const PlayerMovementValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	const double STEP = 1.0 / 60.0;

	static bool fail(const char *what)
	{
		std::fprintf(stderr, "player-movement: failed: %s\n", what);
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

	/* Runs the player controller for `seconds` with fixed-input frames. */
	static void run(Camera *camera, World &world, const CameraInput &input,
		double seconds)
	{
		for (double elapsed = 0.0; elapsed < seconds - 1e-9; elapsed += STEP)
		{
			(void)world.update_around(camera->x, camera->z, 0, 96);
			PlayerController::update_player_vertical_motion(camera, input, world,
				STEP);
			PlayerController::update_player_horizontal_motion(camera, input,
				world, STEP);
		}
	}

	static bool nearly_equal(double a, double b, double tolerance)
	{
		return (std::fabs(a - b) <= tolerance);
	}

	static bool check_flying(World &world, const Camera &ground)
	{
		Camera camera;
		CameraInput idle = InputReader::empty_camera_input();
		CameraInput input = InputReader::empty_camera_input();
		double start_x;
		double start_y;
		double start_z;

		/* Hovers: no gravity while flying. */
		camera = ground;
		camera.y = ground.y + 30.0;
		camera.flying = true;
		start_y = camera.y;
		run(&camera, world, idle, 2.0);
		if (!nearly_equal(camera.y, start_y, 0.01))
			return (fail("a flying player sinks or drifts without input"));
		/* The same player falls once flying is switched off. */
		camera.flying = false;
		camera.vertical_velocity = 0.0;
		run(&camera, world, idle, 0.5);
		if (camera.y > start_y - 2.0)
			return (fail("the player does not fall after fly mode ends"));
		/* Level flight is the fly speed. */
		const double fly_speed = Camera::walk_speed() * Camera::fly_multiplier();
		camera = ground;
		camera.y = ground.y + 30.0;
		camera.flying = true;
		input.move_forward = true;
		start_x = camera.x;
		start_z = camera.z;
		run(&camera, world, input, 1.0);
		if (!nearly_equal(std::hypot(camera.x - start_x, camera.z - start_z), fly_speed, 0.6)
			|| !nearly_equal(camera.y, ground.y + 30.0, 0.01))
			return (fail("level flight is not the fly speed"));
		/* Strafing ignores the pitch. */
		camera = ground;
		camera.y = ground.y + 30.0;
		camera.flying = true;
		camera.pitch = -1.0;
		input = InputReader::empty_camera_input();
		input.move_right = true;
		start_x = camera.x;
		start_z = camera.z;
		start_y = camera.y;
		run(&camera, world, input, 1.0);
		if (!nearly_equal(std::hypot(camera.x - start_x, camera.z - start_z), fly_speed, 0.6)
			|| !nearly_equal(camera.y, start_y, 0.01))
			return (fail("strafing while flying depends on the pitch"));
		/* Jump climbs straight up at the fly speed. */
		camera = ground;
		camera.y = ground.y + 30.0;
		camera.flying = true;
		input = InputReader::empty_camera_input();
		input.jump_held = true;
		start_y = camera.y;
		run(&camera, world, input, 1.0);
		if (!nearly_equal(camera.y - start_y, fly_speed, 0.6))
			return (fail("jump does not climb at the fly speed"));
		/* Forward follows the view: 45 degrees down trades height for
		 * distance equally. */
		camera = ground;
		camera.y = ground.y + 30.0;
		camera.flying = true;
		camera.pitch = -0.7853981634;
		input = InputReader::empty_camera_input();
		input.move_forward = true;
		start_x = camera.x;
		start_z = camera.z;
		start_y = camera.y;
		run(&camera, world, input, 1.0);
		if (!nearly_equal(start_y - camera.y, fly_speed * 0.7071, 0.5)
			|| !nearly_equal(std::hypot(camera.x - start_x, camera.z - start_z), fly_speed * 0.7071, 0.5))
			return (fail("flying forward does not follow the view direction"));
		/* Looking up climbs, backing away from the view descends. */
		camera.pitch = 0.7853981634;
		start_y = camera.y;
		run(&camera, world, input, 0.5);
		if (camera.y - start_y < fly_speed * 0.7071 * 0.5 * 0.85)
			return (fail("flying forward while looking up does not climb"));
		input.move_forward = false;
		input.move_backward = true;
		start_y = camera.y;
		run(&camera, world, input, 0.5);
		if (start_y - camera.y < fly_speed * 0.7071 * 0.5 * 0.85)
			return (fail("flying backward while looking up does not descend"));
		/* The ground still stops a diving player. */
		camera = ground;
		camera.y = ground.y + 10.0;
		camera.flying = true;
		camera.pitch = -1.3;
		input = InputReader::empty_camera_input();
		input.move_forward = true;
		run(&camera, world, input, 3.0);
		if (PlayerController::player_box_intersects_world(world, camera.x,
				camera.y, camera.z))
			return (fail("a flying player went into the ground"));
		if (camera.y > ground.y + 3.0)
			return (fail("the diving player never reached the ground"));
		return (true);
	}

	/* A pool of water floating in the sky: swimming does not depend on the
	 * terrain, and the generated world has no water near the spawn. */
	static bool build_pool(World &world, int32_t centre_x, int32_t centre_z,
		int32_t bottom_y, int32_t depth)
	{
		for (int32_t y = bottom_y; y < bottom_y + depth; ++y)
			for (int32_t z = centre_z - 2; z <= centre_z + 2; ++z)
				for (int32_t x = centre_x - 2; x <= centre_x + 2; ++x)
				{
					const WorldChunk *chunk = world.find_chunk(
							WorldCoordinates::floor_divide(x, GAME_VOXEL_CHUNK_WIDTH),
							WorldCoordinates::floor_divide(z, GAME_VOXEL_CHUNK_DEPTH));
					int32_t result;

					if (chunk == nullptr)
						return (false);
					result = world.replace_fluid_source_at(x, y, z,
							GAME_VOXEL_AIR_BLOCK, VOXEL_GENERATOR_WATER_BLOCK,
							chunk->voxel_revision);
					if (result != FT_ERR_SUCCESS)
					{
						std::fprintf(stderr, "player-movement: water at (%d,%d,%d) = %d\n",
							x, y, z, result);
						return (false);
					}
				}
		(void)world.update_around(static_cast<double>(centre_x),
			static_cast<double>(centre_z), 0, 96);
		return (true);
	}

	/* A bank one block above the water: a swimmer pushing forward against
	 * it with jump held climbs out and stands on it, as in Minecraft. */
	static bool check_climb_out(World &world, int32_t centre_x,
		int32_t centre_z, int32_t bottom, int32_t depth)
	{
		const int32_t bank_z = centre_z + 3;
		const int32_t bank_top = bottom + depth;
		uint32_t block = 0U;

		for (int32_t y = bottom; y <= bank_top; ++y)
			for (int32_t x = centre_x - 2; x <= centre_x + 2; ++x)
			{
				const WorldChunk *chunk = world.find_chunk(
						WorldCoordinates::floor_divide(x, GAME_VOXEL_CHUNK_WIDTH),
						WorldCoordinates::floor_divide(bank_z,
							GAME_VOXEL_CHUNK_DEPTH));
				if (chunk == nullptr
					|| world.replace_block_state_at(x, y, bank_z,
						GAME_VOXEL_AIR_BLOCK, VOXEL_GENERATOR_STONE_BLOCK,
						chunk->voxel_revision) != FT_ERR_SUCCESS)
					return (fail("the bank could not be built"));
			}
		for (int attempt = 0; attempt < 200; ++attempt)
		{
			(void)world.update_around(0.5, 0.5, 0, 96);
			if (world.block_id_at(centre_x, bank_top, bank_z, &block)
				&& block == VOXEL_GENERATOR_STONE_BLOCK)
				break ;
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		if (block != VOXEL_GENERATOR_STONE_BLOCK)
			return (fail("the bank is not stone"));
		Camera camera;
		CameraInput input = InputReader::empty_camera_input();

		camera.initialize();
		camera.x = static_cast<double>(centre_x) + 0.5;
		camera.z = static_cast<double>(centre_z) + 1.5;
		/* Floating at the surface: the eye just under it. */
		camera.y = static_cast<double>(bottom + depth) - 0.3;
		camera.yaw = 0.0;
		camera.pitch = 0.0;
		input.move_forward = true;
		input.jump_held = true;
		/* The bank is one block deep and floats in the sky: stop walking
		 * once the player is over it, then let them land. */
		for (int frame = 0; frame < 240; ++frame)
		{
			if (camera.z >= static_cast<double>(bank_z) + 0.5)
				input = InputReader::empty_camera_input();
			run(&camera, world, input, 1.0 / 60.0);
		}
		if (camera.z < static_cast<double>(bank_z)
			|| camera.y - PlayerGeometry::PLAYER_EYE_HEIGHT
				< static_cast<double>(bank_top + 1) - 0.01)
		{
			std::fprintf(stderr, "player-movement: climb-out ended at "
				"feet=%.2f z=%.2f (bank top %d at z=%d)\n",
				camera.y - PlayerGeometry::PLAYER_EYE_HEIGHT, camera.z,
				bank_top + 1, bank_z);
			return (fail("a swimmer cannot climb out onto a one-block bank"));
		}
		return (true);
	}

	static bool check_swimming(World &world, const Camera &ground)
	{
		const int32_t centre_x = 0;
		const int32_t centre_z = 0;
		const int32_t bottom = static_cast<int32_t>(std::floor(ground.y)) + 40;
		const int32_t depth = 10;
		Camera camera;
		CameraInput input = InputReader::empty_camera_input();
		double start_x;
		double start_y;
		double start_z;
		uint32_t block = 0U;

		if (!build_pool(world, centre_x, centre_z, bottom, depth))
			return (fail("the test pool could not be built"));
		for (int attempt = 0; attempt < 200; ++attempt)
		{
			(void)world.update_around(0.5, 0.5, 0, 96);
			if (world.block_id_at(centre_x, bottom + 4, centre_z, &block)
				&& block == VOXEL_GENERATOR_WATER_BLOCK)
				break ;
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		if (block != VOXEL_GENERATOR_WATER_BLOCK)
			return (fail("the test pool is not water"));
		camera = ground;
		camera.x = static_cast<double>(centre_x) + 0.5;
		camera.z = static_cast<double>(centre_z) + 0.5;
		camera.y = static_cast<double>(bottom) + 6.0;
		camera.vertical_velocity = 0.0;
		camera.pitch = 0.0;
		if (!PlayerMovement::head_in_water(camera, world))
			return (fail("the swimmer's head should be under water"));
		/* No input: a slow sink, not a drop. */
		start_y = camera.y;
		run(&camera, world, input, 2.0);
		if (camera.y > start_y - 0.4 || camera.y < start_y - 1.3)
			return (fail("an idle swimmer should sink slowly"));
		/* Swimming forward is half the walking speed. */
		camera.y = static_cast<double>(bottom) + 6.0;
		camera.vertical_velocity = 0.0;
		camera.z = static_cast<double>(centre_z) - 1.0;
		input.move_forward = true;
		start_z = camera.z;
		start_x = camera.x;
		run(&camera, world, input, 1.0);
		if (!nearly_equal(std::hypot(camera.x - start_x, camera.z - start_z),
				Camera::walk_speed() * PlayerMovement::SWIM_SPEED_SCALE, 0.15))
			return (fail("swimming is not half the walking speed"));
		/* Dive: looking down while swimming forward goes down. */
		camera.x = static_cast<double>(centre_x) + 0.5;
		camera.z = static_cast<double>(centre_z) - 1.0;
		camera.y = static_cast<double>(bottom) + 8.0;
		camera.vertical_velocity = 0.0;
		camera.pitch = -0.9;
		start_y = camera.y;
		run(&camera, world, input, 2.0);
		if (start_y - camera.y < 2.3 || start_y - camera.y > 3.4)
			return (fail("looking down and swimming forward does not dive"));
		/* Surface: looking up while swimming forward rises. */
		camera.x = static_cast<double>(centre_x) + 0.5;
		camera.z = static_cast<double>(centre_z) - 1.0;
		camera.y = static_cast<double>(bottom) + 3.0;
		camera.vertical_velocity = 0.0;
		camera.pitch = 0.9;
		start_y = camera.y;
		run(&camera, world, input, 2.0);
		if (camera.y - start_y < 2.3 || camera.y - start_y > 3.4)
			return (fail("looking up and swimming forward does not rise"));
		/* Jump swims straight up. */
		input = InputReader::empty_camera_input();
		input.jump_held = true;
		camera.x = static_cast<double>(centre_x) + 0.5;
		camera.z = static_cast<double>(centre_z) + 0.5;
		camera.y = static_cast<double>(bottom) + 2.0;
		camera.vertical_velocity = 0.0;
		camera.pitch = 0.0;
		start_y = camera.y;
		run(&camera, world, input, 2.0);
		if (camera.y - start_y < 3.0 || camera.y - start_y > 4.2)
			return (fail("jump does not swim up at about 2 blocks per second"));
		/* Water slows sprinting too, and never lets the swimmer outrun a
		 * walker on land. */
		input = InputReader::empty_camera_input();
		input.move_forward = true;
		input.sprint = true;
		camera.x = static_cast<double>(centre_x) + 0.5;
		camera.z = static_cast<double>(centre_z) - 1.5;
		camera.y = static_cast<double>(bottom) + 6.0;
		camera.vertical_velocity = 0.0;
		camera.pitch = 0.0;
		start_z = camera.z;
		run(&camera, world, input, 1.0);
		if (camera.z - start_z > Camera::walk_speed())
			return (fail("a swimmer outruns a walker on land"));
		return (check_climb_out(world, centre_x, centre_z, bottom, depth));
	}
}

namespace
{
	/* Minecraft's survival rules, fed frame by frame at 60 Hz. */
	static bool check_vitals()
	{
		const double dt = 1.0 / 60.0;
		PlayerVitals vitals;
		PlayerVitals::Input in = {};
		int32_t damage = 0;

		in.delta_seconds = dt;
		in.hit_points = 20;
		in.max_hit_points = 20;
		/* Fall 10 blocks: 7 points. */
		in.on_ground = true;
		in.feet_y = 80.0;
		(void)vitals.update(in);
		in.on_ground = false;
		for (double y = 80.0; y > 70.0; y -= 0.25)
		{
			in.feet_y = y;
			damage += vitals.update(in).damage;
		}
		in.on_ground = true;
		in.feet_y = 70.0;
		damage += vitals.update(in).damage;
		if (damage != 7)
			return (fail("a 10 block fall did not cost 7 points"));
		/* A 3 block drop is free; one into water too. */
		damage = 0;
		in.on_ground = false;
		for (double y = 73.0; y > 70.0; y -= 0.25)
		{
			in.feet_y = y;
			damage += vitals.update(in).damage;
		}
		in.on_ground = true;
		in.feet_y = 70.0;
		damage += vitals.update(in).damage;
		in.on_ground = false;
		for (double y = 90.0; y > 70.0; y -= 0.25)
		{
			in.feet_y = y;
			in.feet_in_water = y < 72.0;
			damage += vitals.update(in).damage;
		}
		in.on_ground = true;
		damage += vitals.update(in).damage;
		in.feet_in_water = false;
		if (damage != 0)
			return (fail("a short fall or a dive into water hurt"));
		/* Under water: 15 s of air, then 2 points a second. */
		vitals.reset();
		in.eyes_in_water = true;
		damage = 0;
		for (int frame = 0; frame < 60 * 14; ++frame)
			damage += vitals.update(in).damage;
		if (damage != 0 || vitals.air_bubbles() <= 0)
			return (fail("air ran out before 15 seconds"));
		for (int frame = 0; frame < 60 * 4; ++frame)
			damage += vitals.update(in).damage;
		if (damage < 4 || damage > 8 || vitals.air_bubbles() != 0)
			return (fail("drowning did not cost 2 points a second"));
		in.eyes_in_water = false;
		for (int frame = 0; frame < 60 * 4; ++frame)
			(void)vitals.update(in);
		if (vitals.air_bubbles() != PlayerVitals::AIR_BUBBLES)
			return (fail("air did not come back at the surface"));
		/* Healing: 1 point every 4 s, never past the maximum. */
		int32_t healing = 0;
		in.hit_points = 10;
		for (int frame = 0; frame < 60 * 9; ++frame)
			healing += vitals.update(in).healing;
		if (healing != 2)
			return (fail("healing is not 1 point every 4 seconds"));
		in.hit_points = 20;
		healing = 0;
		for (int frame = 0; frame < 60 * 9; ++frame)
			healing += vitals.update(in).healing;
		if (healing != 0)
			return (fail("a healthy player healed"));
		return (true);
	}
}

int PlayerMovementValidator::validate() const
{
	/* The water and climbing distances below assume Minecraft's speeds. */
	const Camera::SpeedMode previous_mode = Camera::speed_mode();
	Camera::set_speed_mode(Camera::SpeedMode::MINECRAFT);
	std::unique_ptr<World> world(new (std::nothrow) World());
	Camera ground;
	bool ok = false;

	if (!world || world->initialize("integration-seed") != FT_ERR_SUCCESS)
		return (1);
	if (!load_arena(*world, 0.5, 0.5))
		(void)fail("the arena did not load");
	else
	{
		ground.initialize();
		ground.x = 0.5;
		ground.z = 0.5;
		PlayerController::spawn_player_on_ground(&ground, *world);
		ok = check_flying(*world, ground) && check_swimming(*world, ground)
			&& check_vitals();
	}
	world->destroy();
	Camera::set_speed_mode(previous_mode);
	if (!ok)
		return (1);
	std::printf("player-movement: ok flying, swimming, diving, falls, drowning, healing\n");
	return (0);
}
