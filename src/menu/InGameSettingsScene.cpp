#include "../../src/menu/InGameSettingsScene.hpp"
#include "../../src/menu/MenuWidgets.hpp"

InGameSettingsScene::InGameSettingsScene() : MenuScene(), options_(false),
	panel_(), input_()
{
	input_.mouse_x = -1;
	input_.mouse_y = -1;
}

InGameSettingsScene::InGameSettingsScene(const InGameSettingsScene &other)
	: InGameSettingsScene()
{
	(void)other;
}

InGameSettingsScene::~InGameSettingsScene()
{
}

InGameSettingsScene &InGameSettingsScene::operator=(
	const InGameSettingsScene &other)
{
	(void)other;
	return (*this);
}

void InGameSettingsScene::on_enter()
{
	options_ = false;
	panel_.reset();
}

bool InGameSettingsScene::showing_options() const
{
	return (options_);
}

void InGameSettingsScene::button_rect(int index, int *x, int *y, int *w)
{
	using namespace MenuWidgets;
	/* Minecraft: a 204-wide column from a quarter of the height plus 8,
	 * one button every 24 GUI pixels. */
	*w = 204 * GUI;
	*x = (MenuCanvas::W - *w) / 2;
	*y = MenuCanvas::H / 4 + 8 * GUI + index * 24 * GUI;
}

void InGameSettingsScene::update(const MenuCanvas::MenuInput &in,
	MenuController &ctl)
{
	input_ = in;
	if (options_)
	{
		if (panel_.update(in, ctl.canvas()))
			options_ = false;
		return ;
	}
	if (in.key_escape)
	{
		ctl.request_dismiss_in_game();
		return ;
	}
	for (int index = 0; index < BUTTON_COUNT; ++index)
	{
		int x = 0;
		int y = 0;
		int w = 0;
		button_rect(index, &x, &y, &w);
		if (!MenuWidgets::button_clicked(ctl.canvas(), in, x, y, w))
			continue ;
		if (index == BACK_TO_GAME)
			ctl.request_dismiss_in_game();
		else if (index == OPTIONS)
		{
			options_ = true;
			panel_.reset();
		}
		else
			ctl.request_main_menu_from_game();
		return ;
	}
}

void InGameSettingsScene::render(MenuCanvas &c) const
{
	static const char *labels[BUTTON_COUNT] = {"Back to Game", "Options...",
		"Save and Quit to Title"};

	if (options_)
	{
		panel_.render(c, true);
		return ;
	}
	MenuWidgets::text_centered(c, MenuCanvas::W / 2, 40 * MenuWidgets::GUI,
		"Game Menu", 0xFFFFFFU);
	for (int index = 0; index < BUTTON_COUNT; ++index)
	{
		int x = 0;
		int y = 0;
		int w = 0;
		button_rect(index, &x, &y, &w);
		MenuWidgets::button(c, input_, x, y, w, labels[index]);
	}
}
