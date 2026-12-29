#include "../../src/settings/Settings.hpp"
#include "../../src/coordinates/WorldCoordinates.hpp"
#include "../../src/camera/Camera.hpp"

Settings::Settings(const Settings &other)
{
	(void)other;
}
Settings::~Settings()
{
}
Settings &Settings::operator=(const Settings &other)
{
	(void)other;
	return (*this);
}

bool Settings::fps_overlay() const
{
	return (fps_overlay_);
}
int Settings::render_distance() const
{
	return (render_distance_);
}
ft_dumb_keyboard_layout Settings::keyboard_layout() const
{
	return (layout_);
}

Settings &Settings::instance()
{
	static Settings	s;

	return (s);
}

Settings::Settings() : fps_overlay_(true), render_distance_(WorldCoordinates::REQUIRED_VISIBLE_DISTANCE),
	layout_(FT_DUMB_KEYBOARD_LAYOUT_QWERTY), minecraft_speeds_(false)
{
	Camera::set_speed_mode(Camera::SpeedMode::SUBJECT);
}

bool Settings::minecraft_speeds() const
{
	return (minecraft_speeds_);
}

void Settings::set_minecraft_speeds(bool v)
{
	if (minecraft_speeds_ == v)
		return ;
	minecraft_speeds_ = v;
	Camera::set_speed_mode(v ? Camera::SpeedMode::MINECRAFT
		: Camera::SpeedMode::SUBJECT);
	notify();
}

void Settings::set_fps_overlay(bool v)
{
	if (fps_overlay_ == v)
		return ;
	fps_overlay_ = v;
	notify();
}

void Settings::set_render_distance(int v)
{
	int	clamped;

	clamped = std::max(WorldCoordinates::MIN_RENDER_DISTANCE,
			std::min(WorldCoordinates::MAX_RENDER_DISTANCE, v));
	if (render_distance_ == clamped)
		return ;
	render_distance_ = clamped;
	notify();
}

void Settings::set_keyboard_layout(ft_dumb_keyboard_layout v)
{
	if (layout_ == v)
		return ;
	layout_ = v;
	ft_dumb_controls_set_keyboard_layout(v);
	notify();
}

void Settings::add_observer(ChangeCallback cb)
{
	observers_.push_back(cb);
}

void Settings::notify()
{
	for (auto &cb : observers_)
		cb();
}
