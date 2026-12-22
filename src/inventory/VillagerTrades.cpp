#include "VillagerTrades.hpp"
#include "MinecraftItemCatalog.hpp"
#include "../../Libft/Modules/Voxel/voxel_types.hpp"

namespace
{
	static int32_t block_item(uint32_t block_id) noexcept
	{
		return (MinecraftItemCatalog::BLOCK_ITEM_ID_BASE
			+ static_cast<int32_t>(block_id));
	}
}

const char *VillagerTrades::trade_name(uint32_t trade) noexcept
{
	static const char *const NAMES[TRADE_COUNT] = {"Farmer", "Librarian",
		"Blacksmith", "Mason"};

	return (NAMES[trade % TRADE_COUNT]);
}

int32_t VillagerTrades::execute(game_inventory &inventory,
	const MinecraftItemCatalog &items, const VillagerTrade &offer,
	uint64_t request_id) noexcept
{
	game_inventory_snapshot before = {};
	game_inventory_quantity_result removed = {};
	ft_sharedptr<game_item> reward;
	uint64_t revision = 0U;
	int32_t result;

	if (offer.give_quantity <= 0 || offer.get_quantity <= 0 || request_id == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	if (inventory.count_item(offer.give_item) < offer.give_quantity)
		return (FT_ERR_NOT_FOUND);
	result = inventory.get_snapshot(before);
	if (result == FT_ERR_SUCCESS)
		result = inventory.get_revision(&revision);
	if (result == FT_ERR_SUCCESS)
		result = items.create_item(offer.get_item, offer.get_quantity, &reward);
	if (result == FT_ERR_SUCCESS)
		result = inventory.remove_item_quantity(offer.give_item,
			offer.give_quantity, revision, 0x54524144454C4F4CULL, request_id,
			&removed);
	if (result == FT_ERR_SUCCESS)
		result = inventory.add_item(reward);
	if (result != FT_ERR_SUCCESS)
	{
		(void)inventory.restore_snapshot(before);
		return (result);
	}
	return (FT_ERR_SUCCESS);
}

void VillagerTrades::offers_for(uint32_t trade, std::vector<VillagerTrade> *out)
{
	const int32_t emerald = MinecraftItemCatalog::EMERALD_MATERIAL_ITEM_ID;

	if (out == nullptr)
		return ;
	out->clear();
	switch (trade % TRADE_COUNT)
	{
		case 0U:
			out->push_back({MinecraftItemCatalog::WHEAT_ITEM_ID, 20, emerald, 1});
			out->push_back({emerald, 1, MinecraftItemCatalog::BREAD_ITEM_ID, 4});
			out->push_back({emerald, 1, MinecraftItemCatalog::APPLE_ITEM_ID, 5});
			out->push_back({emerald, 1,
				MinecraftItemCatalog::COOKED_BEEF_ITEM_ID, 3});
			break ;
		case 1U:
			out->push_back({MinecraftItemCatalog::PAPER_SHEET_ITEM_ID, 12,
				emerald, 1});
			out->push_back({MinecraftItemCatalog::PAPER_REED_FIBER_ITEM_ID, 14,
				emerald, 1});
			out->push_back({emerald, 3, block_item(VOXEL_GENERATOR_BOOKSHELF_BLOCK),
				1});
			out->push_back({emerald, 1, MinecraftItemCatalog::DARK_INK_ITEM_ID, 2});
			break ;
		case 2U:
			out->push_back({MinecraftItemCatalog::COAL_ITEM_ID, 15, emerald, 1});
			out->push_back({MinecraftItemCatalog::IRON_BAR_ITEM_ID, 4, emerald, 1});
			out->push_back({emerald, 1, MinecraftItemCatalog::ARROW_ITEM_ID, 12});
			out->push_back({emerald, 2, MinecraftItemCatalog::IRON_BAR_ITEM_ID, 3});
			break ;
		default:
			out->push_back({block_item(VOXEL_GENERATOR_STONE_BLOCK), 20, emerald, 1});
			out->push_back({emerald, 1, block_item(VOXEL_GENERATOR_GLASS_BLOCK), 4});
			out->push_back({emerald, 1,
				block_item(VOXEL_GENERATOR_COBBLESTONE_BLOCK), 16});
			out->push_back({emerald, 2, block_item(VOXEL_GENERATOR_TORCH_BLOCK), 8});
			break ;
	}
}
