#ifndef TRADESCENE_HPP
# define TRADESCENE_HPP

# include "../../src/inventory/TradeScreenModel.hpp"
# include "../../src/menu/MenuScene.hpp"
# include <string>

/* The trade screen: what a villager buys and sells. Like the inventory screen
 * it only shows a copy of the state (set_model) and records what the player
 * clicked (take_request); the game does the trade and sends a fresh copy. */
class TradeScene : public MenuScene
{
  public:
	struct					Layout
	{
		static const int	X;
		static const int	Y;
		static const int	W;
		static const int	H;
		static const int	ROW_X;
		static const int	ROW_Y;
		static const int	ROW_W;
		static const int	ROW_H;
		static const int	ROW_GAP;
	};

	TradeScene();
	TradeScene(const TradeScene &other);
	~TradeScene() override;
	TradeScene &operator=(const TradeScene &other);

	void on_enter() override;
	void update(const MenuCanvas::MenuInput &in, MenuController &ctl) override;
	void render(MenuCanvas &c) const override;

	void set_model(const TradeScreenModel &model);
	void set_message(const std::string &message);
	bool take_request(TradeScreenRequest &request_out);
	bool wants_close() const;
	void request_close();
	void clear_close();
	const TradeScreenModel &model() const;

  private:
	TradeScreenModel model_;
	std::string message_;
	TradeScreenRequest request_;
	bool request_ready_;
	bool close_;
};

#endif
