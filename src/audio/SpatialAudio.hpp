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
	/* The cues of two ears, beyond pan and gain. `front` is +1 straight ahead
	 * and -1 straight behind. `darkness` (0 clear to 1 muffled) grows with
	 * distance (air takes the highs), behind the head, and through walls.
	 * `delay_left` and `delay_right` are how many seconds later each ear hears
	 * the sound: the far ear is late by up to 0.66 ms. */
	float front = 1.0f;
	float darkness = 0.0f;
	float delay_left = 0.0f;
	float delay_right = 0.0f;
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
	/* The same, with the sound partly blocked: `occlusion` 0 is a clear path
	 * and 1 is solid rock all the way, which makes it quieter and duller. */
	static SpatialResult compute_occluded(const ListenerState &listener,
		double source_x, double source_y, double source_z, float occlusion);
	/* The low-pass cutoff in hertz for a darkness: 18 kHz when clear,
	 * falling smoothly to 700 Hz when fully muffled. */
	static float cutoff_for_darkness(float darkness);
	/* How far (seconds) the far ear lags behind the near one for a pan, from
	 * the head's size: 0 in front, about 0.66 ms at the side. */
	static float interaural_delay(float lateral);
	/* Equal-power left and right multipliers for a pan value; both are 1 at
	 * the centre so a centred sound keeps its level. */
	static void stereo_gains(float pan, float *left, float *right);
};

#endif
