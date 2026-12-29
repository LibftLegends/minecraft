#ifndef SETTINGS_HPP
# define SETTINGS_HPP

# include "../ft_vox.hpp"

class Settings
{
  public:
	static Settings &instance();

	bool fps_overlay() const;
	int render_distance() const;
	ft_dumb_keyboard_layout keyboard_layout() const;
	/* false: the subject's speeds (walk 1, sprint 2, fly x20), the default;
	 * true: Minecraft's ground speeds. */
	bool minecraft_speeds() const;

	void set_fps_overlay(bool v);
	void set_render_distance(int v);
	void set_keyboard_layout(ft_dumb_keyboard_layout v);
	void set_minecraft_speeds(bool v);

	using ChangeCallback = std::function<void()>;
	void add_observer(ChangeCallback cb);

  private:
	Settings();
	Settings(const Settings &other);
	~Settings();
	Settings &operator=(const Settings &other);

	void notify();

	bool fps_overlay_;
	int render_distance_;
	ft_dumb_keyboard_layout layout_;
	bool minecraft_speeds_;
	std::vector<ChangeCallback> observers_;
};

#endif
