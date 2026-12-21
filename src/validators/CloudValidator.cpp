#include "../../src/validators/CloudValidator.hpp"
#include "../../src/gpur/CloudField.hpp"
#include <cmath>
#include <cstdio>
#include <vector>

CloudValidator::CloudValidator()
{
}

CloudValidator::CloudValidator(const CloudValidator &other) : IValidator(other)
{
	*this = other;
}

CloudValidator::~CloudValidator()
{
}

CloudValidator &CloudValidator::operator=(const CloudValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	const uint64_t SEED = 0x1234567ULL;

	static int fail(const char *message)
	{
		std::fprintf(stderr, "clouds: %s\n", message);
		return (1);
	}

	static std::size_t expected_faces(int32_t anchor_x, int32_t anchor_z)
	{
		const int32_t radius = CloudField::BUILD_RADIUS_CELLS;
		std::size_t faces = 0;

		for (int32_t dz = -radius; dz <= radius; ++dz)
			for (int32_t dx = -radius; dx <= radius; ++dx)
			{
				const int32_t x = anchor_x + dx;
				const int32_t z = anchor_z + dz;

				if (!CloudField::covered(SEED, x, z))
					continue ;
				faces += 2;
				faces += CloudField::covered(SEED, x - 1, z) ? 0U : 1U;
				faces += CloudField::covered(SEED, x + 1, z) ? 0U : 1U;
				faces += CloudField::covered(SEED, x, z - 1) ? 0U : 1U;
				faces += CloudField::covered(SEED, x, z + 1) ? 0U : 1U;
			}
		return (faces);
	}
}

int CloudValidator::validate() const
{
	std::vector<CloudVertex> first;
	std::vector<CloudVertex> second;
	std::size_t covered_cells = 0;
	const int32_t span = 300;
	const double window = static_cast<double>(CloudField::BUILD_RADIUS_CELLS + 1)
		* static_cast<double>(CloudField::CELL_SIZE);

	/* Coverage: a real mix of cloud and open sky, not a blanket or nothing. */
	for (int32_t z = -span; z < span; ++z)
		for (int32_t x = -span; x < span; ++x)
			covered_cells += CloudField::covered(SEED, x, z) ? 1U : 0U;
	{
		const double ratio = static_cast<double>(covered_cells)
			/ static_cast<double>(4 * span * span);

		if (ratio < 0.25 || ratio > 0.55)
		{
			std::fprintf(stderr, "clouds: coverage %.3f outside 0.25..0.55\n", ratio);
			return (1);
		}
	}
	/* Gaps: every 14x14 block of cells must contain open sky somewhere. */
	for (int32_t z = -span; z < span; z += 14)
		for (int32_t x = -span; x < span; x += 14)
		{
			bool open = false;

			for (int32_t dz = 0; dz < 14 && !open; ++dz)
				for (int32_t dx = 0; dx < 14 && !open; ++dx)
					open = !CloudField::covered(SEED, x + dx, z + dz);
			if (!open)
				return (fail("a 14x14 patch of cells is completely overcast"));
		}
	{
		std::size_t differing = 0;

		for (int32_t x = 0; x < 200; ++x)
		{
			if (CloudField::covered(SEED, x, 7) != CloudField::covered(SEED, x, 7))
				return (fail("coverage is not deterministic"));
			if (CloudField::covered(SEED, x, 7)
				!= CloudField::covered(SEED + 99U, x, 7))
				++differing;
		}
		if (differing < 10U)
			return (fail("clouds do not depend on the seed"));
	}
	/* Wind: constant speed along +X, starting at rest. */
	if (std::fabs(CloudField::drift(0.0)) > 1e-9
		|| std::fabs(CloudField::drift(10.0) - 10.0 * CloudField::DRIFT_SPEED) > 1e-9
		|| CloudField::drift(20.0) <= CloudField::drift(10.0))
		return (fail("drift is not constant"));
	/* Geometry: deterministic, exactly the visible faces, inside the window. */
	CloudField::build(first, SEED, 40, -25);
	CloudField::build(second, SEED, 40, -25);
	if (first.empty())
		return (fail("no geometry was built"));
	if (first.size() != second.size())
		return (fail("geometry is not deterministic"));
	for (std::size_t index = 0; index < first.size(); ++index)
		for (int axis = 0; axis < 3; ++axis)
			if (std::fabs(first[index].position[axis] - second[index].position[axis]) > 1e-6f)
				return (fail("geometry is not deterministic"));
	if (first.size() != expected_faces(40, -25) * 6U)
	{
		std::fprintf(stderr, "clouds: %zu vertices, expected %zu\n", first.size(),
			expected_faces(40, -25) * 6U);
		return (1);
	}
	for (std::size_t index = 0; index < first.size(); ++index)
	{
		const CloudVertex &vertex = first[index];

		if (std::fabs(vertex.position[0]) > window
			|| std::fabs(vertex.position[2]) > window
			|| vertex.position[1] < -1e-4f
			|| vertex.position[1] > static_cast<float>(CloudField::THICKNESS) + 1e-4f)
			return (fail("vertex outside the build window or slab"));
		for (int channel = 0; channel < 3; ++channel)
			if (vertex.color[channel] < 0.0f || vertex.color[channel] > 1.0f)
				return (fail("vertex colour out of range"));
	}
	/* Geometry in cloud space is anchor independent: shifting the anchor by
	 * one cell shifts positions by exactly one cell for the shared cells. */
	{
		std::vector<CloudVertex> shifted;
		std::size_t matches = 0;

		CloudField::build(shifted, SEED, 41, -25);
		if (shifted.size() < first.size() / 2U)
			return (fail("shifted anchor lost its geometry"));
		for (std::size_t index = 0; index < first.size() && index < 600U; ++index)
		{
			const float target_x = first[index].position[0]
				- static_cast<float>(CloudField::CELL_SIZE);

			for (std::size_t other = 0; other < shifted.size(); ++other)
				if (std::fabs(shifted[other].position[0] - target_x) < 1e-4f
					&& std::fabs(shifted[other].position[1] - first[index].position[1]) < 1e-4f
					&& std::fabs(shifted[other].position[2] - first[index].position[2]) < 1e-4f)
				{
					++matches;
					break ;
				}
		}
		if (matches < 400U)
			return (fail("geometry is not stable when the anchor moves"));
	}
	std::printf("clouds: ok coverage, gaps, drift, visible faces only, stable anchor\n");
	return (0);
}
