#include "../../src/menu/OptionsPanel.hpp"
#include "../../src/menu/MenuWidgets.hpp"
#include "../../src/coordinates/WorldCoordinates.hpp"
#include "../../src/settings/Settings.hpp"
#include <cmath>
#include <cstdio>

OptionsPanel::OptionsPanel() : input_(), dragging_(false),
	pending_distance_(-1)
{
	input_.mouse_x = -1;
	input_.mouse_y = -1;
}

void OptionsPanel::reset()
{
	dragging_ = false;
	pending_distance_ = -1;
}

void OptionsPanel::control_rect(int control, int *x, int *y, int *w)
{
	using namespace MenuWidgets;
	/* Minecraft: rows from a sixth of the height, 24 GUI pixels apart, in
	 * two columns 150 wide with a 10-pixel gap; Done 168 below the top. */
	const int top = MenuCanvas::H / 6 - 12 * GUI;

	if (control == DONE)
	{
		*w = BUTTON_W;
		*x = (MenuCanvas::W - BUTTON_W) / 2;
		*y = MenuCanvas::H / 6 + 168 * GUI;
		return ;
	}
	*w = OPTION_W;
	*x = MenuCanvas::W / 2 + (control % 2 == 0 ? -155 * GUI : 5 * GUI);
	*y = top + (control / 2) * 24 * GUI;
}

int OptionsPanel::distance_from_fraction(float fraction)
{
	const int span = WorldCoordinates::MAX_RENDER_DISTANCE
		- WorldCoordinates::MIN_RENDER_DISTANCE;
	return (WorldCoordinates::MIN_RENDER_DISTANCE
		+ static_cast<int>(std::lround(fraction * static_cast<float>(span))));
}

float OptionsPanel::fraction_from_distance(int distance)
{
	const int span = WorldCoordinates::MAX_RENDER_DISTANCE
		- WorldCoordinates::MIN_RENDER_DISTANCE;
	return (static_cast<float>(distance - WorldCoordinates::MIN_RENDER_DISTANCE)
		/ static_cast<float>(span));
}

bool OptionsPanel::update(const MenuCanvas::MenuInput &in,
	const MenuCanvas &canvas)
{
	Settings &settings = Settings::instance();
	int x = 0;
	int y = 0;
	int w = 0;

	input_ = in;
	if (in.key_escape)
	{
		reset();
		return (true);
	}
	control_rect(RENDER_DISTANCE, &x, &y, &w);
	{
		float fraction = 0.0f;
		const bool was_dragging = dragging_;
		if (MenuWidgets::slider_drag(canvas, in, x, y, w, &dragging_, &fraction))
			pending_distance_ = distance_from_fraction(fraction);
		/* Changing the distance reloads the world around the player, so
		 * it is applied once, when the slider is let go. */
		if (was_dragging && !dragging_ && pending_distance_ >= 0)
		{
			settings.set_render_distance(pending_distance_);
			pending_distance_ = -1;
		}
		if (dragging_)
			return (false);
	}
	control_rect(FPS_OVERLAY, &x, &y, &w);
	if (MenuWidgets::button_clicked(canvas, in, x, y, w))
		settings.set_fps_overlay(!settings.fps_overlay());
	control_rect(KEYBOARD, &x, &y, &w);
	if (MenuWidgets::button_clicked(canvas, in, x, y, w))
		settings.set_keyboard_layout(settings.keyboard_layout()
			== FT_DUMB_KEYBOARD_LAYOUT_QWERTY ? FT_DUMB_KEYBOARD_LAYOUT_AZERTY
			: FT_DUMB_KEYBOARD_LAYOUT_QWERTY);
	control_rect(MOVEMENT, &x, &y, &w);
	if (MenuWidgets::button_clicked(canvas, in, x, y, w))
		settings.set_minecraft_speeds(!settings.minecraft_speeds());
	control_rect(DONE, &x, &y, &w);
	if (MenuWidgets::button_clicked(canvas, in, x, y, w))
	{
		reset();
		return (true);
	}
	return (false);
}

void OptionsPanel::render(MenuCanvas &c, bool overlay) const
{
	const Settings &settings = Settings::instance();
	char label[64];
	int x = 0;
	int y = 0;
	int w = 0;

	if (!overlay)
		MenuWidgets::background(c);
	MenuWidgets::text_centered(c, MenuCanvas::W / 2, 15 * MenuWidgets::GUI,
		"Options", 0xFFFFFFU);
	const int distance = pending_distance_ >= 0 ? pending_distance_
		: settings.render_distance();
	std::snprintf(label, sizeof(label), "Render Distance: %d", distance);
	control_rect(RENDER_DISTANCE, &x, &y, &w);
	MenuWidgets::draw_slider(c, x, y, w, label,
		fraction_from_distance(distance),
		dragging_ || c.is_hovered(x, y, w, MenuWidgets::BUTTON_H, input_));
	std::snprintf(label, sizeof(label), "FPS Overlay: %s",
		settings.fps_overlay() ? "ON" : "OFF");
	control_rect(FPS_OVERLAY, &x, &y, &w);
	MenuWidgets::button(c, input_, x, y, w, label);
	std::snprintf(label, sizeof(label), "Keyboard: %s",
		settings.keyboard_layout() == FT_DUMB_KEYBOARD_LAYOUT_QWERTY
		? "QWERTY" : "AZERTY");
	control_rect(KEYBOARD, &x, &y, &w);
	MenuWidgets::button(c, input_, x, y, w, label);
	std::snprintf(label, sizeof(label), "Movement: %s",
		settings.minecraft_speeds() ? "Minecraft" : "Subject");
	control_rect(MOVEMENT, &x, &y, &w);
	MenuWidgets::button(c, input_, x, y, w, label);
	control_rect(DONE, &x, &y, &w);
	MenuWidgets::button(c, input_, x, y, w, "Done");
}
