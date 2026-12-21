#include "FirstPersonArm.hpp"
#include <algorithm>
#include <cmath>

namespace
{
	struct Vector
	{
		double x;
		double y;
		double z;
	};

	static Vector rotate_about_x(Vector point, Vector pivot, double angle)
	{
		const double y = point.y - pivot.y;
		const double z = point.z - pivot.z;
		Vector result;

		result.x = point.x;
		result.y = pivot.y + y * std::cos(angle) - z * std::sin(angle);
		result.z = pivot.z + y * std::sin(angle) + z * std::cos(angle);
		return (result);
	}

	/* Adds one box (in view space: x right, y up, z forward) after turning it
	 * about the shoulder, then expresses it in the camera-relative world. */
	static void add_box(std::vector<EntityModelVertex> &out, Vector centre,
		Vector half, const float colour[3], Vector shoulder, double pitch, double yaw,
		Vector offset, const float right[3], const float up[3], const float forward[3],
		float brightness)
	{
		static const int faces[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 2, 6, 4},
			{1, 5, 7, 3}, {2, 3, 7, 6}, {0, 4, 5, 1}};
		static const float shade[6] = {0.7f, 0.8f, 0.65f, 0.65f, 1.0f, 0.5f};
		Vector corners[8];

		for (int index = 0; index < 8; ++index)
		{
			Vector corner = {centre.x + ((index & 1) ? half.x : -half.x),
				centre.y + ((index & 2) ? half.y : -half.y),
				centre.z + ((index & 4) ? half.z : -half.z)};

			corner = rotate_about_x(corner, shoulder, pitch);
			/* A little turn inwards about the vertical axis. */
			{
				const double x = corner.x - shoulder.x;
				const double z = corner.z - shoulder.z;

				corner.x = shoulder.x + x * std::cos(yaw) + z * std::sin(yaw);
				corner.z = shoulder.z - x * std::sin(yaw) + z * std::cos(yaw);
			}
			corner.x += offset.x;
			corner.y += offset.y;
			corner.z += offset.z;
			corners[index] = corner;
		}
		for (int face = 0; face < 6; ++face)
		{
			static const int order[6] = {0, 1, 2, 0, 2, 3};

			for (int vertex_index = 0; vertex_index < 6; ++vertex_index)
			{
				const Vector &corner = corners[faces[face][order[vertex_index]]];
				EntityModelVertex vertex;

				for (int axis = 0; axis < 3; ++axis)
				{
					vertex.position[axis] = static_cast<float>(right[axis] * corner.x
							+ up[axis] * corner.y + forward[axis] * corner.z);
					vertex.color[axis] = std::min(1.0f, colour[axis] * shade[face] * brightness);
				}
				out.push_back(vertex);
			}
		}
	}
}

FirstPersonArm::FirstPersonArm() : _swing_time(0.0), _swinging(false),
	_bob_phase(0.0), _bob_amount(0.0)
{
}

FirstPersonArm::FirstPersonArm(const FirstPersonArm &other) : _swing_time(0.0),
	_swinging(false), _bob_phase(0.0), _bob_amount(0.0)
{
	*this = other;
}

FirstPersonArm::~FirstPersonArm()
{
}

FirstPersonArm &FirstPersonArm::operator=(const FirstPersonArm &other)
{
	if (this != &other)
	{
		_swing_time = other._swing_time;
		_swinging = other._swinging;
		_bob_phase = other._bob_phase;
		_bob_amount = other._bob_amount;
	}
	return (*this);
}

void FirstPersonArm::reset()
{
	_swing_time = 0.0;
	_swinging = false;
	_bob_phase = 0.0;
	_bob_amount = 0.0;
}

void FirstPersonArm::trigger_swing()
{
	if (_swinging)
		return ;
	_swinging = true;
	_swing_time = 0.0;
}

void FirstPersonArm::update(double delta_seconds, double horizontal_speed, bool on_ground)
{
	double target;

	if (delta_seconds <= 0.0)
		return ;
	if (_swinging)
	{
		_swing_time += delta_seconds;
		if (_swing_time >= SWING_SECONDS)
		{
			_swinging = false;
			_swing_time = 0.0;
		}
	}
	/* The bob follows the stride (about one cycle per 1.8 blocks) and fades
	 * in and out with walking instead of switching. */
	target = on_ground ? std::min(1.0, horizontal_speed / 1.5) : 0.0;
	_bob_amount += (target - _bob_amount) * std::min(1.0, delta_seconds * 8.0);
	if (_bob_amount < 0.001)
		_bob_amount = 0.0;
	if (on_ground)
		_bob_phase += horizontal_speed * delta_seconds * 3.4906585;
}

bool FirstPersonArm::swinging() const
{
	return (_swinging);
}

ArmPose FirstPersonArm::pose() const
{
	ArmPose result;
	const double progress = _swinging ? _swing_time / SWING_SECONDS : 0.0;

	result.visible = true;
	/* Up and back down smoothly: a half sine. */
	result.swing = static_cast<float>(std::sin(progress * 3.141592653589793));
	result.bob_phase = static_cast<float>(_bob_phase);
	result.bob_amount = static_cast<float>(_bob_amount);
	return (result);
}

void FirstPersonArm::build(std::vector<EntityModelVertex> &out, const ArmPose &pose,
	const float right[3], const float up[3], const float forward[3], float brightness)
{
	static const float sleeve[3] = {0.12f, 0.52f, 0.68f};
	static const float skin[3] = {0.88f, 0.69f, 0.55f};
	/* The arm rises from below the bottom right corner, pointing forward and
	 * a little up and inwards. */
	const Vector shoulder = {0.45, -0.52, 0.05};
	const double swing = static_cast<double>(pose.swing);
	const double pitch = -0.38 - swing * 0.35;
	/* A swing thrusts the arm forward and across towards the middle. */
	const double yaw = -0.18 - swing * 0.5;
	Vector offset;

	if (!pose.visible)
		return ;
	offset.x = std::sin(static_cast<double>(pose.bob_phase) * 0.5) * 0.018
		* static_cast<double>(pose.bob_amount) - swing * 0.12;
	offset.y = -std::fabs(std::sin(static_cast<double>(pose.bob_phase))) * 0.03
		* static_cast<double>(pose.bob_amount);
	offset.z = swing * 0.25;
	/* The sleeve nearest the shoulder, and the hand at the end. */
	add_box(out, {0.45, -0.52, 0.35}, {0.085, 0.085, 0.30}, sleeve, shoulder, pitch,
		yaw, offset, right, up, forward, brightness);
	add_box(out, {0.45, -0.52, 0.80}, {0.075, 0.075, 0.15}, skin, shoulder, pitch,
		yaw, offset, right, up, forward, brightness);
}
