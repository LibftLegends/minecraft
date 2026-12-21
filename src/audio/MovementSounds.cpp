#include "MovementSounds.hpp"
#include <cmath>

MovementSounds::MovementSounds() : _initialised(false), _was_on_ground(false),
	_was_in_water(false), _stride(0.0), _swim_clock(0.0), _fall_speed(0.0),
	_last_fall_speed(0.0)
{
}

MovementSounds::MovementSounds(const MovementSounds &other) : _initialised(false),
	_was_on_ground(false), _was_in_water(false), _stride(0.0), _swim_clock(0.0),
	_fall_speed(0.0), _last_fall_speed(0.0)
{
	*this = other;
}

MovementSounds::~MovementSounds()
{
}

MovementSounds &MovementSounds::operator=(const MovementSounds &other)
{
	if (this != &other)
	{
		_initialised = other._initialised;
		_was_on_ground = other._was_on_ground;
		_was_in_water = other._was_in_water;
		_stride = other._stride;
		_swim_clock = other._swim_clock;
		_fall_speed = other._fall_speed;
		_last_fall_speed = other._last_fall_speed;
	}
	return (*this);
}

void MovementSounds::reset()
{
	_initialised = false;
	_was_on_ground = false;
	_was_in_water = false;
	_stride = 0.0;
	_swim_clock = 0.0;
	_fall_speed = 0.0;
	_last_fall_speed = 0.0;
}

double MovementSounds::last_fall_speed() const
{
	return (_last_fall_speed);
}

int32_t MovementSounds::update(const MovementSample &sample, MovementSoundEvent *events)
{
	int32_t count = 0;
	const double speed = sample.delta_seconds > 0.0
		? sample.horizontal_distance / sample.delta_seconds : 0.0;

	if (!_initialised)
	{
		/* The first sample only records the starting state. */
		_initialised = true;
		_was_on_ground = sample.on_ground;
		_was_in_water = sample.in_water;
		return (0);
	}
	if (sample.flying)
	{
		_stride = 0.0;
		_swim_clock = 0.0;
		_fall_speed = 0.0;
		_was_on_ground = false;
		_was_in_water = false;
		return (0);
	}
	/* Entering and leaving the water. */
	if (sample.in_water && !_was_in_water)
	{
		events[count++] = MovementSoundEvent::SPLASH_ENTER;
		_swim_clock = 0.0;
	}
	else if (!sample.in_water && _was_in_water)
		events[count++] = MovementSoundEvent::SPLASH_EXIT;
	if (sample.in_water)
	{
		/* A stroke every interval while actually moving through the water. */
		if (speed > 0.1 || std::fabs(sample.vertical_velocity) > 0.15)
			_swim_clock += sample.delta_seconds;
		if (_swim_clock >= SWIM_STROKE_INTERVAL && count < MAXIMUM_EVENTS)
		{
			events[count++] = MovementSoundEvent::SWIM_STROKE;
			_swim_clock = 0.0;
		}
		_stride = 0.0;
		_fall_speed = 0.0;
	}
	else if (sample.on_ground)
	{
		if (!_was_on_ground)
		{
			/* Touching down: a thud after a long fall, otherwise a step. */
			_last_fall_speed = _fall_speed;
			if (count < MAXIMUM_EVENTS)
				events[count++] = (_fall_speed >= HARD_LANDING_SPEED)
					? MovementSoundEvent::LANDING : MovementSoundEvent::FOOTSTEP;
			_stride = 0.0;
		}
		else
		{
			_stride += sample.horizontal_distance;
			if (_stride >= STRIDE_LENGTH && count < MAXIMUM_EVENTS)
			{
				events[count++] = MovementSoundEvent::FOOTSTEP;
				_stride -= STRIDE_LENGTH;
				if (_stride > STRIDE_LENGTH)
					_stride = 0.0;
			}
		}
		_fall_speed = 0.0;
	}
	else
	{
		/* In the air: remember the fastest fall for the landing. */
		_stride = 0.0;
		if (-sample.vertical_velocity > _fall_speed)
			_fall_speed = -sample.vertical_velocity;
	}
	_was_on_ground = sample.on_ground;
	_was_in_water = sample.in_water;
	return (count);
}
