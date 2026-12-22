#include "../../src/inventory/ItemNames.hpp"
#include "../../Libft/Modules/Voxel/voxel_api.hpp"
#include "../../src/inventory/MinecraftItemCatalog.hpp"
#include <cctype>
#include <cstdio>

namespace
{
	struct ItemNameRow
	{
		int32_t item_id;
		const char *name;
	};

	static const ItemNameRow ITEM_NAME_ROWS[] =
	{
		{MinecraftItemCatalog::EMPTY_BUCKET_ITEM_ID, "Empty bucket"},
		{MinecraftItemCatalog::WATER_BUCKET_ITEM_ID, "Water bucket"},
		{MinecraftItemCatalog::LAVA_BUCKET_ITEM_ID, "Lava bucket"},
		{MinecraftItemCatalog::MAGICAL_DUST_ITEM_ID, "Magical dust"},
		{MinecraftItemCatalog::OAK_PLANKS_ITEM_ID, "Oak planks"},
		{MinecraftItemCatalog::PINE_PLANKS_ITEM_ID, "Pine planks"},
		{MinecraftItemCatalog::BIRCH_PLANKS_ITEM_ID, "Birch planks"},
		{MinecraftItemCatalog::STICKS_ITEM_ID, "Sticks"},
		{MinecraftItemCatalog::WORKBENCH_ITEM_ID, "Workbench"},
		{MinecraftItemCatalog::FURNACE_ITEM_ID, "Furnace"},
		{MinecraftItemCatalog::CHEST_ITEM_ID, "Chest"},
		{MinecraftItemCatalog::LADDER_ITEM_ID, "Ladder"},
		{MinecraftItemCatalog::TRAPDOOR_ITEM_ID, "Trapdoor"},
		{MinecraftItemCatalog::SANDSTONE_ITEM_ID, "Sandstone"},
		{MinecraftItemCatalog::BOAT_ITEM_ID, "Boat"},
		{MinecraftItemCatalog::PAPER_MILL_ITEM_ID, "Paper mill"},
		{MinecraftItemCatalog::BINDER_ITEM_ID, "Binder"},
		{MinecraftItemCatalog::PAPER_REED_FIBER_ITEM_ID, "Paper reed fiber"},
		{MinecraftItemCatalog::PAPER_SHEET_ITEM_ID, "Paper sheet"},
		{MinecraftItemCatalog::CARD_STOCK_ITEM_ID, "Card stock"},
		{MinecraftItemCatalog::DARK_INK_ITEM_ID, "Dark ink"},
		{MinecraftItemCatalog::COLORED_INK_ITEM_ID, "Colored ink"},
		{MinecraftItemCatalog::RED_PIGMENT_ITEM_ID, "Red pigment"},
		{MinecraftItemCatalog::YELLOW_PIGMENT_ITEM_ID, "Yellow pigment"},
		{MinecraftItemCatalog::ADVANCED_INK_ITEM_ID, "Advanced ink"},
		{MinecraftItemCatalog::IRON_BAR_ITEM_ID, "Iron bar"},
		{MinecraftItemCatalog::GOLD_BAR_ITEM_ID, "Gold bar"},
		{MinecraftItemCatalog::COPPER_BAR_ITEM_ID, "Copper bar"},
		{MinecraftItemCatalog::DIAMOND_MATERIAL_ITEM_ID, "Diamond"},
		{MinecraftItemCatalog::EMERALD_MATERIAL_ITEM_ID, "Emerald"},
		{MinecraftItemCatalog::COAL_ITEM_ID, "Coal"},
		{MinecraftItemCatalog::WHEAT_ITEM_ID, "Wheat"},
		{MinecraftItemCatalog::SEEDS_ITEM_ID, "Seeds"},
		{MinecraftItemCatalog::BREAD_ITEM_ID, "Bread"},
		{MinecraftItemCatalog::APPLE_ITEM_ID, "Apple"},
		{MinecraftItemCatalog::PEAR_ITEM_ID, "Pear"},
		{MinecraftItemCatalog::RAW_BEEF_ITEM_ID, "Raw beef"},
		{MinecraftItemCatalog::COOKED_BEEF_ITEM_ID, "Cooked beef"},
		{MinecraftItemCatalog::RAW_PORK_ITEM_ID, "Raw pork"},
		{MinecraftItemCatalog::COOKED_PORK_ITEM_ID, "Cooked pork"},
		{MinecraftItemCatalog::RAW_CHICKEN_ITEM_ID, "Raw chicken"},
		{MinecraftItemCatalog::COOKED_CHICKEN_ITEM_ID, "Cooked chicken"},
		{MinecraftItemCatalog::RAW_MUTTON_ITEM_ID, "Raw mutton"},
		{MinecraftItemCatalog::COOKED_MUTTON_ITEM_ID, "Cooked mutton"},
		{MinecraftItemCatalog::WOOL_ITEM_ID, "Wool"},
		{MinecraftItemCatalog::LEATHER_ITEM_ID, "Leather"},
		{MinecraftItemCatalog::FEATHER_ITEM_ID, "Feather"},
		{MinecraftItemCatalog::EGG_ITEM_ID, "Egg"},
		{MinecraftItemCatalog::PLANT_FIBER_ITEM_ID, "Plant fiber"},
		{MinecraftItemCatalog::ROTTEN_FLESH_ITEM_ID, "Rotten flesh"},
		{MinecraftItemCatalog::BONE_ITEM_ID, "Bone"},
		{MinecraftItemCatalog::GUNPOWDER_ITEM_ID, "Gunpowder"},
		{MinecraftItemCatalog::STRING_ITEM_ID, "String"},
		{MinecraftItemCatalog::SPIDER_EYE_ITEM_ID, "Spider eye"},
		{MinecraftItemCatalog::WOOD_HOE_ITEM_ID, "Wooden hoe"},
		{MinecraftItemCatalog::WOOD_PICKAXE_ITEM_ID, "Wooden pickaxe"},
		{MinecraftItemCatalog::STONE_PICKAXE_ITEM_ID, "Stone pickaxe"},
		{MinecraftItemCatalog::IRON_PICKAXE_ITEM_ID, "Iron pickaxe"},
		{MinecraftItemCatalog::GOLD_PICKAXE_ITEM_ID, "Gold pickaxe"},
		{MinecraftItemCatalog::COPPER_PICKAXE_ITEM_ID, "Copper pickaxe"},
		{MinecraftItemCatalog::DIAMOND_PICKAXE_ITEM_ID, "Diamond pickaxe"},
		{MinecraftItemCatalog::WOOD_AXE_ITEM_ID, "Wooden axe"},
		{MinecraftItemCatalog::STONE_AXE_ITEM_ID, "Stone axe"},
		{MinecraftItemCatalog::IRON_AXE_ITEM_ID, "Iron axe"},
		{MinecraftItemCatalog::GOLD_AXE_ITEM_ID, "Gold axe"},
		{MinecraftItemCatalog::COPPER_AXE_ITEM_ID, "Copper axe"},
		{MinecraftItemCatalog::DIAMOND_AXE_ITEM_ID, "Diamond axe"},
		{MinecraftItemCatalog::WOOD_SWORD_ITEM_ID, "Wooden sword"},
		{MinecraftItemCatalog::STONE_SWORD_ITEM_ID, "Stone sword"},
		{MinecraftItemCatalog::IRON_SWORD_ITEM_ID, "Iron sword"},
		{MinecraftItemCatalog::GOLD_SWORD_ITEM_ID, "Gold sword"},
		{MinecraftItemCatalog::COPPER_SWORD_ITEM_ID, "Copper sword"},
		{MinecraftItemCatalog::DIAMOND_SWORD_ITEM_ID, "Diamond sword"},
		{MinecraftItemCatalog::BOW_ITEM_ID, "Bow"},
		{MinecraftItemCatalog::ARROW_ITEM_ID, "Arrow"},
		{MinecraftItemCatalog::SHIELD_ITEM_ID, "Shield"},
		{MinecraftItemCatalog::STAFF_ITEM_ID, "Staff"},
		{MinecraftItemCatalog::CLOTH_HELMET_ITEM_ID, "Cloth helmet"},
		{MinecraftItemCatalog::CLOTH_CHESTPLATE_ITEM_ID, "Cloth chestplate"},
		{MinecraftItemCatalog::CLOTH_LEGGINGS_ITEM_ID, "Cloth leggings"},
		{MinecraftItemCatalog::CLOTH_BOOTS_ITEM_ID, "Cloth boots"},
		{MinecraftItemCatalog::LEATHER_HELMET_ITEM_ID, "Leather helmet"},
		{MinecraftItemCatalog::LEATHER_CHESTPLATE_ITEM_ID, "Leather chestplate"},
		{MinecraftItemCatalog::LEATHER_LEGGINGS_ITEM_ID, "Leather leggings"},
		{MinecraftItemCatalog::LEATHER_BOOTS_ITEM_ID, "Leather boots"},
		{MinecraftItemCatalog::IRON_HELMET_ITEM_ID, "Iron helmet"},
		{MinecraftItemCatalog::IRON_CHESTPLATE_ITEM_ID, "Iron chestplate"},
		{MinecraftItemCatalog::IRON_LEGGINGS_ITEM_ID, "Iron leggings"},
		{MinecraftItemCatalog::IRON_BOOTS_ITEM_ID, "Iron boots"},
		{MinecraftItemCatalog::BIOME_EXCLUSION_CARD_ITEM_ID, "Biome exclusion card"},
		{MinecraftItemCatalog::DEEP_SEAM_CARD_ITEM_ID, "Deep seam card"},
		{MinecraftItemCatalog::VILLAGE_CHARTER_CARD_ITEM_ID, "Village charter card"},
		{MinecraftItemCatalog::SURFACE_MAGMA_CARD_ITEM_ID, "Surface magma card"},
		{MinecraftItemCatalog::DOUBLE_DRAFT_CARD_ITEM_ID, "Double draft card"},
		{MinecraftItemCatalog::BIOME_COMPASS_CARD_ITEM_ID, "Biome compass card"},
		{MinecraftItemCatalog::SURVEYORS_REACH_CARD_ITEM_ID, "Surveyor's reach card"},
		{MinecraftItemCatalog::VOLCANO_MARK_CARD_ITEM_ID, "Volcano mark card"},
		{MinecraftItemCatalog::ULTIMATE_GREED_CARD_ITEM_ID, "Ultimate greed card"},
		{MinecraftItemCatalog::BIOME_RUPTURE_CARD_ITEM_ID, "Biome rupture card"},
		{MinecraftItemCatalog::ORE_OVERGROWTH_CARD_ITEM_ID, "Ore overgrowth card"},
		{MinecraftItemCatalog::SHIPWRECK_CHART_CARD_ITEM_ID, "Shipwreck chart card"},
		{MinecraftItemCatalog::RUINED_VILLAGE_RELIC_CARD_ITEM_ID, "Ruined village relic card"},
		{MinecraftItemCatalog::UNSTABLE_CATALYST_CARD_ITEM_ID, "Unstable catalyst card"},
		{MinecraftItemCatalog::DESERT_PYRAMID_SEAL_CARD_ITEM_ID, "Desert pyramid seal card"},
		{MinecraftItemCatalog::ANCIENT_CANOPY_SEAL_CARD_ITEM_ID, "Ancient canopy seal card"},
		{MinecraftItemCatalog::SPIDER_NEST_SEAL_CARD_ITEM_ID, "Spider nest seal card"},
		{MinecraftItemCatalog::VOLATILE_STABILIZER_CARD_ITEM_ID, "Volatile stabilizer card"},
		{MinecraftItemCatalog::CARD_PRESS_ITEM_ID, "Card press"},
		{MinecraftItemCatalog::WORLD_LOOM_ITEM_ID, "World loom"},
		{MinecraftItemCatalog::FORTUNES_DRAW_CARD_ITEM_ID, "Fortune's draw card"}
	};
}

std::string ItemNames::block_display_name(uint32_t block_id)
{
	const char *raw = voxel_get_block_name(block_id);
	std::string name;
	size_t index = 0U;

	if (raw == nullptr)
		return (std::string());
	while (raw[index] != '\0' && raw[index] != ':')
		++index;
	if (raw[index] == ':')
		++index;
	else
		index = 0U;
	while (raw[index] != '\0')
	{
		name.push_back(raw[index] == '_' ? ' ' : raw[index]);
		++index;
	}
	if (!name.empty())
		name[0] = static_cast<char>(std::toupper(
			static_cast<unsigned char>(name[0])));
	return (name);
}

std::string ItemNames::name_for(int32_t item_id)
{
	size_t index = 0U;
	const size_t count = sizeof(ITEM_NAME_ROWS) / sizeof(ITEM_NAME_ROWS[0]);
	char buffer[32];

	while (index < count)
	{
		if (ITEM_NAME_ROWS[index].item_id == item_id)
			return (std::string(ITEM_NAME_ROWS[index].name));
		++index;
	}
	if (item_id >= MinecraftItemCatalog::BLOCK_ITEM_ID_BASE
		&& item_id < MinecraftItemCatalog::BLOCK_ITEM_ID_BASE + 100000)
	{
		const std::string block_name = block_display_name(
			static_cast<uint32_t>(item_id
				- MinecraftItemCatalog::BLOCK_ITEM_ID_BASE));
		if (!block_name.empty())
			return (block_name);
	}
	std::snprintf(buffer, sizeof(buffer), "Item %d", item_id);
	return (std::string(buffer));
}

std::string ItemNames::group_name(const int32_t *item_ids, size_t count)
{
	size_t index;
	bool all_planks;
	bool all_logs;

	if (item_ids == nullptr || count == 0U)
		return (std::string("Anything"));
	if (count == 1U)
		return (name_for(item_ids[0]));
	all_planks = true;
	all_logs = true;
	index = 0U;
	while (index < count)
	{
		const std::string name = name_for(item_ids[index]);
		if (name.size() < 6U || name.compare(name.size() - 6U, 6U, "planks") != 0)
			all_planks = false;
		if (name.size() < 3U || name.compare(name.size() - 3U, 3U, "log") != 0)
			all_logs = false;
		++index;
	}
	if (all_planks)
		return (std::string("Any planks"));
	if (all_logs)
		return (std::string("Any log"));
	return (name_for(item_ids[0]) + " or similar");
}
