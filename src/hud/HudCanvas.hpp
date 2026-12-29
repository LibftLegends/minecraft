#ifndef HUD_CANVAS_HPP
# define HUD_CANVAS_HPP

# include "HudState.hpp"
# include <cstdint>
# include <vector>

/*
 * Draws the HUD in Minecraft's GUI pixels (the hotbar is 182 by 22), as
 * 0xAARRGGBB pixels with real transparency. The renderer scales the result by
 * a whole number, like Minecraft's GUI scale, so the pixel art stays sharp.
 */
class HudCanvas
{
  public:
	static constexpr int WIDTH = 182;
	static constexpr int HEIGHT = 36;
	/* Top of the hotbar strip inside the canvas; hearts sit above it. */
	static constexpr int HOTBAR_TOP = 13;

	HudCanvas();

	/* Redraws when the state changed; returns whether it did. */
	bool update(const HudState &state);
	const uint32_t *pixels() const;

	/* A 16 by 16 icon of an item, as used by the hotbar and the inventory
	 * screen: block items as a small shaded cube, plants flat. */
	static void draw_item_icon(uint32_t *pixels, int buffer_width,
		int buffer_height, int x, int y, int32_t item_id, uint32_t block_id);
	/* A block face's texture shrunk to GRID by GRID colours (0xRRGGBB, row
	 * 0 at the top), see-through pixels ignored; cached. Used for blocks
	 * lying in the world as items. */
	static constexpr int FACE_GRID = 8;
	static const uint32_t *block_face_grid(uint32_t block_id, uint8_t face);
	/* Minecraft-style stack count, right-aligned to (right, bottom). */
	static void draw_count(uint32_t *pixels, int buffer_width,
		int buffer_height, int right, int bottom, int32_t count);

  private:
	std::vector<uint32_t> _pixels;
	HudState _last;
	bool _drawn;

	void draw(const HudState &state);
	void draw_hearts(const HudState &state);
	void draw_air(const HudState &state);
	void draw_hotbar(const HudState &state);
};

#endif
