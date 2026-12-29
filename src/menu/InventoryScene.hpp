#ifndef INVENTORYSCENE_HPP
# define INVENTORYSCENE_HPP

# include "../../src/inventory/InventoryScreenModel.hpp"
# include "../../src/menu/MenuScene.hpp"
# include <chrono>
# include <string>
# include <vector>

/*
 * Minecraft's inventory screen (2 by 2 crafting grid, armour, 27 + 9 slots)
 * and crafting table screen (3 by 3 grid, 27 + 9 slots), with Minecraft's
 * mouse controls:
 *   left click   pick up / put down / merge / swap a stack
 *   right click  pick up half / put down one
 *   shift click  move a stack between the hotbar and the rows, or out of
 *                the grid; on the result, craft as many as possible
 *   drag         spread the held stack evenly (left) or one each (right)
 *   double click gather that item onto the cursor
 *   1 to 9       swap the slot under the mouse with that hotbar slot
 *   E or Esc     close (the grid and the cursor go back to the inventory)
 * The scene works on a copy of the game's layout and sends every change to
 * the game (take_request), which answers with a fresh model.
 */
class InventoryScene : public MenuScene
{
  public:
	/* Minecraft's GUI is 176 by 166 pixels, drawn 3 times larger. */
	struct					Layout
	{
		static const int	SCALE;
		static const int	GUI_W;
		static const int	GUI_H;
		static const int	X;
		static const int	Y;
	};

	/* What is under the mouse. */
	struct Target
	{
		enum Kind
		{
			NONE,
			SLOT,
			GRID,
			RESULT,
			ARMOR,
			OUTSIDE
		};
		Kind kind;
		int index;
	};

	InventoryScene();
	InventoryScene(const InventoryScene &other);
	~InventoryScene() override;
	InventoryScene &operator=(const InventoryScene &other);

	void on_enter() override;
	void update(const MenuCanvas::MenuInput &in, MenuController &ctl) override;
	void render(MenuCanvas &c) const override;

	void set_model(const InventoryScreenModel &model);
	void set_message(const std::string &message);
	bool take_request(InventoryScreenRequest &request_out);
	bool wants_close() const;
	void clear_close();
	const InventoryScreenModel &model() const;

	/* Screen position (canvas pixels, top-left of the 16 by 16 item area)
	 * of a target; false when it is not on this screen. */
	bool target_position(const Target &target, int *x_out, int *y_out) const;
	Target target_at(int x, int y) const;

  private:
	InventoryScreenModel model_;
	bool request_ready_;
	bool close_;
	InventoryScreenRequest request_;
	std::string message_;
	int mouse_x_;
	int mouse_y_;
	/* Dragging a held stack over several slots. */
	bool dragging_;
	bool drag_right_;
	std::vector<Target> drag_targets_;
	/* Double clicks. */
	Target last_click_;
	std::chrono::steady_clock::time_point last_click_time_;

	void queue(const InventoryScreenRequest &request);
	void queue_layout();
	void finish_drag();
	void render_slot(MenuCanvas &c, int x, int y) const;
	void render_item(MenuCanvas &c, int x, int y, const ItemStack &stack) const;
	void render_tooltip(MenuCanvas &c) const;
	void render_panel(MenuCanvas &c) const;
};

#endif
