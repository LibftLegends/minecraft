#include "SpatialAudio.hpp"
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
	return (result);
}

void SpatialAudio::stereo_gains(float pan, float *left, float *right)
{
	const double clamped = pan < -1.0f ? -1.0 : (pan > 1.0f ? 1.0 : static_cast<double>(pan));
	const double angle = (clamped + 1.0) * 0.7853981633974483;

	*left = static_cast<float>(std::cos(angle) * 1.4142135623730951);
	*right = static_cast<float>(std::sin(angle) * 1.4142135623730951);
}
