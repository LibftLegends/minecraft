#ifndef MAINMENUSCENE_HPP
# define MAINMENUSCENE_HPP

# include "../../src/menu/MenuController.hpp"
# include "../../src/menu/MenuScene.hpp"

/* Minecraft's title screen: Singleplayer, Multiplayer, a third full-width
 * button (Credits here), then Options... and Quit Game side by side. Arrow
 * keys and Enter work as well as the mouse. */
class MainMenuScene : public MenuScene
{
  public:
	enum Button
	{
		SINGLEPLAYER,
		MULTIPLAYER,
		CREDITS,
		OPTIONS,
		QUIT,
		BUTTON_COUNT
	};

	MainMenuScene();
	MainMenuScene(const MainMenuScene &other);
	~MainMenuScene() override;
	MainMenuScene &operator=(const MainMenuScene &other);

	void update(const MenuCanvas::MenuInput &in, MenuController &ctl) override;
	void render(MenuCanvas &c) const override;

	/* Where each button is, in canvas pixels. */
	static void button_rect(int index, int *x, int *y, int *w);
	static bool button_enabled(int index);

  private:
	int						selected_;
	MenuCanvas::MenuInput	input_;

	static const char *label(int index);
	static void activate(int index, MenuController &ctl);
};

#endif
