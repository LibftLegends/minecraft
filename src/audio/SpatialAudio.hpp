#ifndef SPATIAL_AUDIO_HPP
# define SPATIAL_AUDIO_HPP

/*
 * Where a sound sits relative to the listener: how loud it is (falling with
 * distance, silent beyond a maximum) and how far left or right it is heard.
 * Pure maths, so it is validated without a device.
 */
struct ListenerState
{
	double x;
	double y;
	double z;
	/* Same convention as the camera: forward is (sin yaw, cos yaw) on X/Z. */
	double yaw;
};

struct SpatialResult
{
	/* 0..1 distance attenuation. */
	float gain;
	/* -1 fully left, 0 centre, +1 fully right. */
	float pan;
	float distance;
};

class SpatialAudio
{
  public:
	/* Sounds are at full volume within this distance (blocks)... */
	static constexpr float REFERENCE_DISTANCE = 2.0f;
	/* ...fade out smoothly, and are silent from here on. */
	static constexpr float MAXIMUM_DISTANCE = 48.0f;

	static SpatialResult compute(const ListenerState &listener, double source_x,
		double source_y, double source_z);
	static SpatialResult compute(const ListenerState &listener, double source_x,
		double source_y, double source_z, float reference_distance,
		float maximum_distance);
	/* Equal-power left and right multipliers for a pan value; both are 1 at
	 * the centre so a centred sound keeps its level. */
	static void stereo_gains(float pan, float *left, float *right);
};

#endif
