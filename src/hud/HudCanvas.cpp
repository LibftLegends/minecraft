#include "HudCanvas.hpp"
#include "../assets/ProceduralTiles.hpp"
#include "../assets/TextureAtlas.hpp"
#include "../../Libft/Modules/Voxel/voxel_api.hpp"
#include "../../Libft/Modules/Voxel/voxel_mesh.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>
#include <mutex>

namespace
{
	static void put(uint32_t *pixels, int width, int height, int x, int y,
		uint32_t argb)
	{
		if (x < 0 || y < 0 || x >= width || y >= height)
			return ;
		pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width)
			+ static_cast<std::size_t>(x)] = argb;
	}

	static void fill(uint32_t *pixels, int width, int height, int x, int y,
		int w, int h, uint32_t argb)
	{
		for (int row = y; row < y + h; ++row)
			for (int column = x; column < x + w; ++column)
				put(pixels, width, height, column, row, argb);
	}

	static uint32_t shade(uint32_t rgb, double factor)
	{
		const uint32_t r = static_cast<uint32_t>(std::min(255.0,
			static_cast<double>((rgb >> 16U) & 0xFFU) * factor));
		const uint32_t g = static_cast<uint32_t>(std::min(255.0,
			static_cast<double>((rgb >> 8U) & 0xFFU) * factor));
		const uint32_t b = static_cast<uint32_t>(std::min(255.0,
			static_cast<double>(rgb & 0xFFU) * factor));
		return (0xFF000000U | (r << 16U) | (g << 8U) | b);
	}

	/* Texel (u, v in 0..1) of a block face from the CPU texture atlas, or 0
	 * where the texture is see-through. */
	static uint32_t atlas_texel(uint32_t block_id, uint8_t face, double u,
		double v)
	{
		const TextureAtlas &atlas = TextureAtlas::instance();
		int32_t tile_x = 0;
		int32_t tile_y = 0;

		if (!atlas.is_loaded())
			return (0xFF808080U);
		TextureAtlas::atlas_tile_for_block(block_id, face, &tile_x, &tile_y);
		const int32_t tw = atlas.get_tile_width();
		const int32_t th = atlas.get_tile_height();
		const int32_t px = std::clamp(static_cast<int32_t>(u * tw), 0, tw - 1);
		const int32_t py = std::clamp(static_cast<int32_t>(v * th), 0, th - 1);
		const uint32_t texel = atlas.pixel_at(tile_x * tw + px, tile_y * th + py);

		if ((texel & ProceduralTiles::CUTOUT_FLAG) != 0U)
			return (0U);
		return (0xFF000000U | (texel & 0x00FFFFFFU));
	}

	/* 3 by 5 digits, one row per byte, high bit on the left. */
	static const uint8_t DIGITS[10][5] = {
		{7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7},
		{5, 5, 7, 1, 1}, {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1},
		{7, 5, 7, 5, 7}, {7, 5, 7, 1, 7}};

	/* Minecraft's heart: X outline, R fill, W shine. */
	static const char *HEART[8] = {
		".XX.XX...",
		"XRRXRRX..",
		"XRWRRRX..",
		"XRRRRRX..",
		".XRRRX...",
		"..XRX....",
		"...X.....",
		"........."};

	/* Minecraft's air bubble: O outline, B water, W shine. */
	static const char *BUBBLE[8] = {
		"..OOOO...",
		".OBBBBO..",
		"OBWBBBBO.",
		"OBBBBBBO.",
		"OBBBBBBO.",
		".OBBBBO..",
		"..OOOO...",
		"........."};
}

HudCanvas::HudCanvas() : _pixels(static_cast<std::size_t>(WIDTH * HEIGHT), 0U),
	_last(), _drawn(false)
{
	std::memset(&_last, 0, sizeof(_last));
}

const uint32_t *HudCanvas::pixels() const
{
	return (_pixels.data());
}

bool HudCanvas::update(const HudState &state)
{
	if (_drawn && std::memcmp(&state, &_last, sizeof(state)) == 0)
		return (false);
	_last = state;
	_drawn = true;
	this->draw(state);
	return (true);
}

void HudCanvas::draw(const HudState &state)
{
	std::fill(_pixels.begin(), _pixels.end(), 0U);
	if (!state.visible)
		return ;
	this->draw_hearts(state);
	this->draw_air(state);
	this->draw_hotbar(state);
}

void HudCanvas::draw_hearts(const HudState &state)
{
	const int hearts = std::max(1, (state.max_health + 1) / 2);

	for (int heart = 0; heart < hearts && heart < 10; ++heart)
	{
		const int left = heart * 8;
		const int points = state.health - heart * 2;

		for (int row = 0; row < 8; ++row)
			for (int column = 0; column < 9; ++column)
			{
				const char cell = HEART[row][column];
				uint32_t colour;

				if (cell == '.')
					continue ;
				if (cell == 'X')
					colour = 0xFF1A0000U;
				else
				{
					/* Full, half (left side only) or empty. */
					const bool lit = points >= 2 || (points == 1 && column < 3);
					if (!lit)
						colour = 0xFF3A3A3AU;
					else
						colour = cell == 'W' ? 0xFFFFC8C8U : 0xFFD81E1EU;
				}
				put(_pixels.data(), WIDTH, HEIGHT, left + column, row, colour);
			}
	}
}

void HudCanvas::draw_hotbar(const HudState &state)
{
	uint32_t *pixels = _pixels.data();
	const int top = HOTBAR_TOP;

	/* The strip: dark translucent cells with a grey frame. */
	fill(pixels, WIDTH, HEIGHT, 0, top, WIDTH, 22, 0xFF161616U);
	for (int slot = 0; slot < HudState::SLOT_COUNT; ++slot)
	{
		const int x = 1 + slot * 20;

		fill(pixels, WIDTH, HEIGHT, x, top + 1, 20, 20, 0xFF8B8B8BU);
		fill(pixels, WIDTH, HEIGHT, x + 1, top + 2, 18, 18, 0xB0373737U);
	}
	for (int slot = 0; slot < HudState::SLOT_COUNT; ++slot)
	{
		const HudSlot &item = state.slots[slot];
		const int x = 1 + slot * 20;

		if (item.item_id == 0 || item.count <= 0)
			continue ;
		draw_item_icon(pixels, WIDTH, HEIGHT, x + 2, top + 3, item.item_id,
			item.block_id);
		if (item.count > 1)
			draw_count(pixels, WIDTH, HEIGHT, x + 19, top + 20, item.count);
	}
	/* The selected slot: a bright frame one pixel larger all round. */
	if (state.selected >= 0 && state.selected < HudState::SLOT_COUNT)
	{
		const int x = state.selected * 20;
		const uint32_t frame = 0xFFF0F0F0U;

		fill(pixels, WIDTH, HEIGHT, x, top - 1, 22, 2, frame);
		fill(pixels, WIDTH, HEIGHT, x, top + 21, 22, 2, frame);
		fill(pixels, WIDTH, HEIGHT, x, top - 1, 2, 24, frame);
		fill(pixels, WIDTH, HEIGHT, x + 20, top - 1, 2, 24, frame);
	}
}

void HudCanvas::draw_item_icon(uint32_t *pixels, int buffer_width,
	int buffer_height, int x, int y, int32_t item_id, uint32_t block_id)
{
	if (block_id != 0U && voxel_block_is_known(block_id) == FT_TRUE
		&& voxel_block_is_cross_plant(block_id) == FT_TRUE)
	{
		/* Plants, torches and saplings: their flat picture. */
		for (int row = 0; row < 16; ++row)
			for (int column = 0; column < 16; ++column)
			{
				const uint32_t texel = atlas_texel(block_id, CHUNK_MESH_FACE_NORTH,
					(column + 0.5) / 16.0, (row + 0.5) / 16.0);
				if (texel != 0U)
					put(pixels, buffer_width, buffer_height, x + column, y + row,
						texel);
			}
		return ;
	}
	if (block_id != 0U && voxel_block_is_known(block_id) == FT_TRUE)
	{
		/* A cube seen from above and the front-left corner: the top face
		 * as a diamond, the two front faces below it, shaded. */
		for (int row = 0; row < 16; ++row)
			for (int column = 0; column < 16; ++column)
			{
				const double px = column + 0.5;
				const double py = row + 0.5;
				const double tu = (px / 8.0 - (py - 4.0) / 4.0) * 0.5;
				const double tv = (px / 8.0 + (py - 4.0) / 4.0) * 0.5;
				uint32_t texel = 0U;

				if (tu >= 0.0 && tu <= 1.0 && tv >= 0.0 && tv <= 1.0)
					texel = atlas_texel(block_id, CHUNK_MESH_FACE_UP, tu, tv);
				else if (px < 8.0 && py >= 4.0 + px / 2.0
					&& py <= 12.0 + px / 2.0)
				{
					texel = atlas_texel(block_id, CHUNK_MESH_FACE_WEST, px / 8.0,
						(py - (4.0 + px / 2.0)) / 8.0);
					if (texel != 0U)
						texel = shade(texel, 0.8);
				}
				else if (px >= 8.0 && py >= 8.0 - (px - 8.0) / 2.0
					&& py <= 16.0 - (px - 8.0) / 2.0)
				{
					texel = atlas_texel(block_id, CHUNK_MESH_FACE_SOUTH, (px - 8.0) / 8.0,
						(py - (8.0 - (px - 8.0) / 2.0)) / 8.0);
					if (texel != 0U)
						texel = shade(texel, 0.6);
				}
				if (texel != 0U)
					put(pixels, buffer_width, buffer_height, x + column,
						y + row, texel);
			}
		return ;
	}
	/* Tools, food and other items have no picture yet: a coloured gem
	 * whose colour is fixed per item, so the same item always looks the
	 * same. */
	const uint32_t hash = static_cast<uint32_t>(item_id) * 2654435761U;
	const uint32_t colour = 0xFF000000U | ((80U + (hash & 0x7FU)) << 16U)
		| ((80U + ((hash >> 8U) & 0x7FU)) << 8U) | (80U + ((hash >> 16U) & 0x7FU));
	for (int row = 0; row < 16; ++row)
		for (int column = 0; column < 16; ++column)
		{
			const int dx = std::abs(2 * column - 15);
			const int dy = std::abs(2 * row - 15);
			if (dx + dy > 22)
				continue ;
			put(pixels, buffer_width, buffer_height, x + column, y + row,
				dx + dy > 18 ? 0xFF202020U : (column + row < 12
					? shade(colour, 1.35) : colour));
		}
}

void HudCanvas::draw_count(uint32_t *pixels, int buffer_width,
	int buffer_height, int right, int bottom, int32_t count)
{
	char digits[12];
	int length = 0;

	if (count <= 0)
		return ;
	for (int32_t value = count; value > 0 && length < 11; value /= 10)
		digits[length++] = static_cast<char>(value % 10);
	/* Each digit is 3 wide plus a 1 pixel gap; the shadow goes down first
	 * so it never covers a neighbouring digit. */
	const int y = bottom - 5;
	for (int pass = 0; pass < 2; ++pass)
	{
		int x = right - length * 4;
		for (int index = length - 1; index >= 0; --index)
		{
			const uint8_t *glyph = DIGITS[static_cast<int>(digits[index])];
			for (int row = 0; row < 5; ++row)
				for (int column = 0; column < 3; ++column)
				{
					if ((glyph[row] & (4 >> column)) == 0)
						continue ;
					if (pass == 0)
						put(pixels, buffer_width, buffer_height, x + column + 1,
							y + row + 1, 0xFF3F3F3FU);
					else
						put(pixels, buffer_width, buffer_height, x + column,
							y + row, 0xFFFFFFFFU);
				}
			x += 4;
		}
	}
}

const uint32_t *HudCanvas::block_face_grid(uint32_t block_id, uint8_t face)
{
	static std::mutex mutex;
	static std::map<uint64_t, std::vector<uint32_t>> cache;
	const uint64_t key = (static_cast<uint64_t>(block_id) << 8U) | face;
	std::lock_guard<std::mutex> lock(mutex);
	const auto found = cache.find(key);

	if (found != cache.end())
		return (found->second.data());
	static const int SAMPLES = 4;
	std::vector<uint32_t> grid(static_cast<std::size_t>(FACE_GRID * FACE_GRID),
		0x808080U);
	for (int cell_y = 0; cell_y < FACE_GRID; ++cell_y)
		for (int cell_x = 0; cell_x < FACE_GRID; ++cell_x)
		{
			uint32_t red = 0U;
			uint32_t green = 0U;
			uint32_t blue = 0U;
			uint32_t count = 0U;
			for (int sy = 0; sy < SAMPLES; ++sy)
				for (int sx = 0; sx < SAMPLES; ++sx)
				{
					const double u = (cell_x * SAMPLES + sx + 0.5)
						/ (FACE_GRID * SAMPLES);
					const double v = (cell_y * SAMPLES + sy + 0.5)
						/ (FACE_GRID * SAMPLES);
					const uint32_t texel = atlas_texel(block_id, face, u, v);
					if (texel == 0U)
						continue ;
					red += (texel >> 16U) & 0xFFU;
					green += (texel >> 8U) & 0xFFU;
					blue += texel & 0xFFU;
					++count;
				}
			if (count != 0U)
				grid[static_cast<std::size_t>(cell_y * FACE_GRID + cell_x)] =
					((red / count) << 16U) | ((green / count) << 8U)
					| (blue / count);
		}
	return (cache.emplace(key, std::move(grid)).first->second.data());
}

void HudCanvas::draw_air(const HudState &state)
{
	/* Right-aligned over the hotbar, as in Minecraft; bubbles burst from
	 * the left. */
	if (state.air >= 10 || state.dead)
		return ;
	for (int bubble = 0; bubble < 10; ++bubble)
	{
		const int left = WIDTH - 9 - (9 - bubble) * 8;

		if (10 - bubble > state.air)
			continue ;
		for (int row = 0; row < 8; ++row)
			for (int column = 0; column < 9; ++column)
			{
				const char cell = BUBBLE[row][column];
				uint32_t colour;

				if (cell == '.')
					continue ;
				if (cell == 'O')
					colour = 0xFF1C4C8CU;
				else if (cell == 'W')
					colour = 0xFFFFFFFFU;
				else
					colour = 0xC06CB4F0U;
				put(_pixels.data(), WIDTH, HEIGHT, left + column, row, colour);
			}
	}
}
