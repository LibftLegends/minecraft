#ifndef MOVEMENT_SOUNDS_HPP
# define MOVEMENT_SOUNDS_HPP

# include <cstdint>

/*
 * Decides when the player's movement makes noise: a footstep every stride
 * while walking, a thud on landing, a splash on entering or leaving water and
 * a stroke every second or so while swimming. Pure state machine; the caller
 * turns the events into sounds.
 */
enum class MovementSoundEvent : uint32_t
{
	FOOTSTEP,
	LANDING,
	SPLASH_ENTER,
	SPLASH_EXIT,
	SWIM_STROKE
};

struct MovementSample
{
	bool on_ground;
	bool in_water;
	bool flying;
	/* Horizontal distance covered since the last sample, in blocks. */
	double horizontal_distance;
	double delta_seconds;
	/* Blocks per second, negative while falling. */
	double vertical_velocity;
};

class MovementSounds
{
  public:
	/* Blocks walked per footstep. At the walking speed of 1 block/s that is
	 * a step every 0.9 s; sprinting at 2 blocks/s halves it. */
	static constexpr double STRIDE_LENGTH = 0.9;
	static constexpr double SWIM_STROKE_INTERVAL = 1.1;
	/* A fall faster than this (blocks/s) lands with a thud, not a step. */
	static constexpr double HARD_LANDING_SPEED = 5.0;
	static constexpr int32_t MAXIMUM_EVENTS = 3;

	MovementSounds();
	MovementSounds(const MovementSounds &other);
	~MovementSounds();
	MovementSounds &operator=(const MovementSounds &other);

	void reset();
	/* Fills `events` (room for MAXIMUM_EVENTS) and returns how many. */
	int32_t update(const MovementSample &sample, MovementSoundEvent *events);
	/* How hard the last landing was, in blocks per second. */
	double last_fall_speed() const;

  private:
	bool _initialised;
	bool _was_on_ground;
	bool _was_in_water;
	double _stride;
	double _swim_clock;
	double _fall_speed;
	double _last_fall_speed;
};

#endif
