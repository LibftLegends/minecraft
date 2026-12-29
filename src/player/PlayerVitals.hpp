#ifndef PLAYER_VITALS_HPP
# define PLAYER_VITALS_HPP

# include <cstdint>

/* Minecraft's survival rules for the player's health, without hunger:
 *  - falling more than 3 blocks costs 1 point (half a heart) per extra
 *    block; landing in water, climbing or flying cancels the fall;
 *  - 15 seconds of air under water, then 2 points every second;
 *  - 1 point back every 4 seconds while hurt.
 * It only counts; the caller applies the damage and healing. */
class PlayerVitals
{
  public:
	static constexpr double SAFE_FALL_BLOCKS = 3.0;
	static constexpr double AIR_SECONDS = 15.0;
	/* Air comes back five times faster than it runs out. */
	static constexpr double AIR_REFILL_RATE = 5.0;
	static constexpr double DROWN_INTERVAL = 1.0;
	static constexpr int32_t DROWN_DAMAGE = 2;
	static constexpr double REGEN_INTERVAL = 4.0;
	/* Minecraft shows air as 10 bubbles. */
	static constexpr int32_t AIR_BUBBLES = 10;

	struct Input
	{
		double delta_seconds;
		/* Height of the player's feet. */
		double feet_y;
		bool on_ground;
		bool flying;
		bool feet_in_water;
		bool eyes_in_water;
		bool on_ladder;
		int32_t hit_points;
		int32_t max_hit_points;
	};

	struct Result
	{
		int32_t damage;
		int32_t healing;
	};

	PlayerVitals();

	Result update(const Input &input);
	/* After respawning or teleporting: no fall in progress, full air. */
	void reset();
	/* Air left, from 0 to AIR_BUBBLES; AIR_BUBBLES while breathing. */
	int32_t air_bubbles() const;
	double air_seconds() const;

  private:
	bool _falling;
	double _fall_start_y;
	double _air;
	double _drown_timer;
	double _regen_timer;
};

#endif
