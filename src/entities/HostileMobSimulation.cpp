#include "HostileMobSimulation.hpp"
#include "../coordinates/WorldCoordinates.hpp"
#include "../../Libft/Modules/Errno/errno.hpp"
#include <algorithm>
#include <cmath>
#include <new>

namespace
{
	static const double GRAVITY = 28.0;
	static const double MAXIMUM_FALL_SPEED = 40.0;
	static const double JUMP_SPEED = 8.4;
	static const double MAXIMUM_SUBSTEP = 0.05;
	static const double ATTACK_COOLDOWN_SECONDS = 1.0;
	/* A skeleton that shoots arrows reaches further and draws more slowly. */
	static const double SKELETON_SHOT_REACH = 16.0;
	static const double SKELETON_SHOT_COOLDOWN_SECONDS = 1.8;
	static const double SKELETON_ARROW_SPREAD = 0.05;
	static const double SKELETON_ARROW_LIFT_PER_BLOCK = 0.03;
	static const double CREEPER_FUSE_SECONDS = 1.5;
	static const double CREEPER_TRIGGER_DISTANCE = 3.0;
	static const double CREEPER_BLAST_RADIUS = 4.5;
	static const int32_t CREEPER_BLAST_DAMAGE = 14;
	static const double SPAWN_INTERVAL_SECONDS = 2.5;

	/* Chase speeds in blocks per second, against the player's 4.3 walking
	 * and 5.6 sprinting: a walker is caught by a spider, outruns the rest. */
	struct MobKind
	{
		double half_width;
		double height;
		double speed;
		double aggro_radius;
		double reach;
		int32_t damage;
		int32_t health;
	};

	static MobKind mob_kind(uint32_t type) noexcept
	{
		if (type == static_cast<uint32_t>(EntityState::Kind::CREEPER))
			return {0.3, 1.7, 3.2, 16.0, 0.0, CREEPER_BLAST_DAMAGE, 20};
		if (type == static_cast<uint32_t>(EntityState::Kind::SPIDER))
			return {0.45, 0.9, 4.6, 16.0, 1.6, 2, 16};
		if (type == static_cast<uint32_t>(EntityState::Kind::SKELETON))
			return {0.3, 1.9, 3.2, 20.0, 8.0, 2, 20};
		return {0.3, 1.8, 3.5, 18.0, 1.6, 3, 20};
	}

	static uint64_t to_millis(double seconds) noexcept
	{
		if (!(seconds > 0.0))
			return (0U);
		return (static_cast<uint64_t>(seconds * 1000.0));
	}

	static bool block_is_solid(const World &world, int32_t x, int32_t y,
		int32_t z) noexcept
	{
		if (y < 0)
			return (true);
		if (y >= GAME_VOXEL_CHUNK_HEIGHT)
			return (false);
		return (world.solid_block_at(x, y, z));
	}

	static bool block_is_water(const World &world, int32_t x, int32_t y,
		int32_t z) noexcept
	{
		uint32_t block_id = GAME_VOXEL_AIR_BLOCK;

		if (y < 0 || y >= GAME_VOXEL_CHUNK_HEIGHT
			|| !world.block_id_at(x, y, z, &block_id))
			return (false);
		return (voxel_block_is_liquid(block_id) != FT_FALSE);
	}

	static bool chunk_is_ready(const World &world, int32_t x, int32_t z) noexcept
	{
		const WorldChunk *chunk = world.find_chunk(
			WorldCoordinates::floor_divide(x, GAME_VOXEL_CHUNK_WIDTH),
			WorldCoordinates::floor_divide(z, GAME_VOXEL_CHUNK_DEPTH));

		return (chunk != nullptr && chunk->initialized);
	}

	/* True if the mob's box, with its feet at (x, y, z), overlaps solid blocks
	 * or leaves loaded terrain. */
	static bool box_collides(const World &world, const MobKind &kind, double x,
		double y, double z) noexcept
	{
		const int32_t min_x = static_cast<int32_t>(std::floor(x - kind.half_width + 0.0001));
		const int32_t max_x = static_cast<int32_t>(std::floor(x + kind.half_width - 0.0001));
		const int32_t min_y = static_cast<int32_t>(std::floor(y + 0.0001));
		const int32_t max_y = static_cast<int32_t>(std::floor(y + kind.height - 0.0001));
		const int32_t min_z = static_cast<int32_t>(std::floor(z - kind.half_width + 0.0001));
		const int32_t max_z = static_cast<int32_t>(std::floor(z + kind.half_width - 0.0001));

		for (int32_t block_z = min_z; block_z <= max_z; ++block_z)
			for (int32_t block_x = min_x; block_x <= max_x; ++block_x)
			{
				if (!chunk_is_ready(world, block_x, block_z))
					return (true);
				for (int32_t block_y = min_y; block_y <= max_y; ++block_y)
					if (block_is_solid(world, block_x, block_y, block_z))
						return (true);
			}
		return (false);
	}

	/* Move along one axis as far as the world allows (up to `amount`);
	 * returns true if something blocked the full movement. */
	static bool move_axis(const World &world, const MobKind &kind, EntityState &state,
		int axis, double amount) noexcept
	{
		double *target = &state.position_x;
		double low = 0.0;
		double high = amount;

		if (axis == 1)
			target = &state.position_y;
		else if (axis == 2)
			target = &state.position_z;
		if (std::fabs(amount) < 1.0e-9)
			return (false);
		{
			double x = state.position_x;
			double y = state.position_y;
			double z = state.position_z;

			if (axis == 0)
				x += amount;
			else if (axis == 1)
				y += amount;
			else
				z += amount;
			if (!box_collides(world, kind, x, y, z))
			{
				*target += amount;
				return (false);
			}
		}
		for (int iteration = 0; iteration < 8; ++iteration)
		{
			const double middle = (low + high) * 0.5;
			double x = state.position_x;
			double y = state.position_y;
			double z = state.position_z;

			if (axis == 0)
				x += middle;
			else if (axis == 1)
				y += middle;
			else
				z += middle;
			if (box_collides(world, kind, x, y, z))
				high = middle;
			else
				low = middle;
		}
		*target += low;
		return (true);
	}

	static bool on_ground(const World &world, const MobKind &kind,
		const EntityState &state) noexcept
	{
		return (box_collides(world, kind, state.position_x,
			state.position_y - 0.05, state.position_z));
	}

	static bool in_water(const World &world, const EntityState &state) noexcept
	{
		return (block_is_water(world,
			static_cast<int32_t>(std::floor(state.position_x)),
			static_cast<int32_t>(std::floor(state.position_y + 0.4)),
			static_cast<int32_t>(std::floor(state.position_z))));
	}

	static bool line_of_sight(const World &world, double from_x, double from_y,
		double from_z, double to_x, double to_y, double to_z) noexcept
	{
		const double dx = to_x - from_x;
		const double dy = to_y - from_y;
		const double dz = to_z - from_z;
		const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
		const int32_t steps = static_cast<int32_t>(std::ceil(distance * 3.0));

		for (int32_t step = 1; step < steps; ++step)
		{
			const double progress = static_cast<double>(step)
				/ static_cast<double>(steps);

			if (block_is_solid(world,
					static_cast<int32_t>(std::floor(from_x + dx * progress)),
					static_cast<int32_t>(std::floor(from_y + dy * progress)),
					static_cast<int32_t>(std::floor(from_z + dz * progress))))
				return (false);
		}
		return (true);
	}
}

HostileMobSimulation::HostileMobSimulation()
	: clock_seconds_(0.0), spawn_timer_(0.0),
	random_state_(UINT64_C(0x9E3779B97F4A7C15)), spawned_count_(0U)
{
}

HostileMobSimulation::HostileMobSimulation(const HostileMobSimulation &other)
	: clock_seconds_(other.clock_seconds_), spawn_timer_(other.spawn_timer_),
	random_state_(other.random_state_), spawned_count_(other.spawned_count_)
{
}

HostileMobSimulation::~HostileMobSimulation()
{
}

HostileMobSimulation &HostileMobSimulation::operator=(
	const HostileMobSimulation &other)
{
	this->clock_seconds_ = other.clock_seconds_;
	this->spawn_timer_ = other.spawn_timer_;
	this->random_state_ = other.random_state_;
	this->spawned_count_ = other.spawned_count_;
	return (*this);
}

void HostileMobSimulation::reset(uint64_t seed)
{
	this->clock_seconds_ = 0.0;
	this->spawn_timer_ = 0.0;
	this->random_state_ = seed ^ UINT64_C(0x9E3779B97F4A7C15);
	if (this->random_state_ == 0U)
		this->random_state_ = UINT64_C(0x9E3779B97F4A7C15);
	this->spawned_count_ = 0U;
}

double HostileMobSimulation::clock_seconds() const noexcept
{
	return (this->clock_seconds_);
}

uint32_t HostileMobSimulation::spawned_count() const noexcept
{
	return (this->spawned_count_);
}

uint32_t HostileMobSimulation::next_random(uint32_t range) noexcept
{
	this->random_state_ ^= this->random_state_ << 13U;
	this->random_state_ ^= this->random_state_ >> 7U;
	this->random_state_ ^= this->random_state_ << 17U;
	if (range == 0U)
		return (0U);
	return (static_cast<uint32_t>((this->random_state_ >> 11U) % range));
}

double HostileMobSimulation::next_unit() noexcept
{
	return (static_cast<double>(this->next_random(1000000U)) / 1000000.0);
}

bool HostileMobSimulation::is_hostile_kind(uint32_t type) noexcept
{
	return (type == static_cast<uint32_t>(EntityState::Kind::ZOMBIE)
		|| type == static_cast<uint32_t>(EntityState::Kind::CREEPER)
		|| type == static_cast<uint32_t>(EntityState::Kind::SKELETON)
		|| type == static_cast<uint32_t>(EntityState::Kind::SPIDER));
}

bool HostileMobSimulation::intersect_body(const EntityState &state,
	const Camera &camera, double dx, double dy, double dz,
	double &distance) noexcept
{
	const MobKind kind = mob_kind(state.type);
	double entry = 0.0;
	double exit_distance = distance;
	const auto clip = [&](double offset, double direction, double extent)
	{
		if (std::abs(direction) < 1e-10)
			return (std::abs(offset) <= extent);
		const double center = offset / direction;
		const double radius = extent / std::abs(direction);
		entry = std::max(entry, center - radius);
		exit_distance = std::min(exit_distance, center + radius);
		return (entry <= exit_distance);
	};

	if (!is_hostile_kind(state.type)
		|| !clip(state.position_x - camera.x, dx, kind.half_width)
		|| !clip(state.position_y + kind.height * 0.5 - camera.y,
			dy, kind.height * 0.5)
		|| !clip(state.position_z - camera.z, dz, kind.half_width))
		return (false);
	distance = entry;
	return (true);
}

bool HostileMobSimulation::can_stand_at(const World &world, uint32_t type,
	double x, double y, double z) noexcept
{
	const MobKind kind = mob_kind(type);
	EntityState probe;

	probe.position_x = x;
	probe.position_y = y;
	probe.position_z = z;
	if (box_collides(world, kind, x, y, z))
		return (false);
	if (block_is_water(world, static_cast<int32_t>(std::floor(x)),
			static_cast<int32_t>(std::floor(y)),
			static_cast<int32_t>(std::floor(z))))
		return (false);
	return (on_ground(world, kind, probe));
}

int32_t HostileMobSimulation::try_spawn(World &world, WorldEntityStore &entities,
	double player_x, double player_feet_y, double player_z,
	uint32_t nearby_hostiles, uint32_t surface_hostiles) noexcept
{
	if (nearby_hostiles >= MAXIMUM_NEARBY_HOSTILES)
		return (FT_ERR_SUCCESS);
	for (int attempt = 0; attempt < 10; ++attempt)
	{
		const double angle = this->next_unit() * 6.283185307179586;
		const double distance = SPAWN_MINIMUM_DISTANCE + this->next_unit()
			* (SPAWN_MAXIMUM_DISTANCE - SPAWN_MINIMUM_DISTANCE);
		const double x = player_x + std::cos(angle) * distance;
		const double z = player_z + std::sin(angle) * distance;
		const bool look_underground = (attempt % 2) == 0;
		const int32_t block_x = static_cast<int32_t>(std::floor(x));
		const int32_t block_z = static_cast<int32_t>(std::floor(z));
		double surface_top = 0.0;
		int32_t feet_y;
		uint8_t light = 0U;
		uint32_t type;
		EntityState state;
		uint32_t entity_id = 0U;
		const uint32_t roll = this->next_random(100U);

		if (!chunk_is_ready(world, block_x, block_z)
			|| !world.surface_top_at(block_x, block_z, &surface_top))
			continue ;
		if (look_underground)
		{
			/* A random depth under the surface near the player's height. */
			feet_y = static_cast<int32_t>(std::floor(player_feet_y))
				+ static_cast<int32_t>(this->next_random(18U)) - 12;
			if (feet_y < 8 || feet_y >= static_cast<int32_t>(surface_top) - 3)
				continue ;
		}
		else
		{
			if (surface_hostiles >= MAXIMUM_SURFACE_HOSTILES
				|| this->next_unit() > 0.4)
				continue ;
			/* surface_top is the top block's y plus one: the first free cell. */
			feet_y = static_cast<int32_t>(std::floor(surface_top));
		}
		if (!can_stand_at(world, static_cast<uint32_t>(
					EntityState::Kind::ZOMBIE), block_x + 0.5, feet_y, block_z + 0.5))
			continue ;
		/* Not on a tree: leaves and logs are solid but are not ground. */
		{
			uint32_t below = GAME_VOXEL_AIR_BLOCK;

			if (world.block_id_at(block_x, feet_y - 1, block_z, &below)
				&& ((below >= 4U && below <= 7U)
					|| (below >= 32U && below <= 35U)
					|| (below >= 38U && below <= 47U)))
				continue ;
		}
		if (!world.light_level_at(block_x, feet_y, block_z, &light))
			continue ;
		/* Caves must be dark; open ground gets the occasional wanderer. */
		if (look_underground && std::max(voxel_light_sky(light),
				voxel_light_block(light)) > 7U)
			continue ;
		if (look_underground && roll < 20U)
			type = static_cast<uint32_t>(EntityState::Kind::SKELETON);
		else if (roll < 55U)
			type = static_cast<uint32_t>(EntityState::Kind::ZOMBIE);
		else if (roll < 80U)
			type = static_cast<uint32_t>(EntityState::Kind::CREEPER);
		else
			type = static_cast<uint32_t>(EntityState::Kind::SPIDER);
		state.id = 0U;
		state.type = type;
		state.position_x = block_x + 0.5;
		state.position_y = static_cast<double>(feet_y);
		state.position_z = block_z + 0.5;
		state.velocity_x = 0.0;
		state.velocity_y = 0.0;
		state.velocity_z = 0.0;
		state.orientation_yaw = this->next_unit() * 6.283185307179586;
		state.orientation_pitch = 0.0;
		state.health = mob_kind(type).health;
		state.action_state = static_cast<uint32_t>(EntityState::ActionState::IDLE);
		state.tick = 0U;
		if (entities.spawn(state, &entity_id) == FT_ERR_SUCCESS)
		{
			this->spawned_count_ += 1U;
			return (FT_ERR_SUCCESS);
		}
	}
	return (FT_ERR_SUCCESS);
}

int32_t HostileMobSimulation::update(World &world, WorldEntityStore &entities,
	double camera_x, double camera_y, double camera_z, double delta_seconds,
	bool allow_spawning,
	std::vector<WorldHostileAttackEvent> *attacks_out,
	std::vector<WorldHostileShot> *shots_out) noexcept
{
	std::vector<WorldEntitySnapshot> nearby;
	const double player_feet_y = camera_y - PLAYER_EYE_HEIGHT;
	uint32_t hostile_count = 0U;
	uint32_t surface_count = 0U;
	double dt = delta_seconds;

	if (!std::isfinite(camera_x) || !std::isfinite(camera_y)
		|| !std::isfinite(camera_z) || !std::isfinite(delta_seconds))
		return (FT_ERR_INVALID_ARGUMENT);
	if (attacks_out != nullptr)
		attacks_out->clear();
	if (shots_out != nullptr)
		shots_out->clear();
	if (dt <= 0.0)
		return (FT_ERR_SUCCESS);
	if (dt > 0.25)
		dt = 0.25;
	this->clock_seconds_ += dt;
	{
		/* Wide enough to also find the mobs that are due to despawn. */
		const int32_t result = entities.query_radius(camera_x, camera_y, camera_z,
			DESPAWN_DISTANCE + 96.0, 512U, nearby);

		if (result == FT_ERR_FULL)
			return (FT_ERR_SUCCESS);
		if (result != FT_ERR_SUCCESS)
			return (result);
	}
	for (WorldEntitySnapshot &snapshot : nearby)
	{
		EntityState &state = snapshot.state;
		const MobKind kind = mob_kind(state.type);
		const double offset_x = camera_x - state.position_x;
		const double offset_z = camera_z - state.position_z;
		const double distance_flat = std::sqrt(offset_x * offset_x
			+ offset_z * offset_z);
		const double offset_y = player_feet_y - state.position_y;
		double move_x = 0.0;
		double move_z = 0.0;
		bool chasing = false;
		bool attacked = false;
		bool exploded = false;
		bool changed_action = false;
		uint64_t revision_after = 0U;

		if (!is_hostile_kind(state.type)
			|| state.action_state == static_cast<uint32_t>(
				EntityState::ActionState::DEAD) || state.health <= 0)
			continue ;
		/* Left far behind: let it go, whether or not its chunk is loaded. */
		if (distance_flat > DESPAWN_DISTANCE - 8.0)
		{
			(void)entities.despawn(state.id, snapshot.revision);
			continue ;
		}
		hostile_count += 1U;
		if (distance_flat > SIMULATION_RADIUS)
			continue ;
		if (!chunk_is_ready(world, static_cast<int32_t>(std::floor(state.position_x)),
				static_cast<int32_t>(std::floor(state.position_z))))
			continue ;
		{
			uint8_t light = 0U;

			if (world.light_level_at(static_cast<int32_t>(std::floor(state.position_x)),
					static_cast<int32_t>(std::floor(state.position_y)),
					static_cast<int32_t>(std::floor(state.position_z)), &light)
				&& voxel_light_sky(light) >= 12U)
				surface_count += 1U;
		}
		/* Decide where to go. */
		/* Mobs notice the player by proximity, not only by sight, as they
		 * would by sound; sight still matters for landing a hit. */
		chasing = distance_flat <= kind.aggro_radius
			&& std::fabs(offset_y) <= 12.0;
		if (state.type == static_cast<uint32_t>(EntityState::Kind::SKELETON)
			&& distance_flat < 6.0 && distance_flat > 0.01)
		{
			/* Archers back away from a player who gets close. */
			move_x = -offset_x / distance_flat;
			move_z = -offset_z / distance_flat;
		}
		else if (chasing && distance_flat > 0.01)
		{
			double stop_distance = 0.9;

			if (state.type == static_cast<uint32_t>(EntityState::Kind::SKELETON))
				stop_distance = 7.0;
			if (distance_flat > stop_distance)
			{
				move_x = offset_x / distance_flat;
				move_z = offset_z / distance_flat;
			}
		}
		/* Attack or fuse. */
		{
			const uint64_t now = to_millis(this->clock_seconds_);
			const uint64_t since = state.tick <= now ? now - state.tick : 0U;
			const bool shoots = shots_out != nullptr && state.type
				== static_cast<uint32_t>(EntityState::Kind::SKELETON);
			const bool cooled = since >= to_millis(shoots
				? SKELETON_SHOT_COOLDOWN_SECONDS : ATTACK_COOLDOWN_SECONDS);

			if (state.type == static_cast<uint32_t>(EntityState::Kind::CREEPER))
			{
				const bool fusing = state.action_state
					== static_cast<uint32_t>(EntityState::ActionState::ATTACKING);

				if (!fusing && distance_flat <= CREEPER_TRIGGER_DISTANCE
					&& std::fabs(offset_y) <= 2.0)
				{
					state.action_state = static_cast<uint32_t>(
						EntityState::ActionState::ATTACKING);
					state.tick = now;
					changed_action = true;
				}
				else if (fusing && distance_flat > CREEPER_TRIGGER_DISTANCE + 2.5)
				{
					/* The player got away: the fuse is cancelled. */
					state.action_state = static_cast<uint32_t>(
						EntityState::ActionState::WALKING);
					changed_action = true;
				}
				else if (fusing && now >= state.tick
					&& now - state.tick >= to_millis(CREEPER_FUSE_SECONDS))
					exploded = true;
				if (fusing)
				{
					/* A fusing creeper stands still. */
					move_x = 0.0;
					move_z = 0.0;
				}
			}
			else if (shoots)
			{
				if (distance_flat <= SKELETON_SHOT_REACH
					&& distance_flat >= 2.0 && std::fabs(offset_y) <= 12.0
					&& cooled && line_of_sight(world, state.position_x,
						state.position_y + kind.height * 0.9, state.position_z,
						camera_x, camera_y, camera_z))
					attacked = true;
			}
			else if (distance_flat <= kind.reach && std::fabs(offset_y) <= 2.2
				&& cooled && line_of_sight(world, state.position_x,
					state.position_y + kind.height * 0.9, state.position_z,
					camera_x, camera_y, camera_z))
				attacked = true;
		}
		/* Integrate movement in small steps so nothing tunnels through walls. */
		{
			double remaining = dt;
			double speed = kind.speed;
			bool jumped_for_wall = false;

			if (in_water(world, state))
				speed *= 0.6;
			while (remaining > 1.0e-9)
			{
				const double step = std::min(remaining, MAXIMUM_SUBSTEP);
				const bool grounded = on_ground(world, kind, state);
				const bool swimming = in_water(world, state);
				const double distance_x = move_x * speed * step;
				const double distance_z = move_z * speed * step;
				bool blocked_x;
				bool blocked_z;

				remaining -= step;
				blocked_x = move_axis(world, kind, state, 0, distance_x);
				blocked_z = move_axis(world, kind, state, 2, distance_z);
				if (grounded && (blocked_x || blocked_z) && !jumped_for_wall
					&& (std::fabs(move_x) > 0.0 || std::fabs(move_z) > 0.0)
					&& !box_collides(world, kind, state.position_x
						+ (blocked_x ? move_x * 0.45 : 0.0),
						state.position_y + 1.1, state.position_z
						+ (blocked_z ? move_z * 0.45 : 0.0)))
				{
					state.velocity_y = JUMP_SPEED;
					jumped_for_wall = true;
				}
				if (swimming)
					state.velocity_y = std::max(state.velocity_y, 2.2);
				else if (!grounded || state.velocity_y > 0.0)
					state.velocity_y = std::max(-MAXIMUM_FALL_SPEED,
						state.velocity_y - GRAVITY * step);
				if (grounded && state.velocity_y <= 0.0)
					state.velocity_y = 0.0;
				if (move_axis(world, kind, state, 1, state.velocity_y * step))
					state.velocity_y = 0.0;
				if (state.position_y < -20.0)
					break ;
			}
		}
		state.velocity_x = move_x * kind.speed;
		state.velocity_z = move_z * kind.speed;
		if (std::fabs(move_x) > 0.0 || std::fabs(move_z) > 0.0)
			state.orientation_yaw = std::atan2(move_x, move_z);
		else if (chasing && distance_flat > 0.01)
			state.orientation_yaw = std::atan2(offset_x, offset_z);
		if (state.type != static_cast<uint32_t>(EntityState::Kind::CREEPER)
			|| state.action_state != static_cast<uint32_t>(
				EntityState::ActionState::ATTACKING))
		{
			const uint64_t now = to_millis(this->clock_seconds_);

			if (attacked)
			{
				state.tick = now;
				state.action_state = static_cast<uint32_t>(
					EntityState::ActionState::ATTACKING);
			}
			else if (state.type != static_cast<uint32_t>(EntityState::Kind::CREEPER)
				&& state.action_state == static_cast<uint32_t>(
					EntityState::ActionState::ATTACKING)
				&& now >= state.tick && now - state.tick >= 450U)
				state.action_state = static_cast<uint32_t>(
					EntityState::ActionState::WALKING);
			else if (!attacked && (std::fabs(move_x) > 0.0 || std::fabs(move_z) > 0.0)
				&& state.action_state != static_cast<uint32_t>(
					EntityState::ActionState::ATTACKING))
				state.action_state = static_cast<uint32_t>(
					EntityState::ActionState::WALKING);
			else if (!attacked && std::fabs(move_x) <= 0.0 && std::fabs(move_z) <= 0.0
				&& state.action_state != static_cast<uint32_t>(
					EntityState::ActionState::ATTACKING))
				state.action_state = static_cast<uint32_t>(
					EntityState::ActionState::IDLE);
		}
		(void)changed_action;
		if (exploded)
		{
			const double blast_distance = std::sqrt(distance_flat * distance_flat
				+ offset_y * offset_y);

			if (blast_distance <= CREEPER_BLAST_RADIUS && attacks_out != nullptr)
			{
				int32_t damage = static_cast<int32_t>(CREEPER_BLAST_DAMAGE
					* (1.0 - blast_distance / CREEPER_BLAST_RADIUS));

				if (damage < 1)
					damage = 1;
				attacks_out->push_back({state.id, damage, state.position_x,
					state.position_z});
			}
			(void)entities.despawn(state.id, snapshot.revision);
			continue ;
		}
		if (entities.update(state.id, snapshot.revision, state,
				&revision_after) != FT_ERR_SUCCESS)
			continue ;
		if (attacked && shots_out != nullptr && state.type
				== static_cast<uint32_t>(EntityState::Kind::SKELETON))
		{
			WorldHostileShot shot = {};
			const double origin_y = state.position_y + kind.height * 0.9;
			double aim_x = camera_x - state.position_x;
			double aim_y = camera_y - 0.2 - origin_y;
			double aim_z = camera_z - state.position_z;
			const double aim_distance = std::sqrt(aim_x * aim_x + aim_y * aim_y
				+ aim_z * aim_z);
			double length;

			/* Aim a little high for the drop of the arrow, and miss a little. */
			aim_y += aim_distance * SKELETON_ARROW_LIFT_PER_BLOCK;
			aim_x += (this->next_unit() - 0.5) * 2.0 * SKELETON_ARROW_SPREAD
				* aim_distance;
			aim_y += (this->next_unit() - 0.5) * 2.0 * SKELETON_ARROW_SPREAD
				* aim_distance;
			aim_z += (this->next_unit() - 0.5) * 2.0 * SKELETON_ARROW_SPREAD
				* aim_distance;
			length = std::sqrt(aim_x * aim_x + aim_y * aim_y + aim_z * aim_z);
			if (length > 1.0e-6)
			{
				shot.shooter_entity_id = state.id;
				shot.damage = kind.damage + 1;
				shot.origin_x = state.position_x;
				shot.origin_y = origin_y;
				shot.origin_z = state.position_z;
				shot.direction_x = aim_x / length;
				shot.direction_y = aim_y / length;
				shot.direction_z = aim_z / length;
				shots_out->push_back(shot);
			}
		}
		else if (attacked && attacks_out != nullptr)
			attacks_out->push_back({state.id, kind.damage, state.position_x,
				state.position_z});
	}
	if (allow_spawning)
	{
		this->spawn_timer_ += dt;
		if (this->spawn_timer_ >= SPAWN_INTERVAL_SECONDS)
		{
			this->spawn_timer_ = 0.0;
			return (this->try_spawn(world, entities, camera_x, player_feet_y,
				camera_z, hostile_count, surface_count));
		}
	}
	return (FT_ERR_SUCCESS);
}
