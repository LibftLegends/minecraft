#include "../../src/inventory/InventoryScreenModel.hpp"
#include "../../Libft/Modules/Game/game_equipment.hpp"
#include "../../src/inventory/ItemNames.hpp"
#include <algorithm>
#include <new>

uint32_t InventoryScreenBuilder::equipment_slot_for_game_slot(
	int32_t game_slot) noexcept
{
	if (game_slot == EQUIP_WEAPON)
		return (MINECRAFT_EQUIPMENT_MAIN_HAND);
	if (game_slot == EQUIP_OFF_HAND)
		return (MINECRAFT_EQUIPMENT_OFF_HAND);
	if (game_slot == EQUIP_HEAD)
		return (MINECRAFT_EQUIPMENT_HEAD);
	if (game_slot == EQUIP_CHEST)
		return (MINECRAFT_EQUIPMENT_CHEST);
	if (game_slot == EQUIP_LEGS)
		return (MINECRAFT_EQUIPMENT_LEGS);
	if (game_slot == EQUIP_FEET)
		return (MINECRAFT_EQUIPMENT_FEET);
	return (0U);
}

namespace
{
	static bool same_group(const game_crafting_missing_ingredient &left,
		const game_crafting_missing_ingredient &right)
	{
		ft_size_t index = 0U;

		if (left.rarity != right.rarity
			|| left.alternative_count != right.alternative_count
			|| left.required_units != right.required_units)
			return (false);
		while (index < left.alternative_count)
		{
			if (left.alternative_item_ids[index]
				!= right.alternative_item_ids[index])
				return (false);
			++index;
		}
		return (true);
	}

	static int32_t fill_item_rows(const MinecraftItemCatalog &items,
		const game_inventory_snapshot &snapshot, InventoryScreenModel &model)
	{
		for (const game_inventory_item_snapshot &entry : snapshot.items)
		{
			InventoryScreenItem row = {};
			MinecraftEquipmentRule rule = {};
			uint32_t block_id = 0U;

			if (entry.stack_size <= 0)
				continue ;
			row.slot = entry.slot;
			row.item_id = entry.item_id;
			row.quantity = entry.stack_size;
			if (items.resolve_equipment_rule(entry.item_id, &rule)
				== FT_ERR_SUCCESS)
				row.equipment_slot = static_cast<uint32_t>(rule.slot);
			if (items.resolve_placed_block_item(entry.item_id, &block_id)
				== FT_ERR_SUCCESS)
				row.block_id = block_id;
			else if (entry.item_id >= MinecraftItemCatalog::BLOCK_ITEM_ID_BASE
				&& entry.item_id < MinecraftItemCatalog::BLOCK_ITEM_ID_BASE
					+ static_cast<int32_t>(VOXEL_BUILTIN_BLOCK_COUNT))
			{
				MinecraftBlockItemRule block_rule = {};
				const uint32_t candidate = static_cast<uint32_t>(
					entry.item_id - MinecraftItemCatalog::BLOCK_ITEM_ID_BASE);

				if (items.resolve_block_item_rule(candidate, &block_rule)
						== FT_ERR_SUCCESS
					&& block_rule.item_id == entry.item_id
					&& (block_rule.policy == MINECRAFT_BLOCK_ACQUISITION_SELF_ITEM
						|| block_rule.policy
							== MINECRAFT_BLOCK_ACQUISITION_OTHER_ITEM))
					row.block_id = candidate;
			}
			model.items.push_back(row);
		}
		std::sort(model.items.begin(), model.items.end(),
			[](const InventoryScreenItem &left, const InventoryScreenItem &right)
			{ return (left.slot < right.slot); });
		return (FT_ERR_SUCCESS);
	}

	static void fill_ingredients(InventoryScreenRecipe &recipe,
		const std::vector<MinecraftRecipeMissingGroup> &all_groups,
		const std::vector<MinecraftRecipeMissingGroup> &live_groups)
	{
		std::vector<bool> used(live_groups.size(), false);

		for (const MinecraftRecipeMissingGroup &group : all_groups)
		{
			InventoryScreenIngredient ingredient;
			size_t index = 0U;

			if (group.recipe_id != recipe.recipe_id)
				continue ;
			ingredient.name = ItemNames::group_name(
				group.ingredient.alternative_item_ids,
				static_cast<size_t>(group.ingredient.alternative_count));
			ingredient.required = group.ingredient.required_units;
			ingredient.available = ingredient.required;
			while (index < live_groups.size())
			{
				if (!used[index]
					&& live_groups[index].recipe_id == recipe.recipe_id
					&& same_group(live_groups[index].ingredient,
						group.ingredient))
				{
					used[index] = true;
					ingredient.available =
						live_groups[index].ingredient.available_units;
					break ;
				}
				++index;
			}
			recipe.ingredients.push_back(ingredient);
		}
	}

	static int32_t fill_station_recipes(const MinecraftRecipeCatalog &recipes,
		const game_inventory &inventory, const game_inventory &empty_inventory,
		MinecraftRecipeCatalog::StationId station,
		InventoryScreenModel &model)
	{
		std::vector<MinecraftRecipeQueryEntry> live_entries;
		std::vector<MinecraftRecipeMissingGroup> live_missing;
		std::vector<MinecraftRecipeQueryEntry> all_entries;
		std::vector<MinecraftRecipeMissingGroup> all_missing;
		int32_t result;

		result = recipes.query_recipes(inventory, 0U, station, 1, live_entries,
			live_missing);
		if (result == FT_ERR_SUCCESS)
			result = recipes.query_recipes(empty_inventory, 0U, station, 1,
				all_entries, all_missing);
		if (result != FT_ERR_SUCCESS)
			return (result);
		for (const MinecraftRecipeQueryEntry &entry : live_entries)
		{
			InventoryScreenRecipe recipe = {};

			if (entry.status.found != FT_TRUE
				|| entry.status.station_available != FT_TRUE
				|| entry.known != FT_TRUE
				|| entry.output.primary.item_id <= 0)
				continue ;
			recipe.recipe_id = entry.recipe_id;
			recipe.station_id = static_cast<uint32_t>(station);
			recipe.output_item_id = entry.output.primary.item_id;
			recipe.output_quantity = entry.output.primary.quantity;
			recipe.craftable = entry.status.craftable == FT_TRUE;
			fill_ingredients(recipe, all_missing, live_missing);
			model.recipes.push_back(recipe);
		}
		return (FT_ERR_SUCCESS);
	}
}

int32_t InventoryScreenBuilder::build(const MinecraftRecipeCatalog &recipes,
	const MinecraftItemCatalog &items, const game_inventory &inventory,
	const std::vector<game_inventory_item_snapshot> &equipment,
	bool workbench_nearby, uint32_t selected_block_id,
	InventoryScreenModel &model_out) noexcept
{
	InventoryScreenModel staged = {};
	game_inventory_snapshot snapshot = {};
	game_inventory empty_inventory;
	int32_t result;

	result = inventory.get_snapshot(snapshot);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = empty_inventory.initialize(1U, 1);
	if (result != FT_ERR_SUCCESS)
		return (result);
	try
	{
		staged.workbench_nearby = workbench_nearby;
		staged.selected_block_id = selected_block_id;
		staged.weight = snapshot.current_weight;
		staged.weight_limit = snapshot.weight_limit;
		result = fill_item_rows(items, snapshot, staged);
		for (const game_inventory_item_snapshot &worn : equipment)
		{
			InventoryScreenEquipment row = {};

			row.slot = InventoryScreenBuilder::equipment_slot_for_game_slot(
				worn.slot);
			row.item_id = worn.item_id;
			if (row.slot != 0U && worn.item_id > 0)
				staged.equipment.push_back(row);
		}
		if (result == FT_ERR_SUCCESS)
			result = fill_station_recipes(recipes, inventory, empty_inventory,
				MinecraftRecipeCatalog::HAND_STATION_ID, staged);
		if (result == FT_ERR_SUCCESS && workbench_nearby)
			result = fill_station_recipes(recipes, inventory, empty_inventory,
				MinecraftRecipeCatalog::WORKBENCH_STATION_ID, staged);
	}
	catch (const std::bad_alloc &)
	{
		result = FT_ERR_NO_MEMORY;
	}
	(void)empty_inventory.destroy();
	if (result != FT_ERR_SUCCESS)
		return (result);
	model_out = std::move(staged);
	return (FT_ERR_SUCCESS);
}
