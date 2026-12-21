#include "../../src/validators/SkyValidator.hpp"
#include "../../src/camera/Camera.hpp"
#include "../../src/gpur/GpuAtmosphere.hpp"
#include "../../src/gpur/GpuMvpBuilder.hpp"
#include <cmath>
#include <cstdio>

SkyValidator::SkyValidator()
{
}

SkyValidator::SkyValidator(const SkyValidator &other) : IValidator(other)
{
	*this = other;
}

SkyValidator::~SkyValidator()
{
}

SkyValidator &SkyValidator::operator=(const SkyValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	static int fail(const char *message)
	{
		std::fprintf(stderr, "sky: %s\n", message);
		return (1);
	}

	static float dot3(const float a[3], const float b[3])
	{
		return (a[0] * b[0] + a[1] * b[1] + a[2] * b[2]);
	}

	static bool near(float a, float b, float tolerance)
	{
		return (std::fabs(a - b) <= tolerance);
	}

	static int check_colours(const AtmosphereState &state)
	{
		for (int channel = 0; channel < 3; ++channel)
		{
			if (state.zenith_color[channel] < 0.0f || state.zenith_color[channel] > 1.0f
				|| state.horizon_color[channel] < 0.0f
				|| state.horizon_color[channel] > 1.0f
				|| state.fog_color[channel] < 0.0f || state.fog_color[channel] > 1.0f)
				return (fail("colour out of range"));
		}
		return (0);
	}

	static int check_basis(double yaw, double pitch)
	{
		Camera camera;
		float right[3];
		float up[3];
		float forward[3];
		float tangents[2];

		camera.x = 0.0;
		camera.y = 0.0;
		camera.z = 0.0;
		camera.yaw = yaw;
		camera.pitch = pitch;
		GpuMvpBuilder::view_basis(right, up, forward, tangents, camera, 1920, 1080);
		if (!near(dot3(right, right), 1.0f, 1e-4f) || !near(dot3(up, up), 1.0f, 1e-4f)
			|| !near(dot3(forward, forward), 1.0f, 1e-4f)
			|| !near(dot3(right, up), 0.0f, 1e-4f)
			|| !near(dot3(right, forward), 0.0f, 1e-4f)
			|| !near(dot3(up, forward), 0.0f, 1e-4f))
			return (fail("camera basis is not orthonormal"));
		/* Forward matches the direction the camera looks (yaw about Y). */
		if (!near(forward[0], static_cast<float>(std::sin(yaw) * std::cos(pitch)), 1e-4f)
			|| !near(forward[1], static_cast<float>(std::sin(pitch)), 1e-4f)
			|| !near(forward[2], static_cast<float>(std::cos(yaw) * std::cos(pitch)), 1e-4f))
			return (fail("forward does not match yaw and pitch"));
		if (tangents[0] <= 0.0f || tangents[1] <= 0.0f)
			return (fail("view plane extent is not positive"));
		/* Wider than tall on a 16:9 window. */
		if (tangents[0] <= tangents[1])
			return (fail("horizontal extent should exceed the vertical one"));
		return (0);
	}
}

int SkyValidator::validate() const
{
	const AtmosphereState sunrise = GpuAtmosphere::state_at(0.0);
	const AtmosphereState noon = GpuAtmosphere::state_at(0.25);
	const AtmosphereState sunset = GpuAtmosphere::state_at(0.5);
	const AtmosphereState midnight = GpuAtmosphere::state_at(0.75);
	double previous_daylight = -1.0;

	if (noon.sun_direction[1] < 0.9f || midnight.sun_direction[1] > -0.9f)
		return (fail("sun is not high at noon and low at midnight"));
	if (sunrise.sun_direction[0] < 0.9f || sunset.sun_direction[0] > -0.9f)
		return (fail("sun does not rise in the east and set in the west"));
	if (noon.daylight < 0.99f || midnight.daylight > 0.01f)
		return (fail("daylight should be full at noon and zero at midnight"));
	if (noon.sky_darkening != 0 || midnight.sky_darkening != GpuAtmosphere::NIGHT_SKY_DARKENING)
		return (fail("sky darkening should be 0 at noon and maximal at midnight"));
	if (sunrise.twilight < 0.9f || sunset.twilight < 0.9f || noon.twilight > 0.01f
		|| midnight.twilight > 0.01f)
		return (fail("twilight should peak at sunrise and sunset only"));
	if (noon.horizon_color[2] <= midnight.horizon_color[2] * 3.0f)
		return (fail("night sky is not much darker than day"));
	/* The sunset horizon is warm: more red than blue. */
	if (sunset.horizon_color[0] <= sunset.horizon_color[2] * 0.9f)
		return (fail("sunset horizon is not warm"));
	for (int step = 0; step <= 400; ++step)
	{
		const double fraction = static_cast<double>(step) / 400.0;
		const AtmosphereState state = GpuAtmosphere::state_at(fraction);
		const float length = std::sqrt(dot3(state.sun_direction, state.sun_direction));

		if (!near(length, 1.0f, 1e-4f))
			return (fail("sun direction is not a unit vector"));
		if (check_colours(state) != 0)
			return (1);
		if (state.daylight < 0.0f || state.daylight > 1.0f || state.twilight < 0.0f
			|| state.twilight > 1.0f || state.sky_darkening < 0
			|| state.sky_darkening > GpuAtmosphere::NIGHT_SKY_DARKENING)
			return (fail("scalar out of range"));
		/* Daylight rises monotonically through the morning (0..0.25). */
		if (fraction <= 0.25)
		{
			if (state.daylight + 1e-6 < previous_daylight)
				return (fail("daylight does not rise through the morning"));
			previous_daylight = state.daylight;
		}
	}
	/* Periodic. */
	{
		const AtmosphereState a = GpuAtmosphere::state_at(0.1);
		const AtmosphereState b = GpuAtmosphere::state_at(1.1);

		if (!near(a.sun_direction[0], b.sun_direction[0], 1e-5f)
			|| !near(a.daylight, b.daylight, 1e-5f))
			return (fail("the day is not periodic"));
	}
	/* The clock starts in the morning and one day takes DAY_LENGTH_SECONDS. */
	{
		const double start = GpuAtmosphere::day_fraction_at(0.0);
		const double later = GpuAtmosphere::day_fraction_at(GpuAtmosphere::DAY_LENGTH_SECONDS * 0.25);
		double advance = later - start;

		if (advance < 0.0)
			advance += 1.0;
		if (std::fabs(advance - 0.25) > 1e-6)
			return (fail("the day does not advance at the configured rate"));
	}
	/* Fog hides the edge of the loaded world and matches the horizon. */
	{
		const FogParameters fog = GpuAtmosphere::fog_for(noon, 260.0);
		const FogParameters short_fog = GpuAtmosphere::fog_for(noon, 100.0);
		float day_tint[3];
		float night_tint[3];

		if (fog.start <= 0.0f || fog.start >= fog.end || fog.end >= 260.0f
			|| fog.end < 240.0f)
			return (fail("fog does not fully cover the last chunks"));
		if (short_fog.end >= 100.0f || short_fog.start >= short_fog.end)
			return (fail("fog does not follow the render distance"));
		for (int channel = 0; channel < 3; ++channel)
			if (!near(fog.color[channel], noon.horizon_color[channel], 1e-6f))
				return (fail("fog colour differs from the horizon"));
		GpuAtmosphere::cloud_tint(day_tint, noon);
		GpuAtmosphere::cloud_tint(night_tint, midnight);
		for (int channel = 0; channel < 3; ++channel)
			if (day_tint[channel] < 0.99f || night_tint[channel] > 0.3f)
				return (fail("clouds should be bright by day and dark at night"));
	}
	/* Directional shading follows the sun. */
	{
		float up[3];
		float down[3];
		float east[3];
		float west[3];

		GpuAtmosphere::face_normal(up, 3);
		GpuAtmosphere::face_normal(down, 2);
		GpuAtmosphere::face_normal(east, 1);
		GpuAtmosphere::face_normal(west, 0);
		if (GpuAtmosphere::face_shade(up, noon) <= GpuAtmosphere::face_shade(down, noon)
			|| GpuAtmosphere::face_shade(up, noon) < 0.95f)
			return (fail("a sunlit top face should be the brightest, a bottom face dim"));
		const AtmosphereState morning = GpuAtmosphere::state_at(0.04);
		const AtmosphereState evening = GpuAtmosphere::state_at(0.46);

		if (GpuAtmosphere::face_shade(east, morning) <= GpuAtmosphere::face_shade(west, morning) + 0.1f
			|| GpuAtmosphere::face_shade(west, evening) <= GpuAtmosphere::face_shade(east, evening) + 0.1f)
			return (fail("faces turned towards the sun should be lighter"));
		if (GpuAtmosphere::face_shade(up, midnight) >= GpuAtmosphere::face_shade(up, noon) * 0.7f)
			return (fail("night should be much darker than day"));
		for (int face = 0; face < 6; ++face)
		{
			float normal[3];

			GpuAtmosphere::face_normal(normal, face);
			for (int step = 0; step <= 100; ++step)
			{
				const float shade = GpuAtmosphere::face_shade(normal,
						GpuAtmosphere::state_at(static_cast<double>(step) / 100.0));

				if (shade < 0.2f || shade > 1.0f)
					return (fail("face shade out of range"));
			}
		}
	}
	/* Depth linearisation inverts the projection: a point at view distance z
	 * lands on a window depth that maps back to z. */
	{
		const float near_z = 0.08f;
		const float far_z = 324.0f;
		const float distances[6] = {0.1f, 1.0f, 8.0f, 60.0f, 200.0f, 320.0f};
		Camera camera;
		float mvp[16];

		camera.x = 0.0;
		camera.y = 0.0;
		camera.z = 0.0;
		camera.yaw = 0.0;
		camera.pitch = 0.0;
		GpuMvpBuilder::build(mvp, camera, 1920, 1080, near_z, far_z);
		for (int index = 0; index < 6; ++index)
		{
			/* A point straight ahead (+Z is forward). */
			const float clip_z = mvp[10] * distances[index] + mvp[14];
			const float clip_w = mvp[11] * distances[index];
			const float depth = (clip_z / clip_w) * 0.5f + 0.5f;
			const float restored = GpuMvpBuilder::linearize_depth(depth, near_z, far_z);

			if (depth < 0.0f || depth > 1.0f
				|| std::fabs(restored - distances[index]) > distances[index] * 0.01f)
			{
				std::fprintf(stderr, "sky: depth %.3f restored as %.3f (expected %.3f)\n",
					static_cast<double>(depth), static_cast<double>(restored),
					static_cast<double>(distances[index]));
				return (1);
			}
		}
	}
	/* Under water the view is short, blue-green and follows the daylight. */
	{
		const FogParameters day_water = GpuAtmosphere::underwater_fog(noon);
		const FogParameters night_water = GpuAtmosphere::underwater_fog(midnight);
		const FogParameters air = GpuAtmosphere::fog_for(noon, 260.0);

		if (day_water.end > air.start || day_water.start >= day_water.end)
			return (fail("underwater visibility should be far shorter than in air"));
		if (day_water.color[2] <= day_water.color[0] * 3.0f
			|| day_water.color[1] <= day_water.color[0])
			return (fail("underwater fog should be blue-green"));
		if (night_water.color[2] >= day_water.color[2] * 0.4f)
			return (fail("underwater fog should darken at night"));
	}
	if (check_basis(0.0, 0.0) != 0 || check_basis(1.3, 0.4) != 0
		|| check_basis(-2.0, -0.7) != 0 || check_basis(3.0, 1.2) != 0)
		return (1);
	std::printf("sky: ok sun path, day and night, twilight, periodic day, fog, face shading, depth linearisation, underwater fog, camera basis\n");
	return (0);
}
