#ifndef BOW_DRAW_HPP
# define BOW_DRAW_HPP

/* Drawing a bow: press and hold to pull the string back, let go to loose the
 * arrow. A short pull is cancelled instead of shooting, a full pull is as hard
 * as the bow can shoot, and the arrow flies with the power of the pull. A new
 * pull needs the button to be released and pressed again. */
class BowDraw
{
  public:
	static constexpr double FULL_DRAW_SECONDS = 1.0;
	static constexpr double MINIMUM_DRAW_SECONDS = 0.15;

	enum class Event
	{
		NONE,
		/* The string started to move back. */
		DRAW_STARTED,
		/* The string was let go; `power` is how hard the arrow is shot. */
		RELEASED,
		/* A pull that was too short, or the bow or the arrows were lost. */
		CANCELED
	};

	struct Result
	{
		Event event;
		double power;
	};

	BowDraw();
	BowDraw(const BowDraw &other);
	~BowDraw();
	BowDraw &operator=(const BowDraw &other);

	void reset();
	/* `holding` is the button, `can_draw` is a bow in hand with an arrow to
	 * shoot. Call once a frame. */
	Result update(double delta_seconds, bool holding, bool can_draw);
	bool drawing() const;
	/* How far back the string is, 0 to 1. */
	double fraction() const;
	/* The power of an arrow after pulling this far (0 to 1): (f * f + 2 * f)
	 * / 3, so it starts gently and a half pull is a bit under half the power. */
	static double power_for(double fraction);

  private:
	double _seconds;
	bool _drawing;
	bool _was_holding;
};

#endif
