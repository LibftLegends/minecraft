#ifndef CAMERA_HPP
# define CAMERA_HPP

# include "../../src/camera/CameraInput.hpp"
# include "../ft_vox.hpp"

class Camera
{
  public:
	/* Two sets of speeds, in blocks per second, chosen in the settings:
	 * the subject's (walk 1, sprint 2, fly 20 times walking), the default
	 * for evaluation, and Minecraft's ground speeds. */
	enum class SpeedMode
	{
		SUBJECT,
		MINECRAFT
	};
	static constexpr double SUBJECT_WALK_SPEED = 1.0;
	static constexpr double SUBJECT_SPRINT_MULTIPLIER = 2.0;
	static constexpr double SUBJECT_FLY_MULTIPLIER = 20.0;
	static constexpr double MINECRAFT_WALK_SPEED = 4.317;
	static constexpr double MINECRAFT_SPRINT_MULTIPLIER = 5.612
		/ MINECRAFT_WALK_SPEED;
	static constexpr double MINECRAFT_FLY_MULTIPLIER = 30.0
		/ MINECRAFT_WALK_SPEED;
	static void set_speed_mode(SpeedMode mode);
	static SpeedMode speed_mode();
	static double walk_speed();
	static double sprint_multiplier();
	static double fly_multiplier();

	double x;
	double y;
	double z;
	double yaw;
	double pitch;
	double speed;
	double vertical_velocity;
	bool on_ground;
	/* Fly mode: no gravity, and movement follows where the camera looks. */
	bool flying;
	/* The last horizontal move was stopped by a block. A swimmer pressing
	 * against a bank uses it to climb out of the water. */
	bool against_wall;

	Camera();
	Camera(const Camera &other);
	~Camera();
	Camera &operator=(const Camera &other);

	void initialize();
	void update_orientation(const CameraInput &input, double delta_seconds);
	void update(const CameraInput &input, double delta_seconds);
	static double max_pitch();

  private:
	static const double MOUSE_SENSITIVITY;
	static const double TURN_SPEED;
	static const double LOOK_SPEED;
	static const double PITCH_LIMIT;
	static const double INV_SQRT_2;

	static double clamp(double value, double minimum, double maximum);
	void apply_movement(const CameraInput &input, double delta_seconds);
};

#endif
