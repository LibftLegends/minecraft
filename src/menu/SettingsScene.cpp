#include "../../src/menu/SettingsScene.hpp"

SettingsScene::SettingsScene() : MenuScene(), panel_()
{
}

SettingsScene::SettingsScene(const SettingsScene &other) : MenuScene(),
	panel_()
{
	(void)other;
}

SettingsScene::~SettingsScene()
{
}

SettingsScene &SettingsScene::operator=(const SettingsScene &other)
{
	(void)other;
	return (*this);
}

void SettingsScene::update(const MenuCanvas::MenuInput &in, MenuController &ctl)
{
	if (panel_.update(in, ctl.canvas()))
		ctl.request_back();
}

void SettingsScene::render(MenuCanvas &c) const
{
	panel_.render(c, false);
}
