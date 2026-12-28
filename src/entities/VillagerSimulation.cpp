#include "VillagerSimulation.hpp"
#include "../coordinates/WorldCoordinates.hpp"
#include "../../Libft/Modules/Errno/errno.hpp"
#include <algorithm>
#include <cmath>
#include <new>

namespace
{
	static const double TALK_RANGE = 8.0;
	static const double FACE_PLAYER_RANGE = 6.0;
	static const double POPULATE_INTERVAL_SECONDS = 1.0;
	static const double TALK_INTERVAL_SECONDS = 1.0;
	static const double VILLAGE_QUERY_RADIUS = 60.0;
	static const int32_t VILLAGER_HEALTH = 20;

	static uint64_t site_key(const VillageSite &site) noexcept
	{
		return ((static_cast<uint64_t>(static_cast<uint32_t>(
			site.center_chunk_x)) << 32U)
			| static_cast<uint64_t>(static_cast<uint32_t>(site.center_chunk_z)));
	}

	static uint64_t to_millis(double seconds) noexcept
	{
		if (!(seconds > 0.0))
			return (0U);
		return (static_cast<uint64_t>(seconds * 1000.0));
	}

	static bool chunk_ready(const World &world, int32_t chunk_x,
		int32_t chunk_z) noexcept
	{
		const WorldChunk *chunk = world.find_chunk(chunk_x, chunk_z);

		return (chunk != nullptr && chunk->initialized);
	}

	static bool block_is_liquid(const World &world, int32_t x, int32_t y,
		int32_t z) noexcept
	{
		uint32_t block_id = GAME_VOXEL_AIR_BLOCK;

		return (world.block_id_at(x, y, z, &block_id)
			&& voxel_block_is_liquid(block_id) != FT_FALSE);
	}
}

VillagerSimulation::VillagerSimulation() : village_seed_(0U),
	random_state_(0x9E3779B97F4A7C15ULL), clock_seconds_(0.0),
	populate_timer_(0.0), talk_timer_(0.0), populated_()
{
}

VillagerSimulation::VillagerSimulation(const VillagerSimulation &other)
	: village_seed_(other.village_seed_), random_state_(other.random_state_),
	clock_seconds_(other.clock_seconds_),
	populate_timer_(other.populate_timer_), talk_timer_(other.talk_timer_),
	populated_(other.populated_)
{
}

VillagerSimulation::~VillagerSimulation()
{
}

VillagerSimulation &VillagerSimulation::operator=(
	const VillagerSimulation &other)
{
	if (this != &other)
	{
		village_seed_ = other.village_seed_;
		random_state_ = other.random_state_;
		clock_seconds_ = other.clock_seconds_;
		populate_timer_ = other.populate_timer_;
		talk_timer_ = other.talk_timer_;
		populated_ = other.populated_;
	}
	return (*this);
}

void VillagerSimulation::reset(uint64_t village_seed, uint64_t random_seed)
{
	village_seed_ = village_seed;
	random_state_ = random_seed != 0U ? random_seed : 0x9E3779B97F4A7C15ULL;
	clock_seconds_ = 0.0;
	populate_timer_ = 0.0;
	talk_timer_ = 0.0;
	populated_.clear();
}

double VillagerSimulation::clock_seconds() const noexcept
{
	return (clock_seconds_);
}

uint32_t VillagerSimulation::populated_count() const noexcept
{
	return (static_cast<uint32_t>(populated_.size()));
}

bool VillagerSimulation::is_villager(uint32_t type) noexcept
{
	return (type == static_cast<uint32_t>(EntityState::Kind::VILLAGER));
}

uint32_t VillagerSimulation::trade_of(uint32_t entity_id) noexcept
{
	return (entity_id % TRADES);
}

uint32_t VillagerSimulation::next_random(uint32_t range) noexcept
{
	random_state_ ^= random_state_ << 13U;
	random_state_ ^= random_state_ >> 7U;
	random_state_ ^= random_state_ << 17U;
	if (range == 0U)
		return (0U);
	return (static_cast<uint32_t>((random_state_ >> 11U) % range));
}

double VillagerSimulation::next_unit() noexcept
{
	return (static_cast<double>(next_random(1000000U)) / 1000000.0);
}

bool VillagerSimulation::can_stand_at(const World &world, double x, double y,
	double z) noexcept
{
	const int32_t block_x = static_cast<int32_t>(std::floor(x));
	const int32_t block_y = static_cast<int32_t>(std::floor(y + 0.0001));
	const int32_t block_z = static_cast<int32_t>(std::floor(z));

	if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)
		|| block_y < 1 || block_y + 2 >= GAME_VOXEL_CHUNK_HEIGHT)
		return (false);
	if (!chunk_ready(world, WorldCoordinates::floor_divide(block_x,
				GAME_VOXEL_CHUNK_WIDTH),
			WorldCoordinates::floor_divide(block_z, GAME_VOXEL_CHUNK_DEPTH)))
		return (false);
	return (world.solid_block_at(block_x, block_y - 1, block_z)
		&& !world.solid_block_at(block_x, block_y, block_z)
		&& !world.solid_block_at(block_x, block_y + 1, block_z)
		&& !block_is_liquid(world, block_x, block_y, block_z)
		&& !block_is_liquid(world, block_x, block_y - 1, block_z));
}

int32_t VillagerSimulation::populate(World &world, WorldEntityStore &entities,
	double camera_x, double camera_z) noexcept
{
	const int32_t region_x = WorldCoordinates::floor_divide(
		static_cast<int32_t>(std::floor(camera_x)),
		VillageGenerator::REGION_CHUNKS * GAME_VOXEL_CHUNK_WIDTH);
	const int32_t region_z = WorldCoordinates::floor_divide(
		static_cast<int32_t>(std::floor(camera_z)),
		VillageGenerator::REGION_CHUNKS * GAME_VOXEL_CHUNK_DEPTH);

	for (int32_t dz = -1; dz <= 1; ++dz)
	{
		for (int32_t dx = -1; dx <= 1; ++dx)
		{
			const VillageSite site = VillageGenerator::site_for_region(
				village_seed_, region_x + dx, region_z + dz);
			const double centre_x = static_cast<double>(
				site.center_chunk_x * GAME_VOXEL_CHUNK_WIDTH + 8);
			const double centre_z = static_cast<double>(
				site.center_chunk_z * GAME_VOXEL_CHUNK_DEPTH + 8);
			std::vector<VillageSpot> spots;
			std::vector<WorldEntitySnapshot> present;
			bool ready = true;
			uint32_t existing = 0U;
			uint32_t placed = 0U;

			if (!site.exists || populated_.count(site_key(site)) != 0U
				|| std::hypot(centre_x - camera_x, centre_z - camera_z)
					> POPULATE_DISTANCE)
				continue ;
			/* Wait until all nine chunks of the village are there. */
			for (int32_t chunk_dz = -1; chunk_dz <= 1 && ready; ++chunk_dz)
				for (int32_t chunk_dx = -1; chunk_dx <= 1 && ready; ++chunk_dx)
					ready = chunk_ready(world, site.center_chunk_x + chunk_dx,
						site.center_chunk_z + chunk_dz);
			if (!ready)
				continue ;
			if (entities.query_radius(centre_x, 64.0, centre_z,
					VILLAGE_QUERY_RADIUS + 200.0, 512U, present)
				== FT_ERR_SUCCESS)
			{
				for (const WorldEntitySnapshot &snapshot : present)
					if (is_villager(snapshot.state.type)
						&& std::hypot(snapshot.state.position_x - centre_x,
							snapshot.state.position_z - centre_z)
							<= VILLAGE_QUERY_RADIUS)
						existing += 1U;
			}
			try
			{
				populated_.insert(site_key(site));
				VillageGenerator::villager_spots(village_seed_, site, &spots);
			}
			catch (...)
			{
				return (FT_ERR_NO_MEMORY);
			}
			if (existing != 0U)
				continue ;
			/* Spread the starting places out by a fixed shuffle of the spots. */
			for (std::size_t index = spots.size(); index > 1U; --index)
			{
#if defined(__linux__) || defined(_WIN64)
				/* uint64_t is size_t on Linux and Win64, so a cast would be useless. */
				const std::size_t other = (site.hash >> (index % 40U)) % index;
#else
				const std::size_t other = static_cast<std::size_t>(
					(site.hash >> (index % 40U)) % index);
#endif

				std::swap(spots[index - 1U], spots[other]);
			}
			for (const VillageSpot &spot : spots)
			{
				EntityState state;
				double top = 0.0;
				uint32_t id = 0U;

				if (placed >= VILLAGERS_PER_VILLAGE)
					break ;
				if (!world.surface_top_at(spot.x, spot.z, &top))
					continue ;
				state.type = static_cast<uint32_t>(EntityState::Kind::VILLAGER);
				state.position_x = static_cast<double>(spot.x) + 0.5;
				state.position_y = std::floor(top);
				state.position_z = static_cast<double>(spot.z) + 0.5;
				state.orientation_yaw = next_unit() * 6.283185307179586;
				state.health = VILLAGER_HEALTH;
				state.action_state = static_cast<uint32_t>(
					EntityState::ActionState::IDLE);
				state.tick = to_millis(clock_seconds_) + next_random(3000U);
				if (!can_stand_at(world, state.position_x, state.position_y,
						state.position_z))
					continue ;
				if (entities.spawn(state, &id) == FT_ERR_SUCCESS)
					placed += 1U;
			}
		}
	}
	return (FT_ERR_SUCCESS);
}

int32_t VillagerSimulation::update(World &world, WorldEntityStore &entities,
	double camera_x, double camera_y, double camera_z, double delta_seconds,
	std::vector<VillagerEvent> *events_out) noexcept
{
	std::vector<WorldEntitySnapshot> nearby;
	double dt = delta_seconds;
	bool talk_now = false;

	if (!std::isfinite(camera_x) || !std::isfinite(camera_y)
		|| !std::isfinite(camera_z) || !std::isfinite(delta_seconds))
		return (FT_ERR_INVALID_ARGUMENT);
	if (events_out != nullptr)
		events_out->clear();
	if (dt <= 0.0)
		return (FT_ERR_SUCCESS);
	if (dt > 0.25)
		dt = 0.25;
	clock_seconds_ += dt;
	populate_timer_ += dt;
	talk_timer_ += dt;
	if (populate_timer_ >= POPULATE_INTERVAL_SECONDS)
	{
		populate_timer_ = 0.0;
		const int32_t populate_result = populate(world, entities, camera_x,
			camera_z);

		if (populate_result != FT_ERR_SUCCESS)
			return (populate_result);
	}
	if (talk_timer_ >= TALK_INTERVAL_SECONDS)
	{
		talk_timer_ = 0.0;
		talk_now = true;
	}
	{
		const int32_t result = entities.query_radius(camera_x, camera_y,
			camera_z, SIMULATION_RADIUS + 200.0, 256U, nearby);

		if (result == FT_ERR_FULL)
			return (FT_ERR_SUCCESS);
		if (result != FT_ERR_SUCCESS)
			return (result);
	}
	for (WorldEntitySnapshot &snapshot : nearby)
	{
		EntityState &state = snapshot.state;
		const double offset_x = camera_x - state.position_x;
		const double offset_z = camera_z - state.position_z;
		const double distance = std::hypot(offset_x, offset_z);
		const uint64_t now = to_millis(clock_seconds_);
		VillageSite home = {false, 0, 0, 0U};
		bool walking;
		uint64_t revision_after = 0U;

		if (!is_villager(state.type) || state.health <= 0
			|| state.action_state == static_cast<uint32_t>(
				EntityState::ActionState::DEAD)
			|| distance > SIMULATION_RADIUS
			|| !chunk_ready(world, WorldCoordinates::floor_divide(
					static_cast<int32_t>(std::floor(state.position_x)),
					GAME_VOXEL_CHUNK_WIDTH),
				WorldCoordinates::floor_divide(static_cast<int32_t>(
					std::floor(state.position_z)), GAME_VOXEL_CHUNK_DEPTH)))
			continue ;
		walking = state.action_state == static_cast<uint32_t>(
			EntityState::ActionState::WALKING);
		if (now >= state.tick)
		{
			if (walking)
			{
				state.action_state = static_cast<uint32_t>(
					EntityState::ActionState::IDLE);
				state.tick = now + 1500U + next_random(4500U);
			}
			else
			{
				double heading = next_unit() * 6.283185307179586;

				/* Beyond the leash, head home instead. */
				if (VillageGenerator::nearest_site(village_seed_,
						state.position_x, state.position_z, &home))
				{
					const double home_x = static_cast<double>(
						home.center_chunk_x * GAME_VOXEL_CHUNK_WIDTH + 8)
						- state.position_x;
					const double home_z = static_cast<double>(
						home.center_chunk_z * GAME_VOXEL_CHUNK_DEPTH + 8)
						- state.position_z;

					if (std::hypot(home_x, home_z) > LEASH)
						heading = std::atan2(home_x, home_z)
							+ (next_unit() - 0.5) * 0.8;
				}
				state.orientation_yaw = heading;
				state.action_state = static_cast<uint32_t>(
					EntityState::ActionState::WALKING);
				state.tick = now + 1500U + next_random(3000U);
			}
			walking = state.action_state == static_cast<uint32_t>(
				EntityState::ActionState::WALKING);
		}
		state.velocity_x = 0.0;
		state.velocity_z = 0.0;
		if (walking)
		{
			const double step = WALK_SPEED * dt;
			const double next_x = state.position_x
				+ std::sin(state.orientation_yaw) * step;
			const double next_z = state.position_z
				+ std::cos(state.orientation_yaw) * step;
			static const double LEVELS[4] = {0.0, 1.0, -1.0, -2.0};
			bool moved = false;

			for (double level : LEVELS)
			{
				const double next_y = std::floor(state.position_y + 0.0001)
					+ level;

				if (can_stand_at(world, next_x, next_y, next_z))
				{
					state.position_x = next_x;
					state.position_y = next_y;
					state.position_z = next_z;
					state.velocity_x = std::sin(state.orientation_yaw)
						* WALK_SPEED;
					state.velocity_z = std::cos(state.orientation_yaw)
						* WALK_SPEED;
					moved = true;
					break ;
				}
			}
			if (!moved)
			{
				/* Blocked: stop and think again soon. */
				state.action_state = static_cast<uint32_t>(
					EntityState::ActionState::IDLE);
				state.tick = now + 600U + next_random(1200U);
			}
		}
		else if (distance <= FACE_PLAYER_RANGE && distance > 0.01)
			state.orientation_yaw = std::atan2(offset_x, offset_z);
		if (entities.update(state.id, snapshot.revision, state,
				&revision_after) != FT_ERR_SUCCESS)
			continue ;
		if (talk_now && events_out != nullptr && distance <= TALK_RANGE
			&& next_random(12U) == 0U)
			events_out->push_back({state.id, state.position_x,
				state.position_y + 1.4, state.position_z});
	}
	return (FT_ERR_SUCCESS);
}
