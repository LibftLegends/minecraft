#ifndef HOSTILE_MOB_SIMULATION_HPP
# define HOSTILE_MOB_SIMULATION_HPP

# include "WorldAnimalSimulation.hpp"
# include "WorldEntityStore.hpp"
# include "../world/World.hpp"

/*
 * Hostile mobs: they spawn around the player, chase when the player comes
 * close, attack, and despawn when left far behind. Movement and timing use the
 * frame's elapsed seconds, so speed does not depend on the frame rate.
 *
 * Per-mob state lives in EntityState: position is the feet, velocity_y is the
 * vertical speed, action_state is IDLE/WALKING/ATTACKING, and `tick` holds a
 * millisecond timestamp on the simulation clock (the last attack for zombies,
 * skeletons and spiders; the fuse start for a creeper that is about to go off).
 * Attacks are reported as WorldHostileAttackEvent so the game session applies
 * armour and damage through the existing path.
 */
class HostileMobSimulation
{
  public:
	static const uint32_t MAXIMUM_NEARBY_HOSTILES = 12U;
	static const uint32_t MAXIMUM_SURFACE_HOSTILES = 4U;
	static constexpr double SPAWN_MINIMUM_DISTANCE = 20.0;
	static constexpr double SPAWN_MAXIMUM_DISTANCE = 38.0;
	static constexpr double DESPAWN_DISTANCE = 96.0;
	static constexpr double SIMULATION_RADIUS = 64.0;
	/* Vertical offset from a player's camera down to their feet. */
	static constexpr double PLAYER_EYE_HEIGHT = 1.5;

	HostileMobSimulation();
	HostileMobSimulation(const HostileMobSimulation &other);
	~HostileMobSimulation();
	HostileMobSimulation &operator=(const HostileMobSimulation &other);

	void reset(uint64_t seed);
	/* With `shots_out` given, skeletons shoot arrows from a distance (a shot
	 * event instead of an instant hit); without it they keep the old
	 * short-range hit. */
	int32_t update(World &world, WorldEntityStore &entities, double camera_x,
		double camera_y, double camera_z, double delta_seconds,
		bool allow_spawning,
		std::vector<WorldHostileAttackEvent> *attacks_out,
		std::vector<WorldHostileShot> *shots_out = nullptr) noexcept;
	double clock_seconds() const noexcept;
	uint32_t spawned_count() const noexcept;

	static bool intersect_body(const EntityState &state,
		const Camera &camera, double dx, double dy, double dz,
		double &distance) noexcept;
	static bool is_hostile_kind(uint32_t type) noexcept;
	/* True when a mob of this kind can stand with its feet at (x, y, z). */
	static bool can_stand_at(const World &world, uint32_t type, double x,
		double y, double z) noexcept;

  private:
	double clock_seconds_;
	double spawn_timer_;
	uint64_t random_state_;
	uint32_t spawned_count_;

	uint32_t next_random(uint32_t range) noexcept;
	double next_unit() noexcept;
	int32_t try_spawn(World &world, WorldEntityStore &entities, double player_x,
		double player_feet_y, double player_z, uint32_t nearby_hostiles,
		uint32_t surface_hostiles) noexcept;
};

#endif
