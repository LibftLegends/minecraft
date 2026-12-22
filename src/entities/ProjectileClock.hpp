#ifndef PROJECTILE_CLOCK_HPP
# define PROJECTILE_CLOCK_HPP

/* Arrows move in fixed steps (20 a second); this remembers when the last step
 * happened so the renderer can slide them along between steps and they look
 * smooth at any frame rate. */
class ProjectileClock
{
  public:
	static constexpr double STEP_SECONDS = 0.05;

	/* Call when the arrows have just been advanced one step. */
	static void mark_step() noexcept;
	/* How far into the next step it is now, 0 to 1. */
	static double progress() noexcept;
	/* The same, from explicit times (for tests). */
	static double progress_between(double step_time_seconds,
		double now_seconds) noexcept;

  private:
	ProjectileClock();
};

#endif
