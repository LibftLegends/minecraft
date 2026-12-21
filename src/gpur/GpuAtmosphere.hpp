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

/* Distance fog: nothing is fogged before `start`, everything is the fog
 * colour from `end` on. */
struct FogParameters
{
	float color[3];
	float start;
	float end;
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
	/* Fog that fully hides the edge of a world drawn out to `render_distance`
	 * blocks. */
	static FogParameters fog_for(const AtmosphereState &state,
		double render_distance);
	/* Fog for a camera under water: a short, blue-green visibility range that
	 * follows the daylight above. */
	static FogParameters underwater_fog(const AtmosphereState &state);
	/* Multiplier for the clouds' colours: dim blue at night, warm at dusk. */
	static void cloud_tint(float out[3], const AtmosphereState &state);
	/* Directional shading of a block face with the given outward normal: soft
	 * ambient light that favours upward faces, the sun's direct light by day
	 * and a faint moonlight at night. Mirrors world.vert.glsl. */
	static float face_shade(const float normal[3], const AtmosphereState &state);
	/* Normal of a mesh face index: west, east, down, up, north, south. */
	static void face_normal(float out[3], int face);
};

#endif
