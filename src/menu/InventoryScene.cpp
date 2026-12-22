#include "../../src/menu/InventoryScene.hpp"
#include "../../src/inventory/ItemNames.hpp"
#include "../../src/menu/MenuController.hpp"
#include <algorithm>
#include <cstdio>

const int InventoryScene::Layout::X = 20;
const int InventoryScene::Layout::Y = 16;
const int InventoryScene::Layout::W = MenuCanvas::W - 40;
const int InventoryScene::Layout::H = MenuCanvas::H - 32;
const int InventoryScene::Layout::ROW_H = 28;
const int InventoryScene::Layout::WORN_X = 36;
const int InventoryScene::Layout::PACK_X = 300;
const int InventoryScene::Layout::RECIPE_X = 620;
const int InventoryScene::Layout::LIST_Y = 92;
const int InventoryScene::Layout::PACK_W = 300;
const int InventoryScene::Layout::RECIPE_W = 300;
const int InventoryScene::Layout::PACK_ROWS = 10;
const int InventoryScene::Layout::RECIPE_ROWS = 6;

namespace
{
	static const int PAGE_BUTTON_W = 34;
	static const int PAGE_BUTTON_H = 26;
	static const int CRAFT_BUTTON_W = 120;
	static const int CRAFT_BUTTON_H = 32;
	static const int CLOSE_BUTTON_W = 120;
	static const int CLOSE_BUTTON_H = 32;
	static const uint32_t ROW_PLAIN = 0x1C2E50U;
	static const uint32_t ROW_HOVER = 0x2A507AU;
	static const uint32_t TEXT_GOOD = 0x7CE08AU;
	static const uint32_t TEXT_BAD = 0xE08A7CU;

	/* The text, shortened with ".." until it fits the width in pixels. */
	static std::string fit_text(const std::string &text, int width)
	{
		FontRenderer &font = FontRenderer::instance();
		std::string fitted = text;

		if (!font.is_loaded())
			return (fitted);
		while (fitted.size() > 3U
			&& font.text_width(fitted.c_str()) > width)
		{
			fitted.erase(fitted.size() - 1U);
			if (fitted.size() > 2U)
				fitted.replace(fitted.size() - 2U, 2U, "..");
		}
		return (fitted);
	}

	static const char *slot_label(uint32_t slot)
	{
		if (slot == MINECRAFT_EQUIPMENT_MAIN_HAND)
			return ("Main hand");
		if (slot == MINECRAFT_EQUIPMENT_OFF_HAND)
			return ("Off hand");
		if (slot == MINECRAFT_EQUIPMENT_HEAD)
			return ("Head");
		if (slot == MINECRAFT_EQUIPMENT_CHEST)
			return ("Chest");
		if (slot == MINECRAFT_EQUIPMENT_LEGS)
			return ("Legs");
		return ("Feet");
	}

	static const uint32_t WORN_SLOTS[] = {MINECRAFT_EQUIPMENT_MAIN_HAND,
		MINECRAFT_EQUIPMENT_OFF_HAND, MINECRAFT_EQUIPMENT_HEAD,
		MINECRAFT_EQUIPMENT_CHEST, MINECRAFT_EQUIPMENT_LEGS,
		MINECRAFT_EQUIPMENT_FEET};
	static const int WORN_SLOT_COUNT = 6;

	static int detail_y()
	{
		return (InventoryScene::Layout::LIST_Y
			+ InventoryScene::Layout::RECIPE_ROWS
			* InventoryScene::Layout::ROW_H + 40);
	}

	static int craft_button_y()
	{
		return (MenuCanvas::H - 16 - 44 - CRAFT_BUTTON_H);
	}

	static int pack_footer_y()
	{
		return (InventoryScene::Layout::LIST_Y
			+ InventoryScene::Layout::PACK_ROWS
			* InventoryScene::Layout::ROW_H + 6);
	}

	static int recipe_footer_y()
	{
		return (InventoryScene::Layout::LIST_Y
			+ InventoryScene::Layout::RECIPE_ROWS
			* InventoryScene::Layout::ROW_H + 6);
	}
}

InventoryScene::InventoryScene() : MenuScene(), model_(), recipe_order_(),
	pack_page_(0), recipe_page_(0), selected_recipe_id_(0U),
	selected_recipe_station_(0U), request_ready_(false), close_(false),
	request_(), message_()
{
	model_.workbench_nearby = false;
	model_.selected_block_id = 0U;
	model_.weight = 0;
	model_.weight_limit = 0;
	request_.kind = InventoryScreenRequest::NONE;
}

InventoryScene::InventoryScene(const InventoryScene &other) : MenuScene(),
	model_(other.model_), recipe_order_(other.recipe_order_),
	pack_page_(other.pack_page_), recipe_page_(other.recipe_page_),
	selected_recipe_id_(other.selected_recipe_id_),
	selected_recipe_station_(other.selected_recipe_station_),
	request_ready_(other.request_ready_), close_(other.close_),
	request_(other.request_), message_(other.message_)
{
}

InventoryScene::~InventoryScene()
{
}

InventoryScene &InventoryScene::operator=(const InventoryScene &other)
{
	if (this != &other)
	{
		model_ = other.model_;
		recipe_order_ = other.recipe_order_;
		pack_page_ = other.pack_page_;
		recipe_page_ = other.recipe_page_;
		selected_recipe_id_ = other.selected_recipe_id_;
		selected_recipe_station_ = other.selected_recipe_station_;
		request_ready_ = other.request_ready_;
		close_ = other.close_;
		request_ = other.request_;
		message_ = other.message_;
	}
	return (*this);
}

void InventoryScene::on_enter()
{
	pack_page_ = 0;
	recipe_page_ = 0;
	request_ready_ = false;
	close_ = false;
	message_.clear();
}

void InventoryScene::rebuild_order()
{
	size_t index = 0U;

	recipe_order_.clear();
	while (index < model_.recipes.size())
	{
		recipe_order_.push_back(index);
		++index;
	}
	std::stable_sort(recipe_order_.begin(), recipe_order_.end(),
		[this](size_t left, size_t right)
		{
			return (model_.recipes[left].craftable
				&& !model_.recipes[right].craftable);
		});
}

int InventoryScene::pack_page_count() const
{
	const int count = static_cast<int>(model_.items.size());

	return (std::max(1, (count + Layout::PACK_ROWS - 1) / Layout::PACK_ROWS));
}

int InventoryScene::recipe_page_count() const
{
	const int count = static_cast<int>(recipe_order_.size());

	return (std::max(1, (count + Layout::RECIPE_ROWS - 1)
		/ Layout::RECIPE_ROWS));
}

void InventoryScene::set_model(const InventoryScreenModel &model)
{
	model_ = model;
	rebuild_order();
	pack_page_ = std::min(pack_page_, pack_page_count() - 1);
	recipe_page_ = std::min(recipe_page_, recipe_page_count() - 1);
	if (selected_recipe() == nullptr)
	{
		selected_recipe_id_ = 0U;
		selected_recipe_station_ = 0U;
	}
}

void InventoryScene::set_message(const std::string &message)
{
	message_ = message;
}

const InventoryScreenModel &InventoryScene::model() const
{
	return (model_);
}

const std::vector<size_t> &InventoryScene::recipe_order() const
{
	return (recipe_order_);
}

const InventoryScreenRecipe *InventoryScene::selected_recipe() const
{
	for (const InventoryScreenRecipe &recipe : model_.recipes)
	{
		if (recipe.recipe_id == selected_recipe_id_
			&& recipe.station_id == selected_recipe_station_
			&& selected_recipe_id_ != 0U)
			return (&recipe);
	}
	return (nullptr);
}

void InventoryScene::queue(const InventoryScreenRequest &request)
{
	request_ = request;
	request_ready_ = true;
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

void InventoryScene::update_worn(const MenuCanvas::MenuInput &in,
	MenuController &ctl)
{
	int index = 0;

	while (index < WORN_SLOT_COUNT)
	{
		const int row_y = Layout::LIST_Y + index * Layout::ROW_H;

		if (ctl.canvas().was_clicked(Layout::WORN_X, row_y, 244,
				Layout::ROW_H - 2, in))
		{
			for (const InventoryScreenEquipment &worn : model_.equipment)
			{
				if (worn.slot == WORN_SLOTS[index])
				{
					InventoryScreenRequest request = {};

					request.kind = InventoryScreenRequest::UNEQUIP;
					request.equipment_slot = worn.slot;
					queue(request);
				}
			}
		}
		++index;
	}
}

void InventoryScene::update_pack(const MenuCanvas::MenuInput &in,
	MenuController &ctl)
{
	const int first = pack_page_ * Layout::PACK_ROWS;
	int row = 0;

	while (row < Layout::PACK_ROWS
		&& first + row < static_cast<int>(model_.items.size()))
	{
		const InventoryScreenItem &item = model_.items[static_cast<size_t>(first + row)];

		if (ctl.canvas().was_clicked(Layout::PACK_X, Layout::LIST_Y
				+ row * Layout::ROW_H, Layout::PACK_W, Layout::ROW_H - 2, in))
		{
			InventoryScreenRequest request = {};

			if (item.equipment_slot != 0U)
			{
				request.kind = InventoryScreenRequest::EQUIP;
				request.inventory_slot = item.slot;
				request.equipment_slot = item.equipment_slot;
				queue(request);
			}
			else if (item.block_id != 0U)
			{
				request.kind = InventoryScreenRequest::SELECT_BLOCK;
				request.block_id = item.block_id;
				queue(request);
			}
			else
				message_ = "That item cannot be used on its own.";
		}
		++row;
	}
	if (pack_page_ > 0 && ctl.canvas().was_clicked(Layout::PACK_X,
			pack_footer_y(), PAGE_BUTTON_W, PAGE_BUTTON_H, in))
		--pack_page_;
	if (pack_page_ + 1 < pack_page_count() && ctl.canvas().was_clicked(
			Layout::PACK_X + Layout::PACK_W - PAGE_BUTTON_W, pack_footer_y(),
			PAGE_BUTTON_W, PAGE_BUTTON_H, in))
		++pack_page_;
}

void InventoryScene::update_recipes(const MenuCanvas::MenuInput &in,
	MenuController &ctl)
{
	const int first = recipe_page_ * Layout::RECIPE_ROWS;
	const InventoryScreenRecipe *chosen;
	int row = 0;

	while (row < Layout::RECIPE_ROWS
		&& first + row < static_cast<int>(recipe_order_.size()))
	{
		const InventoryScreenRecipe &recipe =
			model_.recipes[recipe_order_[static_cast<size_t>(first + row)]];

		if (ctl.canvas().was_clicked(Layout::RECIPE_X, Layout::LIST_Y
				+ row * Layout::ROW_H, Layout::RECIPE_W, Layout::ROW_H - 2, in))
		{
			selected_recipe_id_ = recipe.recipe_id;
			selected_recipe_station_ = recipe.station_id;
		}
		++row;
	}
	if (recipe_page_ > 0 && ctl.canvas().was_clicked(Layout::RECIPE_X,
			recipe_footer_y(), PAGE_BUTTON_W, PAGE_BUTTON_H, in))
		--recipe_page_;
	if (recipe_page_ + 1 < recipe_page_count() && ctl.canvas().was_clicked(
			Layout::RECIPE_X + Layout::RECIPE_W - PAGE_BUTTON_W,
			recipe_footer_y(), PAGE_BUTTON_W, PAGE_BUTTON_H, in))
		++recipe_page_;
	chosen = selected_recipe();
	if (chosen != nullptr && ctl.canvas().was_clicked(Layout::RECIPE_X,
			craft_button_y(), CRAFT_BUTTON_W, CRAFT_BUTTON_H, in))
	{
		if (chosen->craftable)
		{
			InventoryScreenRequest request = {};

			request.kind = InventoryScreenRequest::CRAFT;
			request.recipe_id = chosen->recipe_id;
			request.station_id = chosen->station_id;
			queue(request);
		}
		else
			message_ = "You are missing some of the ingredients.";
	}
}

void InventoryScene::update(const MenuCanvas::MenuInput &in,
	MenuController &ctl)
{
	if (in.key_escape || in.key_inventory
		|| ctl.canvas().was_clicked(Layout::X + Layout::W - CLOSE_BUTTON_W - 16,
			MenuCanvas::H - 16 - 44, CLOSE_BUTTON_W, CLOSE_BUTTON_H, in))
	{
		close_ = true;
		return ;
	}
	update_worn(in, ctl);
	update_pack(in, ctl);
	update_recipes(in, ctl);
}

void InventoryScene::render_worn(MenuCanvas &c) const
{
	int index = 0;

	c.draw_text(Layout::WORN_X, Layout::LIST_Y - 30, "WORN", 2,
		MenuCanvas::Colors::TITLE);
	while (index < WORN_SLOT_COUNT)
	{
		const int row_y = Layout::LIST_Y + index * Layout::ROW_H;
		std::string line = std::string(slot_label(WORN_SLOTS[index])) + ": ";
		bool filled = false;

		for (const InventoryScreenEquipment &worn : model_.equipment)
		{
			if (worn.slot == WORN_SLOTS[index])
			{
				line += ItemNames::name_for(worn.item_id);
				filled = true;
			}
		}
		if (!filled)
			line += "-";
		c.fill_rect(Layout::WORN_X, row_y, 244, Layout::ROW_H - 2, ROW_PLAIN);
		c.draw_text(Layout::WORN_X + 6, row_y + 2,
			fit_text(line, 232).c_str(), 2, filled
				? MenuCanvas::Colors::TEXT : MenuCanvas::Colors::TEXT_DIM);
		++index;
	}
	c.draw_text(Layout::WORN_X, Layout::LIST_Y + WORN_SLOT_COUNT
		* Layout::ROW_H + 8, "Click a worn item", 2,
		MenuCanvas::Colors::TEXT_DIM);
	c.draw_text(Layout::WORN_X, Layout::LIST_Y + WORN_SLOT_COUNT
		* Layout::ROW_H + 30, "to take it off.", 2,
		MenuCanvas::Colors::TEXT_DIM);
}

void InventoryScene::render_pack(MenuCanvas &c) const
{
	const int first = pack_page_ * Layout::PACK_ROWS;
	char text[32];
	int row = 0;

	std::snprintf(text, sizeof(text), "CARRIED  %d/%d", model_.weight,
		model_.weight_limit);
	c.draw_text(Layout::PACK_X, Layout::LIST_Y - 30, text, 2,
		MenuCanvas::Colors::TITLE);
	if (model_.items.empty())
		c.draw_text(Layout::PACK_X + 6, Layout::LIST_Y + 2, "Nothing yet.", 2,
			MenuCanvas::Colors::TEXT_DIM);
	while (row < Layout::PACK_ROWS
		&& first + row < static_cast<int>(model_.items.size()))
	{
		const InventoryScreenItem &item = model_.items[static_cast<size_t>(first + row)];
		const int row_y = Layout::LIST_Y + row * Layout::ROW_H;
		const bool selected = item.block_id != 0U
			&& item.block_id == model_.selected_block_id;
		char quantity[16];

		c.fill_rect(Layout::PACK_X, row_y, Layout::PACK_W, Layout::ROW_H - 2,
			selected ? 0x2E6B3AU : ROW_PLAIN);
		c.draw_text(Layout::PACK_X + 6, row_y + 2, fit_text(
				ItemNames::name_for(item.item_id), Layout::PACK_W - 80).c_str(),
			2, MenuCanvas::Colors::TEXT);
		std::snprintf(quantity, sizeof(quantity), "x%d", item.quantity);
		c.draw_text(Layout::PACK_X + Layout::PACK_W - 64, row_y + 2, quantity,
			2, MenuCanvas::Colors::TEXT_DIM);
		++row;
	}
	std::snprintf(text, sizeof(text), "%d/%d", pack_page_ + 1,
		pack_page_count());
	c.fill_rect(Layout::PACK_X, pack_footer_y(), PAGE_BUTTON_W, PAGE_BUTTON_H,
		pack_page_ > 0 ? ROW_HOVER : ROW_PLAIN);
	c.draw_text(Layout::PACK_X + 10, pack_footer_y(), "<", 2,
		MenuCanvas::Colors::TEXT);
	c.fill_rect(Layout::PACK_X + Layout::PACK_W - PAGE_BUTTON_W,
		pack_footer_y(), PAGE_BUTTON_W, PAGE_BUTTON_H,
		pack_page_ + 1 < pack_page_count() ? ROW_HOVER : ROW_PLAIN);
	c.draw_text(Layout::PACK_X + Layout::PACK_W - PAGE_BUTTON_W + 10,
		pack_footer_y(), ">", 2, MenuCanvas::Colors::TEXT);
	c.draw_text_centered(Layout::PACK_X + Layout::PACK_W / 2,
		pack_footer_y(), text, 2, MenuCanvas::Colors::TEXT_DIM);
	c.draw_text(Layout::PACK_X, pack_footer_y() + 34,
		"Click: wear or hold it, or pick", 2, MenuCanvas::Colors::TEXT_DIM);
	c.draw_text(Layout::PACK_X, pack_footer_y() + 58,
		"the block to place (green).", 2, MenuCanvas::Colors::TEXT_DIM);
}

void InventoryScene::render_recipes(MenuCanvas &c) const
{
	const int first = recipe_page_ * Layout::RECIPE_ROWS;
	char text[48];
	int row = 0;

	c.draw_text(Layout::RECIPE_X, Layout::LIST_Y - 30,
		model_.workbench_nearby ? "CRAFTING  (workbench)" : "CRAFTING  (hands)",
		2, MenuCanvas::Colors::TITLE);
	while (row < Layout::RECIPE_ROWS
		&& first + row < static_cast<int>(recipe_order_.size()))
	{
		const InventoryScreenRecipe &recipe =
			model_.recipes[recipe_order_[static_cast<size_t>(first + row)]];
		const int row_y = Layout::LIST_Y + row * Layout::ROW_H;
		const bool selected = recipe.recipe_id == selected_recipe_id_
			&& recipe.station_id == selected_recipe_station_;
		std::string line = ItemNames::name_for(recipe.output_item_id);

		if (recipe.output_quantity > 1)
		{
			std::snprintf(text, sizeof(text), " x%d", recipe.output_quantity);
			line += text;
		}
		c.fill_rect(Layout::RECIPE_X, row_y, Layout::RECIPE_W,
			Layout::ROW_H - 2, selected ? ROW_HOVER : ROW_PLAIN);
		c.draw_text(Layout::RECIPE_X + 6, row_y + 2,
			fit_text(line, Layout::RECIPE_W - 20).c_str(), 2,
			recipe.craftable ? TEXT_GOOD : MenuCanvas::Colors::TEXT_DIM);
		++row;
	}
	if (recipe_order_.empty())
		c.draw_text(Layout::RECIPE_X + 6, Layout::LIST_Y + 2,
			"No recipes known.", 2, MenuCanvas::Colors::TEXT_DIM);
	std::snprintf(text, sizeof(text), "%d/%d", recipe_page_ + 1,
		recipe_page_count());
	c.fill_rect(Layout::RECIPE_X, recipe_footer_y(), PAGE_BUTTON_W,
		PAGE_BUTTON_H, recipe_page_ > 0 ? ROW_HOVER : ROW_PLAIN);
	c.draw_text(Layout::RECIPE_X + 10, recipe_footer_y(), "<", 2,
		MenuCanvas::Colors::TEXT);
	c.fill_rect(Layout::RECIPE_X + Layout::RECIPE_W - PAGE_BUTTON_W,
		recipe_footer_y(), PAGE_BUTTON_W, PAGE_BUTTON_H,
		recipe_page_ + 1 < recipe_page_count() ? ROW_HOVER : ROW_PLAIN);
	c.draw_text(Layout::RECIPE_X + Layout::RECIPE_W - PAGE_BUTTON_W + 10,
		recipe_footer_y(), ">", 2, MenuCanvas::Colors::TEXT);
	c.draw_text_centered(Layout::RECIPE_X + Layout::RECIPE_W / 2,
		recipe_footer_y(), text, 2, MenuCanvas::Colors::TEXT_DIM);
	render_detail(c);
}

void InventoryScene::render_detail(MenuCanvas &c) const
{
	const InventoryScreenRecipe *recipe = selected_recipe();
	int line_y = detail_y() + 6;
	char text[64];

	c.fill_rect(Layout::RECIPE_X, detail_y(), Layout::RECIPE_W,
		craft_button_y() - detail_y() - 6, 0x10101EU);
	if (recipe == nullptr)
	{
		c.draw_text(Layout::RECIPE_X + 8, line_y, "Pick a recipe to see", 2,
			MenuCanvas::Colors::TEXT_DIM);
		c.draw_text(Layout::RECIPE_X + 8, line_y + 24, "what it needs.", 2,
			MenuCanvas::Colors::TEXT_DIM);
		return ;
	}
	for (const InventoryScreenIngredient &ingredient : recipe->ingredients)
	{
		const bool enough = ingredient.available >= ingredient.required;

		std::snprintf(text, sizeof(text), "%d/%d ", std::min(
				ingredient.available, ingredient.required),
			ingredient.required);
		c.draw_text(Layout::RECIPE_X + 8, line_y, text, 2,
			enough ? TEXT_GOOD : TEXT_BAD);
		c.draw_text(Layout::RECIPE_X + 68, line_y, fit_text(ingredient.name,
				Layout::RECIPE_W - 80).c_str(), 2, MenuCanvas::Colors::TEXT);
		line_y += 22;
	}
	c.fill_rect(Layout::RECIPE_X, craft_button_y(), CRAFT_BUTTON_W,
		CRAFT_BUTTON_H, recipe->craftable ? MenuCanvas::Colors::GREEN
			: ROW_PLAIN);
	c.draw_text_centered(Layout::RECIPE_X + CRAFT_BUTTON_W / 2,
		craft_button_y() + 3, "CRAFT", 2, MenuCanvas::Colors::TEXT);
}

void InventoryScene::render(MenuCanvas &c) const
{
	c.fill_rect(Layout::X - 3, Layout::Y - 3, Layout::W + 6, Layout::H + 6,
		MenuCanvas::Colors::ACCENT);
	c.fill_rect(Layout::X, Layout::Y, Layout::W, Layout::H,
		MenuCanvas::Colors::PANEL);
	c.draw_text_centered(MenuCanvas::W / 2, Layout::Y + 8,
		"INVENTORY AND CRAFTING", 3, MenuCanvas::Colors::TITLE);
	c.fill_rect(Layout::X + 10, Layout::Y + 40, Layout::W - 20, 1,
		MenuCanvas::Colors::TEXT_DIM);
	render_worn(c);
	render_pack(c);
	render_recipes(c);
	c.draw_text(Layout::X + 16, MenuCanvas::H - 16 - 44 + 3,
		message_.c_str(), 2, MenuCanvas::Colors::TEXT);
	c.fill_rect(Layout::X + Layout::W - CLOSE_BUTTON_W - 16,
		MenuCanvas::H - 16 - 44, CLOSE_BUTTON_W, CLOSE_BUTTON_H,
		MenuCanvas::Colors::BTN_N);
	c.draw_border(Layout::X + Layout::W - CLOSE_BUTTON_W - 16,
		MenuCanvas::H - 16 - 44, CLOSE_BUTTON_W, CLOSE_BUTTON_H,
		MenuCanvas::Colors::TEXT_DIM);
	c.draw_text_centered(Layout::X + Layout::W - CLOSE_BUTTON_W / 2 - 16,
		MenuCanvas::H - 16 - 44 + 3, "CLOSE (E)", 2,
		MenuCanvas::Colors::TEXT);
}
