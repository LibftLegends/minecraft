#ifndef LAVA_BURN_HPP
# define LAVA_BURN_HPP

# include <cstdint>

/* Standing in lava hurts: the first touch burns at once, then every half
 * second while the player stays in it; leaving lava starts the count again. */
class LavaBurn
{
  public:
	static constexpr double INTERVAL_SECONDS = 0.5;
	static constexpr int32_t DAMAGE = 4;

	LavaBurn();
	LavaBurn(const LavaBurn &other);
	~LavaBurn();
	LavaBurn &operator=(const LavaBurn &other);

	void reset();
	/* Returns the damage to deal this frame (0 most of the time). */
	int32_t update(double delta_seconds, bool in_lava);

  private:
	double _timer;
	bool _was_in_lava;
};

#endif
