#include "GpuAtmosphere.hpp"
#include <cmath>
#include <cstdlib>

namespace
{
	static const double PI = 3.14159265358979323846;
	static const double START_FRACTION = 0.08;

	static float clamp01(double value)
	{
		if (value < 0.0)
			return (0.0f);
		if (value > 1.0)
			return (1.0f);
		return (static_cast<float>(value));
	}

	static float smoothstep(double edge0, double edge1, double value)
	{
		const double t = clamp01((value - edge0) / (edge1 - edge0));

		return (static_cast<float>(t * t * (3.0 - 2.0 * t)));
	}

	static void mix(float out[3], const float a[3], const float b[3], float amount)
	{
		for (int channel = 0; channel < 3; ++channel)
			out[channel] = a[channel] + (b[channel] - a[channel]) * amount;
	}
}

double GpuAtmosphere::day_fraction_at(double seconds)
{
	const char *pinned = std::getenv("FT_VOX_DAY_FRACTION");
	double fraction;

	if (pinned != nullptr && pinned[0] != '\0')
		fraction = std::atof(pinned);
	else
		fraction = START_FRACTION + seconds / DAY_LENGTH_SECONDS;
	fraction -= std::floor(fraction);
	return (fraction);
}

AtmosphereState GpuAtmosphere::state_at(double day_fraction)
{
	static const float day_zenith[3] = {0.22f, 0.46f, 0.88f};
	static const float day_horizon[3] = {0.66f, 0.82f, 0.97f};
	static const float night_zenith[3] = {0.006f, 0.010f, 0.035f};
	static const float night_horizon[3] = {0.030f, 0.040f, 0.090f};
	static const float glow[3] = {1.0f, 0.52f, 0.22f};
	AtmosphereState state;
	const double fraction = day_fraction - std::floor(day_fraction);
	const double angle = 2.0 * PI * fraction;
	/* The sun's path is tilted a little off the east-west line so it does
	 * not pass exactly overhead. */
	const double sun_x = std::cos(angle);
	const double sun_y = std::sin(angle);
	const double sun_z = 0.2;
	const double length = std::sqrt(sun_x * sun_x + sun_y * sun_y + sun_z * sun_z);
	float zenith[3];
	float horizon[3];

	state.day_fraction = static_cast<float>(fraction);
	state.sun_direction[0] = static_cast<float>(sun_x / length);
	state.sun_direction[1] = static_cast<float>(sun_y / length);
	state.sun_direction[2] = static_cast<float>(sun_z / length);
	state.daylight = smoothstep(-0.12, 0.28, state.sun_direction[1]);
	state.twilight = clamp01(1.0 - std::fabs(state.sun_direction[1]) / 0.28);
	mix(zenith, night_zenith, day_zenith, state.daylight);
	mix(horizon, night_horizon, day_horizon, state.daylight);
	/* Warm up the horizon while the sun is low. */
	mix(horizon, horizon, glow, state.twilight * 0.55f);
	mix(zenith, zenith, glow, state.twilight * 0.10f);
	for (int channel = 0; channel < 3; ++channel)
	{
		state.zenith_color[channel] = zenith[channel];
		state.horizon_color[channel] = horizon[channel];
		state.fog_color[channel] = horizon[channel];
	}
	state.sky_darkening = static_cast<int>(std::lround(
				static_cast<double>(NIGHT_SKY_DARKENING)
				* static_cast<double>(1.0f - state.daylight)));
	return (state);
}

FogParameters GpuAtmosphere::fog_for(const AtmosphereState &state,
	double render_distance)
{
	FogParameters fog;

	for (int channel = 0; channel < 3; ++channel)
		fog.color[channel] = state.fog_color[channel];
	/* Fully fogged a little before the last loaded chunk so the edge of the
	 * world never shows. */
	fog.end = static_cast<float>(render_distance * 0.96);
	fog.start = static_cast<float>(render_distance * 0.55);
	return (fog);
}

void GpuAtmosphere::cloud_tint(float out[3], const AtmosphereState &state)
{
	static const float night[3] = {0.10f, 0.12f, 0.20f};
	static const float day[3] = {1.0f, 1.0f, 1.0f};
	static const float dusk[3] = {1.0f, 0.62f, 0.45f};

	mix(out, night, day, state.daylight);
	mix(out, out, dusk, state.twilight * 0.6f * state.daylight);
}

float GpuAtmosphere::face_shade(const float normal[3], const AtmosphereState &state)
{
	const float sun = normal[0] * state.sun_direction[0]
		+ normal[1] * state.sun_direction[1] + normal[2] * state.sun_direction[2];
	const float sun_term = (sun > 0.0f ? sun : 0.0f) * state.daylight;
	const float moon_term = (sun < 0.0f ? -sun : 0.0f) * (1.0f - state.daylight);
	const float ambient = 0.58f + 0.12f * (normal[1] * 0.5f + 0.5f);
	const float shade = ambient * (0.5f + 0.5f * state.daylight)
		+ 0.38f * sun_term + 0.08f * moon_term;

	return (shade > 1.0f ? 1.0f : shade);
}

void GpuAtmosphere::face_normal(float out[3], int face)
{
	static const float normals[6][3] = {{-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f},
		{0.0f, -1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
		{0.0f, 0.0f, 1.0f}};
	const int index = (face >= 0 && face < 6) ? face : 3;

	for (int axis = 0; axis < 3; ++axis)
		out[axis] = normals[index][axis];
}

FogParameters GpuAtmosphere::underwater_fog(const AtmosphereState &state)
{
	FogParameters fog;
	const float brightness = 0.18f + 0.82f * state.daylight;

	fog.color[0] = 0.04f * brightness;
	fog.color[1] = 0.22f * brightness;
	fog.color[2] = 0.36f * brightness;
	fog.start = 0.0f;
	fog.end = 30.0f;
	return (fog);
}
