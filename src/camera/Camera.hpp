#ifndef CAMERA_HPP
# define CAMERA_HPP

# include "../../src/camera/CameraInput.hpp"
# include "../ft_vox.hpp"

class Camera
{
  public:
	/* Blocks per second. The subject asks for about one cube per second
	 * walking, twice that sprinting, and twenty times the walking speed in
	 * fly mode. */
	static constexpr double WALK_SPEED = 1.0;
	static constexpr double SPRINT_MULTIPLIER = 2.0;
	static constexpr double FLY_MULTIPLIER = 20.0;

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
