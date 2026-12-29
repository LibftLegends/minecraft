#ifndef ENTITY_HIT_BOX_HPP
# define ENTITY_HIT_BOX_HPP

# include "../../src/entities/EntityState.hpp"
# include <algorithm>
# include <cmath>
# include <cstdint>

/* The box a creature is hit in, by arrows and by melee. `position` is the
 * middle of its feet; the box reaches `half_width` out on X and Z and
 * `height` up. */
struct EntityHitBox
{
	double half_width;
	double height;

	static EntityHitBox for_type(uint32_t type) noexcept
	{
		if (type == static_cast<uint32_t>(EntityState::Kind::SPIDER))
			return {0.55, 0.9};
		if (type == static_cast<uint32_t>(EntityState::Kind::CREEPER))
			return {0.35, 1.7};
		if (type == static_cast<uint32_t>(EntityState::Kind::SKELETON))
			return {0.35, 1.9};
		if (type == static_cast<uint32_t>(EntityState::Kind::CHICKEN))
			return {0.3, 0.7};
		if (type == static_cast<uint32_t>(EntityState::Kind::PIG)
			|| type == static_cast<uint32_t>(EntityState::Kind::SHEEP)
			|| type == static_cast<uint32_t>(EntityState::Kind::COW))
			return {0.5, 1.4};
		return {0.4, 1.8};
	}

	/* Distance along the unit ray from (ox, oy, oz) to where it enters the
	 * box of a creature standing at (x, y, z), or a negative number when
	 * the ray misses. A ray that starts inside the box hits at 0. */
	double ray_entry(double x, double y, double z, double ox, double oy,
		double oz, double dx, double dy, double dz) const noexcept
	{
		const double lower[3] = {x - half_width, y, z - half_width};
		const double upper[3] = {x + half_width, y + height, z + half_width};
		const double origin[3] = {ox, oy, oz};
		const double direction[3] = {dx, dy, dz};
		double near_t = 0.0;
		double far_t = 1.0e30;

		for (int axis = 0; axis < 3; ++axis)
		{
			if (std::fabs(direction[axis]) < 1.0e-12)
			{
				if (origin[axis] < lower[axis] || origin[axis] > upper[axis])
					return (-1.0);
				continue ;
			}
			double t0 = (lower[axis] - origin[axis]) / direction[axis];
			double t1 = (upper[axis] - origin[axis]) / direction[axis];
			if (t0 > t1)
				std::swap(t0, t1);
			near_t = std::max(near_t, t0);
			far_t = std::min(far_t, t1);
			if (near_t > far_t)
				return (-1.0);
		}
		return (near_t);
	}
};

#endif
