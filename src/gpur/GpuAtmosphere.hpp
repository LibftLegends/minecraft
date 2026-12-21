#ifndef GPU_ATMOSPHERE_HPP
# define GPU_ATMOSPHERE_HPP

/*
 * The sky as a function of the time of day: where the sun is, how bright the
 * day is, the zenith and horizon colours, and the fog colour that makes the
 * distant terrain melt into the horizon. Pure maths so it can be validated
 * without a GL context.
 *
 * The day fraction runs 0..1: 0 is sunrise (sun in the east, +X), 0.25 is
 * noon, 0.5 is sunset and 0.75 is midnight.
 */
struct AtmosphereState
{
	float day_fraction;
	float sun_direction[3];
	/* 0 at night, 1 in full day. */
	float daylight;
	/* 1 when the sun is at the horizon (sunrise and sunset glow), else 0. */
	float twilight;
	float zenith_color[3];
	float horizon_color[3];
	float fog_color[3];
	/* How many levels of sky light the night removes (0 in daytime). */
	int sky_darkening;
};

class GpuAtmosphere
{
  public:
	/* One full day lasts this many real seconds. */
	static constexpr double DAY_LENGTH_SECONDS = 1200.0;
	static constexpr int NIGHT_SKY_DARKENING = 11;

	/* Fraction of the day for `seconds` since the world was shown. The world
	 * starts in the morning. FT_VOX_DAY_FRACTION in the environment pins it. */
	static double day_fraction_at(double seconds);
	static AtmosphereState state_at(double day_fraction);
};

#endif
