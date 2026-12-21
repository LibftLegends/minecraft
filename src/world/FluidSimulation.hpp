#ifndef FLUID_SIMULATION_HPP
# define FLUID_SIMULATION_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif
# include "../ft_vox.hpp"
# include <cstddef>
# include <cstdint>
# include <set>
# include <unordered_set>
# include <utility>
# include <vector>

class World;

/*
 * Flowing water and lava.
 *
 * Fluid is stored in the blocks themselves: a source block (water 8, lava 4)
 * and flowing blocks that carry their level (water 7 down to 1, lava 3 down
 * to 1). The rules run on the cells that may have changed (a change wakes
 * the cell and its six neighbours) and are applied in synchronous steps, so
 * the result never depends on the order cells are visited:
 *
 *   - a fluid falls into any open cell below it, filling it at full strength;
 *   - on a supported cell it spreads sideways, one level weaker per block;
 *   - a flowing cell with nothing feeding it dries up, a level at a time;
 *   - a cell between two water sources over solid ground becomes a source;
 *   - water reaching lava makes obsidian (lava source) or cobblestone.
 *
 * The rules talk to the world through FluidWorld, so they are tested on a
 * synthetic grid as well as on the real world.
 */
struct FluidChange
{
	int32_t x;
	int32_t y;
	int32_t z;
	uint32_t expected;
	uint32_t block;
};

class FluidWorld
{
  public:
	virtual ~FluidWorld()
	{
	}

	/* False when the cell is not available (its chunk is not loaded). */
	virtual bool block_at(int32_t x, int32_t y, int32_t z,
		uint32_t *block) const = 0;
	/* Applies changes whose `expected` blocks still match; returns how many
	 * were applied. */
	virtual std::size_t apply(const std::vector<FluidChange> &changes) = 0;
};

class FluidSimulation
{
  public:
	static constexpr std::size_t MAXIMUM_PENDING = 30000U;
	static constexpr std::size_t MAXIMUM_CELLS_PER_STEP = 768U;
	/* Seconds between water steps; lava moves every LAVA_STEP_RATIO steps. */
	static constexpr double WATER_STEP_SECONDS = 0.25;
	static constexpr int32_t LAVA_STEP_RATIO = 4;
	/* Only cells this close to the player (blocks, horizontally) are simulated. */
	static constexpr int32_t ACTIVE_RADIUS = 96;

	FluidSimulation();
	FluidSimulation(const FluidSimulation &other);
	~FluidSimulation();
	FluidSimulation &operator=(const FluidSimulation &other);

	void reset();
	/* The cell and its six neighbours may have changed. */
	void wake(int32_t x, int32_t y, int32_t z);
	std::size_t pending() const;
	/* One simultaneous step over the queued cells (at most
	 * MAXIMUM_CELLS_PER_STEP); lava moves only when `lava_turn`. Returns how
	 * many cells changed. */
	std::size_t step(FluidWorld &world, bool lava_turn);
	/* Runs steps until nothing is left to do (or `maximum_steps`); for tests
	 * and tools. Returns the number of steps taken. */
	std::size_t settle(FluidWorld &world, std::size_t maximum_steps);

	/* The game loop: keeps time, wakes fluid left over in newly loaded chunks
	 * and steps the simulation against the real world. */
	void update(World &world, double camera_x, double camera_z,
		double delta_seconds);
	/* Registered with World::set_block_change_observer. */
	static void block_changed(void *user_data, int32_t x, int32_t y, int32_t z);
	void attach(World &world);
	void detach(World &world);

	uint64_t cells_changed() const;
	uint64_t steps_taken() const;

  private:
	struct Position
	{
		int32_t x;
		int32_t y;
		int32_t z;

		bool operator==(const Position &other) const
		{
			return (x == other.x && y == other.y && z == other.z);
		}
	};
	struct PositionHash
	{
		std::size_t operator()(const Position &position) const
		{
			return (static_cast<std::size_t>(static_cast<uint32_t>(position.x)) * 73856093U
				^ static_cast<std::size_t>(static_cast<uint32_t>(position.y)) * 19349663U
				^ static_cast<std::size_t>(static_cast<uint32_t>(position.z)) * 83492791U);
		}
	};

	std::vector<Position> _queue;
	std::unordered_set<Position, PositionHash> _queued;
	std::set<std::pair<int32_t, int32_t> > _scanned_chunks;
	double _clock;
	int32_t _water_steps;
	uint64_t _cells_changed;
	uint64_t _steps_taken;
	bool _applying;

	void enqueue(const Position &position);
	void scan_chunks(World &world, double camera_x, double camera_z);
};

#endif
