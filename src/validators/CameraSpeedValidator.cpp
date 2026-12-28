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

int CameraSpeedValidator::validate() const
{
	CameraInput input;
	double walk;
	double sprint;
	double fly;

	input = InputReader::empty_camera_input();
	input.move_forward = true;
	walk = distance_in_one_second(input);
	input.sprint = true;
	sprint = distance_in_one_second(input);
	input.sprint = false;
	input.speed_boost = true;
	fly = distance_in_one_second(input);
	std::printf("camera-speed: walk=%.3f sprint=%.3f fly=%.3f blocks/s\n", walk,
		sprint, fly);
	/* Check absolute speeds independently of the movement constants. */
	if (std::fabs(walk - 4.317) > 1e-9)
		return (fail("walking should cover 4.317 blocks per second"));
	if (std::fabs(sprint - 5.612) > 1e-9)
		return (fail("sprinting should cover 5.612 blocks per second"));
	if (std::fabs(fly - 30.0) > 0.5)
		return (fail("fly mode should be 30 blocks per second"));
	/* Diagonal movement is not faster than straight movement. */
	input = InputReader::empty_camera_input();
	input.move_forward = true;
	input.move_right = true;
	if (distance_in_one_second(input) > walk + 0.05)
		return (fail("diagonal movement is faster than straight movement"));
	/* The real player path agrees with the camera: sprint and water. */
	{
		Camera camera;
		CameraInput plain = InputReader::empty_camera_input();
		CameraInput running = InputReader::empty_camera_input();

		camera.initialize();
		running.sprint = true;
		if (std::fabs(PlayerMovement::effective_speed(camera, plain, 1.0) - walk) > 1e-9
			|| std::fabs(PlayerMovement::effective_speed(camera, running, 1.0) - sprint) > 1e-9
			|| std::fabs(PlayerMovement::effective_speed(camera, running, 0.5) - sprint * 0.5) > 1e-9)
			return (fail("the player movement speeds differ from the camera speeds"));
	}
	if (check_sprint_tracker() != 0)
		return (1);
	std::printf("camera-speed: ok walk, sprint, fly speed, double-tap sprint\n");
	return (0);
}
