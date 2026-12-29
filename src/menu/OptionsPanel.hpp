#ifndef OPTIONS_PANEL_HPP
# define OPTIONS_PANEL_HPP

# include "../../src/menu/MenuCanvas.hpp"

/*
 * Minecraft's Options screen: a title, 150-wide buttons in two columns and
 * a Done button at the bottom. Used from the title screen and from the
 * game menu, so both show the same options.
 *   Render Distance: N blocks   (slider, applied when let go)
 *   FPS Overlay: ON/OFF
 *   Keyboard: QWERTY/AZERTY
 *   Movement: Subject/Minecraft
 */
class OptionsPanel
{
  public:
	enum Control
	{
		RENDER_DISTANCE,
		FPS_OVERLAY,
		KEYBOARD,
		MOVEMENT,
		DONE,
		CONTROL_COUNT
	};

	OptionsPanel();

	/* True when Done or Esc was pressed. */
	bool update(const MenuCanvas::MenuInput &in, const MenuCanvas &canvas);
	/* `overlay` leaves the world visible behind the buttons. */
	void render(MenuCanvas &c, bool overlay) const;
	static void control_rect(int control, int *x, int *y, int *w);
	void reset();

  private:
	MenuCanvas::MenuInput input_;
	bool dragging_;
	int pending_distance_;

	static int distance_from_fraction(float fraction);
	static float fraction_from_distance(int distance);
};

#endif
