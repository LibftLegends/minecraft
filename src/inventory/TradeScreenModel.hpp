#ifndef TRADE_SCREEN_MODEL_HPP
# define TRADE_SCREEN_MODEL_HPP

# include <cstdint>
# include <vector>

/* What the trade screen shows: the villager and its offers, with how much of
 * the price the player has. */
struct TradeScreenOffer
{
	int32_t give_item;
	int32_t give_quantity;
	int32_t get_item;
	int32_t get_quantity;
	int32_t have;
	bool affordable;
};

struct TradeScreenModel
{
	uint32_t villager_id;
	uint32_t trade;
	int32_t emeralds;
	std::vector<TradeScreenOffer> offers;
};

struct TradeScreenRequest
{
	enum Kind
	{
		NONE = 0,
		BUY,
		CLOSE
	};
	Kind kind;
	int32_t offer_index;
};

#endif
