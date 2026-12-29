#ifndef CRAFTING_GRID_HPP
# define CRAFTING_GRID_HPP

# include "../../src/crafting/MinecraftRecipeCatalog.hpp"
# include <cstdint>
# include <string>
# include <vector>

/*
 * Minecraft's crafting grid on top of the game's recipes. The recipe
 * catalogue only knows ingredient counts; this adds Minecraft's shapes (a
 * pickaxe is three material across the top over two sticks, a ladder an H
 * of sticks, ...), which may be mirrored left to right. Recipes Minecraft
 * does not have match shapelessly: any arrangement of the right items.
 *
 * In the 2 by 2 inventory grid only hand recipes that fit are made; the 3 by
 * 3 grid of a crafting table also makes the workbench recipes.
 */
class CraftingGrid
{
  public:
	struct Match
	{
		uint32_t recipe_id;
		uint32_t station_id;
		int32_t output_item_id;
		int32_t output_quantity;
	};

	CraftingGrid();

	/* Reads every hand and workbench recipe out of the catalogue. */
	int32_t initialize(const MinecraftRecipeCatalog &recipes) noexcept;
	bool is_initialized() const;
	/* `cells` holds 9 item ids, row by row, 0 for empty; only the top-left
	 * `width` by `width` cells are used. Returns false when nothing
	 * matches. */
	bool match(const int32_t cells[9], int width, Match *match_out) const;
	/* For the validator: recipes whose shape disagrees with their counts. */
	const std::vector<std::string> &problems() const;

  private:
	struct Group
	{
		std::vector<int32_t> items;
		int32_t required;
	};

	struct Recipe
	{
		uint32_t recipe_id;
		uint32_t station_id;
		int32_t output_item_id;
		int32_t output_quantity;
		std::vector<Group> groups;
		/* Empty when shapeless; else rows of keys into `key_groups`. */
		std::vector<std::string> shape;
		std::vector<std::pair<char, int>> key_groups;
	};

	std::vector<Recipe> _recipes;
	std::vector<std::string> _problems;
	bool _initialized;

	static bool shaped_match(const Recipe &recipe, const int32_t *cells,
		int width, int height);
	static bool shapeless_match(const Recipe &recipe,
		const std::vector<int32_t> &items);
	void apply_shapes();
};

#endif
