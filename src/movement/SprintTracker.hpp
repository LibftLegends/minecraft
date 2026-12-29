#ifndef SPRINT_TRACKER_HPP
# define SPRINT_TRACKER_HPP

/*
 * Sprinting by double-tapping forward, as in Minecraft: a second fresh press
 * of forward within DOUBLE_TAP_WINDOW seconds of the first starts a sprint,
 * and the sprint lasts until forward is released. Keeps its own clock so it
 * can be driven (and tested) with plain frame times.
 */
class SprintTracker
{
  public:
	static constexpr double DOUBLE_TAP_WINDOW = 0.35;

	SprintTracker();
	SprintTracker(const SprintTracker &other);
	~SprintTracker();
	SprintTracker &operator=(const SprintTracker &other);

	void reset();
	/* `forward_pressed` is true only on the frame forward goes down;
	 * `forward_held` is true while it stays down. Returns whether the player
	 * sprints this frame. */
	bool update(bool forward_pressed, bool forward_held, double delta_seconds);
	/* The sprint key (Control) starts a sprint while forward is held; like
	 * the double tap, it lasts until forward is released. */
	bool update(bool forward_pressed, bool forward_held, bool sprint_key_held,
		double delta_seconds);
	bool sprinting() const;

  private:
	double _clock;
	double _last_press;
	bool _has_press;
	bool _sprinting;
};

#endif
