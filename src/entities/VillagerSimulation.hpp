#ifndef VILLAGER_SIMULATION_HPP
# define VILLAGER_SIMULATION_HPP

# include "WorldEntityStore.hpp"
# include "../world/VillageGenerator.hpp"
# include "../world/World.hpp"
# include <cstdint>
# include <set>
# include <vector>

/* Something a villager said, for the game to play as a sound. */
struct VillagerEvent
{
	uint32_t entity_id;
	double x;
	double y;
	double z;
};

/*
 * The people of the villages. When the player comes within reach of a village
 * whose land is all loaded, it is given its villagers (unless some already
 * live there, for instance from a saved game): a few of them, standing by
 * the doors and around the well. Each villager then wanders: it walks for a
 * few seconds in a heading, stops, and starts again, never going far from its
 * village, climbing a block up or down but never off a ledge or into water,
 * and turns to face the player when they come close. Timing uses the frame's
 * elapsed seconds and the state of each villager lives in its EntityState:
 * position is the feet, `orientation_yaw` the heading, `action_state` is IDLE
 * or WALKING, and `tick` is the millisecond on the simulation clock at which
 * it decides what to do next.
 */
class VillagerSimulation
{
  public:
	static constexpr uint32_t VILLAGERS_PER_VILLAGE = 5U;
	/* Villages this near the player (blocks) get their people. */
	static constexpr double POPULATE_DISTANCE = 120.0;
	/* Villagers farther than this from the player stand still. */
	static constexpr double SIMULATION_RADIUS = 72.0;
	/* How far from their village's centre they may wander. */
	static constexpr double LEASH = 26.0;
	static constexpr double WALK_SPEED = 1.1;
	static constexpr uint32_t TRADES = 4U;

	VillagerSimulation();
	VillagerSimulation(const VillagerSimulation &other);
	~VillagerSimulation();
	VillagerSimulation &operator=(const VillagerSimulation &other);

	void reset(uint64_t village_seed, uint64_t random_seed);
	int32_t update(World &world, WorldEntityStore &entities, double camera_x,
		double camera_y, double camera_z, double delta_seconds,
		std::vector<VillagerEvent> *events_out) noexcept;
	double clock_seconds() const noexcept;
	uint32_t populated_count() const noexcept;
	/* Whether the player can reach a villager standing here. */
	static bool is_villager(uint32_t type) noexcept;
	/* A villager's trade (0 farmer, 1 librarian, 2 blacksmith, 3 mason). */
	static uint32_t trade_of(uint32_t entity_id) noexcept;
	/* True if a villager could stand with its feet at this position. */
	static bool can_stand_at(const World &world, double x, double y,
		double z) noexcept;

  private:
	uint64_t village_seed_;
	uint64_t random_state_;
	double clock_seconds_;
	double populate_timer_;
	double talk_timer_;
	std::set<uint64_t> populated_;

	uint32_t next_random(uint32_t range) noexcept;
	double next_unit() noexcept;
	int32_t populate(World &world, WorldEntityStore &entities, double camera_x,
		double camera_z) noexcept;
};

#endif
