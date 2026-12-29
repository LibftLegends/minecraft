#include "InventoryLayout.hpp"
#include <algorithm>
#include <utility>
#include <vector>

namespace
{
	const ItemStack EMPTY = {0, 0};

	void normalize(ItemStack &stack)
	{
		if (stack.item_id <= 0 || stack.count <= 0)
			stack = EMPTY;
	}

	/* Pickup order: the hotbar, then the rows from the top. */
	const int *pickup_order()
	{
		static int order[InventoryLayout::SLOT_COUNT];
		static bool built = false;

		if (!built)
		{
			for (int index = 0; index < InventoryLayout::SLOT_COUNT; ++index)
				order[index] = index;
			built = true;
		}
		return (order);
	}

	/* Crafted results: hotbar right to left, then the rows bottom up. */
	const int *result_order()
	{
		static int order[InventoryLayout::SLOT_COUNT];
		static bool built = false;

		if (!built)
		{
			int next = 0;
			for (int index = InventoryLayout::HOTBAR_SIZE - 1; index >= 0; --index)
				order[next++] = index;
			for (int index = InventoryLayout::SLOT_COUNT - 1;
				index >= InventoryLayout::HOTBAR_SIZE; --index)
				order[next++] = index;
			built = true;
		}
		return (order);
	}

	/* The rows, top to bottom; and the hotbar alone. */
	const int *rows_order()
	{
		static int order[InventoryLayout::SLOT_COUNT - InventoryLayout::HOTBAR_SIZE];
		for (int index = 0; index < InventoryLayout::SLOT_COUNT
			- InventoryLayout::HOTBAR_SIZE; ++index)
			order[index] = InventoryLayout::HOTBAR_SIZE + index;
		return (order);
	}

	/* The grid empties into the rows first, then the hotbar. */
	const int *grid_return_order()
	{
		static int order[InventoryLayout::SLOT_COUNT];
		int next = 0;
		for (int index = InventoryLayout::HOTBAR_SIZE;
			index < InventoryLayout::SLOT_COUNT; ++index)
			order[next++] = index;
		for (int index = 0; index < InventoryLayout::HOTBAR_SIZE; ++index)
			order[next++] = index;
		return (order);
	}
}

InventoryLayout::InventoryLayout() : _cursor(EMPTY), _selected(0),
	_grid_width(2), _max_stack()
{
	this->clear();
}

void InventoryLayout::set_max_stack(const MaxStack &max_stack)
{
	_max_stack = max_stack;
}

int32_t InventoryLayout::max_stack(int32_t item_id) const
{
	if (!_max_stack)
		return (64);
	return (std::max(1, std::min(64, _max_stack(item_id))));
}

void InventoryLayout::clear()
{
	std::fill(std::begin(_slots), std::end(_slots), EMPTY);
	std::fill(std::begin(_grid), std::end(_grid), EMPTY);
	_cursor = EMPTY;
}

std::map<int32_t, int32_t> InventoryLayout::totals() const
{
	std::map<int32_t, int32_t> result;

	for (const ItemStack &stack : _slots)
		if (!stack.empty())
			result[stack.item_id] += stack.count;
	for (const ItemStack &stack : _grid)
		if (!stack.empty())
			result[stack.item_id] += stack.count;
	if (!_cursor.empty())
		result[_cursor.item_id] += _cursor.count;
	return (result);
}

int32_t InventoryLayout::remove(int32_t item_id, int32_t count)
{
	auto take = [&](ItemStack &stack)
	{
		if (count <= 0 || stack.empty() || stack.item_id != item_id)
			return ;
		const int32_t taken = std::min(count, stack.count);
		stack.count -= taken;
		count -= taken;
		normalize(stack);
	};

	take(_slots[_selected]);
	for (int index = SLOT_COUNT - 1; index >= HOTBAR_SIZE; --index)
		take(_slots[index]);
	for (int index = HOTBAR_SIZE - 1; index >= 0; --index)
		take(_slots[index]);
	for (int index = GRID_SIZE - 1; index >= 0; --index)
		take(_grid[index]);
	take(_cursor);
	return (count);
}

void InventoryLayout::sync(const std::map<int32_t, int32_t> &totals_wanted)
{
	const std::map<int32_t, int32_t> held = this->totals();

	for (const auto &entry : held)
	{
		const auto wanted = totals_wanted.find(entry.first);
		const int32_t target = wanted == totals_wanted.end() ? 0 : wanted->second;
		if (entry.second > target)
			(void)this->remove(entry.first, entry.second - target);
	}
	for (const auto &entry : totals_wanted)
	{
		if (entry.first <= 0 || entry.second <= 0)
			continue ;
		const auto have = held.find(entry.first);
		const int32_t current = have == held.end() ? 0 : have->second;
		if (entry.second > current)
			(void)this->add(entry.first, entry.second - current);
	}
}

const ItemStack &InventoryLayout::slot(int index) const
{
	if (index < 0 || index >= SLOT_COUNT)
		return (EMPTY);
	return (_slots[index]);
}

const ItemStack &InventoryLayout::grid(int index) const
{
	if (index < 0 || index >= GRID_SIZE)
		return (EMPTY);
	return (_grid[index]);
}

const ItemStack &InventoryLayout::cursor() const
{
	return (_cursor);
}

bool InventoryLayout::area_valid(Area area, int index) const
{
	if (area == Area::SLOT)
		return (index >= 0 && index < SLOT_COUNT);
	return (index >= 0 && index < GRID_SIZE
		&& index % 3 < _grid_width && index / 3 < _grid_width);
}

ItemStack &InventoryLayout::at(Area area, int index)
{
	static ItemStack scratch;

	scratch = EMPTY;
	if (!this->area_valid(area, index))
		return (scratch);
	return (area == Area::SLOT ? _slots[index] : _grid[index]);
}

const ItemStack &InventoryLayout::at(Area area, int index) const
{
	if (!this->area_valid(area, index))
		return (EMPTY);
	return (area == Area::SLOT ? _slots[index] : _grid[index]);
}

void InventoryLayout::set_cursor(const ItemStack &stack)
{
	_cursor = stack;
	normalize(_cursor);
}

int InventoryLayout::selected() const
{
	return (_selected);
}

void InventoryLayout::select(int hotbar_index)
{
	if (hotbar_index >= 0 && hotbar_index < HOTBAR_SIZE)
		_selected = hotbar_index;
}

void InventoryLayout::scroll(int direction)
{
	if (direction == 0)
		return ;
	_selected = ((_selected + (direction > 0 ? 1 : -1)) % HOTBAR_SIZE
		+ HOTBAR_SIZE) % HOTBAR_SIZE;
}

int32_t InventoryLayout::selected_item() const
{
	return (_slots[_selected].empty() ? 0 : _slots[_selected].item_id);
}

int InventoryLayout::grid_width() const
{
	return (_grid_width);
}

void InventoryLayout::set_grid_width(int width)
{
	_grid_width = width == 3 ? 3 : 2;
}

void InventoryLayout::left_click(Area area, int index)
{
	if (!this->area_valid(area, index))
		return ;
	ItemStack &target = this->at(area, index);

	if (_cursor.empty())
	{
		_cursor = target;
		target = EMPTY;
		return ;
	}
	if (target.empty())
	{
		const int32_t moved = std::min(_cursor.count,
			this->max_stack(_cursor.item_id));
		target = {_cursor.item_id, moved};
		_cursor.count -= moved;
		normalize(_cursor);
		return ;
	}
	if (target.item_id == _cursor.item_id)
	{
		const int32_t room = this->max_stack(target.item_id) - target.count;
		const int32_t moved = std::max(0, std::min(room, _cursor.count));
		target.count += moved;
		_cursor.count -= moved;
		normalize(_cursor);
		return ;
	}
	if (_cursor.count <= this->max_stack(_cursor.item_id))
		std::swap(target, _cursor);
}

void InventoryLayout::right_click(Area area, int index)
{
	if (!this->area_valid(area, index))
		return ;
	ItemStack &target = this->at(area, index);

	if (_cursor.empty())
	{
		if (target.empty())
			return ;
		/* Picks up the larger half. */
		const int32_t taken = (target.count + 1) / 2;
		_cursor = {target.item_id, taken};
		target.count -= taken;
		normalize(target);
		return ;
	}
	if (target.empty() || (target.item_id == _cursor.item_id
			&& target.count < this->max_stack(target.item_id)))
	{
		/* Places one. */
		target.item_id = _cursor.item_id;
		target.count += 1;
		_cursor.count -= 1;
		normalize(_cursor);
		return ;
	}
	if (target.item_id != _cursor.item_id
		&& _cursor.count <= this->max_stack(_cursor.item_id))
		std::swap(target, _cursor);
}

int32_t InventoryLayout::move_into(ItemStack &stack, const int *order,
	int order_size)
{
	if (stack.empty())
		return (0);
	const int32_t leftover = this->add_in_order(stack.item_id, stack.count,
		order, order_size);
	stack.count = leftover;
	normalize(stack);
	return (leftover);
}

void InventoryLayout::shift_click(Area area, int index)
{
	if (!this->area_valid(area, index))
		return ;
	if (area == Area::GRID)
	{
		ItemStack moving = _grid[index];
		_grid[index] = EMPTY;
		(void)this->move_into(moving, grid_return_order(), SLOT_COUNT);
		_grid[index] = moving;
		return ;
	}
	ItemStack moving = _slots[index];
	_slots[index] = EMPTY;
	if (index < HOTBAR_SIZE)
		(void)this->move_into(moving, rows_order(), SLOT_COUNT - HOTBAR_SIZE);
	else
		(void)this->move_into(moving, pickup_order(), HOTBAR_SIZE);
	_slots[index] = moving;
}

void InventoryLayout::swap_with_hotbar(Area area, int index, int hotbar_index)
{
	if (!this->area_valid(area, index) || hotbar_index < 0
		|| hotbar_index >= HOTBAR_SIZE)
		return ;
	ItemStack &target = this->at(area, index);
	if (&target == &_slots[hotbar_index])
		return ;
	std::swap(target, _slots[hotbar_index]);
}

void InventoryLayout::gather_to_cursor()
{
	if (_cursor.empty())
		return ;
	const int32_t limit = this->max_stack(_cursor.item_id);
	auto gather = [&](ItemStack &stack)
	{
		if (_cursor.count >= limit || stack.empty()
			|| stack.item_id != _cursor.item_id)
			return ;
		const int32_t taken = std::min(limit - _cursor.count, stack.count);
		_cursor.count += taken;
		stack.count -= taken;
		normalize(stack);
	};
	/* Minecraft takes partial stacks before full ones. */
	for (int pass = 0; pass < 2; ++pass)
	{
		for (ItemStack &stack : _grid)
			if (pass == 1 || stack.count < limit)
				gather(stack);
		for (ItemStack &stack : _slots)
			if (pass == 1 || stack.count < limit)
				gather(stack);
	}
}

int32_t InventoryLayout::add_in_order(int32_t item_id, int32_t count,
	const int *order, int order_size)
{
	const int32_t limit = this->max_stack(item_id);

	if (item_id <= 0 || count <= 0)
		return (0);
	for (int step = 0; step < order_size && count > 0; ++step)
	{
		ItemStack &stack = _slots[order[step]];
		if (stack.empty() || stack.item_id != item_id || stack.count >= limit)
			continue ;
		const int32_t moved = std::min(count, limit - stack.count);
		stack.count += moved;
		count -= moved;
	}
	for (int step = 0; step < order_size && count > 0; ++step)
	{
		ItemStack &stack = _slots[order[step]];
		if (!stack.empty())
			continue ;
		const int32_t moved = std::min(count, limit);
		stack = {item_id, moved};
		count -= moved;
	}
	return (count);
}

int32_t InventoryLayout::add(int32_t item_id, int32_t count)
{
	return (this->add_in_order(item_id, count, pickup_order(), SLOT_COUNT));
}

int32_t InventoryLayout::add_from_result(int32_t item_id, int32_t count)
{
	return (this->add_in_order(item_id, count, result_order(), SLOT_COUNT));
}

std::map<int32_t, int32_t> InventoryLayout::return_grid_and_cursor()
{
	std::map<int32_t, int32_t> leftover;

	for (ItemStack &stack : _grid)
	{
		if (this->move_into(stack, pickup_order(), SLOT_COUNT) > 0)
			leftover[stack.item_id] += stack.count;
		stack = EMPTY;
	}
	if (this->move_into(_cursor, pickup_order(), SLOT_COUNT) > 0)
		leftover[_cursor.item_id] += _cursor.count;
	_cursor = EMPTY;
	return (leftover);
}

void InventoryLayout::consume_grid()
{
	for (ItemStack &stack : _grid)
	{
		if (stack.empty())
			continue ;
		stack.count -= 1;
		normalize(stack);
	}
}
