#include "../../src/movement/SprintTracker.hpp"

SprintTracker::SprintTracker() : _clock(0.0), _last_press(0.0),
	_has_press(false), _sprinting(false)
{
}

SprintTracker::SprintTracker(const SprintTracker &other) : _clock(0.0),
	_last_press(0.0), _has_press(false), _sprinting(false)
{
	*this = other;
}

SprintTracker::~SprintTracker()
{
}

SprintTracker &SprintTracker::operator=(const SprintTracker &other)
{
	if (this != &other)
	{
		_clock = other._clock;
		_last_press = other._last_press;
		_has_press = other._has_press;
		_sprinting = other._sprinting;
	}
	return (*this);
}

void SprintTracker::reset()
{
	_clock = 0.0;
	_last_press = 0.0;
	_has_press = false;
	_sprinting = false;
}

bool SprintTracker::update(bool forward_pressed, bool forward_held,
	double delta_seconds)
{
	if (delta_seconds > 0.0)
		_clock += delta_seconds;
	if (forward_pressed)
	{
		if (_has_press && _clock - _last_press <= DOUBLE_TAP_WINDOW)
			_sprinting = true;
		_last_press = _clock;
		_has_press = true;
	}
	if (!forward_held)
		_sprinting = false;
	return (_sprinting);
}

bool SprintTracker::update(bool forward_pressed, bool forward_held,
	bool sprint_key_held, double delta_seconds)
{
	if (sprint_key_held && forward_held)
		_sprinting = true;
	return (this->update(forward_pressed, forward_held, delta_seconds));
}

bool SprintTracker::sprinting() const
{
	return (_sprinting);
}
