#include "ProceduralTiles.hpp"
#include <algorithm>
#include <cmath>

namespace
{
	static const int32_t SIZE = 48;

	struct Rgb
	{
		int32_t r;
		int32_t g;
		int32_t b;
	};

	static uint32_t hash2(int32_t x, int32_t y, uint32_t salt)
	{
		uint32_t h = static_cast<uint32_t>(x) * 374761393U
			+ static_cast<uint32_t>(y) * 668265263U + salt * 2246822519U;

		h = (h ^ (h >> 13)) * 1274126177U;
		return (h ^ (h >> 16));
	}

	/* -1..1 */
	static double noise(int32_t x, int32_t y, uint32_t salt)
	{
		return (static_cast<double>(hash2(x, y, salt) & 0xFFFFU) / 32767.5 - 1.0);
	}

	/* Smooth value noise at a given cell size, -1..1. */
	static double smooth_noise(double x, double y, double cell, uint32_t salt)
	{
		const double fx = x / cell;
		const double fy = y / cell;
		const int32_t ix = static_cast<int32_t>(std::floor(fx));
		const int32_t iy = static_cast<int32_t>(std::floor(fy));
		const double tx = fx - static_cast<double>(ix);
		const double ty = fy - static_cast<double>(iy);
		const double sx = tx * tx * (3.0 - 2.0 * tx);
		const double sy = ty * ty * (3.0 - 2.0 * ty);
		const double a = noise(ix, iy, salt);
		const double b = noise(ix + 1, iy, salt);
		const double c = noise(ix, iy + 1, salt);
		const double d = noise(ix + 1, iy + 1, salt);

		return ((a + (b - a) * sx) * (1.0 - sy) + (c + (d - c) * sx) * sy);
	}

	static uint32_t pack(Rgb colour)
	{
		colour.r = std::max(0, std::min(255, colour.r));
		colour.g = std::max(0, std::min(255, colour.g));
		colour.b = std::max(0, std::min(255, colour.b));
		return ((static_cast<uint32_t>(colour.r) << 16U)
			| (static_cast<uint32_t>(colour.g) << 8U)
			| static_cast<uint32_t>(colour.b));
	}

	/* The atlas look: a base colour with fine grain and soft blotches. */
	static Rgb grain(Rgb base, int32_t x, int32_t y, uint32_t salt, double fine,
		double blotch)
	{
		const double amount = noise(x, y, salt) * fine
			+ smooth_noise(static_cast<double>(x), static_cast<double>(y), 6.0, salt + 7U) * blotch;

		return (Rgb{base.r + static_cast<int32_t>(amount), base.g + static_cast<int32_t>(amount),
			base.b + static_cast<int32_t>(amount)});
	}

	struct Canvas
	{
		uint32_t pixel[SIZE * SIZE];

		/* Transparent, but with a colour so mipmaps do not bleed black. */
		void clear(Rgb background)
		{
			for (int32_t index = 0; index < SIZE * SIZE; ++index)
				pixel[index] = pack(background) | ProceduralTiles::CUTOUT_FLAG;
		}

		void put(int32_t x, int32_t y, Rgb colour)
		{
			if (x >= 0 && x < SIZE && y >= 0 && y < SIZE)
				pixel[y * SIZE + x] = pack(colour);
		}

		void fill(Rgb colour)
		{
			for (int32_t index = 0; index < SIZE * SIZE; ++index)
				pixel[index] = pack(colour);
		}

		void disc(double cx, double cy, double radius, Rgb colour, uint32_t salt)
		{
			for (int32_t y = static_cast<int32_t>(cy - radius - 1.0);
				y <= static_cast<int32_t>(cy + radius + 1.0); ++y)
				for (int32_t x = static_cast<int32_t>(cx - radius - 1.0);
					x <= static_cast<int32_t>(cx + radius + 1.0); ++x)
					if (std::hypot(static_cast<double>(x) - cx, static_cast<double>(y) - cy) <= radius)
						put(x, y, grain(colour, x, y, salt, 14.0, 0.0));
		}

		void line(double x0, double y0, double x1, double y1, double width,
			Rgb colour, uint32_t salt)
		{
			const int32_t steps = static_cast<int32_t>(std::hypot(x1 - x0, y1 - y0) * 2.0) + 1;

			for (int32_t step = 0; step <= steps; ++step)
			{
				const double t = static_cast<double>(step) / static_cast<double>(steps);

				disc(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, width * 0.5, colour, salt);
			}
		}

		void rect(int32_t x0, int32_t y0, int32_t x1, int32_t y1, Rgb colour,
			uint32_t salt)
		{
			for (int32_t y = y0; y < y1; ++y)
				for (int32_t x = x0; x < x1; ++x)
					put(x, y, grain(colour, x, y, salt, 10.0, 0.0));
		}
	};

	/* Paints every pixel from a function of its position. */
	template <typename Function>
	static void paint(Canvas &canvas, Function function)
	{
		for (int32_t y = 0; y < SIZE; ++y)
			for (int32_t x = 0; x < SIZE; ++x)
				canvas.put(x, y, function(x, y));
	}

	static void draw_planks(Canvas &canvas, uint32_t salt, Rgb base)
	{
		paint(canvas, [&](int32_t x, int32_t y)
		{
			const int32_t board = y / 12;
			const int32_t row = y % 12;
			Rgb colour = grain(base, x + board * 13, y, salt, 9.0, 7.0);
			const double streak = noise(x / 3 + board * 5, board, salt + 3U) * 10.0;

			colour.r += static_cast<int32_t>(streak);
			colour.g += static_cast<int32_t>(streak * 0.8);
			colour.b += static_cast<int32_t>(streak * 0.5);
			if (row == 0 || row == 11)
				return (Rgb{colour.r - 38, colour.g - 32, colour.b - 22});
			/* Board ends. */
			if (x == (board * 19 + 11) % SIZE || x == (board * 19 + 12) % SIZE)
				return (Rgb{colour.r - 30, colour.g - 26, colour.b - 18});
			return (colour);
		});
	}

	static void draw_cobblestone(Canvas &canvas)
	{
		/* Voronoi cells give irregular stones with dark mortar between. */
		static const int32_t cells = 9;
		double seed_x[cells];
		double seed_y[cells];

		for (int32_t cell = 0; cell < cells; ++cell)
		{
			seed_x[cell] = (static_cast<double>(cell % 3) + 0.5
					+ noise(cell, 1, 91U) * 0.35) * (SIZE / 3.0);
			seed_y[cell] = (static_cast<double>(cell / 3) + 0.5
					+ noise(cell, 2, 92U) * 0.35) * (SIZE / 3.0);
		}
		paint(canvas, [&](int32_t x, int32_t y)
		{
			double nearest = 1e9;
			double second = 1e9;
			int32_t which = 0;

			for (int32_t cell = 0; cell < cells; ++cell)
				for (int32_t wrap_x = -1; wrap_x <= 1; ++wrap_x)
					for (int32_t wrap_y = -1; wrap_y <= 1; ++wrap_y)
					{
						const double d = std::hypot(static_cast<double>(x)
								- (seed_x[cell] + wrap_x * SIZE),
								static_cast<double>(y) - (seed_y[cell] + wrap_y * SIZE));

						if (d < nearest)
						{
							second = nearest;
							nearest = d;
							which = cell;
						}
						else if (d < second)
							second = d;
					}
			if (second - nearest < 2.2)
				return (grain(Rgb{70, 70, 74}, x, y, 93U, 8.0, 0.0));
			return (grain(Rgb{128 + (which * 7) % 22, 128 + (which * 7) % 22,
					132 + (which * 5) % 18}, x, y, 94U + static_cast<uint32_t>(which), 12.0, 8.0));
		});
	}

	static void draw_glass(Canvas &canvas)
	{
		canvas.clear(Rgb{190, 225, 235});
		for (int32_t i = 0; i < SIZE; ++i)
		{
			for (int32_t t = 0; t < 2; ++t)
			{
				canvas.put(i, t, Rgb{205, 235, 245});
				canvas.put(i, SIZE - 1 - t, Rgb{175, 210, 225});
				canvas.put(t, i, Rgb{205, 235, 245});
				canvas.put(SIZE - 1 - t, i, Rgb{175, 210, 225});
			}
		}
		/* A glint. */
		for (int32_t i = 0; i < 9; ++i)
		{
			canvas.put(8 + i, 12 - i / 2 + 8, Rgb{240, 250, 255});
			canvas.put(10 + i, 14 - i / 2 + 8, Rgb{225, 245, 252});
		}
	}

	static void draw_hay_side(Canvas &canvas)
	{
		paint(canvas, [](int32_t x, int32_t y)
		{
			Rgb colour = grain(Rgb{204, 168, 52}, x, y / 2, 61U, 16.0, 6.0);

			if (y % 12 == 0)
				return (Rgb{colour.r - 50, colour.g - 45, colour.b - 20});
			if ((x + y / 12 * 7) % 16 == 0)
				return (Rgb{colour.r - 26, colour.g - 24, colour.b - 12});
			return (colour);
		});
	}

	static void draw_hay_top(Canvas &canvas)
	{
		paint(canvas, [](int32_t x, int32_t y)
		{
			const double ring = std::sin(std::hypot(x - 24.0, y - 24.0) * 0.9) * 14.0;

			return (grain(Rgb{206 + static_cast<int32_t>(ring), 172 + static_cast<int32_t>(ring),
					58}, x, y, 62U, 14.0, 5.0));
		});
	}

	static void draw_path_top(Canvas &canvas)
	{
		paint(canvas, [](int32_t x, int32_t y)
		{
			return (grain(Rgb{148, 116, 74}, x, y, 71U, 14.0, 12.0));
		});
	}

	static void draw_path_side(Canvas &canvas)
	{
		paint(canvas, [](int32_t x, int32_t y)
		{
			if (y < 5)
				return (grain(Rgb{148, 116, 74}, x, y, 71U, 14.0, 12.0));
			return (grain(Rgb{108, 78, 52}, x, y, 72U, 14.0, 10.0));
		});
	}

	static void draw_bookshelf(Canvas &canvas)
	{
		draw_planks(canvas, 31U, Rgb{168, 128, 72});
		for (int32_t shelf = 0; shelf < 2; ++shelf)
		{
			const int32_t top = 4 + shelf * 22;

			canvas.rect(3, top, SIZE - 3, top + 17, Rgb{58, 40, 24}, 33U);
			for (int32_t book = 0; book < 14; ++book)
			{
				const uint32_t h = hash2(book, shelf, 35U);
				const Rgb colours[6] = {{150, 40, 40}, {40, 90, 150}, {60, 130, 60},
					{150, 110, 40}, {110, 50, 130}, {200, 190, 160}};
				const int32_t height = 12 + static_cast<int32_t>(h % 5U);

				canvas.rect(4 + book * 3, top + 17 - height, 4 + book * 3 + 3, top + 17,
					colours[h % 6U], 36U + static_cast<uint32_t>(book));
			}
		}
	}

	static void draw_workbench_top(Canvas &canvas)
	{
		draw_planks(canvas, 41U, Rgb{176, 134, 76});
		for (int32_t i = 6; i < SIZE - 6; ++i)
		{
			canvas.put(i, 16, Rgb{72, 52, 30});
			canvas.put(i, 32, Rgb{72, 52, 30});
			canvas.put(16, i, Rgb{72, 52, 30});
			canvas.put(32, i, Rgb{72, 52, 30});
		}
	}

	static void draw_workbench_side(Canvas &canvas)
	{
		draw_planks(canvas, 42U, Rgb{150, 112, 62});
		/* A saw and a hammer hanging on the front. */
		canvas.line(8, 10, 8, 34, 3, Rgb{90, 62, 34}, 43U);
		canvas.rect(5, 12, 12, 17, Rgb{150, 150, 158}, 44U);
		canvas.line(26, 12, 26, 36, 3, Rgb{90, 62, 34}, 45U);
		canvas.rect(18, 10, 34, 16, Rgb{110, 110, 120}, 46U);
		canvas.rect(0, 38, SIZE, 42, Rgb{70, 50, 28}, 47U);
	}

	static void draw_farmland_side(Canvas &canvas)
	{
		paint(canvas, [](int32_t x, int32_t y)
		{
			return (grain(Rgb{104, 72, 46}, x, y, 81U, 14.0, 10.0));
		});
	}

	static void draw_farmland_top(Canvas &canvas)
	{
		paint(canvas, [](int32_t x, int32_t y)
		{
			Rgb colour = grain(Rgb{86, 58, 36}, x, y, 82U, 12.0, 8.0);

			if (x % 8 == 0 || x % 8 == 1)
				return (Rgb{colour.r - 26, colour.g - 20, colour.b - 14});
			return (colour);
		});
	}

	static void draw_furnace_front(Canvas &canvas)
	{
		paint(canvas, [](int32_t x, int32_t y)
		{
			return (grain(Rgb{118, 118, 124}, x, y, 51U, 14.0, 9.0));
		});
		canvas.rect(10, 22, 38, 42, Rgb{30, 28, 30}, 52U);
		canvas.rect(14, 28, 34, 42, Rgb{214, 96, 24}, 53U);
		canvas.rect(18, 34, 30, 42, Rgb{250, 188, 50}, 54U);
		canvas.rect(8, 8, 40, 14, Rgb{70, 70, 76}, 55U);
	}

	static void draw_furnace_side(Canvas &canvas)
	{
		paint(canvas, [](int32_t x, int32_t y)
		{
			return (grain(Rgb{124, 124, 130}, x, y, 56U, 14.0, 9.0));
		});
	}

	static void draw_lava(Canvas &canvas)
	{
		paint(canvas, [](int32_t x, int32_t y)
		{
			const double v = smooth_noise(x, y, 9.0, 101U) * 0.6
				+ smooth_noise(x, y, 4.0, 102U) * 0.4;
			const int32_t heat = static_cast<int32_t>((v + 1.0) * 60.0);

			return (Rgb{200 + heat / 3, 70 + heat, 14 + heat / 5});
		});
	}

	static void draw_ladder(Canvas &canvas)
	{
		canvas.clear(Rgb{120, 90, 50});
		canvas.rect(8, 0, 14, SIZE, Rgb{128, 94, 52}, 111U);
		canvas.rect(SIZE - 14, 0, SIZE - 8, SIZE, Rgb{128, 94, 52}, 112U);
		for (int32_t rung = 0; rung < 4; ++rung)
			canvas.rect(14, 4 + rung * 12, SIZE - 14, 9 + rung * 12, Rgb{150, 112, 62}, 113U + static_cast<uint32_t>(rung));
	}

	static void draw_trapdoor(Canvas &canvas)
	{
		draw_planks(canvas, 121U, Rgb{154, 114, 64});
		for (int32_t i = 0; i < SIZE; ++i)
		{
			canvas.put(i, 0, Rgb{80, 58, 32});
			canvas.put(i, SIZE - 1, Rgb{80, 58, 32});
			canvas.put(0, i, Rgb{80, 58, 32});
			canvas.put(SIZE - 1, i, Rgb{80, 58, 32});
			canvas.put(i, i, Rgb{96, 70, 40});
		}
	}

	static void draw_flower(Canvas &canvas, Rgb petal, Rgb centre, uint32_t salt)
	{
		canvas.clear(Rgb{60, 130, 60});
		canvas.line(24, 46, 24, 24, 2.5, Rgb{44, 118, 48}, salt);
		canvas.line(24, 38, 15, 30, 2.0, Rgb{50, 130, 54}, salt + 1U);
		canvas.line(24, 34, 33, 27, 2.0, Rgb{50, 130, 54}, salt + 2U);
		for (int32_t arm = 0; arm < 6; ++arm)
		{
			const double angle = static_cast<double>(arm) * 1.047;

			canvas.disc(24 + std::cos(angle) * 7.0, 17 + std::sin(angle) * 7.0, 4.5, petal, salt + 3U);
		}
		canvas.disc(24, 17, 4.0, centre, salt + 4U);
	}

	static void draw_blades(Canvas &canvas, int32_t count, double height,
		Rgb base, Rgb tip, uint32_t salt)
	{
		canvas.clear(Rgb{base.r - 10, base.g - 10, base.b});
		for (int32_t blade = 0; blade < count; ++blade)
		{
			const double x = 6.0 + static_cast<double>(hash2(blade, 1, salt) % 36U);
			const double lean = noise(blade, 2, salt) * 9.0;
			const double top = 46.0 - height * (0.55 + 0.45 * (static_cast<double>(hash2(blade, 3, salt) % 100U) / 100.0));

			canvas.line(x, 47, x + lean, top, 2.4, base, salt + static_cast<uint32_t>(blade));
			canvas.line(x + lean * 0.7, top + 8, x + lean, top, 1.6, tip, salt + 40U + static_cast<uint32_t>(blade));
		}
	}

	static void draw_tall_grass(Canvas &canvas)
	{
		draw_blades(canvas, 11, 34.0, Rgb{70, 150, 56}, Rgb{110, 180, 70}, 201U);
	}

	static void draw_fern(Canvas &canvas)
	{
		canvas.clear(Rgb{50, 120, 56});
		for (int32_t frond = 0; frond < 5; ++frond)
		{
			const double angle = -1.2 + static_cast<double>(frond) * 0.6;
			const double ex = 24.0 + std::sin(angle) * 22.0;
			const double ey = 46.0 - std::cos(angle) * 32.0;

			canvas.line(24, 46, ex, ey, 1.6, Rgb{40, 112, 46}, 211U);
			for (int32_t leaf = 1; leaf < 7; ++leaf)
			{
				const double t = static_cast<double>(leaf) / 7.0;
				const double px = 24.0 + (ex - 24.0) * t;
				const double py = 46.0 + (ey - 46.0) * t;

				canvas.line(px, py, px - 5.0, py + 3.0, 1.6, Rgb{58, 138, 62}, 212U);
				canvas.line(px, py, px + 5.0, py + 3.0, 1.6, Rgb{58, 138, 62}, 213U);
			}
		}
	}

	static void draw_dead_bush(Canvas &canvas)
	{
		canvas.clear(Rgb{110, 80, 46});
		for (int32_t twig = 0; twig < 7; ++twig)
		{
			const double angle = -1.3 + static_cast<double>(twig) * 0.43;

			canvas.line(24, 46, 24 + std::sin(angle) * 20.0, 46 - std::cos(angle) * 30.0, 2.2,
				Rgb{120, 88, 50}, 221U + static_cast<uint32_t>(twig));
		}
	}

	static void draw_mushroom(Canvas &canvas, Rgb cap, Rgb spot, bool spotted)
	{
		canvas.clear(Rgb{150, 120, 90});
		canvas.rect(21, 28, 27, 46, Rgb{226, 214, 190}, 231U);
		canvas.disc(24, 26, 13.0, cap, 232U);
		canvas.rect(8, 26, 40, 32, Rgb{226, 214, 190}, 233U);
		canvas.rect(8, 26, 40, 28, Rgb{200, 188, 164}, 234U);
		if (spotted)
		{
			canvas.disc(18, 20, 2.5, spot, 235U);
			canvas.disc(28, 17, 3.0, spot, 236U);
			canvas.disc(31, 24, 2.0, spot, 237U);
		}
	}

	static void draw_seagrass(Canvas &canvas)
	{
		canvas.clear(Rgb{30, 110, 90});
		for (int32_t strand = 0; strand < 6; ++strand)
		{
			const double x = 8.0 + static_cast<double>(strand) * 6.5;
			double previous_x = x;

			for (int32_t y = 46; y > 4; y -= 3)
			{
				const double sway = std::sin(static_cast<double>(y) * 0.28 + strand) * 3.0;

				canvas.line(previous_x, y, x + sway, y - 3, 2.6, Rgb{34, 140 + strand * 4, 80}, 241U + static_cast<uint32_t>(strand));
				previous_x = x + sway;
			}
		}
	}

	static void draw_sapling(Canvas &canvas, Rgb leaf_dark, Rgb leaf_light,
		Rgb trunk, bool conical, uint32_t salt)
	{
		canvas.clear(Rgb{leaf_dark.r - 10, leaf_dark.g - 10, leaf_dark.b});
		canvas.line(24, 47, 24, 26, 3.0, trunk, salt);
		if (conical)
		{
			for (int32_t tier = 0; tier < 4; ++tier)
			{
				const double y = 38.0 - static_cast<double>(tier) * 8.0;
				const double half = 12.0 - static_cast<double>(tier) * 2.6;

				canvas.line(24 - half, y, 24 + half, y, 5.0, tier % 2 == 0 ? leaf_dark : leaf_light, salt + 1U);
			}
			canvas.disc(24, 6, 3.0, leaf_light, salt + 2U);
		}
		else
		{
			canvas.disc(24, 18, 12.0, leaf_dark, salt + 1U);
			canvas.disc(17, 22, 8.0, leaf_light, salt + 2U);
			canvas.disc(31, 21, 8.0, leaf_light, salt + 3U);
			canvas.disc(24, 12, 8.0, leaf_light, salt + 4U);
		}
	}

	static void draw_wheat(Canvas &canvas, bool ripe)
	{
		canvas.clear(Rgb{100, 140, 60});
		for (int32_t stalk = 0; stalk < 7; ++stalk)
		{
			const double x = 7.0 + static_cast<double>(stalk) * 5.6;
			const double top = ripe ? 5.0 + static_cast<double>(hash2(stalk, 4, 301U) % 6U)
				: 30.0 + static_cast<double>(hash2(stalk, 4, 302U) % 6U);
			const Rgb stem = ripe ? Rgb{196, 166, 70} : Rgb{86, 160, 64};

			canvas.line(x, 47, x + noise(stalk, 5, 303U) * 2.0, top, 2.2, stem, 304U + static_cast<uint32_t>(stalk));
			if (ripe)
				canvas.line(x, top + 9, x, top, 4.0, Rgb{222, 188, 80}, 311U + static_cast<uint32_t>(stalk));
		}
	}

	static void draw_reed(Canvas &canvas, bool ripe)
	{
		canvas.clear(Rgb{150, 190, 120});
		for (int32_t stalk = 0; stalk < 4; ++stalk)
		{
			const double x = 10.0 + static_cast<double>(stalk) * 9.0;
			const double top = ripe ? 3.0 + static_cast<double>(hash2(stalk, 9, 321U) % 8U)
				: 28.0 + static_cast<double>(hash2(stalk, 9, 322U) % 8U);

			canvas.line(x, 47, x, top, 3.4, Rgb{150, 196, 110}, 323U + static_cast<uint32_t>(stalk));
			for (double node = 44.0; node > top; node -= 9.0)
				canvas.line(x - 2.0, node, x + 2.0, node, 1.4, Rgb{206, 226, 170}, 330U);
			if (ripe)
				canvas.disc(x, top + 1.0, 2.6, Rgb{126, 80, 52}, 331U);
		}
	}

	static void draw_torch(Canvas &canvas)
	{
		canvas.clear(Rgb{150, 110, 60});
		canvas.rect(21, 20, 27, 47, Rgb{130, 92, 50}, 341U);
		canvas.rect(21, 20, 24, 47, Rgb{150, 108, 60}, 342U);
		canvas.disc(24, 14, 7.0, Rgb{255, 150, 30}, 343U);
		canvas.disc(24, 13, 4.5, Rgb{255, 214, 80}, 344U);
		canvas.disc(24, 11, 2.0, Rgb{255, 250, 190}, 345U);
	}

	static void draw_shrub(Canvas &canvas)
	{
		canvas.clear(Rgb{96, 110, 60});
		for (int32_t twig = 0; twig < 8; ++twig)
		{
			const double angle = -1.4 + static_cast<double>(twig) * 0.4;
			const double ex = 24.0 + std::sin(angle) * 18.0;
			const double ey = 46.0 - std::cos(angle) * 24.0;

			canvas.line(24, 46, ex, ey, 1.8, Rgb{110, 92, 52}, 351U);
			canvas.disc(ex, ey, 4.0, Rgb{108, 132, 62}, 352U + static_cast<uint32_t>(twig));
		}
	}

	static void render_into(Canvas &canvas, ProceduralTiles::Tile tile)
	{
		switch (tile)
		{
			case ProceduralTiles::PLANKS: draw_planks(canvas, 21U, Rgb{172, 132, 76}); break ;
			case ProceduralTiles::COBBLESTONE: draw_cobblestone(canvas); break ;
			case ProceduralTiles::GLASS: draw_glass(canvas); break ;
			case ProceduralTiles::HAY_SIDE: draw_hay_side(canvas); break ;
			case ProceduralTiles::HAY_TOP: draw_hay_top(canvas); break ;
			case ProceduralTiles::PATH_TOP: draw_path_top(canvas); break ;
			case ProceduralTiles::PATH_SIDE: draw_path_side(canvas); break ;
			case ProceduralTiles::BOOKSHELF_SIDE: draw_bookshelf(canvas); break ;
			case ProceduralTiles::WORKBENCH_TOP: draw_workbench_top(canvas); break ;
			case ProceduralTiles::WORKBENCH_SIDE: draw_workbench_side(canvas); break ;
			case ProceduralTiles::FARMLAND_SIDE: draw_farmland_side(canvas); break ;
			case ProceduralTiles::FURNACE_FRONT: draw_furnace_front(canvas); break ;
			case ProceduralTiles::FURNACE_SIDE: draw_furnace_side(canvas); break ;
			case ProceduralTiles::FARMLAND_TOP: draw_farmland_top(canvas); break ;
			case ProceduralTiles::LAVA: draw_lava(canvas); break ;
			case ProceduralTiles::LADDER: draw_ladder(canvas); break ;
			case ProceduralTiles::RED_FLOWER: draw_flower(canvas, Rgb{214, 40, 48}, Rgb{250, 210, 60}, 251U); break ;
			case ProceduralTiles::YELLOW_FLOWER: draw_flower(canvas, Rgb{248, 214, 40}, Rgb{200, 120, 20}, 261U); break ;
			case ProceduralTiles::TALL_GRASS: draw_tall_grass(canvas); break ;
			case ProceduralTiles::FERN: draw_fern(canvas); break ;
			case ProceduralTiles::DEAD_BUSH: draw_dead_bush(canvas); break ;
			case ProceduralTiles::RED_MUSHROOM: draw_mushroom(canvas, Rgb{200, 40, 40}, Rgb{240, 240, 230}, true); break ;
			case ProceduralTiles::BROWN_MUSHROOM: draw_mushroom(canvas, Rgb{140, 98, 60}, Rgb{0, 0, 0}, false); break ;
			case ProceduralTiles::SEAGRASS: draw_seagrass(canvas); break ;
			case ProceduralTiles::SAPLING_OAK: draw_sapling(canvas, Rgb{48, 130, 52}, Rgb{84, 170, 70}, Rgb{104, 74, 40}, false, 271U); break ;
			case ProceduralTiles::SAPLING_BIRCH: draw_sapling(canvas, Rgb{112, 168, 64}, Rgb{160, 204, 92}, Rgb{222, 218, 206}, false, 281U); break ;
			case ProceduralTiles::SAPLING_PINE: draw_sapling(canvas, Rgb{26, 96, 58}, Rgb{46, 128, 76}, Rgb{84, 58, 34}, true, 291U); break ;
			case ProceduralTiles::WHEAT_YOUNG: draw_wheat(canvas, false); break ;
			case ProceduralTiles::WHEAT_RIPE: draw_wheat(canvas, true); break ;
			case ProceduralTiles::REED_RIPE: draw_reed(canvas, true); break ;
			case ProceduralTiles::REED_YOUNG: draw_reed(canvas, false); break ;
			case ProceduralTiles::TORCH: draw_torch(canvas); break ;
			case ProceduralTiles::TRAPDOOR: draw_trapdoor(canvas); break ;
			case ProceduralTiles::SHRUB: draw_shrub(canvas); break ;
			default: canvas.fill(Rgb{255, 0, 255}); break ;
		}
	}
}

void ProceduralTiles::position_of(Tile tile, int32_t *column, int32_t *row)
{
	*column = static_cast<int32_t>(tile) % COLUMNS;
	*row = FIRST_ROW + static_cast<int32_t>(tile) / COLUMNS;
}

std::vector<uint32_t> ProceduralTiles::render(Tile tile)
{
	Canvas canvas;

	render_into(canvas, tile);
	return (std::vector<uint32_t>(canvas.pixel, canvas.pixel + SIZE * SIZE));
}

void ProceduralTiles::append_to(std::vector<uint32_t> &pixels, int32_t width,
	int32_t &height, int32_t tile_width, int32_t tile_height)
{
	const int32_t new_height = height + ROWS * tile_height;
	Canvas canvas;

	pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(new_height),
		CUTOUT_FLAG);
	for (int32_t tile = 0; tile < static_cast<int32_t>(TILE_COUNT); ++tile)
	{
		int32_t column;
		int32_t row;

		render_into(canvas, static_cast<Tile>(tile));
		position_of(static_cast<Tile>(tile), &column, &row);
		/* Tiles are drawn at 48 x 48 and resampled to the atlas's tile size
		 * (nearest neighbour), so any atlas resolution gets the same art. */
		for (int32_t y = 0; y < tile_height; ++y)
			for (int32_t x = 0; x < tile_width; ++x)
			{
				const int32_t source_x = x * SIZE / tile_width;
				const int32_t source_y = y * SIZE / tile_height;

				pixels[static_cast<std::size_t>(row * tile_height + y)
					* static_cast<std::size_t>(width)
					+ static_cast<std::size_t>(column * tile_width + x)]
					= canvas.pixel[source_y * SIZE + source_x];
			}
	}
	height = new_height;
}
