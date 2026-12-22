#include "BowDraw.hpp"
#include <algorithm>

BowDraw::BowDraw() : _seconds(0.0), _drawing(false), _was_holding(false)
{
}

BowDraw::BowDraw(const BowDraw &other) : _seconds(other._seconds),
	_drawing(other._drawing), _was_holding(other._was_holding)
{
}

BowDraw::~BowDraw()
{
}

BowDraw &BowDraw::operator=(const BowDraw &other)
{
	if (this != &other)
	{
		_seconds = other._seconds;
		_drawing = other._drawing;
		_was_holding = other._was_holding;
	}
	return (*this);
}

void BowDraw::reset()
{
	_seconds = 0.0;
	_drawing = false;
	_was_holding = false;
}

double BowDraw::fraction() const
{
	if (!_drawing)
		return (0.0);
	return (std::min(1.0, _seconds / FULL_DRAW_SECONDS));
}

bool BowDraw::drawing() const
{
	return (_drawing);
}

double BowDraw::power_for(double fraction)
{
	const double clamped = std::max(0.0, std::min(1.0, fraction));

	return ((clamped * clamped + clamped * 2.0) / 3.0);
}

BowDraw::Result BowDraw::update(double delta_seconds, bool holding,
	bool can_draw)
{
	Result result = {Event::NONE, 0.0};
	const bool pressed = holding && !_was_holding;

	_was_holding = holding;
	if (!_drawing)
	{
		if (pressed && can_draw)
		{
			_drawing = true;
			_seconds = 0.0;
			result.event = Event::DRAW_STARTED;
		}
		return (result);
	}
	if (!can_draw)
	{
		_drawing = false;
		_seconds = 0.0;
		result.event = Event::CANCELED;
		return (result);
	}
	if (delta_seconds > 0.0)
		_seconds += delta_seconds;
	if (!holding)
	{
		const double drawn = _seconds;

		_drawing = false;
		_seconds = 0.0;
		if (drawn < MINIMUM_DRAW_SECONDS)
		{
			result.event = Event::CANCELED;
			return (result);
		}
		result.event = Event::RELEASED;
		result.power = power_for(drawn / FULL_DRAW_SECONDS);
	}
	return (result);
}
