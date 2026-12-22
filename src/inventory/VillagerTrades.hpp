#ifndef VILLAGER_TRADES_HPP
# define VILLAGER_TRADES_HPP

# include "../../Libft/Modules/Game/game_inventory.hpp"
# include "MinecraftItemCatalog.hpp"
# include <cstdint>
# include <vector>

/* One thing a villager will do: take `give_quantity` of one item and hand
 * over `get_quantity` of another. */
struct VillagerTrade
{
	int32_t give_item;
	int32_t give_quantity;
	int32_t get_item;
	int32_t get_quantity;
};

/* What each kind of villager buys and sells. Emeralds are the money: farmers,
 * librarians, blacksmiths and masons buy a lot of something common for one
 * emerald and sell their goods for emeralds. */
class VillagerTrades
{
  public:
	static const uint32_t TRADE_COUNT = 4U;
	static const char *trade_name(uint32_t trade) noexcept;
	/* The offers of a trade (an out-of-range trade is wrapped). */
	static void offers_for(uint32_t trade, std::vector<VillagerTrade> *out);
	/* Makes one trade in the inventory, all or nothing: the price is taken
	 * and the goods are added together, and a failure leaves the inventory
	 * exactly as it was. `request_id` must be new for every call on the same
	 * inventory. FT_ERR_NOT_FOUND when the player cannot afford it. */
	static int32_t execute(game_inventory &inventory,
		const MinecraftItemCatalog &items, const VillagerTrade &offer,
		uint64_t request_id) noexcept;

  private:
	VillagerTrades();
};

#endif
