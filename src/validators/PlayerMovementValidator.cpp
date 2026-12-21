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

	static bool near(double a, double b, double tolerance)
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
		if (!near(camera.y, start_y, 0.01))
			return (fail("a flying player sinks or drifts without input"));
		/* The same player falls once flying is switched off. */
		camera.flying = false;
		camera.vertical_velocity = 0.0;
		run(&camera, world, idle, 0.5);
		if (camera.y > start_y - 2.0)
			return (fail("the player does not fall after fly mode ends"));
		/* Level flight is 20 blocks per second. */
		camera = ground;
		camera.y = ground.y + 30.0;
		camera.flying = true;
		input.move_forward = true;
		start_x = camera.x;
		start_z = camera.z;
		run(&camera, world, input, 1.0);
		if (!near(std::hypot(camera.x - start_x, camera.z - start_z), 20.0, 0.6)
			|| !near(camera.y, ground.y + 30.0, 0.01))
			return (fail("level flight is not 20 blocks per second"));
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
		if (!near(std::hypot(camera.x - start_x, camera.z - start_z), 20.0, 0.6)
			|| !near(camera.y, start_y, 0.01))
			return (fail("strafing while flying depends on the pitch"));
		/* Jump climbs straight up at 20 blocks per second. */
		camera = ground;
		camera.y = ground.y + 30.0;
		camera.flying = true;
		input = InputReader::empty_camera_input();
		input.jump_held = true;
		start_y = camera.y;
		run(&camera, world, input, 1.0);
		if (!near(camera.y - start_y, 20.0, 0.6))
			return (fail("jump does not climb at 20 blocks per second"));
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
		if (!near(start_y - camera.y, 14.14, 0.5)
			|| !near(std::hypot(camera.x - start_x, camera.z - start_z), 14.14, 0.5))
			return (fail("flying forward does not follow the view direction"));
		/* Looking up climbs, backing away from the view descends. */
		camera.pitch = 0.7853981634;
		start_y = camera.y;
		run(&camera, world, input, 0.5);
		if (camera.y - start_y < 6.0)
			return (fail("flying forward while looking up does not climb"));
		input.move_forward = false;
		input.move_backward = true;
		start_y = camera.y;
		run(&camera, world, input, 0.5);
		if (start_y - camera.y < 6.0)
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
}

int PlayerMovementValidator::validate() const
{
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
		ok = check_flying(*world, ground);
	}
	world->destroy();
	if (!ok)
		return (1);
	std::printf("player-movement: ok flying\n");
	return (0);
}
