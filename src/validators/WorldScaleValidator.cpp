#include "../../src/validators/WorldScaleValidator.hpp"
#include "../../src/gpur/GpuMvpBuilder.hpp"
#include "../../src/physics/PlayerCollision.hpp"
#include "../../src/physics/PlayerGeometry.hpp"
#include "../../src/world/World.hpp"
#include <chrono>
#include <cmath>
#include <thread>

WorldScaleValidator::WorldScaleValidator()
{
}

WorldScaleValidator::WorldScaleValidator(const WorldScaleValidator &other)
	: IValidator(other)
{
	*this = other;
}

WorldScaleValidator::~WorldScaleValidator()
{
}

WorldScaleValidator &WorldScaleValidator::operator=(const WorldScaleValidator &other)
{
	(void)other;
	return (*this);
}

int WorldScaleValidator::validate_chunk(int32_t chunk_x, int32_t chunk_z)
{
	WorldChunk	chunk;
	int32_t		error_code;

	error_code = WorldChunkLoader::initialize_chunk(&chunk, chunk_x, chunk_z,
			"integration-seed");
	if (error_code != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr, "world-scale: failed chunk=(%d,%d) error=%d\n",
			chunk_x, chunk_z, error_code);
		chunk.destroy();
		return (1);
	}
	if (chunk.world_x != chunk_x * GAME_VOXEL_CHUNK_WIDTH
		|| chunk.world_z != chunk_z * GAME_VOXEL_CHUNK_DEPTH)
	{
		std::fprintf(stderr,
			"world-scale: coordinate mismatch chunk=(%d,%d) world=(%d,%d)\n",
			chunk_x, chunk_z, chunk.world_x, chunk.world_z);
		chunk.destroy();
		return (1);
	}
	chunk.destroy();
	return (0);
}

/* Generate a chunk at the edge of the playable world twice and check that
 * it is placed correctly, contains terrain, and is identical both times. A
 * 32-bit overflow in the generator or in coordinate math would show up as an
 * empty chunk, a wrong origin, or a mismatch between two identical requests. */
int WorldScaleValidator::validate_far_chunk(int32_t chunk_x, int32_t chunk_z)
{
	static const uint32_t CELL_COUNT = static_cast<uint32_t>(
		GAME_VOXEL_CHUNK_WIDTH) * static_cast<uint32_t>(GAME_VOXEL_CHUNK_DEPTH)
		* static_cast<uint32_t>(GAME_VOXEL_CHUNK_HEIGHT);
	std::unique_ptr<WorldChunk> first(new (std::nothrow) WorldChunk());
	std::unique_ptr<WorldChunk> second(new (std::nothrow) WorldChunk());
	std::vector<uint32_t> first_blocks;
	std::vector<uint32_t> second_blocks;
	uint32_t solid_count = 0U;
	int32_t error_code;

	if (!first || !second)
		return (1);
	error_code = WorldChunkLoader::initialize_chunk(first.get(), chunk_x,
			chunk_z, "integration-seed");
	if (error_code == FT_ERR_SUCCESS)
		error_code = WorldChunkLoader::initialize_chunk(second.get(), chunk_x,
				chunk_z, "integration-seed");
	if (error_code != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr, "world-scale: far chunk=(%d,%d) failed error=%d\n",
			chunk_x, chunk_z, error_code);
		return (1);
	}
	if (first->world_x != chunk_x * GAME_VOXEL_CHUNK_WIDTH
		|| first->world_z != chunk_z * GAME_VOXEL_CHUNK_DEPTH)
	{
		std::fprintf(stderr,
			"world-scale: far chunk=(%d,%d) origin mismatch world=(%d,%d)\n",
			chunk_x, chunk_z, first->world_x, first->world_z);
		return (1);
	}
	try
	{
		first_blocks.resize(CELL_COUNT);
		second_blocks.resize(CELL_COUNT);
	}
	catch (const std::bad_alloc &)
	{
		return (1);
	}
	if (first->chunk.copy_blocks(first_blocks.data(), CELL_COUNT)
		!= FT_ERR_SUCCESS
		|| second->chunk.copy_blocks(second_blocks.data(), CELL_COUNT)
		!= FT_ERR_SUCCESS)
		return (1);
	for (uint32_t index = 0U; index < CELL_COUNT; ++index)
		if (first_blocks[index] != GAME_VOXEL_AIR_BLOCK)
			solid_count += 1U;
	if (solid_count == 0U)
	{
		std::fprintf(stderr, "world-scale: far chunk=(%d,%d) is empty\n",
			chunk_x, chunk_z);
		return (1);
	}
	if (first_blocks != second_blocks)
	{
		std::fprintf(stderr,
			"world-scale: far chunk=(%d,%d) is not deterministic\n",
			chunk_x, chunk_z);
		return (1);
	}
	return (0);
}

/* Reproduce what the world vertex shader does, in 32-bit float: chunk offset
 * (camera-relative, computed in double on the CPU) plus the chunk-local vertex,
 * then the MVP. Compare against the same transform of the exact double
 * camera-relative position. Far from the origin an absolute float position
 * (which resolves only 0.5 block at 5,000,000) would fail this by many pixels. */
int WorldScaleValidator::validate_far_camera_precision(double camera_x,
	double camera_z)
{
	Camera camera;
	float mvp[16];
	float offset[3];
	float whole[3];
	float fraction[3];
	const int32_t chunk_x = static_cast<int32_t>(std::floor(camera_x / 16.0))
		* GAME_VOXEL_CHUNK_WIDTH;
	const int32_t chunk_z = static_cast<int32_t>(std::floor(camera_z / 16.0))
		* GAME_VOXEL_CHUNK_DEPTH;
	const double local_vertices[4][3] = {{3.0, 90.0, 5.0}, {15.0, 100.0, 0.0},
		{0.0, 80.0, 15.0}, {8.0, 101.0, 8.0}};
	double worst_error = 0.0;

	camera.x = camera_x;
	camera.y = 100.5;
	camera.z = camera_z;
	camera.yaw = 0.7;
	camera.pitch = -0.2;
	GpuMvpBuilder::build(mvp, camera, 1920, 1080, 0.08f, 400.0f);
	GpuMvpBuilder::relative_offset(offset, static_cast<double>(chunk_x), 0.0,
		static_cast<double>(chunk_z), camera);
	for (const auto &local : local_vertices)
	{
		const float position[4] = {static_cast<float>(local[0]) + offset[0],
			static_cast<float>(local[1]) + offset[1],
			static_cast<float>(local[2]) + offset[2], 1.0f};
		const double exact[4] = {static_cast<double>(chunk_x) + local[0]
			- camera.x, local[1] - camera.y, static_cast<double>(chunk_z)
			+ local[2] - camera.z, 1.0};
		for (int row = 0; row < 4; ++row)
		{
			float shader_value = 0.0f;
			double exact_value = 0.0;

			for (int column = 0; column < 4; ++column)
			{
				shader_value += mvp[column * 4 + row] * position[column];
				exact_value += static_cast<double>(mvp[column * 4 + row])
					* exact[column];
			}
			worst_error = std::max(worst_error, std::fabs(
				static_cast<double>(shader_value) - exact_value)
				/ std::max(1.0, std::fabs(exact_value)));
		}
	}
	if (worst_error > 1e-4)
	{
		std::fprintf(stderr, "world-scale: camera=(%.2f,%.2f) relative "
			"transform error %.6f too large\n", camera_x, camera_z,
			worst_error);
		return (1);
	}
	/* The barrier buffer stores absolute float corners; the shader subtracts
	 * the exact whole part, then the fraction. */
	GpuMvpBuilder::split_origin(whole, fraction, camera);
	{
		const float corner_x = static_cast<float>(chunk_x);
		const double exact_relative = static_cast<double>(chunk_x) - camera.x;
		const float shader_relative = (corner_x - whole[0]) - fraction[0];

		if (std::fabs(static_cast<double>(shader_relative) - exact_relative)
			> 1e-3)
		{
			std::fprintf(stderr, "world-scale: camera=(%.2f,%.2f) barrier "
				"origin split error %.6f\n", camera_x, camera_z,
				std::fabs(static_cast<double>(shader_relative)
					- exact_relative));
			return (1);
		}
	}
	return (0);
}

/* Stream the world around a corner of the playable area, then walk the player
 * into the invisible wall. This also exercises chunk streaming at 5,000,000. */
int WorldScaleValidator::validate_world_wall()
{
	const double limit = static_cast<double>(
		WorldCoordinates::WORLD_LIMIT_BLOCKS);
	const double wall = limit - PlayerGeometry::PLAYER_HALF_WIDTH;
	const std::chrono::steady_clock::time_point deadline =
		std::chrono::steady_clock::now() + std::chrono::seconds(60);
	std::unique_ptr<World> world(new (std::nothrow) World());
	Camera camera;
	int32_t chunk_x;
	int32_t chunk_z;
	int32_t error_code;

	if (!world || world->initialize("integration-seed") != FT_ERR_SUCCESS)
		return (1);
	camera.initialize();
	camera.x = limit - 3.0;
	camera.y = 250.0;
	camera.z = -limit + 3.0;
	chunk_x = WorldCoordinates::floor_divide(
		static_cast<int32_t>(std::floor(camera.x)), GAME_VOXEL_CHUNK_WIDTH);
	chunk_z = WorldCoordinates::floor_divide(
		static_cast<int32_t>(std::floor(camera.z)), GAME_VOXEL_CHUNK_DEPTH);
	while (world->find_chunk(chunk_x, chunk_z) == nullptr
		&& std::chrono::steady_clock::now() < deadline)
	{
		error_code = world->update_around(camera.x, camera.z, 0,
				WorldCoordinates::MIN_RENDER_DISTANCE);
		if (error_code != FT_ERR_SUCCESS)
		{
			std::fprintf(stderr, "world-scale: streaming at the world edge "
				"failed error=%d\n", error_code);
			world->destroy();
			return (1);
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (world->find_chunk(chunk_x, chunk_z) == nullptr)
	{
		std::fprintf(stderr, "world-scale: chunk (%d,%d) at the world edge "
			"never streamed in\n", chunk_x, chunk_z);
		world->destroy();
		return (1);
	}
	PlayerCollision::move_player_axis(&camera, *world, 0, 10.0);
	PlayerCollision::move_player_axis(&camera, *world, 2, -10.0);
	if (std::fabs(camera.x - wall) > 1e-9 || std::fabs(camera.z + wall) > 1e-9)
	{
		std::fprintf(stderr, "world-scale: wall failed camera=(%.4f,%.4f) "
			"expected=(%.4f,%.4f)\n", camera.x, camera.z, wall, -wall);
		world->destroy();
		return (1);
	}
	PlayerCollision::move_player_axis(&camera, *world, 0, -2.0);
	PlayerCollision::move_player_axis(&camera, *world, 2, 2.0);
	if (!(camera.x < wall - 1.0) || !(camera.z > -wall + 1.0))
	{
		std::fprintf(stderr, "world-scale: cannot walk away from the wall "
			"camera=(%.4f,%.4f)\n", camera.x, camera.z);
		world->destroy();
		return (1);
	}
	world->destroy();
	return (0);
}

int WorldScaleValidator::validate() const
{
	if (GAME_VOXEL_CHUNK_HEIGHT != 256)
	{
		std::fprintf(stderr, "world-scale: failed height=%d required=256\n",
			GAME_VOXEL_CHUNK_HEIGHT);
		return (1);
	}
	if (validate_chunk(0, 0) != 0 || validate_chunk(511, 511) != 0
		|| validate_chunk(-512, -512) != 0)
		return (1);
	{
		const int32_t edge = WorldCoordinates::WORLD_LIMIT_CHUNKS - 1;
		const int32_t points[][2] = {{edge, edge}, {edge, -edge},
			{-edge, edge}, {-edge, -edge}, {edge, 0}, {-edge, 0}, {0, edge},
			{0, -edge}, {edge / 2, -edge / 3}};

		for (const auto &point : points)
			if (validate_far_chunk(point[0], point[1]) != 0)
				return (1);
	}
	{
		const double limit = static_cast<double>(
			WorldCoordinates::WORLD_LIMIT_BLOCKS);
		const double cameras[][2] = {{limit - 9.75, limit - 12.25},
			{-limit + 7.5, limit - 3.125}, {limit - 0.5, -limit + 0.25},
			{-limit + 1.0, -limit + 1.0}, {0.0, 0.0}, {123456.789, -98765.4321}};

		for (const auto &camera_position : cameras)
			if (validate_far_camera_precision(camera_position[0],
					camera_position[1]) != 0)
				return (1);
	}
	if (validate_world_wall() != 0)
		return (1);
	std::printf("world-scale: ok span=%d blocks (+-%d) height=256 "
		"chunk_edge=%d\n", 2 * WorldCoordinates::WORLD_LIMIT_BLOCKS,
		WorldCoordinates::WORLD_LIMIT_BLOCKS, GAME_VOXEL_CHUNK_WIDTH);
	return (0);
}
