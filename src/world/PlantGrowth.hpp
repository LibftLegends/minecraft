#ifndef PLANT_GROWTH_HPP
# define PLANT_GROWTH_HPP

# include "FluidSimulation.hpp"
# include <cstdint>
# include <set>
# include <vector>

class World;

/*
 * Plants grow with time.
 *
 *   - A sapling on dirt or grass, in enough light and with room above it,
 *     grows into the tree its species makes, built by the same code as the
 *     world's own trees, so every sapling grows a different tree.
 *   - A sapling with no soil under it withers away.
 *   - Grass spreads to nearby bare dirt that has light, and grass with a solid
 *     block put on top of it turns back to dirt.
 *
 * (Wheat and reeds mature in GameSession::advance_nearby_crop_growth.)
 *
 * The rules see the world through PlantWorld, so they are tested on a
 * synthetic grid as well as the real world.
 */
class PlantWorld : public FluidWorld
{
  public:
	/* Light (0 to 15) at a cell; false when it is not available. */
	virtual bool light_at(int32_t x, int32_t y, int32_t z, uint8_t *level) const = 0;
	/* The height of the highest solid block in a column, or -1. */
	virtual int32_t surface_at(int32_t x, int32_t z) const = 0;
};

class PlantGrowth
{
  public:
	struct Tuning
	{
		/* On average, how long a sapling takes to become a tree. */
		double sapling_seconds;
		/* Random spots per second near the player that may spread grass. */
		int32_t grass_samples_per_second;
		uint8_t minimum_light;
		int32_t radius;
	};

	PlantGrowth();
	PlantGrowth(const PlantGrowth &other);
	~PlantGrowth();
	PlantGrowth &operator=(const PlantGrowth &other);

	static Tuning default_tuning();
	void set_tuning(const Tuning &tuning);
	void reset();
	/* A cell changed: sapling bookkeeping and grass buried under it. */
	void note_change(int32_t x, int32_t y, int32_t z);
	/* Starts tracking a sapling at once (also done when the cell changes). */
	void track(int32_t x, int32_t y, int32_t z);
	std::size_t tracked() const;
	/* One second of growth around (centre_x, centre_z): the rules run on the
	 * tracked saplings and the queued changes. `second` varies the dice. */
	void step(PlantWorld &world, int32_t centre_x, int32_t centre_z,
		uint64_t second);
	/* Game loop: keeps time and wakes saplings in newly loaded chunks. */
	void update(World &world, double camera_x, double camera_z,
		double delta_seconds);
	static void block_changed(void *user_data, int32_t x, int32_t y, int32_t z);
	void attach(World &world);
	void detach(World &world);

	uint64_t trees_grown() const;
	uint64_t saplings_withered() const;
	uint64_t grass_spread() const;

  private:
	struct Position
	{
		int32_t x;
		int32_t y;
		int32_t z;

		bool operator<(const Position &other) const
		{
			if (x != other.x)
				return (x < other.x);
			if (y != other.y)
				return (y < other.y);
			return (z < other.z);
		}
	};

	Tuning _tuning;
	std::set<Position> _saplings;
	std::vector<Position> _changed;
	std::set<std::pair<int32_t, int32_t> > _scanned_chunks;
	double _clock;
	uint64_t _second;
	uint64_t _trees_grown;
	uint64_t _saplings_withered;
	uint64_t _grass_spread;

	void process_changes(PlantWorld &world, std::vector<FluidChange> &changes);
	bool grow(PlantWorld &world, const Position &position, uint32_t sapling,
		uint64_t seed, std::vector<FluidChange> &changes) const;
	void scan_chunks(World &world, double camera_x, double camera_z);
};

#endif
