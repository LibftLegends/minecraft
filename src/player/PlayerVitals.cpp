#include "PlayerVitals.hpp"
#include <algorithm>
#include <cmath>

PlayerVitals::PlayerVitals() : _falling(false), _fall_start_y(0.0),
	_air(AIR_SECONDS), _drown_timer(0.0), _regen_timer(0.0)
{
}

void PlayerVitals::reset()
{
	_falling = false;
	_fall_start_y = 0.0;
	_air = AIR_SECONDS;
	_drown_timer = 0.0;
	_regen_timer = 0.0;
}

int32_t PlayerVitals::air_bubbles() const
{
	return (static_cast<int32_t>(std::ceil(_air / AIR_SECONDS * AIR_BUBBLES)));
}

double PlayerVitals::air_seconds() const
{
	return (_air);
}

PlayerVitals::Result PlayerVitals::update(const Input &input)
{
	Result result = {0, 0};
	const double dt = std::max(0.0, input.delta_seconds);

	/* Falling: remember the highest point since the feet left the ground. */
	if (input.flying || input.feet_in_water || input.on_ladder)
		_falling = false;
	else if (!input.on_ground)
	{
		if (!_falling || input.feet_y > _fall_start_y)
			_fall_start_y = input.feet_y;
		_falling = true;
	}
	else
	{
		if (_falling)
		{
			const double fallen = _fall_start_y - input.feet_y;
			if (fallen > SAFE_FALL_BLOCKS)
				result.damage += static_cast<int32_t>(
					std::ceil(fallen - SAFE_FALL_BLOCKS - 1e-6));
		}
		_falling = false;
	}
	/* Breath. */
	if (input.eyes_in_water && !input.flying)
	{
		_air = std::max(0.0, _air - dt);
		if (_air <= 0.0)
		{
			_drown_timer += dt;
			while (_drown_timer >= DROWN_INTERVAL)
			{
				_drown_timer -= DROWN_INTERVAL;
				result.damage += DROWN_DAMAGE;
			}
		}
		else
			_drown_timer = 0.0;
	}
	else
	{
		_air = std::min(AIR_SECONDS, _air + dt * AIR_REFILL_RATE);
		_drown_timer = 0.0;
	}
	/* Slow healing while hurt and alive. */
	if (input.hit_points > 0 && input.hit_points < input.max_hit_points
		&& result.damage == 0)
	{
		_regen_timer += dt;
		while (_regen_timer >= REGEN_INTERVAL)
		{
			_regen_timer -= REGEN_INTERVAL;
			result.healing += 1;
		}
		result.healing = std::min(result.healing,
			input.max_hit_points - input.hit_points);
	}
	else
		_regen_timer = 0.0;
	return (result);
}
