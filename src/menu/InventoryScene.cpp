#include "../../src/menu/InventoryScene.hpp"
#include "../../src/hud/HudCanvas.hpp"
#include "../../src/inventory/ItemNames.hpp"
#include "../../src/menu/MenuController.hpp"
#include <algorithm>
#include <cstdio>

const int InventoryScene::Layout::SCALE = 3;
const int InventoryScene::Layout::GUI_W = 176;
const int InventoryScene::Layout::GUI_H = 166;
const int InventoryScene::Layout::X = (MenuCanvas::W - 176 * 3) / 2;
const int InventoryScene::Layout::Y = (MenuCanvas::H - 166 * 3) / 2;

namespace
{
	/* Neutral greys for the panel and the slots; 0 is see-through on the
	 * in-game overlay, so nothing drawn uses it. */
	const uint32_t PANEL = 0xC6C6C6U;
	const uint32_t PANEL_LIGHT = 0xFFFFFFU;
	const uint32_t PANEL_DARK = 0x555555U;
	const uint32_t OUTLINE = 0x010101U;
	const uint32_t SLOT = 0x8B8B8BU;
	const uint32_t SLOT_DARK = 0x373737U;
	const uint32_t LABEL = 0x404040U;
	const uint32_t HIGHLIGHT = 0xDADADAU;

	/* Armour slots top to bottom, then the off hand. */
	const uint32_t ARMOR_SLOTS[5] = {MINECRAFT_EQUIPMENT_HEAD,
		MINECRAFT_EQUIPMENT_CHEST, MINECRAFT_EQUIPMENT_LEGS,
		MINECRAFT_EQUIPMENT_FEET, MINECRAFT_EQUIPMENT_OFF_HAND};

	int gx(int gui_x)
	{
		return (InventoryScene::Layout::X + gui_x * InventoryScene::Layout::SCALE);
	}

	int gy(int gui_y)
	{
		return (InventoryScene::Layout::Y + gui_y * InventoryScene::Layout::SCALE);
	}

	bool same_target(const InventoryScene::Target &a,
		const InventoryScene::Target &b)
	{
		return (a.kind == b.kind && a.index == b.index);
	}
}

InventoryScene::InventoryScene() : MenuScene(), model_(), request_ready_(false),
	close_(false), request_(), message_(), mouse_x_(-1), mouse_y_(-1),
	dragging_(false), drag_right_(false), drag_targets_(),
	last_click_{Target::NONE, -1}, last_click_time_()
{
}

InventoryScene::InventoryScene(const InventoryScene &other) : InventoryScene()
{
	(void)other;
}

InventoryScene::~InventoryScene()
{
}

InventoryScene &InventoryScene::operator=(const InventoryScene &other)
{
	(void)other;
	return (*this);
}

void InventoryScene::on_enter()
{
	request_ready_ = false;
	close_ = false;
	dragging_ = false;
	drag_targets_.clear();
	message_.clear();
}

void InventoryScene::set_model(const InventoryScreenModel &model)
{
	model_ = model;
}

void InventoryScene::set_message(const std::string &message)
{
	message_ = message;
}

const InventoryScreenModel &InventoryScene::model() const
{
	return (model_);
}

bool InventoryScene::take_request(InventoryScreenRequest &request_out)
{
	if (!request_ready_)
		return (false);
	request_out = request_;
	request_ready_ = false;
	return (true);
}

bool InventoryScene::wants_close() const
{
	return (close_);
}

void InventoryScene::clear_close()
{
	close_ = false;
}

void InventoryScene::queue(const InventoryScreenRequest &request)
{
	request_ = request;
	request_ready_ = true;
}

void InventoryScene::queue_layout()
{
	InventoryScreenRequest request = {};

	request.kind = InventoryScreenRequest::LAYOUT;
	request.layout = model_.layout;
	this->queue(request);
}

bool InventoryScene::target_position(const Target &target, int *x_out,
	int *y_out) const
{
	int x = -1;
	int y = -1;
	const bool table = model_.crafting_table;

	switch (target.kind)
	{
		case Target::SLOT:
			if (target.index < 0 || target.index >= InventoryLayout::SLOT_COUNT)
				return (false);
			if (target.index < InventoryLayout::HOTBAR_SIZE)
			{
				x = 8 + target.index * 18;
				y = 142;
			}
			else
			{
				const int row = (target.index - InventoryLayout::HOTBAR_SIZE) / 9;
				x = 8 + ((target.index - InventoryLayout::HOTBAR_SIZE) % 9) * 18;
				y = 84 + row * 18;
			}
			break ;
		case Target::GRID:
		{
			const int width = table ? 3 : 2;
			const int column = target.index % 3;
			const int row = target.index / 3;
			if (target.index < 0 || target.index >= 9 || column >= width
				|| row >= width)
				return (false);
			x = (table ? 30 : 98) + column * 18;
			y = (table ? 17 : 18) + row * 18;
			break ;
		}
		case Target::RESULT:
			x = table ? 124 : 154;
			y = table ? 35 : 28;
			break ;
		case Target::ARMOR:
			if (table || target.index < 0 || target.index >= 5)
				return (false);
			x = target.index < 4 ? 8 : 77;
			y = target.index < 4 ? 8 + target.index * 18 : 62;
			break ;
		default:
			return (false);
	}
	if (x_out != nullptr)
		*x_out = gx(x);
	if (y_out != nullptr)
		*y_out = gy(y);
	return (true);
}

InventoryScene::Target InventoryScene::target_at(int x, int y) const
{
	const int size = 18 * Layout::SCALE;
	const Target::Kind kinds[4] = {Target::SLOT, Target::GRID, Target::RESULT,
		Target::ARMOR};
	const int counts[4] = {InventoryLayout::SLOT_COUNT, 9, 1, 5};

	for (int kind = 0; kind < 4; ++kind)
		for (int index = 0; index < counts[kind]; ++index)
		{
			const Target target = {kinds[kind], index};
			int left = 0;
			int top = 0;
			if (!this->target_position(target, &left, &top))
				continue ;
			left -= Layout::SCALE;
			top -= Layout::SCALE;
			if (x >= left && x < left + size && y >= top && y < top + size)
				return (target);
		}
	if (x < Layout::X || y < Layout::Y || x >= Layout::X + Layout::GUI_W * Layout::SCALE
		|| y >= Layout::Y + Layout::GUI_H * Layout::SCALE)
		return (Target{Target::OUTSIDE, -1});
	return (Target{Target::NONE, -1});
}

static InventoryLayout::Area area_of(const InventoryScene::Target &target)
{
	return (target.kind == InventoryScene::Target::GRID
		? InventoryLayout::Area::GRID : InventoryLayout::Area::SLOT);
}

static bool is_cell(const InventoryScene::Target &target)
{
	return (target.kind == InventoryScene::Target::SLOT
		|| target.kind == InventoryScene::Target::GRID);
}

void InventoryScene::finish_drag()
{
	InventoryLayout &layout = model_.layout;
	const ItemStack held = layout.cursor();

	dragging_ = false;
	if (held.empty() || drag_targets_.empty())
	{
		drag_targets_.clear();
		return ;
	}
	if (drag_targets_.size() == 1U)
	{
		const Target &only = drag_targets_[0];
		if (drag_right_)
			layout.right_click(area_of(only), only.index);
		else
			layout.left_click(area_of(only), only.index);
	}
	else
	{
		/* Minecraft spreads the held stack evenly (left) or puts one in
		 * each slot (right); the rest stays on the cursor. */
		const int32_t share = drag_right_ ? 1 : std::max<int32_t>(1,
			held.count / static_cast<int32_t>(drag_targets_.size()));
		int32_t left_over = held.count;
		for (const Target &target : drag_targets_)
		{
			ItemStack &cell = layout.at(area_of(target), target.index);
			const int32_t room = cell.empty() ? layout.max_stack(held.item_id)
				: layout.max_stack(held.item_id) - cell.count;
			const int32_t moved = std::min(std::min(share, room), left_over);
			if (moved <= 0)
				continue ;
			if (cell.empty())
				cell = {held.item_id, 0};
			cell.count += moved;
			left_over -= moved;
		}
		layout.set_cursor({held.item_id, left_over});
	}
	drag_targets_.clear();
	this->queue_layout();
}

void InventoryScene::update(const MenuCanvas::MenuInput &in, MenuController &ctl)
{
	(void)ctl;
	InventoryLayout &layout = model_.layout;
	const Target target = this->target_at(in.mouse_x, in.mouse_y);

	mouse_x_ = in.mouse_x;
	mouse_y_ = in.mouse_y;
	if (in.key_escape || in.key_inventory)
	{
		InventoryScreenRequest request = {};
		request.kind = InventoryScreenRequest::CLOSE;
		request.layout = layout;
		this->queue(request);
		close_ = true;
		return ;
	}
	/* A drag in progress: collect the slots the held stack passes over. */
	if (dragging_)
	{
		const bool held = drag_right_ ? in.mouse_right_down : in.mouse_down;
		if (is_cell(target))
		{
			const ItemStack &cell = layout.at(area_of(target), target.index);
			bool seen = false;
			for (const Target &other : drag_targets_)
				seen = seen || same_target(other, target);
			if (!seen && (cell.empty() || cell.item_id == layout.cursor().item_id))
				drag_targets_.push_back(target);
		}
		if (!held)
			this->finish_drag();
		return ;
	}
	if (in.number_key > 0 && is_cell(target))
	{
		layout.swap_with_hotbar(area_of(target), target.index, in.number_key - 1);
		this->queue_layout();
		return ;
	}
	const bool left = in.mouse_clicked;
	const bool right = in.mouse_right_clicked && !left;
	if (!left && !right)
		return ;
	if (target.kind == Target::RESULT)
	{
		InventoryScreenRequest request = {};
		request.kind = InventoryScreenRequest::CRAFT_RESULT;
		request.layout = layout;
		request.shift = in.shift_down;
		this->queue(request);
		return ;
	}
	if (target.kind == Target::ARMOR)
	{
		InventoryScreenRequest request = {};
		request.layout = layout;
		request.equipment_slot = ARMOR_SLOTS[target.index];
		request.kind = layout.cursor().empty()
			? InventoryScreenRequest::UNEQUIP_TO_CURSOR
			: InventoryScreenRequest::EQUIP_CURSOR;
		this->queue(request);
		return ;
	}
	if (!is_cell(target))
		return ;
	const auto now = std::chrono::steady_clock::now();
	const bool double_click = left && same_target(target, last_click_)
		&& now - last_click_time_ < std::chrono::milliseconds(250);
	last_click_ = left ? target : Target{Target::NONE, -1};
	last_click_time_ = now;
	if (in.shift_down && left)
	{
		layout.shift_click(area_of(target), target.index);
		this->queue_layout();
		return ;
	}
	if (double_click && !layout.cursor().empty())
	{
		layout.gather_to_cursor();
		this->queue_layout();
		return ;
	}
	if (!layout.cursor().empty())
	{
		/* With a stack in hand, wait for the button to come up: it may
		 * become a drag over several slots. */
		dragging_ = true;
		drag_right_ = right;
		drag_targets_.clear();
		drag_targets_.push_back(target);
		if (!(right ? in.mouse_right_down : in.mouse_down))
			this->finish_drag();
		return ;
	}
	if (right)
		layout.right_click(area_of(target), target.index);
	else
		layout.left_click(area_of(target), target.index);
	this->queue_layout();
}

void InventoryScene::render_slot(MenuCanvas &c, int x, int y) const
{
	const int s = Layout::SCALE;

	c.fill_rect(x - s, y - s, 18 * s, 18 * s, SLOT);
	c.fill_rect(x - s, y - s, 17 * s, s, SLOT_DARK);
	c.fill_rect(x - s, y - s, s, 17 * s, SLOT_DARK);
	c.fill_rect(x, y + 16 * s, 17 * s, s, PANEL_LIGHT);
	c.fill_rect(x + 16 * s, y, s, 17 * s, PANEL_LIGHT);
}

void InventoryScene::render_item(MenuCanvas &c, int x, int y,
	const ItemStack &stack) const
{
	const int s = Layout::SCALE;
	uint32_t pixels[18 * 18] = {};
	uint32_t block_id = 0U;

	if (stack.empty())
		return ;
	const auto found = model_.display_blocks.find(stack.item_id);
	if (found != model_.display_blocks.end())
		block_id = found->second;
	HudCanvas::draw_item_icon(pixels, 18, 18, 0, 0, stack.item_id, block_id);
	if (stack.count > 1)
		HudCanvas::draw_count(pixels, 18, 18, 17, 17, stack.count);
	for (int row = 0; row < 18; ++row)
		for (int column = 0; column < 18; ++column)
		{
			const uint32_t argb = pixels[row * 18 + column];
			if ((argb >> 24U) < 0x80U)
				continue ;
			uint32_t rgb = argb & 0xFFFFFFU;
			if (rgb == 0U)
				rgb = OUTLINE;
			c.fill_rect(x + column * s, y + row * s, s, s, rgb);
		}
}

void InventoryScene::render_panel(MenuCanvas &c) const
{
	const int s = Layout::SCALE;
	const int x = Layout::X;
	const int y = Layout::Y;
	const int w = Layout::GUI_W * s;
	const int h = Layout::GUI_H * s;

	c.fill_rect(x, y, w, h, OUTLINE);
	c.fill_rect(x + s, y + s, w - 2 * s, h - 2 * s, PANEL_LIGHT);
	c.fill_rect(x + 3 * s, y + 3 * s, w - 4 * s, h - 4 * s, PANEL_DARK);
	c.fill_rect(x + 3 * s, y + 3 * s, w - 6 * s, h - 6 * s, PANEL);
}

void InventoryScene::render_tooltip(MenuCanvas &c) const
{
	const Target target = this->target_at(mouse_x_, mouse_y_);
	ItemStack stack = {0, 0};

	if (!model_.layout.cursor().empty())
		return ;
	if (is_cell(target))
		stack = model_.layout.at(area_of(target), target.index);
	else if (target.kind == Target::RESULT)
		stack = model_.result;
	else if (target.kind == Target::ARMOR)
		for (const InventoryScreenEquipment &worn : model_.equipment)
			if (worn.slot == ARMOR_SLOTS[target.index])
				stack = {worn.item_id, 1};
	if (stack.empty())
		return ;
	const std::string name = ItemNames::name_for(stack.item_id);
	const int width = static_cast<int>(name.size()) * 9 + 16;
	const int x = std::min(mouse_x_ + 18, MenuCanvas::W - width - 2);
	const int y = std::max(2, mouse_y_ - 30);
	c.fill_rect(x, y, width, 26, 0x100010U);
	c.draw_border(x + 1, y + 1, width - 2, 24, 0x2A0A5AU, 2);
	c.draw_text(x + 8, y + 5, name.c_str(), 2, PANEL_LIGHT);
}

void InventoryScene::render(MenuCanvas &c) const
{
	const int s = Layout::SCALE;
	const bool table = model_.crafting_table;
	const Target hovered = this->target_at(mouse_x_, mouse_y_);

	this->render_panel(c);
	if (table)
	{
		c.draw_text(gx(28), gy(6), "Crafting", 2, LABEL);
		c.draw_text(gx(8), gy(72), "Inventory", 2, LABEL);
	}
	else
	{
		c.draw_text(gx(97), gy(6), "Crafting", 2, LABEL);
		/* Where Minecraft shows the player: a dark frame. */
		c.fill_rect(gx(26), gy(8), 50 * s, 70 * s, OUTLINE);
		c.fill_rect(gx(27), gy(9), 48 * s, 68 * s, 0x202020U);
		c.fill_rect(gx(44), gy(18), 14 * s, 14 * s, 0xD8A070U);
		c.fill_rect(gx(42), gy(33), 18 * s, 22 * s, 0x2E8CA8U);
		c.fill_rect(gx(43), gy(55), 7 * s, 18 * s, 0x34356EU);
		c.fill_rect(gx(52), gy(55), 7 * s, 18 * s, 0x34356EU);
	}
	/* The arrow between the grid and the result. */
	{
		/* Minecraft's arrow: 22 pixels long, a 7-pixel head. */
		const int ax = table ? 90 : 134;
		const int ay = table ? 35 : 28;
		const int shaft = table ? 15 : 9;
		c.fill_rect(gx(ax), gy(ay + 6), shaft * s, 4 * s, 0x8B8B8BU);
		for (int step = 0; step < 7; ++step)
			c.fill_rect(gx(ax + shaft + step), gy(ay + 1 + step), s,
				(14 - step * 2) * s, 0x8B8B8BU);
	}
	for (int kind = 0; kind < 4; ++kind)
	{
		const Target::Kind kinds[4] = {Target::SLOT, Target::GRID,
			Target::RESULT, Target::ARMOR};
		const int counts[4] = {InventoryLayout::SLOT_COUNT, 9, 1, 5};
		for (int index = 0; index < counts[kind]; ++index)
		{
			const Target target = {kinds[kind], index};
			int x = 0;
			int y = 0;
			if (!this->target_position(target, &x, &y))
				continue ;
			if (kinds[kind] == Target::RESULT && table)
			{
				/* Minecraft's result slot is larger: 26 by 26. */
				c.fill_rect(x - 5 * s, y - 5 * s, 26 * s, 26 * s, SLOT);
				c.fill_rect(x - 5 * s, y - 5 * s, 25 * s, s, SLOT_DARK);
				c.fill_rect(x - 5 * s, y - 5 * s, s, 25 * s, SLOT_DARK);
				c.fill_rect(x - 4 * s, y + 20 * s, 25 * s, s, PANEL_LIGHT);
				c.fill_rect(x + 20 * s, y - 4 * s, s, 25 * s, PANEL_LIGHT);
			}
			else
				this->render_slot(c, x, y);
			if (same_target(target, hovered))
				c.fill_rect(x, y, 16 * s, 16 * s, HIGHLIGHT);
			ItemStack stack = {0, 0};
			if (kinds[kind] == Target::SLOT || kinds[kind] == Target::GRID)
				stack = model_.layout.at(area_of(target), index);
			else if (kinds[kind] == Target::RESULT)
				stack = model_.result;
			else
				for (const InventoryScreenEquipment &worn : model_.equipment)
					if (worn.slot == ARMOR_SLOTS[index])
						stack = {worn.item_id, 1};
			this->render_item(c, x, y, stack);
		}
	}
	/* The selected hotbar slot. */
	{
		int x = 0;
		int y = 0;
		if (this->target_position(Target{Target::SLOT,
				model_.layout.selected()}, &x, &y))
			c.draw_border(x - s, y - s, 18 * s, 18 * s, PANEL_LIGHT, 2);
	}
	if (!message_.empty())
		c.draw_text(Layout::X, Layout::Y + Layout::GUI_H * s + 4,
			message_.c_str(), 2, PANEL_LIGHT);
	/* The held stack follows the mouse. */
	if (!model_.layout.cursor().empty())
		this->render_item(c, mouse_x_ - 8 * s, mouse_y_ - 8 * s,
			model_.layout.cursor());
	else
		this->render_tooltip(c);
}
