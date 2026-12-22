#ifndef FIRST_PERSON_ARM_HPP
# define FIRST_PERSON_ARM_HPP

# include "EntityModel.hpp"
# include <vector>

/*
 * The player's own arm, held in the lower right of the view. It swings when
 * the player attacks or digs and bobs a little while walking. The pose is
 * advanced by the game each frame; the geometry is built in the camera's own
 * axes and handed over in camera-relative world space, so it is drawn like
 * every other model and validated without a window.
 */
struct ArmPose
{
	bool visible;
	/* 0 at rest, rising to 1 and falling back to 0 across one swing. */
	float swing;
	/* Radians of the walking bob, and how strong it is (0 standing still). */
	float bob_phase;
	float bob_amount;
	/* A bow is held up in front of the view; `bow_draw` (0 to 1) is how far
	 * the string is pulled back, with an arrow on it while it is more than 0. */
	bool bow_held;
	float bow_draw;
};

class FirstPersonArm
{
  public:
	static constexpr double SWING_SECONDS = 0.32;

	FirstPersonArm();
	FirstPersonArm(const FirstPersonArm &other);
	~FirstPersonArm();
	FirstPersonArm &operator=(const FirstPersonArm &other);

	void reset();
	/* Starts a swing; ignored while one is still running. */
	void trigger_swing();
	/* `horizontal_speed` in blocks per second; the bob only runs on the
	 * ground. */
	void update(double delta_seconds, double horizontal_speed, bool on_ground);
	bool swinging() const;
	ArmPose pose() const;

	/* Appends the arm's triangles. right, up and forward are the camera's
	 * axes in world space; the result is relative to the camera. */
	static void build(std::vector<EntityModelVertex> &out, const ArmPose &pose,
		const float right[3], const float up[3], const float forward[3],
		float brightness);

  private:
	double _swing_time;
	bool _swinging;
	double _bob_phase;
	double _bob_amount;
};

#endif
