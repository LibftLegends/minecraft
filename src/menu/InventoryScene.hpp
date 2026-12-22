#ifndef INVENTORYSCENE_HPP
# define INVENTORYSCENE_HPP

# include "../../src/inventory/InventoryScreenModel.hpp"
# include "../../src/menu/MenuScene.hpp"
# include <string>

/* The inventory and crafting screen: what is worn, what is carried, and the
 * recipes that can be made by hand or at a workbench in reach. The scene only
 * shows a copy of the game state (set_model) and records what the player asks
 * for (take_request); the game carries it out and sends a fresh copy. */
class InventoryScene : public MenuScene
{
  public:
	struct					Layout
	{
		static const int	X;
		static const int	Y;
		static const int	W;
		static const int	H;
		static const int	ROW_H;
		static const int	WORN_X;
		static const int	PACK_X;
		static const int	RECIPE_X;
		static const int	LIST_Y;
		static const int	PACK_W;
		static const int	RECIPE_W;
		static const int	PACK_ROWS;
		static const int	RECIPE_ROWS;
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
	/* Recipes in the order they are listed: the craftable ones first. */
	const std::vector<size_t> &recipe_order() const;

  private:
	InventoryScreenModel model_;
	std::vector<size_t> recipe_order_;
	int pack_page_;
	int recipe_page_;
	uint32_t selected_recipe_id_;
	uint32_t selected_recipe_station_;
	bool request_ready_;
	bool close_;
	InventoryScreenRequest request_;
	std::string message_;

	void rebuild_order();
	int pack_page_count() const;
	int recipe_page_count() const;
	const InventoryScreenRecipe *selected_recipe() const;
	void queue(const InventoryScreenRequest &request);
	void update_worn(const MenuCanvas::MenuInput &in, MenuController &ctl);
	void update_pack(const MenuCanvas::MenuInput &in, MenuController &ctl);
	void update_recipes(const MenuCanvas::MenuInput &in, MenuController &ctl);
	void render_worn(MenuCanvas &c) const;
	void render_pack(MenuCanvas &c) const;
	void render_recipes(MenuCanvas &c) const;
	void render_detail(MenuCanvas &c) const;
};

#endif
