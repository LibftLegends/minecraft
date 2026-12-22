#include "SpatialAudio.hpp"
#include <algorithm>
#include <cmath>

SpatialResult SpatialAudio::compute(const ListenerState &listener,
	double source_x, double source_y, double source_z)
{
	return (compute(listener, source_x, source_y, source_z, REFERENCE_DISTANCE,
			MAXIMUM_DISTANCE));
}

SpatialResult SpatialAudio::compute(const ListenerState &listener,
	double source_x, double source_y, double source_z, float reference_distance,
	float maximum_distance)
{
	SpatialResult result;
	const double dx = source_x - listener.x;
	const double dy = source_y - listener.y;
	const double dz = source_z - listener.z;
	const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
	const double horizontal = std::sqrt(dx * dx + dz * dz);
	double falloff;
	double lateral;
	double centre_blend;

	result.distance = static_cast<float>(distance);
	if (distance <= static_cast<double>(reference_distance))
		falloff = 1.0;
	else if (distance >= static_cast<double>(maximum_distance))
		falloff = 0.0;
	else
		falloff = 1.0 - (distance - static_cast<double>(reference_distance))
			/ static_cast<double>(maximum_distance - reference_distance);
	/* Squared: a steeper, more natural fade than linear. */
	result.gain = static_cast<float>(falloff * falloff);
	/* Right-hand axis of the listener on the ground plane. */
	lateral = 0.0;
	if (horizontal > 1e-6)
		lateral = (dx * std::cos(listener.yaw) - dz * std::sin(listener.yaw))
			/ horizontal;
	/* Very close sources (your own feet) stay centred. */
	centre_blend = horizontal / 1.5;
	if (centre_blend > 1.0)
		centre_blend = 1.0;
	result.pan = static_cast<float>(lateral * centre_blend);
	/* Ahead or behind, from the same direction. */
	result.front = 1.0f;
	if (horizontal > 1e-6)
		result.front = static_cast<float>((dx * std::sin(listener.yaw)
			+ dz * std::cos(listener.yaw)) / horizontal);
	if (centre_blend < 1.0)
		result.front = static_cast<float>(result.front * centre_blend
			+ (1.0 - centre_blend));
	/* Air absorbs the highs: clear up close, duller toward the edge of
	 * hearing; the back of the head and the ears' own shape dull what comes
	 * from behind a little more. */
	{
		const double span = static_cast<double>(maximum_distance
			- reference_distance);
		double far_dark = 0.0;
		double rear_dark = 0.0;

		if (span > 0.0 && distance > static_cast<double>(reference_distance) * 3.0)
			far_dark = std::min(1.0, (distance
				- static_cast<double>(reference_distance) * 3.0) / span) * 0.6;
		if (result.front < 0.0f)
			rear_dark = -static_cast<double>(result.front) * 0.2;
		result.darkness = static_cast<float>(std::min(1.0, far_dark + rear_dark));
		/* Sounds behind you are a little quieter too. */
		if (result.front < 0.0f)
			result.gain *= 1.0f + 0.15f * result.front;
	}
	{
		const float delay = interaural_delay(static_cast<float>(lateral
			* centre_blend));

		/* A source on the right reaches the left ear later. */
		result.delay_left = delay > 0.0f ? delay : 0.0f;
		result.delay_right = delay < 0.0f ? -delay : 0.0f;
	}
	return (result);
}

SpatialResult SpatialAudio::compute_occluded(const ListenerState &listener,
	double source_x, double source_y, double source_z, float occlusion)
{
	SpatialResult result = compute(listener, source_x, source_y, source_z);
	const float blocked = occlusion < 0.0f ? 0.0f
		: (occlusion > 1.0f ? 1.0f : occlusion);

	result.gain *= 1.0f - 0.55f * blocked;
	result.darkness = std::min(1.0f, result.darkness + 0.65f * blocked);
	return (result);
}

float SpatialAudio::cutoff_for_darkness(float darkness)
{
	const float clamped = darkness < 0.0f ? 0.0f
		: (darkness > 1.0f ? 1.0f : darkness);

	return (18000.0f * std::pow(700.0f / 18000.0f, clamped));
}

float SpatialAudio::interaural_delay(float lateral)
{
	/* Woodworth: a head of radius 8.75 cm, sound at 343 m/s. The angle is
	 * measured from straight ahead toward the side. */
	static const double HEAD_RADIUS = 0.0875;
	static const double SPEED_OF_SOUND = 343.0;
	const double clamped = lateral < -1.0f ? -1.0
		: (lateral > 1.0f ? 1.0 : static_cast<double>(lateral));
	const double angle = std::asin(std::fabs(clamped));
	const double delay = HEAD_RADIUS / SPEED_OF_SOUND * (angle + std::sin(angle));

	return (static_cast<float>(clamped < 0.0 ? -delay : delay));
}

void SpatialAudio::stereo_gains(float pan, float *left, float *right)
{
	const double clamped = pan < -1.0f ? -1.0 : (pan > 1.0f ? 1.0 : static_cast<double>(pan));
	const double angle = (clamped + 1.0) * 0.7853981633974483;

	*left = static_cast<float>(std::cos(angle) * 1.4142135623730951);
	*right = static_cast<float>(std::sin(angle) * 1.4142135623730951);
}
