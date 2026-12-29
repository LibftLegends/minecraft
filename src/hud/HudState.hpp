#ifndef HUD_STATE_HPP
# define HUD_STATE_HPP

# include <cstdint>

/*
 * What the in-game HUD shows, as Minecraft lays it out: a row of hearts and
 * the nine hotbar slots at the bottom of the screen. Built by the game every
 * frame and drawn by the GPU renderer; plain data so it can be compared to
 * skip redrawing an unchanged HUD.
 */
struct HudSlot
{
	/* 0 when the slot is empty. */
	int32_t item_id;
	/* The block the item places, or 0 for tools, food and the like. */
	uint32_t block_id;
	int32_t count;
};

struct HudState
{
	static constexpr int SLOT_COUNT = 9;

	bool visible;
	HudSlot slots[SLOT_COUNT];
	int32_t selected;
	/* Half hearts: Minecraft's 20 points are 10 hearts. */
	int32_t health;
	int32_t max_health;
	/* Bubbles of air left, 0 to 10; shown only under water (below 10). */
	int32_t air;
	/* The death screen replaces the HUD. */
	bool dead;
};

#endif
