#include "../../src/menu/TradeScene.hpp"
#include "../../src/inventory/ItemNames.hpp"
#include "../../src/inventory/VillagerTrades.hpp"
#include "../../src/menu/MenuController.hpp"
#include <cstdio>

const int TradeScene::Layout::X = 130;
const int TradeScene::Layout::Y = 50;
const int TradeScene::Layout::W = MenuCanvas::W - 260;
const int TradeScene::Layout::H = MenuCanvas::H - 100;
const int TradeScene::Layout::ROW_X = 150;
const int TradeScene::Layout::ROW_Y = 130;
const int TradeScene::Layout::ROW_W = MenuCanvas::W - 300;
const int TradeScene::Layout::ROW_H = 56;
const int TradeScene::Layout::ROW_GAP = 10;

namespace
{
	static const uint32_t ROW_PLAIN = 0x1C2E50U;
	static const uint32_t ROW_BAD = 0x2B2233U;
	static const uint32_t TEXT_GOOD = 0x7CE08AU;
	static const int CLOSE_W = 120;
	static const int CLOSE_H = 32;

	static int close_y()
	{
		return (TradeScene::Layout::Y + TradeScene::Layout::H - 16 - CLOSE_H);
	}

	static std::string stack_text(int32_t item_id, int32_t quantity)
	{
		char count[24];

		std::snprintf(count, sizeof(count), "%d x ", quantity);
		return (std::string(count) + ItemNames::name_for(item_id));
	}
}

TradeScene::TradeScene() : MenuScene(), model_(), message_(), request_(),
	request_ready_(false), close_(false)
{
	model_.villager_id = 0U;
	model_.trade = 0U;
	model_.emeralds = 0;
	request_.kind = TradeScreenRequest::NONE;
	request_.offer_index = 0;
}

TradeScene::TradeScene(const TradeScene &other) : MenuScene(),
	model_(other.model_), message_(other.message_), request_(other.request_),
	request_ready_(other.request_ready_), close_(other.close_)
{
}

TradeScene::~TradeScene()
{
}

TradeScene &TradeScene::operator=(const TradeScene &other)
{
	if (this != &other)
	{
		model_ = other.model_;
		message_ = other.message_;
		request_ = other.request_;
		request_ready_ = other.request_ready_;
		close_ = other.close_;
	}
	return (*this);
}

void TradeScene::on_enter()
{
	request_ready_ = false;
	close_ = false;
	message_.clear();
}

void TradeScene::set_model(const TradeScreenModel &model)
{
	model_ = model;
}

void TradeScene::set_message(const std::string &message)
{
	message_ = message;
}

const TradeScreenModel &TradeScene::model() const
{
	return (model_);
}

bool TradeScene::take_request(TradeScreenRequest &request_out)
{
	if (!request_ready_)
		return (false);
	request_out = request_;
	request_ready_ = false;
	return (true);
}

bool TradeScene::wants_close() const
{
	return (close_);
}

void TradeScene::request_close()
{
	close_ = true;
}

void TradeScene::clear_close()
{
	close_ = false;
}

void TradeScene::update(const MenuCanvas::MenuInput &in, MenuController &ctl)
{
	size_t index = 0U;

	if (in.key_escape || in.key_inventory
		|| ctl.canvas().was_clicked(Layout::X + Layout::W - CLOSE_W - 16,
			close_y(), CLOSE_W, CLOSE_H, in))
	{
		close_ = true;
		return ;
	}
	while (index < model_.offers.size())
	{
		const int row_y = Layout::ROW_Y + static_cast<int>(index)
			* (Layout::ROW_H + Layout::ROW_GAP);

		if (ctl.canvas().was_clicked(Layout::ROW_X, row_y, Layout::ROW_W,
				Layout::ROW_H, in))
		{
			if (model_.offers[index].affordable)
			{
				request_.kind = TradeScreenRequest::BUY;
				request_.offer_index = static_cast<int32_t>(index);
				request_ready_ = true;
			}
			else
				message_ = "You do not have enough for that.";
		}
		++index;
	}
}

void TradeScene::render(MenuCanvas &c) const
{
	char text[64];
	size_t index = 0U;

	c.fill_rect(Layout::X - 3, Layout::Y - 3, Layout::W + 6, Layout::H + 6,
		MenuCanvas::Colors::ACCENT);
	c.fill_rect(Layout::X, Layout::Y, Layout::W, Layout::H,
		MenuCanvas::Colors::PANEL);
	std::snprintf(text, sizeof(text), "%s", VillagerTrades::trade_name(
		model_.trade));
	c.draw_text_centered(MenuCanvas::W / 2, Layout::Y + 8, text, 3,
		MenuCanvas::Colors::TITLE);
	c.fill_rect(Layout::X + 10, Layout::Y + 40, Layout::W - 20, 1,
		MenuCanvas::Colors::TEXT_DIM);
	std::snprintf(text, sizeof(text), "You have %d emeralds", model_.emeralds);
	c.draw_text(Layout::ROW_X, Layout::Y + 56, text, 2,
		MenuCanvas::Colors::TEXT);
	c.draw_text(Layout::ROW_X, Layout::Y + 82, "Click an offer to accept it.", 2,
		MenuCanvas::Colors::TEXT_DIM);
	while (index < model_.offers.size())
	{
		const TradeScreenOffer &offer = model_.offers[index];
		const int row_y = Layout::ROW_Y + static_cast<int>(index)
			* (Layout::ROW_H + Layout::ROW_GAP);
		const uint32_t colour = offer.affordable ? TEXT_GOOD
			: MenuCanvas::Colors::TEXT_DIM;

		c.fill_rect(Layout::ROW_X, row_y, Layout::ROW_W, Layout::ROW_H,
			offer.affordable ? ROW_PLAIN : ROW_BAD);
		c.draw_text(Layout::ROW_X + 14, row_y + 6, stack_text(offer.give_item,
				offer.give_quantity).c_str(), 2, colour);
		std::snprintf(text, sizeof(text), "you have %d", offer.have);
		c.draw_text(Layout::ROW_X + 14, row_y + 30, text, 2,
			MenuCanvas::Colors::TEXT_DIM);
		c.draw_text(Layout::ROW_X + Layout::ROW_W / 2 - 14, row_y + 14, "->", 2,
			colour);
		c.draw_text(Layout::ROW_X + Layout::ROW_W / 2 + 40, row_y + 14,
			stack_text(offer.get_item, offer.get_quantity).c_str(), 2, colour);
		++index;
	}
	c.draw_text(Layout::ROW_X, close_y() + 3, message_.c_str(), 2,
		MenuCanvas::Colors::TEXT);
	c.fill_rect(Layout::X + Layout::W - CLOSE_W - 16, close_y(), CLOSE_W,
		CLOSE_H, MenuCanvas::Colors::BTN_N);
	c.draw_border(Layout::X + Layout::W - CLOSE_W - 16, close_y(), CLOSE_W,
		CLOSE_H, MenuCanvas::Colors::TEXT_DIM);
	c.draw_text_centered(Layout::X + Layout::W - CLOSE_W / 2 - 16,
		close_y() + 3, "CLOSE", 2, MenuCanvas::Colors::TEXT);
}
