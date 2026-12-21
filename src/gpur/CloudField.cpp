#include "CloudField.hpp"
#include <cmath>

namespace
{
	static uint64_t mix(uint64_t value) noexcept
	{
		value += 0x9E3779B97F4A7C15ULL;
		value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
		value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
		return (value ^ (value >> 31));
	}

	static double lattice(uint64_t seed, int32_t x, int32_t z) noexcept
	{
		const uint64_t hash = mix(seed ^ mix(static_cast<uint64_t>(
						static_cast<uint32_t>(x)) << 32
					| static_cast<uint64_t>(static_cast<uint32_t>(z))));

		return (static_cast<double>(hash >> 11) / 9007199254740992.0);
	}

	static double smooth(double t) noexcept
	{
		return (t * t * (3.0 - 2.0 * t));
	}

	static double value_noise(uint64_t seed, double x, double z) noexcept
	{
		const double fx = std::floor(x);
		const double fz = std::floor(z);
		const int32_t ix = static_cast<int32_t>(fx);
		const int32_t iz = static_cast<int32_t>(fz);
		const double tx = smooth(x - fx);
		const double tz = smooth(z - fz);
		const double a = lattice(seed, ix, iz);
		const double b = lattice(seed, ix + 1, iz);
		const double c = lattice(seed, ix, iz + 1);
		const double d = lattice(seed, ix + 1, iz + 1);

		return ((a + (b - a) * tx) * (1.0 - tz) + (c + (d - c) * tx) * tz);
	}

	struct Colour
	{
		float r;
		float g;
		float b;
	};

	static void emit_quad(std::vector<CloudVertex> &out, const double corners[4][3],
		Colour colour)
	{
		static const int order[6] = {0, 1, 2, 0, 2, 3};

		for (int index = 0; index < 6; ++index)
		{
			CloudVertex vertex;
			const double *corner = corners[order[index]];

			vertex.position[0] = static_cast<float>(corner[0]);
			vertex.position[1] = static_cast<float>(corner[1]);
			vertex.position[2] = static_cast<float>(corner[2]);
			vertex.color[0] = colour.r;
			vertex.color[1] = colour.g;
			vertex.color[2] = colour.b;
			out.push_back(vertex);
		}
	}
}

bool CloudField::covered(uint64_t seed, int32_t cell_x, int32_t cell_z) noexcept
{
	const double x = static_cast<double>(cell_x);
	const double z = static_cast<double>(cell_z);
	/* Broad banks of cloud broken up by a finer octave. */
	const double density = value_noise(seed, x / 5.0, z / 5.0) * 0.65
		+ value_noise(seed + 1U, x / 2.5 + 31.7, z / 2.5 - 17.3) * 0.35;

	return (density > 0.56);
}

double CloudField::drift(double time_seconds) noexcept
{
	return (time_seconds * DRIFT_SPEED);
}

void CloudField::build(std::vector<CloudVertex> &out, uint64_t seed,
	int32_t anchor_cell_x, int32_t anchor_cell_z)
{
	const double size = static_cast<double>(CELL_SIZE);
	const double top = THICKNESS;
	const Colour top_colour = {1.0f, 1.0f, 1.0f};
	const Colour east_west = {0.86f, 0.88f, 0.92f};
	const Colour north_south = {0.9f, 0.92f, 0.95f};
	const Colour bottom_colour = {0.72f, 0.75f, 0.82f};

	out.clear();
	for (int32_t dz = -BUILD_RADIUS_CELLS; dz <= BUILD_RADIUS_CELLS; ++dz)
	{
		for (int32_t dx = -BUILD_RADIUS_CELLS; dx <= BUILD_RADIUS_CELLS; ++dx)
		{
			const int32_t cell_x = anchor_cell_x + dx;
			const int32_t cell_z = anchor_cell_z + dz;
			const double x0 = static_cast<double>(dx) * size;
			const double x1 = x0 + size;
			const double z0 = static_cast<double>(dz) * size;
			const double z1 = z0 + size;

			if (!covered(seed, cell_x, cell_z))
				continue ;
			{
				const double quad[4][3] = {{x0, top, z0}, {x0, top, z1},
					{x1, top, z1}, {x1, top, z0}};

				emit_quad(out, quad, top_colour);
			}
			{
				const double quad[4][3] = {{x0, 0.0, z0}, {x1, 0.0, z0},
					{x1, 0.0, z1}, {x0, 0.0, z1}};

				emit_quad(out, quad, bottom_colour);
			}
			if (!covered(seed, cell_x - 1, cell_z))
			{
				const double quad[4][3] = {{x0, 0.0, z0}, {x0, 0.0, z1},
					{x0, top, z1}, {x0, top, z0}};

				emit_quad(out, quad, east_west);
			}
			if (!covered(seed, cell_x + 1, cell_z))
			{
				const double quad[4][3] = {{x1, 0.0, z1}, {x1, 0.0, z0},
					{x1, top, z0}, {x1, top, z1}};

				emit_quad(out, quad, east_west);
			}
			if (!covered(seed, cell_x, cell_z - 1))
			{
				const double quad[4][3] = {{x1, 0.0, z0}, {x0, 0.0, z0},
					{x0, top, z0}, {x1, top, z0}};

				emit_quad(out, quad, north_south);
			}
			if (!covered(seed, cell_x, cell_z + 1))
			{
				const double quad[4][3] = {{x0, 0.0, z1}, {x1, 0.0, z1},
					{x1, top, z1}, {x0, top, z1}};

				emit_quad(out, quad, north_south);
			}
		}
	}
}
