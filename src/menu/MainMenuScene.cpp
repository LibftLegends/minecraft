#include "../../src/menu/MainMenuScene.hpp"
#include "../../src/menu/MenuWidgets.hpp"

MainMenuScene::MainMenuScene() : MenuScene(), selected_(-1), input_()
{
	input_.mouse_x = -1;
	input_.mouse_y = -1;
}

MainMenuScene::MainMenuScene(const MainMenuScene &other) : MainMenuScene()
{
	selected_ = other.selected_;
}

MainMenuScene::~MainMenuScene()
{
}

MainMenuScene &MainMenuScene::operator=(const MainMenuScene &other)
{
	selected_ = other.selected_;
	return (*this);
}

void MainMenuScene::button_rect(int index, int *x, int *y, int *w)
{
	using namespace MenuWidgets;
	/* Minecraft places the first button a quarter down plus 48 GUI pixels,
	 * then one every 24; the last row sits 12 lower. */
	const int top = MenuCanvas::H / 4 + 48 * GUI;
	const int left = (MenuCanvas::W - BUTTON_W) / 2;

	*w = BUTTON_W;
	*x = left;
	if (index <= CREDITS)
		*y = top + index * 24 * GUI;
	else
	{
		*y = top + 72 * GUI + 12 * GUI;
		*w = HALF_W;
		*x = index == OPTIONS ? left : left + BUTTON_W - HALF_W;
	}
}

bool MainMenuScene::button_enabled(int index)
{
	/* Joining a server is not available from the menu yet. */
	return (index != MULTIPLAYER);
}

const char *MainMenuScene::label(int index)
{
	static const char *labels[BUTTON_COUNT] = {"Singleplayer", "Multiplayer",
		"Credits", "Options...", "Quit Game"};
	return (index >= 0 && index < BUTTON_COUNT ? labels[index] : "");
}

void MainMenuScene::activate(int index, MenuController &ctl)
{
	if (index == SINGLEPLAYER)
		ctl.request_start("");
	else if (index == CREDITS)
		ctl.request_credits();
	else if (index == OPTIONS)
		ctl.request_settings();
	else if (index == QUIT)
		ctl.request_exit();
}

void MainMenuScene::update(const MenuCanvas::MenuInput &in, MenuController &ctl)
{
	input_ = in;
	if (in.key_up || in.key_down)
	{
		const int step = in.key_up ? BUTTON_COUNT - 1 : 1;
		if (selected_ < 0)
			selected_ = 0;
		else
			selected_ = (selected_ + step) % BUTTON_COUNT;
		if (!button_enabled(selected_))
			selected_ = (selected_ + step) % BUTTON_COUNT;
	}
	for (int index = 0; index < BUTTON_COUNT; ++index)
	{
		int x = 0;
		int y = 0;
		int w = 0;
		button_rect(index, &x, &y, &w);
		if (ctl.canvas().is_hovered(x, y, w, MenuWidgets::BUTTON_H, in)
			&& (in.mouse_x != -1))
			selected_ = -1;
		if (button_enabled(index)
			&& MenuWidgets::button_clicked(ctl.canvas(), in, x, y, w))
		{
			activate(index, ctl);
			return ;
		}
	}
	if (in.key_enter && selected_ >= 0)
		activate(selected_, ctl);
}

void MainMenuScene::render(MenuCanvas &c) const
{
	MenuWidgets::background(c);
	MenuWidgets::title(c, MenuCanvas::W / 2, 30 * MenuWidgets::GUI,
		"FT_MINECRAFT", 3, 0xFFFFFFU);
	for (int index = 0; index < BUTTON_COUNT; ++index)
	{
		int x = 0;
		int y = 0;
		int w = 0;
		button_rect(index, &x, &y, &w);
		MenuWidgets::button(c, input_, x, y, w, label(index),
			button_enabled(index), index == selected_);
	}
	MenuWidgets::text(c, 2 * MenuWidgets::GUI,
		MenuCanvas::H - 12 * MenuWidgets::GUI, "ft_minecraft 2.2", 0xFFFFFFU);
}
