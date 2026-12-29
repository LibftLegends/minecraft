#include "../../src/movement/PlayerMovement.hpp"
#include "../../src/physics/PlayerGeometry.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

static bool player_movement_crosses_revision_barrier(const Camera &camera,
	const World &world, int axis, double delta)
{
	int32_t start_min_chunk_x;
	int32_t start_max_chunk_x;
	int32_t start_min_chunk_z;
	int32_t start_max_chunk_z;
	const double half_width = PlayerGeometry::PLAYER_HALF_WIDTH;
	const auto get_chunk_coordinate = [](double position,
		double chunk_size, int32_t *chunk_out) -> bool
	{
		const double chunk_value = std::floor(position / chunk_size);
		if (chunk_out == nullptr
			|| chunk_value < std::numeric_limits<int32_t>::min()
			|| chunk_value > std::numeric_limits<int32_t>::max())
			return (false);
		*chunk_out = static_cast<int32_t>(chunk_value);
		return (true);
	};
	const auto overlaps_start_footprint = [&](int32_t chunk_x,
		int32_t chunk_z) -> bool
	{
		return (chunk_x >= start_min_chunk_x && chunk_x <= start_max_chunk_x
			&& chunk_z >= start_min_chunk_z && chunk_z <= start_max_chunk_z);
	};
	const auto footprint_hits_new_barrier = [&](double x, double z) -> bool
	{
		int32_t min_chunk_x;
		int32_t max_chunk_x;
		int32_t min_chunk_z;
		int32_t max_chunk_z;
		if (!get_chunk_coordinate(x - half_width,
				GAME_VOXEL_CHUNK_WIDTH, &min_chunk_x)
			|| !get_chunk_coordinate(x + half_width,
				GAME_VOXEL_CHUNK_WIDTH, &max_chunk_x)
			|| !get_chunk_coordinate(z - half_width,
				GAME_VOXEL_CHUNK_DEPTH, &min_chunk_z)
			|| !get_chunk_coordinate(z + half_width,
				GAME_VOXEL_CHUNK_DEPTH, &max_chunk_z))
			return (true);
		for (int64_t chunk_x = min_chunk_x; chunk_x <= max_chunk_x; ++chunk_x)
		{
			for (int64_t chunk_z = min_chunk_z;
				chunk_z <= max_chunk_z; ++chunk_z)
			{
				const int32_t candidate_chunk_x =
					static_cast<int32_t>(chunk_x);
				const int32_t candidate_chunk_z =
					static_cast<int32_t>(chunk_z);
				if (!overlaps_start_footprint(candidate_chunk_x,
						candidate_chunk_z)
					&& world.revision_barrier_blocks_chunk(candidate_chunk_x,
						candidate_chunk_z))
					return (true);
			}
		}
		return (false);
	};
	if (!world.revision_barriers_active() || std::fpclassify(delta) == FP_ZERO)
		return (false);
	if (!std::isfinite(delta) || !std::isfinite(camera.x)
		|| !std::isfinite(camera.z))
		return (true);
	if (!get_chunk_coordinate(camera.x - half_width,
			GAME_VOXEL_CHUNK_WIDTH, &start_min_chunk_x)
		|| !get_chunk_coordinate(camera.x + half_width,
			GAME_VOXEL_CHUNK_WIDTH, &start_max_chunk_x)
		|| !get_chunk_coordinate(camera.z - half_width,
			GAME_VOXEL_CHUNK_DEPTH, &start_min_chunk_z)
		|| !get_chunk_coordinate(camera.z + half_width,
			GAME_VOXEL_CHUNK_DEPTH, &start_max_chunk_z))
		return (true);
	const double steps_value = std::ceil(std::abs(delta) / 0.5);
	if (steps_value > 4096.0)
		return (true);
	const uint32_t steps = std::max(1U,
		static_cast<uint32_t>(steps_value));
	for (uint32_t index = 1U; index <= steps; ++index)
	{
		const double fraction = static_cast<double>(index) / steps;
		const double x = axis == 0 ? camera.x + delta * fraction : camera.x;
		const double z = axis == 2 ? camera.z + delta * fraction : camera.z;
		if (footprint_hits_new_barrier(x, z))
			return (true);
	}
	return (false);
}

PlayerMovement::PlayerMovement()
{
}

PlayerMovement::PlayerMovement(const PlayerMovement &other)
{
	*this = other;
}

PlayerMovement::~PlayerMovement()
{
}

PlayerMovement &PlayerMovement::operator=(const PlayerMovement &other)
{
	(void)other;
	return (*this);
}

bool PlayerMovement::player_in_water(const Camera &camera, const World &world)
{
	uint32_t	blk;
	int32_t		ex;
	int32_t		ey;
	int32_t		ez;
	int32_t		fy;

	ex = static_cast<int32_t>(std::floor(camera.x));
	ey = static_cast<int32_t>(std::floor(camera.y - 0.1));
	ez = static_cast<int32_t>(std::floor(camera.z));
	blk = 0U;
	if (world.block_id_at(ex, ey, ez, &blk)
		&& voxel_block_is_water_fluid(blk) == FT_TRUE)
		return (true);
	fy = static_cast<int32_t>(std::floor(camera.y - 1.5));
	blk = 0U;
	return (world.block_id_at(ex, fy, ez, &blk)
		&& voxel_block_is_water_fluid(blk) == FT_TRUE);
}

bool PlayerMovement::near_water_surface(const Camera &camera,
	const World &world)
{
	const double feet = camera.y - PlayerGeometry::PLAYER_EYE_HEIGHT;
	const int32_t ex = static_cast<int32_t>(std::floor(camera.x));
	const int32_t ez = static_cast<int32_t>(std::floor(camera.z));
	uint32_t blk;

	for (double probe = feet; probe >= feet - 1.0; probe -= 0.25)
	{
		blk = 0U;
		if (world.block_id_at(ex, static_cast<int32_t>(std::floor(probe)), ez,
				&blk) && voxel_block_is_water_fluid(blk) == FT_TRUE)
			return (true);
	}
	return (false);
}

void PlayerMovement::current_push(uint32_t cell_block, const uint32_t neighbours[4],
	double *push_x, double *push_z)
{
	const uint32_t here = voxel_fluid_level(cell_block);
	const double directions[4][2] = {{1.0, 0.0}, {-1.0, 0.0}, {0.0, 1.0}, {0.0, -1.0}};
	double total_x;
	double total_z;
	double length;

	*push_x = 0.0;
	*push_z = 0.0;
	if (voxel_block_is_flowing_water(cell_block) != FT_TRUE)
		return ;
	total_x = 0.0;
	total_z = 0.0;
	for (int32_t side = 0; side < 4; ++side)
	{
		uint32_t level = 0U;
		const uint32_t neighbour = neighbours[side];

		if (voxel_block_is_water_fluid(neighbour) == FT_TRUE)
			level = voxel_fluid_level(neighbour);
		else if (voxel_block_is_solid(neighbour) == FT_TRUE)
			level = here;
		if (level < here)
		{
			total_x += directions[side][0] * static_cast<double>(here - level);
			total_z += directions[side][1] * static_cast<double>(here - level);
		}
	}
	length = std::hypot(total_x, total_z);
	if (length < 1e-9)
		return ;
	*push_x = total_x / length * CURRENT_SPEED;
	*push_z = total_z / length * CURRENT_SPEED;
}

void PlayerMovement::water_current(const Camera &camera, const World &world,
	double *push_x, double *push_z)
{
	const int32_t x = static_cast<int32_t>(std::floor(camera.x));
	const int32_t y = static_cast<int32_t>(std::floor(camera.y - 1.0));
	const int32_t z = static_cast<int32_t>(std::floor(camera.z));
	const int32_t offsets[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
	uint32_t cell = GAME_VOXEL_AIR_BLOCK;
	uint32_t neighbours[4] = {GAME_VOXEL_AIR_BLOCK, GAME_VOXEL_AIR_BLOCK,
		GAME_VOXEL_AIR_BLOCK, GAME_VOXEL_AIR_BLOCK};

	*push_x = 0.0;
	*push_z = 0.0;
	if (!world.block_id_at(x, y, z, &cell)
		|| voxel_block_is_flowing_water(cell) != FT_TRUE)
		return ;
	for (int32_t side = 0; side < 4; ++side)
		(void)world.block_id_at(x + offsets[side][0], y, z + offsets[side][1],
			&neighbours[side]);
	current_push(cell, neighbours, push_x, push_z);
}

bool PlayerMovement::in_water(const Camera &camera, const World &world)
{
	return (player_in_water(camera, world));
}

bool PlayerMovement::player_on_ladder(const Camera &camera, const World &world)
{
	const int32_t x = static_cast<int32_t>(std::floor(camera.x));
	const int32_t z = static_cast<int32_t>(std::floor(camera.z));
	const int32_t feet_y = static_cast<int32_t>(std::floor(camera.y - 1.5));
	for (int32_t y = feet_y; y <= feet_y + 2; ++y)
	{
		uint32_t block = 0U;
		if (world.block_id_at(x, y, z, &block)
			&& block == VOXEL_GENERATOR_LADDER_BLOCK)
			return (true);
	}
	return (false);
}

PlayerMovement::LocalDirection PlayerMovement::local_direction_from_input(
	const CameraInput &input)
{
	LocalDirection	direction;
	double			move_length;

	direction.x = 0.0;
	direction.z = 0.0;
	if (input.move_forward == true)
		direction.z = direction.z + 1.0;
	if (input.move_backward == true)
		direction.z = direction.z - 1.0;
	if (input.move_right == true)
		direction.x = direction.x + 1.0;
	if (input.move_left == true)
		direction.x = direction.x - 1.0;
	move_length = (direction.x * direction.x) + (direction.z * direction.z);
	if (move_length > 1.0)
	{
		direction.x = direction.x * 0.7071067811865475;
		direction.z = direction.z * 0.7071067811865475;
	}
	return (direction);
}

double PlayerMovement::effective_speed(const Camera &camera,
	const CameraInput &input, double speed_scale)
{
	double	speed;

	/* The settings' speed mode decides; camera.speed is only reported. */
	speed = Camera::walk_speed() * speed_scale;
	if (camera.flying == true || input.speed_boost == true)
		speed = speed * Camera::fly_multiplier();
	else if (input.sprint == true)
		speed = speed * Camera::sprint_multiplier();
	return (speed);
}

PlayerMovement::MovementDelta PlayerMovement::camera_horizontal_delta(
	const Camera &camera, const CameraInput &input, double delta_seconds,
	double speed_scale, bool follow_pitch)
{
	LocalDirection	direction;
	MovementDelta	delta;
	double			distance;
	double			yaw_cos;
	double			yaw_sin;
	double			speed;

	delta.x = 0.0;
	delta.z = 0.0;
	if (delta_seconds <= 0.0)
		return (delta);
	direction = local_direction_from_input(input);
	/* Flying along the view: looking up or down turns part of "forward" into
	 * vertical motion (see fly_vertical_velocity). */
	if (follow_pitch == true)
		direction.z = direction.z * std::cos(camera.pitch);
	speed = effective_speed(camera, input, speed_scale);
	distance = speed * delta_seconds;
	yaw_cos = std::cos(camera.yaw);
	yaw_sin = std::sin(camera.yaw);
	delta.x = ((direction.x * yaw_cos) + (direction.z * yaw_sin)) * distance;
	delta.z = ((direction.z * yaw_cos) - (direction.x * yaw_sin)) * distance;
	return (delta);
}

PlayerMovement::CameraSnapshot PlayerMovement::snapshot_camera(
	const Camera &camera)
{
	CameraSnapshot	snapshot;

	snapshot.x = camera.x;
	snapshot.y = camera.y;
	snapshot.z = camera.z;
	return (snapshot);
}

void PlayerMovement::restore_camera(Camera *camera,
	const CameraSnapshot &snapshot)
{
	if (camera == nullptr)
		return ;
	camera->x = snapshot.x;
	camera->y = snapshot.y;
	camera->z = snapshot.z;
}

bool PlayerMovement::move_axis_with_water_step(Camera *camera,
	const World &world, int axis, double delta)
{
	CameraSnapshot	snapshot;

	if (player_movement_crosses_revision_barrier(*camera, world, axis, delta))
		return (false);
	snapshot = snapshot_camera(*camera);
	if (PlayerCollision::move_player_axis(camera, world, axis, delta) == false)
		return (false);
	restore_camera(camera, snapshot);
	PlayerCollision::move_player_axis(camera, world, 1, 1.05);
	if (PlayerCollision::move_player_axis(camera, world, axis, delta) == false)
		return (true);
	restore_camera(camera, snapshot);
	return (false);
}

void PlayerMovement::update_player_horizontal_motion(Camera *camera,
	const CameraInput &input, const World &world, double delta_seconds)
{
	MovementDelta	delta;
	bool			in_water;
	bool			can_step;
	bool			stepped;

	if (camera == nullptr || delta_seconds <= 0.0)
		return ;
	camera->update_orientation(input, delta_seconds);
	in_water = !camera->flying && player_in_water(*camera, world);
	/* Swimming under the surface, like flying, goes where the view points. */
	delta = camera_horizontal_delta(*camera, input, delta_seconds,
			in_water ? SWIM_SPEED_SCALE : 1.0,
			camera->flying || (in_water && head_in_water(*camera, world)));
	if (in_water)
	{
		/* Flowing water carries a swimmer along. */
		double push_x;
		double push_z;

		water_current(*camera, world, &push_x, &push_z);
		delta.x += push_x * delta_seconds;
		delta.z += push_z * delta_seconds;
	}
	can_step = in_water && !input.speed_boost;
	stepped = false;
	camera->against_wall = false;
	if (can_step == true)
		stepped = move_axis_with_water_step(camera, world, 0, delta.x);
	else if (!player_movement_crosses_revision_barrier(*camera, world,
			0, delta.x)
		&& PlayerCollision::move_player_axis(camera, world, 0, delta.x))
		camera->against_wall = true;
	if (can_step == true && stepped == false)
		stepped = move_axis_with_water_step(camera, world, 2, delta.z);
	else if (!player_movement_crosses_revision_barrier(*camera, world,
			2, delta.z)
		&& PlayerCollision::move_player_axis(camera, world, 2, delta.z))
		camera->against_wall = true;
	/* A swimmer whose step-up failed is still pressing on the bank. */
	if (can_step == true && stepped == false
		&& (std::fabs(delta.x) > 0.0 || std::fabs(delta.z) > 0.0))
	{
		CameraSnapshot	probe = snapshot_camera(*camera);
		const double	nudge_x = delta.x > 0.0 ? 0.05 : -0.05;
		const double	nudge_z = delta.z > 0.0 ? 0.05 : -0.05;

		if ((std::fabs(delta.x) > 0.0
				&& PlayerCollision::move_player_axis(camera, world, 0, nudge_x))
			|| (std::fabs(delta.z) > 0.0
				&& PlayerCollision::move_player_axis(camera, world, 2, nudge_z)))
			camera->against_wall = true;
		restore_camera(camera, probe);
	}
}

bool PlayerMovement::head_in_water(const Camera &camera, const World &world)
{
	uint32_t	blk;

	blk = 0U;
	return (world.block_id_at(static_cast<int32_t>(std::floor(camera.x)),
			static_cast<int32_t>(std::floor(camera.y)),
			static_cast<int32_t>(std::floor(camera.z)), &blk)
		&& voxel_block_is_water_fluid(blk) == FT_TRUE);
}

double PlayerMovement::swim_target_velocity(const Camera &camera,
	const CameraInput &input, bool head_submerged)
{
	double	forward;
	double	target;

	forward = 0.0;
	if (input.move_forward == true)
		forward = forward + 1.0;
	if (input.move_backward == true)
		forward = forward - 1.0;
	/* Jump swims up; otherwise a swimmer going forward or back dives or
	 * surfaces along the view; a motionless one sinks slowly. */
	if (input.jump_held == true)
		target = SWIM_VERTICAL_SPEED;
	else if (head_submerged == true && std::fabs(forward) > 0.0)
		target = std::sin(camera.pitch) * forward * SWIM_VERTICAL_SPEED;
	else
		target = -SWIM_SINK_SPEED;
	return (target);
}

void PlayerMovement::update_water_velocity(Camera *camera,
	const CameraInput &input, double delta_seconds, bool head_submerged)
{
	const double	response = 5.0;
	double			target;
	double			blend;

	/* Water is thick: vertical speed eases towards where the swimmer is
	 * heading instead of accelerating freely. */
	target = swim_target_velocity(*camera, input, head_submerged);
	blend = response * delta_seconds;
	if (blend > 1.0)
		blend = 1.0;
	camera->vertical_velocity = camera->vertical_velocity
		+ (target - camera->vertical_velocity) * blend;
	camera->on_ground = false;
}

void PlayerMovement::update_air_velocity(Camera *camera,
	const CameraInput &input, double delta_seconds)
{
	const double	jump_speed = 9.9;
	const double	gravity = 32.0;
	const double	max_fall = -60.0;

	if (camera->on_ground == true && input.jump_pressed == true)
	{
		camera->vertical_velocity = jump_speed;
		camera->on_ground = false;
	}
	camera->vertical_velocity = camera->vertical_velocity - (gravity
			* delta_seconds);
	if (camera->vertical_velocity < max_fall)
		camera->vertical_velocity = max_fall;
}

void PlayerMovement::apply_vertical_motion(Camera *camera, const World &world,
	double delta_seconds, bool in_water)
{
	double	delta_y;
	double	previous_y;
	bool	collided;

	delta_y = camera->vertical_velocity * delta_seconds;
	previous_y = camera->y;
	collided = PlayerCollision::move_player_axis(camera, world, 1, delta_y);
	if (collided == false)
	{
		camera->on_ground = false;
		return ;
	}
	camera->on_ground = !in_water && camera->vertical_velocity <= 0.0
		&& camera->y >= previous_y + delta_y;
	camera->vertical_velocity = 0.0;
}

double PlayerMovement::fly_vertical_velocity(const Camera &camera,
	const CameraInput &input)
{
	double	forward;
	double	velocity;
	double	fly_speed;

	forward = 0.0;
	if (input.move_forward == true)
		forward = forward + 1.0;
	if (input.move_backward == true)
		forward = forward - 1.0;
	fly_speed = effective_speed(camera, input, 1.0);
	/* Forward and back follow the view; jump climbs straight up. */
	velocity = std::sin(camera.pitch) * forward * fly_speed;
	if (input.jump_held == true)
		velocity = velocity + fly_speed;
	return (velocity);
}

void PlayerMovement::update_player_vertical_motion(Camera *camera,
	const CameraInput &input, const World &world, double delta_seconds)
{
	bool	in_water;

	if (camera == nullptr || delta_seconds <= 0.0)
		return ;
	if (camera->flying == true)
	{
		camera->vertical_velocity = fly_vertical_velocity(*camera, input);
		apply_vertical_motion(camera, world, delta_seconds, false);
		camera->on_ground = false;
		return ;
	}
	in_water = player_in_water(*camera, world);
	if (player_on_ladder(*camera, world))
	{
		camera->vertical_velocity = input.jump_held ? 4.0
			: (input.move_backward ? -4.0 : 0.0);
		camera->on_ground = false;
	}
	else if (camera->against_wall == true
		&& (input.move_forward == true || input.jump_held == true)
		&& (in_water == true || near_water_surface(*camera, world)))
	{
		/* Climbing out of the water: Minecraft lifts a swimmer who pushes
		 * against a bank until the body clears the ledge. */
		camera->vertical_velocity = SWIM_CLIMB_SPEED;
		camera->on_ground = false;
	}
	else if (in_water == true)
		update_water_velocity(camera, input, delta_seconds,
			head_in_water(*camera, world));
	else
		update_air_velocity(camera, input, delta_seconds);
	apply_vertical_motion(camera, world, delta_seconds, in_water);
}
