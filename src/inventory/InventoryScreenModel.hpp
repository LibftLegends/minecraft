#ifndef INVENTORY_SCREEN_MODEL_HPP
# define INVENTORY_SCREEN_MODEL_HPP

# include "../../Libft/Modules/Game/game_inventory.hpp"
# include "../../src/crafting/MinecraftRecipeCatalog.hpp"
# include "../../src/inventory/MinecraftItemCatalog.hpp"
# include <cstdint>
# include <string>
# include <vector>

/* Everything the inventory and crafting screen shows, copied out of the game
 * so the screen never touches live state. */
struct InventoryScreenItem
{
	int32_t slot;
	int32_t item_id;
	int32_t quantity;
	/* A MinecraftEquipmentSlot, or 0 when the item cannot be worn or held. */
	uint32_t equipment_slot;
	/* The block that using the item places, or 0. */
	uint32_t block_id;
};

struct InventoryScreenEquipment
{
	uint32_t slot;
	int32_t item_id;
};

struct InventoryScreenIngredient
{
	std::string name;
	int32_t required;
	int32_t available;
};

struct InventoryScreenRecipe
{
	uint32_t recipe_id;
	uint32_t station_id;
	int32_t output_item_id;
	int32_t output_quantity;
	bool craftable;
	std::vector<InventoryScreenIngredient> ingredients;
};

struct InventoryScreenModel
{
	std::vector<InventoryScreenItem> items;
	std::vector<InventoryScreenEquipment> equipment;
	std::vector<InventoryScreenRecipe> recipes;
	bool workbench_nearby;
	uint32_t selected_block_id;
	int32_t weight;
	int32_t weight_limit;
};

/* One thing the player asked for on the screen. */
struct InventoryScreenRequest
{
	enum Kind
	{
		NONE = 0,
		CRAFT,
		EQUIP,
		UNEQUIP,
		SELECT_BLOCK,
		CLOSE
	};
	Kind kind;
	uint32_t recipe_id;
	uint32_t station_id;
	int32_t inventory_slot;
	uint32_t equipment_slot;
	uint32_t block_id;
};

class InventoryScreenBuilder
{
  public:
	/* Builds the model from the live inventory and the worn equipment. The
	 * hand recipes are always listed; the workbench recipes only while one is
	 * in reach. Recipes the player has not discovered are left out. */
	static int32_t build(const MinecraftRecipeCatalog &recipes,
		const MinecraftItemCatalog &items, const game_inventory &inventory,
		const std::vector<game_inventory_item_snapshot> &equipment,
		bool workbench_nearby, uint32_t selected_block_id,
		InventoryScreenModel &model_out) noexcept;
	/* The equipment slot (MinecraftEquipmentSlot) holding a game_equipment_slot
	 * value, or 0 for unknown values. */
	static uint32_t equipment_slot_for_game_slot(int32_t game_slot) noexcept;

  private:
	InventoryScreenBuilder();
	InventoryScreenBuilder(const InventoryScreenBuilder &other);
	~InventoryScreenBuilder();
	InventoryScreenBuilder &operator=(const InventoryScreenBuilder &other);
};

#endif
