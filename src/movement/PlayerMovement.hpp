#ifndef PLAYER_MOVEMENT_HPP
# define PLAYER_MOVEMENT_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif
# include "../../src/camera/CameraInput.hpp"
# include "../../src/physics/PlayerCollision.hpp"
# include "../ft_vox.hpp"

class PlayerMovement
{
  private:
	struct		CameraSnapshot
	{
		double	x;
		double	y;
		double	z;
	};

	struct		MovementDelta
	{
		double	x;
		double	z;
	};

	struct		LocalDirection
	{
		double	x;
		double	z;
	};

	static LocalDirection local_direction_from_input(const CameraInput &input);
	static MovementDelta camera_horizontal_delta(const Camera &camera,
		const CameraInput &input, double delta_seconds, double speed_scale,
		bool follow_pitch);
	static CameraSnapshot snapshot_camera(const Camera &camera);
	static void restore_camera(Camera *camera, const CameraSnapshot &snapshot);
	static bool move_axis_with_water_step(Camera *camera, const World &world,
		int axis, double delta);
	static bool player_in_water(const Camera &camera, const World &world);
	static bool player_on_ladder(const Camera &camera, const World &world);
	static void update_air_velocity(Camera *camera, const CameraInput &input,
		double delta_seconds);
	static void update_water_velocity(Camera *camera, const CameraInput &input,
		double delta_seconds, bool head_submerged);
	static void apply_vertical_motion(Camera *camera, const World &world,
		double delta_seconds, bool in_water);

  public:
	/* The player stands in water (feet or eye in a water block). */
	static bool in_water(const Camera &camera, const World &world);
	/* Swimming: horizontal speed is half the walking speed, a swimmer sinks
	 * slowly, climbs with jump, and dives or surfaces along the view. */
	static constexpr double SWIM_SPEED_SCALE = 0.5;
	static constexpr double SWIM_VERTICAL_SPEED = 1.2;
	static constexpr double SWIM_SINK_SPEED = 0.4;
	/* The eye is inside a water block: fully submerged, so the view steers. */
	static bool head_in_water(const Camera &camera, const World &world);
	/* Vertical speed the swimmer is heading for with this input. */
	static double swim_target_velocity(const Camera &camera,
		const CameraInput &input, bool head_submerged);
	/* Vertical speed while flying: the view's pitch applied to forward and
	 * back, plus a climb while jump is held. */
	static double fly_vertical_velocity(const Camera &camera,
		const CameraInput &input);
	/* Blocks per second the player covers with the given input: walking,
	 * sprinting or the fly-mode boost, scaled by `speed_scale` (0.5 in water). */
	static double effective_speed(const Camera &camera, const CameraInput &input,
		double speed_scale);

	PlayerMovement();
	PlayerMovement(const PlayerMovement &other);
	~PlayerMovement();
	PlayerMovement &operator=(const PlayerMovement &other);

	static void update_player_horizontal_motion(Camera *camera,
		const CameraInput &input, const World &world, double delta_seconds);
	static void update_player_vertical_motion(Camera *camera,
		const CameraInput &input, const World &world, double delta_seconds);
};

#endif
