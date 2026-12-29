#include "../../src/app/GameSession.hpp"
#include "../../src/app/GameSessionPersistence.hpp"
#include "../../src/app/GameSessionEntityState.hpp"
#include "../../src/entities/WorldAnimalSimulation.hpp"
#include "../../src/entities/WorldProjectileSimulation.hpp"
#include "../../src/physics/PlayerGeometry.hpp"
#include "../../src/inventory/MinecraftLootCatalog.hpp"
#include "../../src/transactions/WorldItemPickupTransaction.hpp"
#include "../../src/transactions/WorldItemCraftTransaction.hpp"
#include "../../src/transactions/WorldItemProcessingTransaction.hpp"
#include "../../src/transactions/WorldItemProcessingAdvanceTransaction.hpp"
#include "../../src/transactions/WorldItemCardTransferTransaction.hpp"
#include "../../src/transactions/WorldBlockMiningTransaction.hpp"
#include "../../src/transactions/WorldEquipmentRepairTransaction.hpp"
#include "../../src/transactions/WorldEquipmentLoadoutTransaction.hpp"
#include "../../src/transactions/WorldProjectileLaunchTransaction.hpp"
#include "../../src/entities/ProjectileClock.hpp"
#include "../../src/inventory/VillagerTrades.hpp"
#include "../../src/world/VillageGenerator.hpp"
#include "../../src/transactions/RecipeDiscoveryTransaction.hpp"
#include "../../src/world/WorldRevisionServer.hpp"
#include "../../src/world/WorldRevisionChunkSet.hpp"
#include "../../src/network/ProtocolBoatMoveIntentMessage.hpp"
#include "../../src/network/ProtocolBoatMoveResultMessage.hpp"
#include "../../src/coordinates/WorldCoordinates.hpp"
#include "../../src/diagnostics/RuntimeAnalytics.hpp"
#include "../../Libft/Modules/Encryption/encryption.hpp"
#include "../../Libft/Modules/File/file_utils.hpp"
#include "../../Libft/Modules/RNG/rng.hpp"
#include <cstdlib>
#include <map>
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <utility>
#include <vector>
#if defined(__APPLE__)
# include <mach/mach.h>
# include <mach/task.h>
#endif

const char *GameSession::BIOME_NAMES[5] = {"PLAINS", "HILLS", "DESERT", "SNOW", "MOUNTAINS"};

namespace
{
	/* Minecraft's 20 points: 10 hearts. */
	static const int32_t PLAYER_INITIAL_HIT_POINTS = 20;
	/* Minecraft survival reach for blocks. */
	static const double PLAYER_BLOCK_REACH = BlockInteractor::BLOCK_REACH;
	struct GameSessionWorldRegistryEntry
	{
		uint8_t world_id[32];
	};
	static std::mutex game_session_world_registry_mutex;
	static std::vector<GameSessionWorldRegistryEntry>
		game_session_active_worlds;
	static std::vector<GameSessionWorldRegistryEntry>
		game_session_maintenance_worlds;

	static int32_t game_session_register_world(const uint8_t world_id[32]) noexcept
	{
		if (world_id == nullptr)
			return (FT_ERR_INVALID_ARGUMENT);
		std::lock_guard<std::mutex> lock(game_session_world_registry_mutex);
		for (const GameSessionWorldRegistryEntry &entry
			: game_session_maintenance_worlds)
			if (std::memcmp(entry.world_id, world_id, 32U) == 0)
				return (FT_ERR_INVALID_STATE);
		for (const GameSessionWorldRegistryEntry &entry
			: game_session_active_worlds)
			if (std::memcmp(entry.world_id, world_id, 32U) == 0)
				return (FT_ERR_ALREADY_EXISTS);
		GameSessionWorldRegistryEntry entry = {};
		std::memcpy(entry.world_id, world_id, 32U);
		try
		{
			game_session_active_worlds.push_back(entry);
		}
		catch (const std::bad_alloc &)
		{
			return (FT_ERR_NO_MEMORY);
		}
		return (FT_ERR_SUCCESS);
	}

	static int32_t game_session_unregister_world(
		const uint8_t world_id[32]) noexcept
	{
		if (world_id == nullptr)
			return (FT_ERR_INVALID_ARGUMENT);
		std::lock_guard<std::mutex> lock(game_session_world_registry_mutex);
		for (std::vector<GameSessionWorldRegistryEntry>::iterator it =
			game_session_active_worlds.begin();
			it != game_session_active_worlds.end(); ++it)
			if (std::memcmp(it->world_id, world_id, 32U) == 0)
			{
				game_session_active_worlds.erase(it);
				return (FT_ERR_SUCCESS);
			}
		return (FT_ERR_NOT_FOUND);
	}

	class GameSessionWorldReservationGuard
	{
	  public:
		explicit GameSessionWorldReservationGuard(
			const uint8_t world_id[32]) noexcept
			: result_(game_session_register_world(world_id)), committed_(false)
		{
			std::memcpy(this->world_id_, world_id, 32U);
		}
		~GameSessionWorldReservationGuard()
		{
			if (this->result_ == FT_ERR_SUCCESS && !this->committed_)
				(void)game_session_unregister_world(this->world_id_);
		}
		int32_t result() const noexcept { return (this->result_); }
		void commit() noexcept { this->committed_ = true; }

	  private:
		uint8_t world_id_[32];
		int32_t result_;
		bool committed_;
	};
	static int32_t game_session_validate_revision_actor_ids(
		const std::vector<uint64_t> &actor_ids) noexcept
	{
		std::vector<uint64_t> sorted;
		try
		{
			sorted = actor_ids;
		}
		catch (const std::bad_alloc &)
		{
			return (FT_ERR_NO_MEMORY);
		}
		for (uint64_t actor_id : sorted)
		{
			if (actor_id == 0U)
				return (FT_ERR_INVALID_STATE);
		}
		std::sort(sorted.begin(), sorted.end());
		if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end())
			return (FT_ERR_INVALID_STATE);
		return (FT_ERR_SUCCESS);
	}

	static bool game_session_revision_barrier_blocks_position(
		const World &world, double x, double z) noexcept
	{
		if (!std::isfinite(x) || !std::isfinite(z)
			|| GAME_VOXEL_CHUNK_WIDTH <= 0
			|| GAME_VOXEL_CHUNK_DEPTH <= 0)
			return (true);
		const double chunk_x = std::floor(x / GAME_VOXEL_CHUNK_WIDTH);
		const double chunk_z = std::floor(z / GAME_VOXEL_CHUNK_DEPTH);
		if (chunk_x < std::numeric_limits<int32_t>::min()
			|| chunk_x > std::numeric_limits<int32_t>::max()
			|| chunk_z < std::numeric_limits<int32_t>::min()
			|| chunk_z > std::numeric_limits<int32_t>::max())
			return (true);
		return (world.revision_barrier_blocks_chunk(
			static_cast<int32_t>(chunk_x), static_cast<int32_t>(chunk_z)));
	}

	static const uint64_t DRAW_NOTICE_TRANSACTION_SCOPE =
		0x574F524C44445257ULL;
	static const uint32_t DRAW_NOTICE_TRANSACTION_TYPE = 12U;
	static const uint32_t REGENERATION_HOST_OUTPUT_TRANSACTION_TYPE = 13U;
	static const uint64_t MINIMUM_REVISION_DECISION_TIMEOUT_MS = 1000U;
	static const uint64_t MAXIMUM_REVISION_DECISION_TIMEOUT_MS = 3600000U;
	static const uint64_t RECIPE_RESEARCH_TRANSACTION_SCOPE =
		0x4D43524553454152ULL;
	static const uint32_t RECIPE_RESEARCH_TRANSACTION_TYPE = 14U;
	static const uint32_t RECIPE_RESEARCH_SOURCE_TYPE = 0x52535243U;
	static const int32_t RECIPE_RESEARCH_COST_ITEM_ID =
		MinecraftItemCatalog::CARD_STOCK_ITEM_ID;
	static const uint32_t RECIPE_RESEARCH_COST_QUANTITY = 2U;
	static const uint32_t RECIPE_RESEARCH_V1_PAYLOAD_SIZE = 60U;
	static const uint32_t RECIPE_RESEARCH_PAYLOAD_SIZE = 68U;
	static const uint32_t RECIPE_RESEARCH_RECIPE_IDS[] = {
		MinecraftRecipeCatalog::VOLCANO_MARK_CARD_RECIPE_ID,
		MinecraftRecipeCatalog::ULTIMATE_GREED_CARD_RECIPE_ID,
		MinecraftRecipeCatalog::BIOME_RUPTURE_CARD_RECIPE_ID,
		MinecraftRecipeCatalog::ORE_OVERGROWTH_CARD_RECIPE_ID,
		MinecraftRecipeCatalog::SHIPWRECK_CHART_CARD_RECIPE_ID,
		MinecraftRecipeCatalog::RUINED_VILLAGE_RELIC_CARD_RECIPE_ID,
		MinecraftRecipeCatalog::UNSTABLE_CATALYST_CARD_RECIPE_ID,
		MinecraftRecipeCatalog::DESERT_PYRAMID_SEAL_CARD_RECIPE_ID,
		MinecraftRecipeCatalog::ANCIENT_CANOPY_SEAL_CARD_RECIPE_ID,
		MinecraftRecipeCatalog::SPIDER_NEST_SEAL_CARD_RECIPE_ID,
		MinecraftRecipeCatalog::VOLATILE_STABILIZER_CARD_RECIPE_ID,
		MinecraftRecipeCatalog::FORTUNES_DRAW_CARD_RECIPE_ID};
	static const uint64_t REGENERATION_HOST_OUTPUT_TRANSACTION_SCOPE_SALT =
		0x524547484F53544FULL;

	static uint64_t game_session_regeneration_host_output_scope(
		uint64_t session_id) noexcept
	{
		const uint64_t scope = session_id
			^ REGENERATION_HOST_OUTPUT_TRANSACTION_SCOPE_SALT;
		return (scope == 0U ? REGENERATION_HOST_OUTPUT_TRANSACTION_SCOPE_SALT
			: scope);
	}
	static const uint32_t DRAW_NOTICE_TRANSACTION_VERSION = 1U;
	static const uint32_t DRAW_NOTICE_TRANSACTION_HEADER_BYTES = 32U;
	static const uint32_t DRAW_NOTICE_TRANSACTION_ENTRY_BYTES = 24U;
	static const uint32_t DRAW_NOTICE_TRANSACTION_MAXIMUM_CHUNKS = 64U;
	static int32_t game_session_collect_equipped_instance_ids(
		const game_character &character, std::vector<uint64_t> &instance_ids,
		uint64_t *maximum_instance_id_out) noexcept
	{
		const int32_t equipment_slots[] = {EQUIP_HEAD, EQUIP_CHEST,
			EQUIP_WEAPON, EQUIP_LEGS, EQUIP_FEET, EQUIP_OFF_HAND};
		if (maximum_instance_id_out == nullptr)
			return (FT_ERR_INVALID_ARGUMENT);
		for (uint32_t index = 0U;
			index < sizeof(equipment_slots) / sizeof(equipment_slots[0]); ++index)
		{
			ft_sharedptr<game_item> *item = character.get_equipped_item(
				equipment_slots[index]);
			if (item == nullptr)
				return (character.get_error());
			if (*item)
			{
				const uint64_t instance_id = (*item)->get_instance_id();
				if (instance_id != 0U)
				{
					try
					{
						instance_ids.push_back(instance_id);
					}
					catch (const std::bad_alloc &)
					{
						(void)item->destroy();
						delete item;
						return (FT_ERR_NO_MEMORY);
					}
					*maximum_instance_id_out = std::max(*maximum_instance_id_out,
						instance_id);
				}
			}
			(void)item->destroy();
			delete item;
		}
		return (FT_ERR_SUCCESS);
	}
	static int32_t game_session_snapshot_equipment(
		const game_character &character,
		std::vector<game_inventory_item_snapshot> &equipment_out) noexcept
	{
		const int32_t equipment_slots[] = {EQUIP_HEAD, EQUIP_CHEST,
			EQUIP_WEAPON, EQUIP_LEGS, EQUIP_FEET, EQUIP_OFF_HAND};
		std::vector<game_inventory_item_snapshot> staged;
		try
		{
			staged.reserve(sizeof(equipment_slots) / sizeof(equipment_slots[0]));
			for (uint32_t index = 0U; index < sizeof(equipment_slots)
				/ sizeof(equipment_slots[0]); ++index)
			{
				ft_sharedptr<game_item> *equipped =
					character.get_equipped_item(equipment_slots[index]);
				if (equipped == nullptr)
					return (character.get_error());
				if (*equipped)
				{
					game_inventory_item_snapshot item = {};
					item.slot = equipment_slots[index];
					item.item_id = (*equipped)->get_item_id();
					item.instance_id = (*equipped)->get_instance_id();
					item.stack_size = (*equipped)->get_stack_size();
					item.max_stack = (*equipped)->get_max_stack();
					item.rarity = (*equipped)->get_rarity();
					item.width = (*equipped)->get_width();
					item.height = (*equipped)->get_height();
					item.modifier1_id = (*equipped)->get_modifier1_id();
					item.modifier1_value = (*equipped)->get_modifier1_value();
					item.modifier2_id = (*equipped)->get_modifier2_id();
					item.modifier2_value = (*equipped)->get_modifier2_value();
					item.modifier3_id = (*equipped)->get_modifier3_id();
					item.modifier3_value = (*equipped)->get_modifier3_value();
					item.modifier4_id = (*equipped)->get_modifier4_id();
					item.modifier4_value = (*equipped)->get_modifier4_value();
					(void)equipped->destroy();
					delete equipped;
					staged.push_back(item);
				}
				else
				{
					(void)equipped->destroy();
					delete equipped;
				}
			}
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	equipment_out.swap(staged);
	return (FT_ERR_SUCCESS);
}
	static void game_session_hash_u64(uint64_t *hash,
		uint64_t value) noexcept
	{
		for (uint32_t index = 0U; index < 8U; ++index)
		{
			*hash ^= static_cast<uint8_t>(value >> (index * 8U));
			*hash *= UINT64_C(1099511628211);
		}
	}
	static uint64_t game_session_equipment_revision(
		const std::vector<game_inventory_item_snapshot> &equipment) noexcept
	{
		uint64_t hash = UINT64_C(14695981039346656037);
		game_session_hash_u64(&hash, equipment.size());
		for (const game_inventory_item_snapshot &item : equipment)
		{
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.slot));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.item_id));
			game_session_hash_u64(&hash, item.instance_id);
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.stack_size));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.max_stack));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.rarity));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.width));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.height));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.modifier1_id));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.modifier1_value));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.modifier2_id));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.modifier2_value));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.modifier3_id));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.modifier3_value));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.modifier4_id));
			game_session_hash_u64(&hash, static_cast<uint32_t>(item.modifier4_value));
		}
		return (hash == 0U ? UINT64_C(1) : hash);
	}
	static int32_t game_session_validate_equipped_catalog(
		const game_character &character,
		const MinecraftItemCatalog &catalog, std::vector<uint64_t> &instance_ids) noexcept
	{
		struct SlotBinding
		{
			int32_t character_slot;
			MinecraftEquipmentSlot catalog_slot;
		};
		const SlotBinding slots[] = {
			{EQUIP_WEAPON, MINECRAFT_EQUIPMENT_MAIN_HAND},
			{EQUIP_OFF_HAND, MINECRAFT_EQUIPMENT_OFF_HAND},
			{EQUIP_HEAD, MINECRAFT_EQUIPMENT_HEAD},
			{EQUIP_CHEST, MINECRAFT_EQUIPMENT_CHEST},
			{EQUIP_LEGS, MINECRAFT_EQUIPMENT_LEGS},
			{EQUIP_FEET, MINECRAFT_EQUIPMENT_FEET}};
		for (uint32_t index = 0U;
			index < sizeof(slots) / sizeof(slots[0]); ++index)
		{
			ft_sharedptr<game_item> *item = character.get_equipped_item(
				slots[index].character_slot);
			if (item == nullptr)
				return (character.get_error());
			if (*item)
			{
				MinecraftEquipmentRule rule = {};
				game_inventory_item_snapshot snapshot = {};
				uint32_t current_durability = 0U;
				uint32_t maximum_durability = 0U;
				int32_t result = catalog.resolve_equipment_rule(
					(*item)->get_item_id(), &rule);
				if (result == FT_ERR_SUCCESS
					&& (rule.slot != slots[index].catalog_slot
						|| (*item)->get_instance_id() == 0U
						|| (*item)->get_stack_size() != 1
						|| (*item)->get_max_stack() != 1))
					result = FT_ERR_INVALID_STATE;
				snapshot.item_id = (*item)->get_item_id();
				snapshot.instance_id = (*item)->get_instance_id();
				snapshot.stack_size = (*item)->get_stack_size();
				snapshot.max_stack = (*item)->get_max_stack();
				snapshot.modifier1_id = (*item)->get_modifier1_id();
				snapshot.modifier1_value = (*item)->get_modifier1_value();
				if (result == FT_ERR_SUCCESS)
					result = catalog.query_equipment_durability(snapshot,
						&current_durability, &maximum_durability);
				(void)item->destroy();
				delete item;
				if (result != FT_ERR_SUCCESS)
					return (result);
				try
				{
					instance_ids.push_back(snapshot.instance_id);
				}
				catch (const std::bad_alloc &)
				{
					return (FT_ERR_NO_MEMORY);
				}
			}
			else
			{
				(void)item->destroy();
				delete item;
			}
		}
		return (FT_ERR_SUCCESS);
	}
	static int32_t game_session_query_equipped_armor(
		const game_character &character, const MinecraftItemCatalog &catalog,
		uint32_t *armor_points_out) noexcept
	{
		static const uint32_t FULL_ARMOR_SET_BONUS = 2U;
		const int32_t character_slots[] = {EQUIP_HEAD, EQUIP_CHEST,
			EQUIP_LEGS, EQUIP_FEET};
		const MinecraftEquipmentSlot catalog_slots[] = {
			MINECRAFT_EQUIPMENT_HEAD, MINECRAFT_EQUIPMENT_CHEST,
			MINECRAFT_EQUIPMENT_LEGS, MINECRAFT_EQUIPMENT_FEET};
		uint64_t total_armor = 0U;
		uint32_t functional_piece_mask = 0U;
		MinecraftMaterialTier set_tier = MINECRAFT_MATERIAL_CLOTH;
		bool set_tier_initialized = false;
		bool matching_set_tier = true;
		if (armor_points_out == nullptr)
			return (FT_ERR_INVALID_ARGUMENT);
		for (uint32_t index = 0U;
			index < sizeof(character_slots) / sizeof(character_slots[0]); ++index)
		{
			ft_sharedptr<game_item> item;
			int32_t result = character.read_equipped_item(character_slots[index], item);
			if (result != FT_ERR_SUCCESS)
				return (result);
			if (item)
			{
				MinecraftEquipmentRule rule = {};
				game_inventory_item_snapshot snapshot = {};
				uint32_t current_durability = 0U;
				uint32_t maximum_durability = 0U;
				result = catalog.resolve_equipment_rule(item->get_item_id(), &rule);
				if (result == FT_ERR_SUCCESS
					&& rule.slot != catalog_slots[index])
					result = FT_ERR_INVALID_STATE;
				snapshot.item_id = item->get_item_id();
				snapshot.modifier1_id = item->get_modifier1_id();
				snapshot.modifier1_value = item->get_modifier1_value();
				if (result == FT_ERR_SUCCESS)
					result = catalog.query_equipment_durability(snapshot,
						&current_durability, &maximum_durability);
				if (result == FT_ERR_SUCCESS && current_durability > 0U)
				{
					total_armor += rule.armor_points;
					functional_piece_mask |= (1U << index);
					if (!set_tier_initialized)
					{
						set_tier = rule.material_tier;
						set_tier_initialized = true;
					}
					else if (set_tier != rule.material_tier)
						matching_set_tier = false;
				}
				if (result != FT_ERR_SUCCESS)
					return (result);
			}
		}
		if (functional_piece_mask == 0x0FU && matching_set_tier)
			total_armor += FULL_ARMOR_SET_BONUS;
		*armor_points_out = static_cast<uint32_t>(std::min<uint64_t>(
			total_armor, static_cast<uint64_t>(
				std::numeric_limits<uint32_t>::max())));
		return (FT_ERR_SUCCESS);
	}
	static int32_t game_session_query_shield_guard(
		const game_character &character, const MinecraftItemCatalog &catalog,
		uint32_t *reduction_out) noexcept
	{
		if (reduction_out == nullptr)
			return (FT_ERR_INVALID_ARGUMENT);
		*reduction_out = 0U;
		ft_sharedptr<game_item> *shield = character.get_equipped_item(
			EQUIP_OFF_HAND);
		if (shield == nullptr)
			return (character.get_error());
		int32_t result = FT_ERR_SUCCESS;
		if (*shield)
		{
			MinecraftEquipmentRule rule = {};
			game_inventory_item_snapshot snapshot = {};
			uint32_t durability = 0U;
			uint32_t maximum_durability = 0U;
			result = catalog.resolve_equipment_rule((*shield)->get_item_id(),
				&rule);
			if (result == FT_ERR_SUCCESS
				&& rule.slot != MINECRAFT_EQUIPMENT_OFF_HAND)
				result = FT_ERR_INVALID_STATE;
			if (result == FT_ERR_SUCCESS)
			{
				snapshot.item_id = (*shield)->get_item_id();
				snapshot.modifier1_id = (*shield)->get_modifier1_id();
				snapshot.modifier1_value = (*shield)->get_modifier1_value();
				result = catalog.query_equipment_durability(snapshot,
					&durability, &maximum_durability);
			}
			if (result == FT_ERR_SUCCESS && durability > 0U)
				*reduction_out = rule.armor_points;
		}
		(void)shield->destroy();
		delete shield;
		return (result);
	}
	static int32_t game_session_apply_equipped_armor_wear(
		game_character &character, const MinecraftItemCatalog &catalog,
		uint32_t wear_points, int32_t modifier_id_before_out[4],
		int32_t modifier_value_before_out[4], ft_bool equipped_out[4]) noexcept
	{
		const int32_t character_slots[] = {EQUIP_HEAD, EQUIP_CHEST,
			EQUIP_LEGS, EQUIP_FEET};
		uint32_t index = 0U;
		while (index < 4U)
		{
			ft_sharedptr<game_item> *item = character.get_equipped_item(
				character_slots[index]);
			if (item == nullptr)
				return (character.get_error());
			modifier_id_before_out[index] = 0;
			modifier_value_before_out[index] = 0;
			equipped_out[index] = FT_FALSE;
			int32_t result = FT_ERR_SUCCESS;
			if (*item)
			{
				modifier_id_before_out[index] =
					(*item)->get_modifier1_id();
				modifier_value_before_out[index] =
					(*item)->get_modifier1_value();
				MinecraftEquipmentRule rule = {};
				game_inventory_item_snapshot snapshot = {};
				uint32_t current_durability = 0U;
				uint32_t maximum_durability = 0U;
				result = catalog.resolve_equipment_rule((*item)->get_item_id(),
					&rule);
				if (result == FT_ERR_SUCCESS)
				{
					snapshot.item_id = (*item)->get_item_id();
					snapshot.modifier1_id = (*item)->get_modifier1_id();
					snapshot.modifier1_value = (*item)->get_modifier1_value();
					result = catalog.query_equipment_durability(snapshot,
						&current_durability, &maximum_durability);
				}
				if (result == FT_ERR_SUCCESS && current_durability > 0U)
				{
					equipped_out[index] = FT_TRUE;
					(*item)->set_modifier1_id(
						MinecraftItemCatalog::EQUIPMENT_DURABILITY_MODIFIER_ID);
					(*item)->set_modifier1_value(static_cast<int32_t>(
						current_durability > wear_points
							? current_durability - wear_points : 0U));
				}
			}
			(void)item->destroy();
			delete item;
			if (result != FT_ERR_SUCCESS)
				return (result);
			index += 1U;
		}
		return (FT_ERR_SUCCESS);
	}
	static int32_t game_session_restore_equipped_armor_wear(
		game_character &character, const int32_t modifier_id_before[4],
		const int32_t modifier_value_before[4],
		const ft_bool equipped[4]) noexcept
	{
		const int32_t character_slots[] = {EQUIP_HEAD, EQUIP_CHEST,
			EQUIP_LEGS, EQUIP_FEET};
		uint32_t index = 0U;
		while (index < 4U)
		{
			if (equipped[index] == FT_TRUE)
			{
				ft_sharedptr<game_item> *item = character.get_equipped_item(
					character_slots[index]);
				if (item == nullptr)
					return (character.get_error());
				if (*item)
				{
					(*item)->set_modifier1_id(modifier_id_before[index]);
					(*item)->set_modifier1_value(
						modifier_value_before[index]);
				}
				(void)item->destroy();
				delete item;
			}
			index += 1U;
		}
		return (FT_ERR_SUCCESS);
	}
	static int32_t game_session_apply_shield_wear(
		game_character &character, const MinecraftItemCatalog &catalog,
		uint32_t wear_points, int32_t *modifier_id_before_out,
		int32_t *modifier_value_before_out, ft_bool *wear_applied_out)
		noexcept
	{
		if (modifier_id_before_out == nullptr
			|| modifier_value_before_out == nullptr || wear_applied_out == nullptr)
			return (FT_ERR_INVALID_ARGUMENT);
		*modifier_id_before_out = 0;
		*modifier_value_before_out = 0;
		*wear_applied_out = FT_FALSE;
		ft_sharedptr<game_item> *shield = character.get_equipped_item(
			EQUIP_OFF_HAND);
		if (shield == nullptr)
			return (character.get_error());
		int32_t result = FT_ERR_SUCCESS;
		if (*shield)
		{
			MinecraftEquipmentRule rule = {};
			game_inventory_item_snapshot snapshot = {};
			uint32_t durability = 0U;
			uint32_t maximum_durability = 0U;
			*modifier_id_before_out = (*shield)->get_modifier1_id();
			*modifier_value_before_out = (*shield)->get_modifier1_value();
			result = catalog.resolve_equipment_rule((*shield)->get_item_id(),
				&rule);
			if (result == FT_ERR_SUCCESS
				&& rule.slot != MINECRAFT_EQUIPMENT_OFF_HAND)
				result = FT_ERR_INVALID_STATE;
			if (result == FT_ERR_SUCCESS)
			{
				snapshot.item_id = (*shield)->get_item_id();
				snapshot.modifier1_id = *modifier_id_before_out;
				snapshot.modifier1_value = *modifier_value_before_out;
				result = catalog.query_equipment_durability(snapshot,
					&durability, &maximum_durability);
			}
			if (result == FT_ERR_SUCCESS && durability > 0U)
			{
				(*shield)->set_modifier1_id(
					MinecraftItemCatalog::EQUIPMENT_DURABILITY_MODIFIER_ID);
				(*shield)->set_modifier1_value(static_cast<int32_t>(
					durability > wear_points ? durability - wear_points : 0U));
				*wear_applied_out = FT_TRUE;
			}
		}
		(void)shield->destroy();
		delete shield;
		return (result);
	}
	static int32_t game_session_restore_shield_wear(
		game_character &character, int32_t modifier_id,
		int32_t modifier_value, ft_bool wear_applied) noexcept
	{
		if (wear_applied != FT_TRUE)
			return (FT_ERR_SUCCESS);
		ft_sharedptr<game_item> *shield = character.get_equipped_item(
			EQUIP_OFF_HAND);
		if (shield == nullptr)
			return (character.get_error());
		if (*shield)
		{
			(*shield)->set_modifier1_id(modifier_id);
			(*shield)->set_modifier1_value(modifier_value);
		}
		(void)shield->destroy();
		delete shield;
		return (FT_ERR_SUCCESS);
	}
	static int32_t game_session_assign_equipped_instance_ids(
		game_character &character, MinecraftRecipeCatalog &recipes) noexcept
	{
		const int32_t equipment_slots[] = {EQUIP_HEAD, EQUIP_CHEST,
			EQUIP_WEAPON, EQUIP_LEGS, EQUIP_FEET, EQUIP_OFF_HAND};
		for (uint32_t index = 0U;
			index < sizeof(equipment_slots) / sizeof(equipment_slots[0]); ++index)
		{
			ft_sharedptr<game_item> *item = character.get_equipped_item(
				equipment_slots[index]);
			if (item == nullptr)
				return (character.get_error());
			if (*item && (*item)->get_instance_id() == 0U)
			{
				uint64_t instance_id = 0U;
				const int32_t result = recipes.allocate_output_instance_id(
					&instance_id);
				if (result != FT_ERR_SUCCESS)
				{
					(void)item->destroy();
					delete item;
					return (result);
				}
				(*item)->set_instance_id(instance_id);
			}
			(void)item->destroy();
			delete item;
		}
		return (FT_ERR_SUCCESS);
	}

	static uint32_t game_session_card_recipe_id(
		uint32_t card_definition_id) noexcept
	{
		if (card_definition_id == 15U)
			return (MinecraftRecipeCatalog::VOLCANO_MARK_CARD_RECIPE_ID);
		if (card_definition_id == 12U)
			return (MinecraftRecipeCatalog::ULTIMATE_GREED_CARD_RECIPE_ID);
		if (card_definition_id == 13U)
			return (MinecraftRecipeCatalog::BIOME_RUPTURE_CARD_RECIPE_ID);
		if (card_definition_id == 11U)
			return (MinecraftRecipeCatalog::ORE_OVERGROWTH_CARD_RECIPE_ID);
		if (card_definition_id == 18U)
			return (MinecraftRecipeCatalog::SHIPWRECK_CHART_CARD_RECIPE_ID);
		if (card_definition_id == 17U)
			return (MinecraftRecipeCatalog::RUINED_VILLAGE_RELIC_CARD_RECIPE_ID);
		if (card_definition_id == 19U)
			return (MinecraftRecipeCatalog::UNSTABLE_CATALYST_CARD_RECIPE_ID);
		if (card_definition_id == 20U)
			return (MinecraftRecipeCatalog::DESERT_PYRAMID_SEAL_CARD_RECIPE_ID);
		if (card_definition_id == 21U)
			return (MinecraftRecipeCatalog::ANCIENT_CANOPY_SEAL_CARD_RECIPE_ID);
		if (card_definition_id == 22U)
			return (MinecraftRecipeCatalog::SPIDER_NEST_SEAL_CARD_RECIPE_ID);
		if (card_definition_id == 16U)
			return (MinecraftRecipeCatalog::VOLATILE_STABILIZER_CARD_RECIPE_ID);
		if (card_definition_id == 14U)
			return (MinecraftRecipeCatalog::FORTUNES_DRAW_CARD_RECIPE_ID);
		return (0U);
	}

	static bool game_session_match_site_job(uint32_t job_index,
		const std::vector<uint8_t> &job_types,
		const std::vector<uint8_t> &site_masks,
		std::vector<int32_t> &chunk_jobs,
		std::vector<uint8_t> &visited_chunks) noexcept
	{
		for (uint32_t chunk_index = 0U;
			chunk_index < static_cast<uint32_t>(site_masks.size()); ++chunk_index)
		{
			if ((site_masks[chunk_index] & job_types[job_index]) == 0U
				|| visited_chunks[chunk_index] != 0U)
				continue ;
			visited_chunks[chunk_index] = 1U;
			if (chunk_jobs[chunk_index] < 0
				|| game_session_match_site_job(
					static_cast<uint32_t>(chunk_jobs[chunk_index]),
					job_types, site_masks, chunk_jobs, visited_chunks))
			{
				chunk_jobs[chunk_index] = static_cast<int32_t>(job_index);
				return (true);
			}
		}
		return (false);
	}
}

namespace
{
	static uint32_t game_session_catalyst_modifier_id(
		uint32_t variant) noexcept
	{
		if (variant >= 1U && variant <= 4U)
			return (static_cast<uint32_t>(REGENERATION_MODIFIER_HOSTILE_CAMP)
				+ variant - 1U);
		if (variant == 5U)
			return (REGENERATION_MODIFIER_HOSTILE_SHIPWRECK);
		if (variant == 6U)
			return (REGENERATION_MODIFIER_VOLCANIC_OUTPOST);
		if (variant == 7U)
			return (REGENERATION_MODIFIER_RUINED_VILLAGE);
		return (0U);
	}

	static bool game_session_chunk_has_ocean_water(const World &world,
		int32_t chunk_x, int32_t chunk_z) noexcept
	{
		const WorldChunk *chunk = world.find_chunk(chunk_x, chunk_z);
		const int32_t sea_level = world.voxel_generation_settings().sea_level;
		const int32_t sample_y = sea_level - 3;
		if (chunk == nullptr || !chunk->initialized || sea_level < 16
			|| sample_y < 1
			|| sample_y >= GAME_VOXEL_CHUNK_HEIGHT)
			return (false);
		for (int32_t z = 2; z <= 14; z += 4)
		{
			for (int32_t x = 2; x <= 14; x += 4)
			{
				uint32_t block_id = GAME_VOXEL_AIR_BLOCK;
				if (chunk->chunk.read_block(x, sample_y, z, &block_id)
					!= FT_ERR_SUCCESS
					|| block_id != VOXEL_GENERATOR_WATER_BLOCK)
					return (false);
			}
		}
		return (true);
	}

	static bool game_session_chunk_has_volcanic_surface(const World &world,
		int32_t chunk_x, int32_t chunk_z) noexcept
	{
		const WorldChunk *chunk = world.find_chunk(chunk_x, chunk_z);
		if (chunk == nullptr || !chunk->initialized)
			return (false);
		uint32_t samples = 0U;
		for (int32_t z = 2; z <= 14; z += 4)
			for (int32_t x = 2; x <= 14; x += 4)
				for (int32_t y = GAME_VOXEL_CHUNK_HEIGHT - 1; y >= 1; --y)
				{
					uint32_t block = GAME_VOXEL_AIR_BLOCK;
					if (chunk->chunk.read_block(x, y, z, &block) != FT_ERR_SUCCESS)
						return (false);
					if (block == GAME_VOXEL_AIR_BLOCK
						|| block == VOXEL_GENERATOR_WATER_BLOCK)
						continue ;
					if (block == VOXEL_GENERATOR_BASALT_BLOCK
						|| block == VOXEL_GENERATOR_VOLCANIC_ROCK_BLOCK)
						++samples;
					break ;
				}
		return (samples >= 8U);
	}

	static bool game_session_chunk_has_desert_surface(const World &world,
		int32_t chunk_x, int32_t chunk_z) noexcept
	{
		const WorldChunk *chunk = world.find_chunk(chunk_x, chunk_z);
		if (chunk == nullptr || !chunk->initialized)
			return (false);
		uint32_t samples = 0U;
		for (int32_t z = 2; z <= 14; z += 4)
			for (int32_t x = 2; x <= 14; x += 4)
				for (int32_t y = GAME_VOXEL_CHUNK_HEIGHT - 1; y >= 1; --y)
				{
					uint32_t block = GAME_VOXEL_AIR_BLOCK;
					if (chunk->chunk.read_block(x, y, z, &block) != FT_ERR_SUCCESS)
						return (false);
					if (block == GAME_VOXEL_AIR_BLOCK
						|| block == VOXEL_GENERATOR_WATER_BLOCK)
						continue ;
					if (block == VOXEL_GENERATOR_SAND_BLOCK
						|| block == VOXEL_GENERATOR_RED_SAND_BLOCK
						|| block == VOXEL_GENERATOR_SANDSTONE_BLOCK)
						++samples;
					break ;
				}
		return (samples >= 12U);
	}

	static bool game_session_chunk_has_forest_surface(const World &world,
		int32_t chunk_x, int32_t chunk_z) noexcept
	{
		const WorldChunk *chunk = world.find_chunk(chunk_x, chunk_z);
		if (chunk == nullptr || !chunk->initialized)
			return (false);
		uint32_t samples = 0U;
		for (int32_t z = 2; z <= 14; z += 2)
			for (int32_t x = 2; x <= 14; x += 2)
				for (int32_t y = GAME_VOXEL_CHUNK_HEIGHT - 1; y >= 1; --y)
				{
					uint32_t block = GAME_VOXEL_AIR_BLOCK;
					if (chunk->chunk.read_block(x, y, z, &block) != FT_ERR_SUCCESS)
						return (false);
					if (block == VOXEL_GENERATOR_OAK_LEAVES_BLOCK
						|| block == VOXEL_GENERATOR_PINE_LEAVES_BLOCK
						|| block == VOXEL_GENERATOR_BIRCH_LEAVES_BLOCK)
					{
						++samples;
					break ;
					}
					if (block != GAME_VOXEL_AIR_BLOCK)
						break ;
				}
		return (samples >= 4U);
	}

	static bool game_session_chunk_has_cave_site(const World &world,
		int32_t chunk_x, int32_t chunk_z) noexcept
	{
		const WorldChunk *chunk = world.find_chunk(chunk_x, chunk_z);
		if (chunk == nullptr || !chunk->initialized)
			return (false);
		for (int32_t y = 48; y >= 8; --y)
		{
			uint32_t center = GAME_VOXEL_AIR_BLOCK;
			uint32_t side = GAME_VOXEL_AIR_BLOCK;
			uint32_t floor = GAME_VOXEL_AIR_BLOCK;
			if (chunk->chunk.read_block(8, y, 8, &center) != FT_ERR_SUCCESS
				|| chunk->chunk.read_block(9, y, 8, &side) != FT_ERR_SUCCESS
				|| chunk->chunk.read_block(8, y - 1, 8, &floor) != FT_ERR_SUCCESS)
				return (false);
			if (center == GAME_VOXEL_AIR_BLOCK
				&& side == GAME_VOXEL_AIR_BLOCK
				&& floor != GAME_VOXEL_AIR_BLOCK
				&& floor != VOXEL_GENERATOR_WATER_BLOCK)
				return (true);
		}
		return (false);
	}

	static bool game_session_chunk_has_stabilizer_opportunity_site(
		const World &world, int32_t chunk_x, int32_t chunk_z) noexcept
	{
		static const int32_t CENTERS[3U][2U] = {
			{4, 4}, {12, 4}, {8, 12}};
		const WorldChunk *chunk = world.find_chunk(chunk_x, chunk_z);
		if (chunk == nullptr || !chunk->initialized)
			return (false);
		for (const auto &center : CENTERS)
		{
			int32_t minimum_ground = GAME_VOXEL_CHUNK_HEIGHT;
			int32_t maximum_ground = -1;
			bool valid_site = true;
			for (int32_t offset_z = -2; offset_z <= 2 && valid_site;
				++offset_z)
			{
				for (int32_t offset_x = -2; offset_x <= 2 && valid_site;
					++offset_x)
				{
					int32_t ground_y = -1;
					for (int32_t y = GAME_VOXEL_CHUNK_HEIGHT - 8;
						y >= 2; --y)
					{
						uint32_t block = GAME_VOXEL_AIR_BLOCK;
						if (chunk->chunk.read_block(center[0] + offset_x, y,
							center[1] + offset_z, &block) != FT_ERR_SUCCESS)
							return (false);
						if (voxel_block_is_solid(block) != FT_FALSE)
						{
							ground_y = y;
							break ;
						}
						if (block != GAME_VOXEL_AIR_BLOCK)
							break ;
					}
					if (ground_y < 2
						|| ground_y + 7 >= GAME_VOXEL_CHUNK_HEIGHT)
					{
						valid_site = false;
						break ;
					}
					for (int32_t y = ground_y + 1; y <= ground_y + 6; ++y)
					{
						uint32_t block = GAME_VOXEL_AIR_BLOCK;
						if (chunk->chunk.read_block(center[0] + offset_x, y,
							center[1] + offset_z, &block) != FT_ERR_SUCCESS
							|| block != GAME_VOXEL_AIR_BLOCK)
						{
							valid_site = false;
							break ;
						}
					}
					minimum_ground = std::min(minimum_ground, ground_y);
					maximum_ground = std::max(maximum_ground, ground_y);
				}
			}
			if (valid_site && maximum_ground == minimum_ground)
				return (true);
		}
		return (false);
	}

	static const uint64_t WORLD_LOOM_START_SCOPE = 0x574F524C444C4F4FULL;
	static const uint32_t WORLD_LOOM_START_TRANSACTION_TYPE = 6U;
	static const uint64_t BLOCK_PLACEMENT_SCOPE = 0x574F524C44424C4BULL;
	static const uint32_t BLOCK_PLACEMENT_TRANSACTION_TYPE = 8U;
	static const std::size_t BLOCK_PLACEMENT_PAYLOAD_SIZE = 56U;

	static int32_t game_session_stage_item_consumption(
		const game_inventory_snapshot &before, int32_t slot, int32_t item_id,
		uint64_t expected_revision,
		game_inventory_snapshot &after) noexcept
	{
		if (before.revision != expected_revision
			|| before.revision == UINT64_MAX || slot < 0 || item_id <= 0)
			return (FT_ERR_INVALID_STATE);
		try
		{
			after = before;
		}
		catch (...)
		{
			return (FT_ERR_NO_MEMORY);
		}
		for (std::vector<game_inventory_item_snapshot>::iterator item =
			after.items.begin(); item != after.items.end(); ++item)
		{
			if (item->slot != slot)
				continue ;
			if (item->item_id != item_id || item->stack_size <= 0
				|| after.current_weight <= 0)
				return (FT_ERR_INVALID_STATE);
			--item->stack_size;
			--after.current_weight;
			if (item->stack_size == 0)
			{
				after.items.erase(item);
				if (after.used_slots == 0U)
					return (FT_ERR_INVALID_STATE);
				--after.used_slots;
			}
			after.revision += 1U;
			return (FT_ERR_SUCCESS);
		}
		return (FT_ERR_NOT_FOUND);
	}

	static void game_session_append_u32(std::vector<uint8_t> &bytes,
		uint32_t value)
	{
		for (uint32_t shift = 0U; shift < 32U; shift += 8U)
			bytes.push_back(static_cast<uint8_t>(value >> shift));
	}

	static void game_session_append_u64(std::vector<uint8_t> &bytes,
		uint64_t value)
	{
		for (uint32_t shift = 0U; shift < 64U; shift += 8U)
			bytes.push_back(static_cast<uint8_t>(value >> shift));
	}

	static uint32_t game_session_read_u32(const std::vector<uint8_t> &bytes,
		std::size_t offset) noexcept
	{
		return (static_cast<uint32_t>(bytes[offset])
			| (static_cast<uint32_t>(bytes[offset + 1U]) << 8U)
			| (static_cast<uint32_t>(bytes[offset + 2U]) << 16U)
			| (static_cast<uint32_t>(bytes[offset + 3U]) << 24U));
	}

	static uint64_t game_session_read_u64(const std::vector<uint8_t> &bytes,
		std::size_t offset) noexcept
	{
		uint64_t value = 0U;
		for (uint32_t index = 0U; index < 8U; ++index)
			value |= static_cast<uint64_t>(bytes[offset + index])
				<< (index * 8U);
		return (value);
	}

	static bool game_session_host_output_payload_matches(
		const std::vector<uint8_t> &payload, uint64_t session_id,
		const card_game_host_intent_record &expected,
		const uint8_t world_id[32]) noexcept
	{
		uint32_t version;
		uint32_t field_count;
		std::size_t header_size;

		if (world_id == nullptr || payload.size() < 40U
			|| payload[0] != 'R' || payload[1] != 'H'
			|| payload[2] != 'O')
			return (false);
		version = game_session_read_u32(payload, 4U);
		if (version == 3U && payload[3] == '3')
		{
			header_size = 80U;
			if (payload.size() < header_size
				|| game_session_read_u64(payload, 8U) != session_id
				|| game_session_read_u64(payload, 16U) != expected.sequence
				|| game_session_read_u64(payload, 24U)
					!= expected.action_request_id
				|| std::memcmp(payload.data() + 32U, world_id, 32U) != 0)
				return (false);
			field_count = game_session_read_u32(payload, 72U);
		}
		else if (version == 2U && payload[3] == '2')
		{
			header_size = 48U;
			if (payload.size() < header_size
				|| game_session_read_u64(payload, 8U) != session_id
				|| game_session_read_u64(payload, 16U) != expected.sequence
				|| game_session_read_u64(payload, 24U)
					!= expected.action_request_id)
				return (false);
			field_count = game_session_read_u32(payload, 40U);
		}
		else if (version == 1U && payload[3] == '1')
		{
			header_size = 40U;
			if (payload.size() < header_size
				|| game_session_read_u64(payload, 8U) != session_id
				|| game_session_read_u64(payload, 16U) != expected.sequence)
				return (false);
			field_count = game_session_read_u32(payload, 32U);
		}
		else
			return (false);
		if (field_count > FT_CARD_GAME_MAX_HOST_INTENT_FIELDS
			|| field_count != expected.intent.field_count
			|| payload.size() != header_size
				+ static_cast<std::size_t>(field_count) * 16U
			|| game_session_read_u32(payload, version == 1U ? 24U
				: (version == 2U ? 32U : 64U))
				!= expected.intent.type_id
			|| game_session_read_u32(payload, version == 1U ? 28U
				: (version == 2U ? 36U : 68U))
				!= expected.intent.version)
			return (false);
		for (uint32_t index = 0U; index < field_count; ++index)
		{
			const std::size_t offset = header_size
				+ static_cast<std::size_t>(index) * 16U;
			if (payload[offset] != static_cast<uint8_t>(
					expected.intent.fields[index].type)
				|| payload[offset + 1U] != 0U
				|| payload[offset + 2U] != 0U
				|| payload[offset + 3U] != 0U
				|| game_session_read_u32(payload, offset + 4U) != 0U
				|| game_session_read_u64(payload, offset + 8U)
					!= expected.intent.fields[index].value)
				return (false);
		}
		return (true);
	}

	static uint32_t game_session_host_output_payload_version(
		const std::vector<uint8_t> &payload) noexcept
	{
		if (payload.size() < 8U || payload[0] != 'R' || payload[1] != 'H'
			|| payload[2] != 'O' || payload[5] != 0U || payload[6] != 0U
			|| payload[7] != 0U)
			return (0U);
		const uint32_t version = game_session_read_u32(payload, 4U);
		if (version < 1U || version > 3U
			|| payload[3] != static_cast<uint8_t>('0' + version))
			return (0U);
		return (version);
	}

	static int32_t game_session_read_i32(const std::vector<uint8_t> &bytes,
		std::size_t offset) noexcept
	{
		const uint32_t value = game_session_read_u32(bytes, offset);
		if (value <= static_cast<uint32_t>(
				std::numeric_limits<int32_t>::max()))
			return (static_cast<int32_t>(value));
		return (-1 - static_cast<int32_t>(UINT32_MAX - value));
	}

	static bool game_session_recipe_research_candidate(uint32_t recipe_id)
	{
		for (uint32_t candidate : RECIPE_RESEARCH_RECIPE_IDS)
			if (candidate == recipe_id)
				return (true);
		return (false);
	}

	static bool game_session_decode_recipe_research(
		const GameTransactionJournal::Record &record,
		uint64_t *inventory_revision, uint32_t *station_id,
		int32_t *station_x, int32_t *station_y, int32_t *station_z,
		uint64_t *station_revision, uint64_t *random_value,
		uint32_t *recipe_id, uint64_t *authenticated_actor_id) noexcept
	{
		const std::vector<uint8_t> &payload = record.payload;
		const uint32_t version = payload.size() >= 8U
			? game_session_read_u32(payload, 4U) : 0U;
		if (record.scope_id != RECIPE_RESEARCH_TRANSACTION_SCOPE
			|| record.transaction_type != RECIPE_RESEARCH_TRANSACTION_TYPE
			|| record.request_id == 0U
			|| (payload.size() != RECIPE_RESEARCH_V1_PAYLOAD_SIZE
				&& payload.size() != RECIPE_RESEARCH_PAYLOAD_SIZE)
			|| payload[0] != 'R' || payload[1] != 'S'
			|| payload[2] != 'R' || payload[3] != '1'
			|| (version != 1U && version != 2U)
			|| (version == 1U
				&& payload.size() != RECIPE_RESEARCH_V1_PAYLOAD_SIZE)
			|| (version == 2U && payload.size() != RECIPE_RESEARCH_PAYLOAD_SIZE)
			|| game_session_read_u32(payload, 16U)
				!= static_cast<uint32_t>(MinecraftRecipeCatalog::CARD_PRESS_STATION_ID)
			|| game_session_read_u32(payload, 52U)
				!= static_cast<uint32_t>(RECIPE_RESEARCH_COST_ITEM_ID)
			|| game_session_read_u32(payload, 56U)
				!= RECIPE_RESEARCH_COST_QUANTITY
			|| authenticated_actor_id == nullptr
			|| (version == 2U && game_session_read_u64(payload, 60U) == 0U))
			return (false);
		*inventory_revision = game_session_read_u64(payload, 8U);
		*station_id = game_session_read_u32(payload, 16U);
		*station_x = game_session_read_i32(payload, 20U);
		*station_y = game_session_read_i32(payload, 24U);
		*station_z = game_session_read_i32(payload, 28U);
		*station_revision = game_session_read_u64(payload, 32U);
		*random_value = game_session_read_u64(payload, 40U);
		*recipe_id = game_session_read_u32(payload, 48U);
		*authenticated_actor_id = version >= 2U
			? game_session_read_u64(payload, 60U) : 0U;
		return (*inventory_revision != UINT64_MAX && *station_revision != 0U
			&& game_session_recipe_research_candidate(*recipe_id));
	}

	static uint64_t game_session_recipe_research_next_random(
		uint64_t &state) noexcept
	{
		uint64_t value;
		state += 0x9e3779b97f4a7c15ULL;
		value = state;
		value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
		value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
		return (value ^ (value >> 31U));
	}

	static uint64_t game_session_recipe_research_seed(const char *seed,
		uint64_t request_id, uint64_t inventory_revision,
		uint32_t world_revision) noexcept
	{
		uint64_t state = 14695981039346656037ULL;
		if (seed != nullptr)
		{
			for (std::size_t index = 0U; seed[index] != '\0'; ++index)
			{
				state ^= static_cast<uint8_t>(seed[index]);
				state *= 1099511628211ULL;
			}
		}
		state ^= request_id;
		state *= 1099511628211ULL;
		state ^= inventory_revision;
		state *= 1099511628211ULL;
		state ^= world_revision;
		return (state);
	}

	static int32_t game_session_apply_draw_notice_transaction(
		World &world, const GameTransactionJournal::Record &transaction) noexcept
	{
		const std::vector<uint8_t> &payload = transaction.payload;
		uint32_t entry_count;
		uint32_t notice_type;
		uint32_t index = 0U;

		if (transaction.scope_id != DRAW_NOTICE_TRANSACTION_SCOPE
			|| transaction.transaction_type != DRAW_NOTICE_TRANSACTION_TYPE
			|| transaction.request_id == 0U
			|| payload.size() < DRAW_NOTICE_TRANSACTION_HEADER_BYTES
			|| payload[0] != 'D' || payload[1] != 'R'
			|| payload[2] != 'N' || payload[3] != '1'
			|| game_session_read_u32(payload, 4U)
				!= DRAW_NOTICE_TRANSACTION_VERSION
			|| game_session_read_u64(payload, 8U) != transaction.request_id
			|| game_session_read_u32(payload, 28U) != 0U)
			return (FT_ERR_INVALID_ARGUMENT);
		notice_type = game_session_read_u32(payload, 16U);
		if (notice_type != RegenerationCardSession::EMPTY_DRAW_INTENT_TYPE_ID
			&& notice_type
				!= RegenerationCardSession::HAND_OVERFLOW_INTENT_TYPE_ID)
			return (FT_ERR_INVALID_ARGUMENT);
		const uint32_t delta = game_session_read_u32(payload, 20U);
		entry_count = game_session_read_u32(payload, 24U);
		if (delta == 0U || delta > static_cast<uint32_t>(INT32_MAX)
			|| entry_count == 0U
			|| entry_count > DRAW_NOTICE_TRANSACTION_MAXIMUM_CHUNKS
			|| payload.size() != DRAW_NOTICE_TRANSACTION_HEADER_BYTES
				+ entry_count * DRAW_NOTICE_TRANSACTION_ENTRY_BYTES)
			return (FT_ERR_INVALID_ARGUMENT);
		while (index < entry_count)
		{
			const std::size_t offset = DRAW_NOTICE_TRANSACTION_HEADER_BYTES
				+ index * DRAW_NOTICE_TRANSACTION_ENTRY_BYTES;
			const int32_t chunk_x = static_cast<int32_t>(
				game_session_read_u32(payload, offset));
			const int32_t chunk_z = static_cast<int32_t>(
				game_session_read_u32(payload, offset + 4U));
			const uint64_t expected_revision = game_session_read_u64(
				payload, offset + 8U);
			const uint32_t previous_value = game_session_read_u32(
				payload, offset + 16U);
			const uint32_t target_value = game_session_read_u32(
				payload, offset + 20U);
			WorldChunkInstabilityRecord actual = {};
			int32_t result;

			if (expected_revision == UINT64_MAX
				|| target_value < previous_value
				|| target_value - previous_value > delta)
				return (FT_ERR_INVALID_ARGUMENT);
			result = world.get_chunk_instability(chunk_x, chunk_z, &actual);
			if (result != FT_ERR_SUCCESS)
				return (result);
			if (actual.record_revision == expected_revision
				&& actual.current_value == previous_value)
			{
				if (target_value > previous_value)
					result = world.adjust_chunk_instability(expected_revision,
						chunk_x, chunk_z,
						static_cast<int32_t>(target_value - previous_value),
						nullptr);
			}
			else if (actual.record_revision != expected_revision + 1U
				|| actual.current_value != target_value)
				return (FT_ERR_INVALID_STATE);
			if (result != FT_ERR_SUCCESS)
				return (result);
			++index;
		}
		return (FT_ERR_SUCCESS);
	}

	static uint64_t game_session_crop_state_checksum(const uint8_t *bytes,
		std::size_t byte_count) noexcept
	{
		uint64_t hash = 14695981039346656037ULL;
		for (std::size_t index = 0U; index < byte_count; ++index)
		{
			hash ^= bytes[index];
			hash *= 1099511628211ULL;
		}
		return (hash);
	}

	static int32_t game_session_host_configuration_hash(
		const std::vector<RuntimeBlockAcquisitionConfig> &rules,
		uint64_t trusted_script_manifest_hash,
		uint64_t *hash_out) noexcept
	{
		std::vector<RuntimeBlockAcquisitionConfig> sorted_rules;
		if (hash_out == nullptr)
			return (FT_ERR_INVALID_ARGUMENT);
		try
		{
			sorted_rules = rules;
			std::sort(sorted_rules.begin(), sorted_rules.end(),
				[](const RuntimeBlockAcquisitionConfig &left,
					const RuntimeBlockAcquisitionConfig &right)
				{
					return (left.block_id < right.block_id);
				});
		}
		catch (const std::bad_alloc &)
		{
			return (FT_ERR_NO_MEMORY);
		}
		uint64_t hash = UINT64_C(14695981039346656037);
		game_session_hash_u64(&hash, UINT64_C(0x525442504F4C4943));
		game_session_hash_u64(&hash, trusted_script_manifest_hash);
		game_session_hash_u64(&hash, sorted_rules.size());
		for (const RuntimeBlockAcquisitionConfig &rule : sorted_rules)
		{
			game_session_hash_u64(&hash, rule.block_id);
			game_session_hash_u64(&hash,
				static_cast<uint32_t>(rule.policy));
			game_session_hash_u64(&hash,
				static_cast<uint32_t>(rule.item_id));
		}
		*hash_out = hash == 0U ? 1U : hash;
		return (FT_ERR_SUCCESS);
	}

	static int32_t game_session_serialize_host_config_state(uint64_t hash,
		const uint8_t world_id[32], const uint8_t seed_hash[32],
		const uint8_t character_id[32], uint32_t character_mode,
		std::vector<uint8_t> &bytes_out) noexcept
	{
		std::vector<uint8_t> staged;
		if (hash == 0U || world_id == nullptr || seed_hash == nullptr
			|| character_id == nullptr || character_mode < 1U
			|| character_mode > 2U)
			return (FT_ERR_INVALID_ARGUMENT);
		bool has_character_id = false;
		for (std::size_t index = 0U; index < 32U; ++index)
			if (character_id[index] != 0U)
				has_character_id = true;
		if (!has_character_id)
			return (FT_ERR_INVALID_ARGUMENT);
		try
		{
			staged.reserve(124U);
			staged.insert(staged.end(), {'R', 'B', 'H', '1'});
			game_session_append_u32(staged, 4U);
			game_session_append_u64(staged, hash);
			staged.insert(staged.end(), world_id, world_id + 32U);
			staged.insert(staged.end(), seed_hash, seed_hash + 32U);
			staged.insert(staged.end(), character_id, character_id + 32U);
			game_session_append_u32(staged, character_mode);
			game_session_append_u64(staged,
				game_session_crop_state_checksum(staged.data(), staged.size()));
			bytes_out.swap(staged);
		}
		catch (const std::bad_alloc &)
		{
			return (FT_ERR_NO_MEMORY);
		}
		return (FT_ERR_SUCCESS);
	}

	static int32_t game_session_deserialize_host_config_state(
		const std::vector<uint8_t> &bytes, const uint8_t expected_world_id[32],
		const uint8_t expected_seed_hash[32],
		uint64_t *hash_out, uint32_t *version_out,
		uint8_t character_id_out[32], uint32_t *character_mode_out) noexcept
	{
		if (hash_out == nullptr || version_out == nullptr
			|| character_id_out == nullptr || character_mode_out == nullptr
			|| expected_world_id == nullptr || expected_seed_hash == nullptr
			|| (bytes.size() != 24U && bytes.size() != 56U
				&& bytes.size() != 88U && bytes.size() != 124U)
			|| bytes[0] != 'R' || bytes[1] != 'B'
			|| bytes[2] != 'H' || bytes[3] != '1'
			|| (game_session_read_u32(bytes, 4U) == 1U
				&& (bytes.size() != 24U
					|| game_session_read_u64(bytes, 16U)
						!= game_session_crop_state_checksum(bytes.data(), 16U)))
			|| (game_session_read_u32(bytes, 4U) == 2U
				&& (bytes.size() != 56U
					|| std::memcmp(bytes.data() + 16U, expected_world_id, 32U) != 0
					|| game_session_read_u64(bytes, 48U)
						!= game_session_crop_state_checksum(bytes.data(), 48U)))
			|| (game_session_read_u32(bytes, 4U) == 3U
				&& (bytes.size() != 88U
					|| std::memcmp(bytes.data() + 16U, expected_world_id, 32U) != 0
					|| std::memcmp(bytes.data() + 48U, expected_seed_hash, 32U) != 0
					|| game_session_read_u64(bytes, 80U)
						!= game_session_crop_state_checksum(bytes.data(), 80U)))
			|| (game_session_read_u32(bytes, 4U) == 4U
				&& (bytes.size() != 124U
					|| std::memcmp(bytes.data() + 16U, expected_world_id, 32U) != 0
					|| std::memcmp(bytes.data() + 48U, expected_seed_hash, 32U) != 0
					|| game_session_read_u32(bytes, 112U) < 1U
					|| game_session_read_u32(bytes, 112U) > 2U
					|| game_session_read_u64(bytes, 116U)
						!= game_session_crop_state_checksum(bytes.data(), 116U)))
			|| (game_session_read_u32(bytes, 4U) != 1U
				&& game_session_read_u32(bytes, 4U) != 2U
				&& game_session_read_u32(bytes, 4U) != 3U
				&& game_session_read_u32(bytes, 4U) != 4U)
			|| (game_session_read_u32(bytes, 4U) < 3U
				&& std::memcmp(expected_world_id, expected_seed_hash, 32U) != 0)
			|| game_session_read_u64(bytes, 8U) == 0U)
			return (FT_ERR_INVALID_ARGUMENT);
		if (game_session_read_u32(bytes, 4U) == 4U)
		{
			bool has_character_id = false;
			for (std::size_t index = 80U; index < 112U; ++index)
				if (bytes[index] != 0U)
					has_character_id = true;
			if (!has_character_id)
				return (FT_ERR_INVALID_ARGUMENT);
		}
		*hash_out = game_session_read_u64(bytes, 8U);
		*version_out = game_session_read_u32(bytes, 4U);
		if (*version_out >= 4U)
		{
			std::memcpy(character_id_out, bytes.data() + 80U, 32U);
			*character_mode_out = game_session_read_u32(bytes, 112U);
		}
		else
		{
			std::memcpy(character_id_out, expected_world_id, 32U);
			*character_mode_out = 1U;
		}
		return (FT_ERR_SUCCESS);
	}

	static bool game_session_crop_deadline_less(
		const CropChunkGrowthDeadline &left,
		const CropChunkGrowthDeadline &right) noexcept
	{
		return (left.chunk_x < right.chunk_x
			|| (left.chunk_x == right.chunk_x
				&& left.chunk_z < right.chunk_z));
	}

	static int32_t game_session_serialize_crop_growth_state(
		const CropGrowthPolicy &policy, uint64_t current_tick,
		const std::vector<CropChunkGrowthDeadline> &deadlines,
		std::vector<uint8_t> &bytes_out) noexcept
	{
		std::vector<uint8_t> staged;
		if (policy.tick_interval == 0U
			|| policy.tick_interval > 120000U
			|| policy.maturity_roll_divisor == 0U
			|| policy.maturity_roll_divisor > 1000000U
			|| policy.wheat_minimum_light_level > 15U
			|| policy.paper_reed_minimum_light_level > 15U
			|| policy.hydration_radius > 8U || deadlines.size() > 4096U)
			return (FT_ERR_INVALID_ARGUMENT);
		for (std::size_t index = 1U; index < deadlines.size(); ++index)
			if (!game_session_crop_deadline_less(deadlines[index - 1U],
				deadlines[index]))
				return (FT_ERR_INVALID_ARGUMENT);
		try
		{
			staged.reserve(40U + deadlines.size() * 16U);
			staged.insert(staged.end(), {'C', 'G', 'S', '1'});
			game_session_append_u32(staged, 1U);
			game_session_append_u32(staged, policy.tick_interval);
			game_session_append_u32(staged, policy.maturity_roll_divisor);
			staged.push_back(policy.wheat_minimum_light_level);
			staged.push_back(policy.paper_reed_minimum_light_level);
			staged.push_back(policy.hydration_radius);
			staged.push_back(0U);
			game_session_append_u64(staged, current_tick);
			game_session_append_u32(staged,
				static_cast<uint32_t>(deadlines.size()));
			for (const CropChunkGrowthDeadline &deadline : deadlines)
			{
				game_session_append_u32(staged,
					static_cast<uint32_t>(deadline.chunk_x));
				game_session_append_u32(staged,
					static_cast<uint32_t>(deadline.chunk_z));
				game_session_append_u64(staged,
					deadline.next_growth_tick);
			}
			game_session_append_u64(staged,
				game_session_crop_state_checksum(staged.data(), staged.size()));
			bytes_out.swap(staged);
		}
		catch (const std::bad_alloc &)
		{
			return (FT_ERR_NO_MEMORY);
		}
		return (FT_ERR_SUCCESS);
	}

	static int32_t game_session_deserialize_crop_growth_state(
		const std::vector<uint8_t> &bytes, CropGrowthPolicy &policy_out,
		uint64_t &current_tick_out,
		std::vector<CropChunkGrowthDeadline> &deadlines_out) noexcept
	{
		std::vector<CropChunkGrowthDeadline> staged;
		uint32_t count;
		if (bytes.size() < 40U || bytes[0] != 'C' || bytes[1] != 'G'
			|| bytes[2] != 'S' || bytes[3] != '1'
			|| game_session_read_u32(bytes, 4U) != 1U)
			return (FT_ERR_INVALID_ARGUMENT);
		count = game_session_read_u32(bytes, 28U);
		if (count > 4096U || bytes.size() != 40U
			+ static_cast<std::size_t>(count) * 16U
			|| bytes[19U] != 0U
			|| game_session_read_u64(bytes, bytes.size() - 8U)
				!= game_session_crop_state_checksum(bytes.data(),
					bytes.size() - 8U))
			return (FT_ERR_INVALID_ARGUMENT);
		CropGrowthPolicy staged_policy = {game_session_read_u32(bytes, 8U),
			game_session_read_u32(bytes, 12U), bytes[16U], bytes[17U],
			bytes[18U]};
		if (staged_policy.tick_interval == 0U
			|| staged_policy.tick_interval > 120000U
			|| staged_policy.maturity_roll_divisor == 0U
			|| staged_policy.maturity_roll_divisor > 1000000U
			|| staged_policy.wheat_minimum_light_level > 15U
			|| staged_policy.paper_reed_minimum_light_level > 15U
			|| staged_policy.hydration_radius > 8U)
			return (FT_ERR_INVALID_ARGUMENT);
		try
		{
			staged.reserve(count);
			for (uint32_t index = 0U; index < count; ++index)
			{
				const std::size_t offset = 32U
					+ static_cast<std::size_t>(index) * 16U;
				CropChunkGrowthDeadline deadline = {
					static_cast<int32_t>(game_session_read_u32(bytes, offset)),
					static_cast<int32_t>(game_session_read_u32(bytes, offset + 4U)),
					game_session_read_u64(bytes, offset + 8U)};
				if (!staged.empty()
					&& !game_session_crop_deadline_less(staged.back(), deadline))
					return (FT_ERR_INVALID_ARGUMENT);
				staged.push_back(deadline);
			}
		}
		catch (const std::bad_alloc &)
		{
			return (FT_ERR_NO_MEMORY);
		}
		policy_out = staged_policy;
		current_tick_out = game_session_read_u64(bytes, 20U);
		deadlines_out.swap(staged);
		return (FT_ERR_SUCCESS);
	}

	static int32_t game_session_find_volcano_square(
		const std::vector<World::RevisionChunkCoordinate> &paid_selected,
		const std::vector<World::RevisionChunkCoordinate> &all_selected,
		std::size_t reserved_chunk_count, uint32_t chunk_width) noexcept
	{
		std::vector<WorldRevisionManager::RevisionChunk> selected_records;
		std::vector<WorldRevisionManager::RevisionChunk> reserved_records;
		int32_t anchor_x = 0;
		int32_t anchor_z = 0;
		int32_t result;

		if (reserved_chunk_count > all_selected.size())
			return (FT_ERR_FULL);
		if (chunk_width < 9U || chunk_width > 16U)
			return (FT_ERR_CONFIGURATION);
		try
		{
			selected_records.reserve(all_selected.size());
			reserved_records.reserve(reserved_chunk_count);
			for (const World::RevisionChunkCoordinate &chunk : all_selected)
			{
				const bool bonus = std::find_if(paid_selected.begin(),
					paid_selected.end(), [&chunk](
						const World::RevisionChunkCoordinate &paid)
						{
							return (paid.chunk_x == chunk.chunk_x
								&& paid.chunk_z == chunk.chunk_z);
						}) == paid_selected.end();
				selected_records.push_back({chunk.chunk_x, chunk.chunk_z, bonus});
			}
			for (std::size_t index = 0U; index < reserved_chunk_count; ++index)
				reserved_records.push_back(
					selected_records[index]);
		}
		catch (...)
		{
			return (FT_ERR_NO_MEMORY);
		}
		result = WorldRevisionChunkSet::find_paid_square_anchor(
			selected_records, reserved_records, chunk_width, anchor_x, anchor_z);
		return (result);
	}

	static int32_t game_session_build_volcano_feature_preview(
		const std::vector<World::RevisionChunkCoordinate> &selected,
		const std::vector<World::RevisionChunkCoordinate> &paid,
		const std::vector<RegenerationWorldFeaturePlan> &plans,
		std::vector<World::RevisionChunkCoordinate> &highlighted) noexcept
	{
		std::vector<WorldRevisionManager::RevisionChunk> selected_records;
		std::vector<WorldRevisionManager::RevisionChunk> reserved;
		std::vector<World::RevisionChunkCoordinate> staged_highlights;
		try
		{
			selected_records.reserve(selected.size());
			reserved.reserve(selected.size());
			staged_highlights.reserve(selected.size());
			for (const World::RevisionChunkCoordinate &chunk : selected)
			{
				const bool bonus = std::find_if(paid.begin(), paid.end(),
					[&chunk](const World::RevisionChunkCoordinate &entry)
					{
						return (entry.chunk_x == chunk.chunk_x
							&& entry.chunk_z == chunk.chunk_z);
					}) == paid.end();
				selected_records.push_back({chunk.chunk_x, chunk.chunk_z, bonus});
			}
			for (const RegenerationWorldFeaturePlan &plan : plans)
			{
				if (plan.kind != REGENERATION_WORLD_FEATURE_VILLAGE
					&& plan.kind
						!= REGENERATION_WORLD_FEATURE_SURFACE_MAGMA_POOL
					&& plan.kind != REGENERATION_WORLD_FEATURE_RUINED_VILLAGE
					&& plan.kind != REGENERATION_WORLD_FEATURE_SHIPWRECK
					&& plan.kind != REGENERATION_WORLD_FEATURE_DESERT_PYRAMID
					&& plan.kind != REGENERATION_WORLD_FEATURE_ANCIENT_CANOPY
					&& plan.kind != REGENERATION_WORLD_FEATURE_SPIDER_NEST)
					continue ;
				std::size_t index = 0U;
				while (index < selected_records.size()
					&& WorldRevisionChunkSet::contains(reserved,
						selected_records[index].chunk_x,
						selected_records[index].chunk_z))
					++index;
				if (index >= selected_records.size())
					return (FT_ERR_FULL);
				reserved.push_back(selected_records[index]);
			}
			for (const RegenerationWorldFeaturePlan &plan : plans)
			{
				if (plan.kind != REGENERATION_WORLD_FEATURE_VOLCANO)
					continue ;
				int32_t anchor_x = 0;
				int32_t anchor_z = 0;
				const int32_t anchor_result =
					WorldRevisionChunkSet::find_paid_square_anchor(
						selected_records, reserved,
						plan.footprint_chunks, anchor_x, anchor_z);
				if (anchor_result != FT_ERR_SUCCESS)
					return (anchor_result);
				for (uint32_t dz = 0U; dz < plan.footprint_chunks; ++dz)
				{
					for (uint32_t dx = 0U; dx < plan.footprint_chunks; ++dx)
					{
						const int64_t x = static_cast<int64_t>(anchor_x) + dx;
						const int64_t z = static_cast<int64_t>(anchor_z) + dz;
						if (x > INT32_MAX || z > INT32_MAX)
							return (FT_ERR_OUT_OF_RANGE);
						const int32_t chunk_x = static_cast<int32_t>(x);
						const int32_t chunk_z = static_cast<int32_t>(z);
						const auto selected_chunk = std::find_if(
							selected_records.begin(), selected_records.end(),
							[chunk_x, chunk_z](
								const WorldRevisionManager::RevisionChunk &entry)
							{
								return (entry.chunk_x == chunk_x
									&& entry.chunk_z == chunk_z);
							});
						if (selected_chunk == selected_records.end())
							return (FT_ERR_INVALID_STATE);
						reserved.push_back(*selected_chunk);
						staged_highlights.push_back({chunk_x, chunk_z});
					}
				}
			}
		}
		catch (...)
		{
			return (FT_ERR_NO_MEMORY);
		}
		highlighted.swap(staged_highlights);
		return (FT_ERR_SUCCESS);
	}

	int32_t game_session_item_save_path(const uint8_t world_id[32],
		char *path_out, std::size_t path_capacity)
	{
		int written;
		std::size_t offset;

		if (world_id == nullptr || path_out == nullptr || path_capacity < 88U)
			return (FT_ERR_INVALID_ARGUMENT);
		bool has_nonzero_world_id = false;
		for (std::size_t index = 0U; index < 32U; ++index)
			if (world_id[index] != 0U)
				has_nonzero_world_id = true;
		if (!has_nonzero_world_id)
			return (FT_ERR_INVALID_ARGUMENT);
		written = std::snprintf(path_out, path_capacity, "saves/world_items/");
		if (written < 0 || static_cast<std::size_t>(written) >= path_capacity)
			return (FT_ERR_OUT_OF_RANGE);
		offset = static_cast<std::size_t>(written);
		for (std::size_t index = 0U; index < 32U; ++index)
		{
			written = std::snprintf(path_out + offset, path_capacity - offset,
				"%02x", static_cast<unsigned int>(world_id[index]));
			if (written != 2)
				return (FT_ERR_OUT_OF_RANGE);
			offset += 2U;
		}
		written = std::snprintf(path_out + offset, path_capacity - offset,
			".wisp");
		if (written != 5 || offset + 5U >= path_capacity)
			return (FT_ERR_OUT_OF_RANGE);
		return (FT_ERR_SUCCESS);
	}

	int32_t game_session_revision_save_path(const char *item_path,
		char *revision_path_out, std::size_t path_capacity)
	{
		const std::size_t item_path_length = item_path == nullptr ? 0U
			: std::strlen(item_path);

		if (item_path_length < 5U || revision_path_out == nullptr
			|| path_capacity <= item_path_length
			|| std::strcmp(item_path + item_path_length - 5U, ".wisp") != 0)
			return (FT_ERR_INVALID_ARGUMENT);
		std::memcpy(revision_path_out, item_path, item_path_length - 5U);
		std::memcpy(revision_path_out + item_path_length - 5U, ".wrv", 5U);
		return (FT_ERR_SUCCESS);
	}

	uint64_t game_session_card_seed(const std::string &seed)
	{
		uint8_t digest[32];
		uint64_t value = 0U;

		sha256_hash(seed.c_str(), std::strlen(seed.c_str()), digest);
		for (uint32_t index = 0U; index < 8U; ++index)
			value |= static_cast<uint64_t>(digest[index]) << (index * 8U);
		return (value == 0U ? 1U : value);
	}

	bool game_session_mesh_is_drawable(const chunk_mesh &mesh)
	{
		return (WorldChunk::mesh_is_drawable(mesh));
	}

	int32_t game_session_decode_chunk_coordinate(uint32_t value) noexcept
	{
		if (value <= static_cast<uint32_t>(
			std::numeric_limits<int32_t>::max()))
			return (static_cast<int32_t>(value));
		return (-1 - static_cast<int32_t>(
			std::numeric_limits<uint32_t>::max() - value));
	}

}

GameSession::GameSession()
		: camera_(), player_character_(), item_catalog_(), recipe_catalog_(), world_items_(), world_entities_(), transaction_journal_(), regeneration_cards_(), regeneration_world_rules_(), regeneration_world_rules_policy_(), regeneration_script_catalog_(), runtime_block_acquisition_config_(), trusted_script_manifest_hash_(0U), regeneration_output_session_id_(0U), configured_regeneration_output_session_id_(0U), chunk_instability_policy_(), chunk_instability_policy_configured_(false), ore_overgrowth_instability_delta_(0), ultimate_greed_instability_delta_(0), biome_rupture_instability_delta_(0), volcano_mark_instability_delta_(0), empty_draw_instability_delta_(0), hand_overflow_instability_delta_(0), volcano_mark_footprint_chunks_(9U), crop_growth_policy_({200U, 3U, 9U, 9U, 4U}), recipe_discovery_authorizer_(nullptr), recipe_discovery_authorizer_user_data_(nullptr), script_catalog_authorizer_(nullptr), script_catalog_authorizer_user_data_(nullptr), processing_station_authorizer_(nullptr), processing_station_authorizer_user_data_(nullptr), processing_station_continuity_validator_(nullptr), processing_station_continuity_user_data_(nullptr), revision_occupancy_provider_(nullptr), revision_occupancy_provider_user_data_(nullptr), revision_clock_provider_(nullptr), revision_clock_provider_user_data_(nullptr), world_(), render_debug_(), revision_occupied_chunks_(), revision_occupied_chunk_x_(0), revision_occupied_chunk_z_(0), revision_active_player_count_(1U), revision_occupancy_valid_(false),
      active_render_distance_(WorldCoordinates::REQUIRED_VISIBLE_DISTANCE), fps_accumulator_(0.0),
      rd_accumulator_(0.0), display_fps_(0.0), frame_ms_(0.0), performance_frame_ms_(16.67),
      fps_frame_count_(0U),
      selected_block_id_(VOXEL_GENERATOR_DIRT_BLOCK), boost_enabled_(false), active_(false),
      revision_preview_visible_(false), render_debug_frame_(0U), cached_ram_mb_(0U),
      cached_vram_mb_(0U), cached_biome_world_x_(0), cached_biome_world_z_(0),
      cached_biome_valid_(false), revision_preview_center_x_(0), revision_preview_center_z_(0),
      revision_preview_identifier_(0U), revision_preview_cache_valid_(false),
      revision_preview_cache_(), pickup_request_id_(1U),
	processing_tick_accumulator_(0.0), error_code_(FT_ERR_SUCCESS)
{
	shield_guard_active_ = false;
	shield_guard_until_tick_ = 0U;
	shield_guard_cooldown_until_tick_ = 0U;
	world_loom_start_committed_ = false;
	player_spawn_x_ = 0.0;
	player_spawn_z_ = 0.0;
	seed_[0] = '\0';
	world_item_save_path_[0] = '\0';
	world_revision_save_path_[0] = '\0';
	cached_biome_name_[0] = '\0';
}

GameSession::GameSession(const GameSession &other)
	    : camera_(), player_character_(), item_catalog_(), recipe_catalog_(), world_items_(), world_entities_(), transaction_journal_(), regeneration_cards_(), regeneration_world_rules_(), regeneration_world_rules_policy_(), regeneration_script_catalog_(), runtime_block_acquisition_config_(), trusted_script_manifest_hash_(0U), regeneration_output_session_id_(0U), configured_regeneration_output_session_id_(0U), chunk_instability_policy_(), chunk_instability_policy_configured_(false), ore_overgrowth_instability_delta_(0), ultimate_greed_instability_delta_(0), biome_rupture_instability_delta_(0), empty_draw_instability_delta_(0), hand_overflow_instability_delta_(0), volcano_mark_footprint_chunks_(9U), crop_growth_policy_({200U, 3U, 9U, 9U, 4U}), recipe_discovery_authorizer_(nullptr), recipe_discovery_authorizer_user_data_(nullptr), script_catalog_authorizer_(nullptr), script_catalog_authorizer_user_data_(nullptr), processing_station_authorizer_(nullptr), processing_station_authorizer_user_data_(nullptr), processing_station_continuity_validator_(nullptr), processing_station_continuity_user_data_(nullptr), revision_occupancy_provider_(nullptr), revision_occupancy_provider_user_data_(nullptr), revision_clock_provider_(nullptr), revision_clock_provider_user_data_(nullptr), world_(), render_debug_(), revision_occupied_chunks_(), revision_occupied_chunk_x_(0), revision_occupied_chunk_z_(0), revision_active_player_count_(1U), revision_occupancy_valid_(false),
      active_render_distance_(WorldCoordinates::REQUIRED_VISIBLE_DISTANCE), fps_accumulator_(0.0),
      rd_accumulator_(0.0), display_fps_(0.0), frame_ms_(0.0), performance_frame_ms_(16.67),
      fps_frame_count_(0U),
      selected_block_id_(VOXEL_GENERATOR_DIRT_BLOCK), boost_enabled_(false), active_(false),
      revision_preview_visible_(false), render_debug_frame_(0U), cached_ram_mb_(0U),
      cached_vram_mb_(0U), cached_biome_world_x_(0), cached_biome_world_z_(0),
      cached_biome_valid_(false), revision_preview_center_x_(0), revision_preview_center_z_(0),
      revision_preview_identifier_(0U), revision_preview_cache_valid_(false),
      revision_preview_cache_(), pickup_request_id_(1U),
	processing_tick_accumulator_(0.0), error_code_(FT_ERR_SUCCESS)
{
	shield_guard_active_ = false;
	shield_guard_until_tick_ = 0U;
	shield_guard_cooldown_until_tick_ = 0U;
	world_loom_start_committed_ = false;
	(void)other;
	player_spawn_x_ = 0.0;
	player_spawn_z_ = 0.0;
	seed_[0] = '\0';
	world_item_save_path_[0] = '\0';
	world_revision_save_path_[0] = '\0';
	cached_biome_name_[0] = '\0';
}

GameSession::~GameSession()
{
	if (this->active_)
		(void)stop();
	/* A terrain publication borrows the world's store. Drain it before
	 * member destruction, including when the final session save fails. */
	(void)this->save_worker_.collect(true);
}

GameSession &GameSession::operator=(const GameSession &other)
{
	(void)other;
	return (*this);
}

void GameSession::reset_session_state()
{
	player_spawn_x_ = 0.0;
	player_spawn_z_ = 0.0;
	fluid_state_.clear();
	entity_state_.clear();
	active_render_distance_ = Settings::instance().render_distance();
	boost_enabled_ = false;
	sprint_tracker_.reset();
	player_roster_.reset("PLAYER");
	player_list_visible_ = false;
	arm_.reset();
	lava_burn_.reset();
	trade_villager_id_ = 0U;
	trade_open_ = false;
	bow_draw_.reset();
	bow_held_ = false;
	projectile_accumulator_ = 0.0;
	audio_.stop_music();
	music_biome_valid_ = false;
	selected_block_id_ = VOXEL_GENERATOR_DIRT_BLOCK;
	pending_primary_presses_ = 0U;
	remesh_only_frames_ = 0U;
	pending_secondary_press_ = false;
	fps_accumulator_ = 0.0;
	fps_frame_count_ = 0U;
	rd_accumulator_ = 0.0;
	display_fps_ = 0.0;
	frame_ms_ = 0.0;
	performance_frame_ms_ = 16.67;
	error_code_ = FT_ERR_SUCCESS;
	pickup_request_id_ = 1U;
	full_pickup_inventory_revision_ = 0U;
	full_pickup_entity_count_ = 0U;
	processing_tick_accumulator_ = 0.0;
	hostile_mobs_.reset(static_cast<uint64_t>(
		std::chrono::steady_clock::now().time_since_epoch().count()));
	shield_guard_active_ = false;
	shield_guard_until_tick_ = 0U;
	shield_guard_cooldown_until_tick_ = 0U;
	next_melee_attack_tick_ = 0U;
	active_ = true;
	world_loom_start_committed_ = false;
}

int GameSession::start(const std::string &seed, ApplicationWindow &window,
	VoxelRenderer &renderer)
{
	uint8_t world_id[32];
	sha256_hash(seed.c_str(), seed.size(), world_id);
	return (this->start_with_world_id_internal(seed, world_id, window, renderer));
}

int GameSession::start_with_world_id(const std::string &seed,
	const uint8_t world_id[32], ApplicationWindow &window,
	VoxelRenderer &renderer)
{
	(void)seed;
	(void)world_id;
	(void)window;
	(void)renderer;
	return (FT_ERR_PERMISSION_DENIED);
}

int GameSession::start_with_world_id_internal(const std::string &seed,
	const uint8_t world_id[32], ApplicationWindow &window,
	VoxelRenderer &renderer)
{
	bool has_nonzero_world_id = false;
	if (world_id == nullptr || seed.size() >= sizeof(this->world_.seed)
		|| seed.find('\0') != std::string::npos)
		return (FT_ERR_INVALID_ARGUMENT);
	for (std::size_t index = 0U; index < 32U; ++index)
		if (world_id[index] != 0U)
			has_nonzero_world_id = true;
	if (!has_nonzero_world_id)
		return (FT_ERR_INVALID_ARGUMENT);
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	if (this->active_)
		return (FT_ERR_INVALID_STATE);
	GameSessionWorldReservationGuard world_reservation(world_id);
	if (world_reservation.result() != FT_ERR_SUCCESS)
		return (world_reservation.result());
	const bool configured_identity = this->character_identity_configured_;
	if (!this->character_identity_configured_)
	{
		bool identity_created = false;
		for (uint32_t attempt = 0U; attempt < 4U && !identity_created;
			++attempt)
		{
			const int32_t random_result = rng_secure_bytes(
				this->character_id_, sizeof(this->character_id_));
			if (random_result != FT_ERR_SUCCESS)
				return (random_result);
			for (uint8_t identity_byte : this->character_id_)
				if (identity_byte != 0U)
				{
					identity_created = true;
					break ;
				}
		}
		if (!identity_created)
			return (FT_ERR_IO);
		this->character_mode_ = WORLD_SAVE_CHARACTER_WORLD_BOUND;
	}
	std::vector<uint8_t> card_session_bytes;
	std::vector<uint8_t> regeneration_rules_bytes;
	std::vector<uint8_t> chunk_instability_bytes;
	std::vector<uint8_t> revision_metadata_bytes;
	std::vector<uint8_t> crop_growth_policy_bytes;
	std::vector<uint8_t> host_config_state_bytes;
	this->revision_server_checkpoint_state_.clear();
	uint64_t restored_output_session_id = 0U;
	uint32_t restored_host_config_version = 0U;
	uint8_t restored_character_id[32] = {};
	uint32_t restored_character_mode =
		WORLD_SAVE_CHARACTER_WORLD_BOUND;
	const uint64_t card_seed = game_session_card_seed(seed);
	const char *startup_restore_stage = "item-catalog-initialization";
	sha256_hash(seed.c_str(), seed.size(), this->world_seed_hash_);
	std::memcpy(this->world_id_, world_id, sizeof(this->world_id_));

	processing_tick_accumulator_ = 0.0;
	crop_chunk_growth_deadlines_.clear();
	regeneration_output_session_id_ =
		configured_regeneration_output_session_id_;
	error_code_ = item_catalog_.initialize();
	if (error_code_ != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr, "[Session] startup failed stage=%s error=%d\n",
			startup_restore_stage, error_code_);
		return (error_code_);
	}
	for (const RuntimeBlockAcquisitionConfig &rule
		: this->runtime_block_acquisition_config_)
	{
		error_code_ = this->item_catalog_.register_runtime_block_rule(
			rule.block_id, rule.policy, rule.item_id);
		if (error_code_ != FT_ERR_SUCCESS)
			break ;
	}
	if (error_code_ == FT_ERR_SUCCESS)
	{
		uint32_t runtime_rule_count = 0U;
		error_code_ = this->item_catalog_.validate_runtime_coverage(
			&runtime_rule_count);
	}
	if (error_code_ != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr,
			"[Session] startup failed stage=runtime-block-acquisition error=%d\n",
			error_code_);
		(void)this->item_catalog_.destroy();
		return (error_code_);
	}
	startup_restore_stage = "recipe-catalog-initialization";
	error_code_ = recipe_catalog_.initialize(item_catalog_);
	if (error_code_ == FT_ERR_SUCCESS)
	{
		/* The grid is a view of the recipes; without it the screen still
		 * shows the inventory. */
		const int32_t grid_error = crafting_grid_.initialize(recipe_catalog_);
		if (grid_error != FT_ERR_SUCCESS)
			std::fprintf(stderr, "[Session] crafting grid unavailable error=%d\n",
				grid_error);
		for (const std::string &problem : crafting_grid_.problems())
			std::fprintf(stderr, "[Session] crafting grid: %s\n", problem.c_str());
	}
	if (error_code_ != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr, "[Session] startup failed stage=%s error=%d\n",
			startup_restore_stage, error_code_);
		(void)item_catalog_.destroy();
		return (error_code_);
	}
	for (const ConfiguredRecipeDiscoverySource &source
		: this->recipe_discovery_sources_)
	{
		error_code_ = this->recipe_catalog_.register_discovery_source(
			source.source_type_id, source.source_id, source.recipe_id);
		if (error_code_ != FT_ERR_SUCCESS)
		{
			(void)this->recipe_catalog_.destroy();
			(void)this->item_catalog_.destroy();
			return (error_code_);
		}
	}
	const uint32_t loot_discovery_tables[] = {
		MINECRAFT_LOOT_RUINED_CACHE,
		MINECRAFT_LOOT_SHIPWRECK_CACHE,
		MINECRAFT_LOOT_SHIPWRECK_CACHE_REWARD,
		MINECRAFT_LOOT_SHIPWRECK_CACHE_HIGH_REWARD,
		MINECRAFT_LOOT_DESERT_PYRAMID_CACHE,
		MINECRAFT_LOOT_ANCIENT_CANOPY_CACHE,
		MINECRAFT_LOOT_SPIDER_NEST_CACHE};
	for (uint32_t index = 0U;
		index < sizeof(loot_discovery_tables) / sizeof(loot_discovery_tables[0]);
		++index)
	{
		MinecraftLootRecipeDiscovery discovery = {};
		error_code_ = MinecraftLootCatalog::resolve_recipe_discovery(
			loot_discovery_tables[index], &discovery);
		if (error_code_ == FT_ERR_SUCCESS)
			error_code_ = this->recipe_catalog_.register_discovery_source(
				discovery.source_type_id, discovery.source_id,
				discovery.recipe_id);
		if (error_code_ != FT_ERR_SUCCESS)
		{
			(void)this->recipe_catalog_.destroy();
			(void)this->item_catalog_.destroy();
			return (error_code_);
		}
	}
	for (uint32_t recipe_id : RECIPE_RESEARCH_RECIPE_IDS)
	{
		error_code_ = this->recipe_catalog_.register_discovery_source(
			RECIPE_RESEARCH_SOURCE_TYPE, recipe_id, recipe_id);
		if (error_code_ != FT_ERR_SUCCESS)
		{
			(void)this->recipe_catalog_.destroy();
			(void)this->item_catalog_.destroy();
			return (error_code_);
		}
	}
	startup_restore_stage = "world-item-store-initialization";
	error_code_ = world_items_.initialize();
	if (error_code_ != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr, "[Session] startup failed stage=%s error=%d\n",
			startup_restore_stage, error_code_);
		(void)recipe_catalog_.destroy();
		(void)item_catalog_.destroy();
		return (error_code_);
	}
	startup_restore_stage = "world-entity-store-initialization";
	error_code_ = world_entities_.initialize();
	if (error_code_ != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr, "[Session] startup failed stage=%s error=%d\n",
			startup_restore_stage, error_code_);
		(void)world_items_.destroy();
		(void)recipe_catalog_.destroy();
		(void)item_catalog_.destroy();
		return (error_code_);
	}
	startup_restore_stage = "world-spawner-store-initialization";
	error_code_ = world_spawners_.initialize();
	if (error_code_ != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr, "[Session] startup failed stage=%s error=%d\n",
			startup_restore_stage, error_code_);
		(void)world_entities_.destroy();
		(void)world_items_.destroy();
		(void)recipe_catalog_.destroy();
		(void)item_catalog_.destroy();
		return (error_code_);
	}
	startup_restore_stage = "transaction-journal-initialization";
	error_code_ = transaction_journal_.initialize();
	if (error_code_ != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr, "[Session] startup failed stage=%s error=%d\n",
			startup_restore_stage, error_code_);
		(void)world_entities_.destroy();
		(void)world_items_.destroy();
		(void)recipe_catalog_.destroy();
		(void)item_catalog_.destroy();
		return (error_code_);
	}
	startup_restore_stage = "save-path-setup";
	error_code_ = game_session_item_save_path(this->world_id_,
		world_item_save_path_,
		sizeof(world_item_save_path_));
	if (error_code_ == FT_ERR_SUCCESS)
		error_code_ = game_session_revision_save_path(world_item_save_path_,
			world_revision_save_path_, sizeof(world_revision_save_path_));
	if (error_code_ == FT_ERR_SUCCESS)
		error_code_ = file_create_directories("saves/world_items", 0700);
	if (error_code_ == FT_ERR_SUCCESS)
		error_code_ = GameSessionPersistence::recover_world_bundle_import(
			world_item_save_path_, world_revision_save_path_);
	if (error_code_ != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr, "[Session] startup failed stage=%s error=%d\n",
			startup_restore_stage, error_code_);
		(void)transaction_journal_.destroy();
		(void)world_entities_.destroy();
		(void)world_items_.destroy();
		(void)recipe_catalog_.destroy();
		(void)item_catalog_.destroy();
		return (error_code_);
	}
	startup_restore_stage = "world-initialization";
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
	std::fprintf(stderr, "World startup: initializing world\n");
	#endif
	    error_code_ = world_.initialize_for_world(seed.c_str(), this->world_id_);
	    fluids_.reset();
	    fluids_.attach(world_);
	    plants_.reset();
	    plants_.attach(world_);
    if (error_code_ != FT_ERR_SUCCESS)
    {
		std::fprintf(stderr, "[Session] startup failed stage=%s error=%d\n",
			startup_restore_stage, error_code_);
		(void)transaction_journal_.destroy();
		(void)world_entities_.destroy();
		(void)world_items_.destroy();
		(void)recipe_catalog_.destroy();
		(void)item_catalog_.destroy();
        return error_code_;
    }
	error_code_ = world_.attach_entity_stores(world_entities_,
		world_spawners_, world_items_, item_catalog_);
	if (error_code_ != FT_ERR_SUCCESS)
	{
		world_.destroy();
		(void)transaction_journal_.destroy();
		(void)world_spawners_.destroy();
		(void)world_entities_.destroy();
		(void)world_items_.destroy();
		(void)recipe_catalog_.destroy();
		(void)item_catalog_.destroy();
		return (error_code_);
	}
	error_code_ = world_.set_generation_checkpoint_callback(
		&GameSession::save_snapshot_callback, this);
	if (error_code_ != FT_ERR_SUCCESS)
	{
		world_.destroy();
		(void)transaction_journal_.destroy();
		(void)world_spawners_.destroy();
		(void)world_entities_.destroy();
		(void)world_items_.destroy();
		(void)recipe_catalog_.destroy();
		(void)item_catalog_.destroy();
		return (error_code_);
	}
	if (error_code_ == FT_ERR_SUCCESS && chunk_instability_policy_configured_)
		error_code_ = world_.configure_chunk_instability(
			chunk_instability_policy_);
	if (error_code_ != FT_ERR_SUCCESS)
	{
		world_.destroy();
		(void)transaction_journal_.destroy();
		(void)world_entities_.destroy();
		(void)world_items_.destroy();
		(void)recipe_catalog_.destroy();
		(void)item_catalog_.destroy();
		return (error_code_);
	}
	startup_restore_stage = "regeneration-world-rules-initialization";
	error_code_ = initialize_regeneration_world_rules();
	if (error_code_ != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr, "[Session] startup failed stage=%s error=%d\n",
			startup_restore_stage, error_code_);
		world_.destroy();
		(void)transaction_journal_.destroy();
		(void)world_entities_.destroy();
		(void)world_items_.destroy();
		(void)recipe_catalog_.destroy();
		(void)item_catalog_.destroy();
		return (error_code_);
	}
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
	std::fprintf(stderr, "World startup: world initialized\n");
	#endif
    error_code_ = player_character_.initialize();
    if (error_code_ != FT_ERR_SUCCESS)
    {
        (void)regeneration_world_rules_.destroy();
        world_.destroy();
		(void)transaction_journal_.destroy();
		(void)world_entities_.destroy();
		(void)world_items_.destroy();
		(void)recipe_catalog_.destroy();
		(void)item_catalog_.destroy();
        return error_code_;
    }
	/* Snapshot restore below replaces this default for existing worlds. */
	player_character_.set_hit_points(PLAYER_INITIAL_HIT_POINTS);
	{
		game_inventory &inventory = player_character_.get_inventory();

		inventory.resize(30U);
		if (inventory.get_error() == FT_ERR_SUCCESS)
			inventory.set_weight_limit(std::numeric_limits<int32_t>::max());
		error_code_ = inventory.get_error();
		if (error_code_ != FT_ERR_SUCCESS)
		{
			(void)regeneration_world_rules_.destroy();
			player_character_.destroy();
			world_.destroy();
			(void)transaction_journal_.destroy();
			(void)world_entities_.destroy();
			(void)world_items_.destroy();
			(void)recipe_catalog_.destroy();
			(void)item_catalog_.destroy();
			return (error_code_);
		}
	}
	{
		startup_restore_stage = "load-session-snapshot";
		const file_type save_type = file_get_type(world_item_save_path_);
		if (save_type == FILE_TYPE_REGULAR)
			error_code_ = GameSessionPersistence::
				load_file_with_revision_server_checkpoint_and_host_config(
				world_item_save_path_, player_character_, world_items_,
				recipe_catalog_, transaction_journal_, card_session_bytes,
				regeneration_rules_bytes, chunk_instability_bytes,
				revision_metadata_bytes, fluid_state_, entity_state_,
				crop_growth_policy_bytes, &restored_output_session_id,
				this->revision_server_checkpoint_state_,
				host_config_state_bytes);
		if (error_code_ == FT_ERR_SUCCESS
			&& restored_output_session_id != 0U)
		{
			if (regeneration_output_session_id_ != 0U
				&& regeneration_output_session_id_
					!= restored_output_session_id)
				error_code_ = FT_ERR_INVALID_STATE;
			else
				regeneration_output_session_id_ = restored_output_session_id;
		}
		else if (save_type != FILE_TYPE_REGULAR
			&& save_type != FILE_TYPE_MISSING)
			error_code_ = FT_ERR_INVALID_PATH;
	}
	if (error_code_ == FT_ERR_SUCCESS && !host_config_state_bytes.empty())
	{
		uint64_t persisted_policy_hash = 0U;
		uint64_t configured_policy_hash = 0U;
		error_code_ = game_session_deserialize_host_config_state(
			host_config_state_bytes, this->world_id_, this->world_seed_hash_,
			&persisted_policy_hash,
			&restored_host_config_version, restored_character_id,
			&restored_character_mode);
		if (error_code_ == FT_ERR_SUCCESS
			&& configured_identity
			&& (std::memcmp(this->character_id_, restored_character_id, 32U) != 0
				|| this->character_mode_ != restored_character_mode))
			error_code_ = FT_ERR_CONFIGURATION;
		if (error_code_ == FT_ERR_SUCCESS)
		{
			std::memcpy(this->character_id_, restored_character_id, 32U);
			this->character_mode_ = restored_character_mode;
		}
		if (error_code_ == FT_ERR_SUCCESS)
			error_code_ = game_session_host_configuration_hash(
				this->runtime_block_acquisition_config_,
				this->trusted_script_manifest_hash_,
				&configured_policy_hash);
		if (error_code_ == FT_ERR_SUCCESS
			&& persisted_policy_hash != configured_policy_hash)
			error_code_ = FT_ERR_CONFIGURATION;
		if (error_code_ != FT_ERR_SUCCESS)
			startup_restore_stage = "host-configuration-restore";
	}
	if (error_code_ == FT_ERR_SUCCESS && restored_host_config_version < 2U)
	{
		const uint64_t legacy_session_id = restored_output_session_id != 0U
			? restored_output_session_id
			: (this->regeneration_output_session_id_ != 0U
				? this->regeneration_output_session_id_ : card_seed);
		GameTransactionJournal::Record latest_host_output = {};
		const int32_t history_result = this->transaction_journal_.latest(
			game_session_regeneration_host_output_scope(legacy_session_id),
			REGENERATION_HOST_OUTPUT_TRANSACTION_TYPE, &latest_host_output);
		if (history_result == FT_ERR_SUCCESS)
		{
			if (this->legacy_host_output_world_authorizer_ == nullptr
				|| !this->legacy_host_output_world_authorizer_(this->world_id_,
					legacy_session_id,
					this->regeneration_host_output_user_data_))
				error_code_ = FT_ERR_CONFIGURATION;
		}
		else if (history_result != FT_ERR_NOT_FOUND)
			error_code_ = history_result;
		if (error_code_ != FT_ERR_SUCCESS)
			startup_restore_stage = "legacy-host-output-world-binding";
	}
	if (error_code_ == FT_ERR_SUCCESS
		&& regeneration_output_session_id_ == 0U)
	{
		if (this->regeneration_host_output_prepare_ != nullptr)
			error_code_ = FT_ERR_CONFIGURATION;
		else
			regeneration_output_session_id_ = card_seed;
	}
	if (error_code_ == FT_ERR_SUCCESS && !crop_growth_policy_bytes.empty())
	{
		if (crop_growth_policy_bytes.size() >= 40U
			&& crop_growth_policy_bytes[0] == 'C'
			&& crop_growth_policy_bytes[1] == 'G'
			&& crop_growth_policy_bytes[2] == 'S'
			&& crop_growth_policy_bytes[3] == '1')
		{
			CropGrowthPolicy restored_policy = {};
			uint64_t restored_tick = 0U;
			error_code_ = game_session_deserialize_crop_growth_state(
				crop_growth_policy_bytes, restored_policy, restored_tick,
				crop_chunk_growth_deadlines_);
			if (error_code_ == FT_ERR_SUCCESS)
			{
				crop_growth_policy_ = restored_policy;
				world_.current_tick = restored_tick;
			}
		}
		else if (crop_growth_policy_bytes.size() != 16U
			&& crop_growth_policy_bytes.size() != 20U)
			error_code_ = FT_ERR_INVALID_ARGUMENT;
		else if (error_code_ == FT_ERR_SUCCESS)
		{
			CropGrowthPolicy restored_policy = {
				game_session_read_u32(crop_growth_policy_bytes, 0U),
				game_session_read_u32(crop_growth_policy_bytes, 4U),
			crop_growth_policy_bytes[8U], crop_growth_policy_bytes[9U],
			crop_growth_policy_bytes.size() == 20U
				? crop_growth_policy_bytes[10U] : static_cast<uint8_t>(4U)};
			if (restored_policy.tick_interval == 0U
				|| restored_policy.tick_interval > 120000U
				|| restored_policy.maturity_roll_divisor == 0U
				|| restored_policy.maturity_roll_divisor > 1000000U
				|| restored_policy.wheat_minimum_light_level > 15U
				|| restored_policy.paper_reed_minimum_light_level > 15U
				|| (crop_growth_policy_bytes.size() == 16U
					&& crop_growth_policy_bytes[10U] != 0U)
				|| restored_policy.hydration_radius > 8U)
				error_code_ = FT_ERR_INVALID_ARGUMENT;
			else
			{
				const std::size_t padding_start =
					crop_growth_policy_bytes.size() == 20U ? 11U : 10U;
				for (std::size_t index = padding_start;
					index < crop_growth_policy_bytes.size(); ++index)
					if (crop_growth_policy_bytes[index] != 0U)
						error_code_ = FT_ERR_INVALID_ARGUMENT;
			}
			if (error_code_ == FT_ERR_SUCCESS)
				crop_growth_policy_ = restored_policy;
		}
	}
	if (error_code_ == FT_ERR_SUCCESS && !fluid_state_.empty())
	{
		startup_restore_stage = "restore-fluid-state";
		error_code_ = world_.deserialize_fluid_state(fluid_state_.data(),
			fluid_state_.size());
	}
	if (error_code_ == FT_ERR_SUCCESS)
	{
		startup_restore_stage = "restore-entity-and-spawner-state";
		if (entity_state_.empty())
			error_code_ = GameSessionEntityState::serialize(world_entities_,
				world_spawners_, entity_state_);
		if (error_code_ == FT_ERR_SUCCESS && !entity_state_.empty())
			error_code_ = GameSessionEntityState::restore(entity_state_.data(),
				entity_state_.size(), world_entities_, world_spawners_);
	}
	if (error_code_ == FT_ERR_SUCCESS)
	{
		startup_restore_stage = "restore-revision-metadata";
		if (!revision_metadata_bytes.empty())
			error_code_ = world_.deserialize_revision_metadata(
				revision_metadata_bytes.data(), revision_metadata_bytes.size());
		else
		{
			const file_type revision_save_type =
				file_get_type(world_revision_save_path_);
			if (revision_save_type == FILE_TYPE_REGULAR)
				error_code_ = world_.load_revision_metadata(
					world_revision_save_path_);
			else if (revision_save_type != FILE_TYPE_MISSING)
				error_code_ = FT_ERR_INVALID_PATH;
		}
	}
	if (error_code_ == FT_ERR_SUCCESS && !chunk_instability_bytes.empty())
	{
		startup_restore_stage = "restore-chunk-instability";
		if (!world_.is_chunk_instability_configured())
			error_code_ = FT_ERR_CONFIGURATION;
		else
			error_code_ = world_.deserialize_chunk_instability(
				chunk_instability_bytes.data(), chunk_instability_bytes.size());
	}
	if (error_code_ == FT_ERR_SUCCESS)
	{
		startup_restore_stage = "restore-card-session";
		error_code_ = regeneration_cards_.set_action_session_id(
			regeneration_output_session_id_);
	}
	if (error_code_ == FT_ERR_SUCCESS)
	{
		startup_restore_stage = "restore-card-session";
		if (card_session_bytes.empty())
		{
			error_code_ = this->regeneration_cards_.initialize(4U, card_seed);
			std::size_t context_index = 0U;
			while (context_index < this->_regeneration_script_context.size())
			{
				if (error_code_ != FT_ERR_SUCCESS)
					break ;
				error_code_ = this->regeneration_cards_.register_script_context_key(
					this->_regeneration_script_context[context_index].first);
				++context_index;
			}
			if (error_code_ == FT_ERR_SUCCESS
				&& !this->regeneration_script_catalog_.empty())
				error_code_ = this->regeneration_cards_.load_script_catalog(
					this->regeneration_script_catalog_.data(),
					static_cast<uint32_t>(this->regeneration_script_catalog_.size()),
					this->trusted_script_manifest_hash_,
					this->regeneration_world_rules_policy_.generation_manifest_hash);
		}
		else
			error_code_ = this->regeneration_cards_.restore_snapshot(
				card_session_bytes.data(), card_session_bytes.size(),
				this->regeneration_script_catalog_.empty() ? nullptr
					: this->regeneration_script_catalog_.data(),
				static_cast<uint32_t>(this->regeneration_script_catalog_.size()),
				this->trusted_script_manifest_hash_,
				this->regeneration_world_rules_policy_.generation_manifest_hash);
		if (error_code_ == FT_ERR_SUCCESS && !card_session_bytes.empty())
		{
			std::vector<uint32_t> restored_context_keys;
			error_code_ = this->regeneration_cards_.get_script_context_keys(
				restored_context_keys);
			if (error_code_ == FT_ERR_SUCCESS
				&& restored_context_keys.size()
					!= this->_regeneration_script_context.size())
				error_code_ = FT_ERR_CONFIGURATION;
			std::size_t context_index = 0U;
			while (context_index < restored_context_keys.size()
				&& error_code_ == FT_ERR_SUCCESS)
			{
				if (restored_context_keys[context_index]
					!= this->_regeneration_script_context[context_index].first)
					error_code_ = FT_ERR_CONFIGURATION;
				++context_index;
			}
		}
		if (error_code_ == FT_ERR_SUCCESS && card_session_bytes.empty())
		{
			std::size_t context_index = 0U;
			while (context_index < this->_regeneration_script_context.size())
			{
				const auto &entry = this->_regeneration_script_context[context_index];
				if (this->_regeneration_script_context_is_set[context_index] == FT_TRUE)
					error_code_ = this->regeneration_cards_.set_script_context_value(
						entry.first, entry.second);
				else
					error_code_ = this->regeneration_cards_.clear_script_context_value(
						entry.first);
				if (error_code_ != FT_ERR_SUCCESS)
					break ;
				++context_index;
			}
		}
	}
	if (error_code_ == FT_ERR_SUCCESS)
	{
		startup_restore_stage = "synchronize-item-instance-allocator";
		error_code_ = synchronize_item_instance_id_allocator();
	}
	if (error_code_ == FT_ERR_SUCCESS)
	{
		startup_restore_stage = "migrate-equipped-item-identities";
		error_code_ = game_session_assign_equipped_instance_ids(
			this->player_character_, this->recipe_catalog_);
	}
	if (error_code_ == FT_ERR_SUCCESS)
	{
		startup_restore_stage = "validate-physical-item-identities";
		error_code_ = validate_physical_item_identity_uniqueness();
	}
	if (error_code_ == FT_ERR_SUCCESS && !regeneration_rules_bytes.empty())
	{
		startup_restore_stage = "restore-regeneration-rules";
		error_code_ = regeneration_world_rules_.deserialize(
			regeneration_rules_bytes.data(), regeneration_rules_bytes.size(),
			world_.voxel_generation_settings(),
			regeneration_world_rules_policy_);
	}
	if (error_code_ == FT_ERR_SUCCESS)
	{
		startup_restore_stage = "restore-committed-revision";
		error_code_ = world_.restore_committed_revision(
			regeneration_world_rules_);
	}
	if (error_code_ == FT_ERR_SUCCESS)
		world_loom_start_committed_ = world_.revision_barriers_active();
	if (error_code_ == FT_ERR_SUCCESS && world_loom_start_committed_
		&& !world_.revision_replaying_completed_generation()
		&& revision_clock_provider_ == nullptr)
		error_code_ = FT_ERR_CONFIGURATION;
	if (error_code_ == FT_ERR_SUCCESS && world_loom_start_committed_
		&& !world_.revision_replaying_completed_generation())
		error_code_ = update_revision_occupancy();
	if (error_code_ == FT_ERR_SUCCESS)
	{
		startup_restore_stage = "recover-pending-transactions";
		error_code_ = recover_pending_transactions();
	}
	if (error_code_ == FT_ERR_SUCCESS)
		error_code_ = WorldItemPickupTransaction::next_request_id(
			transaction_journal_, &pickup_request_id_);
	if (error_code_ == FT_ERR_SUCCESS)
	{
		camera_.initialize();
		if (world_.revision_barriers_active()
			&& game_session_revision_barrier_blocks_position(world_, camera_.x,
				camera_.z))
		{
			/* A restored committed revision can reserve the default spawn when
			 * the player was elsewhere at commit time. Resume from the saved
			 * player position rather than teleporting through that barrier. */
			camera_.x = static_cast<double>(player_character_.get_x());
			camera_.z = static_cast<double>(player_character_.get_z());
			if (game_session_revision_barrier_blocks_position(world_, camera_.x,
					camera_.z))
				error_code_ = FT_ERR_INVALID_STATE;
		}
		if (error_code_ == FT_ERR_SUCCESS)
		{
			PlayerController::spawn_player_on_ground(&camera_, world_);
			if (world_.revision_barriers_active()
				&& game_session_revision_barrier_blocks_position(world_, camera_.x,
					camera_.z))
				error_code_ = FT_ERR_INVALID_STATE;
		}
		if (error_code_ == FT_ERR_SUCCESS)
		{
			player_spawn_x_ = camera_.x;
			player_spawn_z_ = camera_.z;
			sync_player_character_location();
		}
	}
	if (error_code_ != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr,
			"[Session] startup restore failed stage=%s error=%d\n",
			startup_restore_stage, error_code_);
		(void)regeneration_world_rules_.destroy();
		if (regeneration_cards_.is_initialized())
			(void)regeneration_cards_.destroy();
		player_character_.destroy();
		world_.destroy();
		(void)transaction_journal_.destroy();
		(void)world_entities_.destroy();
		(void)world_spawners_.destroy();
		(void)world_items_.destroy();
		(void)recipe_catalog_.destroy();
		(void)item_catalog_.destroy();
		return (error_code_);
	}
    {
        int32_t analytics_error;

        analytics_error = RuntimeAnalytics::begin_world_session();
        if (analytics_error != FT_ERR_SUCCESS)
            std::fprintf(stderr, "Analytics: unable to open world report (%d)\n",
                analytics_error);
    }
    std::strncpy(seed_, seed.c_str(), sizeof(seed_) - 1);
    seed_[sizeof(seed_) - 1] = '\0';
    villagers_.reset(VillageGenerator::seed_hash(seed_),
        static_cast<uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    /* Only the minimum playable envelope is needed while loading. Streaming
     * the full configured distance here competes with the chunks that gate
     * startup and can make the loading screen appear hung. */
    active_render_distance_ = WorldCoordinates::MIN_RENDER_DISTANCE;
    boost_enabled_ = false;
    sprint_tracker_.reset();
    player_roster_.reset("PLAYER");
    player_list_visible_ = false;
    arm_.reset();
    lava_burn_.reset();
    trade_villager_id_ = 0U;
    trade_open_ = false;
    bow_draw_.reset();
    bow_held_ = false;
    projectile_accumulator_ = 0.0;
    audio_.stop_music();
    music_biome_valid_ = false;
    revision_preview_visible_ = false;
    render_debug_frame_ = 0U;
    cached_ram_mb_ = 0U;
    cached_vram_mb_ = 0U;
    cached_biome_valid_ = false;
    cached_biome_name_[0] = '\0';
    revision_preview_cache_valid_ = false;
    revision_preview_cache_.clear();
    selected_block_id_ = VOXEL_GENERATOR_DIRT_BLOCK;
    pending_primary_presses_ = 0U;
    remesh_only_frames_ = 0U;
    pending_secondary_press_ = false;
    fps_accumulator_ = 0.0;
    fps_frame_count_ = 0U;
    rd_accumulator_ = 0.0;
    display_fps_ = 0.0;
    frame_ms_ = 0.0;
    performance_frame_ms_ = 16.67;
    error_code_ = FT_ERR_SUCCESS;
		processing_tick_accumulator_ = 0.0;
	active_ = true;
	if (this->regeneration_host_output_prepare_ != nullptr)
	{
		error_code_ = this->recover_regeneration_host_outputs();
		if (error_code_ != FT_ERR_SUCCESS)
		{
			this->stop();
			return (error_code_);
		}
	}
    /* Sound output only for real play, never in headless runs. A missing
     * device only means silence. */
    (void)audio_.initialize(window.is_gpu_mode());
    game_audio_.bind(&audio_);
    game_audio_.bind_world(&world_);
    game_audio_.reset();
    if (window.is_gpu_mode() && window.get_gpu_window() && renderer.get_gpu_renderer() == nullptr)
    {
        error_code_ = renderer.initialize_gpu(window.get_gpu_window()->get_width(),
                                              window.get_gpu_window()->get_height());
        if (error_code_ != FT_ERR_SUCCESS)
        {
            stop();
			return (error_code_);
        }
    }
    renderer.preload_assets();
	world_reservation.commit();
    return FT_ERR_SUCCESS;
}

int32_t GameSession::start_from_catalog_admitted(WorldSaveCatalog &catalog,
	const uint8_t world_id[32], uint64_t actor_id, uint64_t request_id,
	bool host_reports_friend, const uint8_t character_id[32],
	uint32_t character_mode, const uint8_t source_world_id[32],
	bool character_is_new, ApplicationWindow &window,
	VoxelRenderer &renderer)
{
	WorldSaveDefinition definition = {};
	if (world_id == nullptr || character_id == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	if (this->active_ || this->active_join_catalog_ != nullptr)
		return (FT_ERR_INVALID_STATE);
	int32_t find_result =
		GameSessionPersistence::recover_catalog_world_deletions(catalog,
			world_id);
	if (find_result == FT_ERR_SUCCESS)
		find_result = catalog.find(world_id, &definition);
	if (find_result != FT_ERR_SUCCESS)
		return (find_result);
	if (definition.generator_version != VOXEL_GENERATOR_VERSION
		|| definition.ruleset_version != WORLD_SAVE_CURRENT_RULESET_VERSION)
		return (FT_ERR_CONFIGURATION);
	if (this->character_identity_configured_
		&& (std::memcmp(this->character_id_, character_id, 32U) != 0
			|| this->character_mode_ != character_mode))
		return (FT_ERR_INVALID_STATE);
	const bool identity_was_configured = this->character_identity_configured_;
	uint8_t lease_id[32] = {};
	int32_t result = catalog.reserve_join(world_id, actor_id, request_id,
		host_reports_friend, character_id, character_mode, source_world_id,
		character_is_new, VOXEL_GENERATOR_VERSION,
		WORLD_SAVE_CURRENT_RULESET_VERSION, lease_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (!identity_was_configured)
	{
		result = this->configure_character_identity(character_id,
			character_mode);
		if (result != FT_ERR_SUCCESS)
		{
			(void)catalog.release_join(lease_id);
			return (result);
		}
	}
	result = this->start_with_world_id_internal(definition.seed,
		definition.world_id,
		window, renderer);
	if (result == FT_ERR_SUCCESS)
		result = catalog.validate_join_lease(lease_id);
	if (result == FT_ERR_SUCCESS)
	{
		this->active_join_catalog_ = &catalog;
		std::memcpy(this->active_join_lease_id_, lease_id, 32U);
		return (FT_ERR_SUCCESS);
	}
	if (this->active_)
	{
		this->active_join_catalog_ = &catalog;
		std::memcpy(this->active_join_lease_id_, lease_id, 32U);
		const int32_t stop_result = this->stop();
		if (stop_result != FT_ERR_SUCCESS)
			return (stop_result);
	}
	else
		(void)catalog.release_join(lease_id);
	if (!identity_was_configured)
	{
		std::memset(this->character_id_, 0, sizeof(this->character_id_));
		this->character_mode_ = WORLD_SAVE_CHARACTER_WORLD_BOUND;
		this->character_identity_configured_ = false;
	}
	return (result);
}

int32_t GameSession::create_and_start_catalog_world(
	WorldSaveCatalog &catalog, const std::string &name, const std::string &seed,
	uint64_t owner_actor_id, uint32_t difficulty, uint32_t ownership_mode,
	uint32_t access_policy, uint32_t spawn_policy,
	uint32_t character_admission, uint32_t maximum_players,
	ApplicationWindow &window, VoxelRenderer &renderer,
	WorldSaveDefinition *definition_out) noexcept
{
	WorldSaveDefinition definition = {};
	uint8_t character_id[32] = {};
	uint8_t request_id_bytes[8] = {};
	uint64_t request_id = 0U;
	if (definition_out == nullptr || owner_actor_id == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	if (this->active_ || this->active_join_catalog_ != nullptr
		|| this->character_identity_configured_)
		return (FT_ERR_INVALID_STATE);
	int32_t result = rng_secure_bytes(character_id, sizeof(character_id));
	if (result == FT_ERR_SUCCESS)
		result = rng_secure_bytes(request_id_bytes, sizeof(request_id_bytes));
	if (result != FT_ERR_SUCCESS)
		return (result);
	bool character_id_nonzero = false;
	for (uint8_t identity_byte : character_id)
		if (identity_byte != 0U)
			character_id_nonzero = true;
	for (uint32_t index = 0U; index < sizeof(request_id_bytes); ++index)
		request_id |= static_cast<uint64_t>(request_id_bytes[index])
			<< (index * 8U);
	if (!character_id_nonzero || request_id == 0U)
		return (FT_ERR_IO);
	result = catalog.create(name, seed, owner_actor_id, difficulty,
		ownership_mode, access_policy, spawn_policy, character_admission,
		maximum_players, &definition);
	if (result != FT_ERR_SUCCESS)
		return (result);
	*definition_out = std::move(definition);
	result = this->configure_character_identity(character_id,
		WORLD_SAVE_CHARACTER_WORLD_BOUND);
	if (result == FT_ERR_SUCCESS)
		result = this->start_from_catalog_admitted(catalog,
			definition_out->world_id, owner_actor_id, request_id, false,
			character_id, WORLD_SAVE_CHARACTER_WORLD_BOUND, nullptr, true,
			window, renderer);
	if (result != FT_ERR_SUCCESS && !this->active_)
	{
		std::memset(this->character_id_, 0, sizeof(this->character_id_));
		this->character_mode_ = WORLD_SAVE_CHARACTER_WORLD_BOUND;
		this->character_identity_configured_ = false;
	}
	return (result);
}

int GameSession::start_from_catalog(const WorldSaveCatalog &catalog,
	const uint8_t world_id[32], ApplicationWindow &window,
	VoxelRenderer &renderer)
{
	(void)catalog;
	(void)world_id;
	(void)window;
	(void)renderer;
	return (FT_ERR_PERMISSION_DENIED);
}

int32_t GameSession::configure_character_identity(
	const uint8_t character_id[32], uint32_t character_mode) noexcept
{
	if (character_id == nullptr
		|| (character_mode != WORLD_SAVE_CHARACTER_WORLD_BOUND
			&& character_mode != WORLD_SAVE_CHARACTER_PORTABLE))
		return (FT_ERR_INVALID_ARGUMENT);
	for (std::size_t index = 0U; index < 32U; ++index)
		if (character_id[index] != 0U)
		{
			if (this->active_)
				return (FT_ERR_INVALID_STATE);
			if (this->character_identity_configured_)
				return (std::memcmp(this->character_id_, character_id, 32U) == 0
					&& this->character_mode_ == character_mode
					? FT_ERR_SUCCESS : FT_ERR_INVALID_STATE);
			std::memcpy(this->character_id_, character_id, 32U);
			this->character_mode_ = character_mode;
			this->character_identity_configured_ = true;
			return (FT_ERR_SUCCESS);
		}
	return (FT_ERR_INVALID_ARGUMENT);
}

void GameSession::set_voxel_generation_config(const voxel_generation_config &config)
{
	this->world_.set_voxel_config(config);
}

int32_t GameSession::stop()
{
	audio_.shutdown();
	fluids_.detach(world_);
	plants_.detach(world_);
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	if (this->active_)
	{
		/* A revoked lease blocks ordinary checkpoints, but shutdown must still
		 * persist the last authoritative state before releasing capacity. */
		const int32_t save_error = save_session_snapshot(false);
		if (save_error != FT_ERR_SUCCESS)
		{
			error_code_ = save_error;
			std::fprintf(stderr,
				"World session save failed path=%s error=%d; session remains active\n",
				world_item_save_path_, save_error);
			return (save_error);
		}
		if (this->active_join_catalog_ != nullptr)
		{
			const int32_t release_error = this->active_join_catalog_->
				release_join(this->active_join_lease_id_);
			if (release_error != FT_ERR_SUCCESS
				&& release_error != FT_ERR_NOT_FOUND)
			{
				error_code_ = release_error;
				std::fprintf(stderr,
					"World session join lease release failed error=%d; session remains active\n",
					release_error);
				return (release_error);
			}
			this->active_join_catalog_ = nullptr;
			std::memset(this->active_join_lease_id_, 0,
				sizeof(this->active_join_lease_id_));
		}
		const int32_t registry_result = game_session_unregister_world(
			this->world_id_);
		if (registry_result != FT_ERR_SUCCESS
			&& registry_result != FT_ERR_NOT_FOUND)
		{
			error_code_ = registry_result;
			return (registry_result);
		}
		(void)regeneration_world_rules_.destroy();
		int32_t analytics_error = RuntimeAnalytics::end_world_session();
		if (analytics_error != FT_ERR_SUCCESS)
			std::fprintf(stderr, "Analytics: world report close failed (%d)\n",
				analytics_error);
		world_.destroy();
	}
	player_character_.destroy();
	(void)world_entities_.destroy();
	(void)world_spawners_.destroy();
	(void)world_items_.destroy();
	(void)transaction_journal_.destroy();
	if (regeneration_cards_.is_initialized())
		(void)regeneration_cards_.destroy();
	(void)recipe_catalog_.destroy();
	(void)item_catalog_.destroy();
	processing_tick_accumulator_ = 0.0;
	player_spawn_x_ = 0.0;
	player_spawn_z_ = 0.0;
	revision_occupancy_valid_ = false;
	active_ = false;
	world_loom_start_committed_ = false;
	return (FT_ERR_SUCCESS);
}

const MinecraftItemCatalog &GameSession::item_catalog() const
{
	return (item_catalog_);
}

const MinecraftRecipeCatalog &GameSession::recipe_catalog() const
{
	return (recipe_catalog_);
}

const WorldItemStore &GameSession::world_items() const
{
	return (world_items_);
}

const WorldEntityStore &GameSession::world_entities() const
{
	return (world_entities_);
}

const WorldSpawnerStore &GameSession::world_spawners() const
{
	return (world_spawners_);
}

const GameTransactionJournal &GameSession::transaction_journal() const
{
	return (transaction_journal_);
}

const RegenerationCardSession &GameSession::regeneration_cards() const
{
	return (regeneration_cards_);
}

int32_t GameSession::query_regeneration_card_hand(uint64_t actor_id,
	RegenerationCardHandView &view_out) const noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	RegenerationCardHandView staged = {};
	uint32_t hand_count = 0U;
	int32_t result;
	if (actor_id == 0U || this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	if (!this->active_ || !this->world_loom_start_committed_
		|| !this->world_.world_revision().pending
		|| !this->regeneration_cards_.is_initialized())
		return (FT_ERR_INVALID_OPERATION);
	result = this->regeneration_cards_.get_hand_count(&hand_count);
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_cards_.get_pending_required_discard_count(
			&staged.required_discard_count);
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_cards_.engine_.query_pending_choices(
			RegenerationCardSession::PLAYER_ID, staged.pending_choices);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (hand_count > FT_CARD_GAME_MAX_CARDS)
		return (FT_ERR_INVALID_STATE);
	try
	{
		staged.cards.reserve(hand_count);
		for (uint32_t index = 0U; index < hand_count; ++index)
		{
			card_game_deck_card card = {};
			result = this->regeneration_cards_.hand_inspect(index, &card);
			if (result != FT_ERR_SUCCESS
				|| card.instance_id == 0U
				|| !RegenerationCardSession::is_supported_card_definition(
					card.card_id))
				return (result == FT_ERR_SUCCESS
					? FT_ERR_INVALID_STATE : result);
			staged.cards.push_back({card.instance_id, card.card_id});
		}
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	if (this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	staged.card_session_id = this->regeneration_cards_.action_session_id_;
	view_out.cards.swap(staged.cards);
	view_out.card_session_id = staged.card_session_id;
	view_out.required_discard_count = staged.required_discard_count;
	return (FT_ERR_SUCCESS);
}

const RegenerationWorldRules &GameSession::regeneration_world_rules() const
{
	return (regeneration_world_rules_);
}

int32_t GameSession::play_regeneration_card(uint64_t request_id,
	uint32_t card_instance_id, const RegenerationCardChoice &choice,
	RegenerationPolicyIntent *intent_out) noexcept
{
	return (this->play_regeneration_card_internal(0U, request_id,
		card_instance_id, choice, intent_out));
}

int32_t GameSession::play_regeneration_card(uint64_t authenticated_actor_id,
	uint64_t request_id, uint32_t card_instance_id,
	const RegenerationCardChoice &choice,
	RegenerationPolicyIntent *intent_out) noexcept
{
	return (this->play_regeneration_card_internal(authenticated_actor_id,
		request_id, card_instance_id, choice, intent_out));
}

int32_t GameSession::play_regeneration_card_internal(
	uint64_t authenticated_actor_id, uint64_t request_id,
	uint32_t card_instance_id, const RegenerationCardChoice &choice,
	RegenerationPolicyIntent *intent_out) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<uint8_t> previous_state;
	uint32_t hand_count = 0U;
	uint32_t hand_index = 0U;
	uint32_t card_definition_id = 0U;
	uint32_t stabilizer_ordinal = 0U;
	uint32_t stabilizer_risk_basis_points = 0U;
	uint32_t card_recipe_id = 0U;
	uint32_t catalyst_options[7] = {};
	uint32_t catalyst_option_count = 0U;
	std::vector<World::RevisionChunkCoordinate> instability_targets;
	int32_t action_result;
	int32_t save_result;
	bool stabilizer_resolved = false;
	const bool cached_play =
		this->regeneration_cards_.has_cached_play_request(request_id);

	if (!this->active_ || intent_out == nullptr
		|| !this->world_loom_start_committed_
		|| !this->world_.world_revision().pending)
		return (FT_ERR_INVALID_OPERATION);
	if (authenticated_actor_id == 0U)
	{
		if (this->authenticated_actor_authorizer_ != nullptr)
			return (FT_ERR_PERMISSION_DENIED);
	}
	else if (this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	*intent_out = {};
	if (this->world_.world_revision().regenerating)
		return (FT_ERR_INVALID_OPERATION);
	if (cached_play)
	{
		action_result = this->regeneration_cards_.get_cached_play_parameters(
			request_id, &stabilizer_risk_basis_points,
			&stabilizer_ordinal, catalyst_options,
			&catalyst_option_count);
		if (action_result != FT_ERR_SUCCESS)
			return (action_result);
	}
	if (!cached_play)
	{
		action_result = this->regeneration_cards_.get_hand_count(&hand_count);
		if (action_result != FT_ERR_SUCCESS)
			return (action_result);
		while (hand_index < hand_count)
		{
			card_game_deck_card card = {};

			action_result = this->regeneration_cards_.hand_inspect(
				hand_index, &card);
			if (action_result != FT_ERR_SUCCESS)
				return (action_result);
			if (card.instance_id == card_instance_id)
			{
				card_definition_id = card.card_id;
				break;
			}
			++hand_index;
		}
		if (card_definition_id == 0U)
			return (FT_ERR_NOT_FOUND);
		card_recipe_id = game_session_card_recipe_id(card_definition_id);
		if (card_recipe_id != 0U)
		{
			ft_bool recipe_known = FT_FALSE;

			action_result = this->recipe_catalog_.is_recipe_known(
				card_recipe_id, &recipe_known);
			if (action_result != FT_ERR_SUCCESS)
				return (action_result);
			if (recipe_known != FT_TRUE)
				return (FT_ERR_PERMISSION_DENIED);
		}
		if (card_definition_id
			== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID)
		{
			ft_bool volcano_blueprint_known = FT_FALSE;
			action_result = this->recipe_catalog_.is_recipe_known(
				MinecraftRecipeCatalog::VOLCANO_MARK_CARD_RECIPE_ID,
				&volcano_blueprint_known);
			if (action_result != FT_ERR_SUCCESS)
				return (action_result);
			if (volcano_blueprint_known != FT_TRUE)
				return (FT_ERR_PERMISSION_DENIED);
			const World::WorldRevision revision = this->world_.world_revision();
		if (!GameSession::authorize_volcano_mark_use(
				this->volcano_mark_use_authorizer_, card_instance_id,
				revision.identifier,
				this->volcano_mark_use_authorizer_user_data_))
				return (FT_ERR_PERMISSION_DENIED);
		}
		action_result = this->regeneration_world_rules_.preflight_card_effect(
			card_definition_id, choice);
		if (action_result != FT_ERR_SUCCESS)
			return (action_result);
		if (card_definition_id
			== RegenerationCardSession::VOLATILE_STABILIZER_CARD_DEFINITION_ID)
		{
			uint32_t previous_uses = 0U;
			action_result = this->regeneration_world_rules_.
				get_volatile_stabilizer_use_count(&previous_uses);
			if (action_result != FT_ERR_SUCCESS)
				return (action_result);
			stabilizer_ordinal = previous_uses + 1U;
			const uint32_t tier = std::min(previous_uses,
				this->volatile_stabilizer_risk_tier_count_ - 1U);
			stabilizer_risk_basis_points =
				this->volatile_stabilizer_risk_basis_points_[tier];
			if (this->volatile_stabilizer_overload_surge_ <= 0
				|| this->volatile_stabilizer_success_reduction_ <= 0
				|| !this->world_.is_chunk_instability_configured())
				return (FT_ERR_CONFIGURATION);
			std::vector<World::RevisionChunkCoordinate> targets;
			action_result = this->world_.copy_selected_revision_chunks(targets);
			if (action_result != FT_ERR_SUCCESS)
				return (action_result);
			if (targets.empty())
				return (FT_ERR_NOT_FOUND);
			uint32_t overload_opportunity_site_count = 0U;
			uint32_t feature_reservation_upper_bound = 0U;
			action_result = this->world_.revision_feature_reservation_upper_bound(
				&feature_reservation_upper_bound);
			if (action_result != FT_ERR_SUCCESS)
				return (action_result);
			for (const auto &target : targets)
			{
				if (game_session_chunk_has_stabilizer_opportunity_site(
					this->world_, target.chunk_x, target.chunk_z))
					++overload_opportunity_site_count;
				WorldChunkInstabilityRecord record = {};
				action_result = this->world_.get_chunk_instability(
					target.chunk_x, target.chunk_z, &record);
				if (action_result != FT_ERR_SUCCESS)
					return (action_result);
				if (record.permanent_modifiers.size()
					>= WorldChunkInstabilityStore::MAXIMUM_ENTRIES_PER_RECORD
					|| record.record_revision > UINT32_MAX - 2U)
					return (FT_ERR_FULL);
			}
			if (overload_opportunity_site_count
				<= feature_reservation_upper_bound)
				return (FT_ERR_NOT_FOUND);
		}
		if (card_definition_id
			== RegenerationCardSession::UNSTABLE_CATALYST_CARD_DEFINITION_ID)
		{
			uint32_t previous_uses = 0U;
			action_result = this->regeneration_world_rules_.
				get_unstable_catalyst_use_count(&previous_uses);
			if (action_result != FT_ERR_SUCCESS)
				return (action_result);
			if (this->unstable_catalyst_instability_delta_ <= 0
				|| !this->world_.is_chunk_instability_configured())
				return (FT_ERR_CONFIGURATION);
			std::vector<World::RevisionChunkCoordinate> targets;
			action_result = this->world_.copy_selected_revision_chunks(targets);
			if (action_result != FT_ERR_SUCCESS)
				return (action_result);
			if (targets.empty())
				return (FT_ERR_NOT_FOUND);
			bool has_eligible_target = false;
			bool has_shipwreck_target = false;
			bool has_volcano_target = false;
			for (const auto &target : targets)
			{
				WorldChunkInstabilityRecord record = {};
				action_result = this->world_.get_chunk_instability(
					target.chunk_x, target.chunk_z, &record);
				if (action_result != FT_ERR_SUCCESS)
					return (action_result);
				bool has_overlay = false;
				for (const auto &modifier : record.permanent_modifiers)
					if (modifier.id >= static_cast<uint32_t>(
							REGENERATION_MODIFIER_HOSTILE_CAMP)
						&& modifier.id <= static_cast<uint32_t>(
							REGENERATION_MODIFIER_RUINED_VILLAGE))
						has_overlay = true;
				if (has_overlay
					|| record.permanent_modifiers.size()
						>= WorldChunkInstabilityStore::MAXIMUM_ENTRIES_PER_RECORD
					|| record.record_revision > UINT32_MAX - 2U
					|| static_cast<uint64_t>(record.current_value)
						+ static_cast<uint32_t>(
							this->unstable_catalyst_instability_delta_)
						> this->chunk_instability_policy_.maximum_value)
					continue ;
				has_eligible_target = true;
				if (game_session_chunk_has_ocean_water(this->world_,
					target.chunk_x, target.chunk_z))
					has_shipwreck_target = true;
				if (game_session_chunk_has_volcanic_surface(this->world_,
					target.chunk_x, target.chunk_z))
					has_volcano_target = true;
			}
			if (!has_eligible_target)
				return (FT_ERR_FULL);
			catalyst_options[0] = 1U;
			catalyst_options[1] = 2U;
			catalyst_options[2] = 3U;
			catalyst_options[3] = 4U;
			catalyst_option_count = 4U;
			if (has_shipwreck_target)
				catalyst_options[catalyst_option_count++] = 5U;
			if (has_volcano_target)
				catalyst_options[catalyst_option_count++] = 6U;
			catalyst_options[catalyst_option_count++] = 7U;
			stabilizer_ordinal = previous_uses + 1U;
		}
		if (card_definition_id == 3U || card_definition_id == 4U
			|| card_definition_id
				== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID
			|| card_definition_id
				== RegenerationCardSession::RUINED_VILLAGE_RELIC_CARD_DEFINITION_ID
			|| card_definition_id
				== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID
			|| card_definition_id
				== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID
			|| card_definition_id
				== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID
			|| card_definition_id
				== RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID)
		{
			action_result = this->world_.copy_selected_revision_chunks(
				instability_targets);
			if (action_result != FT_ERR_SUCCESS)
				return (action_result);
			if (instability_targets.empty())
				return (FT_ERR_NOT_FOUND);
			if (card_definition_id
				== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID
				|| card_definition_id
					== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID
				|| card_definition_id
					== RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID)
			{
				bool feasible_site = false;
				for (const World::RevisionChunkCoordinate &target
					: instability_targets)
				{
					if (card_definition_id
						== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID)
						feasible_site = game_session_chunk_has_desert_surface(
							this->world_, target.chunk_x, target.chunk_z);
					else if (card_definition_id
						== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID)
						feasible_site = game_session_chunk_has_forest_surface(
							this->world_, target.chunk_x, target.chunk_z);
					else
						feasible_site = game_session_chunk_has_cave_site(
							this->world_, target.chunk_x, target.chunk_z);
					if (feasible_site)
						break ;
				}
				if (!feasible_site)
					return (FT_ERR_NOT_FOUND);
			}
			std::vector<RegenerationWorldFeaturePlan> selected_feature_plans;
			uint32_t pending_village_plans = 0U;
			uint32_t pending_magma_cards = 0U;
			uint32_t pending_volcano_plans = 0U;
			uint32_t pending_ruined_village_plans = 0U;
			uint32_t pending_shipwreck_plans = 0U;
			uint32_t pending_pyramid_plans = 0U;
			uint32_t pending_canopy_plans = 0U;
			uint32_t pending_spider_nest_plans = 0U;
			uint64_t reserved_single_feature_chunks = 0U;
			uint64_t reserved_volcano_plans = 0U;
			uint64_t reserved_shipwreck_plans = 0U;
			action_result = this->regeneration_world_rules_.copy_feature_plans(
				selected_feature_plans);
			if (action_result == FT_ERR_SUCCESS)
				action_result = this->regeneration_cards_.count_pending_card_definition(
					3U, &pending_village_plans);
			if (action_result == FT_ERR_SUCCESS)
				action_result = this->regeneration_cards_.count_pending_card_definition(
					4U, &pending_magma_cards);
			if (action_result == FT_ERR_SUCCESS)
				action_result = this->regeneration_cards_.count_pending_card_definition(
					RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID,
					&pending_volcano_plans);
			if (action_result == FT_ERR_SUCCESS)
				action_result = this->regeneration_cards_.count_pending_card_definition(
					RegenerationCardSession::RUINED_VILLAGE_RELIC_CARD_DEFINITION_ID,
					&pending_ruined_village_plans);
			if (action_result == FT_ERR_SUCCESS)
				action_result = this->regeneration_cards_.count_pending_card_definition(
					RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID,
					&pending_shipwreck_plans);
			if (action_result == FT_ERR_SUCCESS)
				action_result = this->regeneration_cards_.count_pending_card_definition(
					RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID,
					&pending_pyramid_plans);
			if (action_result == FT_ERR_SUCCESS)
				action_result = this->regeneration_cards_.count_pending_card_definition(
					RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID,
					&pending_canopy_plans);
			if (action_result == FT_ERR_SUCCESS)
				action_result = this->regeneration_cards_.count_pending_card_definition(
					RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID,
					&pending_spider_nest_plans);
			if (action_result != FT_ERR_SUCCESS)
				return (action_result);
			for (const RegenerationWorldFeaturePlan &plan : selected_feature_plans)
			{
				if (plan.kind == REGENERATION_WORLD_FEATURE_VILLAGE)
					++reserved_single_feature_chunks;
				else if (plan.kind
					== REGENERATION_WORLD_FEATURE_SURFACE_MAGMA_POOL)
					++reserved_single_feature_chunks;
				else if (plan.kind == REGENERATION_WORLD_FEATURE_VOLCANO)
					++reserved_volcano_plans;
				else if (plan.kind == REGENERATION_WORLD_FEATURE_RUINED_VILLAGE)
					++reserved_single_feature_chunks;
				else if (plan.kind == REGENERATION_WORLD_FEATURE_SHIPWRECK)
				{
					++reserved_single_feature_chunks;
					++reserved_shipwreck_plans;
				}
				else if (plan.kind == REGENERATION_WORLD_FEATURE_DESERT_PYRAMID
					|| plan.kind == REGENERATION_WORLD_FEATURE_ANCIENT_CANOPY
					|| plan.kind == REGENERATION_WORLD_FEATURE_SPIDER_NEST)
					++reserved_single_feature_chunks;
			}
			reserved_single_feature_chunks += pending_village_plans;
			reserved_single_feature_chunks +=
				static_cast<uint64_t>(pending_magma_cards)
				* this->regeneration_world_rules_policy_.surface_magma_pools_per_card;
			reserved_volcano_plans += pending_volcano_plans;
			reserved_single_feature_chunks += pending_ruined_village_plans;
			reserved_single_feature_chunks += pending_shipwreck_plans;
			reserved_shipwreck_plans += pending_shipwreck_plans;
			reserved_single_feature_chunks += pending_pyramid_plans
				+ pending_canopy_plans + pending_spider_nest_plans;
			if (card_definition_id == 3U)
				++reserved_single_feature_chunks;
			else if (card_definition_id == 4U)
				reserved_single_feature_chunks +=
					this->regeneration_world_rules_policy_.surface_magma_pools_per_card;
			else if (card_definition_id
				== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID)
				++reserved_volcano_plans;
			else if (card_definition_id
				== RegenerationCardSession::RUINED_VILLAGE_RELIC_CARD_DEFINITION_ID)
				++reserved_single_feature_chunks;
			else if (card_definition_id
				== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID)
			{
				++reserved_single_feature_chunks;
				++reserved_shipwreck_plans;
			}
			else if (card_definition_id == RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID
				|| card_definition_id == RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID
				|| card_definition_id == RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID)
				++reserved_single_feature_chunks;
			else if (card_definition_id == RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID
				|| card_definition_id == RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID
				|| card_definition_id == RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID)
				++reserved_single_feature_chunks;
			const uint64_t volcano_footprint =
				static_cast<uint64_t>(this->volcano_mark_footprint_chunks_)
				* this->volcano_mark_footprint_chunks_;
			if (reserved_single_feature_chunks
				+ reserved_volcano_plans * volcano_footprint
				> instability_targets.size())
				return (FT_ERR_FULL);
			if (reserved_shipwreck_plans > 0U)
			{
				uint32_t ocean_chunks = 0U;
				for (const World::RevisionChunkCoordinate &target
					: instability_targets)
					if (game_session_chunk_has_ocean_water(this->world_,
						target.chunk_x, target.chunk_z))
						++ocean_chunks;
				if (ocean_chunks < reserved_shipwreck_plans)
					return (FT_ERR_NOT_FOUND);
			}
			if (reserved_volcano_plans > 0U)
			{
				std::vector<World::RevisionChunkCoordinate> paid_chunks;
				action_result = this->world_.copy_selected_paid_revision_chunks(
					paid_chunks);
				if (action_result != FT_ERR_SUCCESS)
					return (action_result);
				action_result = game_session_find_volcano_square(paid_chunks,
					instability_targets, reserved_single_feature_chunks,
					this->volcano_mark_footprint_chunks_);
				if (action_result != FT_ERR_SUCCESS)
					return (action_result);
			}
			instability_targets.clear();
		}
		if (card_definition_id
			== RegenerationCardSession::VOLATILE_STABILIZER_CARD_DEFINITION_ID)
		{
			if (!this->world_.is_chunk_instability_configured())
				return (FT_ERR_CONFIGURATION);
			action_result = this->world_.copy_selected_revision_chunks(
				instability_targets);
			if (action_result != FT_ERR_SUCCESS || instability_targets.empty())
				return (action_result == FT_ERR_SUCCESS
					? FT_ERR_INVALID_OPERATION : action_result);
			for (const World::RevisionChunkCoordinate &target
				: instability_targets)
			{
				WorldChunkInstabilityRecord record = {};
				action_result = this->world_.get_chunk_instability(
					target.chunk_x, target.chunk_z, &record);
				if (action_result != FT_ERR_SUCCESS)
					return (action_result);
				if (static_cast<uint64_t>(record.current_value)
					+ static_cast<uint32_t>(this->volatile_stabilizer_overload_surge_)
					> this->chunk_instability_policy_.maximum_value)
					return (FT_ERR_OUT_OF_RANGE);
				if (record.permanent_modifiers.size()
					>= WorldChunkInstabilityStore::MAXIMUM_ENTRIES_PER_RECORD
					|| record.record_revision >= UINT32_MAX)
					return (FT_ERR_FULL);
			}
			instability_targets.clear();
		}
		if (card_definition_id == 7U)
		{
			const World::WorldRevision revision =
				this->world_.world_revision();
			action_result = this->world_.validate_revision_bonus_chunk(
				revision.selection_revision, 64U,
				game_session_decode_chunk_coordinate(choice.value_primary),
				game_session_decode_chunk_coordinate(choice.value_secondary));
			if (action_result != FT_ERR_SUCCESS)
				return (action_result);
		}
		if (card_definition_id == 11U
			|| card_definition_id
				== RegenerationCardSession::ULTIMATE_GREED_CARD_DEFINITION_ID
			|| card_definition_id
				== RegenerationCardSession::BIOME_RUPTURE_CARD_DEFINITION_ID
			|| card_definition_id
				== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID
			|| card_definition_id
				== RegenerationCardSession::RUINED_VILLAGE_RELIC_CARD_DEFINITION_ID
			|| card_definition_id
				== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID)
		{
			const int32_t instability_delta = card_definition_id == 11U
				? this->ore_overgrowth_instability_delta_
				: (card_definition_id
					== RegenerationCardSession::ULTIMATE_GREED_CARD_DEFINITION_ID
					? this->ultimate_greed_instability_delta_
					: (card_definition_id
						== RegenerationCardSession::BIOME_RUPTURE_CARD_DEFINITION_ID
						? this->biome_rupture_instability_delta_
						: (card_definition_id
							== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID
							? this->volcano_mark_instability_delta_
							: (card_definition_id
								== RegenerationCardSession::RUINED_VILLAGE_RELIC_CARD_DEFINITION_ID
								? this->ruined_village_instability_delta_
								: this->shipwreck_instability_delta_))));

			if (!this->world_.is_chunk_instability_configured()
				|| instability_delta <= 0)
				return (FT_ERR_CONFIGURATION);
			action_result = this->world_.copy_selected_revision_chunks(
				instability_targets);
			if (action_result != FT_ERR_SUCCESS)
				return (action_result);
			if (instability_targets.empty())
				return (FT_ERR_INVALID_OPERATION);
			for (const World::RevisionChunkCoordinate &target
				: instability_targets)
			{
				WorldChunkInstabilityRecord record = {};
				action_result = this->world_.get_chunk_instability(
					target.chunk_x, target.chunk_z, &record);
				if (action_result != FT_ERR_SUCCESS)
					return (action_result);
				if (static_cast<uint64_t>(record.current_value)
					+ static_cast<uint32_t>(
						instability_delta)
					> this->chunk_instability_policy_.maximum_value)
					return (FT_ERR_OUT_OF_RANGE);
			}
		}
	}
	action_result = this->regeneration_cards_.serialize_snapshot(previous_state);
	if (action_result != FT_ERR_SUCCESS)
		return (action_result);
	if (authenticated_actor_id != 0U
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	action_result = this->regeneration_cards_.play_card(request_id,
		card_instance_id, choice, this->world_.voxel_generation_settings(),
		intent_out, stabilizer_risk_basis_points, stabilizer_ordinal,
		catalyst_option_count == 0U ? nullptr : catalyst_options,
		catalyst_option_count, authenticated_actor_id);
	if (action_result == FT_ERR_SUCCESS && authenticated_actor_id != 0U
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
		action_result = FT_ERR_PERMISSION_DENIED;
	if (action_result == FT_ERR_SUCCESS && !cached_play
		&& card_definition_id
			== RegenerationCardSession::VOLATILE_STABILIZER_CARD_DEFINITION_ID)
	{
		bool replayed = false;
		action_result = this->apply_pending_regeneration_card_intent(
			&replayed);
		stabilizer_resolved = action_result == FT_ERR_SUCCESS;
	}
	if (action_result == FT_ERR_SUCCESS && !cached_play
		&& card_definition_id
			== RegenerationCardSession::UNSTABLE_CATALYST_CARD_DEFINITION_ID)
	{
		bool replayed = false;
		action_result = this->apply_pending_regeneration_card_intent(
			&replayed);
	}
	if (action_result == FT_ERR_SUCCESS && !cached_play
		&& card_definition_id
			== RegenerationCardSession::BIOME_RUPTURE_CARD_DEFINITION_ID)
	{
		bool primary_enabled = false;
		bool secondary_enabled = false;
		int32_t primary_weight = 0;
		int32_t secondary_weight = 0;
		uint32_t no_effect_mask = 0U;

		action_result = this->regeneration_world_rules_.get_biome_state(
			choice.value_primary, &primary_enabled, &primary_weight);
		if (action_result == FT_ERR_SUCCESS)
			action_result = this->regeneration_world_rules_.get_biome_state(
				choice.value_secondary, &secondary_enabled, &secondary_weight);
		if (action_result == FT_ERR_SUCCESS)
		{
			if (!primary_enabled)
				no_effect_mask |= 1U;
			if (!secondary_enabled)
				no_effect_mask |= 2U;
			action_result = this->regeneration_cards_.
				set_cached_play_no_effect_choice_mask(request_id,
					no_effect_mask);
		}
		if (action_result == FT_ERR_SUCCESS)
			intent_out->no_effect_choice_mask = no_effect_mask;
	}
	if (action_result != FT_ERR_SUCCESS)
	{
		if (this->regeneration_cards_.restore_snapshot(previous_state.data(),
				previous_state.size()) != FT_ERR_SUCCESS)
			return (FT_ERR_INVALID_STATE);
		*intent_out = {};
		return (action_result);
	}
	save_result = stabilizer_resolved
		? FT_ERR_SUCCESS : this->save_session_snapshot();
	if (save_result != FT_ERR_SUCCESS)
	{
		if (this->regeneration_cards_.restore_snapshot(previous_state.data(),
				previous_state.size()) != FT_ERR_SUCCESS)
			return (FT_ERR_INVALID_STATE);
		*intent_out = {};
		return (save_result);
	}
	return (action_result);
}

int32_t GameSession::query_regeneration_card_effect_status(
	uint32_t card_instance_id, const RegenerationCardChoice &choice,
	uint32_t *card_definition_id_out, int32_t *status_out,
	uint32_t *no_effect_choice_mask_out) const noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	return (this->query_regeneration_card_effect_status(card_instance_id,
		choice, card_definition_id_out, status_out,
		no_effect_choice_mask_out, nullptr));
}

int32_t GameSession::query_regeneration_card_effect_status(
	uint32_t card_instance_id, const RegenerationCardChoice &choice,
	uint32_t *card_definition_id_out, int32_t *status_out,
	uint32_t *no_effect_choice_mask_out,
	const char **reason_out) const noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	uint32_t hand_count = 0U;
	uint32_t hand_index = 0U;
	uint32_t definition_id = 0U;
	uint32_t card_recipe_id = 0U;
	bool biome_enabled = false;
	bool eligible_site = false;
	bool recipe_unknown = false;
	int32_t biome_weight = 0;
	int32_t maximum_instability_delta = 0;
	std::vector<World::RevisionChunkCoordinate> selected_chunks;
	std::vector<RegenerationWorldFeaturePlan> feature_plans;
	int32_t result;

	if (reason_out != nullptr)
		*reason_out = "Status unavailable";
	if (card_definition_id_out == nullptr || status_out == nullptr
		|| no_effect_choice_mask_out == nullptr || card_instance_id == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	*card_definition_id_out = 0U;
	*status_out = FT_ERR_NOT_FOUND;
	*no_effect_choice_mask_out = 0U;
	if (!this->active_ || !this->world_loom_start_committed_
		|| !this->world_.world_revision().pending
		|| this->world_.world_revision().regenerating)
	{
		*status_out = FT_ERR_INVALID_OPERATION;
		if (reason_out != nullptr)
			*reason_out = "The regeneration decision window is not active";
		return (FT_ERR_SUCCESS);
	}
	result = this->regeneration_cards_.get_hand_count(&hand_count);
	if (result != FT_ERR_SUCCESS)
		return (result);
	while (hand_index < hand_count)
	{
		card_game_deck_card card = {};

		result = this->regeneration_cards_.hand_inspect(hand_index, &card);
		if (result != FT_ERR_SUCCESS)
			return (result);
		if (card.instance_id == card_instance_id)
		{
			definition_id = card.card_id;
			break;
		}
		++hand_index;
	}
	if (definition_id == 0U)
	{
		if (reason_out != nullptr)
			*reason_out = "This physical card instance is not in the hand";
		return (FT_ERR_SUCCESS);
	}
	*card_definition_id_out = definition_id;
	*status_out = this->regeneration_world_rules_.preflight_card_effect(
		definition_id, choice);
	if (*status_out == FT_ERR_SUCCESS)
	{
		card_recipe_id = game_session_card_recipe_id(definition_id);
		if (card_recipe_id != 0U)
		{
			ft_bool recipe_known = FT_FALSE;

			result = this->recipe_catalog_.is_recipe_known(card_recipe_id,
				&recipe_known);
			if (result != FT_ERR_SUCCESS)
				return (result);
			if (recipe_known != FT_TRUE)
			{
				recipe_unknown = true;
				*status_out = FT_ERR_PERMISSION_DENIED;
			}
		}
	}
	if (*status_out == FT_ERR_SUCCESS && definition_id == 7U)
	{
		const World::WorldRevision revision = this->world_.world_revision();
		*status_out = this->world_.validate_revision_bonus_chunk(
			revision.selection_revision, 64U,
			game_session_decode_chunk_coordinate(choice.value_primary),
			game_session_decode_chunk_coordinate(choice.value_secondary));
	}
	if (*status_out == FT_ERR_SUCCESS
		&& (definition_id == 1U
			|| definition_id
				== RegenerationCardSession::BIOME_RUPTURE_CARD_DEFINITION_ID))
	{
		result = this->regeneration_world_rules_.get_biome_state(
			choice.value_primary, &biome_enabled, &biome_weight);
		if (result != FT_ERR_SUCCESS)
			return (result);
		if (!biome_enabled)
			*no_effect_choice_mask_out |= 1U;
		if (definition_id
			== RegenerationCardSession::BIOME_RUPTURE_CARD_DEFINITION_ID)
		{
			result = this->regeneration_world_rules_.get_biome_state(
				choice.value_secondary, &biome_enabled, &biome_weight);
			if (result != FT_ERR_SUCCESS)
				return (result);
			if (!biome_enabled)
				*no_effect_choice_mask_out |= 2U;
		}
	}
	if (*status_out == FT_ERR_SUCCESS
		&& definition_id
			== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID)
	{
		ft_bool blueprint_known = FT_FALSE;

		result = this->recipe_catalog_.is_recipe_known(
			MinecraftRecipeCatalog::VOLCANO_MARK_CARD_RECIPE_ID,
			&blueprint_known);
		if (result != FT_ERR_SUCCESS)
			return (result);
		if (blueprint_known != FT_TRUE)
			*status_out = FT_ERR_PERMISSION_DENIED;
		else if (!GameSession::authorize_volcano_mark_use(
				this->volcano_mark_use_authorizer_, card_instance_id,
				this->world_.world_revision().identifier,
				this->volcano_mark_use_authorizer_user_data_))
			*status_out = FT_ERR_PERMISSION_DENIED;
	}
	if (*status_out == FT_ERR_SUCCESS)
	{
		if (definition_id == 11U)
			maximum_instability_delta = this->ore_overgrowth_instability_delta_;
		else if (definition_id
			== RegenerationCardSession::ULTIMATE_GREED_CARD_DEFINITION_ID)
			maximum_instability_delta = this->ultimate_greed_instability_delta_;
		else if (definition_id
			== RegenerationCardSession::BIOME_RUPTURE_CARD_DEFINITION_ID)
			maximum_instability_delta = this->biome_rupture_instability_delta_;
		else if (definition_id
			== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID)
			maximum_instability_delta = this->volcano_mark_instability_delta_;
		else if (definition_id
			== RegenerationCardSession::VOLATILE_STABILIZER_CARD_DEFINITION_ID)
			maximum_instability_delta = this->volatile_stabilizer_overload_surge_;
		else if (definition_id
			== RegenerationCardSession::RUINED_VILLAGE_RELIC_CARD_DEFINITION_ID)
			maximum_instability_delta = this->ruined_village_instability_delta_;
		else if (definition_id
			== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID)
			maximum_instability_delta = this->shipwreck_instability_delta_;
		else if (definition_id
			== RegenerationCardSession::UNSTABLE_CATALYST_CARD_DEFINITION_ID)
			maximum_instability_delta = this->unstable_catalyst_instability_delta_;
		else if (definition_id
			== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID)
			maximum_instability_delta = this->pyramid_instability_delta_;
		else if (definition_id
			== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID)
			maximum_instability_delta = this->canopy_instability_delta_;
		else if (definition_id
			== RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID)
			maximum_instability_delta = this->spider_nest_instability_delta_;
		if (maximum_instability_delta != 0)
		{
			if (!this->world_.is_chunk_instability_configured())
				*status_out = FT_ERR_CONFIGURATION;
			else
				result = this->world_.copy_selected_revision_chunks(
					selected_chunks);
			if (*status_out == FT_ERR_SUCCESS && result != FT_ERR_SUCCESS)
				*status_out = result;
			if (*status_out == FT_ERR_SUCCESS && selected_chunks.empty())
				*status_out = FT_ERR_NOT_FOUND;
		}
	}
	if (*status_out == FT_ERR_SUCCESS && maximum_instability_delta > 0
		&& definition_id
			!= RegenerationCardSession::UNSTABLE_CATALYST_CARD_DEFINITION_ID)
	{
		for (const World::RevisionChunkCoordinate &target : selected_chunks)
		{
			WorldChunkInstabilityRecord record = {};
			result = this->world_.get_chunk_instability(target.chunk_x,
				target.chunk_z, &record);
			if (result != FT_ERR_SUCCESS)
			{
				*status_out = result;
				break ;
			}
			if (record.current_value
				> this->chunk_instability_policy_.maximum_value)
			{
				*status_out = FT_ERR_CONFIGURATION;
				break ;
			}
			if (static_cast<uint64_t>(record.current_value)
				+ static_cast<uint32_t>(maximum_instability_delta)
				> this->chunk_instability_policy_.maximum_value)
			{
				*status_out = FT_ERR_OUT_OF_RANGE;
				break ;
			}
			if (definition_id
				== RegenerationCardSession::VOLATILE_STABILIZER_CARD_DEFINITION_ID
				&& (record.permanent_modifiers.size()
					>= WorldChunkInstabilityStore::MAXIMUM_ENTRIES_PER_RECORD
					|| record.record_revision > UINT32_MAX - 2U))
			{
				*status_out = FT_ERR_FULL;
				break ;
			}
		}
	}
	if (*status_out == FT_ERR_SUCCESS
		&& definition_id
			== RegenerationCardSession::UNSTABLE_CATALYST_CARD_DEFINITION_ID)
	{
		eligible_site = false;
		for (const World::RevisionChunkCoordinate &target : selected_chunks)
		{
			WorldChunkInstabilityRecord record = {};
			result = this->world_.get_chunk_instability(target.chunk_x,
				target.chunk_z, &record);
			if (result != FT_ERR_SUCCESS)
			{
				*status_out = result;
				break ;
			}
			bool has_overlay = false;
			for (const auto &modifier : record.permanent_modifiers)
			{
				if (modifier.id >= static_cast<uint32_t>(
						REGENERATION_MODIFIER_HOSTILE_CAMP)
					&& modifier.id <= static_cast<uint32_t>(
						REGENERATION_MODIFIER_RUINED_VILLAGE))
					has_overlay = true;
			}
			if (!has_overlay
				&& record.permanent_modifiers.size()
					< WorldChunkInstabilityStore::MAXIMUM_ENTRIES_PER_RECORD
				&& record.record_revision <= UINT32_MAX - 2U
				&& static_cast<uint64_t>(record.current_value)
					+ static_cast<uint32_t>(maximum_instability_delta)
					<= this->chunk_instability_policy_.maximum_value)
			{
				eligible_site = true;
				break ;
			}
		}
		if (*status_out == FT_ERR_SUCCESS && !eligible_site)
			*status_out = FT_ERR_FULL;
	}
	if (*status_out == FT_ERR_SUCCESS
		&& (definition_id
			== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID
			|| definition_id
				== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID
			|| definition_id
				== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID
			|| definition_id
				== RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID))
	{
		for (const World::RevisionChunkCoordinate &target : selected_chunks)
		{
			if ((definition_id
					== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID
				&& game_session_chunk_has_ocean_water(this->world_,
					target.chunk_x, target.chunk_z))
				|| (definition_id
					== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID
				&& game_session_chunk_has_desert_surface(this->world_,
					target.chunk_x, target.chunk_z))
				|| (definition_id
					== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID
				&& game_session_chunk_has_forest_surface(this->world_,
					target.chunk_x, target.chunk_z))
				|| (definition_id
					== RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID
				&& game_session_chunk_has_cave_site(this->world_,
					target.chunk_x, target.chunk_z)))
			{
				eligible_site = true;
				break ;
			}
		}
		if (!eligible_site)
			*status_out = FT_ERR_NOT_FOUND;
	}
	if (*status_out == FT_ERR_SUCCESS
		&& (definition_id == 3U || definition_id == 4U
			|| definition_id
				== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID
			|| definition_id
				== RegenerationCardSession::RUINED_VILLAGE_RELIC_CARD_DEFINITION_ID
			|| definition_id
				== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID
			|| definition_id
				== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID
			|| definition_id
				== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID
			|| definition_id
				== RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID))
	{
		uint32_t pending_count = 0U;
		uint64_t reserved_single_chunks = 0U;
		uint64_t reserved_volcano_plans = 0U;
		std::size_t reserved_shipwreck_plans = 0U;
		std::size_t reserved_pyramid_plans = 0U;
		std::size_t reserved_canopy_plans = 0U;
		std::size_t reserved_spider_nest_plans = 0U;
		uint64_t volcano_footprint = static_cast<uint64_t>(
			this->volcano_mark_footprint_chunks_)
			* this->volcano_mark_footprint_chunks_;

		result = this->world_.copy_selected_revision_chunks(selected_chunks);
		if (result == FT_ERR_SUCCESS)
			result = this->regeneration_world_rules_.copy_feature_plans(
				feature_plans);
		for (const RegenerationWorldFeaturePlan &plan : feature_plans)
		{
			if (plan.kind == REGENERATION_WORLD_FEATURE_VOLCANO)
				++reserved_volcano_plans;
			else if (plan.kind == REGENERATION_WORLD_FEATURE_VILLAGE
				|| plan.kind == REGENERATION_WORLD_FEATURE_SURFACE_MAGMA_POOL
				|| plan.kind == REGENERATION_WORLD_FEATURE_RUINED_VILLAGE
				|| plan.kind == REGENERATION_WORLD_FEATURE_SHIPWRECK
				|| plan.kind == REGENERATION_WORLD_FEATURE_DESERT_PYRAMID
				|| plan.kind == REGENERATION_WORLD_FEATURE_ANCIENT_CANOPY
				|| plan.kind == REGENERATION_WORLD_FEATURE_SPIDER_NEST)
				++reserved_single_chunks;
			if (plan.kind == REGENERATION_WORLD_FEATURE_SHIPWRECK)
				++reserved_shipwreck_plans;
			else if (plan.kind == REGENERATION_WORLD_FEATURE_DESERT_PYRAMID)
				++reserved_pyramid_plans;
			else if (plan.kind == REGENERATION_WORLD_FEATURE_ANCIENT_CANOPY)
				++reserved_canopy_plans;
			else if (plan.kind == REGENERATION_WORLD_FEATURE_SPIDER_NEST)
				++reserved_spider_nest_plans;
		}
		if (result == FT_ERR_SUCCESS)
			result = this->regeneration_cards_.count_pending_card_definition(
				3U, &pending_count);
		if (result == FT_ERR_SUCCESS)
			reserved_single_chunks += pending_count;
		if (result == FT_ERR_SUCCESS)
			result = this->regeneration_cards_.count_pending_card_definition(
				4U, &pending_count);
		if (result == FT_ERR_SUCCESS)
			reserved_single_chunks += static_cast<uint64_t>(pending_count)
				* this->regeneration_world_rules_policy_
					.surface_magma_pools_per_card;
		const uint32_t feature_card_ids[] = {
			RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID,
			RegenerationCardSession::RUINED_VILLAGE_RELIC_CARD_DEFINITION_ID,
			RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID,
			RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID,
			RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID,
			RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID};
		for (uint32_t card_id : feature_card_ids)
		{
			if (result != FT_ERR_SUCCESS)
				break ;
			result = this->regeneration_cards_.count_pending_card_definition(
				card_id, &pending_count);
			if (result != FT_ERR_SUCCESS)
				break ;
			if (card_id == RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID)
				reserved_volcano_plans += pending_count;
			else
			{
				reserved_single_chunks += pending_count;
				if (card_id
					== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID)
					reserved_shipwreck_plans += pending_count;
				else if (card_id
					== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID)
					reserved_pyramid_plans += pending_count;
				else if (card_id
					== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID)
					reserved_canopy_plans += pending_count;
				else if (card_id
					== RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID)
					reserved_spider_nest_plans += pending_count;
			}
		}
		if (result == FT_ERR_SUCCESS)
		{
			if (definition_id == 3U)
				++reserved_single_chunks;
			else if (definition_id == 4U)
				reserved_single_chunks += this->regeneration_world_rules_policy_
					.surface_magma_pools_per_card;
			else if (definition_id
				== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID)
				++reserved_volcano_plans;
			else
			{
				++reserved_single_chunks;
				if (definition_id
					== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID)
					++reserved_shipwreck_plans;
				else if (definition_id
					== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID)
					++reserved_pyramid_plans;
				else if (definition_id
					== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID)
					++reserved_canopy_plans;
				else if (definition_id
					== RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID)
					++reserved_spider_nest_plans;
			}
			if (reserved_single_chunks
				+ reserved_volcano_plans * volcano_footprint
				> selected_chunks.size())
				*status_out = FT_ERR_FULL;
		}
		if (*status_out == FT_ERR_SUCCESS && result == FT_ERR_SUCCESS
			&& reserved_shipwreck_plans != 0U)
		{
			uint32_t ocean_count = 0U;
			for (const World::RevisionChunkCoordinate &target : selected_chunks)
				if (game_session_chunk_has_ocean_water(this->world_,
					target.chunk_x, target.chunk_z))
					++ocean_count;
			if (ocean_count < reserved_shipwreck_plans)
				*status_out = FT_ERR_NOT_FOUND;
		}
		if (*status_out == FT_ERR_SUCCESS && result == FT_ERR_SUCCESS
			&& (reserved_shipwreck_plans != 0U
				|| reserved_pyramid_plans != 0U
				|| reserved_canopy_plans != 0U
				|| reserved_spider_nest_plans != 0U))
		{
			std::vector<uint8_t> job_types;
			std::vector<uint8_t> site_masks;
			std::vector<uint8_t> visited_chunks;
			std::vector<int32_t> chunk_jobs;
			const std::size_t job_count = reserved_shipwreck_plans
				+ reserved_pyramid_plans + reserved_canopy_plans
				+ reserved_spider_nest_plans;

			if (job_count > selected_chunks.size())
				*status_out = FT_ERR_NOT_FOUND;
			else
			{
				try
				{
					job_types.reserve(job_count);
					job_types.insert(job_types.end(),
						reserved_shipwreck_plans, 1U);
					job_types.insert(job_types.end(),
						reserved_pyramid_plans, 2U);
					job_types.insert(job_types.end(),
						reserved_canopy_plans, 4U);
					job_types.insert(job_types.end(),
						reserved_spider_nest_plans, 8U);
					site_masks.reserve(selected_chunks.size());
					for (const World::RevisionChunkCoordinate &target
						: selected_chunks)
					{
						uint8_t mask = 0U;
						if (game_session_chunk_has_ocean_water(this->world_,
							target.chunk_x, target.chunk_z))
							mask |= 1U;
						if (game_session_chunk_has_desert_surface(this->world_,
							target.chunk_x, target.chunk_z))
							mask |= 2U;
						if (game_session_chunk_has_forest_surface(this->world_,
							target.chunk_x, target.chunk_z))
							mask |= 4U;
						if (game_session_chunk_has_cave_site(this->world_,
							target.chunk_x, target.chunk_z))
							mask |= 8U;
						site_masks.push_back(mask);
					}
					chunk_jobs.assign(selected_chunks.size(), -1);
					visited_chunks.assign(selected_chunks.size(), 0U);
				}
				catch (const std::bad_alloc &)
				{
					result = FT_ERR_NO_MEMORY;
				}
				uint32_t job_index = 0U;
				while (result == FT_ERR_SUCCESS
					&& *status_out == FT_ERR_SUCCESS
					&& job_index < job_types.size())
				{
					std::fill(visited_chunks.begin(), visited_chunks.end(), 0U);
					if (!game_session_match_site_job(job_index, job_types,
						site_masks, chunk_jobs, visited_chunks))
						*status_out = FT_ERR_NOT_FOUND;
					++job_index;
				}
				if (*status_out == FT_ERR_SUCCESS
					&& result != FT_ERR_SUCCESS)
					*status_out = result;
			}
		}
		if (*status_out == FT_ERR_SUCCESS && result != FT_ERR_SUCCESS)
			*status_out = result;
		if (*status_out == FT_ERR_SUCCESS && reserved_volcano_plans != 0U)
		{
			std::vector<World::RevisionChunkCoordinate> paid_chunks;
			result = this->world_.copy_selected_paid_revision_chunks(paid_chunks);
			if (result == FT_ERR_SUCCESS)
				result = game_session_find_volcano_square(paid_chunks,
					selected_chunks, reserved_single_chunks,
					this->volcano_mark_footprint_chunks_);
			if (result != FT_ERR_SUCCESS)
				*status_out = result;
		}
	}
	if (reason_out != nullptr)
	{
		if (*status_out == FT_ERR_SUCCESS && *no_effect_choice_mask_out != 0U)
			*reason_out = "This choice has no effect because its biome is already excluded";
		else if (*status_out == FT_ERR_SUCCESS)
			*reason_out = "Ready";
		else if (*status_out == FT_ERR_INVALID_OPERATION)
			*reason_out = "The regeneration decision window is not active";
		else if (*status_out == FT_ERR_PERMISSION_DENIED)
			*reason_out = recipe_unknown
				? "This card's recipe blueprint has not been discovered"
				: definition_id
				== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID
				? "Volcano Mark requires its discovered blueprint and host approval"
				: "The host has not authorized this effect";
		else if (*status_out == FT_ERR_CONFIGURATION)
			*reason_out = "Required world policy is not configured";
		else if (*status_out == FT_ERR_OUT_OF_RANGE)
			*reason_out = "The effect exceeds the configured instability limit";
		else if (*status_out == FT_ERR_FULL)
		{
			if (definition_id
				== RegenerationCardSession::UNSTABLE_CATALYST_CARD_DEFINITION_ID)
				*reason_out = "No selected chunk can accept another permanent modifier";
			else if (definition_id == 3U || definition_id == 4U
				|| definition_id
					== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID
				|| definition_id
					== RegenerationCardSession::RUINED_VILLAGE_RELIC_CARD_DEFINITION_ID
				|| definition_id
					== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID
				|| definition_id
					== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID
				|| definition_id
					== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID
				|| definition_id
					== RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID)
				*reason_out = "The selected chunk set has no remaining feature capacity";
			else
				*reason_out = "The selected chunk cannot accept this instability change";
		}
		else if (*status_out == FT_ERR_NOT_FOUND
			&& (definition_id
				== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID
			|| definition_id
				== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID
			|| definition_id
				== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID
			|| definition_id
				== RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID))
			*reason_out = "No selected chunk has a suitable site for this structure";
		else
			*reason_out = "The proposed choice is not currently legal";
	}
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::query_regeneration_card_effect_choices(
	uint32_t card_instance_id,
	const std::vector<RegenerationTargetChunk> &chunk_candidates,
	std::vector<RegenerationCardChoice> &choices_out) const noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<RegenerationCardChoice> staged;
	std::vector<RegenerationTargetChunk> eligible_candidates;
	uint32_t hand_count = 0U;
	uint32_t hand_index = 0U;
	uint32_t definition_id = 0U;
	uint32_t card_recipe_id = 0U;
	int32_t result;

	if (card_instance_id == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	if (!this->active_ || !this->world_loom_start_committed_
		|| !this->world_.world_revision().pending
		|| this->world_.world_revision().regenerating)
		return (FT_ERR_INVALID_OPERATION);
	result = this->regeneration_cards_.get_hand_count(&hand_count);
	if (result != FT_ERR_SUCCESS)
		return (result);
	while (hand_index < hand_count)
	{
		card_game_deck_card card = {};

		result = this->regeneration_cards_.hand_inspect(hand_index, &card);
		if (result != FT_ERR_SUCCESS)
			return (result);
		if (card.instance_id == card_instance_id)
		{
			definition_id = card.card_id;
			break;
		}
		++hand_index;
	}
	if (definition_id == 0U)
		return (FT_ERR_NOT_FOUND);
	if (definition_id == 7U)
	{
		const World::WorldRevision revision = this->world_.world_revision();
		std::size_t candidate_index = 0U;

		try
		{
			while (candidate_index < chunk_candidates.size())
			{
				const RegenerationTargetChunk &candidate =
					chunk_candidates[candidate_index];
				const int32_t chunk_x = game_session_decode_chunk_coordinate(
					static_cast<uint32_t>(candidate.chunk_x));
				const int32_t chunk_z = game_session_decode_chunk_coordinate(
					static_cast<uint32_t>(candidate.chunk_z));
				bool duplicate = false;
				std::size_t prior_index = 0U;

				while (prior_index < eligible_candidates.size())
				{
					if (eligible_candidates[prior_index].chunk_x == chunk_x
						&& eligible_candidates[prior_index].chunk_z == chunk_z)
					{
						duplicate = true;
						break;
					}
					++prior_index;
				}
				if (!duplicate
					&& this->world_.validate_revision_bonus_chunk(
						revision.selection_revision, 64U, chunk_x, chunk_z)
						== FT_ERR_SUCCESS)
				{
					eligible_candidates.push_back(
						{chunk_x, chunk_z});
				}
				++candidate_index;
			}
		}
		catch (const std::bad_alloc &)
		{
			return (FT_ERR_NO_MEMORY);
		}
	}
	result = this->regeneration_world_rules_.query_legal_card_choices(
		definition_id, eligible_candidates, staged);
	if (result != FT_ERR_SUCCESS)
		return (result);
	card_recipe_id = game_session_card_recipe_id(definition_id);
	if (card_recipe_id != 0U && !staged.empty())
	{
		ft_bool recipe_known = FT_FALSE;

		result = this->recipe_catalog_.is_recipe_known(card_recipe_id,
			&recipe_known);
		if (result != FT_ERR_SUCCESS)
			return (result);
		if (recipe_known != FT_TRUE)
			staged.clear();
	}
	if (definition_id
		== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID
		&& !staged.empty())
	{
		ft_bool blueprint_known = FT_FALSE;

		result = this->recipe_catalog_.is_recipe_known(
			MinecraftRecipeCatalog::VOLCANO_MARK_CARD_RECIPE_ID,
			&blueprint_known);
		if (result != FT_ERR_SUCCESS)
			return (result);
		if (blueprint_known != FT_TRUE
			|| !GameSession::authorize_volcano_mark_use(
				this->volcano_mark_use_authorizer_, card_instance_id,
				this->world_.world_revision().identifier,
				this->volcano_mark_use_authorizer_user_data_))
			staged.clear();
	}
	choices_out.swap(staged);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::draw_regeneration_cards(uint64_t request_id,
	uint64_t source_host_intent_sequence, uint32_t draw_count,
	uint32_t required_discard_count,
	RegenerationCardActionResult *result_out) noexcept
{
	return (this->draw_regeneration_cards(0U, request_id,
		source_host_intent_sequence, draw_count, required_discard_count,
		result_out));
}

int32_t GameSession::draw_regeneration_cards(uint64_t authenticated_actor_id,
	uint64_t request_id, uint64_t source_host_intent_sequence,
	uint32_t draw_count, uint32_t required_discard_count,
	RegenerationCardActionResult *result_out) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<uint8_t> previous_state;
	int32_t action_result;
	int32_t save_result;

	if (!this->active_ || result_out == nullptr
		|| !this->world_loom_start_committed_
		|| !this->world_.world_revision().pending)
		return (FT_ERR_INVALID_OPERATION);
	if (authenticated_actor_id == 0U)
	{
		if (this->authenticated_actor_authorizer_ != nullptr)
			return (FT_ERR_PERMISSION_DENIED);
	}
	else if (this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	*result_out = {};
	if (this->world_.world_revision().regenerating)
		return (FT_ERR_INVALID_OPERATION);
	action_result = this->regeneration_cards_.serialize_snapshot(previous_state);
	if (action_result != FT_ERR_SUCCESS)
		return (action_result);
	action_result = this->regeneration_cards_.draw_cards(request_id,
		source_host_intent_sequence, draw_count, required_discard_count,
		result_out, authenticated_actor_id);
	if (action_result == FT_ERR_SUCCESS && authenticated_actor_id != 0U
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
		action_result = FT_ERR_PERMISSION_DENIED;
	save_result = this->save_session_snapshot();
	if (save_result != FT_ERR_SUCCESS)
	{
		if (this->regeneration_cards_.restore_snapshot(previous_state.data(),
				previous_state.size()) != FT_ERR_SUCCESS)
			return (FT_ERR_INVALID_STATE);
		*result_out = {};
		return (save_result);
	}
	return (action_result);
}

int32_t GameSession::discard_regeneration_hand_card(uint64_t request_id,
	uint64_t source_draw_request_id, uint32_t card_instance_id,
	RegenerationCardActionResult *result_out) noexcept
{
	return (this->discard_regeneration_hand_card_internal(0U, request_id,
		source_draw_request_id, card_instance_id, result_out));
}

int32_t GameSession::discard_regeneration_hand_card(
	uint64_t authenticated_actor_id, uint64_t request_id,
	uint64_t source_draw_request_id, uint32_t card_instance_id,
	RegenerationCardActionResult *result_out) noexcept
{
	return (this->discard_regeneration_hand_card_internal(
		authenticated_actor_id, request_id, source_draw_request_id,
		card_instance_id, result_out));
}

int32_t GameSession::discard_regeneration_hand_card_internal(
	uint64_t authenticated_actor_id, uint64_t request_id,
	uint64_t source_draw_request_id, uint32_t card_instance_id,
	RegenerationCardActionResult *result_out) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<uint8_t> previous_state;
	int32_t action_result;
	int32_t save_result;

	if (!this->active_ || result_out == nullptr
		|| !this->world_loom_start_committed_
		|| !this->world_.world_revision().pending)
		return (FT_ERR_INVALID_OPERATION);
	if (authenticated_actor_id == 0U)
	{
		if (this->authenticated_actor_authorizer_ != nullptr)
			return (FT_ERR_PERMISSION_DENIED);
	}
	else if (this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	*result_out = {};
	if (this->world_.world_revision().regenerating)
		return (FT_ERR_INVALID_OPERATION);
	action_result = this->regeneration_cards_.serialize_snapshot(previous_state);
	if (action_result != FT_ERR_SUCCESS)
		return (action_result);
	if (authenticated_actor_id != 0U
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	action_result = this->regeneration_cards_.discard_hand_card(request_id,
		source_draw_request_id, card_instance_id, result_out,
		authenticated_actor_id);
	if (action_result == FT_ERR_SUCCESS && authenticated_actor_id != 0U
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
	{
		if (this->regeneration_cards_.restore_snapshot(previous_state.data(),
				previous_state.size()) != FT_ERR_SUCCESS)
			return (FT_ERR_INVALID_STATE);
		*result_out = {};
		return (FT_ERR_PERMISSION_DENIED);
	}
	save_result = this->save_session_snapshot();
	if (save_result != FT_ERR_SUCCESS)
	{
		if (this->regeneration_cards_.restore_snapshot(previous_state.data(),
				previous_state.size()) != FT_ERR_SUCCESS)
			return (FT_ERR_INVALID_STATE);
		*result_out = {};
		return (save_result);
	}
	return (action_result);
}

int32_t GameSession::import_regeneration_card_item_to_deck(
	int32_t inventory_slot, uint64_t expected_inventory_revision,
	uint64_t request_id, card_game_deck_card *card_out) noexcept
{
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (!this->active_ || card_out == nullptr
		|| this->world_.world_revision().pending
		|| this->world_.world_revision().regenerating)
		return (FT_ERR_INVALID_OPERATION);
	*card_out = {};
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	return (WorldItemCardTransferTransaction::import_to_deck(
		this->world_item_save_path_, this->player_character_, this->world_items_,
		this->recipe_catalog_, this->regeneration_cards_,
		this->transaction_journal_, inventory_slot,
		expected_inventory_revision, request_id, card_out, &snapshot_writer));
}

int32_t GameSession::export_regeneration_card_to_inventory(
	uint32_t card_instance_id, uint64_t expected_inventory_revision,
	uint64_t request_id,
	RegenerationCardTransferResult *result_out) noexcept
{
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (!this->active_ || result_out == nullptr
		|| this->world_.world_revision().pending
		|| this->world_.world_revision().regenerating)
		return (FT_ERR_INVALID_OPERATION);
	*result_out = {};
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	return (WorldItemCardTransferTransaction::export_to_inventory(
		this->world_item_save_path_, this->player_character_, this->world_items_,
		this->recipe_catalog_, this->regeneration_cards_,
		this->transaction_journal_, card_instance_id,
		expected_inventory_revision, request_id, result_out, &snapshot_writer));
}

int32_t GameSession::initialize_regeneration_world_rules() noexcept
{
	const voxel_generation_config &base_config =
		this->world_.voxel_generation_settings();

	this->regeneration_world_rules_policy_ = {};
	this->regeneration_world_rules_policy_.surface_magma_pools_per_card = 1U;
	this->regeneration_world_rules_policy_.maximum_village_plans = 4U;
	this->regeneration_world_rules_policy_.maximum_surface_magma_pools = 4U;
	this->regeneration_world_rules_policy_.maximum_volcano_plans = 1U;
	this->regeneration_world_rules_policy_.maximum_ruined_village_plans = 2U;
	this->regeneration_world_rules_policy_.maximum_shipwreck_plans = 2U;
	this->regeneration_world_rules_policy_.maximum_pyramid_plans = 2U;
	this->regeneration_world_rules_policy_.maximum_canopy_plans = 2U;
	this->regeneration_world_rules_policy_.maximum_spider_nest_plans = 2U;
	this->regeneration_world_rules_policy_.maximum_unstable_catalyst_uses = 64U;
	this->regeneration_world_rules_policy_.volcano_footprint_chunks =
		this->volcano_mark_footprint_chunks_;
	this->regeneration_world_rules_policy_.maximum_added_target_chunks = 2U;
	this->regeneration_world_rules_policy_.maximum_ore_scale_numerator = 8U;
	this->regeneration_world_rules_policy_.maximum_ore_scale_denominator = 1U;
	this->regeneration_world_rules_policy_.ore_overgrowth_instability_delta =
		this->ore_overgrowth_instability_delta_;
	this->regeneration_world_rules_policy_.ultimate_greed_instability_delta =
		this->ultimate_greed_instability_delta_;
	this->regeneration_world_rules_policy_.biome_rupture_instability_delta =
		this->biome_rupture_instability_delta_;
	this->regeneration_world_rules_policy_.volcano_mark_instability_delta =
		this->volcano_mark_instability_delta_;
	this->regeneration_world_rules_policy_.ruined_village_instability_delta =
		this->ruined_village_instability_delta_;
	this->regeneration_world_rules_policy_.shipwreck_instability_delta =
		this->shipwreck_instability_delta_;
	this->regeneration_world_rules_policy_.pyramid_instability_delta =
		this->pyramid_instability_delta_;
	this->regeneration_world_rules_policy_.canopy_instability_delta =
		this->canopy_instability_delta_;
	this->regeneration_world_rules_policy_.spider_nest_instability_delta =
		this->spider_nest_instability_delta_;
	this->regeneration_world_rules_policy_.unstable_catalyst_instability_delta =
		this->unstable_catalyst_instability_delta_;
	this->regeneration_world_rules_policy_.empty_draw_instability_delta =
		this->empty_draw_instability_delta_;
	this->regeneration_world_rules_policy_.hand_overflow_instability_delta =
		this->hand_overflow_instability_delta_;
	this->regeneration_world_rules_policy_.volatile_stabilizer_risk_tier_count =
		this->volatile_stabilizer_risk_tier_count_;
	std::copy(this->volatile_stabilizer_risk_basis_points_,
		this->volatile_stabilizer_risk_basis_points_
			+ this->volatile_stabilizer_risk_tier_count_,
		this->regeneration_world_rules_policy_.volatile_stabilizer_overload_basis_points);
	this->regeneration_world_rules_policy_.volatile_stabilizer_success_reduction =
		this->volatile_stabilizer_success_reduction_;
	this->regeneration_world_rules_policy_.volatile_stabilizer_overload_surge =
		this->volatile_stabilizer_overload_surge_;
	this->regeneration_world_rules_policy_.maximum_biome_weight_adjustment = 10;
	for (uint32_t index = 0U; index < base_config.biome_count; ++index)
		this->regeneration_world_rules_policy_.biome_compass_adjustments[index]
			= 1;
	this->regeneration_world_rules_policy_.generation_manifest_hash =
		RegenerationWorldRules::calculate_manifest_hash(base_config,
			this->regeneration_world_rules_policy_);
	if (this->regeneration_world_rules_policy_.generation_manifest_hash == 0U)
		return (FT_ERR_CONFIGURATION);
	return (this->regeneration_world_rules_.initialize(base_config,
		this->regeneration_world_rules_policy_));
}

int32_t GameSession::save_session_snapshot(bool enforce_join_admission,
	bool defer_write, std::unique_ptr<WorldTerrainChunkStore::PreparedEdit> terrain) noexcept
{
	const RuntimeAnalyticsTimer save_timer(RuntimeAnalyticsScope::SESSION_SAVE);
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	const int32_t pending_result = this->advance_save_checkpoint(true);
	if (pending_result != FT_ERR_SUCCESS)
		return (pending_result);
	if (enforce_join_admission && this->active_join_catalog_ != nullptr)
	{
		const int32_t admission_result =
			this->active_join_catalog_->validate_join_lease(
				this->active_join_lease_id_);
		if (admission_result != FT_ERR_SUCCESS)
			return (admission_result);
	}
	std::vector<uint8_t> card_session_bytes;
	std::vector<uint8_t> regeneration_rules_bytes;
	std::vector<uint8_t> chunk_instability_bytes;
	std::vector<uint8_t> revision_metadata_bytes;
	std::vector<uint8_t> crop_growth_policy_bytes;
	std::vector<uint8_t> host_config_state_bytes;
	std::vector<uint8_t> serialized_snapshot;
	const int32_t capture_scope = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::SESSION_SNAPSHOT_CAPTURE);
	int32_t result = game_session_serialize_crop_growth_state(
		crop_growth_policy_, world_.current_tick,
		crop_chunk_growth_deadlines_, crop_growth_policy_bytes);
	uint64_t host_configuration_hash = 0U;
	if (result == FT_ERR_SUCCESS)
		result = game_session_host_configuration_hash(
			this->runtime_block_acquisition_config_,
			this->trusted_script_manifest_hash_,
			&host_configuration_hash);
	if (result == FT_ERR_SUCCESS)
		result = game_session_serialize_host_config_state(
			host_configuration_hash, this->world_id_, this->world_seed_hash_,
			this->character_id_, this->character_mode_,
			host_config_state_bytes);
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_cards_.serialize_snapshot(
		card_session_bytes);
	if (result == FT_ERR_SUCCESS)
	{
		const int32_t identity_scope = RuntimeAnalytics::begin_scope(
			RuntimeAnalyticsScope::SESSION_SNAPSHOT_IDENTITY_CHECK);
		result = this->validate_physical_item_identity_uniqueness();
		if (identity_scope == FT_ERR_SUCCESS)
			(void)RuntimeAnalytics::end_scope();
	}
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_world_rules_.serialize(
			regeneration_rules_bytes);
	if (result == FT_ERR_SUCCESS && world_.is_chunk_instability_configured())
		result = world_.serialize_chunk_instability(chunk_instability_bytes);
	if (result == FT_ERR_SUCCESS)
		result = world_.serialize_revision_metadata(revision_metadata_bytes);
	if (result == FT_ERR_SUCCESS)
		result = world_.serialize_fluid_state(fluid_state_);
	if (result == FT_ERR_SUCCESS)
		result = GameSessionEntityState::serialize(world_entities_,
			world_spawners_, entity_state_);
	if (capture_scope == FT_ERR_SUCCESS)
		(void)RuntimeAnalytics::end_scope();
	if (result == FT_ERR_SUCCESS)
	{
		const int32_t encode_scope = RuntimeAnalytics::begin_scope(
			RuntimeAnalyticsScope::SESSION_SNAPSHOT_ENCODE);
		result = GameSessionPersistence::
			save_validated_session_snapshot(
				this->world_item_save_path_, this->player_character_,
				this->world_items_, this->recipe_catalog_, this->transaction_journal_,
				card_session_bytes, regeneration_rules_bytes, chunk_instability_bytes,
				revision_metadata_bytes, fluid_state_, entity_state_, crop_growth_policy_bytes,
				this->regeneration_output_session_id_, this->revision_server_checkpoint_state_,
				host_config_state_bytes, defer_write ? &serialized_snapshot : nullptr);
		if (encode_scope == FT_ERR_SUCCESS)
			(void)RuntimeAnalytics::end_scope();
	}
	if (result == FT_ERR_SUCCESS && defer_write)
	{
		if (terrain != nullptr)
			(void)this->world_.reserve_prepared_block_write(*terrain);
		result = this->save_worker_.submit(this->world_item_save_path_,
			serialized_snapshot, std::move(terrain));
		if (result == FT_ERR_NO_MEMORY)
			result = GameSessionPersistence::write_serialized_snapshot(
				this->world_item_save_path_, serialized_snapshot);
	}
	return (result);
}

int32_t GameSession::advance_save_checkpoint(bool wait, bool *pending,
	bool *freeze_gameplay, bool defer_mining_result) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	if (!wait && defer_mining_result && this->pending_block_result_checkpoint_)
	{
		/* Give a queued mining press one chance to carry the previous result
		 * in its prepare snapshot. Its earlier PREPARED record remains durable. */
		if (pending != nullptr)
			*pending = false;
		if (freeze_gameplay != nullptr)
			*freeze_gameplay = false;
		return (FT_ERR_SUCCESS);
	}
	if (std::exchange(this->pending_block_result_checkpoint_, false))
	{
		/* The prepare record stays durable while the applied edit gets a frame
		 * to render. Capture the final state before gameplay mutations resume. */
		const int32_t scope_error = RuntimeAnalytics::begin_scope(
			RuntimeAnalyticsScope::MINING_CHECKPOINT);
		const int32_t result = this->save_session_snapshot(false, true);
		if (scope_error == FT_ERR_SUCCESS)
			(void)RuntimeAnalytics::end_scope();
		if (result != FT_ERR_SUCCESS)
			return (result);
		if (wait)
			return (this->save_worker_.collect(true));
		if (pending != nullptr)
			*pending = true;
		if (freeze_gameplay != nullptr)
			*freeze_gameplay = true;
		return (FT_ERR_SUCCESS);
	}
	std::unique_ptr<WorldTerrainChunkStore::PreparedEdit> terrain;
	bool disk_pending = false;
	int32_t result = this->save_worker_.collect(wait, &disk_pending, &terrain);
	const bool pickup = this->pending_pickup_prepare_ != 0U;
	uint64_t &prepared_request = pickup
		? this->pending_pickup_prepare_ : this->pending_mining_prepare_;
	if (pending != nullptr)
		*pending = disk_pending;
	if (freeze_gameplay != nullptr)
		/* Simulation can issue its own synchronous save. While the worker
		 * owns a checkpoint that save would wait on disk on the frame thread.
		 * The caller can still move the camera and publish edited meshes. */
		*freeze_gameplay = disk_pending;
	if (!disk_pending && this->pending_placement_)
	{
		const auto placement = std::move(this->pending_placement_);
		if (result != FT_ERR_SUCCESS)
		{
			/* A reserved terrain failure follows a durable prepare. Leave
			 * that record replayable on restart. */
			if (terrain == nullptr || !terrain->has_reservation())
			{
				const int32_t aborted = this->transaction_journal_.mark_aborted(
					BLOCK_PLACEMENT_SCOPE, placement->request_id);
				if (aborted != FT_ERR_SUCCESS)
					return (aborted);
			}
			return (result);
		}
		result = this->complete_placement(*placement, terrain.get());
		if (result != FT_ERR_SUCCESS)
			return (result);
		/* A waiting caller is about to capture a synchronous session save.
		 * Otherwise give the new mesh a frame before the result snapshot. */
		if (!wait)
		{
			this->pending_block_result_checkpoint_ = true;
			if (pending != nullptr)
				*pending = true;
			if (freeze_gameplay != nullptr)
				*freeze_gameplay = true;
		}
		return (FT_ERR_SUCCESS);
	}
	if (disk_pending || prepared_request == 0U)
		return (result);
	const uint64_t request_id = std::exchange(prepared_request, 0U);
	const uint64_t pickup_entity = pickup ? std::exchange(this->pending_pickup_entity_, 0U) : 0U;
	const uint64_t scope = pickup ? WorldItemPickupTransaction::journal_scope()
		: WorldBlockMiningTransaction::journal_scope();
	if (result != FT_ERR_SUCCESS)
	{
		/* Publication follows a durable prepare. Leave that intent available
		 * for recovery if the terrain write reports a failure. */
		if (terrain != nullptr && terrain->has_reservation())
			return (result);
		const int32_t abort_result = this->transaction_journal_.mark_aborted(scope,
			request_id);
		return (abort_result == FT_ERR_SUCCESS ? result : abort_result);
	}
	const int32_t scope_error = RuntimeAnalytics::begin_scope(
		pickup ? RuntimeAnalyticsScope::GROUND_ITEM_PICKUP
			: RuntimeAnalyticsScope::BLOCK_INTERACTION);
	if (pickup)
	{
		GameTransactionJournal::Record record = {};
		WorldItemPickupResult picked = {};
		int32_t pickup_status = FT_ERR_SUCCESS;
		const GameSessionSnapshotWriter terminal_writer = {
			&GameSession::save_authorized_edit_result_callback, this};
		result = this->transaction_journal_.find(scope, request_id, &record);
		if (result == FT_ERR_SUCCESS)
			result = WorldItemPickupTransaction::apply_prepared(
				this->world_item_save_path_, this->player_character_, this->world_items_,
				this->recipe_catalog_, this->transaction_journal_, record, &picked,
				&terminal_writer, &pickup_status);
		if (result == FT_ERR_SUCCESS && pickup_status == FT_ERR_FULL
			&& this->full_pickup_entity_count_ < this->full_pickup_entities_.size())
			this->full_pickup_entities_[this->full_pickup_entity_count_++] = pickup_entity;
		else if (pickup_status != FT_ERR_SUCCESS && pickup_status != FT_ERR_FULL
			&& pickup_status != FT_ERR_INVALID_STATE && pickup_status != FT_ERR_NOT_FOUND)
			std::fprintf(stderr, "[Session] ground-item pickup rejected error=%d\n",
				pickup_status);
	}
	else
	{
		/* A second break can finish its disk write before this frame has
		 * drained the first break's mesh. Publish ready geometry while its
		 * request still matches the live chunk. */
		if (!wait && terrain != nullptr)
		{
			const WorldChunk *chunk = this->world_.find_chunk(terrain->chunk_x, terrain->chunk_z);
			if (chunk != nullptr && chunk->owns_current_interactive_remesh()
				&& chunk->last_mesh_publication_voxel_revision != chunk->voxel_revision)
				result = this->world_.publish_pending_remeshes();
		}
		const GameSessionSnapshotWriter writer = {&GameSession::save_snapshot_callback,
			this, wait ? &GameSession::save_authorized_edit_result_callback
				: &GameSession::queue_mining_result_checkpoint_callback};
		if (result == FT_ERR_SUCCESS)
			result = WorldBlockMiningTransaction::complete_prepared(
				this->world_item_save_path_, this->world_, this->item_catalog_,
				this->world_items_, this->transaction_journal_, request_id, &writer,
				&this->player_character_.get_inventory(), &this->player_character_,
				true, terrain.get());
	}
	if (scope_error == FT_ERR_SUCCESS)
		(void)RuntimeAnalytics::end_scope();
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (wait)
		return (this->save_worker_.collect(true));
	/* Allow one durable action phase per frame. */
	if (pending != nullptr)
		*pending = true;
	if (freeze_gameplay != nullptr)
		*freeze_gameplay = true;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::save_snapshot_callback(void *context) noexcept
{
	if (context == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	return (static_cast<GameSession *>(context)->save_session_snapshot());
}

int32_t GameSession::save_mining_checkpoint_callback(void *context,
	uint64_t request_id) noexcept
{
	if (context == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	auto &session = *static_cast<GameSession *>(context);
	std::lock_guard<std::recursive_mutex> lock(session.item_instance_transaction_mutex_);
	std::unique_ptr<WorldTerrainChunkStore::PreparedEdit> terrain;
	const int32_t result = WorldBlockMiningTransaction::capture_prepared_terrain(
		session.world_, session.transaction_journal_, request_id, terrain);
	if (result != FT_ERR_SUCCESS)
		return (result);
	const bool previous_result = std::exchange(session.pending_block_result_checkpoint_, false);
	const int32_t save_result = session.save_session_snapshot(true, true, std::move(terrain));
	if (save_result != FT_ERR_SUCCESS)
		session.pending_block_result_checkpoint_ = previous_result;
	return (save_result);
}

int32_t GameSession::save_pickup_checkpoint_callback(void *context) noexcept
{
	if (context == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	return (static_cast<GameSession *>(context)->save_session_snapshot(true, true));
}

int32_t GameSession::queue_mining_result_checkpoint_callback(void *context) noexcept
{
	if (context == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	static_cast<GameSession *>(context)->pending_block_result_checkpoint_ = true;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::save_authorized_edit_result_callback(void *context) noexcept
{
	if (context == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	/* Admission was checked before the durable prepare. Finish the checkpoint
	 * even if the join lease changed while the worker was writing. */
	return (static_cast<GameSession *>(context)->save_session_snapshot(false, true));
}

bool GameSession::character_state_revision_provider_callback(
	const game_character &character, uint64_t *revision_out,
	void *user_data) noexcept
{
	if (revision_out == nullptr || user_data == nullptr)
		return (false);
	GameSession *session = static_cast<GameSession *>(user_data);
	if (&session->player_character_ != &character)
		return (false);
	std::vector<game_inventory_item_snapshot> equipment;
	if (game_session_snapshot_equipment(character, equipment) != FT_ERR_SUCCESS)
		return (false);
	*revision_out = game_session_equipment_revision(equipment);
	return (true);
}

bool GameSession::processing_start_precommit_authorizer_callback(
	uint64_t authenticated_actor_id, int32_t station_x, int32_t station_y,
	int32_t station_z, uint64_t expected_station_revision,
	void *user_data) noexcept
{
	GameSession *session = static_cast<GameSession *>(user_data);

	if (session == nullptr || authenticated_actor_id == 0U
		|| session->authenticated_actor_authorizer_ == nullptr
		|| session->actor_processing_station_authorizer_ == nullptr
		|| !session->authenticated_actor_authorizer_(authenticated_actor_id,
			session->authenticated_actor_authorizer_user_data_))
		return (false);
	return (session->actor_processing_station_authorizer_(
		authenticated_actor_id,
		static_cast<uint32_t>(MinecraftRecipeCatalog::FURNACE_STATION_ID),
		station_x, station_y, station_z, expected_station_revision,
		session->actor_processing_station_authorizer_user_data_));
}

bool GameSession::authenticated_actor_precommit_authorizer_callback(
	uint64_t authenticated_actor_id, void *user_data) noexcept
{
	GameSession *session = static_cast<GameSession *>(user_data);

	return (session != nullptr && authenticated_actor_id != 0U
		&& session->authenticated_actor_authorizer_ != nullptr
		&& session->authenticated_actor_authorizer_(authenticated_actor_id,
			session->authenticated_actor_authorizer_user_data_));
}

bool GameSession::craft_precommit_authorizer_callback(
	uint64_t authenticated_actor_id, uint32_t station_id, int32_t station_x,
	int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision, uint64_t expected_session_id,
	uint64_t expected_session_revision, void *user_data) noexcept
{
	GameSession *session = static_cast<GameSession *>(user_data);

	if (session == nullptr || authenticated_actor_id == 0U
		|| session->authenticated_actor_authorizer_ == nullptr
		|| !session->authenticated_actor_authorizer_(authenticated_actor_id,
			session->authenticated_actor_authorizer_user_data_))
		return (false);
	if ((expected_session_id == 0U) != (expected_session_revision == 0U))
		return (false);
	if (expected_session_id != 0U)
	{
		card_game_snapshot current_session = {};
		if (expected_session_id != session->regeneration_cards_.action_session_id_
			|| session->regeneration_cards_.engine_.get_snapshot(
				&current_session) != FT_ERR_SUCCESS
			|| current_session.state_sequence != expected_session_revision)
			return (false);
	}
	if (station_id == static_cast<uint32_t>(
			MinecraftRecipeCatalog::HAND_STATION_ID))
		return (true);
	if (expected_station_revision == 0U)
		return (false);
	return (session->actor_processing_station_authorizer_ != nullptr
		&& session->actor_processing_station_authorizer_(authenticated_actor_id,
			station_id, station_x, station_y, station_z,
			expected_station_revision,
			session->actor_processing_station_authorizer_user_data_));
}

bool GameSession::equipment_repair_precommit_authorizer_callback(
	uint64_t authenticated_actor_id, int32_t station_x, int32_t station_y,
	int32_t station_z, uint64_t expected_station_revision,
	void *user_data) noexcept
{
	GameSession *session = static_cast<GameSession *>(user_data);
	uint32_t station_block_id = GAME_VOXEL_AIR_BLOCK;

	if (session == nullptr
		|| !GameSession::authenticated_actor_precommit_authorizer_callback(
			authenticated_actor_id, user_data)
		|| session->actor_processing_station_authorizer_ == nullptr
		|| !session->actor_processing_station_authorizer_(authenticated_actor_id,
			static_cast<uint32_t>(MinecraftRecipeCatalog::WORKBENCH_STATION_ID),
			station_x, station_y, station_z, expected_station_revision,
			session->actor_processing_station_authorizer_user_data_)
		|| !session->world_.block_id_at(station_x, station_y, station_z,
			&station_block_id)
		|| station_block_id != VOXEL_GENERATOR_WORKBENCH_BLOCK_ID)
		return (false);
	const int32_t chunk_x = WorldCoordinates::floor_divide(station_x,
		GAME_VOXEL_CHUNK_WIDTH);
	const int32_t chunk_z = WorldCoordinates::floor_divide(station_z,
		GAME_VOXEL_CHUNK_DEPTH);
	const WorldChunk *station_chunk = session->world_.find_chunk(chunk_x,
		chunk_z);
	return (station_chunk != nullptr
		&& station_chunk->voxel_revision == expected_station_revision);
}

int32_t GameSession::revision_start_commit_callback(uint64_t actor_id,
	uint64_t loom_id, uint64_t request_id,
	uint64_t expected_selection_revision,
	uint64_t expected_policy_revision, uint32_t opening_card_count,
	void *user_data) noexcept
{
	if (user_data == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	return (static_cast<GameSession *>(user_data)->commit_regeneration_start(
		actor_id, loom_id, request_id, expected_selection_revision,
		expected_policy_revision, opening_card_count));
}

int32_t GameSession::revision_start_policy_status_callback(
	uint64_t actor_id, uint64_t loom_id,
	WorldRevisionStartPolicyStatus &status_out,
	void *user_data) noexcept
{
	if (user_data == nullptr || actor_id == 0U || loom_id == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	GameSession *session = static_cast<GameSession *>(user_data);
	std::lock_guard<std::recursive_mutex> session_lock(
		session->item_instance_transaction_mutex_);
	GameTransactionJournal::Record record = {};
	WorldRevisionStartPolicyStatus staged = {};
	int32_t result = session->transaction_journal_.latest(
		WORLD_LOOM_START_SCOPE, WORLD_LOOM_START_TRANSACTION_TYPE, &record);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (record.state != GameTransactionJournal::COMMITTED
		|| record.payload.size() < 56U
		|| record.payload[0] != 'W' || record.payload[1] != 'L'
		|| record.payload[2] != 'S' || record.payload[3] != 'T')
		return (FT_ERR_NOT_FOUND);
	if (game_session_read_u64(record.payload, 8U) != actor_id
		|| game_session_read_u64(record.payload, 16U) != loom_id)
		return (FT_ERR_NOT_FOUND);
	const uint32_t version = game_session_read_u32(record.payload, 4U);
	if ((version == 1U && record.payload.size() != 56U)
		|| (version == 2U && record.payload.size() != 72U)
		|| (version == 3U && record.payload.size() != 80U)
		|| (version == 4U && record.payload.size() != 92U)
		|| (version == 5U && record.payload.size() < 100U)
		|| (version == 6U && record.payload.size() < 120U)
		|| version < 1U || version > 6U)
		return (FT_ERR_INVALID_STATE);
	if (version >= 2U)
	{
		staged.decision_timeout_ms = game_session_read_u64(
			record.payload, 64U);
		staged.currency_item_id = game_session_read_u32(record.payload, 44U);
		staged.committed_currency_amount = game_session_read_u64(
			record.payload, 48U);
	}
	if (version >= 3U)
	{
		staged.mode = game_session_read_u32(record.payload, 72U);
		staged.active_player_count = game_session_read_u32(
			record.payload, 76U);
		if ((staged.mode != 1U && staged.mode != 2U)
			|| staged.active_player_count == 0U
			|| (staged.mode == 1U && staged.active_player_count != 1U)
			|| (staged.mode == 2U && staged.active_player_count < 2U)
			|| staged.decision_timeout_ms
				< MINIMUM_REVISION_DECISION_TIMEOUT_MS
			|| staged.decision_timeout_ms
				> MAXIMUM_REVISION_DECISION_TIMEOUT_MS)
			return (FT_ERR_INVALID_STATE);
	}
	if (version >= 4U
		&& (game_session_read_u32(record.payload, 80U) > 256U
			|| game_session_read_u32(record.payload, 84U) > 256U
			|| game_session_read_u32(record.payload, 80U)
				+ game_session_read_u32(record.payload, 84U) == 0U
			|| game_session_read_u32(record.payload, 80U)
				+ game_session_read_u32(record.payload, 84U) > 256U
			|| game_session_read_u32(record.payload, 88U)
				!= WORLD_REVISION_SETTLEMENT_RETAIN_COMMITTED_COST))
		return (FT_ERR_INVALID_STATE);
	if (version >= 4U)
	{
		staged.selected_paid_chunks = game_session_read_u32(
			record.payload, 80U);
		staged.selected_bonus_chunks = game_session_read_u32(
			record.payload, 84U);
		staged.settlement_policy = game_session_read_u32(
			record.payload, 88U);
	}
	if (version >= 5U)
	{
		const std::size_t participant_count_offset =
			version == 5U ? 92U : 96U;
		const std::size_t participants_offset =
			version == 5U ? 96U : 100U;
		const std::size_t payload_fixed_size = version == 5U ? 100U : 120U;
		const uint32_t participant_count = game_session_read_u32(
			record.payload, participant_count_offset);
		if (version >= 6U)
			staged.revision_identifier = game_session_read_u32(
				record.payload, 92U);
		if (participant_count != staged.active_player_count
			|| (version >= 6U && staged.revision_identifier == 0U)
			|| participant_count > 4096U
			|| record.payload.size() != payload_fixed_size
				+ static_cast<std::size_t>(participant_count) * 8U)
			return (FT_ERR_INVALID_STATE);
		try
		{
			staged.participant_actor_ids.reserve(participant_count);
			for (uint32_t index = 0U; index < participant_count; ++index)
				staged.participant_actor_ids.push_back(game_session_read_u64(
					record.payload, participants_offset
						+ static_cast<std::size_t>(index) * 8U));
		}
		catch (const std::bad_alloc &)
		{
			return (FT_ERR_NO_MEMORY);
		}
		if (!std::is_sorted(staged.participant_actor_ids.begin(),
				staged.participant_actor_ids.end())
			|| !std::binary_search(staged.participant_actor_ids.begin(),
				staged.participant_actor_ids.end(),
				game_session_read_u64(record.payload, 8U))
			|| game_session_validate_revision_actor_ids(
				staged.participant_actor_ids) != FT_ERR_SUCCESS)
			return (FT_ERR_INVALID_STATE);
		if (version == 6U)
		{
			uint64_t card_deal_request_id = 0U;
			uint32_t card_deal_count = 0U;
			const std::size_t metadata_offset = participants_offset
				+ static_cast<std::size_t>(participant_count) * 8U;
			staged.card_content_version = game_session_read_u32(
				record.payload, metadata_offset);
			staged.generation_manifest_hash = game_session_read_u64(
				record.payload, metadata_offset + 4U);
			staged.trusted_script_manifest_hash = game_session_read_u64(
				record.payload, metadata_offset + 12U);
			if (staged.card_content_version
					!= RegenerationCardSession::CONTENT_VERSION
				|| staged.generation_manifest_hash == 0U
				|| staged.generation_manifest_hash
					!= session->regeneration_world_rules_policy_
						.generation_manifest_hash
				|| staged.trusted_script_manifest_hash
					!= session->trusted_script_manifest_hash_)
				return (FT_ERR_INVALID_STATE);
			result = session->regeneration_cards_.get_starting_hand_deal_identity(
				&card_deal_request_id, &card_deal_count);
			if (result != FT_ERR_SUCCESS
				|| card_deal_request_id != record.request_id
				|| card_deal_count != game_session_read_u32(record.payload, 40U))
				return (FT_ERR_INVALID_STATE);
		}
		if (version >= 6U)
		{
			const World::WorldRevision current_revision =
				session->world_.world_revision();
			if (current_revision.identifier != staged.revision_identifier)
				return (FT_ERR_NOT_FOUND);
			if (current_revision.pending)
			{
				if (!session->world_.revision_barriers_active()
					|| session->world_.revision_decision_deadline_epoch()
						!= game_session_read_u64(record.payload, 56U))
					return (FT_ERR_NOT_FOUND);
			}
			else if (!current_revision.regenerating
				&& !session->world_.revision_generation_requested()
				&& !session->world_.revision_barriers_active())
			{
				std::vector<WorldRevisionManager::RevisionChunk> completed_chunks;
				uint32_t completed_revision_id = 0U;
				bool completed = false;
				result = session->world_.revision_manager.copy_status_chunks(
					completed_chunks, &completed_revision_id, &completed);
				if (result != FT_ERR_SUCCESS)
					return (result);
				if (!completed
					|| completed_revision_id != staged.revision_identifier)
					return (FT_ERR_NOT_FOUND);
			}
		}
	}
	status_out.mode = staged.mode;
	status_out.active_player_count = staged.active_player_count;
	status_out.decision_timeout_ms = staged.decision_timeout_ms;
	status_out.currency_item_id = staged.currency_item_id;
	status_out.committed_currency_amount = staged.committed_currency_amount;
	status_out.selected_paid_chunks = staged.selected_paid_chunks;
	status_out.selected_bonus_chunks = staged.selected_bonus_chunks;
	status_out.settlement_policy = staged.settlement_policy;
	status_out.revision_identifier = staged.revision_identifier;
	status_out.card_content_version = staged.card_content_version;
	status_out.generation_manifest_hash = staged.generation_manifest_hash;
	status_out.trusted_script_manifest_hash =
		staged.trusted_script_manifest_hash;
	status_out.participant_actor_ids.swap(staged.participant_actor_ids);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::revision_card_play_callback(uint64_t actor_id,
	uint64_t loom_id, uint64_t request_id, uint32_t card_instance_id,
	const RegenerationCardChoice &choice,
	RegenerationPolicyIntent *intent_out, void *user_data) noexcept
{
	if (user_data == nullptr || actor_id == 0U || loom_id == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	return (static_cast<GameSession *>(user_data)->play_regeneration_card(
		actor_id, request_id, card_instance_id, choice, intent_out));
}

int32_t GameSession::revision_card_discard_callback(uint64_t actor_id,
	uint64_t loom_id, uint64_t request_id,
	uint64_t source_draw_request_id, uint32_t card_instance_id,
	RegenerationCardActionResult *result_out, void *user_data) noexcept
{
	if (user_data == nullptr || actor_id == 0U || loom_id == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	return (static_cast<GameSession *>(user_data)->
		discard_regeneration_hand_card(actor_id, request_id,
			source_draw_request_id, card_instance_id, result_out));
}

int32_t GameSession::revision_card_draw_callback(uint64_t actor_id,
	uint64_t loom_id, uint64_t request_id,
	uint64_t source_host_intent_sequence, uint32_t draw_count,
	uint32_t required_discard_count,
	RegenerationCardActionResult *result_out, void *user_data) noexcept
{
	if (user_data == nullptr || actor_id == 0U || loom_id == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	return (static_cast<GameSession *>(user_data)->draw_regeneration_cards(
		actor_id, request_id, source_host_intent_sequence, draw_count,
		required_discard_count, result_out));
}

int32_t GameSession::revision_card_expiry_callback(uint64_t actor_id,
	uint64_t loom_id, uint64_t request_id, uint32_t *resolved_count_out,
	bool *replayed_out, void *user_data) noexcept
{
	if (user_data == nullptr || actor_id == 0U || loom_id == 0U
		|| replayed_out == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	GameSession *session = static_cast<GameSession *>(user_data);
	bool was_cached = false;
	uint32_t cached_count = 0U;
	int32_t result = session->regeneration_cards_.query_expiry_result(
		request_id, &was_cached, &cached_count);
	(void)cached_count;
	if (result == FT_ERR_SUCCESS)
		result = session->resolve_expired_regeneration_choices(actor_id,
			request_id, resolved_count_out);
	if (result == FT_ERR_SUCCESS)
		*replayed_out = was_cached;
	return (result);
}

int32_t GameSession::revision_card_hand_query_callback(uint64_t actor_id,
	uint64_t loom_id, RegenerationCardHandView &view_out,
	void *user_data) noexcept
{
	if (user_data == nullptr || actor_id == 0U || loom_id == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	return (static_cast<GameSession *>(user_data)->query_regeneration_card_hand(
		actor_id, view_out));
}

int32_t GameSession::revision_card_choice_callback(uint64_t actor_id,
	uint64_t loom_id, uint64_t request_id, uint32_t choice_id,
	uint32_t option_id, RegenerationCardActionResult *result_out,
	void *user_data) noexcept
{
	if (user_data == nullptr || actor_id == 0U || loom_id == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	return (static_cast<GameSession *>(user_data)->
		choose_regeneration_card_option(actor_id, request_id, choice_id,
			option_id, result_out));
}

int32_t GameSession::revision_occupancy_provider_callback(
	WorldRevisionOccupancySample &sample_out,
	void *user_data)
{
	GameSession *session;
	WorldRevisionOccupancySample staged_sample = {};
	uint64_t current_epoch_ms = 0U;
	int32_t result;

	if (user_data == nullptr)
		return (FT_ERR_INVALID_POINTER);
	session = static_cast<GameSession *>(user_data);
	if (session->revision_occupancy_provider_ == nullptr
		|| session->revision_clock_provider_ == nullptr)
		return (FT_ERR_PERMISSION_DENIED);
	result = session->revision_occupancy_provider_(staged_sample,
		session->revision_occupancy_provider_user_data_);
	if (result == FT_ERR_SUCCESS
		&& (staged_sample.sampled_epoch_ms == 0U
			|| staged_sample.active_player_count >
				WorldRevisionManager::MAXIMUM_OCCUPIED_CHUNKS
			|| staged_sample.active_player_count
				!= staged_sample.player_chunks.size()
			|| staged_sample.active_player_count
				!= staged_sample.player_actor_ids.size()))
		result = FT_ERR_INVALID_STATE;
	if (result == FT_ERR_SUCCESS)
		result = game_session_validate_revision_actor_ids(
			staged_sample.player_actor_ids);
	if (result == FT_ERR_SUCCESS)
		result = session->revision_clock_provider_(&current_epoch_ms,
			session->revision_clock_provider_user_data_);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (current_epoch_ms < staged_sample.sampled_epoch_ms
		|| current_epoch_ms - staged_sample.sampled_epoch_ms
			> WORLD_REVISION_OCCUPANCY_MAX_AGE_MS)
		return (FT_ERR_INVALID_STATE);
	sample_out.player_chunks.swap(staged_sample.player_chunks);
	sample_out.player_actor_ids.swap(staged_sample.player_actor_ids);
	sample_out.active_player_count = staged_sample.active_player_count;
	sample_out.sampled_epoch_ms = staged_sample.sampled_epoch_ms;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::revision_epoch_provider_callback(uint64_t *epoch_ms_out,
	void *user_data) noexcept
{
	if (user_data == nullptr || epoch_ms_out == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	GameSession *session = static_cast<GameSession *>(user_data);
	if (session->revision_clock_provider_ == nullptr)
		return (FT_ERR_PERMISSION_DENIED);
	return (session->revision_clock_provider_(epoch_ms_out,
		session->revision_clock_provider_user_data_));
}

int32_t GameSession::bind_world_revision_server(
	WorldRevisionServer &server) noexcept
{
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (this->revision_occupancy_provider_ == nullptr
		|| this->revision_clock_provider_ == nullptr)
		return (FT_ERR_PERMISSION_DENIED);
	int32_t result = server.set_epoch_provider(
		&GameSession::revision_epoch_provider_callback, this);
	if (result == FT_ERR_SUCCESS)
		result = server.set_occupancy_provider(
			&GameSession::revision_occupancy_provider_callback, this);
	if (result == FT_ERR_SUCCESS)
		result = server.set_start_committer(
			&GameSession::revision_start_commit_callback, this);
	if (result == FT_ERR_SUCCESS)
		result = server.set_start_policy_query(
			&GameSession::revision_start_policy_status_callback, this);
	if (result == FT_ERR_SUCCESS)
		result = server.set_card_play_handler(
			&GameSession::revision_card_play_callback, this);
	if (result == FT_ERR_SUCCESS)
		result = server.set_card_discard_handler(
			&GameSession::revision_card_discard_callback, this);
	if (result == FT_ERR_SUCCESS)
		result = server.set_card_draw_handler(
			&GameSession::revision_card_draw_callback, this);
	if (result == FT_ERR_SUCCESS)
		result = server.set_card_expiry_handler(
			&GameSession::revision_card_expiry_callback, this);
	if (result == FT_ERR_SUCCESS)
		result = server.set_card_hand_query(
			&GameSession::revision_card_hand_query_callback, this);
	if (result == FT_ERR_SUCCESS)
		result = server.set_card_choice_handler(
			&GameSession::revision_card_choice_callback, this);
	if (result == FT_ERR_SUCCESS
		&& !this->revision_server_checkpoint_state_.empty())
		result = server.restore_checkpoint(
			this->revision_server_checkpoint_state_.data(),
			this->revision_server_checkpoint_state_.size());
	if (result == FT_ERR_SUCCESS)
		result = server.set_checkpoint_committer(
			&GameSession::revision_checkpoint_committer_callback, this);
	return (result);
}

int32_t GameSession::bind_world_revision_server(
	WorldRevisionServer &server,
	WorldRevisionServerAuthorizer authorizer,
	void *authorizer_user_data,
	WorldRevisionServerStationAccessAuthorizer station_authorizer,
	void *station_authorizer_user_data,
	WorldRevisionServerInstabilityViewAuthorizer instability_authorizer,
	void *instability_authorizer_user_data) noexcept
{
	if (authorizer == nullptr || station_authorizer == nullptr
		|| (instability_authorizer == nullptr
			&& instability_authorizer_user_data != nullptr))
		return (FT_ERR_INVALID_ARGUMENT);
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (this->revision_occupancy_provider_ == nullptr
		|| this->revision_clock_provider_ == nullptr)
		return (FT_ERR_PERMISSION_DENIED);
	int32_t result = server.set_authorizer(authorizer, authorizer_user_data);
	if (result == FT_ERR_SUCCESS)
		result = server.set_station_access_authorizer(station_authorizer,
			station_authorizer_user_data);
	if (result == FT_ERR_SUCCESS && instability_authorizer != nullptr)
		result = server.set_instability_view_authorizer(
			instability_authorizer, instability_authorizer_user_data);
	if (result == FT_ERR_SUCCESS)
		result = this->bind_world_revision_server(server);
	return (result);
}

int32_t GameSession::revision_checkpoint_committer_callback(
	const uint8_t *bytes, std::size_t byte_count, void *user_data) noexcept
{
	if (user_data == nullptr || bytes == nullptr || byte_count == 0U
		|| byte_count > 64U * 1024U * 1024U)
		return (FT_ERR_INVALID_ARGUMENT);
	GameSession *session = static_cast<GameSession *>(user_data);
	std::vector<uint8_t> staged;
	try
	{
		staged.assign(bytes, bytes + byte_count);
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	session->revision_server_checkpoint_state_.swap(staged);
	/* Keep the latest in-memory server checkpoint even when the atomic session
	 * replacement fails. The server has already advanced; reverting only these
	 * bytes would let a later session save pair newer World state with stale
	 * replay state. An exact request retry reserializes and retries this save. */
	return (session->save_session_snapshot());
}

int32_t GameSession::commit_regeneration_start(uint64_t actor_id,
	uint64_t loom_id, uint64_t request_id,
	uint64_t expected_selection_revision,
	uint64_t expected_policy_revision, uint32_t opening_card_count) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<uint8_t> payload;
	std::vector<uint8_t> card_state_before;
	std::vector<uint8_t> journal_state_before;
	std::vector<uint64_t> persisted_participant_ids;
	std::vector<uint64_t> start_participant_ids;
	game_inventory_snapshot inventory_before = {};
	game_inventory_quantity_result currency_result = {};
	RegenerationCardActionResult opening_deal_result = {};
	GameTransactionJournal::Record existing = {};
	WorldRevisionCostQuote quote = {};
	uint64_t journal_sequence = 0U;
	uint64_t inventory_revision = 0U;
	uint64_t deadline_epoch_ms = 0U;
	uint64_t current_epoch_ms = 0U;
	uint64_t precommit_epoch_ms = 0U;
	uint64_t persisted_timeout_ms = 0U;
	uint32_t existing_payload_version = 0U;
	uint32_t start_mode = 0U;
	uint32_t start_player_count = 0U;
	bool persisted_deadline = false;
	bool replayed = false;
	int32_t result;

	if (!this->active_ || actor_id == 0U || loom_id == 0U
		|| request_id == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	if (!this->regeneration_cards_.is_initialized()
		|| this->regeneration_world_rules_policy_.generation_manifest_hash == 0U)
		return (FT_ERR_CONFIGURATION);
	const auto actor_is_authorized = [this, actor_id]() noexcept
	{
		return (this->authenticated_actor_authorizer_ != nullptr
			&& this->authenticated_actor_authorizer_(actor_id,
				this->authenticated_actor_authorizer_user_data_));
	};
	if (!actor_is_authorized())
		return (FT_ERR_PERMISSION_DENIED);
	if (this->revision_clock_provider_ == nullptr)
		return (FT_ERR_INVALID_STATE);
	result = this->transaction_journal_.find(WORLD_LOOM_START_SCOPE,
		request_id, &existing);
	if (result == FT_ERR_SUCCESS)
	{
		existing_payload_version = existing.payload.size() >= 8U
			? game_session_read_u32(existing.payload, 4U) : 0U;
		if (existing.transaction_type != WORLD_LOOM_START_TRANSACTION_TYPE
			|| (existing_payload_version == 1U
				&& existing.payload.size() != 56U)
			|| (existing_payload_version == 2U
				&& existing.payload.size() != 72U)
			|| (existing_payload_version == 3U
				&& existing.payload.size() != 80U)
			|| (existing_payload_version == 4U
				&& existing.payload.size() != 92U)
			|| (existing_payload_version == 5U
				&& existing.payload.size() < 100U)
			|| (existing_payload_version == 6U
				&& existing.payload.size() < 120U)
			|| (existing_payload_version != 1U
				&& existing_payload_version != 2U
				&& existing_payload_version != 3U
				&& existing_payload_version != 4U
				&& existing_payload_version != 5U
				&& existing_payload_version != 6U)
			|| existing.payload[0] != 'W' || existing.payload[1] != 'L'
			|| existing.payload[2] != 'S' || existing.payload[3] != 'T'
			|| game_session_read_u64(existing.payload, 8U) != actor_id
			|| game_session_read_u64(existing.payload, 16U) != loom_id
			|| game_session_read_u64(existing.payload, 24U)
				!= expected_selection_revision
			|| game_session_read_u64(existing.payload, 32U)
				!= expected_policy_revision
			|| game_session_read_u32(existing.payload, 40U)
				!= opening_card_count)
			return (FT_ERR_INVALID_ARGUMENT);
		if (existing_payload_version >= 2U)
		{
			deadline_epoch_ms = game_session_read_u64(existing.payload, 56U);
			persisted_timeout_ms = game_session_read_u64(existing.payload, 64U);
			if (deadline_epoch_ms == 0U
				|| persisted_timeout_ms
					< MINIMUM_REVISION_DECISION_TIMEOUT_MS
				|| persisted_timeout_ms
					> MAXIMUM_REVISION_DECISION_TIMEOUT_MS)
				return (FT_ERR_INVALID_STATE);
			persisted_deadline = true;
		}
		if (existing_payload_version >= 3U)
		{
			start_mode = game_session_read_u32(existing.payload, 72U);
			start_player_count = game_session_read_u32(existing.payload, 76U);
			if (start_player_count == 0U
				|| (start_mode != 1U && start_mode != 2U)
				|| (start_mode == 1U && start_player_count != 1U)
				|| (start_mode == 2U && start_player_count < 2U))
				return (FT_ERR_INVALID_STATE);
		}
		if (existing_payload_version >= 4U
			&& (game_session_read_u32(existing.payload, 80U) > 256U
				|| game_session_read_u32(existing.payload, 84U) > 256U
				|| game_session_read_u32(existing.payload, 80U)
					+ game_session_read_u32(existing.payload, 84U) == 0U
				|| game_session_read_u32(existing.payload, 80U)
					+ game_session_read_u32(existing.payload, 84U) > 256U
				|| game_session_read_u32(existing.payload, 88U)
					!= WORLD_REVISION_SETTLEMENT_RETAIN_COMMITTED_COST))
			return (FT_ERR_INVALID_STATE);
		if (existing_payload_version >= 5U)
		{
			const uint32_t participant_count = game_session_read_u32(
				existing.payload, existing_payload_version == 5U ? 92U : 96U);
			const std::size_t participants_offset =
				existing_payload_version == 5U ? 96U : 100U;
			const std::size_t fixed_size =
				existing_payload_version == 5U ? 100U : 120U;
			if (participant_count != start_player_count
				|| participant_count > 4096U
				|| existing.payload.size() != fixed_size
					+ static_cast<std::size_t>(participant_count) * 8U)
				return (FT_ERR_INVALID_STATE);
			try
			{
				persisted_participant_ids.reserve(participant_count);
				for (uint32_t index = 0U; index < participant_count; ++index)
					persisted_participant_ids.push_back(game_session_read_u64(
						existing.payload, participants_offset
							+ static_cast<std::size_t>(index) * 8U));
			}
			catch (const std::bad_alloc &)
			{
				return (FT_ERR_NO_MEMORY);
			}
			if (game_session_validate_revision_actor_ids(
					persisted_participant_ids) != FT_ERR_SUCCESS
				|| !std::is_sorted(persisted_participant_ids.begin(),
					persisted_participant_ids.end())
				|| !std::binary_search(persisted_participant_ids.begin(),
					persisted_participant_ids.end(), actor_id))
				return (FT_ERR_INVALID_STATE);
			if (existing_payload_version == 6U)
			{
				uint64_t card_deal_request_id = 0U;
				uint32_t card_deal_count = 0U;
				const std::size_t metadata_offset = participants_offset
					+ static_cast<std::size_t>(participant_count) * 8U;
				if (game_session_read_u32(existing.payload, 92U) == 0U
					|| game_session_read_u32(existing.payload, metadata_offset)
						!= RegenerationCardSession::CONTENT_VERSION
					|| game_session_read_u64(existing.payload, metadata_offset + 4U)
						== 0U
					|| game_session_read_u64(existing.payload, metadata_offset + 4U)
						!= this->regeneration_world_rules_policy_
							.generation_manifest_hash
					|| game_session_read_u64(existing.payload, metadata_offset + 12U)
						!= this->trusted_script_manifest_hash_)
					return (FT_ERR_INVALID_STATE);
				result = this->regeneration_cards_.get_starting_hand_deal_identity(
					&card_deal_request_id, &card_deal_count);
				if (result != FT_ERR_SUCCESS
					|| card_deal_request_id != request_id
					|| card_deal_count != opening_card_count)
					return (FT_ERR_INVALID_STATE);
			}
		}
		if (existing.state == GameTransactionJournal::ABORTED)
			return (FT_ERR_INVALID_OPERATION);
		if (existing.state == GameTransactionJournal::COMMITTED)
		{
			const World::WorldRevision committed_revision =
				this->world_.world_revision();
			if (existing_payload_version >= 6U
				&& committed_revision.identifier
					!= game_session_read_u32(existing.payload, 92U))
				return (FT_ERR_INVALID_STATE);
			if (committed_revision.pending
				&& !committed_revision.regenerating
				&& this->world_.revision_decision_deadline_epoch() == 0U)
				return (FT_ERR_INVALID_STATE);
			if (committed_revision.pending
				&& !this->world_.revision_barriers_active())
			{
				result = this->world_.set_revision_barriers_active(true);
				if (result != FT_ERR_SUCCESS)
					return (result);
			}
			if (committed_revision.pending && !committed_revision.regenerating
				&& !this->world_.revision_barriers_active())
				return (FT_ERR_INVALID_STATE);
			/* The WorldRevisionServer owns the request replay record for this
			 * callback. Its checkpoint callback persists that record and this
			 * committed session state together after this callback returns. */
			this->world_loom_start_committed_ = committed_revision.pending
				&& !committed_revision.regenerating;
			return (FT_ERR_SUCCESS);
		}
		if (existing.state != GameTransactionJournal::PREPARED)
			return (FT_ERR_INVALID_STATE);
		/* WLS1-WLS5 lack the full participant/content binding. Retire those
		 * prepared records rather than resume them under a different contract. */
		if (existing_payload_version < 6U)
		{
			result = this->transaction_journal_.mark_aborted(
				WORLD_LOOM_START_SCOPE, request_id);
			if (result == FT_ERR_SUCCESS)
				result = this->save_session_snapshot();
			return (result == FT_ERR_SUCCESS ? FT_ERR_INVALID_STATE : result);
		}
	}
	else if (result != FT_ERR_NOT_FOUND)
		return (result);
	result = this->update_revision_occupancy();
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (this->revision_active_player_count_ == 0U)
		return (FT_ERR_INVALID_STATE);
	if (this->revision_occupancy_provider_ == nullptr)
	{
		try
		{
			this->revision_participant_actor_ids_.assign(1U, actor_id);
		}
		catch (const std::bad_alloc &)
		{
			return (FT_ERR_NO_MEMORY);
		}
	}
	else if (std::find(this->revision_participant_actor_ids_.begin(),
		this->revision_participant_actor_ids_.end(), actor_id)
		== this->revision_participant_actor_ids_.end())
		return (FT_ERR_PERMISSION_DENIED);
	try
	{
		start_participant_ids = this->revision_participant_actor_ids_;
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	std::sort(start_participant_ids.begin(), start_participant_ids.end());
	if (start_participant_ids.empty()
		|| start_participant_ids.size() != this->revision_active_player_count_
		|| start_participant_ids.size()
			> WorldRevisionManager::MAXIMUM_OCCUPIED_CHUNKS)
		return (FT_ERR_INVALID_STATE);
	if (existing.sequence != 0U && existing_payload_version >= 3U)
	{
		if (this->revision_active_player_count_ != start_player_count)
		{
			result = this->transaction_journal_.mark_aborted(
				WORLD_LOOM_START_SCOPE, request_id);
			if (result == FT_ERR_SUCCESS)
				result = this->save_session_snapshot();
			return (result == FT_ERR_SUCCESS ? FT_ERR_INVALID_STATE : result);
		}
	}
	if (existing_payload_version >= 5U
		&& start_participant_ids != persisted_participant_ids)
	{
		result = this->transaction_journal_.mark_aborted(
			WORLD_LOOM_START_SCOPE, request_id);
		if (result == FT_ERR_SUCCESS)
			result = this->save_session_snapshot();
		return (result == FT_ERR_SUCCESS ? FT_ERR_INVALID_STATE : result);
	}
	else
	{
		start_player_count = this->revision_active_player_count_;
		start_mode = start_player_count > 1U ? 2U : 1U;
	}
	const uint64_t decision_timeout_ms = start_mode == 2U
		? this->revision_multiplayer_decision_timeout_ms_
		: this->revision_solo_decision_timeout_ms_;
	result = this->revision_clock_provider_(&current_epoch_ms,
		this->revision_clock_provider_user_data_);
	if (result != FT_ERR_SUCCESS || current_epoch_ms == 0U)
		return (result == FT_ERR_SUCCESS ? FT_ERR_INVALID_STATE : result);
	if (!persisted_deadline)
	{
		if (current_epoch_ms > std::numeric_limits<uint64_t>::max()
			- decision_timeout_ms)
			return (FT_ERR_OUT_OF_RANGE);
		deadline_epoch_ms = current_epoch_ms
			+ decision_timeout_ms;
	}
	World::WorldRevision revision = this->world_.world_revision();
	if (!revision.pending || revision.regenerating
		|| this->world_.revision_barriers_active()
		|| this->world_.revision_decision_deadline_epoch() != 0U
		|| revision.selection_revision != expected_selection_revision
		|| revision.cost_policy_revision != expected_policy_revision
		|| revision.selected_count == 0U)
		return (FT_ERR_INVALID_STATE);
	result = this->world_.query_revision_start_cost(
		expected_selection_revision, expected_policy_revision,
		opening_card_count, &quote);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (quote.total_currency_cost
		> static_cast<uint64_t>(std::numeric_limits<int32_t>::max())
		|| quote.revision_identifier == 0U
		|| quote.currency_item_id > static_cast<uint32_t>(
			std::numeric_limits<int32_t>::max()))
		return (FT_ERR_OUT_OF_RANGE);
	try
	{
		payload.reserve(120U + start_participant_ids.size() * 8U);
		payload.push_back('W');
		payload.push_back('L');
		payload.push_back('S');
		payload.push_back('T');
		game_session_append_u32(payload, 6U);
		game_session_append_u64(payload, actor_id);
		game_session_append_u64(payload, loom_id);
		game_session_append_u64(payload, expected_selection_revision);
		game_session_append_u64(payload, expected_policy_revision);
		game_session_append_u32(payload, opening_card_count);
		game_session_append_u32(payload, quote.currency_item_id);
		game_session_append_u64(payload, quote.total_currency_cost);
		game_session_append_u64(payload, deadline_epoch_ms);
		game_session_append_u64(payload,
			persisted_deadline ? persisted_timeout_ms : decision_timeout_ms);
		game_session_append_u32(payload, start_mode);
		game_session_append_u32(payload, start_player_count);
		game_session_append_u32(payload, quote.selected_paid_chunks);
		game_session_append_u32(payload, quote.selected_bonus_chunks);
		game_session_append_u32(payload,
			WORLD_REVISION_SETTLEMENT_RETAIN_COMMITTED_COST);
		game_session_append_u32(payload, quote.revision_identifier);
		game_session_append_u32(payload,
			static_cast<uint32_t>(start_participant_ids.size()));
		for (uint64_t participant_actor_id : start_participant_ids)
			game_session_append_u64(payload, participant_actor_id);
		game_session_append_u32(payload,
			RegenerationCardSession::CONTENT_VERSION);
		game_session_append_u64(payload,
			this->regeneration_world_rules_policy_.generation_manifest_hash);
		game_session_append_u64(payload,
			this->trusted_script_manifest_hash_);
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	if (existing.sequence != 0U && existing.payload != payload)
	{
		if (existing.state == GameTransactionJournal::PREPARED
			&& existing_payload_version == 6U)
		{
			result = this->transaction_journal_.mark_aborted(
				WORLD_LOOM_START_SCOPE, request_id);
			if (result == FT_ERR_SUCCESS)
				result = this->save_session_snapshot();
			return (result == FT_ERR_SUCCESS
				? FT_ERR_INVALID_STATE : result);
		}
		return (FT_ERR_INVALID_ARGUMENT);
	}
	result = this->player_character_.get_inventory().get_snapshot(
		inventory_before);
	if (result == FT_ERR_SUCCESS)
		result = this->player_character_.get_inventory().get_revision(
			&inventory_revision);
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_cards_.serialize_snapshot(
			card_state_before);
	if (result == FT_ERR_SUCCESS)
		result = this->transaction_journal_.serialize(journal_state_before);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (existing.sequence == 0U)
	{
		if (!actor_is_authorized())
			return (FT_ERR_PERMISSION_DENIED);
		result = this->transaction_journal_.prepare(WORLD_LOOM_START_SCOPE,
			request_id, WORLD_LOOM_START_TRANSACTION_TYPE, payload.data(),
			static_cast<uint32_t>(payload.size()), &journal_sequence,
			&replayed);
		if (result != FT_ERR_SUCCESS)
			return (result);
		result = this->save_session_snapshot();
		if (result != FT_ERR_SUCCESS)
		{
			const int32_t restore_result = this->transaction_journal_.deserialize(
				journal_state_before.data(), journal_state_before.size());
			return (restore_result == FT_ERR_SUCCESS
				? result : restore_result);
		}
	}
	(void)journal_sequence;
	(void)replayed;
	/* Occupancy and pricing can change while the prepared checkpoint is being
	 * written. Refresh both immediately before the debit/deal boundary. */
	WorldRevisionCostQuote fresh_quote = {};
	std::vector<uint64_t> fresh_participant_ids;
	result = this->update_revision_occupancy();
	if (result == FT_ERR_SUCCESS)
	{
		if (this->revision_occupancy_provider_ == nullptr)
		{
			try
			{
				this->revision_participant_actor_ids_.assign(1U, actor_id);
			}
			catch (const std::bad_alloc &)
			{
				result = FT_ERR_NO_MEMORY;
			}
		}
		if (result == FT_ERR_SUCCESS)
		{
			try
			{
				fresh_participant_ids = this->revision_participant_actor_ids_;
			}
			catch (const std::bad_alloc &)
			{
				result = FT_ERR_NO_MEMORY;
			}
		}
		std::sort(fresh_participant_ids.begin(), fresh_participant_ids.end());
		const World::WorldRevision fresh_revision =
			this->world_.world_revision();
		if (result == FT_ERR_SUCCESS
			&& (this->revision_active_player_count_ != start_player_count
			|| fresh_participant_ids != start_participant_ids
			|| std::find(fresh_participant_ids.begin(),
				fresh_participant_ids.end(), actor_id)
				== fresh_participant_ids.end()
			|| !fresh_revision.pending || fresh_revision.regenerating
			|| this->world_.revision_barriers_active()
			|| fresh_revision.selection_revision != expected_selection_revision
			|| fresh_revision.cost_policy_revision != expected_policy_revision))
			result = FT_ERR_INVALID_STATE;
	}
	if (result == FT_ERR_SUCCESS)
		result = this->world_.query_revision_start_cost(
			expected_selection_revision, expected_policy_revision,
			opening_card_count, &fresh_quote);
	if (result == FT_ERR_SUCCESS
		&& (fresh_quote.revision_identifier != quote.revision_identifier
			|| fresh_quote.selection_revision != quote.selection_revision
			|| fresh_quote.cost_policy_revision != quote.cost_policy_revision
			|| fresh_quote.selected_paid_chunks != quote.selected_paid_chunks
			|| fresh_quote.selected_bonus_chunks != quote.selected_bonus_chunks
			|| fresh_quote.opening_card_count != quote.opening_card_count
			|| fresh_quote.currency_item_id != quote.currency_item_id
			|| fresh_quote.chunk_currency_cost != quote.chunk_currency_cost
			|| fresh_quote.opening_card_currency_cost
				!= quote.opening_card_currency_cost
			|| fresh_quote.total_currency_cost != quote.total_currency_cost))
		result = FT_ERR_INVALID_STATE;
	if (result == FT_ERR_SUCCESS)
		result = this->revision_clock_provider_(&precommit_epoch_ms,
			this->revision_clock_provider_user_data_);
	if (result == FT_ERR_SUCCESS
		&& (precommit_epoch_ms == 0U
			|| precommit_epoch_ms >= deadline_epoch_ms))
		result = FT_ERR_INVALID_STATE;
	if (result != FT_ERR_SUCCESS)
	{
		const int32_t operation_result = result;
		const int32_t abort_result = this->transaction_journal_.mark_aborted(
			WORLD_LOOM_START_SCOPE, request_id);
		if (abort_result != FT_ERR_SUCCESS)
			return (abort_result);
		const int32_t checkpoint_result = this->save_session_snapshot();
		return (checkpoint_result == FT_ERR_SUCCESS
			? operation_result : checkpoint_result);
	}
	if (!actor_is_authorized())
	{
		const int32_t abort_result = this->transaction_journal_.mark_aborted(
			WORLD_LOOM_START_SCOPE, request_id);
		if (abort_result != FT_ERR_SUCCESS)
			return (abort_result);
		const int32_t checkpoint_result = this->save_session_snapshot();
		return (checkpoint_result == FT_ERR_SUCCESS
			? FT_ERR_PERMISSION_DENIED : checkpoint_result);
	}
	result = this->regeneration_cards_.preflight_starting_hand_deal(
		request_id, opening_card_count);
	if (result != FT_ERR_SUCCESS)
	{
		const int32_t operation_result = result;
		const int32_t abort_result = this->transaction_journal_.mark_aborted(
			WORLD_LOOM_START_SCOPE, request_id);
		if (abort_result != FT_ERR_SUCCESS)
			return (abort_result);
		const int32_t checkpoint_result = this->save_session_snapshot();
		return (checkpoint_result == FT_ERR_SUCCESS
			? operation_result : checkpoint_result);
	}
	if (quote.total_currency_cost != 0U)
	{
		result = this->player_character_.get_inventory().remove_item_quantity(
			static_cast<int32_t>(quote.currency_item_id),
			static_cast<int32_t>(quote.total_currency_cost), inventory_revision,
			WORLD_LOOM_START_SCOPE, request_id, &currency_result);
	}
	else
		result = FT_ERR_SUCCESS;
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_cards_.deal_starting_hand(request_id,
			opening_card_count, &opening_deal_result);
	if (result != FT_ERR_SUCCESS)
	{
		int32_t rollback_result = this->player_character_.get_inventory()
			.restore_snapshot(inventory_before);
		const int32_t destroy_card_result = this->regeneration_cards_.destroy();
		int32_t restore_card_result = destroy_card_result;
		if (destroy_card_result == FT_ERR_SUCCESS)
			restore_card_result = this->regeneration_cards_.restore_snapshot(
				card_state_before.data(), card_state_before.size());
		if (rollback_result == FT_ERR_SUCCESS
			&& restore_card_result != FT_ERR_SUCCESS)
			rollback_result = restore_card_result;
		const int32_t abort_result = this->transaction_journal_.mark_aborted(
			WORLD_LOOM_START_SCOPE, request_id);
		if (rollback_result == FT_ERR_SUCCESS && abort_result != FT_ERR_SUCCESS)
			rollback_result = abort_result;
		const int32_t save_result = this->save_session_snapshot();
		if (rollback_result == FT_ERR_SUCCESS && save_result != FT_ERR_SUCCESS)
			rollback_result = save_result;
		return (rollback_result == FT_ERR_SUCCESS ? result : rollback_result);
	}
	if (!actor_is_authorized())
		result = FT_ERR_PERMISSION_DENIED;
	else
		result = this->world_.set_revision_barriers_active(true);
	if (result == FT_ERR_SUCCESS)
		result = this->world_.set_revision_decision_deadline_epoch(
			deadline_epoch_ms);
	if (result == FT_ERR_SUCCESS && !actor_is_authorized())
		result = FT_ERR_PERMISSION_DENIED;
	if (result == FT_ERR_SUCCESS)
		result = this->transaction_journal_.mark_committed(
			WORLD_LOOM_START_SCOPE, request_id);
	if (result == FT_ERR_SUCCESS)
		this->world_loom_start_committed_ = true;
	else
	{
		const int32_t operation_result = result;
		int32_t rollback_result = this->player_character_.get_inventory()
			.restore_snapshot(inventory_before);
		const int32_t destroy_card_result = this->regeneration_cards_.destroy();
		int32_t restore_card_result = destroy_card_result;
		if (destroy_card_result == FT_ERR_SUCCESS)
			restore_card_result = this->regeneration_cards_.restore_snapshot(
				card_state_before.data(), card_state_before.size());
		if (rollback_result == FT_ERR_SUCCESS
			&& restore_card_result != FT_ERR_SUCCESS)
			rollback_result = restore_card_result;
		const int32_t barrier_result =
			this->world_.set_revision_barriers_active(false);
		if (rollback_result == FT_ERR_SUCCESS
			&& barrier_result != FT_ERR_SUCCESS)
			rollback_result = barrier_result;
		const int32_t deadline_result =
			this->world_.clear_revision_decision_deadline_epoch();
		if (rollback_result == FT_ERR_SUCCESS
			&& deadline_result != FT_ERR_SUCCESS)
			rollback_result = deadline_result;
		const int32_t abort_result = this->transaction_journal_.mark_aborted(
			WORLD_LOOM_START_SCOPE, request_id);
		if (rollback_result == FT_ERR_SUCCESS && abort_result != FT_ERR_SUCCESS)
			rollback_result = abort_result;
		const int32_t save_result = this->save_session_snapshot();
		if (rollback_result == FT_ERR_SUCCESS && save_result != FT_ERR_SUCCESS)
			rollback_result = save_result;
		return (rollback_result == FT_ERR_SUCCESS
			? operation_result : rollback_result);
	}
	return (result);
}

int32_t GameSession::finalize_regeneration_start(
	uint64_t authoritative_epoch) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	World::WorldRevision revision;
	uint32_t resolved_count = 0U;
	uint32_t required_discard_count = 0U;
	uint32_t pending_choice_count = 0U;
	uint64_t host_epoch_ms = 0U;
	bool replayed = false;
	int32_t result;

	if (!this->active_ || !this->world_loom_start_committed_)
		return (FT_ERR_INVALID_STATE);
	if (this->revision_clock_provider_ == nullptr)
		return (FT_ERR_INVALID_STATE);
	result = this->revision_clock_provider_(&host_epoch_ms,
		this->revision_clock_provider_user_data_);
	if (result != FT_ERR_SUCCESS || host_epoch_ms == 0U)
		return (result == FT_ERR_SUCCESS ? FT_ERR_INVALID_STATE : result);
	authoritative_epoch = host_epoch_ms;
	revision = this->world_.world_revision();
	if (revision.regenerating)
		return (this->save_session_snapshot());
	if (!revision.pending)
		return (FT_ERR_INVALID_STATE);
	const uint64_t deadline_epoch_ms =
		this->world_.revision_decision_deadline_epoch();
	if (deadline_epoch_ms != 0U && authoritative_epoch < deadline_epoch_ms)
		return (FT_ERR_INVALID_OPERATION);
	/* This ID is reserved for the one deadline-expiry command belonging to
	 * the active World Loom session. RCS1 persists its retry result. */
	result = this->resolve_expired_regeneration_choices_internal(UINT64_MAX,
		authoritative_epoch, &resolved_count);
	if (result == FT_ERR_SUCCESS && resolved_count != 0U)
		result = this->save_session_snapshot();
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = this->regeneration_cards_.get_pending_choice_count(
		&pending_choice_count);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (pending_choice_count != 0U)
		return (FT_ERR_INVALID_OPERATION);
	for (;;)
	{
		card_game_host_intent_record pending_notice = {};
		bool is_draw_notice = false;
		result = this->regeneration_cards_.peek_pending_intent(
			&pending_notice);
		if (result == FT_ERR_SUCCESS)
		{
			result = this->regeneration_cards_.is_draw_notice(pending_notice,
				&is_draw_notice);
			if (result != FT_ERR_SUCCESS)
				return (result);
			if (is_draw_notice)
			{
				result = this->consume_pending_regeneration_draw_notice(
					&pending_notice);
				if (result != FT_ERR_SUCCESS)
					return (result);
				continue ;
			}
		}
		else if (result != FT_ERR_NOT_FOUND)
			return (result);
		result = this->apply_pending_regeneration_card_intent(&replayed);
		if (result == FT_ERR_NOT_FOUND)
			break ;
		if (result != FT_ERR_SUCCESS)
			return (result);
	}
	result = this->regeneration_cards_.get_pending_required_discard_count(
		&required_discard_count);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (required_discard_count != 0U)
	{
		std::vector<uint8_t> previous_card_state;
		uint32_t resolved_discards = 0U;
		const uint64_t request_namespace = deadline_epoch_ms == 0U
			? 1U : deadline_epoch_ms;
		result = this->regeneration_cards_.serialize_snapshot(
			previous_card_state);
		if (result == FT_ERR_SUCCESS)
			result = this->regeneration_cards_
				.resolve_pending_required_discards_to_default(
					request_namespace, &resolved_discards);
		if (result == FT_ERR_SUCCESS && resolved_discards != 0U)
			result = this->save_session_snapshot();
		if (result != FT_ERR_SUCCESS && !previous_card_state.empty())
		{
			const int32_t restore_result =
				this->regeneration_cards_.restore_snapshot(
					previous_card_state.data(), previous_card_state.size());
			if (restore_result != FT_ERR_SUCCESS)
				return (restore_result);
		}
		if (result != FT_ERR_SUCCESS)
			return (result);
		result = this->regeneration_cards_.get_pending_required_discard_count(
			&required_discard_count);
		if (result != FT_ERR_SUCCESS)
			return (result);
		if (required_discard_count != 0U)
			return (FT_ERR_INVALID_STATE);
	}
	result = this->world_.set_revision_generation_requested(true);
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result == FT_ERR_SUCCESS)
		result = this->world_.start_revision_regeneration();
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	return (result);
}

int32_t GameSession::retry_failed_regeneration() noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	if (!this->active_ || !this->world_.revision_barriers_active())
		return (FT_ERR_INVALID_OPERATION);
	const World::WorldRevision revision = this->world_.world_revision();
	if (revision.pending || revision.regenerating)
		return (FT_ERR_INVALID_OPERATION);
	/* Persist the committed barrier/request and the latest per-chunk receipts
	 * before workers can publish another chunk. */
	int32_t result = this->save_session_snapshot();
	if (result == FT_ERR_SUCCESS)
		result = this->world_.retry_failed_revision_regeneration();
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	return (result);
}

int32_t GameSession::resume_requested_regeneration() noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	if (!this->world_.revision_generation_requested())
		return (FT_ERR_SUCCESS);
	const World::WorldRevision revision = this->world_.world_revision();
	if (revision.regenerating)
		return (FT_ERR_SUCCESS);
	bool selected_chunks_ready = false;
	int32_t result = this->world_.load_selected_revision_chunks(1U,
		&selected_chunks_ready);
	if (result != FT_ERR_SUCCESS || !selected_chunks_ready)
		return (result);
	if (revision.pending)
	{
		if (this->world_.revision_completed_rules_pending())
			result = this->world_.rehydrate_completed_revision_rules(
				this->regeneration_world_rules_);
		if (result == FT_ERR_SUCCESS)
			result = this->world_.start_revision_regeneration();
	}
	else
	{
		/* The loaded request remains committed and barriered. Re-checkpoint it
		 * before clearing in-memory failure progress and scheduling replay. */
		result = this->save_session_snapshot();
		if (result == FT_ERR_SUCCESS)
			result = this->world_.retry_failed_revision_regeneration();
	}
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	return (result);
}

int32_t GameSession::apply_pending_regeneration_card_intent(
	bool *replayed_out) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<uint8_t> previous_card_state;
	std::vector<uint8_t> previous_rules_state;
	std::vector<uint8_t> previous_instability_state;
	std::vector<World::RevisionChunkCoordinate> instability_targets;
	RegenerationPolicyIntent intent = {};
	World::WorldRevision revision;
	bool replayed = false;
	bool instability_restore_needed = false;
	int32_t instability_delta = 0;
	int32_t result;
	int32_t rollback_result;

	if (replayed_out == nullptr || !this->active_
		|| !this->regeneration_cards_.is_initialized()
		|| !this->regeneration_world_rules_.is_initialized())
		return (FT_ERR_INVALID_ARGUMENT);
	if (!this->world_loom_start_committed_
		|| !this->world_.world_revision().pending)
		return (FT_ERR_INVALID_OPERATION);
	*replayed_out = false;
	result = this->regeneration_cards_.peek_pending_card_intent(&intent);
	revision = this->world_.world_revision();
	if (result == FT_ERR_SUCCESS && revision.regenerating)
		result = FT_ERR_INVALID_OPERATION;
	if (result == FT_ERR_SUCCESS
		&& intent.card_definition_id == 7U && !revision.pending)
		result = FT_ERR_INVALID_OPERATION;
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_cards_.serialize_snapshot(previous_card_state);
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_world_rules_.serialize(previous_rules_state);
	if (result == FT_ERR_SUCCESS
		&& (intent.card_definition_id == 11U
			|| intent.card_definition_id
				== RegenerationCardSession::ULTIMATE_GREED_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::BIOME_RUPTURE_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::VOLATILE_STABILIZER_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::RUINED_VILLAGE_RELIC_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::UNSTABLE_CATALYST_CARD_DEFINITION_ID))
	{
		if (intent.card_definition_id
			== RegenerationCardSession::VOLATILE_STABILIZER_CARD_DEFINITION_ID)
			instability_delta = intent.private_result != 0U
				? this->volatile_stabilizer_overload_surge_
				: -this->volatile_stabilizer_success_reduction_;
		else if (intent.card_definition_id == 11U)
			instability_delta = this->ore_overgrowth_instability_delta_;
		else if (intent.card_definition_id
			== RegenerationCardSession::UNSTABLE_CATALYST_CARD_DEFINITION_ID)
			instability_delta = this->unstable_catalyst_instability_delta_;
		else if (intent.card_definition_id
			== RegenerationCardSession::ULTIMATE_GREED_CARD_DEFINITION_ID)
			instability_delta = this->ultimate_greed_instability_delta_;
		else if (intent.card_definition_id
			== RegenerationCardSession::BIOME_RUPTURE_CARD_DEFINITION_ID)
			instability_delta = this->biome_rupture_instability_delta_;
		else if (intent.card_definition_id
			== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID)
			instability_delta = this->volcano_mark_instability_delta_;
		else if (intent.card_definition_id
			== RegenerationCardSession::RUINED_VILLAGE_RELIC_CARD_DEFINITION_ID)
			instability_delta = this->ruined_village_instability_delta_;
		else if (intent.card_definition_id
			== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID)
			instability_delta = this->shipwreck_instability_delta_;
		else if (intent.card_definition_id
			== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID)
			instability_delta = this->pyramid_instability_delta_;
		else if (intent.card_definition_id
			== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID)
			instability_delta = this->canopy_instability_delta_;
		else
			instability_delta = this->spider_nest_instability_delta_;
		if (!this->world_.is_chunk_instability_configured()
			|| instability_delta == 0)
			result = FT_ERR_CONFIGURATION;
		else
			result = this->world_.serialize_chunk_instability(
				previous_instability_state);
		if (result == FT_ERR_SUCCESS)
			result = this->world_.copy_selected_revision_chunks(
				instability_targets);
		if (result == FT_ERR_SUCCESS && instability_targets.empty())
			result = FT_ERR_INVALID_OPERATION;
		if (result == FT_ERR_SUCCESS
			&& intent.card_definition_id
				== RegenerationCardSession::UNSTABLE_CATALYST_CARD_DEFINITION_ID)
		{
			const uint32_t modifier_id =
				game_session_catalyst_modifier_id(intent.private_result);
			std::size_t target_index = 0U;
			bool target_found = false;
			for (; target_index < instability_targets.size(); ++target_index)
			{
				const auto &candidate = instability_targets[target_index];
				if (modifier_id
					== static_cast<uint32_t>(
						REGENERATION_MODIFIER_HOSTILE_SHIPWRECK)
					&& !game_session_chunk_has_ocean_water(this->world_,
						candidate.chunk_x, candidate.chunk_z))
					continue ;
				if (modifier_id
					== static_cast<uint32_t>(
						REGENERATION_MODIFIER_VOLCANIC_OUTPOST)
					&& !game_session_chunk_has_volcanic_surface(this->world_,
						candidate.chunk_x, candidate.chunk_z))
					continue ;
				WorldChunkInstabilityRecord record = {};
				result = this->world_.get_chunk_instability(
					candidate.chunk_x, candidate.chunk_z, &record);
				if (result != FT_ERR_SUCCESS)
					break ;
				bool has_overlay = false;
				for (const auto &modifier : record.permanent_modifiers)
					if (modifier.id >= static_cast<uint32_t>(
							REGENERATION_MODIFIER_HOSTILE_CAMP)
						&& modifier.id <= static_cast<uint32_t>(
							REGENERATION_MODIFIER_RUINED_VILLAGE))
						has_overlay = true;
				if (has_overlay
					|| record.permanent_modifiers.size()
						>= WorldChunkInstabilityStore::MAXIMUM_ENTRIES_PER_RECORD
					|| record.record_revision > UINT32_MAX - 2U
					|| static_cast<uint64_t>(record.current_value)
						+ static_cast<uint32_t>(
							this->unstable_catalyst_instability_delta_)
						> this->chunk_instability_policy_.maximum_value)
					continue ;
				target_found = true;
				break ;
			}
			if (result == FT_ERR_SUCCESS && !target_found)
				result = FT_ERR_NOT_FOUND;
			if (result == FT_ERR_SUCCESS && target_index != 0U)
				std::swap(instability_targets[0],
					instability_targets[target_index]);
			if (result == FT_ERR_SUCCESS)
				instability_targets.resize(1U);
		}
		for (const World::RevisionChunkCoordinate &target
			: instability_targets)
		{
			WorldChunkInstabilityRecord record = {};
			if (result == FT_ERR_SUCCESS)
				result = this->world_.get_chunk_instability(target.chunk_x,
					target.chunk_z, &record);
			if (result == FT_ERR_SUCCESS && instability_delta > 0
				&& static_cast<uint64_t>(record.current_value)
					+ static_cast<uint32_t>(instability_delta)
					> this->chunk_instability_policy_.maximum_value)
				result = FT_ERR_OUT_OF_RANGE;
			if (result != FT_ERR_SUCCESS)
				break;
		}
	}
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_world_rules_.consume_pending_card_intent(
			this->regeneration_cards_, &replayed);
	if (result == FT_ERR_SUCCESS && revision.pending)
		result = this->world_.update_pending_revision_rules(
			this->regeneration_world_rules_);
	if (result == FT_ERR_SUCCESS && intent.card_definition_id
		== RegenerationCardSession::ULTIMATE_GREED_CARD_DEFINITION_ID
		&& !replayed)
	{
		RegenerationCardActionResult draw_result = {};
		result = this->regeneration_cards_.draw_cards(intent.request_id,
			intent.host_intent_sequence, 3U, 0U, &draw_result);
	}
	if (result == FT_ERR_SUCCESS && intent.card_definition_id
		== RegenerationCardSession::FORTUNES_DRAW_CARD_DEFINITION_ID
		&& !replayed)
	{
		RegenerationCardActionResult draw_result = {};
		result = this->regeneration_cards_.draw_cards(intent.request_id,
			intent.host_intent_sequence, 1U, 0U, &draw_result);
	}
	if (result == FT_ERR_SUCCESS
		&& (intent.card_definition_id == 11U
			|| intent.card_definition_id
				== RegenerationCardSession::ULTIMATE_GREED_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::BIOME_RUPTURE_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::VOLATILE_STABILIZER_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::RUINED_VILLAGE_RELIC_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::SHIPWRECK_CHART_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::DESERT_PYRAMID_SEAL_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::ANCIENT_CANOPY_SEAL_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::SPIDER_NEST_SEAL_CARD_DEFINITION_ID
			|| intent.card_definition_id
				== RegenerationCardSession::UNSTABLE_CATALYST_CARD_DEFINITION_ID)
		&& !replayed)
	{
		instability_restore_needed = true;
		for (const World::RevisionChunkCoordinate &target : instability_targets)
		{
			WorldChunkInstabilityRecord record = {};
			int32_t applied_delta = instability_delta;
			result = this->world_.get_chunk_instability(target.chunk_x,
				target.chunk_z, &record);
			if (result == FT_ERR_SUCCESS
				&& intent.card_definition_id
					== RegenerationCardSession::VOLATILE_STABILIZER_CARD_DEFINITION_ID
				&& instability_delta < 0)
				applied_delta = -static_cast<int32_t>(std::min(
					record.current_value,
					static_cast<uint32_t>(-instability_delta)));
			if (result == FT_ERR_SUCCESS && applied_delta != 0)
				result = this->world_.adjust_chunk_instability(
					record.record_revision, target.chunk_x, target.chunk_z,
				applied_delta, &record);
			if (result == FT_ERR_SUCCESS
				&& intent.card_definition_id
					== RegenerationCardSession::UNSTABLE_CATALYST_CARD_DEFINITION_ID)
			{
				const uint32_t modifier_id =
					game_session_catalyst_modifier_id(intent.private_result);
				result = this->world_.add_chunk_permanent_modifier(
					record.record_revision, target.chunk_x, target.chunk_z,
					modifier_id, static_cast<uint32_t>(record.record_revision),
					&record);
			}
			if (result == FT_ERR_SUCCESS
				&& intent.card_definition_id
					== RegenerationCardSession::VOLATILE_STABILIZER_CARD_DEFINITION_ID
				&& intent.private_result != 0U)
			{
				result = this->world_.add_chunk_permanent_modifier(
					record.record_revision, target.chunk_x, target.chunk_z,
					REGENERATION_MODIFIER_STABILIZER_OVERLOAD,
					static_cast<uint32_t>(record.record_revision), &record);
			}
			if (result != FT_ERR_SUCCESS)
				break;
		}
	}
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result != FT_ERR_SUCCESS && !previous_card_state.empty()
		&& !previous_rules_state.empty())
	{
		rollback_result = FT_ERR_SUCCESS;
		const int32_t restore_card_result =
			this->regeneration_cards_.restore_snapshot(
				previous_card_state.data(), previous_card_state.size());
		if (rollback_result == FT_ERR_SUCCESS
			&& restore_card_result != FT_ERR_SUCCESS)
			rollback_result = restore_card_result;
		const int32_t restore_rules_result =
			this->regeneration_world_rules_.deserialize(
				previous_rules_state.data(), previous_rules_state.size(),
				this->world_.voxel_generation_settings(),
				this->regeneration_world_rules_policy_);
		if (rollback_result == FT_ERR_SUCCESS
			&& restore_rules_result != FT_ERR_SUCCESS)
			rollback_result = restore_rules_result;
		if (instability_restore_needed)
		{
			const int32_t restore_instability_result =
				this->world_.deserialize_chunk_instability(
					previous_instability_state.data(),
					previous_instability_state.size());
			if (rollback_result == FT_ERR_SUCCESS
				&& restore_instability_result != FT_ERR_SUCCESS)
				rollback_result = restore_instability_result;
		}
		if (revision.pending)
		{
			const int32_t restore_revision_rules_result =
				this->world_.update_pending_revision_rules(
					this->regeneration_world_rules_);
			if (rollback_result == FT_ERR_SUCCESS
				&& restore_revision_rules_result != FT_ERR_SUCCESS)
				rollback_result = restore_revision_rules_result;
		}
		return (rollback_result == FT_ERR_SUCCESS ? result : rollback_result);
	}
	*replayed_out = replayed;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::consume_pending_regeneration_draw_notice(
	card_game_host_intent_record *notice_out) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<uint8_t> card_state_before;
	std::vector<uint8_t> instability_state_before;
	std::vector<World::RevisionChunkCoordinate> selected_chunks;
	std::vector<uint8_t> transaction_payload;
	GameTransactionJournal::Record existing = {};
	card_game_host_intent_record notice = {};
	bool is_notice = false;
	bool instability_snapshot_taken = false;
	bool participant_checkpointed = false;
	bool journal_replayed = false;
	uint64_t journal_sequence = 0U;
	int32_t instability_delta = 0;
	int32_t result;

	if (!this->active_ || notice_out == nullptr
		|| !this->regeneration_cards_.is_initialized())
		return (FT_ERR_INVALID_ARGUMENT);
	if (!this->world_loom_start_committed_
		|| !this->world_.world_revision().pending)
		return (FT_ERR_INVALID_OPERATION);
	result = this->regeneration_cards_.peek_pending_intent(&notice);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = this->regeneration_cards_.is_draw_notice(notice, &is_notice);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (!is_notice)
		return (FT_ERR_INVALID_OPERATION);
	result = this->regeneration_cards_.serialize_snapshot(card_state_before);
	if (result == FT_ERR_SUCCESS
		&& notice.intent.type_id
			== RegenerationCardSession::EMPTY_DRAW_INTENT_TYPE_ID)
		instability_delta =
			this->regeneration_world_rules_policy_.empty_draw_instability_delta;
	else if (result == FT_ERR_SUCCESS)
		instability_delta = this->regeneration_world_rules_policy_
			.hand_overflow_instability_delta;
	if (result == FT_ERR_SUCCESS && instability_delta < 0)
		result = FT_ERR_CONFIGURATION;
	if (result == FT_ERR_SUCCESS && instability_delta > 0)
	{
		if (!this->world_.is_chunk_instability_configured())
			result = FT_ERR_CONFIGURATION;
		else
			result = this->world_.serialize_chunk_instability(
				instability_state_before);
		if (result == FT_ERR_SUCCESS)
			instability_snapshot_taken = true;
		if (result == FT_ERR_SUCCESS)
			result = this->world_.copy_selected_revision_chunks(selected_chunks);
		if (result == FT_ERR_SUCCESS && (selected_chunks.empty()
			|| selected_chunks.size() > DRAW_NOTICE_TRANSACTION_MAXIMUM_CHUNKS))
			result = FT_ERR_INVALID_STATE;
		if (result == FT_ERR_SUCCESS)
		{
			try
			{
				transaction_payload.reserve(DRAW_NOTICE_TRANSACTION_HEADER_BYTES
					+ selected_chunks.size()
						* DRAW_NOTICE_TRANSACTION_ENTRY_BYTES);
				transaction_payload.push_back('D');
				transaction_payload.push_back('R');
				transaction_payload.push_back('N');
				transaction_payload.push_back('1');
				game_session_append_u32(transaction_payload,
					DRAW_NOTICE_TRANSACTION_VERSION);
				game_session_append_u64(transaction_payload, notice.sequence);
				game_session_append_u32(transaction_payload,
					notice.intent.type_id);
				game_session_append_u32(transaction_payload,
					static_cast<uint32_t>(instability_delta));
				game_session_append_u32(transaction_payload,
					static_cast<uint32_t>(selected_chunks.size()));
				game_session_append_u32(transaction_payload, 0U);
			}
			catch (const std::bad_alloc &)
			{
				result = FT_ERR_NO_MEMORY;
			}
		}
		for (const World::RevisionChunkCoordinate &chunk : selected_chunks)
		{
			WorldChunkInstabilityRecord record = {};
			uint32_t applied_delta = 0U;
			if (result == FT_ERR_SUCCESS)
				result = this->world_.get_chunk_instability(chunk.chunk_x,
					chunk.chunk_z, &record);
			if (result == FT_ERR_SUCCESS
				&& record.current_value
					> this->chunk_instability_policy_.maximum_value)
				result = FT_ERR_CONFIGURATION;
			if (result == FT_ERR_SUCCESS
				&& record.record_revision == UINT64_MAX)
				result = FT_ERR_OUT_OF_RANGE;
			if (result == FT_ERR_SUCCESS)
				applied_delta = std::min(static_cast<uint32_t>(instability_delta),
					this->chunk_instability_policy_.maximum_value
						- record.current_value);
			if (result == FT_ERR_SUCCESS)
			{
				try
				{
					game_session_append_u32(transaction_payload,
						static_cast<uint32_t>(chunk.chunk_x));
					game_session_append_u32(transaction_payload,
						static_cast<uint32_t>(chunk.chunk_z));
					game_session_append_u64(transaction_payload,
						record.record_revision);
					game_session_append_u32(transaction_payload,
						record.current_value);
					game_session_append_u32(transaction_payload,
						record.current_value + applied_delta);
				}
				catch (const std::bad_alloc &)
				{
					result = FT_ERR_NO_MEMORY;
				}
			}
		}
		if (result == FT_ERR_SUCCESS)
		{
			result = this->transaction_journal_.find(
				DRAW_NOTICE_TRANSACTION_SCOPE, notice.sequence, &existing);
			if (result == FT_ERR_NOT_FOUND)
				result = this->transaction_journal_.prepare(
					DRAW_NOTICE_TRANSACTION_SCOPE, notice.sequence,
					DRAW_NOTICE_TRANSACTION_TYPE, transaction_payload.data(),
					static_cast<uint32_t>(transaction_payload.size()),
					&journal_sequence, &journal_replayed);
			else if (result == FT_ERR_SUCCESS
				&& (existing.transaction_type
					!= DRAW_NOTICE_TRANSACTION_TYPE
					|| existing.payload != transaction_payload
					|| existing.state != GameTransactionJournal::PREPARED))
				result = FT_ERR_INVALID_STATE;
		}
		if (result == FT_ERR_SUCCESS)
			result = this->save_session_snapshot();
		if (result == FT_ERR_SUCCESS)
		{
			GameTransactionJournal::Record prepared = {};
			result = this->transaction_journal_.find(
				DRAW_NOTICE_TRANSACTION_SCOPE, notice.sequence, &prepared);
			if (result == FT_ERR_SUCCESS)
				result = game_session_apply_draw_notice_transaction(
					this->world_, prepared);
		}
	}
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_cards_.acknowledge_draw_notice(
			notice.sequence);
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result == FT_ERR_SUCCESS && instability_delta > 0)
	{
		participant_checkpointed = true;
		result = this->transaction_journal_.mark_committed(
			DRAW_NOTICE_TRANSACTION_SCOPE, notice.sequence);
		if (result == FT_ERR_SUCCESS)
			result = this->transaction_journal_.prune_terminal_scope(
				DRAW_NOTICE_TRANSACTION_SCOPE, notice.sequence);
		if (result == FT_ERR_SUCCESS)
			result = this->save_session_snapshot();
	}
	if (result != FT_ERR_SUCCESS)
	{
		if (participant_checkpointed)
			return (result);
		int32_t restore_result = FT_ERR_SUCCESS;
		if (!card_state_before.empty())
		{
			const int32_t destroy_result = this->regeneration_cards_.destroy();
			restore_result = destroy_result;
			if (destroy_result == FT_ERR_SUCCESS)
				restore_result = this->regeneration_cards_.restore_snapshot(
					card_state_before.data(), card_state_before.size());
		}
		if (instability_snapshot_taken)
		{
			const int32_t restore_instability_result =
				this->world_.deserialize_chunk_instability(
					instability_state_before.data(),
					instability_state_before.size());
			if (restore_result == FT_ERR_SUCCESS
				&& restore_instability_result != FT_ERR_SUCCESS)
				restore_result = restore_instability_result;
		}
		return (restore_result == FT_ERR_SUCCESS ? result : restore_result);
	}
	*notice_out = notice;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::query_pending_regeneration_host_intents(
	std::vector<card_game_host_intent_record> &records_out) const noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	if (!this->active_ || !this->regeneration_cards_.is_initialized())
		return (FT_ERR_INVALID_OPERATION);
	return (this->regeneration_cards_.copy_pending_intents(records_out));
}

int32_t GameSession::configure_regeneration_output_session(
	uint64_t session_id) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	/* Zero removes the optional host override; restored snapshots can then
	 * supply their persisted identity during the next start(). */
	this->configured_regeneration_output_session_id_ = session_id;
	this->regeneration_output_session_id_ = session_id;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::get_regeneration_output_session_id(
	uint64_t *session_id_out) const noexcept
{
	if (session_id_out == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	*session_id_out = this->regeneration_output_session_id_;
	if (this->regeneration_output_session_id_ == 0U)
		return (FT_ERR_NOT_FOUND);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::query_pending_regeneration_host_outputs(
	std::vector<RegenerationHostOutput> &outputs_out) const noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<card_game_host_intent_record> records;
	std::vector<RegenerationHostOutput> staged;
	int32_t result;

	if (this->regeneration_output_session_id_ == 0U)
		return (FT_ERR_INVALID_STATE);
	result = this->query_pending_regeneration_host_intents(records);
	if (result != FT_ERR_SUCCESS)
		return (result);
	try
	{
		staged.reserve(records.size());
		for (const card_game_host_intent_record &record : records)
		{
			RegenerationHostOutput output = {};
			std::memcpy(output.world_id, this->world_id_,
				sizeof(output.world_id));
			output.session_id = this->regeneration_output_session_id_;
			output.record = record;
			staged.push_back(output);
		}
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	outputs_out.swap(staged);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::acknowledge_regeneration_host_output(
	uint64_t session_id, uint64_t host_intent_sequence) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	ft_bool is_pending = FT_FALSE;
	card_game_host_intent_record pending = {};
	int32_t result;

	if (session_id == 0U || session_id != this->regeneration_output_session_id_)
		return (FT_ERR_INVALID_STATE);
	result = this->regeneration_cards_.is_host_intent_pending(
		host_intent_sequence, &is_pending);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (is_pending == FT_FALSE)
		return (FT_ERR_SUCCESS);
	result = this->regeneration_cards_.peek_pending_intent(&pending);
	if (result != FT_ERR_SUCCESS || pending.sequence != host_intent_sequence)
		return (result == FT_ERR_SUCCESS ? FT_ERR_INVALID_STATE : result);
	{
		GameTransactionJournal::Record transaction = {};
		result = this->transaction_journal_.find(
			game_session_regeneration_host_output_scope(session_id),
			host_intent_sequence, &transaction);
		if (result == FT_ERR_SUCCESS)
		{
			if (transaction.transaction_type
				!= REGENERATION_HOST_OUTPUT_TRANSACTION_TYPE
				|| transaction.state != GameTransactionJournal::COMMITTED
				|| !game_session_host_output_payload_matches(
					transaction.payload, session_id, pending,
					this->world_id_))
				return (FT_ERR_PERMISSION_DENIED);
			if (game_session_host_output_payload_version(
					transaction.payload) < 3U
				&& (this->legacy_host_output_world_authorizer_ == nullptr
					|| !this->legacy_host_output_world_authorizer_(
						this->world_id_, session_id,
						this->regeneration_host_output_user_data_)))
				return (FT_ERR_CONFIGURATION);
		}
		else if (result != FT_ERR_NOT_FOUND)
			return (result);
		else
			return (FT_ERR_PERMISSION_DENIED);
	}
	return (this->acknowledge_regeneration_host_intent_internal(
		host_intent_sequence));
}

int32_t GameSession::configure_regeneration_host_output_consumer(
	RegenerationHostOutputPrepare prepare,
	RegenerationHostOutputCommit commit,
	RegenerationHostOutputAbort abort, void *user_data,
	LegacyHostOutputWorldAuthorizer legacy_world_authorizer) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if ((prepare == nullptr || commit == nullptr || abort == nullptr)
		&& (prepare != nullptr || commit != nullptr || abort != nullptr))
		return (FT_ERR_INVALID_ARGUMENT);
	if (prepare == nullptr && user_data != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	if (prepare == nullptr && legacy_world_authorizer != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	this->regeneration_host_output_prepare_ = prepare;
	this->regeneration_host_output_commit_ = commit;
	this->regeneration_host_output_abort_ = abort;
	this->regeneration_host_output_user_data_ = user_data;
	this->legacy_host_output_world_authorizer_ = legacy_world_authorizer;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::process_regeneration_host_output_transaction(
	const RegenerationHostOutput &output) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<uint8_t> payload;
	std::vector<uint8_t> legacy_v2_payload;
	std::vector<uint8_t> legacy_payload;
	GameTransactionJournal::Record transaction = {};
	uint64_t journal_sequence = 0U;
	bool replayed = false;
	ft_bool is_pending = FT_FALSE;
	bool is_draw_notice = false;
	int32_t result;

	if (std::memcmp(output.world_id, this->world_id_,
			sizeof(output.world_id)) != 0
		|| output.session_id == 0U || output.session_id
		!= this->regeneration_output_session_id_
		|| output.record.sequence == 0U
		|| this->regeneration_host_output_prepare_ == nullptr
		|| this->regeneration_host_output_commit_ == nullptr
		|| this->regeneration_host_output_abort_ == nullptr)
		return (FT_ERR_INVALID_STATE);
	if (output.record.intent.field_count > FT_CARD_GAME_MAX_HOST_INTENT_FIELDS
		|| output.record.intent.type_id == 0U
		|| output.record.intent.type_id
		== RegenerationCardSession::POLICY_INTENT_TYPE_ID)
		return (FT_ERR_PERMISSION_DENIED);
	result = this->regeneration_cards_.is_draw_notice(output.record,
		&is_draw_notice);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (is_draw_notice)
		return (FT_ERR_PERMISSION_DENIED);
	try
	{
		payload.reserve(80U + static_cast<std::size_t>(
			output.record.intent.field_count) * 16U);
		payload.push_back('R');
		payload.push_back('H');
		payload.push_back('O');
		payload.push_back('3');
		game_session_append_u32(payload, 3U);
		game_session_append_u64(payload, output.session_id);
		game_session_append_u64(payload, output.record.sequence);
		game_session_append_u64(payload,
			output.record.action_request_id);
		payload.insert(payload.end(), output.world_id,
			output.world_id + sizeof(output.world_id));
		game_session_append_u32(payload, output.record.intent.type_id);
		game_session_append_u32(payload, output.record.intent.version);
		game_session_append_u32(payload, output.record.intent.field_count);
		game_session_append_u32(payload, 0U);
		for (uint32_t index = 0U;
			index < output.record.intent.field_count; ++index)
		{
			payload.push_back(static_cast<uint8_t>(
				output.record.intent.fields[index].type));
			payload.push_back(0U);
			payload.push_back(0U);
			payload.push_back(0U);
			game_session_append_u32(payload, 0U);
			game_session_append_u64(payload,
				output.record.intent.fields[index].value);
		}
		legacy_v2_payload.reserve(48U + static_cast<std::size_t>(
			output.record.intent.field_count) * 16U);
		legacy_v2_payload.push_back('R');
		legacy_v2_payload.push_back('H');
		legacy_v2_payload.push_back('O');
		legacy_v2_payload.push_back('2');
		game_session_append_u32(legacy_v2_payload, 2U);
		game_session_append_u64(legacy_v2_payload, output.session_id);
		game_session_append_u64(legacy_v2_payload, output.record.sequence);
		game_session_append_u64(legacy_v2_payload,
			output.record.action_request_id);
		game_session_append_u32(legacy_v2_payload,
			output.record.intent.type_id);
		game_session_append_u32(legacy_v2_payload,
			output.record.intent.version);
		game_session_append_u32(legacy_v2_payload,
			output.record.intent.field_count);
		game_session_append_u32(legacy_v2_payload, 0U);
		for (uint32_t index = 0U;
			index < output.record.intent.field_count; ++index)
		{
			legacy_v2_payload.push_back(static_cast<uint8_t>(
				output.record.intent.fields[index].type));
			legacy_v2_payload.push_back(0U);
			legacy_v2_payload.push_back(0U);
			legacy_v2_payload.push_back(0U);
			game_session_append_u32(legacy_v2_payload, 0U);
			game_session_append_u64(legacy_v2_payload,
				output.record.intent.fields[index].value);
		}
		legacy_payload.reserve(40U + static_cast<std::size_t>(
			output.record.intent.field_count) * 16U);
		legacy_payload.push_back('R');
		legacy_payload.push_back('H');
		legacy_payload.push_back('O');
		legacy_payload.push_back('1');
		game_session_append_u32(legacy_payload, 1U);
		game_session_append_u64(legacy_payload, output.session_id);
		game_session_append_u64(legacy_payload, output.record.sequence);
		game_session_append_u32(legacy_payload,
			output.record.intent.type_id);
		game_session_append_u32(legacy_payload,
			output.record.intent.version);
		game_session_append_u32(legacy_payload,
			output.record.intent.field_count);
		game_session_append_u32(legacy_payload, 0U);
		for (uint32_t index = 0U;
			index < output.record.intent.field_count; ++index)
		{
			legacy_payload.push_back(static_cast<uint8_t>(
				output.record.intent.fields[index].type));
			legacy_payload.push_back(0U);
			legacy_payload.push_back(0U);
			legacy_payload.push_back(0U);
			game_session_append_u32(legacy_payload, 0U);
			game_session_append_u64(legacy_payload,
				output.record.intent.fields[index].value);
		}
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	const uint64_t transaction_scope =
		game_session_regeneration_host_output_scope(output.session_id);
	result = this->transaction_journal_.find(transaction_scope,
		output.record.sequence, &transaction);
	if (result == FT_ERR_NOT_FOUND)
		result = this->transaction_journal_.prepare(transaction_scope,
			output.record.sequence, REGENERATION_HOST_OUTPUT_TRANSACTION_TYPE,
			payload.data(), static_cast<uint32_t>(payload.size()),
			&journal_sequence, &replayed);
	else if (result == FT_ERR_SUCCESS
		&& (transaction.transaction_type
			!= REGENERATION_HOST_OUTPUT_TRANSACTION_TYPE
			|| (transaction.payload != payload
				&& transaction.payload != legacy_v2_payload
				&& transaction.payload != legacy_payload)))
		result = FT_ERR_INVALID_STATE;
	if (result == FT_ERR_SUCCESS)
		result = this->transaction_journal_.find(transaction_scope,
			output.record.sequence, &transaction);
	if (result == FT_ERR_SUCCESS
		&& (transaction.transaction_type
			!= REGENERATION_HOST_OUTPUT_TRANSACTION_TYPE
			|| (transaction.payload != payload
				&& transaction.payload != legacy_v2_payload
				&& transaction.payload != legacy_payload)
			|| (transaction.state != GameTransactionJournal::PREPARED
				&& transaction.state != GameTransactionJournal::COMMITTED)))
		result = FT_ERR_INVALID_STATE;
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (game_session_host_output_payload_version(transaction.payload) < 3U
		&& (this->legacy_host_output_world_authorizer_ == nullptr
			|| !this->legacy_host_output_world_authorizer_(this->world_id_,
				output.session_id,
				this->regeneration_host_output_user_data_)))
		return (FT_ERR_CONFIGURATION);
	result = this->save_session_snapshot();
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (transaction.state == GameTransactionJournal::COMMITTED)
	{
		result = this->regeneration_cards_.is_host_intent_pending(
			output.record.sequence, &is_pending);
		if (result == FT_ERR_SUCCESS && is_pending != FT_FALSE)
			result = this->acknowledge_regeneration_host_output(
				output.session_id, output.record.sequence);
		if (result == FT_ERR_SUCCESS)
			result = this->transaction_journal_.prune_terminal_scope(
				transaction_scope, output.record.sequence);
		if (result == FT_ERR_SUCCESS)
			result = this->save_session_snapshot();
		return (result);
	}
	result = this->regeneration_host_output_prepare_(output,
		this->regeneration_host_output_user_data_);
	if (result != FT_ERR_SUCCESS)
	{
		const int32_t abort_result =
			this->regeneration_host_output_abort_(output,
			this->regeneration_host_output_user_data_);
		if (abort_result != FT_ERR_SUCCESS)
			return (abort_result);
		/* Authorization and payload/configuration failures cannot heal through
		 * automatic retries. Persist them as terminal until the host explicitly
		 * requests a retry after repairing the external consumer. */
		if (result == FT_ERR_PERMISSION_DENIED
			|| result == FT_ERR_INVALID_ARGUMENT
			|| result == FT_ERR_CONFIGURATION)
		{
			const int32_t abort_record_result =
				this->transaction_journal_.mark_aborted(transaction_scope,
					output.record.sequence);
			if (abort_record_result != FT_ERR_SUCCESS)
				return (abort_record_result);
			const int32_t checkpoint_result = this->save_session_snapshot();
			if (checkpoint_result != FT_ERR_SUCCESS)
				return (checkpoint_result);
		}
		return (result);
	}
	result = this->regeneration_host_output_commit_(output,
		this->regeneration_host_output_user_data_);
	if (result != FT_ERR_SUCCESS)
	{
		/* A permanent commit rejection is terminal only after the consumer has
		 * released its prepared reservation and that decision is checkpointed. */
		if (result == FT_ERR_PERMISSION_DENIED
			|| result == FT_ERR_INVALID_ARGUMENT
			|| result == FT_ERR_CONFIGURATION)
		{
			const int32_t abort_result =
				this->regeneration_host_output_abort_(output,
				this->regeneration_host_output_user_data_);
			if (abort_result != FT_ERR_SUCCESS)
				return (abort_result);
			const int32_t abort_record_result =
				this->transaction_journal_.mark_aborted(transaction_scope,
					output.record.sequence);
			if (abort_record_result != FT_ERR_SUCCESS)
				return (abort_record_result);
			const int32_t checkpoint_result = this->save_session_snapshot();
			if (checkpoint_result != FT_ERR_SUCCESS)
				return (checkpoint_result);
		}
		return (result);
	}
	result = this->transaction_journal_.mark_committed(transaction_scope,
		output.record.sequence);
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_cards_.is_host_intent_pending(
			output.record.sequence, &is_pending);
	if (result == FT_ERR_SUCCESS && is_pending != FT_FALSE)
		result = this->acknowledge_regeneration_host_output(output.session_id,
			output.record.sequence);
	if (result == FT_ERR_SUCCESS)
		result = this->transaction_journal_.prune_terminal_scope(
			transaction_scope, output.record.sequence);
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	return (result);
}

int32_t GameSession::deliver_next_regeneration_host_output() noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<RegenerationHostOutput> outputs;
	int32_t result = this->recover_regeneration_host_outputs();
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = this->query_pending_regeneration_host_outputs(outputs);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (outputs.empty())
		return (FT_ERR_NOT_FOUND);
	return (this->process_regeneration_host_output_transaction(outputs[0]));
}

int32_t GameSession::recover_regeneration_host_outputs() noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	int32_t result;
	if (this->regeneration_host_output_prepare_ == nullptr
		|| this->regeneration_host_output_commit_ == nullptr
		|| this->regeneration_host_output_abort_ == nullptr
		|| this->regeneration_output_session_id_ == 0U)
		return (FT_ERR_INVALID_STATE);
	while (true)
	{
		std::vector<RegenerationHostOutput> outputs;
		result = this->query_pending_regeneration_host_outputs(outputs);
		if (result != FT_ERR_SUCCESS || outputs.empty())
			return (result);
		const RegenerationHostOutput &output = outputs[0];
		GameTransactionJournal::Record record = {};
		result = this->transaction_journal_.find(
			game_session_regeneration_host_output_scope(output.session_id),
			output.record.sequence, &record);
		if (result == FT_ERR_NOT_FOUND)
			return (FT_ERR_SUCCESS);
		if (result != FT_ERR_SUCCESS
			|| record.transaction_type
				!= REGENERATION_HOST_OUTPUT_TRANSACTION_TYPE)
			return (FT_ERR_INVALID_STATE);
		/* Keep the session available for an explicit operator retry while
		 * preserving ordered delivery behind the failed output. */
		if (record.state == GameTransactionJournal::ABORTED)
			return (FT_ERR_SUCCESS);
		if (record.state != GameTransactionJournal::PREPARED
			&& record.state != GameTransactionJournal::COMMITTED)
			return (FT_ERR_INVALID_STATE);
		result = this->process_regeneration_host_output_transaction(output);
		if (result != FT_ERR_SUCCESS)
			return (result);
	}
}

int32_t GameSession::retry_regeneration_host_output(uint64_t session_id,
	uint64_t host_intent_sequence) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<RegenerationHostOutput> outputs;
	GameTransactionJournal::Record transaction = {};
	const uint64_t scope =
		game_session_regeneration_host_output_scope(session_id);
	int32_t result;
	if (!this->active_ || session_id == 0U
		|| session_id != this->regeneration_output_session_id_
		|| host_intent_sequence == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	result = this->query_pending_regeneration_host_outputs(outputs);
	if (result != FT_ERR_SUCCESS)
		return (result);
	const auto output = std::find_if(outputs.begin(), outputs.end(),
		[host_intent_sequence](const RegenerationHostOutput &candidate)
		{
			return (candidate.record.sequence == host_intent_sequence);
		});
	if (output == outputs.end())
		return (FT_ERR_NOT_FOUND);
	if (outputs.empty() || outputs[0].record.sequence != host_intent_sequence)
		return (FT_ERR_INVALID_OPERATION);
	result = this->transaction_journal_.find(scope, host_intent_sequence,
		&transaction);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (transaction.transaction_type
		!= REGENERATION_HOST_OUTPUT_TRANSACTION_TYPE
		|| transaction.state != GameTransactionJournal::ABORTED)
		return (FT_ERR_INVALID_OPERATION);
	result = this->transaction_journal_.retry_aborted(scope,
		host_intent_sequence);
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result != FT_ERR_SUCCESS)
		return (result);
	return (this->process_regeneration_host_output_transaction(*output));
}

int32_t GameSession::acknowledge_regeneration_host_intent_internal(
	uint64_t host_intent_sequence) noexcept
{
	std::vector<uint8_t> card_state_before;
	card_game_host_intent_record pending = {};
	bool is_draw_notice = false;
	bool acknowledged = false;
	int32_t result;

	if (!this->active_ || host_intent_sequence == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	result = this->regeneration_cards_.peek_pending_intent(&pending);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (pending.sequence != host_intent_sequence)
		return (FT_ERR_INVALID_STATE);
	if (pending.intent.type_id == RegenerationCardSession::POLICY_INTENT_TYPE_ID)
		return (FT_ERR_PERMISSION_DENIED);
	result = this->regeneration_cards_.is_draw_notice(pending, &is_draw_notice);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (is_draw_notice)
		return (FT_ERR_PERMISSION_DENIED);
	result = this->regeneration_cards_.serialize_snapshot(card_state_before);
	if (result == FT_ERR_SUCCESS)
	{
		result = this->regeneration_cards_.acknowledge_intent(
			host_intent_sequence);
		acknowledged = result == FT_ERR_SUCCESS;
	}
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result != FT_ERR_SUCCESS && acknowledged)
	{
		const int32_t restore_result = this->regeneration_cards_.restore_snapshot(
			card_state_before.data(), card_state_before.size(),
			this->regeneration_script_catalog_.empty() ? nullptr
				: this->regeneration_script_catalog_.data(),
			static_cast<uint32_t>(this->regeneration_script_catalog_.size()),
			this->trusted_script_manifest_hash_,
			this->regeneration_world_rules_policy_.generation_manifest_hash);
		if (restore_result != FT_ERR_SUCCESS)
			return (restore_result);
	}
	return (result);
}

int32_t GameSession::begin_card_regeneration_revision() noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	int32_t result;

	if (!this->active_ || !this->regeneration_world_rules_.is_initialized()
		|| !this->world_loom_start_committed_
		|| !this->world_.world_revision().pending)
		return (FT_ERR_INVALID_OPERATION);
	result = this->world_.begin_world_revision(
		this->world_.voxel_generation_settings(),
		this->regeneration_world_rules_, World::REGEN_FULL);
	if (result == FT_ERR_SUCCESS)
		this->world_loom_start_committed_ = false;
	return (result);
}

int32_t GameSession::resolve_expired_regeneration_choices(
	uint64_t request_id, uint32_t *resolved_count_out) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	uint64_t authoritative_epoch = 0U;
	int32_t result;

	if (request_id == UINT64_MAX)
		return (FT_ERR_PERMISSION_DENIED);
	if (this->revision_clock_provider_ == nullptr)
		return (FT_ERR_INVALID_STATE);
	result = this->revision_clock_provider_(&authoritative_epoch,
		this->revision_clock_provider_user_data_);
	if (result != FT_ERR_SUCCESS || authoritative_epoch == 0U)
		return (result == FT_ERR_SUCCESS ? FT_ERR_INVALID_STATE : result);
	return (this->resolve_expired_regeneration_choices_internal(request_id,
		authoritative_epoch, resolved_count_out));
}

int32_t GameSession::resolve_expired_regeneration_choices(
	uint64_t authenticated_actor_id, uint64_t request_id,
	uint32_t *resolved_count_out) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<uint8_t> previous_card_state;
	std::vector<card_game_pending_choice_view> pending_choices;
	uint64_t authoritative_epoch = 0U;
	bool has_expired_choice = false;
	bool cached_expiry = false;
	uint32_t cached_resolved_count = 0U;
	if (authenticated_actor_id == 0U || request_id == UINT64_MAX
		|| resolved_count_out == nullptr
		|| this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	*resolved_count_out = 0U;
	if (this->revision_clock_provider_ == nullptr)
		return (FT_ERR_INVALID_STATE);
	int32_t result = this->revision_clock_provider_(&authoritative_epoch,
		this->revision_clock_provider_user_data_);
	if (result != FT_ERR_SUCCESS || authoritative_epoch == 0U)
		return (result == FT_ERR_SUCCESS ? FT_ERR_INVALID_STATE : result);
	result = this->regeneration_cards_.query_expiry_result(request_id,
		&cached_expiry, &cached_resolved_count);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (cached_expiry)
	{
		if (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_))
			return (FT_ERR_PERMISSION_DENIED);
		*resolved_count_out = cached_resolved_count;
		return (FT_ERR_SUCCESS);
	}
	result = this->regeneration_cards_.engine_.query_pending_choices(
		RegenerationCardSession::PLAYER_ID, pending_choices);
	if (result != FT_ERR_SUCCESS)
		return (result);
	for (const card_game_pending_choice_view &choice : pending_choices)
		if (authoritative_epoch >= choice.deadline_epoch)
			has_expired_choice = true;
	if (!has_expired_choice)
		return (FT_ERR_INVALID_OPERATION);
	result = this->regeneration_cards_.serialize_snapshot(previous_card_state);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = this->resolve_expired_regeneration_choices_internal(request_id,
		authoritative_epoch, resolved_count_out);
	if (result == FT_ERR_SUCCESS
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
	{
		result = this->regeneration_cards_.restore_snapshot(
			previous_card_state.data(), previous_card_state.size());
		if (result == FT_ERR_SUCCESS)
			result = this->save_session_snapshot();
		if (result == FT_ERR_SUCCESS)
			result = FT_ERR_PERMISSION_DENIED;
		*resolved_count_out = 0U;
	}
	return (result);
}

int32_t GameSession::choose_regeneration_card_option(
	uint64_t authenticated_actor_id, uint64_t request_id,
	uint32_t choice_id, uint32_t option_id,
	RegenerationCardActionResult *result_out) noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<uint8_t> previous_state;
	RegenerationCardActionResult staged_result = {};
	uint64_t authoritative_epoch = 0U;
	int32_t result;
	if (authenticated_actor_id == 0U || request_id == 0U || choice_id == 0U
		|| option_id == 0U || result_out == nullptr
		|| this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	*result_out = {};
	if (!this->active_ || !this->world_loom_start_committed_
		|| !this->world_.world_revision().pending
		|| !this->regeneration_cards_.is_initialized()
		|| this->revision_clock_provider_ == nullptr)
		return (FT_ERR_INVALID_OPERATION);
	result = this->revision_clock_provider_(&authoritative_epoch,
		this->revision_clock_provider_user_data_);
	if (result != FT_ERR_SUCCESS || authoritative_epoch == 0U)
		return (result == FT_ERR_SUCCESS ? FT_ERR_INVALID_STATE : result);
	result = this->regeneration_cards_.serialize_snapshot(previous_state);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = this->regeneration_cards_.choose_pending_option(
		authenticated_actor_id, request_id, choice_id, option_id,
		authoritative_epoch, &staged_result);
	if (result == FT_ERR_SUCCESS
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
		result = FT_ERR_PERMISSION_DENIED;
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result != FT_ERR_SUCCESS)
	{
		if (this->regeneration_cards_.restore_snapshot(previous_state.data(),
				previous_state.size()) != FT_ERR_SUCCESS)
			return (FT_ERR_INVALID_STATE);
		return (result);
	}
	*result_out = staged_result;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::resolve_expired_regeneration_choices_internal(
	uint64_t request_id, uint64_t authoritative_epoch,
	uint32_t *resolved_count_out) noexcept
{
	std::vector<uint8_t> previous_card_state;
	uint32_t resolved_count = 0U;
	int32_t result;

	if (!this->active_ || !this->regeneration_cards_.is_initialized()
		|| !this->world_loom_start_committed_
		|| !this->world_.world_revision().pending)
		return (FT_ERR_INVALID_OPERATION);
	if (request_id == 0U || resolved_count_out == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	*resolved_count_out = 0U;
	result = this->regeneration_cards_.serialize_snapshot(previous_card_state);
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_cards_.resolve_expired_choices(
			request_id, authoritative_epoch, &resolved_count);
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result != FT_ERR_SUCCESS && !previous_card_state.empty())
	{
		const int32_t rollback_result =
			this->regeneration_cards_.restore_snapshot(
			previous_card_state.data(), previous_card_state.size());
		return (rollback_result == FT_ERR_SUCCESS
			? result : FT_ERR_INVALID_STATE);
	}
	*resolved_count_out = resolved_count;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::process_due_regeneration_choice_expiry() noexcept
{
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	std::vector<card_game_pending_choice_view> pending_choices;
	uint64_t authoritative_epoch = 0U;
	uint64_t session_id = 0U;
	uint64_t earliest_deadline = UINT64_MAX;
	uint32_t earliest_choice_id = 0U;
	uint32_t resolved_count = 0U;
	int32_t result;

	if (!this->active_ || !this->world_loom_start_committed_
		|| !this->world_.world_revision().pending
		|| !this->regeneration_cards_.is_initialized())
		return (FT_ERR_SUCCESS);
	result = this->regeneration_cards_.engine_.query_pending_choices(
		RegenerationCardSession::PLAYER_ID, pending_choices);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (pending_choices.empty())
		return (FT_ERR_SUCCESS);
	if (this->revision_clock_provider_ == nullptr)
		return (FT_ERR_INVALID_STATE);
	result = this->revision_clock_provider_(&authoritative_epoch,
		this->revision_clock_provider_user_data_);
	if (result != FT_ERR_SUCCESS || authoritative_epoch == 0U)
		return (result == FT_ERR_SUCCESS ? FT_ERR_INVALID_STATE : result);
	for (const card_game_pending_choice_view &choice : pending_choices)
	{
		if (choice.deadline_epoch <= authoritative_epoch
			&& (choice.deadline_epoch < earliest_deadline
				|| (choice.deadline_epoch == earliest_deadline
					&& (earliest_choice_id == 0U
						|| choice.choice_id < earliest_choice_id))))
		{
			earliest_deadline = choice.deadline_epoch;
			earliest_choice_id = choice.choice_id;
		}
	}
	if (earliest_choice_id == 0U)
		return (FT_ERR_SUCCESS);
	session_id = this->regeneration_cards_.action_session_id_;
	if (session_id == 0U)
		return (FT_ERR_INVALID_STATE);
	/* Domain-separated and derived from persisted deadline identity so restart
	 * retries reuse the same request. Deterministic probing avoids a collision
	 * with a client-chosen action ID without making the retry ID ephemeral. */
	for (uint64_t probe = 0U; probe < 64U; ++probe)
	{
		uint64_t request_id = UINT64_C(14695981039346656037);
		game_session_hash_u64(&request_id, UINT64_C(0x43484F4943454558));
		game_session_hash_u64(&request_id, session_id);
		game_session_hash_u64(&request_id, earliest_deadline);
		game_session_hash_u64(&request_id, earliest_choice_id);
		game_session_hash_u64(&request_id, probe);
		if (request_id == 0U || request_id == UINT64_MAX)
			continue ;
		result = this->resolve_expired_regeneration_choices_internal(request_id,
			authoritative_epoch, &resolved_count);
		if (result != FT_ERR_ALREADY_EXISTS)
			return (result);
	}
	return (FT_ERR_FULL);
}

int32_t GameSession::query_inventory_view(uint64_t authenticated_actor_id,
	MinecraftInventoryView &view_out) const noexcept
{
	MinecraftInventoryView staged_view = {};
	int32_t result;

	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (authenticated_actor_id == 0U
		|| this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	result = this->player_character_.get_inventory().get_snapshot(
		staged_view.inventory);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = game_session_snapshot_equipment(this->player_character_,
		staged_view.equipment);
	if (result != FT_ERR_SUCCESS)
		return (result);
	staged_view.character_state_revision =
		game_session_equipment_revision(staged_view.equipment);
	view_out.inventory = std::move(staged_view.inventory);
	view_out.equipment.swap(staged_view.equipment);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::query_hand_recipe(uint32_t recipe_id,
	game_crafting_query_result *result,
	ft_vector<game_crafting_missing_ingredient> *missing_groups) const noexcept
{
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	return (this->recipe_catalog_.query_hand_recipe(
		this->player_character_.get_inventory(), recipe_id, result,
		missing_groups));
}

int32_t GameSession::query_station_recipe(uint32_t recipe_id,
	uint32_t station_id, int32_t station_x, int32_t station_y,
	int32_t station_z, uint64_t expected_station_revision,
	game_crafting_query_result *result,
	ft_vector<game_crafting_missing_ingredient> *missing_groups) const noexcept
{
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (result == nullptr || missing_groups == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	if (station_id <= static_cast<uint32_t>(
			MinecraftRecipeCatalog::HAND_STATION_ID)
		|| station_id > static_cast<uint32_t>(
			MinecraftRecipeCatalog::FURNACE_STATION_ID))
		return (FT_ERR_INVALID_ARGUMENT);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (expected_station_revision == 0U
		|| this->processing_station_authorizer_ == nullptr
		|| !this->processing_station_authorizer_(station_id, station_x,
			station_y, station_z, expected_station_revision,
			this->camera_.x, this->camera_.y, this->camera_.z,
			this->processing_station_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	int32_t query_result = this->recipe_catalog_.query_recipe_at_station(
		this->player_character_.get_inventory(), recipe_id,
		static_cast<MinecraftRecipeCatalog::StationId>(station_id), result,
		missing_groups);
	if (query_result != FT_ERR_SUCCESS)
		return (query_result);
	if (!this->processing_station_authorizer_(station_id, station_x,
		station_y, station_z, expected_station_revision,
		this->camera_.x, this->camera_.y, this->camera_.z,
		this->processing_station_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::query_station_recipes(uint32_t station_id,
	int32_t station_x, int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision,
	std::vector<MinecraftRecipeQueryEntry> &entries_out,
	std::vector<MinecraftRecipeMissingGroup> &missing_out) const noexcept
{
	return (this->query_station_recipes(station_id, station_x, station_y,
		station_z, expected_station_revision, 1, entries_out, missing_out));
}

int32_t GameSession::query_station_recipes(uint32_t station_id,
	int32_t station_x, int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision, int32_t batch_count,
	std::vector<MinecraftRecipeQueryEntry> &entries_out,
	std::vector<MinecraftRecipeMissingGroup> &missing_out) const noexcept
{
	return (this->query_station_recipes_internal(0U, station_id, station_x,
		station_y, station_z, expected_station_revision, batch_count,
		entries_out, missing_out));
}

int32_t GameSession::query_station_recipes_internal(
	uint64_t authenticated_actor_id, uint32_t station_id,
	int32_t station_x, int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision, int32_t batch_count,
	std::vector<MinecraftRecipeQueryEntry> &entries_out,
	std::vector<MinecraftRecipeMissingGroup> &missing_out) const noexcept
{
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (batch_count <= 0 || station_id > static_cast<uint32_t>(
			MinecraftRecipeCatalog::FURNACE_STATION_ID))
		return (FT_ERR_INVALID_ARGUMENT);
	const bool hand_station = station_id == static_cast<uint32_t>(
		MinecraftRecipeCatalog::HAND_STATION_ID);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (authenticated_actor_id != 0U
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	if (hand_station && (station_x != 0 || station_y != 0 || station_z != 0
		|| expected_station_revision != 0U))
		return (FT_ERR_PERMISSION_DENIED);
	if (!hand_station && expected_station_revision == 0U)
		return (FT_ERR_PERMISSION_DENIED);
	if (!hand_station && authenticated_actor_id != 0U
		&& (this->actor_processing_station_authorizer_ == nullptr
			|| !this->actor_processing_station_authorizer_(
				authenticated_actor_id, station_id, station_x, station_y,
				station_z, expected_station_revision,
				this->actor_processing_station_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	if (!hand_station && authenticated_actor_id == 0U
		&& (this->processing_station_authorizer_ == nullptr
			|| !this->processing_station_authorizer_(station_id, station_x,
				station_y, station_z, expected_station_revision,
				this->camera_.x, this->camera_.y, this->camera_.z,
				this->processing_station_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	std::vector<game_inventory_item_snapshot> equipment_snapshot;
	std::vector<MinecraftRecipeQueryEntry> staged_entries;
	std::vector<MinecraftRecipeMissingGroup> staged_missing;
	int32_t result = this->recipe_catalog_.query_recipes(
		this->player_character_.get_inventory(), 0U,
		static_cast<MinecraftRecipeCatalog::StationId>(station_id),
		batch_count, staged_entries, staged_missing);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = game_session_snapshot_equipment(this->player_character_,
		equipment_snapshot);
	if (result != FT_ERR_SUCCESS)
		return (result);
	const uint64_t character_state_revision =
		game_session_equipment_revision(equipment_snapshot);
	if (authenticated_actor_id != 0U
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	if (!hand_station && authenticated_actor_id != 0U
		&& (this->actor_processing_station_authorizer_ == nullptr
			|| !this->actor_processing_station_authorizer_(
				authenticated_actor_id, station_id, station_x, station_y,
				station_z, expected_station_revision,
				this->actor_processing_station_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	if (!hand_station && authenticated_actor_id == 0U
		&& (this->processing_station_authorizer_ == nullptr
			|| !this->processing_station_authorizer_(station_id, station_x,
				station_y, station_z, expected_station_revision,
				this->camera_.x, this->camera_.y, this->camera_.z,
				this->processing_station_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	for (MinecraftRecipeQueryEntry &entry : staged_entries)
	{
		entry.station_id = station_id;
		entry.station_x = station_x;
		entry.station_y = station_y;
		entry.station_z = station_z;
		entry.station_revision = expected_station_revision;
		entry.character_state_revision = character_state_revision;
	}
	entries_out.swap(staged_entries);
	missing_out.swap(staged_missing);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::query_station_recipes(uint64_t authenticated_actor_id,
	uint32_t station_id, int32_t station_x, int32_t station_y,
	int32_t station_z, uint64_t expected_station_revision,
	std::vector<MinecraftRecipeQueryEntry> &entries_out,
	std::vector<MinecraftRecipeMissingGroup> &missing_out) const noexcept
{
	return (this->query_station_recipes(authenticated_actor_id, station_id,
		station_x, station_y, station_z, expected_station_revision, 1,
		entries_out, missing_out));
}

int32_t GameSession::query_station_recipes(uint64_t authenticated_actor_id,
	uint32_t station_id, int32_t station_x, int32_t station_y,
	int32_t station_z, uint64_t expected_station_revision,
	int32_t batch_count,
	std::vector<MinecraftRecipeQueryEntry> &entries_out,
	std::vector<MinecraftRecipeMissingGroup> &missing_out) const noexcept
{
	if (authenticated_actor_id == 0U)
		return (FT_ERR_PERMISSION_DENIED);
	return (this->query_station_recipes_internal(authenticated_actor_id,
		station_id, station_x, station_y, station_z,
		expected_station_revision, batch_count, entries_out, missing_out));
}

int32_t GameSession::query_recipe_snapshot(uint32_t recipe_id,
	uint32_t station_id, int32_t station_x, int32_t station_y,
	int32_t station_z, uint64_t expected_station_revision,
	int32_t batch_count, MinecraftRecipeQueryEntry *entry_out,
	std::vector<MinecraftRecipeMissingGroup> &missing_out) const noexcept
{
	return (this->query_recipe_snapshot_internal(0U, recipe_id, station_id,
		station_x, station_y, station_z, expected_station_revision,
		batch_count, entry_out, missing_out));
}

int32_t GameSession::query_recipe_snapshot_internal(
	uint64_t authenticated_actor_id, uint32_t recipe_id,
	uint32_t station_id, int32_t station_x, int32_t station_y,
	int32_t station_z, uint64_t expected_station_revision,
	int32_t batch_count, MinecraftRecipeQueryEntry *entry_out,
	std::vector<MinecraftRecipeMissingGroup> &missing_out) const noexcept
{
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (recipe_id == 0U || batch_count <= 0 || entry_out == nullptr
		|| station_id > static_cast<uint32_t>(
			MinecraftRecipeCatalog::FURNACE_STATION_ID))
		return (FT_ERR_INVALID_ARGUMENT);
	const bool hand_station = station_id == static_cast<uint32_t>(
		MinecraftRecipeCatalog::HAND_STATION_ID);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (authenticated_actor_id != 0U
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	if (hand_station && (station_x != 0 || station_y != 0 || station_z != 0
		|| expected_station_revision != 0U))
		return (FT_ERR_PERMISSION_DENIED);
	if (!hand_station && expected_station_revision == 0U)
		return (FT_ERR_PERMISSION_DENIED);
	if (!hand_station && authenticated_actor_id != 0U
		&& (this->actor_processing_station_authorizer_ == nullptr
			|| !this->actor_processing_station_authorizer_(
				authenticated_actor_id, station_id, station_x, station_y,
				station_z, expected_station_revision,
				this->actor_processing_station_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	if (!hand_station && authenticated_actor_id == 0U
		&& (this->processing_station_authorizer_ == nullptr
			|| !this->processing_station_authorizer_(station_id, station_x,
				station_y, station_z, expected_station_revision,
				this->camera_.x, this->camera_.y, this->camera_.z,
				this->processing_station_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	std::vector<game_inventory_item_snapshot> equipment_snapshot;
	std::vector<MinecraftRecipeQueryEntry> staged_entries;
	std::vector<MinecraftRecipeMissingGroup> staged_missing;
	int32_t result = this->recipe_catalog_.query_recipes(
		this->player_character_.get_inventory(), recipe_id,
		static_cast<MinecraftRecipeCatalog::StationId>(station_id),
		batch_count, staged_entries, staged_missing);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (staged_entries.size() != 1U)
		return (FT_ERR_INVALID_STATE);
	result = game_session_snapshot_equipment(this->player_character_,
		equipment_snapshot);
	if (result != FT_ERR_SUCCESS)
		return (result);
	const uint64_t character_state_revision =
		game_session_equipment_revision(equipment_snapshot);
	if (authenticated_actor_id != 0U
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	if (!hand_station && authenticated_actor_id != 0U
		&& (this->actor_processing_station_authorizer_ == nullptr
			|| !this->actor_processing_station_authorizer_(
				authenticated_actor_id, station_id, station_x, station_y,
				station_z, expected_station_revision,
				this->actor_processing_station_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	if (!hand_station && authenticated_actor_id == 0U
		&& (this->processing_station_authorizer_ == nullptr
			|| !this->processing_station_authorizer_(station_id, station_x,
				station_y, station_z, expected_station_revision,
				this->camera_.x, this->camera_.y, this->camera_.z,
				this->processing_station_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	MinecraftRecipeQueryEntry staged_entry = staged_entries[0];
	staged_entry.station_id = station_id;
	staged_entry.station_x = station_x;
	staged_entry.station_y = station_y;
	staged_entry.station_z = station_z;
	staged_entry.station_revision = expected_station_revision;
	staged_entry.character_state_revision = character_state_revision;
	*entry_out = staged_entry;
	missing_out.swap(staged_missing);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::query_recipe_snapshot(uint64_t authenticated_actor_id,
	uint32_t recipe_id, uint32_t station_id, int32_t station_x,
	int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision, int32_t batch_count,
	MinecraftRecipeQueryEntry *entry_out,
	std::vector<MinecraftRecipeMissingGroup> &missing_out) const noexcept
{
	if (authenticated_actor_id == 0U)
		return (FT_ERR_PERMISSION_DENIED);
	return (this->query_recipe_snapshot_internal(authenticated_actor_id,
		recipe_id, station_id, station_x, station_y, station_z,
		expected_station_revision, batch_count, entry_out, missing_out));
}

int32_t GameSession::query_station_recipe_snapshot(
	uint64_t authenticated_actor_id, uint32_t station_id, int32_t station_x,
	int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision, int32_t batch_count,
	MinecraftStationRecipeSnapshot *snapshot_out) const noexcept
{
	MinecraftStationRecipeSnapshot staged = {};
	game_inventory_snapshot inventory_after = {};
	card_game_snapshot session_before = {};
	card_game_snapshot session_after = {};
	std::vector<game_inventory_item_snapshot> equipment_after;
	uint64_t catalog_revision_before = 0U;
	uint64_t catalog_revision_after = 0U;
	uint64_t recipe_book_revision_before = 0U;
	uint64_t recipe_book_revision_after = 0U;
	uint64_t session_id_before = 0U;
	uint64_t session_id_after = 0U;
	int32_t result;

	if (snapshot_out == nullptr || authenticated_actor_id == 0U
		|| batch_count <= 0)
		return (FT_ERR_INVALID_ARGUMENT);
	std::lock_guard<std::recursive_mutex> session_lock(
		this->item_instance_transaction_mutex_);
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	result = this->player_character_.get_inventory().get_snapshot(
		staged.inventory);
	if (result == FT_ERR_SUCCESS)
		result = this->recipe_catalog_.get_catalog_revision(
			&catalog_revision_before);
	if (result == FT_ERR_SUCCESS)
		result = this->recipe_catalog_.recipe_book().get_revision(
			&recipe_book_revision_before);
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_cards_.engine_.get_snapshot(
			&session_before);
	if (result == FT_ERR_SUCCESS)
		session_id_before = this->regeneration_cards_.action_session_id_;
	if (result == FT_ERR_SUCCESS)
		result = this->query_station_recipes_internal(authenticated_actor_id,
			station_id, station_x, station_y, station_z,
			expected_station_revision, batch_count, staged.entries,
			staged.missing);
	if (result == FT_ERR_SUCCESS)
		result = this->player_character_.get_inventory().get_snapshot(
			inventory_after);
	if (result == FT_ERR_SUCCESS)
		result = this->recipe_catalog_.get_catalog_revision(
			&catalog_revision_after);
	if (result == FT_ERR_SUCCESS)
		result = this->recipe_catalog_.recipe_book().get_revision(
			&recipe_book_revision_after);
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_cards_.engine_.get_snapshot(&session_after);
	if (result == FT_ERR_SUCCESS)
		session_id_after = this->regeneration_cards_.action_session_id_;
	if (result == FT_ERR_SUCCESS)
		result = game_session_snapshot_equipment(this->player_character_,
			equipment_after);
	if (result != FT_ERR_SUCCESS)
		return (result);
	staged.character_state_revision =
		game_session_equipment_revision(equipment_after);
	if (staged.inventory.revision != inventory_after.revision
		|| catalog_revision_before != catalog_revision_after
		|| recipe_book_revision_before != recipe_book_revision_after
		|| session_before.state_sequence != session_after.state_sequence
		|| session_id_before != session_id_after)
		return (FT_ERR_INVALID_STATE);
	staged.inventory = std::move(inventory_after);
	staged.inventory_revision = staged.inventory.revision;
	staged.catalog_revision = catalog_revision_after;
	staged.recipe_book_revision = recipe_book_revision_after;
	staged.station_id = station_id;
	staged.session_id = session_id_after;
	staged.session_revision = session_id_after != 0U
		? session_after.state_sequence : 0U;
	staged.station_x = station_x;
	staged.station_y = station_y;
	staged.station_z = station_z;
	staged.station_revision = expected_station_revision;
	for (const MinecraftRecipeQueryEntry &entry : staged.entries)
	{
		if (entry.inventory_revision != staged.inventory_revision
			|| entry.catalog_revision != staged.catalog_revision
			|| entry.recipe_book_revision != staged.recipe_book_revision
			|| entry.character_state_revision
				!= staged.character_state_revision
			|| entry.station_id != station_id || entry.station_x != station_x
			|| entry.station_y != station_y || entry.station_z != station_z
			|| entry.station_revision != expected_station_revision)
			return (FT_ERR_INVALID_STATE);
	}
	*snapshot_out = std::move(staged);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::craft_station_recipe_from_snapshot(
	uint64_t authenticated_actor_id, uint64_t request_id,
	uint32_t recipe_id, int32_t batch_count,
	const MinecraftStationRecipeSnapshot &snapshot,
	MinecraftCraftActionResult *result_out) noexcept
{
	if (authenticated_actor_id == 0U || request_id == 0U || recipe_id == 0U
		|| batch_count <= 0 || snapshot.inventory_revision == 0U
		|| snapshot.catalog_revision == 0U
		|| snapshot.recipe_book_revision == 0U
		|| snapshot.character_state_revision == 0U
		|| ((snapshot.session_id == 0U)
			!= (snapshot.session_revision == 0U))
		|| snapshot.station_id > static_cast<uint32_t>(
			MinecraftRecipeCatalog::FURNACE_STATION_ID)
		|| (snapshot.station_id != static_cast<uint32_t>(
			MinecraftRecipeCatalog::HAND_STATION_ID)
			&& snapshot.station_revision == 0U))
		return (FT_ERR_INVALID_ARGUMENT);
	bool matching_recipe = false;
	for (const MinecraftRecipeQueryEntry &entry : snapshot.entries)
	{
		if (entry.recipe_id == recipe_id
			&& entry.station_id == snapshot.station_id
			&& entry.station_x == snapshot.station_x
			&& entry.station_y == snapshot.station_y
			&& entry.station_z == snapshot.station_z
			&& entry.station_revision == snapshot.station_revision
			&& entry.inventory_revision == snapshot.inventory_revision
			&& entry.catalog_revision == snapshot.catalog_revision
			&& entry.recipe_book_revision == snapshot.recipe_book_revision
			&& entry.character_state_revision
				== snapshot.character_state_revision
			&& entry.batch_count == batch_count)
		{
			matching_recipe = true;
			break ;
		}
	}
	if (!matching_recipe)
		return (FT_ERR_INVALID_STATE);
	if (snapshot.station_id == static_cast<uint32_t>(
			MinecraftRecipeCatalog::HAND_STATION_ID))
	{
		const GameSessionSnapshotWriter snapshot_writer = {
			&GameSession::save_snapshot_callback, this};
		std::lock_guard<std::recursive_mutex> item_transaction_lock(
			this->item_instance_transaction_mutex_);
		card_game_snapshot current_session = {};
		if (!this->active_ || this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_))
			return (FT_ERR_PERMISSION_DENIED);
		if (snapshot.session_id != this->regeneration_cards_.action_session_id_
			|| this->regeneration_cards_.engine_.get_snapshot(&current_session)
				!= FT_ERR_SUCCESS
			|| current_session.state_sequence != snapshot.session_revision)
			return (FT_ERR_INVALID_STATE);
		int32_t sync_result = this->synchronize_item_instance_id_allocator();
		if (sync_result != FT_ERR_SUCCESS)
			return (sync_result);
		return (WorldItemCraftTransaction::execute(
			this->world_item_save_path_, this->player_character_,
			this->world_items_, this->recipe_catalog_,
			this->transaction_journal_, request_id, recipe_id, batch_count,
			snapshot.inventory_revision, snapshot.catalog_revision,
			snapshot.recipe_book_revision, authenticated_actor_id,
			snapshot.character_state_revision,
			&GameSession::character_state_revision_provider_callback, this,
			&GameSession::craft_precommit_authorizer_callback, this,
			snapshot.station_id, snapshot.station_x, snapshot.station_y,
			snapshot.station_z, snapshot.station_revision, result_out,
			&snapshot_writer, snapshot.session_id,
			snapshot.session_revision));
	}
	return (this->craft_station_recipe_internal(authenticated_actor_id,
		request_id, recipe_id, batch_count, snapshot.inventory_revision,
		snapshot.catalog_revision, snapshot.recipe_book_revision,
		snapshot.character_state_revision, snapshot.station_id,
		snapshot.station_x, snapshot.station_y, snapshot.station_z,
		snapshot.station_revision, snapshot.session_id,
		snapshot.session_revision, result_out));
}

bool GameSession::authorize_recipe_discovery_event(
	RecipeDiscoveryAuthorizer authorizer, uint32_t source_type_id,
	uint32_t source_id, uint64_t source_event_id,
	void *user_data) noexcept
{
	if (authorizer == nullptr || source_type_id == 0U || source_id == 0U
		|| source_event_id == 0U)
		return (false);
	return (authorizer(source_type_id, source_id, source_event_id, user_data));
}

bool GameSession::authorize_script_catalog(
	ScriptCatalogAuthorizer authorizer, const uint8_t *bytes,
	uint32_t byte_count, uint64_t expected_manifest_hash,
	void *user_data) noexcept
{
	if (authorizer == nullptr || bytes == nullptr || byte_count == 0U
		|| expected_manifest_hash == 0U)
		return (false);
	return (authorizer(bytes, byte_count, expected_manifest_hash, user_data));
}

bool GameSession::authorize_volcano_mark_use(
	VolcanoMarkUseAuthorizer authorizer, uint32_t card_instance_id,
	uint32_t revision_identifier, void *user_data) noexcept
{
	if (authorizer == nullptr || card_instance_id == 0U
		|| revision_identifier == 0U)
		return (false);
	return (authorizer(card_instance_id, revision_identifier, user_data));
}

int32_t GameSession::grant_recipe_discovery(uint32_t source_type_id,
	uint32_t source_id, uint64_t source_event_id,
	ft_bool *newly_unlocked) noexcept
{
	game_recipe_unlock_result unlock_result = {};
	int32_t result;

	if (newly_unlocked == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	*newly_unlocked = FT_FALSE;
	result = this->grant_recipe_discovery_with_result(source_type_id,
		source_id, source_event_id, &unlock_result);
	if (result == FT_ERR_SUCCESS)
		*newly_unlocked = unlock_result.recipe_newly_known;
	return (result);
}

int32_t GameSession::grant_recipe_discovery_with_result(
	uint32_t source_type_id, uint32_t source_id, uint64_t source_event_id,
	game_recipe_unlock_result *result_out) noexcept
{
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};

	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (result_out == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	result_out->event_newly_recorded = FT_FALSE;
	result_out->recipe_newly_known = FT_FALSE;
	if (!GameSession::authorize_recipe_discovery_event(
			this->recipe_discovery_authorizer_, source_type_id, source_id,
			source_event_id, this->recipe_discovery_authorizer_user_data_))
		return (FT_ERR_INVALID_OPERATION);
	return (RecipeDiscoveryTransaction::execute(this->recipe_catalog_,
		source_type_id, source_id, source_event_id, snapshot_writer,
		result_out));
}

int32_t GameSession::configure_recipe_discovery_authorizer(
	RecipeDiscoveryAuthorizer authorizer, void *user_data) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (authorizer == nullptr && user_data != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	this->recipe_discovery_authorizer_ = authorizer;
	this->recipe_discovery_authorizer_user_data_ = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_runtime_block_acquisition_rules(
	const RuntimeBlockAcquisitionConfig *rules, uint32_t rule_count) noexcept
{
	std::vector<RuntimeBlockAcquisitionConfig> staged;
	if (this->active_ || (rule_count != 0U && rules == nullptr)
		|| rule_count > VOXEL_RUNTIME_BLOCK_CAPACITY)
		return (FT_ERR_INVALID_ARGUMENT);
	try
	{
		staged.reserve(rule_count);
		for (uint32_t index = 0U; index < rule_count; ++index)
		{
			const RuntimeBlockAcquisitionConfig &rule = rules[index];
			if (rule.block_id < VOXEL_BUILTIN_BLOCK_COUNT
				|| rule.block_id >= VOXEL_BUILTIN_BLOCK_COUNT
					+ VOXEL_RUNTIME_BLOCK_CAPACITY
				|| voxel_block_is_known(rule.block_id) == FT_FALSE
				|| rule.policy < MINECRAFT_BLOCK_ACQUISITION_NONE
				|| rule.policy > MINECRAFT_BLOCK_ACQUISITION_ADMIN_ONLY)
				return (FT_ERR_INVALID_ARGUMENT);
			for (const RuntimeBlockAcquisitionConfig &prior : staged)
				if (prior.block_id == rule.block_id)
					return (FT_ERR_ALREADY_EXISTS);
			staged.push_back(rule);
		}
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	this->runtime_block_acquisition_config_.swap(staged);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::register_runtime_block_acquisition_rule(
	uint32_t block_id, MinecraftBlockAcquisitionPolicy policy,
	int32_t item_id) noexcept
{
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	for (const RuntimeBlockAcquisitionConfig &existing
		: this->runtime_block_acquisition_config_)
	{
		if (existing.block_id != block_id)
			continue ;
		if (existing.policy == policy && existing.item_id == item_id)
			return (this->save_session_snapshot());
		return (FT_ERR_ALREADY_EXISTS);
	}
	try
	{
		this->runtime_block_acquisition_config_.reserve(
			this->runtime_block_acquisition_config_.size() + 1U);
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	const int32_t result = this->item_catalog_.register_runtime_block_rule(
		block_id, policy, item_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	this->runtime_block_acquisition_config_.push_back(
		{block_id, policy, item_id});
	return (this->save_session_snapshot());
}

int32_t GameSession::configure_recipe_discovery_source(
	uint32_t source_type_id, uint32_t source_id, uint32_t recipe_id) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (source_type_id == 0U || source_id == 0U || recipe_id == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	for (const ConfiguredRecipeDiscoverySource &source
		: this->recipe_discovery_sources_)
	{
		if (source.source_type_id != source_type_id
			|| source.source_id != source_id)
			continue ;
		return (source.recipe_id == recipe_id
			? FT_ERR_SUCCESS : FT_ERR_ALREADY_EXISTS);
	}
	if (this->recipe_discovery_sources_.size() >= 4096U)
		return (FT_ERR_FULL);
	try
	{
		this->recipe_discovery_sources_.push_back({source_type_id, source_id,
			recipe_id});
	}
	catch (...)
	{
		return (FT_ERR_NO_MEMORY);
	}
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_processing_recipe_policy(uint32_t recipe_id,
	int32_t fuel_item_id, uint32_t fuel_units_per_item,
	uint32_t ticks_per_item) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	return (this->recipe_catalog_.configure_processing_recipe_policy(
		recipe_id, fuel_item_id, fuel_units_per_item, ticks_per_item));
}

int32_t GameSession::configure_processing_station_authorizer(
	ProcessingStationAuthorizer authorizer, void *user_data) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (authorizer == nullptr && user_data != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	this->processing_station_authorizer_ = authorizer;
	this->processing_station_authorizer_user_data_ = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_actor_processing_station_authorizer(
	ActorProcessingStationAuthorizer authorizer, void *user_data) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (authorizer == nullptr && user_data != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	this->actor_processing_station_authorizer_ = authorizer;
	this->actor_processing_station_authorizer_user_data_ = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_processing_station_continuity_validator(
	ProcessingStationContinuityValidator validator,
	void *user_data) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (validator == nullptr && user_data != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	this->processing_station_continuity_validator_ = validator;
	this->processing_station_continuity_user_data_ = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_local_processing_station_authorizer() noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	int32_t error_code = this->configure_processing_station_continuity_validator(
		&GameSession::validate_local_processing_station_continuity,
		&this->world_);
	if (error_code == FT_ERR_SUCCESS)
		error_code = this->configure_processing_station_authorizer(
			&GameSession::authorize_local_processing_station, &this->world_);
	return (error_code);
}

int32_t GameSession::configure_revision_occupancy_provider(
	RevisionOccupancyProvider provider, void *user_data) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (provider == nullptr && user_data != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	this->revision_occupancy_provider_ = provider;
	this->revision_occupancy_provider_user_data_ = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_revision_clock_provider(
	RevisionClockProvider provider, void *user_data) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if ((provider == nullptr) != (user_data == nullptr))
		return (FT_ERR_INVALID_ARGUMENT);
	this->revision_clock_provider_ = provider;
	this->revision_clock_provider_user_data_ = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_revision_decision_timeout_ms(
	uint64_t timeout_ms) noexcept
{
	return (this->configure_revision_decision_timeouts_ms(timeout_ms,
		timeout_ms));
}

int32_t GameSession::configure_revision_decision_timeouts_ms(
	uint64_t solo_timeout_ms, uint64_t multiplayer_timeout_ms) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (solo_timeout_ms < MINIMUM_REVISION_DECISION_TIMEOUT_MS
		|| solo_timeout_ms > MAXIMUM_REVISION_DECISION_TIMEOUT_MS
		|| multiplayer_timeout_ms < MINIMUM_REVISION_DECISION_TIMEOUT_MS
		|| multiplayer_timeout_ms > MAXIMUM_REVISION_DECISION_TIMEOUT_MS)
		return (FT_ERR_OUT_OF_RANGE);
	this->revision_solo_decision_timeout_ms_ = solo_timeout_ms;
	this->revision_multiplayer_decision_timeout_ms_ = multiplayer_timeout_ms;
	return (FT_ERR_SUCCESS);
}

bool GameSession::validate_local_processing_station_continuity(
	uint32_t station_id, int32_t station_x, int32_t station_y,
	int32_t station_z, uint64_t expected_station_revision,
	void *user_data) noexcept
{
	World *world = static_cast<World *>(user_data);
	const WorldChunk *station_chunk = nullptr;
	uint32_t block_id = GAME_VOXEL_AIR_BLOCK;
	uint32_t expected_block_id = GAME_VOXEL_AIR_BLOCK;
	switch (station_id)
	{
		case static_cast<uint32_t>(MinecraftRecipeCatalog::WORKBENCH_STATION_ID):
			expected_block_id = VOXEL_GENERATOR_WORKBENCH_BLOCK_ID;
			break ;
		case static_cast<uint32_t>(MinecraftRecipeCatalog::PAPER_MILL_STATION_ID):
			expected_block_id = VOXEL_GENERATOR_PAPER_MILL_BLOCK_ID;
			break ;
		case static_cast<uint32_t>(MinecraftRecipeCatalog::CARD_PRESS_STATION_ID):
			expected_block_id = VOXEL_GENERATOR_CARD_PRESS_BLOCK_ID;
			break ;
		case static_cast<uint32_t>(MinecraftRecipeCatalog::FURNACE_STATION_ID):
			expected_block_id = VOXEL_GENERATOR_FURNACE_BLOCK_ID;
			break ;
		default:
			return (false);
	}
	if (world == nullptr
		|| expected_station_revision == 0U
		|| station_y < 0 || station_y >= GAME_VOXEL_CHUNK_HEIGHT
		|| !world->block_id_at(station_x, station_y, station_z, &block_id)
		|| block_id != expected_block_id)
		return (false);
	const int32_t chunk_x = WorldCoordinates::floor_divide(station_x,
		GAME_VOXEL_CHUNK_WIDTH);
	const int32_t chunk_z = WorldCoordinates::floor_divide(station_z,
		GAME_VOXEL_CHUNK_DEPTH);
	station_chunk = world->find_chunk(chunk_x, chunk_z);
	return (station_chunk != nullptr
		&& station_chunk->voxel_revision == expected_station_revision);
}

bool GameSession::authorize_local_processing_station(uint32_t station_id,
	int32_t station_x, int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision, double player_x, double player_y,
	double player_z, void *user_data) noexcept
{
	if (!GameSession::validate_local_processing_station_continuity(
			station_id, station_x, station_y, station_z,
			expected_station_revision, user_data))
		return (false);
	const double dx = player_x - (static_cast<double>(station_x) + 0.5);
	const double dy = player_y - (static_cast<double>(station_y) + 0.5);
	const double dz = player_z - (static_cast<double>(station_z) + 0.5);
	return (dx * dx + dy * dy + dz * dz <= 36.0);
}

int32_t GameSession::synchronize_item_instance_id_allocator() noexcept
{
	game_inventory_snapshot inventory_snapshot = {};
	std::vector<uint64_t> equipped_instance_ids;
	uint64_t maximum_instance_id = 0U;
	uint64_t maximum_ground_instance_id = 0U;
	uint64_t maximum_entity_instance_id = 0U;
	uint64_t maximum_card_instance_id = 0U;
	int32_t result = this->player_character_.get_inventory().get_snapshot(
		inventory_snapshot);
	if (result != FT_ERR_SUCCESS)
		return (result);
	for (const game_inventory_item_snapshot &item : inventory_snapshot.items)
		maximum_instance_id = std::max(maximum_instance_id, item.instance_id);
	result = game_session_collect_equipped_instance_ids(this->player_character_,
		equipped_instance_ids, &maximum_instance_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = this->world_items_.get_max_item_instance_id(
		&maximum_ground_instance_id);
	if (result == FT_ERR_SUCCESS)
		result = this->world_entities_.get_max_item_instance_id(
			&maximum_entity_instance_id);
	if (result == FT_ERR_SUCCESS)
		result = this->regeneration_cards_.get_max_physical_item_instance_id(
			&maximum_card_instance_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	maximum_instance_id = std::max(maximum_instance_id,
		maximum_ground_instance_id);
	maximum_instance_id = std::max(maximum_instance_id,
		maximum_entity_instance_id);
	maximum_instance_id = std::max(maximum_instance_id,
		maximum_card_instance_id);
	return (this->recipe_catalog_.ensure_next_output_instance_id_above(
		maximum_instance_id));
}

int32_t GameSession::validate_physical_item_identity_uniqueness() const noexcept
{
	std::vector<uint64_t> card_instance_ids;
	game_inventory_snapshot inventory_snapshot = {};
	int32_t result = this->regeneration_cards_.copy_physical_item_instance_ids(
		card_instance_ids);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = game_session_validate_equipped_catalog(this->player_character_,
		this->item_catalog_, card_instance_ids);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = this->player_character_.get_inventory().get_snapshot(
		inventory_snapshot);
	if (result == FT_ERR_SUCCESS)
		result = this->item_catalog_.validate_inventory_instance_policy(
			inventory_snapshot);
	if (result != FT_ERR_SUCCESS)
		return (result);
	return (this->world_items_.validate_snapshot_items(inventory_snapshot,
		this->world_entities_, card_instance_ids, this->item_catalog_));
}

int32_t GameSession::research_card_recipe(uint64_t authenticated_actor_id,
	uint64_t request_id, uint64_t expected_inventory_revision, int32_t station_x,
	int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision,
	MinecraftRecipeResearchResult *result_out) noexcept
{
	if (authenticated_actor_id == 0U)
		return (FT_ERR_PERMISSION_DENIED);
	return (this->research_card_recipe_internal(authenticated_actor_id,
		request_id, expected_inventory_revision, station_x, station_y,
		station_z, expected_station_revision, result_out));
}

int32_t GameSession::research_card_recipe(uint64_t request_id,
	uint64_t expected_inventory_revision, int32_t station_x,
	int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision,
	MinecraftRecipeResearchResult *result_out) noexcept
{
	return (this->research_card_recipe_internal(0U, request_id,
		expected_inventory_revision, station_x, station_y, station_z,
		expected_station_revision, result_out));
}

int32_t GameSession::research_card_recipe_internal(
	uint64_t authenticated_actor_id, uint64_t request_id,
	uint64_t expected_inventory_revision, int32_t station_x,
	int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision,
	MinecraftRecipeResearchResult *result_out) noexcept
{
	std::vector<uint8_t> journal_before;
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (request_id == 0U || result_out == nullptr
		|| expected_inventory_revision == UINT64_MAX
		|| expected_station_revision == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (authenticated_actor_id != 0U)
	{
		if (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)
			|| this->actor_processing_station_authorizer_ == nullptr
			|| !this->actor_processing_station_authorizer_(authenticated_actor_id,
				static_cast<uint32_t>(
					MinecraftRecipeCatalog::CARD_PRESS_STATION_ID),
				station_x, station_y, station_z, expected_station_revision,
				this->actor_processing_station_authorizer_user_data_))
			return (FT_ERR_PERMISSION_DENIED);
	}
	else if (this->processing_station_authorizer_ == nullptr
		|| !this->processing_station_authorizer_(
			static_cast<uint32_t>(MinecraftRecipeCatalog::CARD_PRESS_STATION_ID),
			station_x, station_y, station_z, expected_station_revision,
			this->player_character_.get_x(), this->player_character_.get_y(),
			this->player_character_.get_z(),
			this->processing_station_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	GameTransactionJournal::Record record = {};
	int32_t result = this->transaction_journal_.find(
		RECIPE_RESEARCH_TRANSACTION_SCOPE, request_id, &record);
	if (result == FT_ERR_SUCCESS)
	{
		uint64_t recorded_inventory_revision = 0U;
		uint64_t recorded_station_revision = 0U;
		uint64_t random_value = 0U;
		uint32_t station_id = 0U;
		uint32_t recipe_id = 0U;
		uint64_t recorded_actor_id = 0U;
		int32_t x = 0;
		int32_t y = 0;
		int32_t z = 0;
		if (!game_session_decode_recipe_research(record,
				&recorded_inventory_revision, &station_id, &x, &y, &z,
				&recorded_station_revision, &random_value, &recipe_id,
				&recorded_actor_id)
			|| recorded_inventory_revision != expected_inventory_revision
			|| recorded_station_revision != expected_station_revision
			|| x != station_x || y != station_y || z != station_z
			|| recorded_actor_id != authenticated_actor_id)
			return (FT_ERR_INVALID_ARGUMENT);
		if (record.state == GameTransactionJournal::ABORTED)
			return (FT_ERR_INVALID_OPERATION);
		if (record.state == GameTransactionJournal::PREPARED)
			result = this->recover_pending_recipe_research();
		else if (record.state != GameTransactionJournal::COMMITTED)
			return (FT_ERR_INVALID_STATE);
		if (result != FT_ERR_SUCCESS)
			return (result);
		result = this->save_session_snapshot();
		if (result != FT_ERR_SUCCESS)
			return (result);
		*result_out = {request_id, recorded_inventory_revision + 1U,
			random_value,
			recipe_id, true};
		return (FT_ERR_SUCCESS);
	}
	if (result != FT_ERR_NOT_FOUND)
		return (result);
	if (this->world_.world_revision().regenerating
		|| this->world_.world_revision().pending)
		return (FT_ERR_INVALID_OPERATION);
	game_inventory_snapshot inventory = {};
	result = this->player_character_.get_inventory().get_snapshot(inventory);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (inventory.revision != expected_inventory_revision)
		return (FT_ERR_INVALID_STATE);
	if (this->player_character_.get_inventory().count_item(
			RECIPE_RESEARCH_COST_ITEM_ID)
		< static_cast<int32_t>(RECIPE_RESEARCH_COST_QUANTITY))
		return (FT_ERR_NOT_FOUND);
	std::vector<uint32_t> candidates;
	try
	{
		for (uint32_t recipe_id : RECIPE_RESEARCH_RECIPE_IDS)
		{
			ft_bool known = FT_FALSE;
			result = this->recipe_catalog_.is_recipe_known(recipe_id, &known);
			if (result != FT_ERR_SUCCESS)
				return (result);
			if (known == FT_FALSE)
				candidates.push_back(recipe_id);
		}
	}
	catch (...)
	{
		return (FT_ERR_NO_MEMORY);
	}
	if (candidates.empty())
		return (FT_ERR_NOT_FOUND);
	uint64_t random_state = game_session_recipe_research_seed(this->seed_,
		request_id, expected_inventory_revision,
		this->world_.world_revision().identifier);
	const uint64_t bound = candidates.size();
	const uint64_t rejection_threshold = (0U - bound) % bound;
	uint64_t random_value;
	do
	{
		random_value = game_session_recipe_research_next_random(random_state);
	}
	while (random_value < rejection_threshold);
	const uint32_t recipe_id = candidates[random_value % bound];
	std::vector<uint8_t> payload;
	try
	{
		payload.insert(payload.end(), {'R', 'S', 'R', '1'});
		game_session_append_u32(payload,
			authenticated_actor_id == 0U ? 1U : 2U);
		game_session_append_u64(payload, expected_inventory_revision);
		game_session_append_u32(payload, static_cast<uint32_t>(
			MinecraftRecipeCatalog::CARD_PRESS_STATION_ID));
		game_session_append_u32(payload, static_cast<uint32_t>(station_x));
		game_session_append_u32(payload, static_cast<uint32_t>(station_y));
		game_session_append_u32(payload, static_cast<uint32_t>(station_z));
		game_session_append_u64(payload, expected_station_revision);
		game_session_append_u64(payload, random_value);
		game_session_append_u32(payload, recipe_id);
		game_session_append_u32(payload, static_cast<uint32_t>(
			RECIPE_RESEARCH_COST_ITEM_ID));
		game_session_append_u32(payload, RECIPE_RESEARCH_COST_QUANTITY);
		if (authenticated_actor_id != 0U)
			game_session_append_u64(payload, authenticated_actor_id);
	}
	catch (...)
	{
		return (FT_ERR_NO_MEMORY);
	}
	if (payload.size() != (authenticated_actor_id == 0U
		? RECIPE_RESEARCH_V1_PAYLOAD_SIZE
		: RECIPE_RESEARCH_PAYLOAD_SIZE))
		return (FT_ERR_INVALID_STATE);
	if (authenticated_actor_id != 0U
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)
			|| this->actor_processing_station_authorizer_ == nullptr
			|| !this->actor_processing_station_authorizer_(authenticated_actor_id,
				static_cast<uint32_t>(
					MinecraftRecipeCatalog::CARD_PRESS_STATION_ID),
				station_x, station_y, station_z, expected_station_revision,
				this->actor_processing_station_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	result = this->transaction_journal_.serialize(journal_before);
	if (result != FT_ERR_SUCCESS)
		return (result);
	uint64_t sequence = 0U;
	bool replayed = false;
	result = this->transaction_journal_.prepare(
		RECIPE_RESEARCH_TRANSACTION_SCOPE, request_id,
		RECIPE_RESEARCH_TRANSACTION_TYPE, payload.data(),
		static_cast<uint32_t>(payload.size()), &sequence, &replayed);
	(void)sequence;
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (replayed)
		return (FT_ERR_INVALID_STATE);
	result = this->save_session_snapshot();
	if (result != FT_ERR_SUCCESS)
	{
		const int32_t rollback_result =
			this->transaction_journal_.deserialize(journal_before.data(),
				journal_before.size());
		return (rollback_result == FT_ERR_SUCCESS
			? result : FT_ERR_INVALID_STATE);
	}
	result = this->recover_pending_recipe_research();
	if (result != FT_ERR_SUCCESS)
		return (result);
	uint64_t inventory_revision = 0U;
	result = this->player_character_.get_inventory().get_revision(
		&inventory_revision);
	if (result != FT_ERR_SUCCESS)
		return (result);
	*result_out = {request_id, inventory_revision, random_value,
		recipe_id, false};
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::craft_hand_recipe(uint64_t request_id,
	uint32_t recipe_id, int32_t batch_count,
	uint64_t expected_inventory_revision,
	MinecraftCraftActionResult *result_out) noexcept
{
	uint64_t catalog_revision = 0U;
	uint64_t recipe_book_revision = 0U;
	int32_t result = this->recipe_catalog_.get_catalog_revision(
		&catalog_revision);
	if (result == FT_ERR_SUCCESS)
		result = this->recipe_catalog_.recipe_book().get_revision(
			&recipe_book_revision);
	if (result != FT_ERR_SUCCESS)
		return (result);
	return (this->craft_hand_recipe(request_id, recipe_id, batch_count,
		expected_inventory_revision, catalog_revision, recipe_book_revision,
		result_out));
}

int32_t GameSession::craft_hand_recipe(uint64_t request_id,
	uint32_t recipe_id, int32_t batch_count,
	uint64_t expected_inventory_revision, uint64_t expected_catalog_revision,
	uint64_t expected_recipe_book_revision,
	MinecraftCraftActionResult *result_out) noexcept
{
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	int32_t result;

	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	result = this->synchronize_item_instance_id_allocator();
	if (result != FT_ERR_SUCCESS)
		return (result);
	return (WorldItemCraftTransaction::execute(this->world_item_save_path_,
		this->player_character_, this->world_items_, this->recipe_catalog_,
		this->transaction_journal_, request_id, recipe_id, batch_count,
		expected_inventory_revision, expected_catalog_revision,
		expected_recipe_book_revision,
		static_cast<uint32_t>(MinecraftRecipeCatalog::HAND_STATION_ID),
		0, 0, 0, 0U, result_out, &snapshot_writer));
}

int32_t GameSession::craft_hand_recipe(uint64_t authenticated_actor_id,
	uint64_t request_id, uint32_t recipe_id, int32_t batch_count,
	uint64_t expected_inventory_revision, uint64_t expected_catalog_revision,
	uint64_t expected_recipe_book_revision,
	uint64_t expected_character_state_revision,
	MinecraftCraftActionResult *result_out) noexcept
{
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	int32_t result;

	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (authenticated_actor_id == 0U
		|| expected_character_state_revision == 0U
		|| this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	card_game_snapshot action_session = {};
	if (this->regeneration_cards_.action_session_id_ != 0U
		&& this->regeneration_cards_.engine_.get_snapshot(&action_session)
			!= FT_ERR_SUCCESS)
		return (FT_ERR_INVALID_STATE);
	result = this->synchronize_item_instance_id_allocator();
	if (result != FT_ERR_SUCCESS)
		return (result);
	return (WorldItemCraftTransaction::execute(this->world_item_save_path_,
		this->player_character_, this->world_items_, this->recipe_catalog_,
		this->transaction_journal_, request_id, recipe_id, batch_count,
		expected_inventory_revision, expected_catalog_revision,
		expected_recipe_book_revision, authenticated_actor_id,
		expected_character_state_revision,
		&GameSession::character_state_revision_provider_callback, this,
		&GameSession::craft_precommit_authorizer_callback, this,
		static_cast<uint32_t>(MinecraftRecipeCatalog::HAND_STATION_ID),
		0, 0, 0, 0U, result_out, &snapshot_writer,
		this->regeneration_cards_.action_session_id_,
		action_session.state_sequence));
}

int32_t GameSession::craft_station_recipe(uint64_t request_id,
	uint32_t recipe_id, int32_t batch_count,
	uint64_t expected_inventory_revision, uint32_t station_id,
	int32_t station_x, int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision,
	MinecraftCraftActionResult *result_out) noexcept
{
	uint64_t catalog_revision = 0U;
	uint64_t recipe_book_revision = 0U;
	int32_t result = this->recipe_catalog_.get_catalog_revision(
		&catalog_revision);
	if (result == FT_ERR_SUCCESS)
		result = this->recipe_catalog_.recipe_book().get_revision(
			&recipe_book_revision);
	if (result != FT_ERR_SUCCESS)
		return (result);
	return (this->craft_station_recipe(request_id, recipe_id, batch_count,
		expected_inventory_revision, catalog_revision, recipe_book_revision,
		station_id, station_x, station_y, station_z, expected_station_revision,
		result_out));
}

int32_t GameSession::craft_station_recipe(uint64_t request_id,
	uint32_t recipe_id, int32_t batch_count,
	uint64_t expected_inventory_revision, uint64_t expected_catalog_revision,
	uint64_t expected_recipe_book_revision, uint32_t station_id,
	int32_t station_x, int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision,
	MinecraftCraftActionResult *result_out) noexcept
{
	return (this->craft_station_recipe_internal(0U, request_id, recipe_id,
		batch_count, expected_inventory_revision, expected_catalog_revision,
		expected_recipe_book_revision, 0U, station_id, station_x,
		station_y, station_z, expected_station_revision, 0U, 0U, result_out));
}

int32_t GameSession::craft_station_recipe_internal(
	uint64_t authenticated_actor_id, uint64_t request_id,
	uint32_t recipe_id, int32_t batch_count,
	uint64_t expected_inventory_revision, uint64_t expected_catalog_revision,
	uint64_t expected_recipe_book_revision,
	uint64_t expected_character_state_revision, uint32_t station_id,
	int32_t station_x, int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision,
	uint64_t expected_session_id, uint64_t expected_session_revision,
	MinecraftCraftActionResult *result_out) noexcept
{
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (result_out == nullptr || request_id == 0U || recipe_id == 0U
		|| batch_count <= 0 || station_id == static_cast<uint32_t>(
			MinecraftRecipeCatalog::HAND_STATION_ID)
		|| station_id > static_cast<uint32_t>(
			MinecraftRecipeCatalog::FURNACE_STATION_ID))
		return (FT_ERR_INVALID_ARGUMENT);
	if (authenticated_actor_id != 0U
		&& (expected_character_state_revision == 0U
			|| this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	if ((expected_session_id == 0U) != (expected_session_revision == 0U))
		return (FT_ERR_INVALID_ARGUMENT);
	if (expected_station_revision == 0U
		|| (authenticated_actor_id != 0U
			&& (this->actor_processing_station_authorizer_ == nullptr
				|| !this->actor_processing_station_authorizer_(
					authenticated_actor_id, station_id, station_x, station_y,
					station_z, expected_station_revision,
					this->actor_processing_station_authorizer_user_data_)))
		|| (authenticated_actor_id == 0U
			&& (this->processing_station_authorizer_ == nullptr
				|| !this->processing_station_authorizer_(station_id, station_x,
					station_y, station_z, expected_station_revision,
					this->camera_.x, this->camera_.y, this->camera_.z,
					this->processing_station_authorizer_user_data_))))
		return (FT_ERR_PERMISSION_DENIED);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	int32_t result = this->synchronize_item_instance_id_allocator();
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (authenticated_actor_id != 0U
		&& (this->authenticated_actor_authorizer_ == nullptr
			|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
				this->authenticated_actor_authorizer_user_data_)))
		return (FT_ERR_PERMISSION_DENIED);
	if (authenticated_actor_id != 0U && expected_session_id == 0U
		&& this->regeneration_cards_.action_session_id_ != 0U)
	{
		card_game_snapshot current_session = {};
		if (this->regeneration_cards_.engine_.get_snapshot(&current_session)
				!= FT_ERR_SUCCESS)
			return (FT_ERR_INVALID_STATE);
		expected_session_id = this->regeneration_cards_.action_session_id_;
		expected_session_revision = current_session.state_sequence;
	}
	if (expected_session_id != 0U)
	{
		card_game_snapshot current_session = {};
		if (expected_session_id != this->regeneration_cards_.action_session_id_
			|| this->regeneration_cards_.engine_.get_snapshot(&current_session)
				!= FT_ERR_SUCCESS
			|| current_session.state_sequence != expected_session_revision)
			return (FT_ERR_INVALID_STATE);
	}
	if (expected_station_revision == 0U
		|| (authenticated_actor_id != 0U
			&& (this->actor_processing_station_authorizer_ == nullptr
				|| !this->actor_processing_station_authorizer_(
					authenticated_actor_id, station_id, station_x, station_y,
					station_z, expected_station_revision,
					this->actor_processing_station_authorizer_user_data_)))
		|| (authenticated_actor_id == 0U
			&& (this->processing_station_authorizer_ == nullptr
				|| !this->processing_station_authorizer_(station_id, station_x,
					station_y, station_z, expected_station_revision,
					this->camera_.x, this->camera_.y, this->camera_.z,
					this->processing_station_authorizer_user_data_))))
		return (FT_ERR_PERMISSION_DENIED);
	return (WorldItemCraftTransaction::execute(this->world_item_save_path_,
		this->player_character_, this->world_items_, this->recipe_catalog_,
		this->transaction_journal_, request_id, recipe_id, batch_count,
		expected_inventory_revision, expected_catalog_revision,
		expected_recipe_book_revision, authenticated_actor_id,
		expected_character_state_revision,
		&GameSession::character_state_revision_provider_callback, this,
		&GameSession::craft_precommit_authorizer_callback, this,
		station_id, station_x, station_y, station_z,
		expected_station_revision, result_out, &snapshot_writer,
		expected_session_id, expected_session_revision));
}

int32_t GameSession::craft_station_recipe(uint64_t authenticated_actor_id,
	uint64_t request_id, uint32_t recipe_id, int32_t batch_count,
	uint64_t expected_inventory_revision, uint64_t expected_catalog_revision,
	uint64_t expected_recipe_book_revision,
	uint64_t expected_character_state_revision, uint32_t station_id,
	int32_t station_x, int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision,
	MinecraftCraftActionResult *result_out) noexcept
{
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (authenticated_actor_id == 0U
		|| this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	return (this->craft_station_recipe_internal(authenticated_actor_id,
		request_id, recipe_id, batch_count, expected_inventory_revision,
		expected_catalog_revision, expected_recipe_book_revision,
		expected_character_state_revision, station_id, station_x, station_y,
		station_z, expected_station_revision, 0U, 0U, result_out));
}

int32_t GameSession::equip_inventory_item(uint64_t authenticated_actor_id,
	uint64_t request_id,
	int32_t inventory_slot, uint64_t expected_inventory_revision,
	uint32_t equipment_slot) noexcept
{
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (authenticated_actor_id == 0U
		|| this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	if (request_id == 0U || inventory_slot < 0
		|| expected_inventory_revision == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (!this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	return (WorldEquipmentLoadoutTransaction::equip(
		this->world_item_save_path_, this->player_character_,
		this->item_catalog_, this->transaction_journal_, request_id,
		authenticated_actor_id, inventory_slot,
		expected_inventory_revision, equipment_slot,
		&snapshot_writer,
		&GameSession::authenticated_actor_precommit_authorizer_callback,
		this));
}

bool GameSession::find_nearby_station(uint32_t station_id, int32_t *x_out,
	int32_t *y_out, int32_t *z_out, uint64_t *revision_out) const noexcept
{
	static const int32_t REACH = 6;
	uint32_t wanted_block = GAME_VOXEL_AIR_BLOCK;
	const int32_t center_x = static_cast<int32_t>(std::floor(this->camera_.x));
	const int32_t center_y = static_cast<int32_t>(std::floor(this->camera_.y));
	const int32_t center_z = static_cast<int32_t>(std::floor(this->camera_.z));
	double best_distance = 1.0e30;
	bool found = false;

	if (!this->active_ || x_out == nullptr || y_out == nullptr
		|| z_out == nullptr || revision_out == nullptr
		|| this->processing_station_authorizer_ == nullptr)
		return (false);
	if (station_id == static_cast<uint32_t>(
			MinecraftRecipeCatalog::WORKBENCH_STATION_ID))
		wanted_block = VOXEL_GENERATOR_WORKBENCH_BLOCK_ID;
	else if (station_id == static_cast<uint32_t>(
			MinecraftRecipeCatalog::FURNACE_STATION_ID))
		wanted_block = VOXEL_GENERATOR_FURNACE_BLOCK_ID;
	else
		return (false);
	for (int32_t dy = -REACH; dy <= REACH; ++dy)
	{
		for (int32_t dz = -REACH; dz <= REACH; ++dz)
		{
			for (int32_t dx = -REACH; dx <= REACH; ++dx)
			{
				const int32_t block_x = center_x + dx;
				const int32_t block_y = center_y + dy;
				const int32_t block_z = center_z + dz;
				uint32_t block_id = GAME_VOXEL_AIR_BLOCK;
				const double distance = static_cast<double>(dx * dx + dy * dy
					+ dz * dz);

				if (block_y < 0 || block_y >= GAME_VOXEL_CHUNK_HEIGHT
					|| distance >= best_distance
					|| !this->world_.block_id_at(block_x, block_y, block_z,
						&block_id)
					|| block_id != wanted_block)
					continue ;
				const WorldChunk *chunk = this->world_.find_chunk(
					WorldCoordinates::floor_divide(block_x,
						GAME_VOXEL_CHUNK_WIDTH),
					WorldCoordinates::floor_divide(block_z,
						GAME_VOXEL_CHUNK_DEPTH));
				if (chunk == nullptr || chunk->voxel_revision == 0U
					|| !this->processing_station_authorizer_(station_id,
						block_x, block_y, block_z, chunk->voxel_revision,
						this->camera_.x, this->camera_.y, this->camera_.z,
						this->processing_station_authorizer_user_data_))
					continue ;
				best_distance = distance;
				*x_out = block_x;
				*y_out = block_y;
				*z_out = block_z;
				*revision_out = chunk->voxel_revision;
				found = true;
			}
		}
	}
	return (found);
}

int32_t GameSession::build_inventory_screen(
	InventoryScreenModel &model_out) noexcept
{
	std::vector<game_inventory_item_snapshot> equipment;
	int32_t station_x = 0;
	int32_t station_y = 0;
	int32_t station_z = 0;
	uint64_t station_revision = 0U;
	int32_t result;

	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	result = game_session_snapshot_equipment(this->player_character_,
		equipment);
	if (result != FT_ERR_SUCCESS)
		return (result);
	const bool workbench = this->find_nearby_station(
		static_cast<uint32_t>(MinecraftRecipeCatalog::WORKBENCH_STATION_ID),
		&station_x, &station_y, &station_z, &station_revision);
	result = InventoryScreenBuilder::build(this->recipe_catalog_,
		this->item_catalog_, this->player_character_.get_inventory(),
		equipment, workbench, this->selected_block_id_, model_out);
	if (result != FT_ERR_SUCCESS)
		return (result);
	const char *debug_open = std::getenv("FT_VOX_DEBUG_OPEN");
	if (this->crafting_table_open_ && !workbench
		&& (debug_open == nullptr || std::strcmp(debug_open, "table") != 0))
		this->crafting_table_open_ = false;
	this->sync_inventory_layout();
	this->hotbar_.set_grid_width(this->crafting_table_open_ ? 3 : 2);
	model_out.layout = this->hotbar_;
	model_out.crafting_table = this->crafting_table_open_;
	model_out.result = {0, 0};
	{
		int32_t cells[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
		CraftingGrid::Match match = {};
		for (int index = 0; index < 9; ++index)
			cells[index] = this->hotbar_.grid(index).item_id;
		if (this->crafting_grid_.match(cells, this->hotbar_.grid_width(), &match))
			model_out.result = {match.output_item_id, match.output_quantity};
	}
	/* Icons and armour slots for everything the screen can show. */
	std::vector<int32_t> shown;
	for (int index = 0; index < InventoryLayout::SLOT_COUNT; ++index)
		shown.push_back(this->hotbar_.slot(index).item_id);
	for (int index = 0; index < InventoryLayout::GRID_SIZE; ++index)
		shown.push_back(this->hotbar_.grid(index).item_id);
	shown.push_back(this->hotbar_.cursor().item_id);
	shown.push_back(model_out.result.item_id);
	for (const InventoryScreenEquipment &worn : model_out.equipment)
		shown.push_back(worn.item_id);
	for (const int32_t item_id : shown)
	{
		uint32_t block_id = GAME_VOXEL_AIR_BLOCK;
		MinecraftEquipmentRule rule = {};
		if (item_id <= 0 || model_out.display_blocks.count(item_id) != 0U)
			continue ;
		if (this->item_catalog_.resolve_display_block(item_id, &block_id)
			!= FT_ERR_SUCCESS)
			block_id = GAME_VOXEL_AIR_BLOCK;
		model_out.display_blocks[item_id] = block_id;
		if (this->item_catalog_.resolve_equipment_rule(item_id, &rule)
			== FT_ERR_SUCCESS)
			model_out.wearable[item_id] = static_cast<uint32_t>(rule.slot);
	}
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::craft_from_grid(InventoryLayout &layout, bool all)
{
	int crafted = 0;

	/* Shift-click crafts until the grid runs out or the inventory is
	 * full, as in Minecraft; a click crafts once onto the cursor. */
	for (int round = 0; round < 64; ++round)
	{
		int32_t cells[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
		CraftingGrid::Match match = {};
		for (int index = 0; index < 9; ++index)
			cells[index] = layout.grid(index).item_id;
		if (!this->crafting_grid_.match(cells, layout.grid_width(), &match))
			break ;
		const ItemStack cursor = layout.cursor();
		if (!all && !cursor.empty() && (cursor.item_id != match.output_item_id
				|| cursor.count + match.output_quantity
					> layout.max_stack(match.output_item_id)))
			break ;
		/* Every recipe can be made in Minecraft without unlocking it. */
		ft_bool known = FT_FALSE;
		if (this->recipe_catalog_.is_recipe_known(match.recipe_id, &known)
				== FT_ERR_SUCCESS && known != FT_TRUE)
			(void)this->recipe_catalog_.unlock_recipe(match.recipe_id,
				0x4752494400000000ULL | match.recipe_id, &known);
		uint64_t revision = 0U;
		uint64_t request_id = 0U;
		MinecraftCraftActionResult craft_result = {};
		int32_t result = this->player_character_.get_inventory().get_revision(
			&revision);
		if (result == FT_ERR_SUCCESS)
			result = this->transaction_journal_.next_request_id(
				WorldItemCraftTransaction::journal_scope(), &request_id);
		if (result != FT_ERR_SUCCESS)
			return (crafted > 0 ? FT_ERR_SUCCESS : result);
		if (match.station_id == static_cast<uint32_t>(
				MinecraftRecipeCatalog::HAND_STATION_ID))
			result = this->craft_hand_recipe(request_id, match.recipe_id, 1,
				revision, &craft_result);
		else
		{
			int32_t station_x = 0;
			int32_t station_y = 0;
			int32_t station_z = 0;
			uint64_t station_revision = 0U;
			if (!this->find_nearby_station(match.station_id, &station_x,
					&station_y, &station_z, &station_revision))
				return (crafted > 0 ? FT_ERR_SUCCESS : FT_ERR_PERMISSION_DENIED);
			result = this->craft_station_recipe(request_id, match.recipe_id, 1,
				revision, match.station_id, station_x, station_y, station_z,
				station_revision, &craft_result);
		}
		if (result != FT_ERR_SUCCESS)
			return (crafted > 0 ? FT_ERR_SUCCESS : result);
		layout.consume_grid();
		if (all)
		{
			if (layout.add_from_result(match.output_item_id,
					match.output_quantity) > 0)
				all = false;
		}
		else
			layout.set_cursor({match.output_item_id,
				(cursor.empty() ? 0 : cursor.count) + match.output_quantity});
		++crafted;
		if (!all)
			break ;
	}
	return (crafted > 0 ? FT_ERR_SUCCESS : FT_ERR_NOT_FOUND);
}

int32_t GameSession::apply_inventory_request(
	const InventoryScreenRequest &request) noexcept
{
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	uint64_t inventory_revision = 0U;
	uint64_t request_id = 0U;
	int32_t result;

	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (request.kind == InventoryScreenRequest::NONE)
		return (FT_ERR_SUCCESS);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (request.kind == InventoryScreenRequest::LAYOUT
		|| request.kind == InventoryScreenRequest::CLOSE
		|| request.kind == InventoryScreenRequest::CRAFT_RESULT
		|| request.kind == InventoryScreenRequest::EQUIP_CURSOR
		|| request.kind == InventoryScreenRequest::UNEQUIP_TO_CURSOR)
	{
		/* The screen only moves items around: it must hold exactly what
		 * the player owns, or its copy is out of date. */
		InventoryLayout layout = request.layout;
		this->sync_inventory_layout();
		if (layout.totals() != this->hotbar_.totals())
			return (FT_ERR_INVALID_STATE);
		layout.set_max_stack(this->hotbar_.max_stack_function());
		result = FT_ERR_SUCCESS;
		if (request.kind == InventoryScreenRequest::CLOSE)
		{
			/* What does not fit stays owned and comes back into view when
			 * room frees up. */
			(void)layout.return_grid_and_cursor();
			this->crafting_table_open_ = false;
			layout.set_grid_width(2);
		}
		else if (request.kind == InventoryScreenRequest::CRAFT_RESULT)
			result = this->craft_from_grid(layout, request.shift);
		else if (request.kind == InventoryScreenRequest::EQUIP_CURSOR)
		{
			const ItemStack cursor = layout.cursor();
			MinecraftEquipmentRule rule = {};
			if (this->item_catalog_.resolve_equipment_rule(cursor.item_id, &rule)
					!= FT_ERR_SUCCESS
				|| static_cast<uint32_t>(rule.slot) != request.equipment_slot)
				return (FT_ERR_INVALID_ARGUMENT);
			ft_sharedptr<game_item> worn_before;
			const int32_t game_slot = request.equipment_slot
				== MINECRAFT_EQUIPMENT_OFF_HAND ? EQUIP_OFF_HAND
				: request.equipment_slot == MINECRAFT_EQUIPMENT_HEAD ? EQUIP_HEAD
				: request.equipment_slot == MINECRAFT_EQUIPMENT_CHEST ? EQUIP_CHEST
				: request.equipment_slot == MINECRAFT_EQUIPMENT_LEGS ? EQUIP_LEGS
				: EQUIP_FEET;
			int32_t worn_id = 0;
			if (this->player_character_.read_equipped_item(game_slot, worn_before)
					== FT_ERR_SUCCESS && worn_before)
				worn_id = worn_before->get_item_id();
			/* Wearing swaps with what was worn there, which goes onto the
			 * cursor, as in Minecraft. */
			if (worn_id != 0)
				result = this->unequip_item(request.equipment_slot);
			if (result == FT_ERR_SUCCESS)
				result = this->equip_item(cursor.item_id, request.equipment_slot);
			if (result == FT_ERR_SUCCESS)
				layout.set_cursor(worn_id != 0 ? ItemStack{worn_id, 1}
					: ItemStack{cursor.item_id, cursor.count - 1});
		}
		else if (request.kind == InventoryScreenRequest::UNEQUIP_TO_CURSOR)
		{
			ft_sharedptr<game_item> worn_before;
			std::vector<game_inventory_item_snapshot> worn;
			int32_t worn_id = 0;
			if (game_session_snapshot_equipment(this->player_character_, worn)
				== FT_ERR_SUCCESS)
				for (const game_inventory_item_snapshot &item : worn)
					if (InventoryScreenBuilder::equipment_slot_for_game_slot(
							item.slot) == request.equipment_slot)
						worn_id = item.item_id;
			if (worn_id == 0)
				return (FT_ERR_NOT_FOUND);
			result = this->unequip_item(request.equipment_slot);
			if (result == FT_ERR_SUCCESS)
				layout.set_cursor({worn_id, 1});
		}
		/* The game now owns what the transactions left; keep the
		 * arrangement and reconcile the amounts. */
		this->hotbar_ = layout;
		this->hotbar_inventory_revision_ = UINT64_MAX;
		this->hotbar_held_item_ = -1;
		this->sync_inventory_layout();
		return (result);
	}
	if (request.kind == InventoryScreenRequest::SELECT_BLOCK)
	{
		MinecraftBlockItemRule rule = {};

		result = this->item_catalog_.resolve_block_item_rule(request.block_id,
			&rule);
		if (result != FT_ERR_SUCCESS)
			return (result);
		this->selected_block_id_ = request.block_id;
		return (FT_ERR_SUCCESS);
	}
	result = this->player_character_.get_inventory().get_revision(
		&inventory_revision);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (request.kind == InventoryScreenRequest::CRAFT)
	{
		MinecraftCraftActionResult craft_result = {};
		int32_t station_x = 0;
		int32_t station_y = 0;
		int32_t station_z = 0;
		uint64_t station_revision = 0U;

		result = this->transaction_journal_.next_request_id(
			WorldItemCraftTransaction::journal_scope(), &request_id);
		if (result != FT_ERR_SUCCESS)
			return (result);
		if (request.station_id == static_cast<uint32_t>(
				MinecraftRecipeCatalog::HAND_STATION_ID))
			return (this->craft_hand_recipe(request_id, request.recipe_id, 1,
				inventory_revision, &craft_result));
		if (!this->find_nearby_station(request.station_id, &station_x,
				&station_y, &station_z, &station_revision))
			return (FT_ERR_PERMISSION_DENIED);
		return (this->craft_station_recipe(request_id, request.recipe_id, 1,
			inventory_revision, request.station_id, station_x, station_y,
			station_z, station_revision, &craft_result));
	}
	result = this->transaction_journal_.next_request_id(
		WorldEquipmentLoadoutTransaction::journal_scope(), &request_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (request.kind == InventoryScreenRequest::EQUIP)
		return (WorldEquipmentLoadoutTransaction::equip(
			this->world_item_save_path_, this->player_character_,
			this->item_catalog_, this->transaction_journal_, request_id,
			request.inventory_slot, inventory_revision,
			request.equipment_slot, &snapshot_writer));
	if (request.kind == InventoryScreenRequest::UNEQUIP)
		return (WorldEquipmentLoadoutTransaction::unequip(
			this->world_item_save_path_, this->player_character_,
			this->item_catalog_, this->transaction_journal_, request_id,
			inventory_revision, request.equipment_slot, &snapshot_writer));
	return (FT_ERR_INVALID_ARGUMENT);
}

int32_t GameSession::unequip_equipment_item(uint64_t authenticated_actor_id,
	uint64_t request_id,
	uint64_t expected_inventory_revision, uint32_t equipment_slot) noexcept
{
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (authenticated_actor_id == 0U
		|| this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	if (request_id == 0U || expected_inventory_revision == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (!this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	return (WorldEquipmentLoadoutTransaction::unequip(
		this->world_item_save_path_, this->player_character_,
		this->item_catalog_, this->transaction_journal_, request_id,
		authenticated_actor_id, expected_inventory_revision, equipment_slot,
		&snapshot_writer,
		&GameSession::authenticated_actor_precommit_authorizer_callback,
		this));
}

int32_t GameSession::repair_equipment(uint64_t authenticated_actor_id,
	uint64_t request_id,
	int32_t equipment_slot, uint64_t expected_inventory_revision,
	int32_t station_x, int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision) noexcept
{
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (authenticated_actor_id == 0U
		|| this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	if (request_id == 0U || equipment_slot < 0
		|| expected_inventory_revision == 0U
		|| expected_station_revision == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	GameTransactionJournal::Record existing = {};
	if (!this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_)
		|| this->actor_processing_station_authorizer_ == nullptr
		|| !this->actor_processing_station_authorizer_(authenticated_actor_id,
			static_cast<uint32_t>(MinecraftRecipeCatalog::WORKBENCH_STATION_ID),
			station_x, station_y, station_z, expected_station_revision,
			this->actor_processing_station_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	const World::WorldRevision revision = this->world_.world_revision();
	if (revision.pending || revision.regenerating)
		return (FT_ERR_INVALID_OPERATION);
	uint32_t station_block_id = GAME_VOXEL_AIR_BLOCK;
	if (!this->world_.block_id_at(station_x, station_y, station_z,
			&station_block_id)
		|| station_block_id != VOXEL_GENERATOR_WORKBENCH_BLOCK_ID)
		return (FT_ERR_PERMISSION_DENIED);
	const int32_t chunk_x = WorldCoordinates::floor_divide(station_x,
		GAME_VOXEL_CHUNK_WIDTH);
	const int32_t chunk_z = WorldCoordinates::floor_divide(station_z,
		GAME_VOXEL_CHUNK_DEPTH);
	const WorldChunk *station_chunk = this->world_.find_chunk(chunk_x, chunk_z);
	if (station_chunk == nullptr
		|| station_chunk->voxel_revision != expected_station_revision)
		return (FT_ERR_INVALID_STATE);
	int32_t existing_result = this->transaction_journal_.find(
		WorldEquipmentRepairTransaction::journal_scope(), request_id, &existing);
	if (existing_result == FT_ERR_SUCCESS)
		return (WorldEquipmentRepairTransaction::execute(
			this->world_item_save_path_, this->player_character_,
			this->item_catalog_, this->transaction_journal_, request_id,
			authenticated_actor_id, equipment_slot,
			expected_inventory_revision, station_x, station_y,
			station_z, expected_station_revision, &snapshot_writer,
			&GameSession::equipment_repair_precommit_authorizer_callback,
			this));
	if (existing_result != FT_ERR_NOT_FOUND)
		return (existing_result);
	if (!this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_)
		|| !this->actor_processing_station_authorizer_(authenticated_actor_id,
			static_cast<uint32_t>(MinecraftRecipeCatalog::WORKBENCH_STATION_ID),
			station_x, station_y, station_z, expected_station_revision,
			this->actor_processing_station_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	return (WorldEquipmentRepairTransaction::execute(
		this->world_item_save_path_, this->player_character_, this->item_catalog_,
		this->transaction_journal_, request_id, authenticated_actor_id,
		equipment_slot,
		expected_inventory_revision, station_x, station_y, station_z,
		expected_station_revision, &snapshot_writer,
		&GameSession::equipment_repair_precommit_authorizer_callback,
		this));
}

int32_t GameSession::query_equipment_repair(
	uint64_t authenticated_actor_id, int32_t equipment_slot,
	uint64_t expected_inventory_revision, int32_t station_x,
	int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision,
	MinecraftEquipmentRepairQuote *quote_out) const noexcept
{
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (authenticated_actor_id == 0U
		|| this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	if (quote_out == nullptr || equipment_slot < 0
		|| expected_inventory_revision == 0U || expected_station_revision == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	if (this->actor_processing_station_authorizer_ == nullptr
		|| !this->actor_processing_station_authorizer_(authenticated_actor_id,
			static_cast<uint32_t>(MinecraftRecipeCatalog::WORKBENCH_STATION_ID),
			station_x, station_y, station_z, expected_station_revision,
			this->actor_processing_station_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	uint32_t block_id = GAME_VOXEL_AIR_BLOCK;
	if (!this->world_.block_id_at(station_x, station_y, station_z, &block_id)
		|| block_id != VOXEL_GENERATOR_WORKBENCH_BLOCK_ID)
		return (FT_ERR_PERMISSION_DENIED);
	const int32_t chunk_x = WorldCoordinates::floor_divide(station_x,
		GAME_VOXEL_CHUNK_WIDTH);
	const int32_t chunk_z = WorldCoordinates::floor_divide(station_z,
		GAME_VOXEL_CHUNK_DEPTH);
	const WorldChunk *chunk = this->world_.find_chunk(chunk_x, chunk_z);
	if (chunk == nullptr || chunk->voxel_revision != expected_station_revision)
		return (FT_ERR_INVALID_STATE);
	game_inventory_snapshot inventory = {};
	int32_t result = this->player_character_.get_inventory().get_snapshot(
		inventory);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (inventory.revision != expected_inventory_revision)
		return (FT_ERR_INVALID_STATE);
	std::vector<game_inventory_item_snapshot>::const_iterator equipment =
		std::find_if(inventory.items.begin(), inventory.items.end(),
			[equipment_slot](const game_inventory_item_snapshot &item)
			{ return (item.slot == equipment_slot); });
	if (equipment == inventory.items.end())
		return (FT_ERR_NOT_FOUND);
	if (equipment->instance_id == 0U || equipment->stack_size != 1
		|| equipment->max_stack != 1)
		return (FT_ERR_INVALID_STATE);
	MinecraftEquipmentRepairQuote quote = {};
	quote.equipment_slot = equipment_slot;
	quote.equipment_item_id = equipment->item_id;
	quote.equipment_instance_id = equipment->instance_id;
	quote.inventory_revision = inventory.revision;
	result = this->item_catalog_.query_equipment_durability(*equipment,
		&quote.current_durability, &quote.maximum_durability);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = this->item_catalog_.resolve_equipment_repair_cost(
		equipment->item_id, &quote.material_item_id,
		&quote.material_quantity);
	if (result != FT_ERR_SUCCESS)
		return (result);
	uint64_t available_material = 0U;
	for (const game_inventory_item_snapshot &item : inventory.items)
		if (item.item_id == quote.material_item_id && item.instance_id == 0U
			&& item.stack_size > 0 && item.max_stack > 1)
		available_material += static_cast<uint32_t>(item.stack_size);
	quote.material_quantity_available = static_cast<int32_t>(
		std::min<uint64_t>(available_material,
			static_cast<uint64_t>(std::numeric_limits<int32_t>::max())));
	quote.repairable = quote.equipment_instance_id != 0U
		&& quote.current_durability < quote.maximum_durability
		&& quote.material_quantity_available >= quote.material_quantity;
	if (!this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_)
		|| !this->actor_processing_station_authorizer_(authenticated_actor_id,
			static_cast<uint32_t>(MinecraftRecipeCatalog::WORKBENCH_STATION_ID),
			station_x, station_y, station_z, expected_station_revision,
			this->actor_processing_station_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	chunk = this->world_.find_chunk(chunk_x, chunk_z);
	if (chunk == nullptr || chunk->voxel_revision != expected_station_revision)
		return (FT_ERR_INVALID_STATE);
	*quote_out = quote;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::launch_arrow(uint64_t request_id,
	uint64_t expected_inventory_revision, double power) noexcept
{
	return (this->launch_arrow_internal(0U, request_id,
		expected_inventory_revision, power));
}

int32_t GameSession::launch_arrow_for_actor(uint64_t request_id,
	uint64_t authenticated_actor_id,
	uint64_t expected_inventory_revision) noexcept
{
	if (authenticated_actor_id == 0U
		|| this->combat_actor_authorizer_ == nullptr
			|| !this->combat_actor_authorizer_(authenticated_actor_id,
				this->combat_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	return (this->launch_arrow_internal(authenticated_actor_id, request_id,
		expected_inventory_revision));
}

int32_t GameSession::launch_arrow_internal(uint64_t actor_id,
	uint64_t request_id, uint64_t expected_inventory_revision,
	double power) noexcept
{
	if (!std::isfinite(power) || power < 0.05 || power > 1.0)
		return (FT_ERR_INVALID_ARGUMENT);
	if (!this->active_ || !this->player_character_.is_alive())
		return (FT_ERR_INVALID_OPERATION);
	if (this->world_.world_revision().pending
		|| this->world_.world_revision().regenerating)
		return (FT_ERR_INVALID_OPERATION);
	if (expected_inventory_revision == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	double direction_x = 0.0;
	double direction_y = 0.0;
	double direction_z = 0.0;
	PlayerController::camera_forward(this->camera_, &direction_x,
		&direction_y, &direction_z);
	/* The direction's length carries the power of the pull. */
	direction_x *= power;
	direction_y *= power;
	direction_z *= power;
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	return (WorldProjectileLaunchTransaction::launch(
		this->world_item_save_path_, this->player_character_,
		this->world_entities_, this->item_catalog_, this->transaction_journal_,
		actor_id, request_id, expected_inventory_revision,
		this->world_.current_tick, this->camera_.x, this->camera_.y,
		this->camera_.z, direction_x, direction_y, direction_z,
		&snapshot_writer));
}

bool GameSession::bow_in_hand() noexcept
{
	ft_sharedptr<game_item> *bow =
		this->player_character_.get_equipped_item(EQUIP_WEAPON);
	bool has_bow;

	if (bow == nullptr)
		return (false);
	has_bow = *bow
		&& (*bow)->get_item_id() == MinecraftItemCatalog::BOW_ITEM_ID;
	(void)bow->destroy();
	delete bow;
	return (has_bow);
}

void GameSession::update_bow(double delta_seconds) noexcept
{
	const bool in_hand = this->bow_in_hand();
	const bool alive = this->player_character_.get_hit_points() > 0;
	bool can_draw = in_hand && alive
		&& !this->world_.world_revision().pending
		&& !this->world_.world_revision().regenerating;
	BowDraw::Result drawn;

	this->bow_held_ = in_hand && alive;
	if (can_draw && !this->bow_draw_.drawing()
		&& this->player_character_.get_inventory().count_item(
			MinecraftItemCatalog::ARROW_ITEM_ID) <= 0)
		can_draw = false;
	drawn = this->bow_draw_.update(delta_seconds,
		ft_dumb_control_is_down(FT_DUMB_CONTROL_MOUSE_SECONDARY) == FT_TRUE,
		can_draw);
	if (drawn.event == BowDraw::Event::DRAW_STARTED)
		this->game_audio_.bow_draw();
	else if (drawn.event == BowDraw::Event::RELEASED)
	{
		const int32_t result = this->try_launch_equipped_bow(drawn.power);

		if (result == FT_ERR_SUCCESS)
			this->game_audio_.bow_release(static_cast<float>(drawn.power));
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
		else
			std::fprintf(stderr, "[Session] arrow launch failed error=%d\n",
				result);
	#endif
	}
}

int32_t GameSession::step_projectiles(double delta_seconds,
	std::vector<WorldHostileAttackEvent> &hostile_attacks,
	const std::vector<WorldHostileShot> &shots) noexcept
{
	static const double STEP_SECONDS = 0.05;
	static const double SKELETON_ARROW_SPEED = 1.0;
	static const double MAXIMUM_BACKLOG_SECONDS = 0.25;
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	std::vector<WorldProjectileEvent> events;
	WorldProjectileTarget target = {};
	bool state_changed = false;
	int32_t result;

	/* Skeletons draw their bows: each shot becomes an arrow of their own. */
	for (const WorldHostileShot &shot : shots)
	{
		EntityState arrow;
		uint32_t arrow_id = 0U;

		arrow.type = static_cast<uint32_t>(EntityState::Kind::PROJECTILE);
		arrow.position_x = shot.origin_x + shot.direction_x * 0.6;
		arrow.position_y = shot.origin_y + shot.direction_y * 0.6;
		arrow.position_z = shot.origin_z + shot.direction_z * 0.6;
		arrow.velocity_x = shot.direction_x * SKELETON_ARROW_SPEED;
		arrow.velocity_y = shot.direction_y * SKELETON_ARROW_SPEED;
		arrow.velocity_z = shot.direction_z * SKELETON_ARROW_SPEED;
		WorldProjectileSimulation::orientation_for(arrow.velocity_x,
			arrow.velocity_y, arrow.velocity_z, &arrow.orientation_yaw,
			&arrow.orientation_pitch);
		arrow.health = std::max(1, shot.damage);
		arrow.tick = this->world_.current_tick;
		/* A full store only means this one is not shot. */
		(void)this->world_entities_.spawn(arrow,
			WorldProjectileSimulation::hostile_owner_for(
				shot.shooter_entity_id), &arrow_id);
		this->game_audio_.hostile_attack(shot.origin_x, shot.origin_y,
			shot.origin_z, true, static_cast<uint32_t>(
				EntityState::Kind::SKELETON), shot.damage);
	}
	if (std::isfinite(delta_seconds) && delta_seconds > 0.0)
		this->projectile_accumulator_ = std::min(MAXIMUM_BACKLOG_SECONDS
				+ STEP_SECONDS, this->projectile_accumulator_ + delta_seconds);
	if (this->projectile_accumulator_ < STEP_SECONDS)
		return (FT_ERR_SUCCESS);
	this->projectile_accumulator_ -= STEP_SECONDS;
	target.feet_x = this->camera_.x;
	target.feet_y = this->camera_.y - PlayerGeometry::PLAYER_EYE_HEIGHT;
	target.feet_z = this->camera_.z;
	target.alive = this->player_character_.get_hit_points() > 0;
	result = WorldProjectileSimulation::tick(this->world_,
		this->world_entities_, this->world_spawners_, this->world_items_,
		this->item_catalog_, this->world_.current_tick, &snapshot_writer,
		&state_changed, &target, &events);
	if (result != FT_ERR_SUCCESS)
		return (result);
	ProjectileClock::mark_step();
	for (const WorldProjectileEvent &event : events)
	{
		if (event.kind == WorldProjectileEvent::HIT_MOB)
			this->game_audio_.arrow_hit_mob(event.x, event.y, event.z,
				event.lethal);
		else if (event.kind == WorldProjectileEvent::HIT_BLOCK)
			this->game_audio_.arrow_hit_block(event.x, event.y, event.z);
		else if (event.kind == WorldProjectileEvent::HIT_PLAYER)
		{
			WorldHostileAttackEvent attack = {};
			WorldEntitySnapshot shooter = {};

			attack.hostile_entity_id = event.shooter_entity_id;
			attack.damage = std::max(1, event.damage);
			attack.source_x = event.x;
			attack.source_z = event.z;
			/* Shields care where the arrow came from: the skeleton's side. */
			if (event.shooter_entity_id != 0U && this->world_entities_.get(
					event.shooter_entity_id, &shooter) == FT_ERR_SUCCESS)
			{
				attack.source_x = shooter.state.position_x;
				attack.source_z = shooter.state.position_z;
			}
			attack.ranged = true;
			hostile_attacks.push_back(attack);
		}
	}
	return (FT_ERR_SUCCESS);
}

void GameSession::play_mob_ambience(double delta_seconds) noexcept
{
	static const double INTERVAL = 1.0;
	static const double RANGE = 28.0;
	std::vector<WorldEntitySnapshot> nearby;
	std::set<uint32_t> fusing_now;

	if (!(delta_seconds > 0.0))
		return ;
	this->mob_ambience_timer_ += delta_seconds;
	if (this->mob_ambience_timer_ < INTERVAL)
		return ;
	this->mob_ambience_timer_ = 0.0;
	if (this->world_entities_.query_radius(this->camera_.x, this->camera_.y,
			this->camera_.z, RANGE, 64U, nearby) != FT_ERR_SUCCESS)
		return ;
	for (const WorldEntitySnapshot &snapshot : nearby)
	{
		const EntityState &state = snapshot.state;

		if (state.health <= 0)
			continue ;
		this->mob_ambience_state_ = this->mob_ambience_state_ * 1664525U
			+ 1013904223U + state.id;
		if (state.type == static_cast<uint32_t>(EntityState::Kind::CREEPER)
			&& state.action_state == static_cast<uint32_t>(
				EntityState::ActionState::ATTACKING))
		{
			fusing_now.insert(state.id);
			if (this->fusing_creepers_.count(state.id) == 0U)
				this->game_audio_.creeper_fuse(state.position_x,
					state.position_y, state.position_z);
			continue ;
		}
		/* A zombie groans about every ten seconds, a spider hisses less. */
		if ((state.type == static_cast<uint32_t>(EntityState::Kind::ZOMBIE)
				&& (this->mob_ambience_state_ >> 16U) % 10U == 0U)
			|| (state.type == static_cast<uint32_t>(EntityState::Kind::SPIDER)
				&& (this->mob_ambience_state_ >> 16U) % 16U == 0U))
			this->game_audio_.mob_ambient(state.type, state.position_x,
				state.position_y, state.position_z);
	}
	this->fusing_creepers_.swap(fusing_now);
}

int32_t GameSession::try_open_trade() noexcept
{
	static const double REACH = 3.5;
	std::vector<WorldEntitySnapshot> nearby;
	double direction_x = 0.0;
	double direction_y = 0.0;
	double direction_z = 0.0;
	double nearest = REACH;
	uint32_t target_id = 0U;
	int32_t result = this->world_entities_.query_radius(this->camera_.x,
		this->camera_.y, this->camera_.z, REACH + 1.5, 64U, nearby);

	if (result != FT_ERR_SUCCESS)
		return (result);
	PlayerController::camera_forward(this->camera_, &direction_x,
		&direction_y, &direction_z);
	for (const WorldEntitySnapshot &candidate : nearby)
	{
		const double offset_x = candidate.state.position_x - this->camera_.x;
		const double offset_y = candidate.state.position_y + 1.0
			- this->camera_.y;
		const double offset_z = candidate.state.position_z - this->camera_.z;
		const double projection = offset_x * direction_x
			+ offset_y * direction_y + offset_z * direction_z;
		const double offset_squared = offset_x * offset_x + offset_y * offset_y
			+ offset_z * offset_z;

		if (!VillagerSimulation::is_villager(candidate.state.type)
			|| candidate.state.health <= 0
			|| !(projection > 0.0 && projection < nearest)
			|| std::max(0.0, offset_squared - projection * projection) > 0.49)
			continue ;
		nearest = projection;
		target_id = candidate.state.id;
	}
	if (target_id == 0U)
		return (FT_ERR_NOT_FOUND);
	if (nearest > 0.4)
	{
		int32_t block_x = 0;
		int32_t block_y = 0;
		int32_t block_z = 0;
		const int32_t ray_result = this->world_.raycast_solid(this->camera_.x,
			this->camera_.y, this->camera_.z, direction_x, direction_y,
			direction_z, nearest - 0.4, &block_x, &block_y, &block_z);

		if (ray_result == FT_ERR_SUCCESS)
			return (FT_ERR_NOT_FOUND);
	}
	this->trade_villager_id_ = target_id;
	return (FT_ERR_SUCCESS);
}

void GameSession::close_trade() noexcept
{
	this->trade_villager_id_ = 0U;
	this->trade_open_ = false;
}

int32_t GameSession::build_trade_screen(TradeScreenModel &model_out) noexcept
{
	static const double TALK_DISTANCE = 6.0;
	TradeScreenModel staged = {};
	WorldEntitySnapshot villager = {};
	std::vector<VillagerTrade> offers;
	int32_t result;

	if (!this->active_ || this->trade_villager_id_ == 0U)
		return (FT_ERR_INVALID_OPERATION);
	result = this->world_entities_.get(this->trade_villager_id_, &villager);
	if (result != FT_ERR_SUCCESS || villager.state.health <= 0
		|| !VillagerSimulation::is_villager(villager.state.type)
		|| std::hypot(villager.state.position_x - this->camera_.x,
			villager.state.position_z - this->camera_.z) > TALK_DISTANCE)
		return (FT_ERR_NOT_FOUND);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	staged.villager_id = villager.state.id;
	staged.trade = VillagerSimulation::trade_of(villager.state.id);
	staged.emeralds = this->player_character_.get_inventory().count_item(
		MinecraftItemCatalog::EMERALD_MATERIAL_ITEM_ID);
	try
	{
		VillagerTrades::offers_for(staged.trade, &offers);
		for (const VillagerTrade &offer : offers)
		{
			TradeScreenOffer row = {};

			row.give_item = offer.give_item;
			row.give_quantity = offer.give_quantity;
			row.get_item = offer.get_item;
			row.get_quantity = offer.get_quantity;
			row.have = this->player_character_.get_inventory().count_item(
				offer.give_item);
			row.affordable = row.have >= offer.give_quantity;
			staged.offers.push_back(row);
		}
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	model_out = std::move(staged);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::apply_trade_request(
	const TradeScreenRequest &request) noexcept
{
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	TradeScreenModel model = {};
	game_inventory_snapshot before = {};
	int32_t result;

	if (request.kind != TradeScreenRequest::BUY)
		return (FT_ERR_SUCCESS);
	result = this->build_trade_screen(model);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (request.offer_index < 0
		|| static_cast<std::size_t>(request.offer_index) >= model.offers.size())
		return (FT_ERR_INVALID_ARGUMENT);
	const TradeScreenOffer &offer = model.offers[static_cast<std::size_t>(
		request.offer_index)];
	if (!offer.affordable)
	{
		this->game_audio_.trade_result(false);
		return (FT_ERR_NOT_FOUND);
	}
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	game_inventory &inventory = this->player_character_.get_inventory();

	result = inventory.get_snapshot(before);
	this->trade_request_counter_ += 1U;
	if (result == FT_ERR_SUCCESS)
	{
		const VillagerTrade deal = {offer.give_item, offer.give_quantity,
			offer.get_item, offer.get_quantity};

		result = VillagerTrades::execute(inventory, this->item_catalog_, deal,
			this->trade_request_counter_);
	}
	if (result == FT_ERR_SUCCESS)
		result = snapshot_writer.save();
	if (result != FT_ERR_SUCCESS)
	{
		/* All or nothing: put the inventory back as it was. */
		(void)inventory.restore_snapshot(before);
		this->game_audio_.trade_result(false);
		return (result);
	}
	this->game_audio_.trade_result(true);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::try_launch_equipped_bow(double power) noexcept
{
	if (!this->bow_in_hand())
		return (FT_ERR_NOT_FOUND);
	uint64_t inventory_revision = 0U;
	int32_t result = this->player_character_.get_inventory().get_revision(
		&inventory_revision);
	uint64_t request_id = 0U;
	if (result == FT_ERR_SUCCESS)
		result = this->transaction_journal_.next_request_id(
			WorldProjectileLaunchTransaction::journal_scope(0U), &request_id);
	if (result == FT_ERR_SUCCESS)
		result = this->launch_arrow(request_id, inventory_revision, power);
	return (result);
}

int32_t GameSession::attack_entity(uint64_t request_id,
	uint32_t target_entity_id, uint64_t expected_entity_revision,
	MinecraftCombatActionResult *result_out) noexcept
{
	return (this->attack_entity_internal(0U, request_id, target_entity_id,
		expected_entity_revision, result_out));
}

int32_t GameSession::attack_entity_for_actor(uint64_t request_id,
	uint64_t authenticated_actor_id, uint32_t target_entity_id,
	uint64_t expected_entity_revision,
	MinecraftCombatActionResult *result_out) noexcept
{
	if (authenticated_actor_id == 0U
		|| this->combat_actor_authorizer_ == nullptr
		|| !this->combat_actor_authorizer_(authenticated_actor_id,
			this->combat_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	return (this->attack_entity_internal(authenticated_actor_id, request_id,
		target_entity_id, expected_entity_revision, result_out));
}

int32_t GameSession::attack_entity_internal(uint64_t actor_id,
	uint64_t request_id,
	uint32_t target_entity_id, uint64_t expected_entity_revision,
	MinecraftCombatActionResult *result_out) noexcept
{
	static const uint64_t attack_scope_salt = 0x4D454C4545415454ULL;
	static const uint32_t attack_type = 16U;
	static const uint32_t attack_version = 2U;
	static const uint32_t attack_payload_size = 68U;
	uint64_t attack_scope = attack_scope_salt ^ actor_id;
	GameTransactionJournal::Record existing = {};
	WorldEntitySnapshot target_before = {};
	WorldEntitySnapshot target_after = {};
	std::vector<MinecraftLootDrop> lethal_drops;
	std::vector<uint8_t> entities_before;
	std::vector<uint8_t> world_items_before;
	std::vector<uint8_t> journal_before;
	std::vector<uint8_t> payload;
	uint64_t sequence = 0U;
	bool replayed = false;
	int32_t old_modifier_id = 0;
	int32_t old_modifier_value = 0;
	uint32_t mob_loot_table_id = 0U;
	bool lethal_untracked_mob = false;
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (attack_scope == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	if (request_id == 0U || target_entity_id == 0U
		|| expected_entity_revision == 0U
		|| expected_entity_revision == UINT64_MAX || result_out == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	if (this->world_.world_revision().pending
		|| this->world_.world_revision().regenerating)
		return (FT_ERR_INVALID_OPERATION);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	int32_t result = this->transaction_journal_.find(attack_scope, request_id,
		&existing);
	if (result == FT_ERR_SUCCESS)
	{
		const uint32_t payload_version = existing.payload.size() >= 8U
			? game_session_read_u32(existing.payload, 4U) : 0U;
		const bool valid_payload =
			(payload_version == 1U && existing.payload.size() == 60U)
			|| (payload_version == attack_version
				&& existing.payload.size() == attack_payload_size);
		if (existing.transaction_type != attack_type
			|| existing.state != GameTransactionJournal::COMMITTED
			|| !valid_payload
			|| existing.payload[0] != 'G' || existing.payload[1] != 'A'
			|| existing.payload[2] != 'T' || existing.payload[3] != 'K'
			|| game_session_read_u64(existing.payload, 8U) != request_id
			|| game_session_read_u32(existing.payload, 16U) != target_entity_id
			|| game_session_read_u64(existing.payload, 20U)
				!= expected_entity_revision)
			return (FT_ERR_INVALID_ARGUMENT);
		MinecraftCombatActionResult replay_result = {};
		replay_result.request_id = request_id;
		replay_result.target_entity_id = target_entity_id;
		replay_result.target_revision = game_session_read_u64(
			existing.payload, 48U);
		replay_result.target_health = game_session_read_i32(
			existing.payload, 44U);
		replay_result.damage = game_session_read_u32(existing.payload, 40U);
		replay_result.lethal = game_session_read_u32(existing.payload, 56U) != 0U;
		replay_result.replayed = true;
		*result_out = replay_result;
		return (FT_ERR_SUCCESS);
	}
	if (result != FT_ERR_NOT_FOUND)
		return (result);
	GameTransactionJournal::Record latest_attack = {};
	result = this->transaction_journal_.latest(attack_scope, attack_type,
		&latest_attack);
	if (result == FT_ERR_SUCCESS)
	{
		if (latest_attack.state != GameTransactionJournal::COMMITTED
			|| latest_attack.payload.size() < 60U
			|| latest_attack.payload[0] != 'G'
			|| latest_attack.payload[1] != 'A'
			|| latest_attack.payload[2] != 'T'
			|| latest_attack.payload[3] != 'K')
			return (FT_ERR_INVALID_STATE);
		const uint32_t latest_version = game_session_read_u32(
			latest_attack.payload, 4U);
		if (latest_version == attack_version
			&& latest_attack.payload.size() == attack_payload_size)
		{
			const uint64_t last_attack_tick = game_session_read_u64(
				latest_attack.payload, 60U);
			const uint64_t restored_cooldown_tick = last_attack_tick
				> UINT64_MAX - this->melee_attack_interval_ticks_ ? UINT64_MAX
				: last_attack_tick + this->melee_attack_interval_ticks_;
			if (restored_cooldown_tick > this->next_melee_attack_tick_)
				this->next_melee_attack_tick_ = restored_cooldown_tick;
		}
		else if (latest_version != 1U || latest_attack.payload.size() != 60U)
			return (FT_ERR_INVALID_STATE);
	}
	else if (result != FT_ERR_NOT_FOUND)
		return (result);
	if (!this->player_character_.is_alive())
		return (FT_ERR_INVALID_OPERATION);
	if (this->world_.current_tick < this->next_melee_attack_tick_)
		return (FT_ERR_INVALID_OPERATION);
	result = this->world_entities_.get(target_entity_id, &target_before);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (std::floor(target_before.state.position_x)
			< static_cast<double>(std::numeric_limits<int32_t>::min())
		|| std::floor(target_before.state.position_x)
			> static_cast<double>(std::numeric_limits<int32_t>::max())
		|| std::floor(target_before.state.position_z)
			< static_cast<double>(std::numeric_limits<int32_t>::min())
		|| std::floor(target_before.state.position_z)
			> static_cast<double>(std::numeric_limits<int32_t>::max()))
		return (FT_ERR_INVALID_STATE);
	const int32_t target_chunk_x = WorldCoordinates::floor_divide(
		static_cast<int32_t>(std::floor(target_before.state.position_x)),
		GAME_VOXEL_CHUNK_WIDTH);
	const int32_t target_chunk_z = WorldCoordinates::floor_divide(
		static_cast<int32_t>(std::floor(target_before.state.position_z)),
		GAME_VOXEL_CHUNK_DEPTH);
	if (this->world_.revision_barrier_blocks_chunk(target_chunk_x,
		target_chunk_z))
		return (FT_ERR_PERMISSION_DENIED);
	if (target_before.revision != expected_entity_revision
		|| target_before.state.health <= 0
		|| target_before.state.action_state
			== static_cast<uint32_t>(EntityState::ActionState::DEAD))
		return (FT_ERR_INVALID_STATE);
	double direction_x = 0.0;
	double direction_y = 0.0;
	double direction_z = 0.0;
	PlayerController::camera_forward(this->camera_, &direction_x,
		&direction_y, &direction_z);
	const bool hostile = HostileMobSimulation::is_hostile_kind(target_before.state.type);
	double target_distance = 3.5;
	if (hostile)
	{
		if (!HostileMobSimulation::intersect_body(target_before.state,
			this->camera_, direction_x, direction_y, direction_z, target_distance))
			return (FT_ERR_PERMISSION_DENIED);
	}
	else
	{
		const double offset_x = target_before.state.position_x - this->camera_.x;
		const double offset_y = target_before.state.position_y + 0.8 - this->camera_.y;
		const double offset_z = target_before.state.position_z - this->camera_.z;
		target_distance = std::sqrt(offset_x * offset_x
			+ offset_y * offset_y + offset_z * offset_z);
		if (!(target_distance > 0.05 && target_distance <= 3.5))
			return (FT_ERR_PERMISSION_DENIED);
		const double facing_dot = (offset_x * direction_x + offset_y * direction_y
			+ offset_z * direction_z) / target_distance;
		if (facing_dot < 0.573576436351046)
			return (FT_ERR_PERMISSION_DENIED);
		target_distance -= 0.4;
	}
	if (target_distance > 0.0)
	{
		int32_t block_x = 0;
		int32_t block_y = 0;
		int32_t block_z = 0;
		const int32_t ray_result = this->world_.raycast_solid(this->camera_.x,
			this->camera_.y, this->camera_.z, direction_x, direction_y,
			direction_z, target_distance, &block_x, &block_y, &block_z);
		if (ray_result == FT_ERR_SUCCESS)
			return (FT_ERR_PERMISSION_DENIED);
		if (ray_result != FT_ERR_INVALID_ARGUMENT)
			return (ray_result);
	}
	ft_sharedptr<game_item> weapon;
	result = this->player_character_.read_equipped_item(EQUIP_WEAPON, weapon);
	if (result != FT_ERR_SUCCESS)
		return (result);
	int32_t weapon_id = 0;
	uint64_t weapon_instance_id = 0U;
	MinecraftEquipmentRule weapon_rule = {};
	uint32_t current_durability = 0U;
	if (!weapon)
	{
		if (!hostile)
			return (FT_ERR_PERMISSION_DENIED);
		weapon_rule.attack_power = 4U;
	}
	else
	{
		weapon_id = weapon->get_item_id();
		weapon_instance_id = weapon->get_instance_id();
		old_modifier_id = weapon->get_modifier1_id();
		old_modifier_value = weapon->get_modifier1_value();
		result = this->query_main_hand_equipment_rule_cached(*weapon,
			&weapon_rule);
		current_durability = weapon_rule.durability;
		if (result == FT_ERR_SUCCESS
			&& (weapon_rule.slot != MINECRAFT_EQUIPMENT_MAIN_HAND
				|| weapon_rule.attack_power == 0U
				|| weapon_rule.attack_power > static_cast<uint32_t>(INT32_MAX)
				|| weapon_instance_id == 0U))
			result = FT_ERR_INVALID_OPERATION;
		if (result == FT_ERR_SUCCESS && old_modifier_id != 0)
		{
			if (old_modifier_id != MinecraftItemCatalog::EQUIPMENT_DURABILITY_MODIFIER_ID
				|| old_modifier_value < 0
				|| static_cast<uint32_t>(old_modifier_value)
					> weapon_rule.durability)
				result = FT_ERR_INVALID_STATE;
			else
				current_durability = static_cast<uint32_t>(old_modifier_value);
		}
		if (result == FT_ERR_SUCCESS && current_durability == 0U)
			result = FT_ERR_INVALID_OPERATION;
		if (result != FT_ERR_SUCCESS)
			return (result);
	}
	if (weapon_rule.attack_power
		>= static_cast<uint32_t>(target_before.state.health))
	{
		const int32_t loot_table_result =
			MinecraftLootCatalog::resolve_entity_loot_table(
				target_before.state.type, &mob_loot_table_id);
		if (loot_table_result != FT_ERR_SUCCESS
			&& loot_table_result != FT_ERR_NOT_FOUND)
			result = loot_table_result;
		if (result == FT_ERR_SUCCESS && mob_loot_table_id != 0U)
		{
			bool spawner_owned = false;
			result = this->world_spawners_.is_entity_tracked(
				target_entity_id, &spawner_owned);
			lethal_untracked_mob = result == FT_ERR_SUCCESS && !spawner_owned;
		}
		if (lethal_untracked_mob)
			result = MinecraftLootCatalog::resolve(mob_loot_table_id,
				target_entity_id, lethal_drops);
	}
	try
	{
		payload.reserve(attack_payload_size);
		payload.insert(payload.end(), {'G', 'A', 'T', 'K'});
		game_session_append_u32(payload, attack_version);
		game_session_append_u64(payload, request_id);
		game_session_append_u32(payload, target_entity_id);
		game_session_append_u64(payload, expected_entity_revision);
		game_session_append_u32(payload, static_cast<uint32_t>(weapon_id));
		game_session_append_u64(payload, weapon_instance_id);
		game_session_append_u32(payload, weapon_rule.attack_power);
		const int32_t resulting_health = weapon_rule.attack_power
			>= static_cast<uint32_t>(target_before.state.health) ? 0
			: target_before.state.health
				- static_cast<int32_t>(weapon_rule.attack_power);
		game_session_append_u32(payload,
			static_cast<uint32_t>(resulting_health));
		game_session_append_u64(payload, expected_entity_revision + 1U);
		game_session_append_u32(payload, resulting_health == 0 ? 1U : 0U);
		game_session_append_u64(payload, this->world_.current_tick);
	}
	catch (...)
	{
		return (FT_ERR_NO_MEMORY);
	}
	if (payload.size() != attack_payload_size)
		result = FT_ERR_INVALID_STATE;
	if (result == FT_ERR_SUCCESS)
		result = this->transaction_journal_.serialize(journal_before);
	if (result == FT_ERR_SUCCESS && lethal_untracked_mob)
		result = GameSessionEntityState::serialize(this->world_entities_,
			this->world_spawners_, entities_before);
	if (result == FT_ERR_SUCCESS && !lethal_drops.empty())
		result = this->world_items_.serialize(world_items_before);
	if (result == FT_ERR_SUCCESS)
		result = this->transaction_journal_.prepare(attack_scope, request_id,
			attack_type, payload.data(), static_cast<uint32_t>(payload.size()),
			&sequence, &replayed);
	if (result == FT_ERR_SUCCESS)
		result = this->world_entities_.apply_damage(target_entity_id,
			expected_entity_revision,
		static_cast<int32_t>(weapon_rule.attack_power), actor_id,
		&target_after);
	if (result == FT_ERR_SUCCESS && !lethal_drops.empty())
	{
		const uint64_t owner_lock_until_tick = actor_id == 0U
			? 0U : (this->world_.current_tick > UINT64_MAX - 40U
				? UINT64_MAX : this->world_.current_tick + 40U);
		for (const MinecraftLootDrop &loot_drop : lethal_drops)
		{
			ft_sharedptr<game_item> drop;
			uint64_t item_entity_id = 0U;
			result = this->item_catalog_.create_item(loot_drop.item_id,
				loot_drop.quantity, &drop);
			if (result == FT_ERR_SUCCESS)
				result = this->world_items_.spawn(drop,
					target_after.state.position_x,
					target_after.state.position_y,
					target_after.state.position_z, this->world_.current_tick,
					actor_id, owner_lock_until_tick, &item_entity_id);
			if (result != FT_ERR_SUCCESS)
				break ;
		}
	}
	if (result == FT_ERR_SUCCESS && lethal_untracked_mob)
		result = this->world_entities_.despawn(target_entity_id,
			target_after.revision);
	if (result == FT_ERR_SUCCESS)
	{
		if (weapon)
		{
			weapon->set_modifier1_id(
				MinecraftItemCatalog::EQUIPMENT_DURABILITY_MODIFIER_ID);
			weapon->set_modifier1_value(current_durability > 1U
				? static_cast<int32_t>(current_durability - 1U) : 0);
		}
		result = this->transaction_journal_.mark_committed(attack_scope,
			request_id);
	}
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result != FT_ERR_SUCCESS && !journal_before.empty())
	{
		int32_t rollback_result = FT_ERR_SUCCESS;
		if (!world_items_before.empty())
			rollback_result = this->world_items_.deserialize(
				world_items_before.data(), world_items_before.size());
		if (!entities_before.empty())
		{
			const int32_t entity_rollback = GameSessionEntityState::restore(
				entities_before.data(), entities_before.size(),
				this->world_entities_, this->world_spawners_);
			if (rollback_result == FT_ERR_SUCCESS
				&& entity_rollback != FT_ERR_SUCCESS)
				rollback_result = entity_rollback;
		}
		else if (target_after.revision != 0U)
		{
			const int32_t entity_rollback =
				this->world_entities_.rollback_update(target_before,
					target_after.revision);
			if (rollback_result == FT_ERR_SUCCESS
				&& entity_rollback != FT_ERR_SUCCESS)
				rollback_result = entity_rollback;
		}
		if (weapon)
		{
			weapon->set_modifier1_id(old_modifier_id);
			weapon->set_modifier1_value(old_modifier_value);
		}
		const int32_t journal_rollback = this->transaction_journal_.deserialize(
			journal_before.data(), journal_before.size());
		if (rollback_result == FT_ERR_SUCCESS
			&& journal_rollback != FT_ERR_SUCCESS)
			rollback_result = journal_rollback;
		if (rollback_result != FT_ERR_SUCCESS)
			result = rollback_result;
	}
	if (result == FT_ERR_SUCCESS)
	{
		this->next_melee_attack_tick_ =
			this->world_.current_tick > UINT64_MAX
				- this->melee_attack_interval_ticks_
			? UINT64_MAX : this->world_.current_tick
				+ this->melee_attack_interval_ticks_;
		MinecraftCombatActionResult action_result = {};
		action_result.request_id = request_id;
		action_result.target_entity_id = target_entity_id;
		action_result.target_revision = target_after.revision;
		action_result.target_health = target_after.state.health;
		action_result.damage = weapon_rule.attack_power;
		action_result.lethal = target_after.state.health == 0;
		action_result.replayed = false;
		*result_out = action_result;
	}
	(void)sequence;
	(void)replayed;
	return (result);
}

int32_t GameSession::try_attack_aimed_entity() noexcept
{
	static const uint64_t local_attack_scope = 0x4D454C4545415454ULL;
	std::vector<WorldEntitySnapshot> nearby_entities;
	WorldEntitySnapshot *target = nullptr;
	double direction_x = 0.0;
	double direction_y = 0.0;
	double direction_z = 0.0;
	double nearest_projection = 3.5;
	int32_t result = this->world_entities_.query_radius(this->camera_.x,
		this->camera_.y, this->camera_.z, 5.5, 128U, nearby_entities);
	if (result != FT_ERR_SUCCESS)
		return (result);
	PlayerController::camera_forward(this->camera_, &direction_x,
		&direction_y, &direction_z);
	for (WorldEntitySnapshot &candidate : nearby_entities)
	{
		if (candidate.state.health <= 0 || candidate.item_instance_id != 0U
			|| candidate.state.type
				== static_cast<uint32_t>(EntityState::Kind::PLAYER)
			|| candidate.state.type
				== static_cast<uint32_t>(EntityState::Kind::BOAT)
			|| candidate.state.action_state
				== static_cast<uint32_t>(EntityState::ActionState::DEAD))
			continue ;
		if (HostileMobSimulation::is_hostile_kind(candidate.state.type))
		{
			if (HostileMobSimulation::intersect_body(candidate.state,
				this->camera_, direction_x, direction_y, direction_z, nearest_projection))
				target = &candidate;
			continue ;
		}
		const double offset_x = candidate.state.position_x - this->camera_.x;
		const double offset_y = candidate.state.position_y + 0.8 - this->camera_.y;
		const double offset_z = candidate.state.position_z - this->camera_.z;
		const double projection = offset_x * direction_x
			+ offset_y * direction_y + offset_z * direction_z;
		if (!(projection > 0.0 && projection < nearest_projection))
			continue ;
		const double offset_squared = offset_x * offset_x + offset_y * offset_y
			+ offset_z * offset_z;
		if (offset_squared > 12.25)
			continue ;
		const double perpendicular_squared = std::max(0.0,
			offset_squared - projection * projection);
		if (perpendicular_squared > 0.3025)
			continue ;
		nearest_projection = projection;
		target = &candidate;
	}
	if (target == nullptr)
		return (FT_ERR_NOT_FOUND);
	if (!HostileMobSimulation::is_hostile_kind(target->state.type))
		nearest_projection -= 0.4;
	if (nearest_projection > 0.0)
	{
		int32_t block_x = 0;
		int32_t block_y = 0;
		int32_t block_z = 0;
		const int32_t ray_result = this->world_.raycast_solid(this->camera_.x,
			this->camera_.y, this->camera_.z, direction_x, direction_y,
			direction_z, nearest_projection, &block_x, &block_y, &block_z);
		if (ray_result == FT_ERR_SUCCESS)
			return (FT_ERR_NOT_FOUND);
		if (ray_result != FT_ERR_INVALID_ARGUMENT)
			return (ray_result);
	}
	uint64_t request_id = 0U;
	result = this->transaction_journal_.next_request_id(local_attack_scope,
		&request_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	MinecraftCombatActionResult action_result = {};
	return (this->attack_entity(request_id, target->state.id,
		target->revision, &action_result));
}

int32_t GameSession::set_shield_guarding(uint64_t authenticated_actor_id,
	bool guarding) noexcept
{
	if (authenticated_actor_id == 0U || this->combat_actor_authorizer_ == nullptr
		|| !this->combat_actor_authorizer_(authenticated_actor_id,
			this->combat_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	return (this->set_shield_guarding_internal(guarding));
}

int32_t GameSession::set_shield_guarding_internal(bool guarding) noexcept
{
	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (!guarding)
	{
		if (this->shield_guard_active_)
		{
			this->shield_guard_active_ = false;
			this->shield_guard_until_tick_ = 0U;
			this->shield_guard_cooldown_until_tick_ =
				this->world_.current_tick > UINT64_MAX - 20U
					? UINT64_MAX : this->world_.current_tick + 20U;
		}
		return (FT_ERR_SUCCESS);
	}
	if (this->shield_guard_active_
		&& this->world_.current_tick < this->shield_guard_until_tick_)
		return (FT_ERR_SUCCESS);
	if (this->world_.current_tick < this->shield_guard_cooldown_until_tick_)
		return (FT_ERR_INVALID_OPERATION);
	ft_sharedptr<game_item> *shield = this->player_character_.get_equipped_item(
		EQUIP_OFF_HAND);
	if (shield == nullptr)
		return (this->player_character_.get_error());
	int32_t result = FT_ERR_NOT_FOUND;
	if (*shield)
	{
		MinecraftEquipmentRule rule = {};
		game_inventory_item_snapshot snapshot = {};
		uint32_t durability = 0U;
		uint32_t maximum_durability = 0U;
		result = this->item_catalog_.resolve_equipment_rule(
			(*shield)->get_item_id(), &rule);
		if (result == FT_ERR_SUCCESS
			&& rule.slot != MINECRAFT_EQUIPMENT_OFF_HAND)
			result = FT_ERR_INVALID_STATE;
		if (result == FT_ERR_SUCCESS)
		{
			snapshot.item_id = (*shield)->get_item_id();
			snapshot.modifier1_id = (*shield)->get_modifier1_id();
			snapshot.modifier1_value = (*shield)->get_modifier1_value();
			result = this->item_catalog_.query_equipment_durability(snapshot,
				&durability, &maximum_durability);
		}
		if (result == FT_ERR_SUCCESS && durability == 0U)
			result = FT_ERR_INVALID_OPERATION;
	}
	(void)shield->destroy();
	delete shield;
	if (result != FT_ERR_SUCCESS)
		return (result);
	this->shield_guard_active_ = true;
	this->shield_guard_until_tick_ = this->world_.current_tick > UINT64_MAX - 40U
		? UINT64_MAX : this->world_.current_tick + 40U;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::start_recipe_processing(uint64_t authenticated_actor_id,
	uint64_t request_id,
	uint32_t recipe_id, int32_t batch_count,
	uint64_t expected_inventory_revision,
	uint64_t expected_catalog_revision,
	uint64_t expected_recipe_book_revision,
	int32_t station_x, int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision,
	MinecraftProcessingActionResult *result_out) noexcept
{
	if (authenticated_actor_id == 0U
		|| this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	return (this->start_recipe_processing_internal(authenticated_actor_id,
		request_id, recipe_id, batch_count, expected_inventory_revision,
		expected_catalog_revision, expected_recipe_book_revision,
		station_x, station_y, station_z, expected_station_revision,
		result_out));
}

int32_t GameSession::start_recipe_processing_internal(
	uint64_t authenticated_actor_id, uint64_t request_id,
	uint32_t recipe_id, int32_t batch_count,
	uint64_t expected_inventory_revision,
	uint64_t expected_catalog_revision,
	uint64_t expected_recipe_book_revision,
	int32_t station_x, int32_t station_y, int32_t station_z,
	uint64_t expected_station_revision,
	MinecraftProcessingActionResult *result_out) noexcept
{
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};

	if (!this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (result_out == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	if (authenticated_actor_id == 0U || request_id == 0U
		|| recipe_id == 0U || batch_count <= 0
		|| expected_inventory_revision == 0U
		|| expected_catalog_revision == 0U
		|| expected_recipe_book_revision == 0U
		|| expected_station_revision == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	if (this->authenticated_actor_authorizer_ == nullptr
		|| !this->authenticated_actor_authorizer_(authenticated_actor_id,
			this->authenticated_actor_authorizer_user_data_)
		|| this->actor_processing_station_authorizer_ == nullptr
		|| !this->actor_processing_station_authorizer_(authenticated_actor_id,
			static_cast<uint32_t>(MinecraftRecipeCatalog::FURNACE_STATION_ID),
			station_x, station_y, station_z, expected_station_revision,
			this->actor_processing_station_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	return (WorldItemProcessingTransaction::execute(
		this->world_item_save_path_, this->player_character_,
		this->world_items_, this->recipe_catalog_, this->transaction_journal_,
		request_id, recipe_id, batch_count, expected_inventory_revision,
		expected_catalog_revision, expected_recipe_book_revision,
		authenticated_actor_id,
		station_x, station_y, station_z, expected_station_revision,
		result_out, &snapshot_writer,
		&GameSession::processing_start_precommit_authorizer_callback,
		this));
}

int32_t GameSession::till_farmland(uint64_t request_id, int32_t inventory_slot,
	uint64_t expected_inventory_revision, int32_t world_x, int32_t world_y,
	int32_t world_z, uint64_t expected_voxel_revision) noexcept
{
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	GameTransactionJournal::Record existing = {};
	int32_t result;

	if (!this->active_ || request_id == 0U || inventory_slot < 0
		|| expected_inventory_revision == 0U || expected_voxel_revision == 0U
		|| world_y < 0 || world_y >= GAME_VOXEL_CHUNK_HEIGHT)
		return (FT_ERR_INVALID_ARGUMENT);
	result = this->transaction_journal_.find(
		WorldFarmlandTransaction::journal_scope(), request_id, &existing);
	if (result != FT_ERR_SUCCESS && result != FT_ERR_NOT_FOUND)
		return (result);
	if (result == FT_ERR_SUCCESS
		&& (existing.state == GameTransactionJournal::COMMITTED
			|| existing.state == GameTransactionJournal::PREPARED))
		return (WorldFarmlandTransaction::execute(this->world_item_save_path_,
			this->player_character_, this->world_, this->transaction_journal_,
			request_id, inventory_slot, expected_inventory_revision, world_x,
			world_y, world_z, expected_voxel_revision, &snapshot_writer,
			&this->item_catalog_));
	uint32_t hit_block_id = GAME_VOXEL_AIR_BLOCK;
	int32_t hit_x;
	int32_t hit_y;
	int32_t hit_z;
	int32_t place_x;
	int32_t place_y;
	int32_t place_z;
	double direction_x;
	double direction_y;
	double direction_z;
	PlayerController::camera_forward(this->camera_, &direction_x,
		&direction_y, &direction_z);
	result = this->world_.raycast_edit_target(this->camera_.x,
		this->camera_.y, this->camera_.z, direction_x, direction_y,
		direction_z, PLAYER_BLOCK_REACH, &hit_x, &hit_y, &hit_z, &place_x, &place_y,
		&place_z, &hit_block_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (hit_x != world_x || hit_y != world_y || hit_z != world_z
		|| (hit_block_id != VOXEL_GENERATOR_DIRT_BLOCK_ID
			&& hit_block_id != VOXEL_GENERATOR_GRASS_BLOCK_ID))
		return (FT_ERR_PERMISSION_DENIED);
	const double dx = this->camera_.x - (static_cast<double>(world_x) + 0.5);
	const double dy = this->camera_.y - (static_cast<double>(world_y) + 0.5);
	const double dz = this->camera_.z - (static_cast<double>(world_z) + 0.5);
	if (dx * dx + dy * dy + dz * dz > 36.0)
		return (FT_ERR_OUT_OF_RANGE);
	const int32_t chunk_x = WorldCoordinates::floor_divide(world_x,
		GAME_VOXEL_CHUNK_WIDTH);
	const int32_t chunk_z = WorldCoordinates::floor_divide(world_z,
		GAME_VOXEL_CHUNK_DEPTH);
	if (this->world_.is_chunk_protected(chunk_x, chunk_z)
		|| this->world_.revision_barrier_blocks_chunk(chunk_x, chunk_z))
		return (FT_ERR_PERMISSION_DENIED);
	const WorldChunk *chunk = this->world_.find_chunk(chunk_x, chunk_z);
	if (chunk == nullptr)
		return (FT_ERR_NOT_FOUND);
	if (chunk->voxel_revision != expected_voxel_revision)
		return (FT_ERR_INVALID_STATE);
	return (WorldFarmlandTransaction::execute(this->world_item_save_path_,
		this->player_character_, this->world_, this->transaction_journal_,
		request_id, inventory_slot, expected_inventory_revision, world_x,
		world_y, world_z, expected_voxel_revision, &snapshot_writer,
		&this->item_catalog_));
}
int32_t GameSession::place_inventory_block(uint64_t request_id,
	int32_t inventory_slot, int32_t item_id,
	uint64_t expected_inventory_revision, int32_t world_x, int32_t world_y,
	int32_t world_z, uint64_t expected_voxel_revision) noexcept
{
	return (this->place_inventory_block_internal(request_id, inventory_slot,
		item_id, expected_inventory_revision, world_x, world_y, world_z,
		expected_voxel_revision, false));
}

int32_t GameSession::complete_placement(const PendingPlacement &placement,
	WorldTerrainChunkStore::PreparedEdit *terrain) noexcept
{
	if (this->pending_placement_ || this->pending_mining_prepare_ != 0U
		|| this->pending_pickup_prepare_ != 0U)
		return (FT_ERR_THREAD_BUSY);
	game_inventory &inventory = this->player_character_.get_inventory();
	uint64_t revision = 0U;
	int32_t result = inventory.get_revision(&revision);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (revision != placement.before.revision)
		return (FT_ERR_INVALID_STATE);
	result = inventory.restore_snapshot(placement.after);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = this->world_.replace_block_state_at(placement.x, placement.y,
		placement.z, placement.previous_block, placement.block,
		placement.voxel_revision, terrain);
	if (result != FT_ERR_SUCCESS)
	{
		const int32_t rollback = inventory.restore_snapshot(placement.before);
		return (rollback == FT_ERR_SUCCESS ? result : rollback);
	}
	return (this->transaction_journal_.mark_committed(BLOCK_PLACEMENT_SCOPE,
		placement.request_id));
}

int32_t GameSession::place_inventory_block_internal(uint64_t request_id,
	int32_t inventory_slot, int32_t item_id,
	uint64_t expected_inventory_revision, int32_t world_x, int32_t world_y,
	int32_t world_z, uint64_t expected_voxel_revision,
	bool defer_write) noexcept
{
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	if (this->pending_placement_ || this->pending_mining_prepare_ != 0U
		|| this->pending_pickup_prepare_ != 0U)
		return (FT_ERR_THREAD_BUSY);
	game_inventory &inventory = this->player_character_.get_inventory();
	game_inventory_snapshot inventory_before = {};
	game_inventory_snapshot inventory_after = {};
	MinecraftBlockItemRule block_rule = {};
	std::vector<uint8_t> payload;
	std::vector<uint8_t> journal_before;
	std::vector<uint8_t> journal_prepared;
	uint64_t journal_sequence = 0U;
	uint64_t voxel_revision = 0U;
	uint32_t block_id = 0U;
	uint32_t current_block_id = 0U;
	uint32_t hit_block_id = 0U;
	int32_t chunk_x;
	int32_t chunk_z;
	int32_t hit_x;
	int32_t hit_y;
	int32_t hit_z;
	int32_t place_x;
	int32_t place_y;
	int32_t place_z;
	int32_t result;
	bool replayed = false;
	bool inventory_changed = false;
	bool world_changed = false;
	GameTransactionJournal::Record existing_record = {};

	if (!this->active_ || request_id == 0U || inventory_slot < 0
		|| item_id <= 0 || expected_voxel_revision == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	result = this->item_catalog_.resolve_placed_block_item(item_id, &block_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	try
	{
		payload.reserve(BLOCK_PLACEMENT_PAYLOAD_SIZE);
		payload.insert(payload.end(), {'G', 'B', 'P', 'L'});
		game_session_append_u32(payload, 1U);
		game_session_append_u64(payload, request_id);
		game_session_append_u32(payload,
			static_cast<uint32_t>(inventory_slot));
		game_session_append_u32(payload, static_cast<uint32_t>(item_id));
		game_session_append_u32(payload, block_id);
		game_session_append_u64(payload, expected_inventory_revision);
		game_session_append_u32(payload, static_cast<uint32_t>(world_x));
		game_session_append_u32(payload, static_cast<uint32_t>(world_y));
		game_session_append_u32(payload, static_cast<uint32_t>(world_z));
		game_session_append_u64(payload, expected_voxel_revision);
	}
	catch (...)
	{
		return (FT_ERR_NO_MEMORY);
	}
	if (payload.size() != BLOCK_PLACEMENT_PAYLOAD_SIZE)
		return (FT_ERR_INVALID_STATE);
	result = this->transaction_journal_.find(BLOCK_PLACEMENT_SCOPE,
		request_id, &existing_record);
	if (result == FT_ERR_SUCCESS)
	{
		if (existing_record.transaction_type != BLOCK_PLACEMENT_TRANSACTION_TYPE
			|| existing_record.payload != payload)
			return (FT_ERR_INVALID_ARGUMENT);
		if (existing_record.state == GameTransactionJournal::COMMITTED)
			return (FT_ERR_SUCCESS);
		if (existing_record.state == GameTransactionJournal::ABORTED)
			return (FT_ERR_INVALID_STATE);
		if (existing_record.state != GameTransactionJournal::PREPARED)
			return (FT_ERR_INVALID_STATE);
	}
	else if (result != FT_ERR_NOT_FOUND)
		return (result);
	{
		double direction_x;
		double direction_y;
		double direction_z;
		PlayerController::camera_forward(this->camera_, &direction_x,
			&direction_y, &direction_z);
		result = this->world_.raycast_edit_target(this->camera_.x,
			this->camera_.y, this->camera_.z, direction_x, direction_y,
			direction_z, PLAYER_BLOCK_REACH, &hit_x, &hit_y, &hit_z, &place_x, &place_y,
			&place_z, &hit_block_id);
	}
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (place_x != world_x || place_y != world_y || place_z != world_z
		|| hit_block_id == GAME_VOXEL_AIR_BLOCK
		|| PlayerController::block_overlaps_player(this->camera_, world_x,
			world_y, world_z))
		return (FT_ERR_PERMISSION_DENIED);
	const double dx = this->camera_.x - (static_cast<double>(world_x) + 0.5);
	const double dy = this->camera_.y - (static_cast<double>(world_y) + 0.5);
	const double dz = this->camera_.z - (static_cast<double>(world_z) + 0.5);
	if (dx * dx + dy * dy + dz * dz > 100.0)
		return (FT_ERR_OUT_OF_RANGE);
	/* A block goes into air or replaces water or lava, as in Minecraft. */
	if (!this->world_.block_id_at(world_x, world_y, world_z,
			&current_block_id)
		|| (current_block_id != GAME_VOXEL_AIR_BLOCK
			&& voxel_block_is_water_fluid(current_block_id) != FT_TRUE
			&& voxel_block_is_lava_fluid(current_block_id) != FT_TRUE))
		return (FT_ERR_INVALID_STATE);
	if (block_id == VOXEL_GENERATOR_WHEAT_CROP_IMMATURE_BLOCK_ID)
	{
		uint32_t soil_block_id = GAME_VOXEL_AIR_BLOCK;
		if (world_y <= 0 || !this->world_.block_id_at(world_x, world_y - 1,
				world_z, &soil_block_id)
			|| soil_block_id != VOXEL_GENERATOR_FARMLAND_BLOCK_ID)
			return (FT_ERR_PERMISSION_DENIED);
	}
	else if (block_id == VOXEL_GENERATOR_PAPER_REED_IMMATURE_BLOCK_ID)
	{
		uint32_t soil_block_id = GAME_VOXEL_AIR_BLOCK;
		if (world_y <= 0 || !this->world_.block_id_at(world_x, world_y - 1,
				world_z, &soil_block_id)
			|| (soil_block_id != VOXEL_GENERATOR_GRASS_BLOCK_ID
				&& soil_block_id != VOXEL_GENERATOR_DIRT_BLOCK_ID
				&& soil_block_id != VOXEL_GENERATOR_MUD_BLOCK_ID
				&& soil_block_id != VOXEL_GENERATOR_SAND_BLOCK_ID)
			|| !this->world_.has_water_source_near(world_x, world_y - 1,
				world_z))
			return (FT_ERR_PERMISSION_DENIED);
	}
	chunk_x = WorldCoordinates::floor_divide(world_x,
		GAME_VOXEL_CHUNK_WIDTH);
	chunk_z = WorldCoordinates::floor_divide(world_z,
		GAME_VOXEL_CHUNK_DEPTH);
	World::RevisionProtectionInfo protection = {};
	result = this->world_.get_revision_protection_info(chunk_x, chunk_z,
		&protection);
	if (result != FT_ERR_SUCCESS)
		return (result);
	// Occupancy and previous edits prevent terrain regeneration, not building.
	// Player overlap is checked against the actual target block above.
	if (this->world_.revision_barrier_blocks_chunk(chunk_x, chunk_z)
		|| protection.loom_safe_zone || protection.manually_protected)
		return (FT_ERR_PERMISSION_DENIED);
	const WorldChunk *chunk = this->world_.find_chunk(chunk_x, chunk_z);
	if (chunk == nullptr)
		return (FT_ERR_NOT_FOUND);
	voxel_revision = chunk->voxel_revision;
	if (voxel_revision != expected_voxel_revision)
		return (FT_ERR_INVALID_STATE);
	result = inventory.get_snapshot(inventory_before);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (inventory_before.revision != expected_inventory_revision)
		return (FT_ERR_INVALID_STATE);
	auto inventory_item = std::find_if(inventory_before.items.begin(),
		inventory_before.items.end(), [inventory_slot](
			const game_inventory_item_snapshot &item)
		{
			return (item.slot == inventory_slot);
		});
	if (inventory_item == inventory_before.items.end()
		|| inventory_item->item_id != item_id)
		return (FT_ERR_NOT_FOUND);
	result = this->item_catalog_.resolve_block_item_rule(block_id, &block_rule);
	if (result != FT_ERR_SUCCESS
		|| (block_rule.policy != MINECRAFT_BLOCK_ACQUISITION_SELF_ITEM
			&& block_rule.policy != MINECRAFT_BLOCK_ACQUISITION_OTHER_ITEM)
		|| block_rule.item_id != item_id)
		return (result == FT_ERR_SUCCESS ? FT_ERR_PERMISSION_DENIED : result);
	result = game_session_stage_item_consumption(inventory_before,
		inventory_slot, item_id, expected_inventory_revision, inventory_after);
	if (result != FT_ERR_SUCCESS)
		return (result);
	std::unique_ptr<PendingPlacement> placement;
	std::unique_ptr<WorldTerrainChunkStore::PreparedEdit> terrain;
	if (defer_write)
	{
		/* Freeze the authorized target before the camera can move. Only
		 * immutable save data and the staged terrain go to the worker. */
		placement.reset(new (std::nothrow) PendingPlacement{request_id, world_x,
			world_y, world_z, block_id, current_block_id,
			expected_voxel_revision, std::move(inventory_before),
			std::move(inventory_after)});
		if (!placement)
			return (FT_ERR_NO_MEMORY);
		result = this->world_.capture_block_state_write(world_x, world_y, world_z,
			current_block_id, block_id, expected_voxel_revision, terrain);
	}
	else
		result = this->transaction_journal_.serialize(journal_before);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (existing_record.state != GameTransactionJournal::PREPARED)
	{
		result = this->transaction_journal_.prepare(BLOCK_PLACEMENT_SCOPE,
			request_id, BLOCK_PLACEMENT_TRANSACTION_TYPE, payload.data(),
			static_cast<uint32_t>(payload.size()), &journal_sequence, &replayed);
		(void)journal_sequence;
		if (result != FT_ERR_SUCCESS)
			return (result);
	}
	if (defer_write)
	{
		result = this->save_session_snapshot(true, true, std::move(terrain));
		if (result == FT_ERR_SUCCESS)
			this->pending_placement_ = std::move(placement);
		else if (existing_record.state != GameTransactionJournal::PREPARED)
		{
			const int32_t aborted = this->transaction_journal_.mark_aborted(
				BLOCK_PLACEMENT_SCOPE, request_id);
			if (aborted != FT_ERR_SUCCESS)
				return (aborted);
		}
		return (result);
	}
	result = this->transaction_journal_.serialize(journal_prepared);
	if (result != FT_ERR_SUCCESS)
		goto rollback_block_placement;
	result = this->save_session_snapshot();
	if (result != FT_ERR_SUCCESS)
		goto rollback_block_placement;
	result = inventory.restore_snapshot(inventory_after);
	if (result == FT_ERR_SUCCESS)
		inventory_changed = true;
	if (result == FT_ERR_SUCCESS)
	{
		result = this->world_.replace_block_state_at(world_x, world_y, world_z,
			current_block_id, block_id, expected_voxel_revision);
		if (result == FT_ERR_SUCCESS)
			world_changed = true;
	}
	if (result == FT_ERR_SUCCESS)
		result = this->transaction_journal_.mark_committed(
			BLOCK_PLACEMENT_SCOPE, request_id);
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result == FT_ERR_SUCCESS)
		return (FT_ERR_SUCCESS);

rollback_block_placement:
	if (world_changed)
	{
		const WorldChunk *changed_chunk = this->world_.find_chunk(chunk_x,
			chunk_z);
		const int32_t rollback_result = changed_chunk == nullptr
			? FT_ERR_NOT_FOUND : this->world_.replace_block_state_at(world_x,
				world_y, world_z, block_id, current_block_id,
				changed_chunk->voxel_revision);
		if (rollback_result != FT_ERR_SUCCESS)
		{
			/* Keep the world and inventory on the committed side if the world
			 * participant cannot be reverted. The prepared save remains replayable
			 * if the following checkpoint also fails. */
			int32_t journal_result = FT_ERR_SUCCESS;
			if (inventory_changed)
				journal_result = this->transaction_journal_.mark_committed(
					BLOCK_PLACEMENT_SCOPE, request_id);
			const int32_t checkpoint_result = this->save_session_snapshot();
			return (journal_result == FT_ERR_SUCCESS
				&& checkpoint_result == FT_ERR_SUCCESS
				? rollback_result : FT_ERR_INVALID_STATE);
		}
	}
	if (inventory_changed)
	{
		const int32_t inventory_rollback = inventory.restore_snapshot(
			inventory_before);
		if (inventory_rollback != FT_ERR_SUCCESS)
		{
			const WorldChunk *current_chunk = this->world_.find_chunk(chunk_x,
				chunk_z);
			const int32_t world_restore = current_chunk == nullptr
				? FT_ERR_NOT_FOUND : this->world_.replace_block_state_at(world_x,
					world_y, world_z, current_block_id, block_id,
					current_chunk->voxel_revision);
			if (world_restore == FT_ERR_SUCCESS)
			{
				const int32_t journal_result =
					this->transaction_journal_.mark_committed(
					BLOCK_PLACEMENT_SCOPE, request_id);
				const int32_t checkpoint_result = this->save_session_snapshot();
				return (journal_result == FT_ERR_SUCCESS
					&& checkpoint_result == FT_ERR_SUCCESS
					? inventory_rollback : FT_ERR_INVALID_STATE);
			}
			const int32_t journal_recovery_result =
				this->transaction_journal_.deserialize(
					journal_prepared.data(), journal_prepared.size());
			if (journal_recovery_result != FT_ERR_SUCCESS)
				return (FT_ERR_INVALID_STATE);
			const int32_t recovery_checkpoint_result =
				this->save_session_snapshot();
			if (recovery_checkpoint_result != FT_ERR_SUCCESS)
				return (recovery_checkpoint_result);
			return (FT_ERR_INVALID_STATE);
		}
	}
	const int32_t journal_rollback_result =
		this->transaction_journal_.deserialize(journal_before.data(),
			journal_before.size());
	if (journal_rollback_result != FT_ERR_SUCCESS)
		return (FT_ERR_INVALID_STATE);
	const int32_t checkpoint_rollback_result = this->save_session_snapshot();
	return (checkpoint_rollback_result == FT_ERR_SUCCESS
		? result : FT_ERR_INVALID_STATE);
}

int32_t GameSession::transfer_fluid_bucket(uint64_t request_id,
	int32_t inventory_slot, uint64_t expected_inventory_revision,
	bool pickup_source, int32_t world_x, int32_t world_y, int32_t world_z,
	uint64_t expected_voxel_revision) noexcept
{
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	static const uint64_t FLUID_TRANSFER_SCOPE = 0x574F524C44464C44ULL;
	static const uint32_t FLUID_TRANSFER_TYPE = 7U;
	game_inventory &inventory = this->player_character_.get_inventory();
	game_inventory_snapshot inventory_before = {};
	game_inventory_snapshot inventory_after = {};
	std::vector<uint8_t> journal_before;
	std::vector<uint8_t> payload;
	MinecraftFluidContainerRule input_rule = {};
	uint32_t current_block_id = 0U;
	uint32_t replacement_block_id = GAME_VOXEL_AIR_BLOCK;
	uint32_t hit_block_id = 0U;
	MinecraftFluidKind transfer_fluid_kind = MINECRAFT_FLUID_NONE;
	uint64_t journal_sequence = 0U;
	uint64_t current_voxel_revision = 0U;
	uint64_t old_next_instance_id = 0U;
	uint64_t minted_instance_id = 0U;
	bool replayed = false;
	bool inventory_changed = false;
	bool world_changed = false;
	bool allocator_changed = false;
	double direction_x;
	double direction_y;
	double direction_z;
	int32_t hit_x;
	int32_t hit_y;
	int32_t hit_z;
	int32_t place_x;
	int32_t place_y;
	int32_t place_z;
	int32_t chunk_x;
	int32_t chunk_z;
	int32_t result;
	GameTransactionJournal::Record existing_record = {};

	if (!this->active_ || request_id == 0U || inventory_slot < 0
		|| expected_voxel_revision == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	try
	{
		payload.reserve(52U);
		payload.insert(payload.end(), {'G', 'F', 'T', 'R'});
		game_session_append_u32(payload, 1U);
		game_session_append_u32(payload, pickup_source ? 1U : 2U);
		game_session_append_u64(payload, request_id);
		game_session_append_u32(payload, static_cast<uint32_t>(inventory_slot));
		game_session_append_u64(payload, expected_inventory_revision);
		game_session_append_u32(payload, static_cast<uint32_t>(world_x));
		game_session_append_u32(payload, static_cast<uint32_t>(world_y));
		game_session_append_u32(payload, static_cast<uint32_t>(world_z));
		game_session_append_u64(payload, expected_voxel_revision);
	}
	catch (...)
	{
		return (FT_ERR_NO_MEMORY);
	}
	result = this->transaction_journal_.find(FLUID_TRANSFER_SCOPE,
		request_id, &existing_record);
	if (result == FT_ERR_SUCCESS)
	{
		if (existing_record.transaction_type != FLUID_TRANSFER_TYPE
			|| existing_record.payload != payload)
			return (FT_ERR_INVALID_ARGUMENT);
		if (existing_record.state == GameTransactionJournal::COMMITTED)
			return (FT_ERR_SUCCESS);
		if (existing_record.state == GameTransactionJournal::ABORTED)
			return (FT_ERR_INVALID_STATE);
	}
	else if (result != FT_ERR_NOT_FOUND)
		return (result);
	PlayerController::camera_forward(this->camera_, &direction_x,
		&direction_y, &direction_z);
	result = this->world_.raycast_edit_target(this->camera_.x,
		this->camera_.y, this->camera_.z, direction_x, direction_y,
		direction_z, PLAYER_BLOCK_REACH, &hit_x, &hit_y, &hit_z, &place_x, &place_y,
		&place_z, &hit_block_id, pickup_source);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (pickup_source)
	{
		if (hit_x != world_x || hit_y != world_y || hit_z != world_z
			|| voxel_block_is_fluid_source(hit_block_id) != FT_TRUE)
			return (FT_ERR_PERMISSION_DENIED);
		current_block_id = hit_block_id;
		if (current_block_id == VOXEL_GENERATOR_WATER_BLOCK_ID)
			transfer_fluid_kind = MINECRAFT_FLUID_WATER;
		else if (current_block_id == VOXEL_GENERATOR_LAVA_BLOCK_ID)
			transfer_fluid_kind = MINECRAFT_FLUID_LAVA;
		else
			return (FT_ERR_PERMISSION_DENIED);
	}
	else
	{
		if (place_x != world_x || place_y != world_y || place_z != world_z
			|| hit_block_id == GAME_VOXEL_AIR_BLOCK)
			return (FT_ERR_PERMISSION_DENIED);
		current_block_id = GAME_VOXEL_AIR_BLOCK;
		if (!this->world_.block_id_at(world_x, world_y, world_z,
				&current_block_id)
			|| current_block_id != GAME_VOXEL_AIR_BLOCK)
			return (FT_ERR_INVALID_STATE);
	}
	const double dx = this->camera_.x - (static_cast<double>(world_x) + 0.5);
	const double dy = this->camera_.y - (static_cast<double>(world_y) + 0.5);
	const double dz = this->camera_.z - (static_cast<double>(world_z) + 0.5);
	if (dx * dx + dy * dy + dz * dz > 100.0)
		return (FT_ERR_OUT_OF_RANGE);
	chunk_x = WorldCoordinates::floor_divide(world_x,
		GAME_VOXEL_CHUNK_WIDTH);
	chunk_z = WorldCoordinates::floor_divide(world_z,
		GAME_VOXEL_CHUNK_DEPTH);
	if (this->world_.is_chunk_protected(chunk_x, chunk_z)
		|| this->world_.revision_barrier_blocks_chunk(chunk_x, chunk_z))
		return (FT_ERR_PERMISSION_DENIED);
	const WorldChunk *chunk = this->world_.find_chunk(chunk_x, chunk_z);
	if (chunk == nullptr)
		return (FT_ERR_NOT_FOUND);
	current_voxel_revision = chunk->voxel_revision;
	if (current_voxel_revision != expected_voxel_revision)
		return (FT_ERR_INVALID_STATE);
	if (!pickup_source)
	{
		if (hit_block_id == VOXEL_GENERATOR_WATER_BLOCK_ID)
			transfer_fluid_kind = MINECRAFT_FLUID_WATER;
		else if (hit_block_id == VOXEL_GENERATOR_LAVA_BLOCK_ID)
			transfer_fluid_kind = MINECRAFT_FLUID_LAVA;
		else
			return (FT_ERR_PERMISSION_DENIED);
	}
	result = inventory.get_snapshot(inventory_before);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (inventory_before.revision != expected_inventory_revision)
		return (FT_ERR_INVALID_STATE);
	auto item_position = std::find_if(inventory_before.items.begin(),
		inventory_before.items.end(),
		[inventory_slot](const game_inventory_item_snapshot &entry)
		{
			return (entry.slot == inventory_slot);
		});
	if (item_position == inventory_before.items.end())
		return (FT_ERR_NOT_FOUND);
	result = this->item_catalog_.resolve_fluid_container_rule(
		item_position->item_id, &input_rule);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (pickup_source)
	{
		if (input_rule.fluid_kind != MINECRAFT_FLUID_NONE
			|| item_position->item_id != MinecraftItemCatalog::EMPTY_BUCKET_ITEM_ID)
			return (FT_ERR_INVALID_STATE);
	}
	else if (input_rule.capacity != 1U
		|| input_rule.fluid_kind != transfer_fluid_kind
		|| input_rule.fluid_kind == MINECRAFT_FLUID_NONE)
		return (FT_ERR_INVALID_STATE);
	if (pickup_source)
		replacement_block_id = GAME_VOXEL_AIR_BLOCK;
	result = this->item_catalog_.prepare_fluid_transfer_snapshot(
		inventory_before, inventory_slot, expected_inventory_revision,
		pickup_source, transfer_fluid_kind, inventory_after);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = this->transaction_journal_.serialize(journal_before);
	if (result != FT_ERR_SUCCESS)
		return (result);
	result = this->transaction_journal_.prepare(FLUID_TRANSFER_SCOPE,
		request_id, FLUID_TRANSFER_TYPE, payload.data(),
		static_cast<uint32_t>(payload.size()), &journal_sequence, &replayed);
	(void)journal_sequence;
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (replayed)
	{
		GameTransactionJournal::Record record = {};
		result = this->transaction_journal_.find(FLUID_TRANSFER_SCOPE,
			request_id, &record);
		if (result == FT_ERR_SUCCESS
			&& record.state == GameTransactionJournal::COMMITTED)
			return (FT_ERR_SUCCESS);
		if (result != FT_ERR_SUCCESS || record.state != GameTransactionJournal::PREPARED)
			return (FT_ERR_INVALID_STATE);
	}
	if (pickup_source && item_position->stack_size > 1)
	{
		old_next_instance_id = this->recipe_catalog_.next_output_instance_id();
		result = this->synchronize_item_instance_id_allocator();
		if (result == FT_ERR_SUCCESS)
		{
			allocator_changed = true;
			result = this->recipe_catalog_.allocate_output_instance_id(
				&minted_instance_id);
		}
		if (result == FT_ERR_SUCCESS)
		{
			bool assigned = false;
			for (game_inventory_item_snapshot &entry : inventory_after.items)
			{
				bool existed = false;
				for (const game_inventory_item_snapshot &previous
					: inventory_before.items)
					if (entry.slot == previous.slot)
					{
						existed = true;
						break ;
					}
				if (!existed && entry.item_id
					== (transfer_fluid_kind == MINECRAFT_FLUID_WATER
						? MinecraftItemCatalog::WATER_BUCKET_ITEM_ID
						: MinecraftItemCatalog::LAVA_BUCKET_ITEM_ID))
				{
					entry.instance_id = minted_instance_id;
					entry.max_stack = 1;
					assigned = true;
					break ;
				}
			}
			if (!assigned)
				result = FT_ERR_INVALID_STATE;
		}
	}
	if (result == FT_ERR_SUCCESS)
		result = inventory.restore_snapshot(inventory_after);
	if (result == FT_ERR_SUCCESS)
		inventory_changed = true;
	if (result == FT_ERR_SUCCESS)
	{
		result = this->world_.replace_fluid_source_at(world_x, world_y, world_z,
			current_block_id, replacement_block_id, expected_voxel_revision);
		if (result == FT_ERR_SUCCESS)
			world_changed = true;
	}
	if (result == FT_ERR_SUCCESS)
		result = this->transaction_journal_.mark_committed(
			FLUID_TRANSFER_SCOPE, request_id);
	if (result == FT_ERR_SUCCESS)
		result = this->transaction_journal_.prune_terminal_scope(
			FLUID_TRANSFER_SCOPE, request_id);
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result == FT_ERR_SUCCESS)
		return (FT_ERR_SUCCESS);
	int32_t rollback_result = FT_ERR_SUCCESS;
	if (world_changed)
	{
		const WorldChunk *changed_chunk = this->world_.find_chunk(chunk_x, chunk_z);
		if (changed_chunk == nullptr)
			rollback_result = FT_ERR_INVALID_STATE;
		else
		{
			const int32_t world_rollback_result =
				this->world_.replace_fluid_source_at(world_x, world_y, world_z,
					replacement_block_id, current_block_id,
					changed_chunk->voxel_revision);
			if (world_rollback_result != FT_ERR_SUCCESS)
				rollback_result = world_rollback_result;
		}
	}
	if (inventory_changed)
	{
		const int32_t inventory_rollback_result =
			inventory.restore_snapshot(inventory_before);
		if (rollback_result == FT_ERR_SUCCESS
			&& inventory_rollback_result != FT_ERR_SUCCESS)
			rollback_result = inventory_rollback_result;
	}
	const int32_t journal_rollback_result =
		this->transaction_journal_.deserialize(journal_before.data(),
			journal_before.size());
	if (rollback_result == FT_ERR_SUCCESS
		&& journal_rollback_result != FT_ERR_SUCCESS)
		rollback_result = journal_rollback_result;
	const int32_t fluid_state_result =
		this->world_.serialize_fluid_state(fluid_state_);
	if (rollback_result == FT_ERR_SUCCESS
		&& fluid_state_result != FT_ERR_SUCCESS)
		rollback_result = fluid_state_result;
	if (allocator_changed)
	{
		const int32_t allocator_rollback_result =
			this->recipe_catalog_.restore_next_output_instance_id(
				old_next_instance_id);
		if (rollback_result == FT_ERR_SUCCESS
			&& allocator_rollback_result != FT_ERR_SUCCESS)
			rollback_result = allocator_rollback_result;
	}
	return (rollback_result == FT_ERR_SUCCESS ? result : FT_ERR_INVALID_STATE);
}

bool GameSession::is_active() const
{
	return (active_);
}

bool GameSession::is_world_active(const uint8_t world_id[32]) noexcept
{
	if (world_id == nullptr)
		return (false);
	std::lock_guard<std::mutex> lock(game_session_world_registry_mutex);
	for (const GameSessionWorldRegistryEntry &entry
		: game_session_active_worlds)
		if (std::memcmp(entry.world_id, world_id, 32U) == 0)
			return (true);
	return (false);
}

int32_t GameSession::acquire_world_maintenance(
	const uint8_t world_id[32]) noexcept
{
	if (world_id == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	std::lock_guard<std::mutex> lock(game_session_world_registry_mutex);
	for (const GameSessionWorldRegistryEntry &entry
		: game_session_active_worlds)
		if (std::memcmp(entry.world_id, world_id, 32U) == 0)
			return (FT_ERR_INVALID_STATE);
	for (const GameSessionWorldRegistryEntry &entry
		: game_session_maintenance_worlds)
		if (std::memcmp(entry.world_id, world_id, 32U) == 0)
			return (FT_ERR_ALREADY_EXISTS);
	GameSessionWorldRegistryEntry entry = {};
	std::memcpy(entry.world_id, world_id, 32U);
	try
	{
		game_session_maintenance_worlds.push_back(entry);
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::release_world_maintenance(
	const uint8_t world_id[32]) noexcept
{
	if (world_id == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	std::lock_guard<std::mutex> lock(game_session_world_registry_mutex);
	for (std::vector<GameSessionWorldRegistryEntry>::iterator it =
		game_session_maintenance_worlds.begin();
		it != game_session_maintenance_worlds.end(); ++it)
		if (std::memcmp(it->world_id, world_id, 32U) == 0)
		{
			game_session_maintenance_worlds.erase(it);
			return (FT_ERR_SUCCESS);
		}
	return (FT_ERR_NOT_FOUND);
}

int32_t GameSession::place_boat_from_inventory_for_actor(uint64_t request_id,
	uint64_t authenticated_actor_id, int32_t inventory_slot,
	uint64_t expected_inventory_revision, int32_t water_x, int32_t water_y,
	int32_t water_z, uint64_t expected_voxel_revision,
	WorldBoatTransferTransaction::Result *result_out) noexcept
{
	if (!this->active_ || result_out == nullptr || request_id == 0U
		|| authenticated_actor_id == 0U || inventory_slot < 0
		|| expected_inventory_revision == 0U
		|| expected_voxel_revision == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	if (this->boat_actor_authorizer_ == nullptr
		|| !this->boat_actor_authorizer_(authenticated_actor_id,
			this->boat_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	EntityState boat_state;
	boat_state.id = 0U;
	boat_state.type = static_cast<uint32_t>(EntityState::Kind::BOAT);
	boat_state.position_x = static_cast<double>(water_x) + 0.5;
	boat_state.position_y = static_cast<double>(water_y) + 1.0;
	boat_state.position_z = static_cast<double>(water_z) + 0.5;
	boat_state.orientation_yaw = this->camera_.yaw;
	boat_state.orientation_pitch = 0.0;
	boat_state.health = 1;
	boat_state.action_state = static_cast<uint32_t>(
		EntityState::ActionState::IDLE);
	boat_state.tick = this->world_.current_tick;
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	GameTransactionJournal::Record prior = {};
	const int32_t prior_result = this->transaction_journal_.find(
		WorldBoatTransferTransaction::journal_scope(), request_id, &prior);
	if (prior_result == FT_ERR_SUCCESS
		&& prior.state == GameTransactionJournal::COMMITTED)
		return (WorldBoatTransferTransaction::place_for_actor(this->world_item_save_path_,
			this->player_character_, this->world_items_, this->world_entities_,
			this->transaction_journal_, request_id, authenticated_actor_id,
			inventory_slot,
			expected_inventory_revision, boat_state, &snapshot_writer,
			result_out));
	if (prior_result != FT_ERR_SUCCESS && prior_result != FT_ERR_NOT_FOUND)
		return (prior_result);
	if (water_y < 0 || water_y + 1 >= GAME_VOXEL_CHUNK_HEIGHT)
		return (FT_ERR_OUT_OF_RANGE);
	uint32_t water_block = 0U;
	uint32_t above_block = 0U;
	if (!this->world_.block_id_at(water_x, water_y, water_z, &water_block)
		|| water_block != VOXEL_GENERATOR_WATER_BLOCK_ID
		|| !this->world_.block_id_at(water_x, water_y + 1, water_z,
			&above_block)
		|| above_block != GAME_VOXEL_AIR_BLOCK)
		return (FT_ERR_PERMISSION_DENIED);
	const int32_t chunk_x = WorldCoordinates::floor_divide(water_x,
		GAME_VOXEL_CHUNK_WIDTH);
	const int32_t chunk_z = WorldCoordinates::floor_divide(water_z,
		GAME_VOXEL_CHUNK_DEPTH);
	if (this->world_.is_chunk_protected(chunk_x, chunk_z)
		|| this->world_.revision_barrier_blocks_chunk(chunk_x, chunk_z))
		return (FT_ERR_PERMISSION_DENIED);
	const WorldChunk *chunk = this->world_.find_chunk(chunk_x, chunk_z);
	if (chunk == nullptr)
		return (FT_ERR_NOT_FOUND);
	if (chunk->voxel_revision != expected_voxel_revision)
		return (FT_ERR_INVALID_STATE);
	const double boat_x = static_cast<double>(water_x) + 0.5;
	const double boat_y = static_cast<double>(water_y) + 1.0;
	const double boat_z = static_cast<double>(water_z) + 0.5;
	const double dx = this->camera_.x - boat_x;
	const double dy = this->camera_.y - boat_y;
	const double dz = this->camera_.z - boat_z;
	if (dx * dx + dy * dy + dz * dz > 36.0)
		return (FT_ERR_OUT_OF_RANGE);
	return (WorldBoatTransferTransaction::place_for_actor(this->world_item_save_path_,
		this->player_character_, this->world_items_, this->world_entities_,
		this->transaction_journal_, request_id, authenticated_actor_id,
		inventory_slot,
		expected_inventory_revision, boat_state, &snapshot_writer, result_out));
}

int32_t GameSession::retrieve_boat_to_inventory_for_actor(
	uint64_t request_id, uint64_t authenticated_actor_id,
	uint32_t entity_id, uint64_t expected_entity_revision,
	uint64_t expected_inventory_revision,
	WorldBoatTransferTransaction::Result *result_out) noexcept
{
	if (!this->active_ || result_out == nullptr || request_id == 0U
		|| authenticated_actor_id == 0U || entity_id == 0U
		|| expected_entity_revision == 0U
		|| expected_inventory_revision == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	if (this->boat_actor_authorizer_ == nullptr
		|| !this->boat_actor_authorizer_(authenticated_actor_id,
			this->boat_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	GameTransactionJournal::Record prior = {};
	const int32_t prior_result = this->transaction_journal_.find(
		WorldBoatTransferTransaction::journal_scope(), request_id, &prior);
	if (prior_result == FT_ERR_SUCCESS
		&& prior.state == GameTransactionJournal::COMMITTED)
		return (WorldBoatTransferTransaction::retrieve_for_actor(
			this->world_item_save_path_, this->player_character_,
			this->world_items_, this->world_entities_, this->item_catalog_,
			this->transaction_journal_, request_id, authenticated_actor_id,
			entity_id,
			expected_entity_revision, expected_inventory_revision,
			&snapshot_writer, result_out));
	if (prior_result != FT_ERR_SUCCESS && prior_result != FT_ERR_NOT_FOUND)
		return (prior_result);
	WorldEntitySnapshot boat = {};
	int32_t result = this->world_entities_.get(entity_id, &boat);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (boat.revision != expected_entity_revision
		|| boat.state.type != static_cast<uint32_t>(EntityState::Kind::BOAT)
		|| boat.item_instance_id == 0U)
		return (FT_ERR_INVALID_STATE);
	const double dx = this->camera_.x - boat.state.position_x;
	const double dy = this->camera_.y - boat.state.position_y;
	const double dz = this->camera_.z - boat.state.position_z;
	if (dx * dx + dy * dy + dz * dz > 36.0)
		return (FT_ERR_OUT_OF_RANGE);
	if (boat.state.position_x < static_cast<double>(INT32_MIN)
		|| boat.state.position_x > static_cast<double>(INT32_MAX)
		|| boat.state.position_z < static_cast<double>(INT32_MIN)
		|| boat.state.position_z > static_cast<double>(INT32_MAX))
		return (FT_ERR_OUT_OF_RANGE);
	const int32_t block_x = static_cast<int32_t>(std::floor(
		boat.state.position_x));
	const int32_t block_z = static_cast<int32_t>(std::floor(
		boat.state.position_z));
	const int32_t chunk_x = WorldCoordinates::floor_divide(block_x,
		GAME_VOXEL_CHUNK_WIDTH);
	const int32_t chunk_z = WorldCoordinates::floor_divide(block_z,
		GAME_VOXEL_CHUNK_DEPTH);
	if (this->world_.is_chunk_protected(chunk_x, chunk_z)
		|| this->world_.revision_barrier_blocks_chunk(chunk_x, chunk_z))
		return (FT_ERR_PERMISSION_DENIED);
	return (WorldBoatTransferTransaction::retrieve_for_actor(this->world_item_save_path_,
		this->player_character_, this->world_items_, this->world_entities_,
		this->item_catalog_, this->transaction_journal_, request_id,
		authenticated_actor_id, entity_id, expected_entity_revision,
		expected_inventory_revision, &snapshot_writer, result_out));
}

int32_t GameSession::move_boat_for_actor(uint64_t request_id,
	uint64_t authenticated_actor_id, uint32_t entity_id,
	uint64_t expected_entity_revision, double next_x, double next_z,
	double yaw, uint64_t *new_entity_revision_out) noexcept
{
	if (new_entity_revision_out != nullptr)
		*new_entity_revision_out = 0U;
	if (!this->active_ || request_id == 0U || authenticated_actor_id == 0U
		|| entity_id == 0U || expected_entity_revision == 0U
		|| new_entity_revision_out == nullptr || !std::isfinite(next_x)
		|| !std::isfinite(next_z) || !std::isfinite(yaw))
		return (FT_ERR_INVALID_ARGUMENT);
	if (this->boat_actor_authorizer_ == nullptr
		|| !this->boat_actor_authorizer_(authenticated_actor_id,
			this->boat_actor_authorizer_user_data_))
		return (FT_ERR_PERMISSION_DENIED);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	WorldEntitySnapshot boat = {};
	int32_t result = this->world_entities_.get(entity_id, &boat);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (boat.state.type != static_cast<uint32_t>(EntityState::Kind::BOAT)
		|| boat.item_instance_id == 0U)
		return (FT_ERR_INVALID_STATE);
	if (boat.owner_actor_id != authenticated_actor_id)
		return (FT_ERR_PERMISSION_DENIED);
	if (boat.revision != expected_entity_revision)
	{
		EntityState retry_state = boat.state;
		retry_state.position_x = next_x;
		retry_state.position_z = next_z;
		retry_state.orientation_yaw = yaw;
		const GameSessionSnapshotWriter retry_writer = {
			&GameSession::save_snapshot_callback, this};
		return (WorldBoatTransferTransaction::move_for_actor(
			this->world_item_save_path_, this->world_entities_,
			this->transaction_journal_, request_id, authenticated_actor_id,
			entity_id, expected_entity_revision, retry_state, &retry_writer,
			new_entity_revision_out));
	}
	const double move_x = next_x - boat.state.position_x;
	const double move_z = next_z - boat.state.position_z;
	if (move_x * move_x + move_z * move_z > 1.000001)
		return (FT_ERR_OUT_OF_RANGE);
	if (next_x < static_cast<double>(INT32_MIN)
		|| next_x > static_cast<double>(INT32_MAX)
		|| next_z < static_cast<double>(INT32_MIN)
		|| next_z > static_cast<double>(INT32_MAX)
		|| boat.state.position_y < 1.0
		|| boat.state.position_y >= GAME_VOXEL_CHUNK_HEIGHT)
		return (FT_ERR_OUT_OF_RANGE);
	const int32_t block_x = static_cast<int32_t>(std::floor(next_x));
	const int32_t block_y = static_cast<int32_t>(std::floor(
		boat.state.position_y));
	const int32_t block_z = static_cast<int32_t>(std::floor(next_z));
	const int32_t chunk_x = WorldCoordinates::floor_divide(block_x,
		GAME_VOXEL_CHUNK_WIDTH);
	const int32_t chunk_z = WorldCoordinates::floor_divide(block_z,
		GAME_VOXEL_CHUNK_DEPTH);
	if (this->world_.is_chunk_protected(chunk_x, chunk_z)
		|| this->world_.revision_barrier_blocks_chunk(chunk_x, chunk_z))
		return (FT_ERR_PERMISSION_DENIED);
	uint32_t water_block = 0U;
	uint32_t above_block = 0U;
	if (!this->world_.block_id_at(block_x, block_y - 1, block_z,
			&water_block)
		|| water_block != VOXEL_GENERATOR_WATER_BLOCK_ID
		|| !this->world_.block_id_at(block_x, block_y, block_z, &above_block)
		|| above_block != GAME_VOXEL_AIR_BLOCK)
		return (FT_ERR_PERMISSION_DENIED);
	const double player_dx = this->camera_.x - boat.state.position_x;
	const double player_dy = this->camera_.y - boat.state.position_y;
	const double player_dz = this->camera_.z - boat.state.position_z;
	if (player_dx * player_dx + player_dy * player_dy
		+ player_dz * player_dz > 36.0)
		return (FT_ERR_OUT_OF_RANGE);
	EntityState next_state = boat.state;
	next_state.position_x = next_x;
	next_state.position_z = next_z;
	next_state.velocity_x = move_x;
	next_state.velocity_z = move_z;
	next_state.orientation_yaw = yaw;
	next_state.tick = this->world_.current_tick;
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	return (WorldBoatTransferTransaction::move_for_actor(
		this->world_item_save_path_, this->world_entities_,
		this->transaction_journal_, request_id, authenticated_actor_id,
		entity_id, expected_entity_revision, next_state, &snapshot_writer,
		new_entity_revision_out));
}

void GameSession::activate_configured_render_distance()
{
	if (!active_)
		return ;
	active_render_distance_ = Settings::instance().render_distance();
}

bool GameSession::is_ready_to_play() const
{
	/* Loading readiness is deliberately based on the minimum playable area,
	 * not the complete render-distance envelope. The persistent stream keeps
	 * filling distant chunks after gameplay begins. */
	const int32_t radius = WorldCoordinates::render_distance_to_chunk_radius(
		WorldCoordinates::MIN_RENDER_DISTANCE);
	const int32_t radius_sq = radius * radius;
	int32_t ready_chunks = 0;
	int32_t required_chunks = 0;

	if (!active_)
		return (false);
	for (int32_t z = -radius; z <= radius; ++z)
	{
		for (int32_t x = -radius; x <= radius; ++x)
		{
			if ((x * x) + (z * z) <= radius_sq)
			{
				const WorldChunk *chunk = world_.find_chunk(
					world_.center_chunk_x + x,
					world_.center_chunk_z + z);
				required_chunks += 1;
				/* A published chunk is not playable until its worker-produced
				 * mesh is complete. Counting only the chunk object lets loading
				 * finish while the renderer still has no geometry to draw. */
				if (chunk != nullptr
					&& game_session_mesh_is_drawable(chunk->mesh))
					ready_chunks += 1;
			}
		}
	}
	return (ready_chunks == required_chunks);
}

int GameSession::error_code() const
{
	return (error_code_);
}

int32_t GameSession::configure_regeneration_script_catalog(
	const uint8_t *bytes, uint32_t byte_count,
	uint64_t trusted_manifest_hash) noexcept
{
	std::vector<uint8_t> staged;

	if (active_ || bytes == nullptr || byte_count == 0U
		|| byte_count > 64U * 1024U * 1024U
		|| trusted_manifest_hash == 0U)
		return (FT_ERR_INVALID_ARGUMENT);
	if (!GameSession::authorize_script_catalog(
			this->script_catalog_authorizer_, bytes, byte_count,
			trusted_manifest_hash,
			this->script_catalog_authorizer_user_data_))
		return (FT_ERR_INVALID_OPERATION);
	try
	{
		staged.assign(bytes, bytes + byte_count);
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	regeneration_script_catalog_.swap(staged);
	trusted_script_manifest_hash_ = trusted_manifest_hash;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_script_catalog_authorizer(
	ScriptCatalogAuthorizer authorizer, void *user_data) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (authorizer == nullptr && user_data != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	this->script_catalog_authorizer_ = authorizer;
	this->script_catalog_authorizer_user_data_ = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_script_context_authorizer(
	ScriptContextAuthorizer authorizer, void *user_data) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if ((authorizer == nullptr && user_data != nullptr)
		|| (authorizer == nullptr && !this->_regeneration_script_context.empty()))
		return (FT_ERR_INVALID_ARGUMENT);
	this->_script_context_authorizer = authorizer;
	this->_script_context_authorizer_user_data = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_regeneration_script_context(
	const uint32_t *key_ids, const int64_t *values,
	uint32_t entry_count) noexcept
{
	std::vector<std::pair<uint32_t, int64_t>> staged;
	std::vector<ft_bool> staged_is_set;
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (entry_count > 64U
		|| (entry_count != 0U && (key_ids == nullptr || values == nullptr)))
		return (FT_ERR_INVALID_ARGUMENT);
	try
	{
		staged.reserve(entry_count);
		staged_is_set.assign(entry_count, FT_TRUE);
		uint32_t index = 0U;
		while (index < entry_count)
		{
			if (key_ids[index] == 0U
				|| (index != 0U && key_ids[index] <= key_ids[index - 1U]))
				return (FT_ERR_INVALID_ARGUMENT);
			if (this->_script_context_authorizer == nullptr
				|| this->_script_context_authorizer(key_ids[index], values[index],
					FT_TRUE, this->_script_context_authorizer_user_data) != FT_TRUE)
				return (FT_ERR_PERMISSION_DENIED);
			staged.emplace_back(key_ids[index], values[index]);
			++index;
		}
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	this->_regeneration_script_context.swap(staged);
	this->_regeneration_script_context_is_set.swap(staged_is_set);
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::set_regeneration_script_context_value(uint32_t key_id,
	int64_t value) noexcept
{
	std::size_t index = 0U;
	while (index < this->_regeneration_script_context.size())
	{
		auto &entry = this->_regeneration_script_context[index];
		if (entry.first == key_id)
		{
			if (this->_script_context_authorizer == nullptr
				|| this->_script_context_authorizer(key_id, value, FT_TRUE,
					this->_script_context_authorizer_user_data) != FT_TRUE)
				return (FT_ERR_PERMISSION_DENIED);
			const int64_t previous_value = entry.second;
			const ft_bool was_set = this->_regeneration_script_context_is_set[index];
			if (this->active_)
			{
				const int32_t result = this->regeneration_cards_.set_script_context_value(
					key_id, value);
				if (result != FT_ERR_SUCCESS)
					return (result);
			}
			entry.second = value;
			this->_regeneration_script_context_is_set[index] = FT_TRUE;
			if (this->active_)
			{
				const int32_t result = this->save_session_snapshot();
				if (result != FT_ERR_SUCCESS)
				{
					if (was_set == FT_TRUE)
						(void)this->regeneration_cards_.set_script_context_value(
							key_id, previous_value);
					else
						(void)this->regeneration_cards_.clear_script_context_value(key_id);
					entry.second = previous_value;
					this->_regeneration_script_context_is_set[index] = was_set;
					return (result);
				}
			}
			return (FT_ERR_SUCCESS);
		}
		++index;
	}
	return (FT_ERR_NOT_FOUND);
}

int32_t GameSession::clear_regeneration_script_context_value(uint32_t key_id) noexcept
{
	std::size_t index = 0U;
	while (index < this->_regeneration_script_context.size())
	{
		const auto &entry = this->_regeneration_script_context[index];
		if (entry.first == key_id)
		{
			if (this->_script_context_authorizer == nullptr
				|| this->_script_context_authorizer(key_id, entry.second, FT_FALSE,
					this->_script_context_authorizer_user_data) != FT_TRUE)
				return (FT_ERR_PERMISSION_DENIED);
			const ft_bool was_set = this->_regeneration_script_context_is_set[index];
			if (this->active_)
			{
				const int32_t result = this->regeneration_cards_.clear_script_context_value(key_id);
				if (result != FT_ERR_SUCCESS)
					return (result);
			}
			this->_regeneration_script_context_is_set[index] = FT_FALSE;
			if (this->active_)
			{
				const int32_t result = this->save_session_snapshot();
				if (result != FT_ERR_SUCCESS)
				{
					if (was_set == FT_TRUE)
						(void)this->regeneration_cards_.set_script_context_value(
							key_id, entry.second);
					this->_regeneration_script_context_is_set[index] = was_set;
					return (result);
				}
			}
			return (FT_ERR_SUCCESS);
		}
		++index;
	}
	return (FT_ERR_NOT_FOUND);
}

int32_t GameSession::configure_chunk_instability_policy(
	const WorldChunkInstabilityPolicy &policy) noexcept
{
	WorldChunkInstabilityStore validator;
	const int32_t result = validator.configure(policy);

	if (active_)
		return (FT_ERR_INVALID_OPERATION);
	if (ore_overgrowth_instability_delta_ > 0
		&& static_cast<uint32_t>(ore_overgrowth_instability_delta_)
			> policy.maximum_value)
		return (FT_ERR_OUT_OF_RANGE);
	if (ultimate_greed_instability_delta_ > 0
		&& static_cast<uint32_t>(ultimate_greed_instability_delta_)
			> policy.maximum_value)
		return (FT_ERR_OUT_OF_RANGE);
	if (biome_rupture_instability_delta_ > 0
		&& static_cast<uint32_t>(biome_rupture_instability_delta_)
			> policy.maximum_value)
		return (FT_ERR_OUT_OF_RANGE);
	if (volcano_mark_instability_delta_ > 0
		&& static_cast<uint32_t>(volcano_mark_instability_delta_)
			> policy.maximum_value)
		return (FT_ERR_OUT_OF_RANGE);
	if ((volatile_stabilizer_success_reduction_ > 0
			&& static_cast<uint32_t>(volatile_stabilizer_success_reduction_)
			> policy.maximum_value)
		|| (volatile_stabilizer_overload_surge_ > 0
			&& static_cast<uint32_t>(volatile_stabilizer_overload_surge_)
			> policy.maximum_value))
		return (FT_ERR_OUT_OF_RANGE);
	if (static_cast<uint32_t>(empty_draw_instability_delta_)
		> policy.maximum_value
		|| static_cast<uint32_t>(hand_overflow_instability_delta_)
			> policy.maximum_value)
		return (FT_ERR_OUT_OF_RANGE);
	if (result != FT_ERR_SUCCESS)
		return (result);
	chunk_instability_policy_ = policy;
	chunk_instability_policy_configured_ = true;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_crop_growth_policy(
	const CropGrowthPolicy &policy) noexcept
{
	static const uint32_t MAXIMUM_TICK_INTERVAL = 120000U;
	static const uint32_t MAXIMUM_ROLL_DIVISOR = 1000000U;
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (policy.tick_interval == 0U || policy.maturity_roll_divisor == 0U
		|| policy.wheat_minimum_light_level > 15U
		|| policy.paper_reed_minimum_light_level > 15U
		|| policy.hydration_radius > 8U)
		return (FT_ERR_INVALID_ARGUMENT);
	if (policy.tick_interval > MAXIMUM_TICK_INTERVAL
		|| policy.maturity_roll_divisor > MAXIMUM_ROLL_DIVISOR)
		return (FT_ERR_OUT_OF_RANGE);
	this->crop_growth_policy_ = policy;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_ore_overgrowth_instability_delta(
	int32_t positive_delta) noexcept
{
	if (active_)
		return (FT_ERR_INVALID_OPERATION);
	if (!chunk_instability_policy_configured_ || positive_delta <= 0
		|| static_cast<uint32_t>(positive_delta)
			> chunk_instability_policy_.maximum_value)
		return (FT_ERR_INVALID_ARGUMENT);
	ore_overgrowth_instability_delta_ = positive_delta;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_ultimate_greed_instability_delta(
	int32_t positive_delta) noexcept
{
	if (active_)
		return (FT_ERR_INVALID_OPERATION);
	if (!chunk_instability_policy_configured_ || positive_delta <= 0
		|| static_cast<uint32_t>(positive_delta)
			> chunk_instability_policy_.maximum_value)
		return (FT_ERR_INVALID_ARGUMENT);
	ultimate_greed_instability_delta_ = positive_delta;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_biome_rupture_instability_delta(
	int32_t positive_delta) noexcept
{
	if (active_)
		return (FT_ERR_INVALID_OPERATION);
	if (!chunk_instability_policy_configured_ || positive_delta <= 0
		|| static_cast<uint32_t>(positive_delta)
			> chunk_instability_policy_.maximum_value)
		return (FT_ERR_INVALID_ARGUMENT);
	biome_rupture_instability_delta_ = positive_delta;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_volcano_mark_instability_delta(
	int32_t positive_delta) noexcept
{
	if (active_)
		return (FT_ERR_INVALID_OPERATION);
	if (!chunk_instability_policy_configured_ || positive_delta <= 0
		|| static_cast<uint32_t>(positive_delta)
			> chunk_instability_policy_.maximum_value)
		return (FT_ERR_INVALID_ARGUMENT);
	volcano_mark_instability_delta_ = positive_delta;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_ruined_village_instability_delta(
	int32_t positive_delta) noexcept
{
	if (active_)
		return (FT_ERR_INVALID_OPERATION);
	if (!chunk_instability_policy_configured_ || positive_delta <= 0
		|| static_cast<uint32_t>(positive_delta)
			> chunk_instability_policy_.maximum_value)
		return (FT_ERR_INVALID_ARGUMENT);
	ruined_village_instability_delta_ = positive_delta;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_shipwreck_instability_delta(
	int32_t positive_delta) noexcept
{
	if (active_)
		return (FT_ERR_INVALID_OPERATION);
	if (!chunk_instability_policy_configured_ || positive_delta <= 0
		|| static_cast<uint32_t>(positive_delta)
			> chunk_instability_policy_.maximum_value)
		return (FT_ERR_INVALID_ARGUMENT);
	shipwreck_instability_delta_ = positive_delta;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_rare_structure_instability_deltas(
	int32_t pyramid_delta, int32_t canopy_delta,
	int32_t spider_nest_delta) noexcept
{
	if (active_)
		return (FT_ERR_INVALID_OPERATION);
	if (!chunk_instability_policy_configured_ || pyramid_delta <= 0
		|| canopy_delta <= 0 || spider_nest_delta <= 0
		|| static_cast<uint32_t>(pyramid_delta)
			> chunk_instability_policy_.maximum_value
		|| static_cast<uint32_t>(canopy_delta)
			> chunk_instability_policy_.maximum_value
		|| static_cast<uint32_t>(spider_nest_delta)
			> chunk_instability_policy_.maximum_value)
		return (FT_ERR_INVALID_ARGUMENT);
	pyramid_instability_delta_ = pyramid_delta;
	canopy_instability_delta_ = canopy_delta;
	spider_nest_instability_delta_ = spider_nest_delta;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_unstable_catalyst_instability_delta(
	int32_t positive_delta) noexcept
{
	if (active_)
		return (FT_ERR_INVALID_OPERATION);
	if (!chunk_instability_policy_configured_ || positive_delta <= 0
		|| static_cast<uint32_t>(positive_delta)
			> chunk_instability_policy_.maximum_value)
		return (FT_ERR_INVALID_ARGUMENT);
	unstable_catalyst_instability_delta_ = positive_delta;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_draw_instability_deltas(
	int32_t empty_draw_delta, int32_t hand_overflow_delta) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (!this->chunk_instability_policy_configured_
		|| empty_draw_delta < 0 || hand_overflow_delta < 0
		|| static_cast<uint32_t>(empty_draw_delta)
			> this->chunk_instability_policy_.maximum_value
		|| static_cast<uint32_t>(hand_overflow_delta)
			> this->chunk_instability_policy_.maximum_value)
		return (FT_ERR_CONFIGURATION);
	this->empty_draw_instability_delta_ = empty_draw_delta;
	this->hand_overflow_instability_delta_ = hand_overflow_delta;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_volatile_stabilizer_policy(
	const uint32_t *risk_basis_points, uint32_t risk_tier_count,
	int32_t success_reduction, int32_t overload_surge) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (!this->chunk_instability_policy_configured_
		|| risk_basis_points == nullptr || risk_tier_count == 0U
		|| risk_tier_count
			> RegenerationWorldRulesPolicy::MAXIMUM_STABILIZER_RISK_TIERS
		|| success_reduction <= 0 || overload_surge <= 0
		|| static_cast<uint32_t>(success_reduction)
			> this->chunk_instability_policy_.maximum_value
		|| static_cast<uint32_t>(overload_surge)
			> this->chunk_instability_policy_.maximum_value)
		return (FT_ERR_INVALID_ARGUMENT);
	for (uint32_t index = 0U; index < risk_tier_count; ++index)
		if (risk_basis_points[index] > 10000U
			|| (index > 0U
				&& risk_basis_points[index] < risk_basis_points[index - 1U]))
			return (FT_ERR_INVALID_ARGUMENT);
	this->volatile_stabilizer_risk_tier_count_ = risk_tier_count;
	std::copy(risk_basis_points, risk_basis_points + risk_tier_count,
		this->volatile_stabilizer_risk_basis_points_);
	std::fill(this->volatile_stabilizer_risk_basis_points_ + risk_tier_count,
		this->volatile_stabilizer_risk_basis_points_
			+ RegenerationWorldRulesPolicy::MAXIMUM_STABILIZER_RISK_TIERS,
		0U);
	this->volatile_stabilizer_success_reduction_ = success_reduction;
	this->volatile_stabilizer_overload_surge_ = overload_surge;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_volcano_mark_footprint(
	uint32_t chunk_width) noexcept
{
	if (active_)
		return (FT_ERR_INVALID_OPERATION);
	if (chunk_width < 9U || chunk_width > 16U)
		return (FT_ERR_INVALID_ARGUMENT);
	volcano_mark_footprint_chunks_ = chunk_width;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::get_regeneration_card_preview(
	uint32_t card_definition_id,
	RegenerationCardPreview *preview_out) const noexcept
{
	int32_t result;

	result = RegenerationCardSession::get_card_preview(card_definition_id,
		preview_out);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (card_definition_id
		== RegenerationCardSession::VOLCANO_MARK_CARD_DEFINITION_ID)
		preview_out->required_chunk_width =
			this->volcano_mark_footprint_chunks_;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_volcano_mark_use_authorizer(
	VolcanoMarkUseAuthorizer authorizer, void *user_data) noexcept
{
	if (active_)
		return (FT_ERR_INVALID_OPERATION);
	if (authorizer == nullptr && user_data != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	volcano_mark_use_authorizer_ = authorizer;
	volcano_mark_use_authorizer_user_data_ = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_boat_actor_authorizer(
	BoatActorAuthorizer authorizer, void *user_data) noexcept
{
	if (active_)
		return (FT_ERR_INVALID_OPERATION);
	if (authorizer == nullptr && user_data != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	boat_actor_authorizer_ = authorizer;
	boat_actor_authorizer_user_data_ = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_combat_actor_authorizer(
	CombatActorAuthorizer authorizer, void *user_data) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (authorizer == nullptr && user_data != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	this->combat_actor_authorizer_ = authorizer;
	this->combat_actor_authorizer_user_data_ = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_authenticated_actor_authorizer(
	AuthenticatedActorAuthorizer authorizer, void *user_data) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (authorizer == nullptr && user_data != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	this->authenticated_actor_authorizer_ = authorizer;
	this->authenticated_actor_authorizer_user_data_ = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_melee_attack_interval(
	uint32_t interval_ticks) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (interval_ticks == 0U || interval_ticks > 200U)
		return (FT_ERR_INVALID_ARGUMENT);
	this->melee_attack_interval_ticks_ = interval_ticks;
	this->next_melee_attack_tick_ = 0U;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::configure_boat_network_actor_resolver(
	BoatNetworkActorResolver resolver, void *user_data) noexcept
{
	if (this->active_)
		return (FT_ERR_INVALID_OPERATION);
	if (resolver == nullptr && user_data != nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	this->boat_network_actor_resolver_ = resolver;
	this->boat_network_actor_resolver_user_data_ = user_data;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::handle_network_boat_move(
	const uint8_t authenticated_public_key[32],
	const ProtocolBoatMoveIntentMessage &intent,
	ProtocolBoatMoveResultMessage &result, void *user_data) noexcept
{
	GameSession *session;
	uint64_t actor_id;
	uint64_t entity_revision;
	WorldEntitySnapshot entity_snapshot = {};
	int32_t action_result;

	if (authenticated_public_key == nullptr || user_data == nullptr)
		return (FT_ERR_INVALID_POINTER);
	session = static_cast<GameSession *>(user_data);
	result.session_id = intent.session_id;
	result.request_id = intent.request_id;
	result.entity_id = intent.entity_id;
	result.result_code = FT_ERR_PERMISSION_DENIED;
	result.entity_revision = 0U;
	if (session->boat_network_actor_resolver_ == nullptr)
		return (FT_ERR_SUCCESS);
	actor_id = 0U;
	if (!session->boat_network_actor_resolver_(authenticated_public_key,
			&actor_id, session->boat_network_actor_resolver_user_data_)
		|| actor_id == 0U)
		return (FT_ERR_SUCCESS);
	entity_revision = 0U;
	action_result = session->move_boat_for_actor(intent.request_id, actor_id,
		intent.entity_id, intent.expected_entity_revision, intent.next_x,
		intent.next_z, intent.yaw, &entity_revision);
	result.result_code = action_result;
	if (action_result != FT_ERR_SUCCESS)
		return (FT_ERR_SUCCESS);
	action_result = session->world_entities_.get(intent.entity_id,
		&entity_snapshot);
	if (action_result != FT_ERR_SUCCESS)
	{
		result.result_code = action_result;
		return (FT_ERR_SUCCESS);
	}
	if (entity_snapshot.revision != entity_revision)
	{
		result.result_code = FT_ERR_INVALID_STATE;
		return (FT_ERR_SUCCESS);
	}
	result.entity_revision = entity_revision;
	result.entity_state = entity_snapshot.state;
	return (FT_ERR_SUCCESS);
}

int GameSession::loading_tick(const RenderDistanceStrategy &strategy)
{
	const int32_t gen = strategy.generation_budget_for_frame(
		performance_frame_ms_, boost_enabled_);
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
	World::StreamDiagnostics diagnostics;
	#endif

	if (!active_)
		return (FT_ERR_INVALID_ARGUMENT);
	{
		std::lock_guard<std::recursive_mutex> session_lock(
			this->item_instance_transaction_mutex_);
		error_code_ = world_.update_around(
			static_cast<double>(player_character_.get_x()),
			static_cast<double>(player_character_.get_z()), gen,
			active_render_distance_);
	}
	if (error_code_ != FT_ERR_SUCCESS)
	{
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
		World::StreamDiagnostics failure = world_.stream_diagnostics();
		std::fprintf(stderr,
			"[Session] loading stream update failed error=%d last_error=%d "
			"frame=%llu pending=%zu retryable=%zu failed=%zu "
			"playable_failed=%zu remesh_pending=%zu\n",
			error_code_, world_.stream_last_error(),
			static_cast<unsigned long long>(failure.frame), failure.pending_count,
			failure.retryable_count, failure.failed_count,
			failure.playable_failed_count,
			failure.interactive_remesh_queue_depth);
		/* Positive Libft errors are recoverable outcomes (for example a
		 * temporarily full queue).  Keep the loading session alive and retry on
		 * the next tick; only negative errors are fatal here. */
	#endif
		if (error_code_ > 0)
			return (FT_ERR_SUCCESS);
	}
	if (error_code_ == FT_ERR_SUCCESS)
	{
		error_code_ = this->resume_requested_regeneration();
		if (error_code_ != FT_ERR_SUCCESS)
			return (error_code_);
	}
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
	diagnostics = world_.stream_diagnostics();
	if (error_code_ == FT_ERR_SUCCESS
		&& diagnostics.playable_failed_count != 0U
		&& diagnostics.frame % 120U == 0U)
	{
		std::fprintf(stderr,
			"World loading: playable retry pending last_error=%d retryable=%zu\n",
			world_.stream_last_error(), diagnostics.retryable_count);
	}
	if (error_code_ == FT_ERR_SUCCESS && diagnostics.frame % 120U == 0U
		&& !this->is_ready_to_play())
	{
		std::fprintf(stderr,
			"World loading: frame=%llu progress=%llu loaded=%d pending=%zu ready=%zu "
			"drawable=%zu/%zu active=%zu retry=%zu failed=%zu last_error=%d "
			"result_age_ns=%llu\n",
			static_cast<unsigned long long>(diagnostics.frame),
			static_cast<unsigned long long>(diagnostics.progress_frame),
			world_.loaded_chunk_count, diagnostics.pending_count,
			diagnostics.ready_count,
			diagnostics.playable_drawable_count,
			diagnostics.playable_required_count,
			diagnostics.active_generation_count,
			diagnostics.retryable_count, diagnostics.failed_count,
			diagnostics.last_error,
			static_cast<unsigned long long>(
				diagnostics.oldest_result_age_nanoseconds));
		this->report_loading_gaps();
	}
	#endif
	return (error_code_);
}

#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
void GameSession::report_loading_gaps() const
{
	const int32_t radius = WorldCoordinates::render_distance_to_chunk_radius(
		WorldCoordinates::MIN_RENDER_DISTANCE);
	const int32_t radius_squared = radius * radius;
	int32_t offset_z;
	int32_t gap_count;
	int32_t reported;

	gap_count = 0;
	reported = 0;
	offset_z = -radius;
	while (offset_z <= radius)
	{
		int32_t offset_x = -radius;
		while (offset_x <= radius)
		{
			if (offset_x * offset_x + offset_z * offset_z <= radius_squared)
			{
				const int32_t chunk_x = world_.center_chunk_x + offset_x;
				const int32_t chunk_z = world_.center_chunk_z + offset_z;
				const WorldChunk *chunk = world_.find_chunk(chunk_x, chunk_z);
				const bool drawable = chunk != nullptr
					&& game_session_mesh_is_drawable(chunk->mesh);
				if (!drawable)
				{
					gap_count += 1;
					if (reported < 4)
					{
						std::fprintf(stderr,
							"World loading: %s playable chunk=(%d,%d)\n",
							chunk == nullptr ? "missing" : "non-drawable",
							chunk_x, chunk_z);
						reported += 1;
					}
				}
			}
			offset_x += 1;
		}
		offset_z += 1;
	}
	if (gap_count > reported)
		std::fprintf(stderr,
			"World loading: additional_playable_gaps=%d\n",
			gap_count - reported);
}
#endif

GameSession::Action GameSession::handle_navigation()
{
	int32_t analytics_error;

	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::INPUT_DEVICE_POLL);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: input poll scope start failed (%d)\n",
			analytics_error);
	ft_dumb_controls_poll();
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: input poll scope end failed (%d)\n",
			analytics_error);
	/* Esc opens the pause menu (its Main menu button leaves the world),
	 * E the inventory with its 2 by 2 grid, as in Minecraft. */
	if (ft_dumb_control_was_pressed(FT_DUMB_CONTROL_BACK) == FT_TRUE
		|| ft_dumb_control_was_pressed(FT_DUMB_CONTROL_CONFIRM) == FT_TRUE)
		return (Action::OPEN_SETTINGS);
	if (ft_dumb_control_was_pressed(FT_DUMB_CONTROL_INVENTORY) == FT_TRUE)
	{
		this->crafting_table_open_ = false;
		return (Action::OPEN_INVENTORY);
	}
	/* M shows or hides the statistics overlay: FPS, triangles, cubes and
	 * chunks. */
	if (ft_dumb_control_was_pressed(FT_DUMB_CONTROL_SETTINGS) == FT_TRUE)
		Settings::instance().set_fps_overlay(!Settings::instance().fps_overlay());
	/* Tab shows or hides the list of connected players. */
	if (ft_dumb_control_was_pressed(FT_DUMB_CONTROL_PLAYER_LIST) == FT_TRUE)
		player_list_visible_ = !player_list_visible_;
	if (ft_dumb_control_was_pressed(FT_DUMB_CONTROL_BOOST) == FT_TRUE)
	{
		boost_enabled_ = !boost_enabled_;
		/* Do not carry a flying climb or dive into a fall. */
		camera_.vertical_velocity = 0.0;
	}
	return (Action::CONTINUE);
}

int32_t GameSession::process_spawner_deaths(
	const std::vector<WorldSpawnerDeath> &deaths) noexcept
{
	if (deaths.empty())
		return (FT_ERR_SUCCESS);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	std::vector<uint8_t> items_before;
	std::vector<uint8_t> entities_before;
	std::vector<uint8_t> recipe_book_before;
	int32_t result = this->recipe_catalog_.serialize_recipe_book(
		recipe_book_before);
	if (result == FT_ERR_SUCCESS)
		result = this->world_items_.serialize(items_before);
	if (result == FT_ERR_SUCCESS)
		result = GameSessionEntityState::serialize(this->world_entities_,
			this->world_spawners_, entities_before);
	for (const WorldSpawnerDeath &death : deaths)
	{
		WorldEntitySnapshot corpse = {};
		std::vector<MinecraftLootDrop> drops;
		if (result == FT_ERR_SUCCESS)
			result = MinecraftLootCatalog::resolve(death.loot_table_id,
				death.entity_id, drops);
		if (result == FT_ERR_SUCCESS)
		{
			MinecraftLootRecipeDiscovery discovery = {};
			const int32_t discovery_result =
				MinecraftLootCatalog::resolve_recipe_discovery(
					death.loot_table_id, &discovery);

			if (discovery_result == FT_ERR_SUCCESS)
			{
				const uint64_t source_event_id =
					(static_cast<uint64_t>(death.spawner_id) << 32U)
					| static_cast<uint64_t>(death.entity_id);
				ft_bool newly_unlocked = FT_FALSE;

				result = this->recipe_catalog_.grant_recipe_from_discovery(
					discovery.source_type_id, discovery.source_id,
					source_event_id, &newly_unlocked);
			}
			else if (discovery_result != FT_ERR_NOT_FOUND)
				result = discovery_result;
		}
		if (result == FT_ERR_SUCCESS)
		{
			result = this->world_entities_.get(death.entity_id, &corpse);
			if (result == FT_ERR_NOT_FOUND)
			{
				corpse.state.position_x = death.position_x;
				corpse.state.position_y = death.position_y;
				corpse.state.position_z = death.position_z;
				corpse.revision = 0U;
				result = FT_ERR_SUCCESS;
			}
		}
		for (const MinecraftLootDrop &loot_drop : drops)
		{
			ft_sharedptr<game_item> drop;
			uint64_t item_entity_id = 0U;
			const uint64_t owner_lock_until_tick = death.killer_actor_id == 0U
				? 0U : (this->world_.current_tick > UINT64_MAX - 40U
					? UINT64_MAX : this->world_.current_tick + 40U);
			if (result == FT_ERR_SUCCESS)
				result = this->item_catalog_.create_item(loot_drop.item_id,
					loot_drop.quantity, &drop);
			if (result == FT_ERR_SUCCESS)
				result = this->world_items_.spawn(drop,
					corpse.state.position_x, corpse.state.position_y,
					corpse.state.position_z, world_.current_tick,
					death.killer_actor_id, owner_lock_until_tick,
					&item_entity_id);
			if (result != FT_ERR_SUCCESS)
				break ;
		}
		if (result == FT_ERR_SUCCESS && corpse.revision != 0U)
			result = this->world_entities_.despawn(death.entity_id,
				corpse.revision);
		if (result == FT_ERR_SUCCESS)
			result = this->world_spawners_.acknowledge_death(death.spawner_id,
				death.entity_id);
		if (result != FT_ERR_SUCCESS)
			break ;
	}
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result == FT_ERR_SUCCESS)
		return (FT_ERR_SUCCESS);
	int32_t rollback_result = FT_ERR_SUCCESS;
	if (!items_before.empty())
		rollback_result = this->world_items_.deserialize(items_before.data(),
			items_before.size());
	if (rollback_result == FT_ERR_SUCCESS && !entities_before.empty())
		rollback_result = GameSessionEntityState::restore(entities_before.data(),
			entities_before.size(), this->world_entities_, this->world_spawners_);
	if (rollback_result == FT_ERR_SUCCESS && !recipe_book_before.empty())
		rollback_result = this->recipe_catalog_.restore_recipe_book(
			recipe_book_before.data(), recipe_book_before.size());
	return (rollback_result == FT_ERR_SUCCESS ? result : rollback_result);
}

int32_t GameSession::process_animal_production(
	const std::vector<WorldAnimalProductionEvent> &events) noexcept
{
	if (events.empty())
		return (FT_ERR_SUCCESS);
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	std::vector<uint8_t> items_before;
	int32_t result = this->world_items_.serialize(items_before);
	for (const WorldAnimalProductionEvent &event : events)
	{
		ft_sharedptr<game_item> egg;
		uint64_t item_entity_id = 0U;
		if (result == FT_ERR_SUCCESS)
			result = this->item_catalog_.create_item(
				MinecraftItemCatalog::EGG_ITEM_ID, 1, &egg);
		if (result == FT_ERR_SUCCESS)
			result = this->world_items_.spawn(egg, event.position_x,
				event.position_y, event.position_z, this->world_.current_tick,
				0U, 0U, &item_entity_id);
		if (result != FT_ERR_SUCCESS)
			break ;
	}
	if (result == FT_ERR_SUCCESS)
		result = this->save_session_snapshot();
	if (result == FT_ERR_SUCCESS)
		return (FT_ERR_SUCCESS);
	int32_t rollback_result = FT_ERR_SUCCESS;
	if (!items_before.empty())
		rollback_result = this->world_items_.deserialize(items_before.data(),
			items_before.size());
	for (const WorldAnimalProductionEvent &event : events)
	{
		WorldEntitySnapshot animal = {};
		if (rollback_result == FT_ERR_SUCCESS)
			rollback_result = this->world_entities_.get(
				event.animal_entity_id, &animal);
		if (rollback_result == FT_ERR_SUCCESS)
		{
			animal.state.tick = event.previous_tick;
			uint64_t new_revision = 0U;
			rollback_result = this->world_entities_.update(
				event.animal_entity_id, animal.revision, animal.state,
				&new_revision);
		}
		if (rollback_result != FT_ERR_SUCCESS)
			break ;
	}
	return (rollback_result == FT_ERR_SUCCESS ? result : rollback_result);
}

int32_t GameSession::advance_nearby_crop_growth() noexcept
{
	if (this->crop_growth_policy_.tick_interval == 0U
		|| this->crop_growth_policy_.maturity_roll_divisor == 0U)
		return (FT_ERR_INVALID_STATE);
	if (world_.current_tick % this->crop_growth_policy_.tick_interval != 0U)
		return (FT_ERR_SUCCESS);
	struct MaturedCrop
	{
		int32_t x;
		int32_t y;
		int32_t z;
		uint32_t immature_block;
		uint32_t mature_block;
	};
	std::vector<CropChunkGrowthDeadline> staged_deadlines;
	std::vector<std::pair<int32_t, int32_t>> due_chunks;
	std::vector<MaturedCrop> matured_crops;
	bool state_changed = false;
	int32_t result = FT_ERR_SUCCESS;
	try
	{
		staged_deadlines = this->crop_chunk_growth_deadlines_;
		due_chunks.reserve(9U);
		matured_crops.reserve(64U);
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	auto find_deadline = [&](int32_t chunk_x, int32_t chunk_z)
	{
		const CropChunkGrowthDeadline key = {chunk_x, chunk_z, 0U};
		return (std::lower_bound(staged_deadlines.begin(),
			staged_deadlines.end(), key, game_session_crop_deadline_less));
	};
	auto rollback_matured_crops = [&]() -> int32_t
	{
		for (std::vector<MaturedCrop>::reverse_iterator entry =
			matured_crops.rbegin(); entry != matured_crops.rend(); ++entry)
		{
			WorldChunk *chunk = world_.find_chunk_mutable(
				WorldCoordinates::floor_divide(entry->x,
					GAME_VOXEL_CHUNK_WIDTH),
				WorldCoordinates::floor_divide(entry->z,
					GAME_VOXEL_CHUNK_DEPTH));
			if (chunk == nullptr)
				return (FT_ERR_NOT_FOUND);
			const int32_t rollback_result = world_.replace_block_state_at(
				entry->x, entry->y, entry->z, entry->mature_block,
				entry->immature_block, chunk->voxel_revision);
			if (rollback_result != FT_ERR_SUCCESS)
				return (rollback_result);
		}
		return (FT_ERR_SUCCESS);
	};
	const int32_t center_x = static_cast<int32_t>(std::floor(camera_.x));
	const int32_t center_y = static_cast<int32_t>(std::floor(camera_.y));
	const int32_t center_z = static_cast<int32_t>(std::floor(camera_.z));
	for (int32_t y = std::max(1, center_y - 16);
		y <= std::min(GAME_VOXEL_CHUNK_HEIGHT - 1, center_y + 16); ++y)
	{
		for (int32_t z = center_z - 8; z <= center_z + 8; ++z)
		{
			for (int32_t x = center_x - 8; x <= center_x + 8; ++x)
			{
				uint32_t block_id = GAME_VOXEL_AIR_BLOCK;
				if (!world_.block_id_at(x, y, z, &block_id)
					|| (block_id
						!= VOXEL_GENERATOR_WHEAT_CROP_IMMATURE_BLOCK_ID
						&& block_id
							!= VOXEL_GENERATOR_PAPER_REED_IMMATURE_BLOCK_ID))
					continue;
				const int32_t chunk_x = WorldCoordinates::floor_divide(x,
					GAME_VOXEL_CHUNK_WIDTH);
				const int32_t chunk_z = WorldCoordinates::floor_divide(z,
					GAME_VOXEL_CHUNK_DEPTH);
			auto deadline = find_deadline(chunk_x, chunk_z);
			if (deadline == staged_deadlines.end()
				|| deadline->chunk_x != chunk_x
				|| deadline->chunk_z != chunk_z)
			{
				if (staged_deadlines.size() >= 4096U)
				{
					result = FT_ERR_FULL;
					break;
				}
				try
				{
					deadline = staged_deadlines.insert(deadline,
						{chunk_x, chunk_z, world_.current_tick});
				}
				catch (const std::bad_alloc &)
				{
					result = FT_ERR_NO_MEMORY;
					break;
				}
				state_changed = true;
			}
			if (deadline->next_growth_tick > world_.current_tick)
				continue;
			const std::pair<int32_t, int32_t> chunk_key(chunk_x, chunk_z);
			if (std::find(due_chunks.begin(), due_chunks.end(), chunk_key)
				== due_chunks.end())
				due_chunks.push_back(chunk_key);
			const bool wheat_crop = block_id
				== VOXEL_GENERATOR_WHEAT_CROP_IMMATURE_BLOCK_ID;
			uint32_t soil_block_id = GAME_VOXEL_AIR_BLOCK;
			if (!world_.block_id_at(x, y - 1, z, &soil_block_id)
				|| (wheat_crop
					? soil_block_id != VOXEL_GENERATOR_FARMLAND_BLOCK_ID
					: (soil_block_id != VOXEL_GENERATOR_GRASS_BLOCK_ID
						&& soil_block_id != VOXEL_GENERATOR_DIRT_BLOCK_ID
						&& soil_block_id != VOXEL_GENERATOR_MUD_BLOCK_ID
						&& soil_block_id != VOXEL_GENERATOR_SAND_BLOCK_ID)))
				continue;
			/* Unloaded water cells do not hydrate soil. */
			if (wheat_crop
				? !world_.farmland_is_hydrated(x, y - 1, z,
					this->crop_growth_policy_.hydration_radius)
				: !world_.has_water_source_near(x, y - 1, z,
					this->crop_growth_policy_.hydration_radius))
				continue;
			uint8_t light_level = 0U;
			if (!world_.light_level_at(x, y, z, &light_level)
				|| light_level < (wheat_crop
					? this->crop_growth_policy_.wheat_minimum_light_level
					: this->crop_growth_policy_
						.paper_reed_minimum_light_level))
				continue;
			const uint32_t hash = static_cast<uint32_t>(x) * 73856093U
				^ static_cast<uint32_t>(y) * 19349663U
				^ static_cast<uint32_t>(z) * 83492791U
				^ static_cast<uint32_t>(world_.current_tick
					/ this->crop_growth_policy_.tick_interval);
			if (hash % this->crop_growth_policy_.maturity_roll_divisor != 0U)
				continue;
			const WorldChunk *chunk = world_.find_chunk(chunk_x, chunk_z);
			if (chunk == nullptr)
				continue;
			const uint32_t mature_block = wheat_crop
				? VOXEL_GENERATOR_WHEAT_CROP_MATURE_BLOCK_ID
				: VOXEL_GENERATOR_PAPER_REED_BLOCK_ID;
			if (matured_crops.size() >= 4096U)
			{
				result = FT_ERR_FULL;
				break;
			}
			try
			{
				matured_crops.push_back({x, y, z, block_id, mature_block});
			}
			catch (const std::bad_alloc &)
			{
				result = FT_ERR_NO_MEMORY;
				break;
			}
			result = world_.replace_block_state_at(x, y, z, block_id,
				mature_block, chunk->voxel_revision);
			if (result == FT_ERR_SUCCESS)
				state_changed = true;
			else
			{
				matured_crops.pop_back();
				if (result == FT_ERR_INVALID_STATE)
					result = FT_ERR_SUCCESS;
				else
					break;
			}
			if (result != FT_ERR_SUCCESS)
				break;
		}
		if (result != FT_ERR_SUCCESS)
			break;
	}
	if (result != FT_ERR_SUCCESS)
		break;
	}
	if (result == FT_ERR_SUCCESS)
	{
		if (std::numeric_limits<uint64_t>::max() - world_.current_tick
			< this->crop_growth_policy_.tick_interval)
			result = FT_ERR_OUT_OF_RANGE;
		else
			for (const std::pair<int32_t, int32_t> &chunk_key : due_chunks)
			{
				auto deadline = find_deadline(chunk_key.first,
					chunk_key.second);
				if (deadline == staged_deadlines.end()
					|| deadline->chunk_x != chunk_key.first
					|| deadline->chunk_z != chunk_key.second)
				{
					result = FT_ERR_INVALID_STATE;
					break;
				}
				deadline->next_growth_tick = world_.current_tick
					+ this->crop_growth_policy_.tick_interval;
				state_changed = true;
			}
	}
	if (result != FT_ERR_SUCCESS)
	{
		const int32_t rollback_result = rollback_matured_crops();
		return (rollback_result == FT_ERR_SUCCESS ? result : rollback_result);
	}
	if (!state_changed)
		return (FT_ERR_SUCCESS);
	this->crop_chunk_growth_deadlines_.swap(staged_deadlines);
	if (!this->active_)
		return (FT_ERR_SUCCESS);
	result = this->save_session_snapshot();
	if (result == FT_ERR_SUCCESS)
		return (FT_ERR_SUCCESS);
	this->crop_chunk_growth_deadlines_.swap(staged_deadlines);
	const int32_t rollback_result = rollback_matured_crops();
	return (rollback_result == FT_ERR_SUCCESS ? result : rollback_result);
}

int32_t GameSession::query_equipped_armor_cached(
	uint32_t *armor_points_out) noexcept
{
	const int32_t character_slots[] = {EQUIP_HEAD, EQUIP_CHEST,
		EQUIP_LEGS, EQUIP_FEET};
	uint64_t fingerprint[16] = {};
	if (armor_points_out == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	for (uint32_t index = 0U;
		index < sizeof(character_slots) / sizeof(character_slots[0]); ++index)
	{
		ft_sharedptr<game_item> item;
		const int32_t read_result = this->player_character_.read_equipped_item(
			character_slots[index], item);
		if (read_result != FT_ERR_SUCCESS)
			return (read_result);
		if (item)
		{
			const std::size_t offset = index * 4U;
			fingerprint[offset] = static_cast<uint64_t>(
				static_cast<int64_t>(item->get_item_id()));
			fingerprint[offset + 1U] = item->get_instance_id();
			fingerprint[offset + 2U] = static_cast<uint64_t>(
				static_cast<int64_t>(item->get_modifier1_id()));
			fingerprint[offset + 3U] = static_cast<uint64_t>(
				static_cast<int64_t>(item->get_modifier1_value()));
		}
	}
	if (this->equipped_armor_cache_valid_
		&& std::memcmp(fingerprint, this->equipped_armor_fingerprint_,
			sizeof(fingerprint)) == 0)
	{
		*armor_points_out = this->equipped_armor_points_cache_;
		return (FT_ERR_SUCCESS);
	}
	uint32_t armor_points = 0U;
	const int32_t result = game_session_query_equipped_armor(
		this->player_character_, this->item_catalog_, &armor_points);
	if (result != FT_ERR_SUCCESS)
	{
		this->equipped_armor_cache_valid_ = false;
		return (result);
	}
	std::memcpy(this->equipped_armor_fingerprint_, fingerprint,
		sizeof(fingerprint));
	this->equipped_armor_points_cache_ = armor_points;
	this->equipped_armor_cache_valid_ = true;
	*armor_points_out = armor_points;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::query_main_hand_equipment_rule_cached(
	const game_item &item, MinecraftEquipmentRule *rule_out) noexcept
{
	uint64_t fingerprint[4];
	MinecraftEquipmentRule rule = {};
	int32_t error;
	if (rule_out == nullptr)
		return (FT_ERR_INVALID_ARGUMENT);
	fingerprint[0] = static_cast<uint64_t>(
		static_cast<int64_t>(item.get_item_id()));
	fingerprint[1] = item.get_instance_id();
	fingerprint[2] = static_cast<uint64_t>(
		static_cast<int64_t>(item.get_modifier1_id()));
	fingerprint[3] = static_cast<uint64_t>(
		static_cast<int64_t>(item.get_modifier1_value()));
	if (this->main_hand_rule_cache_valid_
		&& std::memcmp(fingerprint, this->main_hand_rule_fingerprint_,
			sizeof(fingerprint)) == 0)
	{
		*rule_out = this->main_hand_rule_cache_;
		return (FT_ERR_SUCCESS);
	}
	error = this->item_catalog_.resolve_equipment_rule(item.get_item_id(),
		&rule);
	if (error != FT_ERR_SUCCESS)
	{
		this->main_hand_rule_cache_valid_ = false;
		return (error);
	}
	std::memcpy(this->main_hand_rule_fingerprint_, fingerprint,
		sizeof(fingerprint));
	this->main_hand_rule_cache_ = rule;
	this->main_hand_rule_cache_valid_ = true;
	*rule_out = rule;
	return (FT_ERR_SUCCESS);
}

GameSession::Action GameSession::tick_world(double delta_seconds,
	const RenderDistanceStrategy &strategy, bool primary_pressed,
	bool secondary_pressed, bool checkpoint_pending)
{
	int			gen;
	int32_t analytics_error;
	bool prepare_started = false;
	RuntimeAnalyticsTimer simulation_timer(RuntimeAnalyticsScope::WORLD_SIMULATION);

	world_.advance_tick();
	if (this->active_ && this->world_loom_start_committed_
		&& !this->world_.revision_replaying_completed_generation()
		&& this->revision_clock_provider_ != nullptr)
	{
		const int32_t expiry_result =
			this->process_due_regeneration_choice_expiry();
		if (expiry_result != FT_ERR_SUCCESS)
		{
			error_code_ = expiry_result;
			return (Action::FAILED);
		}
	}
	if (this->shield_guard_active_
		&& world_.current_tick >= this->shield_guard_until_tick_)
	{
		this->shield_guard_active_ = false;
		this->shield_guard_until_tick_ = 0U;
		this->shield_guard_cooldown_until_tick_ =
			world_.current_tick > UINT64_MAX - 20U
				? UINT64_MAX : world_.current_tick + 20U;
	}
	{
		const RuntimeAnalyticsTimer crop_timer(RuntimeAnalyticsScope::SIMULATION_CROPS);
		if (this->advance_nearby_crop_growth() != FT_ERR_SUCCESS)
			return (Action::FAILED);
	}
	/* Water and lava flow, near the player. */
	fluids_.update(world_, camera_.x, camera_.z, delta_seconds);
	/* Saplings grow into trees and grass spreads. */
	plants_.update(world_, camera_.x, camera_.z, delta_seconds);
	{
		const RuntimeAnalyticsTimer animal_timer(RuntimeAnalyticsScope::SIMULATION_ANIMALS);
		bool animal_state_changed = false;
		std::vector<WorldAnimalProductionEvent> animal_production;
		std::vector<WorldHostileAttackEvent> hostile_attacks;
		std::vector<WorldHostileShot> hostile_shots;
		/* Hostile mobs are simulated separately, by elapsed time rather than by
		 * frame, so animals no longer move or attack on their behalf. */
		const int32_t animal_result = WorldAnimalSimulation::tick(world_,
			world_entities_, camera_.x, camera_.y, camera_.z,
			world_.current_tick, &animal_state_changed, &animal_production,
			&hostile_attacks, false);
		if (animal_result != FT_ERR_SUCCESS)
		{
			error_code_ = animal_result;
			return (Action::FAILED);
		}
		{
			std::vector<WorldHostileAttackEvent> mob_attacks;
			const int32_t hostile_result = hostile_mobs_.update(world_,
				world_entities_, camera_.x, camera_.y, camera_.z,
				delta_seconds, this->player_character_.get_hit_points() > 0
				&& !world_.revision_barriers_active(), &mob_attacks,
				&hostile_shots);

			if (hostile_result != FT_ERR_SUCCESS)
			{
				error_code_ = hostile_result;
				return (Action::FAILED);
			}
			hostile_attacks.insert(hostile_attacks.end(), mob_attacks.begin(),
				mob_attacks.end());
		}
		{
			const RuntimeAnalyticsTimer projectile_timer(RuntimeAnalyticsScope::SIMULATION_PROJECTILES);
			const int32_t projectile_result = this->step_projectiles(
				delta_seconds, hostile_attacks, hostile_shots);
			if (projectile_result != FT_ERR_SUCCESS)
			{
				error_code_ = projectile_result;
				return (Action::FAILED);
			}
		}
		{
			std::vector<VillagerEvent> villager_events;
			const int32_t villager_result = this->villagers_.update(world_,
				world_entities_, camera_.x, camera_.y, camera_.z, delta_seconds,
				&villager_events);

			if (villager_result != FT_ERR_SUCCESS)
			{
				error_code_ = villager_result;
				return (Action::FAILED);
			}
			for (const VillagerEvent &event : villager_events)
				this->game_audio_.villager_talk(event.x, event.y, event.z);
		}
		this->play_mob_ambience(delta_seconds);
		if (!animal_production.empty()
			&& this->process_animal_production(animal_production)
				!= FT_ERR_SUCCESS)
			return (Action::FAILED);
		if (!hostile_attacks.empty()
			&& this->player_character_.get_hit_points() > 0)
		{
			uint32_t equipped_armor_points = 0U;
			uint32_t shield_guard_reduction = 0U;
			const int32_t armor_query_result =
				this->query_equipped_armor_cached(&equipped_armor_points);
			if (armor_query_result != FT_ERR_SUCCESS)
			{
				error_code_ = armor_query_result;
				return (Action::FAILED);
			}
			if (this->shield_guard_active_
				&& world_.current_tick < this->shield_guard_until_tick_)
			{
				const int32_t shield_query_result =
					game_session_query_shield_guard(this->player_character_,
						this->item_catalog_, &shield_guard_reduction);
				if (shield_query_result != FT_ERR_SUCCESS
					|| shield_guard_reduction == 0U)
				{
					this->shield_guard_active_ = false;
					this->shield_guard_until_tick_ = 0U;
					shield_guard_reduction = 0U;
				}
			}
			const int32_t hit_points_before =
				this->player_character_.get_hit_points();
			const int32_t physical_armor_before =
				this->player_character_.get_current_physical_armor();
			const int32_t magic_armor_before =
				this->player_character_.get_current_magic_armor();
			const int32_t character_x_before =
				this->player_character_.get_x();
			const int32_t character_y_before =
				this->player_character_.get_y();
			const int32_t character_z_before =
				this->player_character_.get_z();
			const Camera camera_before = this->camera_;
			int32_t armor_modifier_id_before[4] = {};
			int32_t armor_modifier_value_before[4] = {};
			ft_bool armor_wear_applied[4] = {FT_FALSE, FT_FALSE,
				FT_FALSE, FT_FALSE};
			int32_t shield_modifier_id_before = 0;
			int32_t shield_modifier_value_before = 0;
			ft_bool shield_wear_applied = FT_FALSE;
			uint32_t hostile_attacks_resolved = 0U;
			uint32_t shield_hits_blocked = 0U;
			for (const WorldHostileAttackEvent &attack : hostile_attacks)
			{
				const int32_t current_hit_points =
					this->player_character_.get_hit_points();
				if (current_hit_points <= 0)
					break ;
				const int32_t bounded_damage = std::min(attack.damage,
					current_hit_points);
				const double source_x = attack.source_x - this->camera_.x;
				const double source_z = attack.source_z - this->camera_.z;
				const double source_length = std::sqrt(source_x * source_x
					+ source_z * source_z);
				const double facing_dot = source_length > 0.0001
					? (source_x * std::sin(this->camera_.yaw)
						+ source_z * std::cos(this->camera_.yaw)) / source_length
					: -1.0;
				const bool shield_blocks = shield_guard_reduction > 0U
					&& facing_dot >= 0.5;
				const uint32_t total_reduction = equipped_armor_points
					+ (shield_blocks ? shield_guard_reduction : 0U);
				if (shield_blocks && shield_hits_blocked
					< std::numeric_limits<uint32_t>::max())
					shield_hits_blocked += 1U;
				const int32_t armor_reduction = static_cast<int32_t>(
					std::min<uint32_t>(total_reduction,
						static_cast<uint32_t>(std::max(0,
							bounded_damage - 1))));
				const int32_t mitigated_damage = std::max(1,
					bounded_damage - armor_reduction);
				this->player_character_.take_damage(mitigated_damage,
					FT_DAMAGE_PHYSICAL);
				{
					WorldEntitySnapshot attacker = {};
					const bool attacker_known = this->world_entities_.get(
							attack.hostile_entity_id, &attacker) == FT_ERR_SUCCESS;

					if (attack.ranged)
						this->game_audio_.arrow_hit_player();
					else
						this->game_audio_.hostile_attack(attack.source_x,
							this->camera_.y - 1.0, attack.source_z,
							attacker_known, attacker.state.type,
							attack.damage);
					this->game_audio_.player_hurt();
				}
				if (hostile_attacks_resolved
					< std::numeric_limits<uint32_t>::max())
					hostile_attacks_resolved += 1U;
			}
			if (hostile_attacks_resolved != 0U)
			{
				const int32_t wear_result =
					game_session_apply_equipped_armor_wear(
						this->player_character_, this->item_catalog_,
						hostile_attacks_resolved, armor_modifier_id_before,
						armor_modifier_value_before, armor_wear_applied);
				if (wear_result != FT_ERR_SUCCESS)
				{
					const int32_t restore_result =
						game_session_restore_equipped_armor_wear(
						this->player_character_, armor_modifier_id_before,
						armor_modifier_value_before, armor_wear_applied);
					this->player_character_.set_hit_points(hit_points_before);
					this->player_character_.set_current_physical_armor(
						physical_armor_before);
					this->player_character_.set_current_magic_armor(
						magic_armor_before);
					error_code_ = restore_result == FT_ERR_SUCCESS
						? wear_result : FT_ERR_INVALID_STATE;
					return (Action::FAILED);
				}
			}
			if (shield_hits_blocked != 0U)
			{
				const int32_t wear_result = game_session_apply_shield_wear(
					this->player_character_, this->item_catalog_,
					shield_hits_blocked, &shield_modifier_id_before,
					&shield_modifier_value_before, &shield_wear_applied);
				if (wear_result != FT_ERR_SUCCESS)
				{
					const int32_t armor_restore_result =
						game_session_restore_equipped_armor_wear(
						this->player_character_, armor_modifier_id_before,
						armor_modifier_value_before, armor_wear_applied);
					const int32_t shield_restore_result =
						game_session_restore_shield_wear(
							this->player_character_, shield_modifier_id_before,
							shield_modifier_value_before, shield_wear_applied);
					this->player_character_.set_hit_points(hit_points_before);
					this->player_character_.set_current_physical_armor(
						physical_armor_before);
					this->player_character_.set_current_magic_armor(
						magic_armor_before);
					error_code_ = armor_restore_result == FT_ERR_SUCCESS
						&& shield_restore_result == FT_ERR_SUCCESS
						? wear_result : FT_ERR_INVALID_STATE;
					return (Action::FAILED);
				}
			}
			/* At 0 hit points update_vitals shows the death screen and
			 * respawns the player when asked. */
			if (this->save_session_snapshot() != FT_ERR_SUCCESS)
			{
				const int32_t checkpoint_error = error_code_;
				const int32_t armor_restore_error =
					game_session_restore_equipped_armor_wear(
					this->player_character_, armor_modifier_id_before,
					armor_modifier_value_before, armor_wear_applied);
				const int32_t shield_restore_error =
					game_session_restore_shield_wear(
						this->player_character_, shield_modifier_id_before,
						shield_modifier_value_before, shield_wear_applied);
				this->camera_ = camera_before;
				this->player_character_.set_hit_points(hit_points_before);
				this->player_character_.set_current_physical_armor(
					physical_armor_before);
				this->player_character_.set_current_magic_armor(
					magic_armor_before);
				this->player_character_.set_x(character_x_before);
				this->player_character_.set_y(character_y_before);
				this->player_character_.set_z(character_z_before);
				if (armor_restore_error != FT_ERR_SUCCESS)
					error_code_ = armor_restore_error;
				else if (shield_restore_error != FT_ERR_SUCCESS)
					error_code_ = shield_restore_error;
				else
					error_code_ = checkpoint_error;
				return (Action::FAILED);
			}
		}
		if (animal_state_changed && world_.current_tick % 600U == 0U
			&& animal_production.empty()
			&& this->save_session_snapshot() != FT_ERR_SUCCESS)
			return (Action::FAILED);
	}
	{
		const RuntimeAnalyticsTimer spawner_timer(RuntimeAnalyticsScope::SIMULATION_SPAWNERS);
		std::vector<WorldSpawnerDeath> pending_deaths;
		bool spawner_state_changed = false;
		const int32_t spawner_error = this->world_spawners_.tick(
			world_.current_tick, this->world_entities_, pending_deaths,
			&spawner_state_changed, &this->world_);
		if (spawner_error != FT_ERR_SUCCESS)
		{
			std::fprintf(stderr,
				"[Session] hostile spawner tick failed error=%d\n",
				spawner_error);
			return (Action::FAILED);
		}
		if (!pending_deaths.empty())
		{
			const int32_t drop_error = this->process_spawner_deaths(
				pending_deaths);
		if (drop_error != FT_ERR_SUCCESS)
		{
			std::fprintf(stderr,
				"[Session] hostile death loot checkpoint failed error=%d\n",
				drop_error);
			return (Action::FAILED);
		}
		}
		else if (spawner_state_changed)
		{
			const int32_t checkpoint_error = this->save_session_snapshot();
			if (checkpoint_error != FT_ERR_SUCCESS)
			{
				std::fprintf(stderr,
					"[Session] hostile spawner checkpoint failed error=%d\n",
					checkpoint_error);
				return (Action::FAILED);
			}
		}
	}
	if (std::isfinite(delta_seconds) && delta_seconds > 0.0)
		processing_tick_accumulator_ = std::min(60.0,
			processing_tick_accumulator_ + delta_seconds * 20.0);
	{
		const RuntimeAnalyticsTimer furnace_timer(RuntimeAnalyticsScope::SIMULATION_FURNACES);
		const uint32_t elapsed_ticks = static_cast<uint32_t>(
			processing_tick_accumulator_);
		uint32_t completed_jobs = 0U;
		uint32_t pending_outputs = 0U;
		uint32_t processing_job_count = 0U;
		int32_t process_error = recipe_catalog_.get_processing_job_count(
			&processing_job_count);
		/* A prepared advance was journaled only after every affected furnace
		 * passed continuity authorization. Finish that accepted transaction
		 * before consulting current station state; otherwise destroying a
		 * furnace after prepare could strand a durable transaction forever. */
		if (process_error == FT_ERR_SUCCESS && processing_job_count != 0U)
		{
			const GameSessionSnapshotWriter snapshot_writer = {
				&GameSession::save_snapshot_callback, this};
			process_error = WorldItemProcessingAdvanceTransaction::recover_pending(
				world_item_save_path_, player_character_, world_items_,
				recipe_catalog_, transaction_journal_, &snapshot_writer);
		}
		if (process_error == FT_ERR_SUCCESS && elapsed_ticks > 0U)
			process_error = recipe_catalog_.get_processing_job_count(
				&processing_job_count);
		std::vector<uint64_t> authorized_processing_job_ids;
		if (process_error == FT_ERR_SUCCESS && elapsed_ticks > 0U
			&& processing_job_count != 0U)
		{
			std::vector<MinecraftRecipeCatalog::ProcessingStationContext>
				station_contexts;
			process_error = recipe_catalog_.get_processing_station_contexts(
				station_contexts);
			if (process_error == FT_ERR_SUCCESS
				&& station_contexts.size() != processing_job_count)
				process_error = FT_ERR_INVALID_STATE;
			if (process_error == FT_ERR_SUCCESS
				&& processing_station_continuity_validator_ != nullptr)
			{
				try
				{
					authorized_processing_job_ids.reserve(
						station_contexts.size());
				}
				catch (const std::bad_alloc &)
				{
					process_error = FT_ERR_NO_MEMORY;
				}
			}
			for (const MinecraftRecipeCatalog::ProcessingStationContext
				&station : station_contexts)
			{
				if (process_error != FT_ERR_SUCCESS)
					break ;
				if (processing_station_continuity_validator_
					&& processing_station_continuity_validator_(
						static_cast<uint32_t>(
							MinecraftRecipeCatalog::FURNACE_STATION_ID),
						station.station_x, station.station_y, station.station_z,
						station.expected_station_revision,
						processing_station_continuity_user_data_))
				{
					try
					{
						authorized_processing_job_ids.push_back(
							station.request_id);
					}
					catch (const std::bad_alloc &)
					{
						process_error = FT_ERR_NO_MEMORY;
					}
				}
			}
		}
		uint64_t advance_request_id = 0U;
		if (process_error == FT_ERR_SUCCESS && elapsed_ticks > 0U
			&& !authorized_processing_job_ids.empty())
			process_error = transaction_journal_.next_request_id(
				WorldItemProcessingAdvanceTransaction::journal_scope(),
				&advance_request_id);
		if (process_error == FT_ERR_SUCCESS && elapsed_ticks > 0U
			&& !authorized_processing_job_ids.empty())
		{
			const GameSessionSnapshotWriter snapshot_writer = {
				&GameSession::save_snapshot_callback, this};
			process_error = WorldItemProcessingAdvanceTransaction::execute(
				world_item_save_path_, player_character_, world_items_,
				recipe_catalog_, transaction_journal_, advance_request_id,
				authorized_processing_job_ids, elapsed_ticks, 64U,
				&completed_jobs, &pending_outputs, &snapshot_writer);
		}
		if (process_error != FT_ERR_SUCCESS)
		{
			std::fprintf(stderr,
				"[Session] furnace processing tick failed error=%d\n",
				process_error);
			return (Action::FAILED);
		}
		processing_tick_accumulator_ -= elapsed_ticks;
	}
	simulation_timer.finish();
	if (!this->dead_)
		this->update_camera_movement(delta_seconds);
	this->update_vitals(delta_seconds);
	this->update_hotbar();
	error_code_ = update_revision_occupancy();
	if (error_code_ != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr,
			"[Session] failed to update occupied regeneration chunks error=%d\n",
			error_code_);
		return (Action::FAILED);
	}
	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::BLOCK_INTERACTION);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: interaction scope start failed (%d)\n",
			analytics_error);
	if (primary_pressed)
	{
		/* Every primary press swings the arm, hit or miss. */
		this->arm_.trigger_swing();
		int32_t interaction_error = this->try_attack_aimed_entity();
		if (interaction_error == FT_ERR_SUCCESS)
			this->game_audio_.player_attack(this->camera_, true);
		if (interaction_error == FT_ERR_NOT_FOUND)
		{
			std::lock_guard<std::recursive_mutex> item_instance_lock(
				this->item_instance_transaction_mutex_);
			const GameSessionSnapshotWriter snapshot_writer = {
				&GameSession::save_snapshot_callback, this, nullptr,
				&GameSession::save_mining_checkpoint_callback};
			interaction_error = BlockInteractor::try_delete_target_block(
				&world_, camera_, item_catalog_, world_items_,
				transaction_journal_, &snapshot_writer, world_item_save_path_,
				0U, world_.current_tick,
				&player_character_.get_inventory(), &player_character_,
				&this->pending_mining_prepare_);
			prepare_started = this->pending_mining_prepare_ != 0U;
		}
		if (interaction_error != FT_ERR_SUCCESS)
		{
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
			std::fprintf(stderr,
				"[Session] primary interaction failed error=%d\n",
				interaction_error);
	#endif
		}
	}
	if (ft_dumb_control_was_pressed(FT_DUMB_CONTROL_MOUSE_TERTIARY) == FT_TRUE)
	{
		int32_t interaction_error = BlockInteractor::try_pick_target_block(
			&world_, camera_, &selected_block_id_);
		if (interaction_error != FT_ERR_SUCCESS)
		{
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
			std::fprintf(stderr, "[Session] pick interaction failed error=%d\n",
				interaction_error);
	#endif
		}
	}
	this->update_bow(delta_seconds);
	if (secondary_pressed && !this->bow_held_)
	{
		int32_t interaction_error = this->try_open_trade();
		if (interaction_error == FT_ERR_NOT_FOUND)
			interaction_error = this->try_open_crafting_table();
		if (interaction_error == FT_ERR_NOT_FOUND)
		{
			interaction_error = this->try_place_selected_inventory_block(true);
			prepare_started = this->pending_placement_ != nullptr;
		}
		if (interaction_error != FT_ERR_SUCCESS)
		{
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
			std::fprintf(stderr, "[Session] place interaction failed error=%d\n",
				interaction_error);
	#endif
		}
	}
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: interaction scope end failed (%d)\n",
			analytics_error);
	if (primary_pressed && !prepare_started)
	{
		std::lock_guard<std::recursive_mutex> lock(this->item_instance_transaction_mutex_);
		if (this->pending_block_result_checkpoint_)
		{
			/* An empty swing or failed prepare leaves the previous break's
			 * result to be saved on its own before more simulation runs. */
			error_code_ = this->advance_save_checkpoint(false);
			if (error_code_ != FT_ERR_SUCCESS)
				return (Action::FAILED);
			prepare_started = true;
		}
	}
	/* Pickups can capture a checkpoint. Give that work the same frame as a
	 * mining prepare, with remesh publication and without a terrain commit. */
	if (!checkpoint_pending && !primary_pressed && !secondary_pressed)
	{
		const int32_t pickup_scope = RuntimeAnalytics::begin_scope(
			RuntimeAnalyticsScope::GROUND_ITEM_PICKUP);
		const int32_t pickup_error = this->pickup_nearby_ground_items();
		if (pickup_scope == FT_ERR_SUCCESS)
			(void)RuntimeAnalytics::end_scope();
		if (pickup_error != FT_ERR_SUCCESS)
			std::fprintf(stderr, "[Session] ground-item pickup failed error=%d\n",
				pickup_error);
		else
			prepare_started = this->pending_pickup_prepare_ != 0U;
	}
	if (prepare_started)
	{
		this->remesh_only_frames_ += 1U;
		error_code_ = this->world_.publish_pending_remeshes();
		return (error_code_ == FT_ERR_SUCCESS ? Action::CONTINUE : Action::FAILED);
	}
	active_render_distance_ = std::min(active_render_distance_,
			Settings::instance().render_distance());
	gen = strategy.generation_budget_for_frame(performance_frame_ms_,
			boost_enabled_);
	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::GAME_UPDATE);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: stream scope start failed (%d)\n",
			analytics_error);
	{
		std::lock_guard<std::recursive_mutex> session_lock(
			this->item_instance_transaction_mutex_);
		this->remesh_only_frames_ = 0U;
		error_code_ = world_.update_around(
			static_cast<double>(player_character_.get_x()),
			static_cast<double>(player_character_.get_z()), gen,
			active_render_distance_);
	}
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: stream scope end failed (%d)\n",
			analytics_error);
	if (error_code_ != FT_ERR_SUCCESS)
	{
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
		World::StreamDiagnostics failure = world_.stream_diagnostics();
		std::fprintf(stderr,
			"[Session] in-game stream update failed error=%d last_error=%d "
			"frame=%llu pending=%zu retryable=%zu failed=%zu "
			"remesh_pending=%zu oldest_remesh_age=%llu\n",
			error_code_, world_.stream_last_error(),
			static_cast<unsigned long long>(failure.frame), failure.pending_count,
			failure.retryable_count, failure.failed_count,
			failure.interactive_remesh_queue_depth,
			static_cast<unsigned long long>(failure.oldest_remesh_queue_age));
	#endif
		if (error_code_ > 0)
		{
			error_code_ = FT_ERR_SUCCESS;
			return (Action::CONTINUE);
		}
		return (Action::FAILED);
	}
	error_code_ = this->resume_requested_regeneration();
	if (error_code_ != FT_ERR_SUCCESS)
		return (Action::FAILED);
	return (Action::CONTINUE);
}

void GameSession::respawn_player()
{
	/* Keep inventory and world state, and return the player to the spawn
	 * unless world regeneration currently reserves that chunk. */
	if (!game_session_revision_barrier_blocks_position(this->world_,
			this->player_spawn_x_, this->player_spawn_z_))
	{
		this->camera_.x = this->player_spawn_x_;
		this->camera_.z = this->player_spawn_z_;
	}
	PlayerController::spawn_player_on_ground(&this->camera_, this->world_);
	this->camera_.vertical_velocity = 0.0;
	this->player_character_.set_hit_points(PLAYER_INITIAL_HIT_POINTS);
	this->player_character_.restore_armor();
	this->sync_player_character_location();
	this->vitals_.reset();
	this->dead_ = false;
	this->dead_seconds_ = 0.0;
}

void GameSession::update_vitals(double delta_seconds)
{
	const int32_t hit_points = this->player_character_.get_hit_points();

	if (this->dead_)
	{
		this->dead_seconds_ += delta_seconds;
		/* A moment before respawning, so a held key does not skip it. */
		if (this->dead_seconds_ > 1.0
			&& (ft_dumb_control_was_pressed(FT_DUMB_CONTROL_JUMP) == FT_TRUE
				|| ft_dumb_control_was_pressed(FT_DUMB_CONTROL_CONFIRM) == FT_TRUE))
			this->respawn_player();
		return ;
	}
	if (hit_points <= 0)
	{
		this->dead_ = true;
		this->dead_seconds_ = 0.0;
		return ;
	}
	const int32_t x = static_cast<int32_t>(std::floor(this->camera_.x));
	const int32_t z = static_cast<int32_t>(std::floor(this->camera_.z));
	const double feet_y = this->camera_.y - PlayerGeometry::PLAYER_EYE_HEIGHT;
	uint32_t feet_block = GAME_VOXEL_AIR_BLOCK;
	uint32_t eye_block = GAME_VOXEL_AIR_BLOCK;
	bool on_ladder = false;
	for (int32_t y = static_cast<int32_t>(std::floor(feet_y));
		y <= static_cast<int32_t>(std::floor(feet_y)) + 1; ++y)
	{
		uint32_t block = GAME_VOXEL_AIR_BLOCK;
		if (this->world_.block_id_at(x, y, z, &block)
			&& block == VOXEL_GENERATOR_LADDER_BLOCK)
			on_ladder = true;
	}
	PlayerVitals::Input input = {};
	input.delta_seconds = delta_seconds;
	input.feet_y = feet_y;
	input.on_ground = this->camera_.on_ground;
	input.flying = this->camera_.flying;
	input.feet_in_water = this->world_.block_id_at(x,
			static_cast<int32_t>(std::floor(feet_y + 0.1)), z, &feet_block)
		&& voxel_block_is_water_fluid(feet_block) == FT_TRUE;
	input.eyes_in_water = this->world_.block_id_at(x,
			static_cast<int32_t>(std::floor(this->camera_.y)), z, &eye_block)
		&& voxel_block_is_water_fluid(eye_block) == FT_TRUE;
	input.on_ladder = on_ladder;
	input.hit_points = hit_points;
	input.max_hit_points = PLAYER_INITIAL_HIT_POINTS;
	const PlayerVitals::Result result = this->vitals_.update(input);
	/* Armour does not soften falls or drowning in Minecraft. */
	if (result.damage > 0)
	{
		this->player_character_.set_hit_points(
			std::max(0, hit_points - result.damage));
		this->game_audio_.player_hurt();
	}
	else if (result.healing > 0)
		this->player_character_.set_hit_points(hit_points + result.healing);
	if (this->player_character_.get_hit_points() <= 0)
	{
		this->dead_ = true;
		this->dead_seconds_ = 0.0;
	}
}

void GameSession::update_hotbar()
{
	/* Saves from before the 10-heart scale hold up to 100 points. */
	if (this->player_character_.get_hit_points() > PLAYER_INITIAL_HIT_POINTS)
		this->player_character_.set_hit_points(PLAYER_INITIAL_HIT_POINTS);
	/* Debugging aid, inert unless FT_VOX_DEBUG_DROPS is set: on the first
	 * frame, a row of items lies on the ground ahead, so dropped items and
	 * picking them up can be checked without playing. */
	/* Likewise FT_VOX_DEBUG_HEALTH=<points> sets the player's health once. */
	if (!this->debug_drops_done_ && std::getenv("FT_VOX_DEBUG_HEALTH") != nullptr)
	{
		this->player_character_.set_hit_points(
			std::atoi(std::getenv("FT_VOX_DEBUG_HEALTH")));
		if (std::getenv("FT_VOX_DEBUG_DROPS") == nullptr)
			this->debug_drops_done_ = true;
	}
	if (!this->debug_drops_done_ && std::getenv("FT_VOX_DEBUG_DROPS") != nullptr)
	{
		const uint32_t blocks[4] = {VOXEL_GENERATOR_STONE_BLOCK,
			VOXEL_GENERATOR_GRASS_BLOCK, VOXEL_GENERATOR_RED_FLOWER_BLOCK,
			VOXEL_GENERATOR_SAND_BLOCK};
		double forward_x = 0.0;
		double forward_y = 0.0;
		double forward_z = 0.0;
		PlayerController::camera_forward(this->camera_, &forward_x,
			&forward_y, &forward_z);
		const double length = std::hypot(forward_x, forward_z);
		/* FT_VOX_DEBUG_DROPS=<blocks ahead>; under 1.5 they are picked up. */
		double distance = std::atof(std::getenv("FT_VOX_DEBUG_DROPS"));
		if (!(distance > 0.0))
			distance = 3.0;
		if (length > 1e-6)
		{
			forward_x /= length;
			forward_z /= length;
		}
		for (int index = 0; index < 4; ++index)
		{
			MinecraftBlockItemRule rule = {};
			ft_sharedptr<game_item> item;
			uint64_t entity_id = 0U;
			const double across = (static_cast<double>(index) - 1.5) * 0.7;
			if (this->item_catalog_.resolve_block_item_rule(blocks[index], &rule)
					!= FT_ERR_SUCCESS || rule.item_id <= 0
				|| this->item_catalog_.create_item(rule.item_id, 1 + index * 7,
					&item) != FT_ERR_SUCCESS)
				continue ;
			const double item_x = this->camera_.x + forward_x * distance + forward_z * across;
			const double item_z = this->camera_.z + forward_z * distance - forward_x * across;
			/* On top of the ground under that spot. */
			double item_y = std::floor(this->camera_.y + 3.0);
			while (item_y > this->camera_.y - 8.0
				&& !this->world_.solid_block_at(
					static_cast<int32_t>(std::floor(item_x)),
					static_cast<int32_t>(item_y) - 1,
					static_cast<int32_t>(std::floor(item_z))))
				item_y -= 1.0;
			(void)this->world_items_.spawn(item, item_x, item_y, item_z,
				this->world_.current_tick, 0U, 0U, &entity_id);
		}
		this->debug_drops_done_ = true;
	}
	for (int slot = 0; slot < InventoryLayout::HOTBAR_SIZE; ++slot)
		if (ft_dumb_control_was_pressed(static_cast<ft_dumb_control>(
				FT_DUMB_CONTROL_SLOT_1 + slot)) == FT_TRUE)
			this->hotbar_.select(slot);
	this->sync_inventory_layout();
	this->update_main_hand();
	/* Right-click places the selected slot's block; a slot holding a tool,
	 * food or nothing places nothing. */
	uint32_t block_id = GAME_VOXEL_AIR_BLOCK;
	const int32_t item_id = this->hotbar_.selected_item();
	if (item_id <= 0
		|| this->item_catalog_.resolve_placed_block_item(item_id, &block_id)
			!= FT_ERR_SUCCESS)
		block_id = GAME_VOXEL_AIR_BLOCK;
	this->selected_block_id_ = block_id;
}

std::map<int32_t, int32_t> GameSession::owned_item_totals() const
{
	std::map<int32_t, int32_t> totals;
	game_inventory_snapshot snapshot = {};
	ft_sharedptr<game_item> held;

	if (this->player_character_.get_inventory().get_snapshot(snapshot)
		== FT_ERR_SUCCESS)
		for (const game_inventory_item_snapshot &item : snapshot.items)
			if (item.item_id > 0 && item.stack_size > 0)
				totals[item.item_id] += item.stack_size;
	/* The item in the main hand stays in its hotbar slot, as in Minecraft:
	 * the game equips whatever the selected slot holds. */
	if (this->player_character_.read_equipped_item(EQUIP_WEAPON, held)
			== FT_ERR_SUCCESS && held && held->get_item_id() > 0)
		totals[held->get_item_id()] += 1;
	return (totals);
}

void GameSession::sync_inventory_layout()
{
	uint64_t revision = 0U;
	ft_sharedptr<game_item> held;
	int32_t held_id = 0;

	if (!this->hotbar_max_stack_set_)
	{
		const MinecraftItemCatalog *catalog = &this->item_catalog_;
		this->hotbar_.set_max_stack([catalog](int32_t item_id) -> int32_t
		{
			MinecraftEquipmentRule equipment = {};
			MinecraftContentItemRule content = {};
			if (catalog->resolve_equipment_rule(item_id, &equipment)
				== FT_ERR_SUCCESS)
				return (1);
			if (catalog->resolve_content_item_rule(item_id, &content)
					== FT_ERR_SUCCESS && content.max_stack > 0)
				return (content.max_stack);
			return (64);
		});
		this->hotbar_max_stack_set_ = true;
	}
	if (this->player_character_.read_equipped_item(EQUIP_WEAPON, held)
			== FT_ERR_SUCCESS && held)
		held_id = held->get_item_id();
	if (this->player_character_.get_inventory().get_revision(&revision)
			!= FT_ERR_SUCCESS
		|| (revision == this->hotbar_inventory_revision_
			&& held_id == this->hotbar_held_item_))
		return ;
	this->hotbar_.sync(this->owned_item_totals());
	this->hotbar_inventory_revision_ = revision;
	this->hotbar_held_item_ = held_id;
}

int32_t GameSession::equip_item(int32_t item_id, uint32_t equipment_slot)
{
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	game_inventory_snapshot snapshot = {};
	uint64_t revision = 0U;
	uint64_t request_id = 0U;
	int32_t inventory_slot = -1;
	int32_t result = this->player_character_.get_inventory().get_snapshot(snapshot);

	if (result != FT_ERR_SUCCESS)
		return (result);
	for (const game_inventory_item_snapshot &item : snapshot.items)
		if (item.item_id == item_id && item.stack_size > 0)
			inventory_slot = item.slot;
	if (inventory_slot < 0)
		return (FT_ERR_NOT_FOUND);
	result = this->player_character_.get_inventory().get_revision(&revision);
	if (result == FT_ERR_SUCCESS)
		result = this->transaction_journal_.next_request_id(
			WorldEquipmentLoadoutTransaction::journal_scope(), &request_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	return (WorldEquipmentLoadoutTransaction::equip(this->world_item_save_path_,
		this->player_character_, this->item_catalog_, this->transaction_journal_,
		request_id, inventory_slot, revision, equipment_slot, &snapshot_writer));
}

int32_t GameSession::unequip_item(uint32_t equipment_slot)
{
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	uint64_t revision = 0U;
	uint64_t request_id = 0U;
	int32_t result = this->player_character_.get_inventory().get_revision(&revision);

	if (result == FT_ERR_SUCCESS)
		result = this->transaction_journal_.next_request_id(
			WorldEquipmentLoadoutTransaction::journal_scope(), &request_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	return (WorldEquipmentLoadoutTransaction::unequip(this->world_item_save_path_,
		this->player_character_, this->item_catalog_, this->transaction_journal_,
		request_id, revision, equipment_slot, &snapshot_writer));
}

void GameSession::update_main_hand()
{
	/* Minecraft holds whatever the selected hotbar slot holds. Tools and
	 * weapons only work here while equipped, so the selection equips them
	 * and puts them back when another slot is chosen. */
	const int32_t wanted = this->hotbar_.selected_item();
	ft_sharedptr<game_item> held;
	int32_t held_id = 0;
	MinecraftEquipmentRule rule = {};

	if (this->player_character_.read_equipped_item(EQUIP_WEAPON, held)
			== FT_ERR_SUCCESS && held)
		held_id = held->get_item_id();
	const bool wanted_is_hand_item = wanted > 0
		&& this->item_catalog_.resolve_equipment_rule(wanted, &rule) == FT_ERR_SUCCESS
		&& rule.slot == MINECRAFT_EQUIPMENT_MAIN_HAND;
	const int32_t target = wanted_is_hand_item ? wanted : 0;
	if (target == held_id)
		return ;
	/* One attempt per change of selection, so a failing transaction does
	 * not repeat every frame. */
	const int64_t attempt = (static_cast<int64_t>(this->hotbar_.selected()) << 32)
		| static_cast<uint32_t>(target);
	if (attempt == this->main_hand_attempt_)
		return ;
	this->main_hand_attempt_ = attempt;
	std::lock_guard<std::recursive_mutex> lock(this->item_instance_transaction_mutex_);
	if (held_id != 0 && this->unequip_item(MINECRAFT_EQUIPMENT_MAIN_HAND)
			!= FT_ERR_SUCCESS)
		return ;
	if (target != 0)
		(void)this->equip_item(target, MINECRAFT_EQUIPMENT_MAIN_HAND);
	this->sync_inventory_layout();
}

HudState GameSession::build_hud_state() const
{
	HudState state = {};

	state.visible = this->active_;
	state.selected = this->hotbar_.selected();
	state.max_health = PLAYER_INITIAL_HIT_POINTS;
	state.health = std::max(0, std::min(PLAYER_INITIAL_HIT_POINTS,
		this->player_character_.get_hit_points()));
	state.air = this->vitals_.air_bubbles();
	state.dead = this->dead_;
	for (int slot = 0; slot < HudState::SLOT_COUNT; ++slot)
	{
		HudSlot &out = state.slots[slot];
		uint32_t block_id = GAME_VOXEL_AIR_BLOCK;

		out.item_id = this->hotbar_.slot(slot).item_id;
		out.count = this->hotbar_.slot(slot).count;
		if (out.item_id > 0 && this->item_catalog_.resolve_display_block(
				out.item_id, &block_id) == FT_ERR_SUCCESS)
			out.block_id = block_id;
	}
	return (state);
}

void GameSession::update_camera_movement(double delta_seconds)
{
	CameraInput input = InputReader::read_camera_input(this->boost_enabled_);
	const double previous_x = this->camera_.x;
	const double previous_z = this->camera_.z;
	/* The boost key toggles fly mode. */
	this->camera_.flying = this->boost_enabled_;
	input.sprint = this->sprint_tracker_.update(input.forward_pressed,
			input.move_forward,
			ft_dumb_control_is_down(FT_DUMB_CONTROL_SPRINT) == FT_TRUE,
			delta_seconds);
	const int32_t scope_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::PLAYER_MOTION);
	PlayerController::update_player_vertical_motion(&this->camera_, input,
		this->world_, delta_seconds);
	PlayerController::update_player_horizontal_motion(&this->camera_, input,
		this->world_, delta_seconds);
	if (scope_error == FT_ERR_SUCCESS)
		(void)RuntimeAnalytics::end_scope();
	this->sync_player_character_location();
	this->game_audio_.update_player(this->camera_, this->world_, previous_x,
		previous_z, delta_seconds, input.sprint);
	{
		/* Lava burns anyone whose feet or eyes are in it. */
		uint32_t feet_block = GAME_VOXEL_AIR_BLOCK;
		uint32_t eye_block = GAME_VOXEL_AIR_BLOCK;
		const bool in_lava = (this->world_.block_id_at(
					static_cast<int32_t>(std::floor(this->camera_.x)),
					static_cast<int32_t>(std::floor(this->camera_.y - 1.4)),
					static_cast<int32_t>(std::floor(this->camera_.z)), &feet_block)
				&& voxel_block_is_lava_fluid(feet_block) == FT_TRUE)
			|| (this->world_.block_id_at(static_cast<int32_t>(std::floor(this->camera_.x)),
					static_cast<int32_t>(std::floor(this->camera_.y)),
					static_cast<int32_t>(std::floor(this->camera_.z)), &eye_block)
				&& voxel_block_is_lava_fluid(eye_block) == FT_TRUE);
		const int32_t burn = this->lava_burn_.update(delta_seconds, in_lava);

		if (burn > 0 && this->player_character_.get_hit_points() > 0)
		{
			this->player_character_.take_damage(burn, FT_DAMAGE_PHYSICAL);
			this->game_audio_.player_hurt();
		}
	}
	this->arm_.update(delta_seconds, std::hypot(this->camera_.x - previous_x,
			this->camera_.z - previous_z) / delta_seconds,
		this->camera_.on_ground && !this->camera_.flying);
	{
		/* The listener's ears are the camera. */
		ListenerState listener;

		listener.x = this->camera_.x;
		listener.y = this->camera_.y;
		listener.z = this->camera_.z;
		listener.yaw = this->camera_.yaw;
		this->audio_.set_listener(listener);
		{
			/* The music follows the biome under the player's feet. */
			const int32_t biome_x = static_cast<int32_t>(std::floor(this->camera_.x));
			const int32_t biome_z = static_cast<int32_t>(std::floor(this->camera_.z));

			if (!this->music_biome_valid_ || biome_x != this->music_biome_x_
				|| biome_z != this->music_biome_z_)
			{
				this->music_biome_ = voxel_get_biome_index(
						this->world_.voxel_generation_settings(), biome_x, biome_z,
						this->seed_);
				this->music_biome_x_ = biome_x;
				this->music_biome_z_ = biome_z;
				this->music_biome_valid_ = true;
			}
			this->audio_.update_music(delta_seconds, this->music_biome_);
		}
	}
}

int32_t GameSession::try_place_selected_inventory_block(bool defer_write) noexcept
{
	const int32_t trapdoor_result = this->try_toggle_target_trapdoor();
	if (trapdoor_result != FT_ERR_NOT_FOUND)
		return (trapdoor_result);
	game_inventory_snapshot inventory_snapshot = {};
	int32_t result = this->player_character_.get_inventory().get_snapshot(
		inventory_snapshot);
	if (result != FT_ERR_SUCCESS)
		return (result);
	const int32_t till_result = this->try_till_selected_soil(inventory_snapshot);
	if (till_result != FT_ERR_NOT_FOUND)
		return (till_result);
	MinecraftBlockItemRule block_rule = {};
	uint32_t resolved_block_id = GAME_VOXEL_AIR_BLOCK;
	double direction_x;
	double direction_y;
	double direction_z;
	int32_t hit_x;
	int32_t hit_y;
	int32_t hit_z;
	int32_t place_x;
	int32_t place_y;
	int32_t place_z;
	uint32_t hit_block_id = GAME_VOXEL_AIR_BLOCK;
	uint64_t request_id = 0U;

	if (this->selected_block_id_ == GAME_VOXEL_AIR_BLOCK)
		return (FT_ERR_INVALID_ARGUMENT);
	result = this->item_catalog_.resolve_block_item_rule(
		this->selected_block_id_, &block_rule);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if ((block_rule.policy != MINECRAFT_BLOCK_ACQUISITION_SELF_ITEM
			&& block_rule.policy != MINECRAFT_BLOCK_ACQUISITION_OTHER_ITEM)
		|| this->item_catalog_.resolve_placed_block_item(block_rule.item_id,
			&resolved_block_id) != FT_ERR_SUCCESS
		|| resolved_block_id != this->selected_block_id_)
		return (FT_ERR_PERMISSION_DENIED);
	const auto item = std::find_if(inventory_snapshot.items.begin(),
		inventory_snapshot.items.end(), [&block_rule](
			const game_inventory_item_snapshot &candidate)
		{
			return (candidate.item_id == block_rule.item_id
				&& candidate.stack_size > 0);
		});
	if (item == inventory_snapshot.items.end())
		return (FT_ERR_NOT_FOUND);
	PlayerController::camera_forward(this->camera_, &direction_x,
		&direction_y, &direction_z);
	result = this->world_.raycast_edit_target(this->camera_.x,
		this->camera_.y, this->camera_.z, direction_x, direction_y,
		direction_z, PLAYER_BLOCK_REACH, &hit_x, &hit_y, &hit_z, &place_x, &place_y,
		&place_z, &hit_block_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	const int32_t chunk_x = WorldCoordinates::floor_divide(place_x,
		GAME_VOXEL_CHUNK_WIDTH);
	const int32_t chunk_z = WorldCoordinates::floor_divide(place_z,
		GAME_VOXEL_CHUNK_DEPTH);
	const WorldChunk *chunk = this->world_.find_chunk(chunk_x, chunk_z);
	if (chunk == nullptr)
		return (FT_ERR_NOT_FOUND);
	result = this->transaction_journal_.next_request_id(
		BLOCK_PLACEMENT_SCOPE, &request_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	return (this->place_inventory_block_internal(request_id, item->slot,
		block_rule.item_id, inventory_snapshot.revision, place_x, place_y,
		place_z, chunk->voxel_revision, defer_write));
}

int32_t GameSession::try_open_crafting_table() noexcept
{
	uint32_t hit_block_id = GAME_VOXEL_AIR_BLOCK;
	int32_t hit_x = 0;
	int32_t hit_y = 0;
	int32_t hit_z = 0;
	int32_t place_x = 0;
	int32_t place_y = 0;
	int32_t place_z = 0;
	double direction_x = 0.0;
	double direction_y = 0.0;
	double direction_z = 0.0;

	/* Sneaking places a block against the table instead, as in Minecraft. */
	if (ft_dumb_control_is_down(FT_DUMB_CONTROL_SNEAK) == FT_TRUE)
		return (FT_ERR_NOT_FOUND);
	PlayerController::camera_forward(this->camera_, &direction_x,
		&direction_y, &direction_z);
	if (this->world_.raycast_edit_target(this->camera_.x, this->camera_.y,
			this->camera_.z, direction_x, direction_y, direction_z,
			PLAYER_BLOCK_REACH, &hit_x, &hit_y, &hit_z, &place_x, &place_y,
			&place_z, &hit_block_id) != FT_ERR_SUCCESS
		|| hit_block_id != VOXEL_GENERATOR_WORKBENCH_BLOCK_ID)
		return (FT_ERR_NOT_FOUND);
	this->crafting_table_open_ = true;
	this->open_inventory_requested_ = true;
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::try_toggle_target_trapdoor() noexcept
{
	uint32_t hit_block_id = GAME_VOXEL_AIR_BLOCK;
	int32_t hit_x = 0;
	int32_t hit_y = 0;
	int32_t hit_z = 0;
	int32_t place_x = 0;
	int32_t place_y = 0;
	int32_t place_z = 0;
	double direction_x = 0.0;
	double direction_y = 0.0;
	double direction_z = 0.0;
	PlayerController::camera_forward(this->camera_, &direction_x,
		&direction_y, &direction_z);
	const int32_t hit_result = this->world_.raycast_edit_target(this->camera_.x,
		this->camera_.y, this->camera_.z, direction_x, direction_y,
		direction_z, PLAYER_BLOCK_REACH, &hit_x, &hit_y, &hit_z, &place_x, &place_y,
		&place_z, &hit_block_id);
	if (hit_result != FT_ERR_SUCCESS)
		return (FT_ERR_NOT_FOUND);
	uint32_t replacement_block_id = GAME_VOXEL_AIR_BLOCK;
	if (hit_block_id == VOXEL_GENERATOR_TRAPDOOR_CLOSED_BLOCK_ID)
		replacement_block_id = VOXEL_GENERATOR_TRAPDOOR_OPEN_BLOCK_ID;
	else if (hit_block_id == VOXEL_GENERATOR_TRAPDOOR_OPEN_BLOCK_ID)
		replacement_block_id = VOXEL_GENERATOR_TRAPDOOR_CLOSED_BLOCK_ID;
	else
		return (FT_ERR_NOT_FOUND);
	const int32_t chunk_x = WorldCoordinates::floor_divide(hit_x,
		GAME_VOXEL_CHUNK_WIDTH);
	const int32_t chunk_z = WorldCoordinates::floor_divide(hit_z,
		GAME_VOXEL_CHUNK_DEPTH);
	if (this->world_.is_chunk_protected(chunk_x, chunk_z)
		|| this->world_.revision_barrier_blocks_chunk(chunk_x, chunk_z))
		return (FT_ERR_PERMISSION_DENIED);
	const WorldChunk *chunk = this->world_.find_chunk(chunk_x, chunk_z);
	if (chunk == nullptr)
		return (FT_ERR_NOT_FOUND);
	return (this->world_.replace_block_state_at(hit_x, hit_y, hit_z,
		hit_block_id, replacement_block_id, chunk->voxel_revision));
}

int32_t GameSession::try_till_selected_soil(
	const game_inventory_snapshot &inventory_snapshot) noexcept
{
	uint32_t hit_block_id = GAME_VOXEL_AIR_BLOCK;
	int32_t hit_x;
	int32_t hit_y;
	int32_t hit_z;
	int32_t place_x;
	int32_t place_y;
	int32_t place_z;
	int32_t result;
	auto hoe = std::find_if(inventory_snapshot.items.begin(),
		inventory_snapshot.items.end(), [](
			const game_inventory_item_snapshot &item)
		{
			return (item.item_id == MinecraftItemCatalog::WOOD_HOE_ITEM_ID
				&& item.stack_size > 0);
		});
	if (hoe == inventory_snapshot.items.end())
		return (FT_ERR_NOT_FOUND);
	double direction_x;
	double direction_y;
	double direction_z;
	PlayerController::camera_forward(this->camera_, &direction_x,
		&direction_y, &direction_z);
	result = this->world_.raycast_edit_target(this->camera_.x,
		this->camera_.y, this->camera_.z, direction_x, direction_y,
		direction_z, PLAYER_BLOCK_REACH, &hit_x, &hit_y, &hit_z, &place_x, &place_y,
		&place_z, &hit_block_id);
	if (result == FT_ERR_NOT_FOUND)
		return (FT_ERR_NOT_FOUND);
	if (result != FT_ERR_SUCCESS)
		return (result);
	if (hit_block_id != VOXEL_GENERATOR_DIRT_BLOCK_ID
		&& hit_block_id != VOXEL_GENERATOR_GRASS_BLOCK_ID)
		return (FT_ERR_NOT_FOUND);
	const int32_t chunk_x = WorldCoordinates::floor_divide(hit_x,
		GAME_VOXEL_CHUNK_WIDTH);
	const int32_t chunk_z = WorldCoordinates::floor_divide(hit_z,
		GAME_VOXEL_CHUNK_DEPTH);
	const WorldChunk *chunk = this->world_.find_chunk(chunk_x, chunk_z);
	if (chunk == nullptr)
		return (FT_ERR_NOT_FOUND);
	uint64_t request_id = 0U;
	result = this->transaction_journal_.next_request_id(
		WorldFarmlandTransaction::journal_scope(), &request_id);
	if (result != FT_ERR_SUCCESS)
		return (result);
	return (this->till_farmland(request_id, hoe->slot,
		inventory_snapshot.revision, hit_x, hit_y, hit_z,
		chunk->voxel_revision));
}

void GameSession::tick_fps_counter(double delta_seconds,
	const RenderDistanceStrategy &strategy)
{
	const double	bounded_sample = std::min(delta_seconds * 1000.0, 100.0);

	rd_accumulator_ += delta_seconds;
	if (strategy.should_update_render_distance(rd_accumulator_))
	{
		active_render_distance_ = strategy.update_render_distance(active_render_distance_,
				performance_frame_ms_, boost_enabled_);
		active_render_distance_ = std::min(active_render_distance_,
				Settings::instance().render_distance());
		rd_accumulator_ = 0.0;
	}
	frame_ms_ = delta_seconds * 1000.0;
	performance_frame_ms_ += (bounded_sample - performance_frame_ms_) * 0.1;
	fps_accumulator_ += delta_seconds;
	fps_frame_count_ += 1U;
	if (fps_accumulator_ >= 0.25)
	{
		display_fps_ = static_cast<double>(fps_frame_count_) / fps_accumulator_;
		fps_accumulator_ = 0.0;
		fps_frame_count_ = 0U;
	}
}

GameSession::Action GameSession::update(double delta_seconds,
	const RenderDistanceStrategy &strategy, ApplicationWindow &window)
{
	Action	nav;
	Action	world_result;
	uint64_t host_epoch_ms = 0U;
	int32_t finalize_result;

	if (!active_)
		return (Action::FAILED);
	/* Leave a terrain streaming frame after a run of checkpoint frames. */
	constexpr uint32_t max_consecutive_remesh_only_frames = 8U;
	const bool reserve_stream_frame = this->remesh_only_frames_ >= max_consecutive_remesh_only_frames;
	const uint32_t observed_primary_presses = window.primary_press_count();
	const bool queued_mining_press = !reserve_stream_frame
		&& (this->pending_primary_presses_ != 0U || observed_primary_presses != 0U);
	bool checkpoint_pending = false;
	bool freeze_gameplay = false;
	RuntimeAnalyticsTimer checkpoint_timer(RuntimeAnalyticsScope::GAMEPLAY_CHECKPOINT);
	const int32_t checkpoint_result = this->advance_save_checkpoint(false,
		&checkpoint_pending, &freeze_gameplay, queued_mining_press);
	checkpoint_timer.finish();
	if (checkpoint_result != FT_ERR_SUCCESS)
	{
		error_code_ = checkpoint_result;
		std::fprintf(stderr, "[Session] gameplay checkpoint failed error=%d\n",
			checkpoint_result);
		return (Action::FAILED);
	}
	if (!freeze_gameplay && this->world_loom_start_committed_
		&& this->world_.world_revision().pending
		&& !this->world_.world_revision().regenerating)
	{
		if (this->revision_clock_provider_ == nullptr)
		{
			error_code_ = FT_ERR_INVALID_STATE;
			return (Action::FAILED);
		}
		finalize_result = this->revision_clock_provider_(&host_epoch_ms,
			this->revision_clock_provider_user_data_);
		if (finalize_result != FT_ERR_SUCCESS || host_epoch_ms == 0U)
		{
			error_code_ = finalize_result == FT_ERR_SUCCESS
				? FT_ERR_INVALID_STATE : finalize_result;
			return (Action::FAILED);
		}
		const uint64_t deadline_epoch_ms =
			this->world_.revision_decision_deadline_epoch();
		if (deadline_epoch_ms == 0U || host_epoch_ms >= deadline_epoch_ms)
		{
			finalize_result = this->finalize_regeneration_start(host_epoch_ms);
			if (finalize_result != FT_ERR_SUCCESS
				&& finalize_result != FT_ERR_INVALID_OPERATION)
			{
				error_code_ = finalize_result;
				return (Action::FAILED);
			}
		}
	}
	nav = handle_navigation();
	if (nav != Action::CONTINUE)
	{
		this->pending_primary_presses_ = 0U;
		this->pending_secondary_press_ = false;
		return (nav);
	}
	const bool can_dispatch = !checkpoint_pending && !reserve_stream_frame;
	/* The dead neither mine nor place. */
	const bool primary_pressed = take_primary_press(this->pending_primary_presses_,
		observed_primary_presses, can_dispatch) && !this->dead_;
	this->pending_secondary_press_ = this->pending_secondary_press_
		|| ft_dumb_control_was_pressed(FT_DUMB_CONTROL_MOUSE_SECONDARY) == FT_TRUE;
	if (freeze_gameplay)
	{
		/* Finish meshes for edits already applied while the checkpoint worker
		 * saves the next action. Remesh publication leaves the saved voxels intact. */
		this->remesh_only_frames_ += 1U;
		error_code_ = this->world_.publish_pending_remeshes();
		if (error_code_ != FT_ERR_SUCCESS)
			return (Action::FAILED);
		if (!this->dead_)
			this->update_camera_movement(delta_seconds);
		this->tick_fps_counter(delta_seconds, strategy);
		return (Action::CONTINUE);
	}
	const bool secondary_pressed = can_dispatch && !primary_pressed
		&& std::exchange(this->pending_secondary_press_, false) && !this->dead_;
	world_result = tick_world(delta_seconds, strategy, primary_pressed,
		secondary_pressed, checkpoint_pending || reserve_stream_frame);
	if (world_result != Action::CONTINUE)
		return (world_result);
	tick_fps_counter(delta_seconds, strategy);
	if (this->trade_villager_id_ != 0U && !this->trade_open_)
	{
		this->trade_open_ = true;
		return (Action::OPEN_TRADE);
	}
	if (!this->debug_open_done_ && std::getenv("FT_VOX_DEBUG_OPEN") != nullptr
		&& (this->debug_open_delay_ += delta_seconds) > 6.0)
	{
		/* Debugging aid: FT_VOX_DEBUG_OPEN=inventory or =table opens that
		 * screen once the world is up, so it can be captured. */
		this->debug_open_done_ = true;
		if (std::strcmp(std::getenv("FT_VOX_DEBUG_OPEN"), "pause") == 0)
			return (Action::OPEN_SETTINGS);
		this->crafting_table_open_ = std::strcmp(std::getenv("FT_VOX_DEBUG_OPEN"),
			"table") == 0;
		this->open_inventory_requested_ = true;
	}
	if (std::exchange(this->open_inventory_requested_, false))
		return (Action::OPEN_INVENTORY);
	return (Action::CONTINUE);
}

bool GameSession::take_primary_press(uint32_t &pending, uint32_t observed,
	bool can_dispatch) noexcept
{
	/* Consume one press per frame. Mining can write a durable checkpoint, so
	 * replaying the whole burst in one frame would compound the original stall. */
	constexpr uint32_t max_pending = 8U;
	pending += std::min(observed, max_pending - pending);
	if (pending == 0U || !can_dispatch)
		return (false);
	pending -= 1U;
	return (true);
}

void GameSession::build_render_debug(VoxelRenderer &renderer)
{
    render_debug_frame_ += 1U;
    render_debug_.fps = display_fps_;
    render_debug_.frame_ms = frame_ms_;
    render_debug_.visible_chunks = 0;
    render_debug_.visible_triangles = 0U;
    render_debug_.visible_cubes = 0U;
    if (renderer.get_gpu_renderer() != nullptr)
    {
        /* What the GPU drew on the previous frame. */
        const GpuGeometryBatch::FrameStats drawn
            = renderer.get_gpu_renderer()->frame_stats();

        render_debug_.visible_chunks = static_cast<int32_t>(drawn.chunks);
        render_debug_.visible_triangles = drawn.triangles;
        render_debug_.visible_cubes = drawn.cubes;
    }
    render_debug_.statistics_visible = Settings::instance().fps_overlay();
    render_debug_.player_list_visible = player_list_visible_;
    render_debug_.player_line_count = 0U;
    if (player_list_visible_)
    {
        char lines[PlayerRoster::MAXIMUM_PLAYERS + 1U][PlayerRoster::LINE_LENGTH];
        const std::size_t written = player_roster_.format_lines(lines,
            PlayerRoster::MAXIMUM_PLAYERS + 1U);

        for (std::size_t index = 0; index < written; ++index)
            std::snprintf(render_debug_.player_lines[index],
                sizeof(render_debug_.player_lines[index]), "%s", lines[index]);
        render_debug_.player_line_count = static_cast<uint32_t>(written);
    }
    render_debug_.loaded_chunks = world_.loaded_chunk_count;
    render_debug_.render_distance = world_.active_render_distance;
    render_debug_.selected_block_id = selected_block_id_;
    render_debug_.camera_x = camera_.x;
    render_debug_.camera_y = camera_.y;
    render_debug_.camera_z = camera_.z;
    render_debug_.camera_speed = Camera::walk_speed();
    render_debug_.boost_speed = Camera::walk_speed() * Camera::fly_multiplier();
    if (render_debug_frame_ == 1U || render_debug_frame_ % 30U == 0U)
    {
        cached_ram_mb_ = SystemMemoryInfo::resident_set_mb();
        cached_vram_mb_ = renderer.get_gpu_renderer()
            ? renderer.get_gpu_renderer()->gpu_mb_approx() : 0U;
    }
    render_debug_.ram_mb = cached_ram_mb_;
    render_debug_.vram_approx_mb = cached_vram_mb_;
    std::strncpy(render_debug_.seed, seed_, sizeof(render_debug_.seed) - 1);
    render_debug_.seed[sizeof(render_debug_.seed) - 1] = '\0';

    const int32_t biome_world_x = player_character_.get_x();
    const int32_t biome_world_z = player_character_.get_z();
    if (!cached_biome_valid_
        || cached_biome_world_x_ != biome_world_x
        || cached_biome_world_z_ != biome_world_z)
    {
        const uint32_t biome_index = voxel_get_biome_index(
            world_.voxel_generation_settings(), biome_world_x,
            biome_world_z, seed_);
        const char *bname = (biome_index < 5U)
            ? BIOME_NAMES[biome_index] : nullptr;
        if (bname != nullptr)
            std::strncpy(cached_biome_name_, bname,
                sizeof(cached_biome_name_) - 1);
        else
            std::snprintf(cached_biome_name_, sizeof(cached_biome_name_),
                "CUSTOM_%u", biome_index);
        cached_biome_name_[sizeof(cached_biome_name_) - 1] = '\0';
        cached_biome_world_x_ = biome_world_x;
        cached_biome_world_z_ = biome_world_z;
        cached_biome_valid_ = true;
    }
    std::strncpy(render_debug_.biome_name, cached_biome_name_,
        sizeof(render_debug_.biome_name) - 1);
    render_debug_.biome_name[sizeof(render_debug_.biome_name) - 1] = '\0';
    render_debug_.revision_barriers_active =
		world_.revision_barriers_active();
    render_debug_.revision_preview_visible = revision_preview_visible_
		|| render_debug_.revision_barriers_active;
    if (!render_debug_.revision_preview_visible)
        return;
    render_debug_.revision_pending = world_.world_revision().pending;
    int32_t center_x = WorldCoordinates::floor_divide(
        static_cast<int32_t>(std::floor(camera_.x)), GAME_VOXEL_CHUNK_WIDTH);
    int32_t center_z = WorldCoordinates::floor_divide(
        static_cast<int32_t>(std::floor(camera_.z)), GAME_VOXEL_CHUNK_DEPTH);
    const World::WorldRevision revision = world_.world_revision();
    std::vector<World::RevisionChunkCoordinate> volcano_chunks;
    if (revision.pending)
    {
        std::vector<RegenerationWorldFeaturePlan> feature_plans;
        std::vector<World::RevisionChunkCoordinate> selected_chunks;
        std::vector<World::RevisionChunkCoordinate> paid_chunks;
        if (this->regeneration_world_rules_.copy_feature_plans(feature_plans)
                == FT_ERR_SUCCESS
            && this->world_.copy_selected_revision_chunks(selected_chunks)
                == FT_ERR_SUCCESS
            && this->world_.copy_selected_paid_revision_chunks(paid_chunks)
                == FT_ERR_SUCCESS)
            (void)game_session_build_volcano_feature_preview(selected_chunks,
                paid_chunks, feature_plans, volcano_chunks);
    }
    if (!volcano_chunks.empty())
    {
        int32_t minimum_x = volcano_chunks[0].chunk_x;
        int32_t maximum_x = volcano_chunks[0].chunk_x;
        int32_t minimum_z = volcano_chunks[0].chunk_z;
        int32_t maximum_z = volcano_chunks[0].chunk_z;
        for (const World::RevisionChunkCoordinate &chunk : volcano_chunks)
        {
            minimum_x = std::min(minimum_x, chunk.chunk_x);
            maximum_x = std::max(maximum_x, chunk.chunk_x);
            minimum_z = std::min(minimum_z, chunk.chunk_z);
            maximum_z = std::max(maximum_z, chunk.chunk_z);
        }
        center_x = static_cast<int32_t>((static_cast<int64_t>(minimum_x)
            + maximum_x) / 2);
        center_z = static_cast<int32_t>((static_cast<int64_t>(minimum_z)
            + maximum_z) / 2);
    }
    if (!revision_preview_cache_valid_
        || center_x != revision_preview_center_x_
        || center_z != revision_preview_center_z_
        || revision.identifier != revision_preview_identifier_
        || render_debug_frame_ % 15U == 0U)
    {
        revision_preview_cache_.clear();
        if (world_.build_revision_preview(center_x, center_z,
                static_cast<int32_t>(RenderDebug::REVISION_PREVIEW_RADIUS),
                revision_preview_cache_) != FT_ERR_SUCCESS)
            return;
        revision_preview_center_x_ = center_x;
        revision_preview_center_z_ = center_z;
        revision_preview_identifier_ = revision.identifier;
        revision_preview_cache_valid_ = true;
    }
    render_debug_.revision_map_radius = static_cast<uint8_t>(
        RenderDebug::REVISION_PREVIEW_RADIUS);
    std::fill(render_debug_.revision_protection_reasons,
        render_debug_.revision_protection_reasons
            + sizeof(render_debug_.revision_protection_reasons), 0U);
    std::fill(render_debug_.revision_feature_highlights,
        render_debug_.revision_feature_highlights
            + sizeof(render_debug_.revision_feature_highlights), 0U);
    render_debug_.revision_protected_count = 0U;
    render_debug_.revision_selected_count = 0U;
    render_debug_.revision_transition_count = 0U;
    render_debug_.revision_unchanged_count = 0U;
    for (const World::RevisionChunkCoordinate &chunk : volcano_chunks)
    {
		const int64_t local_x = static_cast<int64_t>(chunk.chunk_x)
			- center_x + RenderDebug::REVISION_PREVIEW_RADIUS;
		const int64_t local_z = static_cast<int64_t>(chunk.chunk_z)
			- center_z + RenderDebug::REVISION_PREVIEW_RADIUS;
		if (local_x < 0
			|| local_x >= RenderDebug::REVISION_PREVIEW_WIDTH
			|| local_z < 0
			|| local_z >= RenderDebug::REVISION_PREVIEW_WIDTH)
			continue ;
		const std::size_t map_index = static_cast<std::size_t>(
			local_z * RenderDebug::REVISION_PREVIEW_WIDTH + local_x);
		render_debug_.revision_feature_highlights[map_index] = 1U;
    }
    for (const World::RevisionPreviewEntry &entry : revision_preview_cache_)
    {
        const int64_t local_x = static_cast<int64_t>(entry.chunk_x) - center_x
            + RenderDebug::REVISION_PREVIEW_RADIUS;
        const int64_t local_z = static_cast<int64_t>(entry.chunk_z) - center_z
            + RenderDebug::REVISION_PREVIEW_RADIUS;
        if (local_x < 0
            || local_x >= RenderDebug::REVISION_PREVIEW_WIDTH
            || local_z < 0
            || local_z >= RenderDebug::REVISION_PREVIEW_WIDTH)
            continue ;
        const std::size_t map_index = static_cast<std::size_t>(local_z)
            * RenderDebug::REVISION_PREVIEW_WIDTH
            + static_cast<std::size_t>(local_x);
        render_debug_.revision_map[map_index] =
            static_cast<uint8_t>(entry.state);
        if (entry.protection_info.generation_protected)
            render_debug_.revision_protection_reasons[map_index] |=
                RenderDebug::REVISION_PROTECTION_GENERATION;
        if (entry.protection_info.loom_safe_zone)
            render_debug_.revision_protection_reasons[map_index] |=
                RenderDebug::REVISION_PROTECTION_LOOM;
        if (entry.protection_info.manually_protected)
            render_debug_.revision_protection_reasons[map_index] |=
                RenderDebug::REVISION_PROTECTION_MANUAL;
        if (entry.protection_info.occupied_player_exclusion)
            render_debug_.revision_protection_reasons[map_index] |=
                RenderDebug::REVISION_PROTECTION_OCCUPIED;
        if (entry.state == World::REVISION_PROTECTED)
            render_debug_.revision_protected_count += 1U;
        else if (entry.state == World::REVISION_SELECTED)
            render_debug_.revision_selected_count += 1U;
        else if (entry.state == World::REVISION_TRANSITION)
            render_debug_.revision_transition_count += 1U;
        else
            render_debug_.revision_unchanged_count += 1U;
    }
}

void GameSession::sync_player_character_location()
{
	player_character_.set_x(static_cast<int32_t>(std::floor(camera_.x)));
	player_character_.set_y(static_cast<int32_t>(std::floor(camera_.y)));
	player_character_.set_z(static_cast<int32_t>(std::floor(camera_.z)));
}

int32_t GameSession::update_revision_occupancy() noexcept
{
	if (this->revision_occupancy_provider_ != nullptr)
	{
		WorldRevisionOccupancySample occupancy_sample = {};
		uint64_t current_selection_revision = 0U;
		int32_t result = GameSession::revision_occupancy_provider_callback(
			occupancy_sample, this);
		if (result != FT_ERR_SUCCESS)
			return (result);
		result = this->world_.set_revision_occupied_chunks(
			occupancy_sample.player_chunks,
			&current_selection_revision);
		if (result == FT_ERR_SUCCESS)
		{
			this->revision_occupied_chunks_.swap(
				occupancy_sample.player_chunks);
			this->revision_participant_actor_ids_.swap(
				occupancy_sample.player_actor_ids);
			this->revision_active_player_count_ =
				occupancy_sample.active_player_count;
			this->revision_occupancy_valid_ = false;
		}
		return (result);
	}
	const int32_t chunk_width = GAME_VOXEL_CHUNK_WIDTH;
	const int32_t chunk_depth = GAME_VOXEL_CHUNK_DEPTH;
	int32_t player_x;
	int32_t player_z;
	int32_t chunk_x;
	int32_t chunk_z;
	uint64_t current_selection_revision;

	if (chunk_width <= 0 || chunk_depth <= 0)
		return (FT_ERR_INVALID_STATE);
	player_x = this->player_character_.get_x();
	player_z = this->player_character_.get_z();
	chunk_x = player_x / chunk_width;
	chunk_z = player_z / chunk_depth;
	if (player_x < 0 && player_x % chunk_width != 0)
		chunk_x -= 1;
	if (player_z < 0 && player_z % chunk_depth != 0)
		chunk_z -= 1;
	if (this->revision_occupancy_valid_
		&& this->revision_occupied_chunk_x_ == chunk_x
		&& this->revision_occupied_chunk_z_ == chunk_z)
	{
		this->revision_active_player_count_ = 1U;
		if (this->revision_occupancy_provider_ == nullptr)
			this->revision_participant_actor_ids_.clear();
		return (FT_ERR_SUCCESS);
	}
	try
	{
		if (this->revision_occupied_chunks_.empty())
			this->revision_occupied_chunks_.push_back({chunk_x, chunk_z});
		else
		{
			this->revision_occupied_chunks_[0].chunk_x = chunk_x;
			this->revision_occupied_chunks_[0].chunk_z = chunk_z;
		}
	}
	catch (const std::bad_alloc &)
	{
		return (FT_ERR_NO_MEMORY);
	}
	const int32_t result = this->world_.set_revision_occupied_chunks(
		this->revision_occupied_chunks_, &current_selection_revision);
	if (result == FT_ERR_SUCCESS)
	{
		this->revision_occupied_chunk_x_ = chunk_x;
		this->revision_occupied_chunk_z_ = chunk_z;
		this->revision_active_player_count_ = 1U;
		this->revision_participant_actor_ids_.clear();
		this->revision_occupancy_valid_ = true;
	}
	return (result);
}

int32_t GameSession::recover_pending_transactions() noexcept
{
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	std::vector<GameTransactionJournal::Record> pending_records;
	bool uncommitted_revision_cancelled = false;
	int32_t error_code = WorldItemPickupTransaction::recover_pending(
		this->world_item_save_path_, this->player_character_,
		this->world_items_, this->recipe_catalog_,
		this->transaction_journal_, &snapshot_writer);
	if (error_code == FT_ERR_SUCCESS)
		error_code = WorldItemCraftTransaction::recover_pending(
			this->world_item_save_path_, this->player_character_,
			this->world_items_, this->recipe_catalog_,
			this->transaction_journal_, &snapshot_writer,
			this->processing_station_continuity_validator_,
			this->processing_station_continuity_user_data_,
			&GameSession::character_state_revision_provider_callback, this,
			&GameSession::craft_precommit_authorizer_callback, this);
	if (error_code == FT_ERR_SUCCESS)
		error_code = WorldItemProcessingTransaction::recover_pending(
			this->world_item_save_path_, this->player_character_,
			this->world_items_, this->recipe_catalog_,
			this->transaction_journal_, &snapshot_writer,
			this->processing_station_continuity_validator_,
			this->processing_station_continuity_user_data_,
			this->authenticated_actor_authorizer_,
			this->authenticated_actor_authorizer_user_data_);
	if (error_code == FT_ERR_SUCCESS)
		error_code = WorldItemProcessingAdvanceTransaction::recover_pending(
			this->world_item_save_path_, this->player_character_,
			this->world_items_, this->recipe_catalog_,
			this->transaction_journal_, &snapshot_writer);
	if (error_code == FT_ERR_SUCCESS)
		error_code = WorldItemCardTransferTransaction::recover_pending(
			this->world_item_save_path_, this->player_character_,
			this->world_items_, this->recipe_catalog_, this->regeneration_cards_,
			this->transaction_journal_, &snapshot_writer);
	if (error_code == FT_ERR_SUCCESS)
		error_code = WorldBoatTransferTransaction::recover_pending(
			this->world_item_save_path_, this->player_character_,
			this->world_items_, this->world_entities_,
			this->transaction_journal_, &snapshot_writer);
	if (error_code == FT_ERR_SUCCESS)
		error_code = this->recover_pending_block_placements();
	if (error_code == FT_ERR_SUCCESS)
		error_code = this->recover_pending_farmland_tillings();
	if (error_code == FT_ERR_SUCCESS)
		error_code = WorldBlockMiningTransaction::recover_pending(
			this->world_item_save_path_, this->world_, this->item_catalog_,
			this->world_items_, this->transaction_journal_, &snapshot_writer,
			&this->player_character_.get_inventory(),
			&this->player_character_);
	if (error_code == FT_ERR_SUCCESS)
		error_code = WorldEquipmentRepairTransaction::recover_pending(
			this->world_item_save_path_, this->player_character_,
			this->item_catalog_, this->transaction_journal_, &snapshot_writer,
			this->processing_station_continuity_validator_,
			this->processing_station_continuity_user_data_,
			this->authenticated_actor_authorizer_,
			this->authenticated_actor_authorizer_user_data_);
	if (error_code == FT_ERR_SUCCESS)
		error_code = WorldEquipmentLoadoutTransaction::recover_pending(
			this->world_item_save_path_, this->player_character_,
			this->item_catalog_, this->transaction_journal_, &snapshot_writer,
			this->authenticated_actor_authorizer_,
			this->authenticated_actor_authorizer_user_data_);
	if (error_code == FT_ERR_SUCCESS)
	{
		double direction_x = 0.0;
		double direction_y = 0.0;
		double direction_z = 0.0;
		PlayerController::camera_forward(this->camera_, &direction_x,
			&direction_y, &direction_z);
		error_code = WorldProjectileLaunchTransaction::recover_pending(
			this->world_item_save_path_, this->player_character_,
			this->world_entities_, this->item_catalog_, this->transaction_journal_,
			this->world_.current_tick, this->camera_.x, this->camera_.y,
			this->camera_.z, direction_x, direction_y, direction_z,
			&snapshot_writer);
	}
	if (error_code == FT_ERR_SUCCESS)
		error_code = this->recover_pending_regeneration_draw_notices();
	if (error_code == FT_ERR_SUCCESS)
		error_code = this->recover_pending_recipe_research();
	if (error_code == FT_ERR_SUCCESS)
		error_code = this->transaction_journal_.pending_records(pending_records);
	bool start_record_aborted = false;
	for (const GameTransactionJournal::Record &record : pending_records)
	{
		if (record.scope_id != WORLD_LOOM_START_SCOPE)
			continue ;
		const uint32_t payload_version = record.payload.size() >= 8U
			? game_session_read_u32(record.payload, 4U) : 0U;
		if (record.transaction_type != WORLD_LOOM_START_TRANSACTION_TYPE
			|| record.request_id == 0U
			|| record.payload.size() < 56U
			|| record.payload[0] != 'W' || record.payload[1] != 'L'
			|| record.payload[2] != 'S' || record.payload[3] != 'T'
			|| (payload_version == 1U && record.payload.size() != 56U)
			|| (payload_version == 2U && record.payload.size() != 72U)
			|| (payload_version == 3U && record.payload.size() != 80U)
			|| (payload_version == 4U && record.payload.size() != 92U)
			|| (payload_version == 5U && record.payload.size() < 100U)
			|| (payload_version == 6U && record.payload.size() < 120U)
			|| (payload_version != 1U && payload_version != 2U
				&& payload_version != 3U && payload_version != 4U
				&& payload_version != 5U && payload_version != 6U)
			|| game_session_read_u64(record.payload, 8U) == 0U
			|| game_session_read_u64(record.payload, 16U) == 0U
			|| game_session_read_u32(record.payload, 40U) < 4U
			|| game_session_read_u32(record.payload, 40U) > 7U
			|| game_session_read_u32(record.payload, 44U) == 0U
			|| game_session_read_u32(record.payload, 44U)
				> static_cast<uint32_t>(std::numeric_limits<int32_t>::max())
			|| game_session_read_u64(record.payload, 48U)
				> static_cast<uint64_t>(std::numeric_limits<int32_t>::max()))
			return (FT_ERR_INVALID_ARGUMENT);
		if (payload_version >= 2U
			&& (game_session_read_u64(record.payload, 56U) == 0U
				|| game_session_read_u64(record.payload, 64U)
					< MINIMUM_REVISION_DECISION_TIMEOUT_MS
				|| game_session_read_u64(record.payload, 64U)
					> MAXIMUM_REVISION_DECISION_TIMEOUT_MS))
			return (FT_ERR_INVALID_ARGUMENT);
		if (payload_version >= 3U)
		{
			const uint32_t mode = game_session_read_u32(record.payload, 72U);
			const uint32_t player_count = game_session_read_u32(
				record.payload, 76U);
			if ((mode != 1U && mode != 2U) || player_count == 0U
				|| (mode == 1U && player_count != 1U)
				|| (mode == 2U && player_count < 2U))
				return (FT_ERR_INVALID_ARGUMENT);
		}
		if (payload_version >= 4U
			&& (game_session_read_u32(record.payload, 80U) > 256U
				|| game_session_read_u32(record.payload, 84U) > 256U
				|| game_session_read_u32(record.payload, 80U)
					+ game_session_read_u32(record.payload, 84U) == 0U
				|| game_session_read_u32(record.payload, 80U)
					+ game_session_read_u32(record.payload, 84U) > 256U
				|| game_session_read_u32(record.payload, 88U)
				!= WORLD_REVISION_SETTLEMENT_RETAIN_COMMITTED_COST))
			return (FT_ERR_INVALID_ARGUMENT);
		if (payload_version >= 5U)
		{
			const uint32_t player_count = game_session_read_u32(
				record.payload, 76U);
			const uint32_t participant_count = game_session_read_u32(
				record.payload, payload_version == 5U ? 92U : 96U);
			const std::size_t participants_offset =
				payload_version == 5U ? 96U : 100U;
			const std::size_t fixed_size =
				payload_version == 5U ? 100U : 120U;
			if (participant_count != player_count || participant_count == 0U
				|| participant_count > 4096U
				|| (payload_version == 6U
					&& game_session_read_u32(record.payload, 92U) == 0U)
				|| record.payload.size() != fixed_size
					+ static_cast<std::size_t>(participant_count) * 8U)
				return (FT_ERR_INVALID_ARGUMENT);
			std::vector<uint64_t> participants;
			try
			{
				participants.reserve(participant_count);
				for (uint32_t index = 0U; index < participant_count; ++index)
					participants.push_back(game_session_read_u64(record.payload,
						participants_offset
							+ static_cast<std::size_t>(index) * 8U));
			}
			catch (const std::bad_alloc &)
			{
				return (FT_ERR_NO_MEMORY);
			}
			if (!std::is_sorted(participants.begin(), participants.end())
				|| !std::binary_search(participants.begin(), participants.end(),
					game_session_read_u64(record.payload, 8U))
				|| game_session_validate_revision_actor_ids(participants)
					!= FT_ERR_SUCCESS)
				return (FT_ERR_INVALID_ARGUMENT);
			if (payload_version == 6U)
			{
				const std::size_t metadata_offset = participants_offset
					+ static_cast<std::size_t>(participant_count) * 8U;
				if (game_session_read_u32(record.payload, metadata_offset) == 0U
					|| game_session_read_u64(record.payload, metadata_offset + 4U)
						== 0U)
					return (FT_ERR_INVALID_ARGUMENT);
			}
		}
		/* The prepared checkpoint is pre-debit and pre-deal. Abort it, then
		 * discard the orphaned uncommitted draft below. */
		error_code = this->transaction_journal_.mark_aborted(
			WORLD_LOOM_START_SCOPE, record.request_id);
		if (error_code != FT_ERR_SUCCESS)
			return (error_code);
		start_record_aborted = true;
	}
	GameTransactionJournal::Record latest_start = {};
	error_code = this->transaction_journal_.latest(WORLD_LOOM_START_SCOPE,
		WORLD_LOOM_START_TRANSACTION_TYPE, &latest_start);
	if (error_code == FT_ERR_SUCCESS
		&& latest_start.state == GameTransactionJournal::COMMITTED
		&& latest_start.payload.size() >= 8U
		&& game_session_read_u32(latest_start.payload, 4U) == 6U)
	{
		if (latest_start.payload.size() < 120U
			|| game_session_read_u32(latest_start.payload, 92U) == 0U)
			return (FT_ERR_INVALID_STATE);
		const uint32_t participant_count = game_session_read_u32(
			latest_start.payload, 96U);
		const std::size_t metadata_offset = 100U
			+ static_cast<std::size_t>(participant_count) * 8U;
		if (participant_count == 0U || participant_count > 4096U
			|| latest_start.payload.size() != 120U
				+ static_cast<std::size_t>(participant_count) * 8U
			|| game_session_read_u32(latest_start.payload, metadata_offset)
				!= RegenerationCardSession::CONTENT_VERSION
			|| game_session_read_u64(latest_start.payload, metadata_offset + 4U)
				!= this->regeneration_world_rules_policy_.generation_manifest_hash
			|| game_session_read_u64(latest_start.payload, metadata_offset + 12U)
				!= this->trusted_script_manifest_hash_)
			return (FT_ERR_INVALID_STATE);
		std::vector<uint64_t> participants;
		try
		{
			participants.reserve(participant_count);
			for (uint32_t index = 0U; index < participant_count; ++index)
				participants.push_back(game_session_read_u64(latest_start.payload,
					100U + static_cast<std::size_t>(index) * 8U));
		}
		catch (const std::bad_alloc &)
		{
			return (FT_ERR_NO_MEMORY);
		}
		if (!std::is_sorted(participants.begin(), participants.end())
			|| !std::binary_search(participants.begin(), participants.end(),
				game_session_read_u64(latest_start.payload, 8U))
			|| game_session_validate_revision_actor_ids(participants)
				!= FT_ERR_SUCCESS
			|| participants.size()
				!= game_session_read_u32(latest_start.payload, 76U))
			return (FT_ERR_INVALID_STATE);
		uint64_t card_deal_request_id = 0U;
		uint32_t card_deal_count = 0U;
		error_code = this->regeneration_cards_.get_starting_hand_deal_identity(
			&card_deal_request_id, &card_deal_count);
		if (error_code != FT_ERR_SUCCESS
			|| card_deal_request_id != latest_start.request_id
			|| card_deal_count
				!= game_session_read_u32(latest_start.payload, 40U))
			return (FT_ERR_INVALID_STATE);
	}
	else if (error_code == FT_ERR_NOT_FOUND)
		error_code = FT_ERR_SUCCESS;
	else if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	const World::WorldRevision restored_revision = this->world_.world_revision();
	if (restored_revision.pending && !restored_revision.regenerating
		&& !this->world_.revision_barriers_active())
	{
		error_code = this->world_.cancel_world_revision();
		if (error_code != FT_ERR_SUCCESS)
			return (error_code);
		this->world_loom_start_committed_ = false;
		uncommitted_revision_cancelled = true;
	}
	if (start_record_aborted || uncommitted_revision_cancelled)
		error_code = this->save_session_snapshot();
	return (error_code);
}

int32_t GameSession::recover_pending_recipe_research() noexcept
{
	std::vector<GameTransactionJournal::Record> records;
	int32_t result = this->transaction_journal_.pending_records(records);
	if (result != FT_ERR_SUCCESS)
		return (result);
	for (const GameTransactionJournal::Record &record : records)
	{
		if (record.scope_id != RECIPE_RESEARCH_TRANSACTION_SCOPE)
			continue ;
		if (record.state != GameTransactionJournal::PREPARED)
			return (FT_ERR_INVALID_STATE);
		uint64_t expected_inventory_revision = 0U;
		uint64_t expected_station_revision = 0U;
		uint64_t random_value = 0U;
		uint32_t station_id = 0U;
		uint32_t recipe_id = 0U;
		uint64_t authenticated_actor_id = 0U;
		int32_t station_x = 0;
		int32_t station_y = 0;
		int32_t station_z = 0;
		if (!game_session_decode_recipe_research(record,
				&expected_inventory_revision, &station_id, &station_x,
				&station_y, &station_z, &expected_station_revision,
				&random_value, &recipe_id, &authenticated_actor_id))
			return (FT_ERR_INVALID_ARGUMENT);
		if (station_id != static_cast<uint32_t>(
				MinecraftRecipeCatalog::CARD_PRESS_STATION_ID)
			|| expected_station_revision == 0U
			|| this->processing_station_continuity_validator_ == nullptr
			|| !this->processing_station_continuity_validator_(station_id,
				station_x, station_y, station_z, expected_station_revision,
				this->processing_station_continuity_user_data_))
			return (FT_ERR_PERMISSION_DENIED);
		(void)random_value;
		game_inventory_snapshot inventory_before = {};
		result = this->player_character_.get_inventory().get_snapshot(
			inventory_before);
		if (result != FT_ERR_SUCCESS)
			return (result);
		if (inventory_before.revision != expected_inventory_revision)
			return (FT_ERR_INVALID_STATE);
		game_inventory_quantity_result debit = {};
		result = this->player_character_.get_inventory().remove_item_quantity(
			RECIPE_RESEARCH_COST_ITEM_ID,
			static_cast<int32_t>(RECIPE_RESEARCH_COST_QUANTITY),
			expected_inventory_revision, RECIPE_RESEARCH_TRANSACTION_SCOPE,
			record.request_id, &debit);
		if (result != FT_ERR_SUCCESS)
			return (result);
		ft_bool newly_unlocked = FT_FALSE;
		result = this->recipe_catalog_.grant_recipe_from_discovery(
			RECIPE_RESEARCH_SOURCE_TYPE, recipe_id, record.request_id,
			&newly_unlocked);
		if (result != FT_ERR_SUCCESS)
		{
			const int32_t grant_error = result;
			const int32_t restore_result =
				this->player_character_.get_inventory().restore_snapshot(
					inventory_before);
			if (restore_result != FT_ERR_SUCCESS)
				return (restore_result);
			result = this->transaction_journal_.mark_aborted(
				RECIPE_RESEARCH_TRANSACTION_SCOPE, record.request_id);
			if (result == FT_ERR_SUCCESS)
				result = this->save_session_snapshot();
			return (result == FT_ERR_SUCCESS ? grant_error : result);
		}
		result = this->transaction_journal_.mark_committed(
			RECIPE_RESEARCH_TRANSACTION_SCOPE, record.request_id);
		if (result == FT_ERR_SUCCESS)
			result = this->save_session_snapshot();
		if (result != FT_ERR_SUCCESS)
			return (result);
	}
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::recover_pending_regeneration_draw_notices() noexcept
{
	std::vector<GameTransactionJournal::Record> pending_records;
	int32_t result = this->transaction_journal_.pending_records(
		pending_records);
	if (result != FT_ERR_SUCCESS)
		return (result);
	for (const GameTransactionJournal::Record &record : pending_records)
	{
		bool was_pending = false;

		if (record.scope_id != DRAW_NOTICE_TRANSACTION_SCOPE)
			continue ;
		if (record.state != GameTransactionJournal::PREPARED)
			return (FT_ERR_INVALID_STATE);
		result = game_session_apply_draw_notice_transaction(this->world_,
			record);
		if (result == FT_ERR_SUCCESS)
			result = this->regeneration_cards_.
				acknowledge_draw_notice_if_pending(record.request_id,
					&was_pending);
		if (result == FT_ERR_SUCCESS)
			result = this->save_session_snapshot();
		if (result == FT_ERR_SUCCESS)
			result = this->transaction_journal_.mark_committed(
				DRAW_NOTICE_TRANSACTION_SCOPE, record.request_id);
		if (result == FT_ERR_SUCCESS)
			result = this->transaction_journal_.prune_terminal_scope(
				DRAW_NOTICE_TRANSACTION_SCOPE, record.request_id);
		if (result == FT_ERR_SUCCESS)
			result = this->save_session_snapshot();
		if (result != FT_ERR_SUCCESS)
			return (result);
	}
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::recover_pending_block_placements() noexcept
{
	std::vector<GameTransactionJournal::Record> pending_records;
	int32_t result = this->transaction_journal_.pending_records(pending_records);
	if (result != FT_ERR_SUCCESS)
		return (result);
	for (const GameTransactionJournal::Record &record : pending_records)
	{
		if (record.scope_id != BLOCK_PLACEMENT_SCOPE)
			continue ;
		if (record.transaction_type != BLOCK_PLACEMENT_TRANSACTION_TYPE
			|| record.state != GameTransactionJournal::PREPARED
			|| record.request_id == 0U
			|| record.payload.size() != BLOCK_PLACEMENT_PAYLOAD_SIZE
			|| record.payload[0] != 'G' || record.payload[1] != 'B'
			|| record.payload[2] != 'P' || record.payload[3] != 'L'
			|| game_session_read_u32(record.payload, 4U) != 1U
			|| game_session_read_u64(record.payload, 8U) != record.request_id)
			return (FT_ERR_INVALID_ARGUMENT);
		const int32_t slot = static_cast<int32_t>(
			game_session_read_u32(record.payload, 16U));
		const int32_t item_id = static_cast<int32_t>(
			game_session_read_u32(record.payload, 20U));
		const uint32_t block_id = game_session_read_u32(record.payload, 24U);
		const uint64_t expected_inventory_revision =
			game_session_read_u64(record.payload, 28U);
		const int32_t world_x = static_cast<int32_t>(
			game_session_read_u32(record.payload, 36U));
		const int32_t world_y = static_cast<int32_t>(
			game_session_read_u32(record.payload, 40U));
		const int32_t world_z = static_cast<int32_t>(
			game_session_read_u32(record.payload, 44U));
		const uint64_t expected_voxel_revision =
			game_session_read_u64(record.payload, 48U);
		game_inventory &inventory = this->player_character_.get_inventory();
		game_inventory_snapshot inventory_before = {};
		game_inventory_snapshot inventory_after = {};
		uint32_t mapped_block_id = 0U;
		if (slot < 0 || item_id <= 0 || expected_inventory_revision == 0U
			|| expected_voxel_revision == 0U
			|| this->item_catalog_.resolve_placed_block_item(item_id,
				&mapped_block_id) != FT_ERR_SUCCESS
			|| mapped_block_id != block_id)
			return (FT_ERR_INVALID_ARGUMENT);
		result = inventory.get_snapshot(inventory_before);
		if (result == FT_ERR_SUCCESS)
			result = game_session_stage_item_consumption(inventory_before,
				slot, item_id, expected_inventory_revision, inventory_after);
		if (result != FT_ERR_SUCCESS)
			return (result);
		result = this->world_.set_block_state_override(world_x, world_y,
			world_z, block_id);
		if (result != FT_ERR_SUCCESS)
			return (result);
		result = inventory.restore_snapshot(inventory_after);
		if (result != FT_ERR_SUCCESS)
		{
			const int32_t block_rollback =
				this->world_.set_block_state_override(world_x, world_y,
					world_z, GAME_VOXEL_AIR_BLOCK);
			return (block_rollback == FT_ERR_SUCCESS
				? result : FT_ERR_INVALID_STATE);
		}
		result = this->transaction_journal_.mark_committed(
			BLOCK_PLACEMENT_SCOPE, record.request_id);
		if (result == FT_ERR_SUCCESS)
			result = this->save_session_snapshot();
		if (result != FT_ERR_SUCCESS)
			return (result);
	}
	return (FT_ERR_SUCCESS);
}

int32_t GameSession::recover_pending_farmland_tillings() noexcept
{
	GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_snapshot_callback, this};
	return (WorldFarmlandTransaction::recover_pending(
		this->world_item_save_path_, this->world_, this->transaction_journal_,
		&snapshot_writer, &this->player_character_, &this->item_catalog_));
}
int32_t GameSession::pickup_nearby_ground_items() noexcept
{
	static const uint64_t SINGLE_PLAYER_ACTOR_ID = 1U;
	/* Minecraft collects items touching the player's body grown by about a
	 * block: search around the middle of the body, not the eyes, or items
	 * lying at the player's feet (1.6 below the eyes) are never picked up. */
	static const double PICKUP_QUERY_RADIUS = 1.8;
	static const double PICKUP_CENTRE_BELOW_EYES = 0.8;
	std::lock_guard<std::recursive_mutex> item_transaction_lock(
		this->item_instance_transaction_mutex_);
	std::vector<WorldItemSnapshot> nearby_items;
	const GameSessionSnapshotWriter snapshot_writer = {
		&GameSession::save_pickup_checkpoint_callback, this};
	int32_t error_code;

	if (this->pending_placement_ || this->pending_pickup_prepare_ != 0U
		|| this->pending_mining_prepare_ != 0U
		|| this->pending_block_result_checkpoint_)
		return (FT_ERR_SUCCESS);
	error_code = this->world_items_.query_nearby(this->camera_.x,
		this->camera_.y - PICKUP_CENTRE_BELOW_EYES, this->camera_.z,
		PICKUP_QUERY_RADIUS, SINGLE_PLAYER_ACTOR_ID, this->world_.current_tick,
		&nearby_items);
	if (error_code != FT_ERR_SUCCESS || nearby_items.empty())
		return (error_code);
	uint64_t inventory_revision;
	error_code = this->player_character_.get_inventory().get_revision(
		&inventory_revision);
	if (error_code != FT_ERR_SUCCESS)
		return (error_code);
	if (this->full_pickup_inventory_revision_ != inventory_revision)
	{
		this->full_pickup_inventory_revision_ = inventory_revision;
		this->full_pickup_entity_count_ = 0U;
	}
	const auto rejected_begin = this->full_pickup_entities_.cbegin();
	const auto rejected_end = rejected_begin + this->full_pickup_entity_count_;
	for (const WorldItemSnapshot &item : nearby_items)
	{
		if (this->world_.revision_barrier_blocks_chunk(item.chunk_x,
			item.chunk_z) || std::find(rejected_begin, rejected_end, item.entity_id)
				!= rejected_end)
			continue ;
		const uint64_t request_id = this->pickup_request_id_++;
		if (request_id == 0U)
			return (FT_ERR_OUT_OF_RANGE);
		error_code = WorldItemPickupTransaction::prepare(
			this->world_item_save_path_, this->player_character_,
			this->world_items_, this->recipe_catalog_,
			this->transaction_journal_, item, SINGLE_PLAYER_ACTOR_ID, request_id,
			inventory_revision, this->camera_.x,
			this->camera_.y, this->camera_.z, this->world_.current_tick,
			&snapshot_writer);
		if (error_code == FT_ERR_SUCCESS)
		{
			this->pending_pickup_prepare_ = request_id;
			this->pending_pickup_entity_ = item.entity_id;
		}
		return (error_code);
	}
	return (FT_ERR_SUCCESS);
}

void GameSession::render(ApplicationWindow &window, VoxelRenderer &renderer,
	bool with_overlay)
{
    int32_t analytics_error = RuntimeAnalytics::begin_scope(
        RuntimeAnalyticsScope::GAME_SESSION_RENDER);
    if (analytics_error != FT_ERR_SUCCESS)
        std::fprintf(stderr, "Analytics: game render scope start failed (%d)\n",
            analytics_error);
    if (!active_)
    {
        analytics_error = RuntimeAnalytics::end_scope();
        if (analytics_error != FT_ERR_SUCCESS)
            std::fprintf(stderr, "Analytics: game render scope end failed (%d)\n",
                analytics_error);
        return;
    }
    if (renderer.get_gpu_renderer() != nullptr)
    {
        /* The arm held in view: hidden while the world is being edited out
         * from under it or the player is dead. */
        ArmPose arm_pose = arm_.pose();

        arm_pose.visible = player_character_.get_hit_points() > 0;
        arm_pose.bow_held = bow_held_;
        arm_pose.bow_draw = static_cast<float>(bow_draw_.fraction());
        renderer.get_gpu_renderer()->set_arm_pose(arm_pose);
        renderer.get_gpu_renderer()->set_hud(this->build_hud_state());
    }
    const bool debug_enabled = with_overlay
        && (Settings::instance().fps_overlay() || player_list_visible_
			|| revision_preview_visible_
			|| world_.revision_barriers_active());
    if (!debug_enabled)
    {
        renderer.render_world(window.framebuffer(), camera_, world_,
            static_cast<const RenderDebug *>(nullptr));
        analytics_error = RuntimeAnalytics::end_scope();
        if (analytics_error != FT_ERR_SUCCESS)
            std::fprintf(stderr, "Analytics: game render scope end failed (%d)\n",
                analytics_error);
        return;
    }
    build_render_debug(renderer);
    const RenderDebug *dbg = &render_debug_;
    renderer.render_world(window.framebuffer(), camera_, world_, dbg);
    analytics_error = RuntimeAnalytics::end_scope();
    if (analytics_error != FT_ERR_SUCCESS)
        std::fprintf(stderr, "Analytics: game render scope end failed (%d)\n",
            analytics_error);
}
