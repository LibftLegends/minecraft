#ifndef WORLD_PROJECTILE_SIMULATION_HPP
# define WORLD_PROJECTILE_SIMULATION_HPP

# include "WorldEntityStore.hpp"
# include "WorldSpawnerStore.hpp"
# include "WorldItemStore.hpp"
# include "../app/GameSessionSnapshotWriter.hpp"
# include "../inventory/MinecraftItemCatalog.hpp"
# include "../world/World.hpp"
# include <cstdint>
# include <vector>

/* The player as an arrow can hit them: feet position and whether they are
 * alive. Arrows fired by monsters only ever hurt this target. */
struct WorldProjectileTarget
{
	double feet_x;
	double feet_y;
	double feet_z;
	bool alive;
};

/* What an arrow did during a step, for sounds and damage. */
struct WorldProjectileEvent
{
	enum Kind
	{
		HIT_MOB = 0,
		HIT_BLOCK,
		HIT_PLAYER,
		EXPIRED
	};
	Kind kind;
	double x;
	double y;
	double z;
	/* The kind of the mob that was hit (an EntityState::Kind value). */
	uint32_t target_type;
	bool lethal;
	int32_t damage;
	/* The skeleton that fired the arrow (monster arrows only), else 0. */
	uint32_t shooter_entity_id;
};

class WorldProjectileSimulation
{
  public:
	/* Monster arrows carry this in the owner field, with the shooter's entity
	 * id in the low 32 bits. */
	static const uint64_t HOSTILE_OWNER_BASE = 0xFFFF000000000000ULL;
	static const double PLAYER_HALF_WIDTH;
	static const double PLAYER_HEIGHT;
	static bool is_hostile_owner(uint64_t owner_actor_id) noexcept;
	static uint64_t hostile_owner_for(uint32_t shooter_entity_id) noexcept;
	static uint32_t shooter_of(uint64_t owner_actor_id) noexcept;
	/* The way an arrow with this velocity points, for drawing. */
	static void orientation_for(double velocity_x, double velocity_y,
		double velocity_z, double *yaw_out, double *pitch_out) noexcept;

	static const uint32_t MAXIMUM_ACTIVE_PROJECTILES = 1024U;
	static const uint64_t MAXIMUM_AGE_TICKS = 120U;
	static int32_t tick(World &world, WorldEntityStore &entities,
		WorldSpawnerStore &spawners, WorldItemStore &items,
		MinecraftItemCatalog &catalog,
		uint64_t server_tick, const GameSessionSnapshotWriter *snapshot_writer,
		bool *state_changed_out, const WorldProjectileTarget *player = nullptr,
		std::vector<WorldProjectileEvent> *events_out = nullptr) noexcept;
};

#endif
