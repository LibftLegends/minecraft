#ifndef INGAMESETTINGSSCENE_HPP
# define INGAMESETTINGSSCENE_HPP

# include "../../src/menu/MenuController.hpp"
# include "../../src/menu/MenuScene.hpp"
# include "../../src/menu/OptionsPanel.hpp"

/*
 * Minecraft's Game Menu, opened with Esc in a world: Back to Game,
 * Options... and Save and Quit to Title over the dimmed world. Options...
 * opens the same Options screen as the title screen; Done or Esc comes
 * back here, and Esc here returns to the game.
 */
class InGameSettingsScene : public MenuScene
{
  public:
	enum Button
	{
		BACK_TO_GAME,
		OPTIONS,
		SAVE_AND_QUIT,
		BUTTON_COUNT
	};

	InGameSettingsScene();
	InGameSettingsScene(const InGameSettingsScene &other);
	~InGameSettingsScene() override;
	InGameSettingsScene &operator=(const InGameSettingsScene &other);

	void on_enter() override;
	void update(const MenuCanvas::MenuInput &in, MenuController &ctl) override;
	void render(MenuCanvas &c) const override;
	static void button_rect(int index, int *x, int *y, int *w);
	bool showing_options() const;

  private:
	bool options_;
	OptionsPanel panel_;
	MenuCanvas::MenuInput input_;
};

#endif
