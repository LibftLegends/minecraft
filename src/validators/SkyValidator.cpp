#include "../../src/validators/SkyValidator.hpp"
#include "../../src/camera/Camera.hpp"
#include "../../src/gpur/GpuAtmosphere.hpp"
#include "../../src/gpur/GpuMvpBuilder.hpp"
#include "../../src/gpur/GpuShadowMap.hpp"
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

	static bool nearly_equal(float a, float b, float tolerance)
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

	/* Projects a camera-relative point with a column-major matrix. */
	static void project(const float matrix[16], double x, double y, double z,
		double out[3])
	{
		for (int row = 0; row < 3; ++row)
			out[row] = matrix[0 * 4 + row] * x + matrix[1 * 4 + row] * y
				+ matrix[2 * 4 + row] * z + matrix[3 * 4 + row];
	}

	static int check_shadow_map()
	{
		const double resolution = static_cast<double>(GpuShadowMap::RESOLUTION);
		const double texel_ndc = 2.0 / resolution;
		const AtmosphereState suns[3] = {GpuAtmosphere::state_at(0.25),
			GpuAtmosphere::state_at(0.1), GpuAtmosphere::state_at(0.4)};

		for (int index = 0; index < 3; ++index)
		{
			const float *sun = suns[index].sun_direction;
			float matrix_a[16];
			float matrix_b[16];
			double result[3];
			double other[3];

			GpuShadowMap::build_matrix(matrix_a, 1234567.25, 80.5, -7654321.75, sun);
			/* The camera itself sits at the middle of the map. */
			project(matrix_a, 0.0, 0.0, 0.0, result);
			if (std::fabs(result[0]) > texel_ndc || std::fabs(result[1]) > texel_ndc
				|| std::fabs(result[2]) > 1e-6)
				return (fail("the shadow map is not centred on the camera"));
			/* Reusing a shadow map after walking or jumping must give a
			 * stationary point the same texel AND comparison depth. */
			double centre[3];
			GpuShadowMap::snapped_centre(centre, 1234567.25, 80.5, -7654321.75, sun);
			project(matrix_a, 3.0, -2.0, 6.0, result);
			for (int axis = 0; axis < 3; ++axis)
			{
				double shift[3] = {};
				shift[axis] = 4.25;
				GpuShadowMap::build_matrix_for_centre(matrix_b, 1234567.25 + shift[0],
					80.5 + shift[1], -7654321.75 + shift[2], sun, centre);
				project(matrix_b, 3.0 - shift[0], -2.0 - shift[1], 6.0 - shift[2], other);
				for (int component = 0; component < 3; ++component)
					if (std::fabs(result[component] - other[component]) > 1e-6)
						return (fail("cached shadow projection moves with the camera"));
			}
			/* Ground within 60 blocks is covered; 100 blocks sideways is not. */
			for (int step = 0; step < 16; ++step)
			{
				const double angle = static_cast<double>(step) * 0.3927;

				project(matrix_a, 60.0 * std::cos(angle), -1.5, 60.0 * std::sin(angle), result);
				if (std::fabs(result[0]) >= 1.0 || std::fabs(result[1]) >= 1.0
					|| std::fabs(result[2]) >= 1.0)
					return (fail("ground near the camera is outside the shadow map"));
			}
			/* The matrix rows hold the light's right axis divided by the
			 * extent, so this lands 1.3 extents to the side. */
			project(matrix_a, matrix_a[0] * GpuShadowMap::EXTENT * GpuShadowMap::EXTENT * 1.3,
				matrix_a[4] * GpuShadowMap::EXTENT * GpuShadowMap::EXTENT * 1.3,
				matrix_a[8] * GpuShadowMap::EXTENT * GpuShadowMap::EXTENT * 1.3, result);
			if (std::fabs(result[0]) <= 1.0)
				return (fail("a point beyond the map edge is inside it"));
			/* Depth grows away from the sun. */
			project(matrix_a, sun[0] * 40.0, sun[1] * 40.0, sun[2] * 40.0, result);
			project(matrix_a, -sun[0] * 40.0, -sun[1] * 40.0, -sun[2] * 40.0, other);
			if (result[2] >= other[2])
				return (fail("shadow depth should grow away from the sun"));
			/* No shimmering: a fixed world point keeps its place inside a
			 * texel while the camera moves, whatever the camera offset. */
			for (int shift = 1; shift <= 12; ++shift)
			{
				const double cam_x = 1234567.25 + static_cast<double>(shift) * 3.37;
				const double cam_z = -7654321.75 - static_cast<double>(shift) * 1.91;
				const double world[3] = {1234600.5, 71.25, -7654300.5};
				double a[3];
				double b[3];
				double frac_a;
				double frac_b;

				GpuShadowMap::build_matrix(matrix_a, 1234567.25, 80.5, -7654321.75, sun);
				GpuShadowMap::build_matrix(matrix_b, cam_x, 80.5, cam_z, sun);
				project(matrix_a, world[0] - 1234567.25, world[1] - 80.5, world[2] + 7654321.75, a);
				project(matrix_b, world[0] - cam_x, world[1] - 80.5, world[2] - cam_z, b);
				for (int axis = 0; axis < 2; ++axis)
				{
					frac_a = (a[axis] * 0.5 + 0.5) * resolution;
					frac_b = (b[axis] * 0.5 + 0.5) * resolution;
					frac_a -= std::floor(frac_a);
					frac_b -= std::floor(frac_b);
					double difference = std::fabs(frac_a - frac_b);

					if (difference > 0.5)
						difference = 1.0 - difference;
					if (difference > 0.05)
						return (fail("shadow edges shimmer as the camera moves"));
				}
			}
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
		if (!nearly_equal(dot3(right, right), 1.0f, 1e-4f) || !nearly_equal(dot3(up, up), 1.0f, 1e-4f)
			|| !nearly_equal(dot3(forward, forward), 1.0f, 1e-4f)
			|| !nearly_equal(dot3(right, up), 0.0f, 1e-4f)
			|| !nearly_equal(dot3(right, forward), 0.0f, 1e-4f)
			|| !nearly_equal(dot3(up, forward), 0.0f, 1e-4f))
			return (fail("camera basis is not orthonormal"));
		/* Forward matches the direction the camera looks (yaw about Y). */
		if (!nearly_equal(forward[0], static_cast<float>(std::sin(yaw) * std::cos(pitch)), 1e-4f)
			|| !nearly_equal(forward[1], static_cast<float>(std::sin(pitch)), 1e-4f)
			|| !nearly_equal(forward[2], static_cast<float>(std::cos(yaw) * std::cos(pitch)), 1e-4f))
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

		if (!nearly_equal(length, 1.0f, 1e-4f))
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

		if (!nearly_equal(a.sun_direction[0], b.sun_direction[0], 1e-5f)
			|| !nearly_equal(a.daylight, b.daylight, 1e-5f))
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
			if (!nearly_equal(fog.color[channel], noon.horizon_color[channel], 1e-6f))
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
	if (check_shadow_map() != 0)
		return (1);
	/* The SSAO shader rebuilds view positions from depth: projecting a view
	 * space point and unprojecting its depth must give the point back. */
	{
		const float near_z = 0.08f;
		const float far_z = 324.0f;
		const double points[5][3] = {{0.0, 0.0, 5.0}, {2.0, 1.0, 6.0},
			{-8.0, 3.0, 20.0}, {30.0, -12.0, 80.0}, {-100.0, 50.0, 250.0}};
		Camera camera;
		float mvp[16];
		float right[3];
		float up[3];
		float forward[3];
		float tangents[2];

		camera.x = 0.0;
		camera.y = 0.0;
		camera.z = 0.0;
		camera.yaw = 0.0;
		camera.pitch = 0.0;
		GpuMvpBuilder::build(mvp, camera, 1920, 1080, near_z, far_z);
		GpuMvpBuilder::view_basis(right, up, forward, tangents, camera, 1920, 1080);
		for (int index = 0; index < 5; ++index)
		{
			const double *point = points[index];
			const float clip_x = static_cast<float>(mvp[0] * point[0] + mvp[4] * point[1]
					+ mvp[8] * point[2] + mvp[12]);
			const float clip_y = static_cast<float>(mvp[1] * point[0] + mvp[5] * point[1]
					+ mvp[9] * point[2] + mvp[13]);
			const float clip_z = static_cast<float>(mvp[2] * point[0] + mvp[6] * point[1]
					+ mvp[10] * point[2] + mvp[14]);
			const float clip_w = static_cast<float>(mvp[3] * point[0] + mvp[7] * point[1]
					+ mvp[11] * point[2] + mvp[15]);
			float restored[3];

			GpuMvpBuilder::unproject(restored, clip_x / clip_w, clip_y / clip_w,
				(clip_z / clip_w) * 0.5f + 0.5f, near_z, far_z, tangents);
			for (int axis = 0; axis < 3; ++axis)
				if (std::fabs(static_cast<double>(restored[axis]) - point[axis])
					> std::fabs(point[2]) * 0.01 + 1e-3)
				{
					std::fprintf(stderr, "sky: unproject axis %d gave %.3f, expected %.3f\n",
						axis, static_cast<double>(restored[axis]), point[axis]);
					return (1);
				}
		}
	}
	if (check_basis(0.0, 0.0) != 0 || check_basis(1.3, 0.4) != 0
		|| check_basis(-2.0, -0.7) != 0 || check_basis(3.0, 1.2) != 0)
		return (1);
	std::printf("sky: ok sun path, day and night, twilight, periodic day, fog, face shading, depth linearisation, underwater fog, shadow map, depth unprojection, camera basis\n");
	return (0);
}
