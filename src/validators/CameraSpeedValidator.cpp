#include "../../src/validators/CameraSpeedValidator.hpp"

CameraSpeedValidator::CameraSpeedValidator()
{
}

CameraSpeedValidator::CameraSpeedValidator(const CameraSpeedValidator &other)
	: IValidator(other)
{
	*this = other;
}

CameraSpeedValidator::~CameraSpeedValidator()
{
}

CameraSpeedValidator &CameraSpeedValidator::operator=(const CameraSpeedValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	static int fail(const char *message)
	{
		std::fprintf(stderr, "camera-speed: %s\n", message);
		return (1);
	}

	/* Blocks covered walking forward for one second with the given input. */
	static double distance_in_one_second(const CameraInput &input)
	{
		Camera camera;
		double start_z;

		camera.initialize();
		start_z = camera.z;
		camera.update(input, 1.0);
		return (std::fabs(camera.z - start_z));
	}

	static int check_sprint_tracker()
	{
		SprintTracker tracker;
		const double step = 1.0 / 60.0;

		/* One tap and hold never sprints. */
		if (tracker.update(true, true, step) || tracker.update(false, true, 1.0))
			return (fail("a single press must not sprint"));
		tracker.update(false, false, step);
		/* A second press 0.2 s after the first starts the sprint... */
		tracker.reset();
		tracker.update(true, true, step);
		tracker.update(false, false, 0.1);
		tracker.update(false, false, 0.1);
		if (!tracker.update(true, true, step))
			return (fail("a quick double tap should sprint"));
		/* ...which lasts while forward stays down and ends on release. */
		if (!tracker.update(false, true, 2.0))
			return (fail("the sprint should last while forward is held"));
		if (tracker.update(false, false, step))
			return (fail("releasing forward should end the sprint"));
		/* A slow second press is just a new first press. */
		tracker.reset();
		tracker.update(true, true, step);
		tracker.update(false, false, 0.2);
		tracker.update(false, false, 0.3);
		if (tracker.update(true, true, step))
			return (fail("a slow second press must not sprint"));
		/* Taps count only as presses: holding does not retrigger. */
		tracker.reset();
		tracker.update(true, true, step);
		if (tracker.update(false, true, 0.1) || tracker.update(false, true, 0.1))
			return (fail("holding forward must not sprint"));
		return (0);
	}
}

namespace
{
	/* One speed mode: the camera and the player path agree with the
	 * expected walking, sprinting and flying speeds. */
	static int check_mode(Camera::SpeedMode mode, const char *name,
		double walk_expected, double sprint_expected, double fly_expected)
	{
		CameraInput input;
		double walk;
		double sprint;
		double fly;

		Camera::set_speed_mode(mode);
		input = InputReader::empty_camera_input();
		input.move_forward = true;
		walk = distance_in_one_second(input);
		input.sprint = true;
		sprint = distance_in_one_second(input);
		input.sprint = false;
		input.speed_boost = true;
		fly = distance_in_one_second(input);
		std::printf("camera-speed: %s walk=%.3f sprint=%.3f fly=%.3f blocks/s\n",
			name, walk, sprint, fly);
		if (std::fabs(walk - walk_expected) > 1e-6)
			return (fail("walking is at the wrong speed"));
		if (std::fabs(sprint - sprint_expected) > 1e-6)
			return (fail("sprinting is at the wrong speed"));
		if (std::fabs(fly - fly_expected) > 0.5)
			return (fail("flying is at the wrong speed"));
		/* Diagonal movement is not faster than straight movement. */
		input = InputReader::empty_camera_input();
		input.move_forward = true;
		input.move_right = true;
		if (distance_in_one_second(input) > walk + 0.05)
			return (fail("diagonal movement is faster than straight movement"));
		/* The real player path agrees with the camera, in water too. */
		Camera camera;
		CameraInput plain = InputReader::empty_camera_input();
		CameraInput running = InputReader::empty_camera_input();

		camera.initialize();
		running.sprint = true;
		if (std::fabs(PlayerMovement::effective_speed(camera, plain, 1.0) - walk) > 1e-6
			|| std::fabs(PlayerMovement::effective_speed(camera, running, 1.0) - sprint) > 1e-6
			|| std::fabs(PlayerMovement::effective_speed(camera, running, 0.5) - sprint * 0.5) > 1e-6)
			return (fail("the player movement speeds differ from the camera speeds"));
		return (0);
	}
}

int CameraSpeedValidator::validate() const
{
	const Camera::SpeedMode previous = Camera::speed_mode();
	/* The subject: about 1 block a second, 2 sprinting, 20 times faster
	 * flying. Minecraft: 4.317 walking, 5.612 sprinting, fast flight. */
	const int result = check_mode(Camera::SpeedMode::SUBJECT, "subject",
			1.0, 2.0, 20.0) != 0
		|| check_mode(Camera::SpeedMode::MINECRAFT, "minecraft",
			4.317, 5.612, 30.0) != 0;
	Camera::set_speed_mode(previous);
	if (result != 0)
		return (1);
	if (check_sprint_tracker() != 0)
		return (1);
	std::printf("camera-speed: ok subject and Minecraft speeds, sprint keys\n");
	return (0);
}
