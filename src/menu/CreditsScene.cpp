#include "../../src/menu/CreditsScene.hpp"
#include "../../src/menu/MenuWidgets.hpp"

CreditsScene::CreditsScene() : MenuScene(), input_()
{
	input_.mouse_x = -1;
	input_.mouse_y = -1;
}
CreditsScene::CreditsScene(const CreditsScene &other) : MenuScene(), input_()
{
	(void)other;
}
CreditsScene::~CreditsScene()
{
}
CreditsScene &CreditsScene::operator=(const CreditsScene &other)
{
	(void)other;
	return (*this);
}

void CreditsScene::update(const MenuCanvas::MenuInput &in, MenuController &ctl)
{
	const int x = (MenuCanvas::W - MenuWidgets::BUTTON_W) / 2;
	const int y = MenuCanvas::H / 6 + 168 * MenuWidgets::GUI;

	input_ = in;
	if (in.key_escape || MenuWidgets::button_clicked(ctl.canvas(), in, x, y,
			MenuWidgets::BUTTON_W))
		ctl.request_back();
}

void CreditsScene::render(MenuCanvas &c) const
{
	const int cx = MenuCanvas::W / 2;
	const int gui = MenuWidgets::GUI;

	MenuWidgets::background(c);
	MenuWidgets::text_centered(c, cx, 15 * gui, "Credits", 0xFFFFFFU);
	MenuWidgets::text_centered(c, cx, 50 * gui, "ft_minecraft", 0xFFFF55U);
	MenuWidgets::text_centered(c, cx, 70 * gui, "Made by", 0xA0A0A0U);
	MenuWidgets::text_centered(c, cx, 84 * gui, "rperez-t", 0xFFFFFFU);
	MenuWidgets::text_centered(c, cx, 98 * gui, "and", 0xA0A0A0U);
	MenuWidgets::text_centered(c, cx, 112 * gui, "bvangene", 0xFFFFFFU);
	MenuWidgets::text_centered(c, cx, 136 * gui,
		"Inspired by Minecraft. Not affiliated with Mojang.",
		0xA0A0A0U);
	MenuWidgets::button(c, input_, (MenuCanvas::W - MenuWidgets::BUTTON_W) / 2,
		MenuCanvas::H / 6 + 168 * gui, MenuWidgets::BUTTON_W, "Done");
}
