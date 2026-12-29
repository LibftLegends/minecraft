#ifndef MENU_WIDGETS_HPP
# define MENU_WIDGETS_HPP

# include "../../src/menu/MenuCanvas.hpp"

/*
 * Minecraft-style menu parts, drawn with our own shapes and colours: grey
 * bevelled buttons with a white outline under the mouse, sliders that show
 * their value in the label, a dark earthy background and large titles.
 * Sizes follow Minecraft's GUI (a 200 by 20 button) at 2 canvas pixels per
 * GUI pixel.
 */
namespace MenuWidgets
{
	static const int GUI = 2;
	static const int BUTTON_W = 200 * GUI;
	static const int HALF_W = 98 * GUI;
	static const int OPTION_W = 150 * GUI;
	static const int BUTTON_H = 20 * GUI;

	/* The dark background of every menu outside a world. */
	void background(MenuCanvas &c);
	/* Text with Minecraft's drop shadow. */
	void text(MenuCanvas &c, int x, int y, const char *label, uint32_t color);
	void text_centered(MenuCanvas &c, int cx, int y, const char *label,
		uint32_t color);
	/* Text drawn `factor` times larger, centred on `cx`. */
	void title(MenuCanvas &c, int cx, int y, const char *label, int factor,
		uint32_t color);

	/* Draws a button; true when it was clicked this frame. `selected` marks
	 * the keyboard choice like the mouse would. A disabled button is dark
	 * and does nothing. */
	bool button(MenuCanvas &c, const MenuCanvas::MenuInput &in, int x, int y,
		int w, const char *label, bool enabled = true, bool selected = false);
	/* Same, for scenes that update and render separately. */
	bool button_clicked(const MenuCanvas &c, const MenuCanvas::MenuInput &in,
		int x, int y, int w);
	void draw_button(MenuCanvas &c, int x, int y, int w, const char *label,
		bool hovered, bool enabled = true);

	/* A slider: the track, a knob at `fraction` (0 to 1) and the label on
	 * top. slider_drag gives the new fraction while the mouse holds it. */
	void draw_slider(MenuCanvas &c, int x, int y, int w, const char *label,
		float fraction, bool hovered);
	bool slider_drag(const MenuCanvas &c, const MenuCanvas::MenuInput &in,
		int x, int y, int w, bool *dragging, float *fraction_out);
}

#endif
