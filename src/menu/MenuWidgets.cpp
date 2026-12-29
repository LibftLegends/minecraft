#include "../../src/menu/MenuWidgets.hpp"
#include "../../src/font/FontRenderer.hpp"
#include <algorithm>
#include <cstring>
#include <vector>

namespace
{
	const uint32_t OUTLINE = 0x010101U;
	const uint32_t FACE = 0x6E6E6EU;
	const uint32_t FACE_LIGHT = 0xA9A9A9U;
	const uint32_t FACE_DARK = 0x464646U;
	const uint32_t DISABLED = 0x2C2C2CU;
	const uint32_t TEXT = 0xFFFFFFU;
	const uint32_t TEXT_DISABLED = 0xA0A0A0U;
	const uint32_t HOVER_OUTLINE = 0xFFFFFFU;

	uint32_t shadow_of(uint32_t color)
	{
		/* Minecraft's shadow is the colour at a quarter brightness. */
		const uint32_t r = ((color >> 16U) & 0xFFU) / 4U;
		const uint32_t g = ((color >> 8U) & 0xFFU) / 4U;
		const uint32_t b = (color & 0xFFU) / 4U;
		const uint32_t shadow = (r << 16U) | (g << 8U) | b;
		return (shadow == 0U ? OUTLINE : shadow);
	}

	/* Minecraft's text is 8 GUI pixels tall. */
	const float TEXT_SIZE = 8.0f * static_cast<float>(MenuWidgets::GUI);

	int text_height()
	{
		const FontRenderer &font = FontRenderer::instance();
		return (font.is_loaded() ? font.line_height(TEXT_SIZE) : 16);
	}

	int text_width(const char *label)
	{
		const FontRenderer &font = FontRenderer::instance();
		return (font.is_loaded() ? font.text_width(label, TEXT_SIZE) : 0);
	}
}

namespace MenuWidgets
{
	void background(MenuCanvas &c)
	{
		/* Dark tiles of soil, 16 GUI pixels square, with a fixed speckle. */
		const int cell = GUI * 2;
		for (int y = 0; y < MenuCanvas::H; y += cell)
			for (int x = 0; x < MenuCanvas::W; x += cell)
			{
				const uint32_t tx = static_cast<uint32_t>((x / cell) % 8);
				const uint32_t ty = static_cast<uint32_t>((y / cell) % 8);
				uint32_t hash = tx * 374761393U + ty * 668265263U;
				hash = (hash ^ (hash >> 13U)) * 1274126177U;
				const uint32_t shade = (hash >> 24U) % 4U;
				const uint32_t colors[4] = {0x2A1F17U, 0x31251BU, 0x251B14U,
					0x392B20U};
				c.fill_rect(x, y, cell, cell, colors[shade]);
			}
	}

	void text(MenuCanvas &c, int x, int y, const char *label, uint32_t color)
	{
		c.draw_text_sized(x + GUI, y + GUI, label, TEXT_SIZE, shadow_of(color));
		c.draw_text_sized(x, y, label, TEXT_SIZE, color);
	}

	void text_centered(MenuCanvas &c, int cx, int y, const char *label,
		uint32_t color)
	{
		text(c, cx - text_width(label) / 2, y, label, color);
	}

	void title(MenuCanvas &c, int cx, int y, const char *label, int factor,
		uint32_t color)
	{
		/* Draw once at normal size on a scratch canvas, then enlarge the
		 * strokes, shadow first. */
		MenuCanvas scratch;
		scratch.clear(0U);
		scratch.draw_text_sized(0, 0, label, TEXT_SIZE, 0xFFFFFFU);
		const uint32_t *pixels = scratch.pixels();
		const int width = text_width(label);
		const int height = text_height();
		const int left = cx - width * factor / 2;
		for (int pass = 0; pass < 2; ++pass)
		{
			const int offset = pass == 0 ? factor : 0;
			const uint32_t ink = pass == 0 ? shadow_of(color) : color;
			for (int row = 0; row < height && row < MenuCanvas::H; ++row)
				for (int column = 0; column < width && column < MenuCanvas::W;
					++column)
				{
					const uint32_t value = pixels[row * MenuCanvas::W + column];
					if ((value & 0xFFU) < 0x80U)
						continue ;
					c.fill_rect(left + column * factor + offset,
						y + row * factor + offset, factor, factor, ink);
				}
		}
	}

	void draw_button(MenuCanvas &c, int x, int y, int w, const char *label,
		bool hovered, bool enabled)
	{
		const int h = BUTTON_H;

		c.fill_rect(x, y, w, h, OUTLINE);
		if (!enabled)
			c.fill_rect(x + GUI, y + GUI, w - 2 * GUI, h - 2 * GUI, DISABLED);
		else
		{
			c.fill_rect(x + GUI, y + GUI, w - 2 * GUI, h - 2 * GUI, FACE_DARK);
			c.fill_rect(x + GUI, y + GUI, w - 3 * GUI, h - 3 * GUI, FACE_LIGHT);
			c.fill_rect(x + 2 * GUI, y + 2 * GUI, w - 4 * GUI, h - 5 * GUI,
				FACE);
			if (hovered)
				c.draw_border(x, y, w, h, HOVER_OUTLINE, GUI);
		}
		text_centered(c, x + w / 2, y + (h - text_height()) / 2, label,
			enabled ? TEXT : TEXT_DISABLED);
	}

	bool button_clicked(const MenuCanvas &c, const MenuCanvas::MenuInput &in,
		int x, int y, int w)
	{
		return (c.was_clicked(x, y, w, BUTTON_H, in));
	}

	bool button(MenuCanvas &c, const MenuCanvas::MenuInput &in, int x, int y,
		int w, const char *label, bool enabled, bool selected)
	{
		const bool hovered = c.is_hovered(x, y, w, BUTTON_H, in) || selected;

		draw_button(c, x, y, w, label, enabled && hovered, enabled);
		return (enabled && button_clicked(c, in, x, y, w));
	}

	void draw_slider(MenuCanvas &c, int x, int y, int w, const char *label,
		float fraction, bool hovered)
	{
		const int h = BUTTON_H;
		const int knob = 8 * GUI;
		const float clamped = std::max(0.0f, std::min(1.0f, fraction));
		const int knob_x = x + static_cast<int>(clamped
			* static_cast<float>(w - knob));

		/* The track is a sunken, darker button. */
		c.fill_rect(x, y, w, h, OUTLINE);
		c.fill_rect(x + GUI, y + GUI, w - 2 * GUI, h - 2 * GUI, 0x3A3A3AU);
		c.fill_rect(knob_x, y, knob, h, OUTLINE);
		c.fill_rect(knob_x + GUI, y + GUI, knob - 2 * GUI, h - 2 * GUI,
			FACE_DARK);
		c.fill_rect(knob_x + GUI, y + GUI, knob - 3 * GUI, h - 3 * GUI,
			FACE_LIGHT);
		c.fill_rect(knob_x + 2 * GUI, y + 2 * GUI, knob - 4 * GUI,
			h - 5 * GUI, FACE);
		if (hovered)
			c.draw_border(x, y, w, h, HOVER_OUTLINE, GUI);
		text_centered(c, x + w / 2, y + (h - text_height()) / 2, label, TEXT);
	}

	bool slider_drag(const MenuCanvas &c, const MenuCanvas::MenuInput &in,
		int x, int y, int w, bool *dragging, float *fraction_out)
	{
		const int knob = 8 * GUI;

		if (in.mouse_clicked && c.is_hovered(x, y, w, BUTTON_H, in))
			*dragging = true;
		if (!in.mouse_down && !in.mouse_clicked)
			*dragging = false;
		if (!*dragging)
			return (false);
		float fraction = static_cast<float>(in.mouse_x - x - knob / 2)
			/ static_cast<float>(w - knob);
		*fraction_out = std::max(0.0f, std::min(1.0f, fraction));
		return (true);
	}
}
