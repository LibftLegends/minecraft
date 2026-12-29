#ifndef INVENTORY_LAYOUT_HPP
# define INVENTORY_LAYOUT_HPP

# include <cstdint>
# include <functional>
# include <map>

/*
 * Minecraft's view of the player's items: 36 slots of real stacks (0 to 8
 * the hotbar, 9 to 35 the three rows above it, top row first), a crafting
 * grid (2 by 2 in the inventory, 3 by 3 at a crafting table) and the stack
 * held by the mouse cursor while a screen is open.
 *
 * The game's inventory only knows how many of each item the player owns.
 * This layout decides where those items are, and follows Minecraft's rules
 * for every click; sync() keeps it in line with what the player owns when
 * items arrive or leave by other means (picked up, placed, crafted, worn).
 */
struct ItemStack
{
	int32_t item_id;
	int32_t count;

	bool empty() const { return (item_id <= 0 || count <= 0); }
};

class InventoryLayout
{
  public:
	static constexpr int HOTBAR_SIZE = 9;
	static constexpr int SLOT_COUNT = 36;
	static constexpr int GRID_SIZE = 9;

	/* The places a click can land on. */
	enum class Area
	{
		SLOT,
		GRID
	};

	/* Largest stack of an item: 64 for most, 16 for some, 1 for tools. */
	typedef std::function<int32_t(int32_t item_id)> MaxStack;

	InventoryLayout();

	void set_max_stack(const MaxStack &max_stack);
	const MaxStack &max_stack_function() const { return (_max_stack); }
	int32_t max_stack(int32_t item_id) const;
	void clear();

	/* Brings the layout in line with `totals` (item id to amount owned).
	 * Extra items go where a pickup puts them; missing ones are taken from
	 * the selected slot first, then from the end of the inventory. */
	void sync(const std::map<int32_t, int32_t> &totals);
	/* What the layout holds, by item: slots, grid and cursor together. */
	std::map<int32_t, int32_t> totals() const;

	const ItemStack &slot(int index) const;
	const ItemStack &grid(int index) const;
	const ItemStack &cursor() const;
	ItemStack &at(Area area, int index);
	const ItemStack &at(Area area, int index) const;
	void set_cursor(const ItemStack &stack);

	/* Selection: the held item is the selected hotbar slot. */
	int selected() const;
	void select(int hotbar_index);
	/* One step right (+1) or left (-1), wrapping as in Minecraft. */
	void scroll(int direction);
	int32_t selected_item() const;

	/* 2 in the inventory screen, 3 at a crafting table. */
	int grid_width() const;
	void set_grid_width(int width);

	/* Minecraft's clicks on a slot or grid cell. */
	void left_click(Area area, int index);
	void right_click(Area area, int index);
	/* Shift-click: moves the stack to the other part of the inventory
	 * (hotbar and rows swap; the grid empties into the inventory). */
	void shift_click(Area area, int index);
	/* Number key 1 to 9 over a slot: swaps it with that hotbar slot. */
	void swap_with_hotbar(Area area, int index, int hotbar_index);
	/* Double click: gathers that item from everywhere onto the cursor, up
	 * to a full stack. */
	void gather_to_cursor();

	/* Adds items as a pickup does: onto stacks of that item (hotbar first),
	 * then into the first empty hotbar slot, then the rows. Returns what
	 * did not fit. */
	int32_t add(int32_t item_id, int32_t count);
	/* As add(), in the order Minecraft fills when shift-clicking a crafted
	 * result: hotbar from the right, then the rows from the bottom. */
	int32_t add_from_result(int32_t item_id, int32_t count);
	/* Closing a screen: the grid and the cursor go back to the slots. What
	 * does not fit is returned by item (Minecraft drops it). */
	std::map<int32_t, int32_t> return_grid_and_cursor();
	/* After a craft: one item less in every occupied grid cell. */
	void consume_grid();

  private:
	ItemStack _slots[SLOT_COUNT];
	ItemStack _grid[GRID_SIZE];
	ItemStack _cursor;
	int _selected;
	int _grid_width;
	MaxStack _max_stack;

	bool area_valid(Area area, int index) const;
	int32_t add_in_order(int32_t item_id, int32_t count, const int *order,
		int order_size);
	int32_t move_into(ItemStack &stack, const int *order, int order_size);
	int32_t remove(int32_t item_id, int32_t count);
};

#endif
