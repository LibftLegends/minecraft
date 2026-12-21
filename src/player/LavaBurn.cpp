#include "LavaBurn.hpp"

LavaBurn::LavaBurn() : _timer(0.0), _was_in_lava(false)
{
}

LavaBurn::LavaBurn(const LavaBurn &other) : _timer(0.0), _was_in_lava(false)
{
	*this = other;
}

LavaBurn::~LavaBurn()
{
}

LavaBurn &LavaBurn::operator=(const LavaBurn &other)
{
	if (this != &other)
	{
		_timer = other._timer;
		_was_in_lava = other._was_in_lava;
	}
	return (*this);
}

void LavaBurn::reset()
{
	_timer = 0.0;
	_was_in_lava = false;
}

int32_t LavaBurn::update(double delta_seconds, bool in_lava)
{
	if (!in_lava)
	{
		_timer = 0.0;
		_was_in_lava = false;
		return (0);
	}
	if (!_was_in_lava)
	{
		_was_in_lava = true;
		_timer = 0.0;
		return (DAMAGE);
	}
	_timer += delta_seconds;
	if (_timer >= INTERVAL_SECONDS)
	{
		_timer -= INTERVAL_SECONDS;
		return (DAMAGE);
	}
	return (0);
}
