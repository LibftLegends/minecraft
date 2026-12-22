#ifndef AUDIO_SYSTEM_HPP
# define AUDIO_SYSTEM_HPP

# include "AudioMixer.hpp"
# include "Music.hpp"
# include "SoundBuffer.hpp"
# include "SpatialAudio.hpp"
# include <cstdint>
# include <memory>
# include <mutex>

class ft_sound_device;

/*
 * The game's sound output: owns the mixer, mixes positional effects with the
 * listener's position in mind, and streams the result to the platform audio
 * device through Libft's streaming sound device. Works without a device
 * (tests, headless runs) by letting the caller pull audio with render().
 * Safe to call from the game thread while the device thread renders.
 */
class AudioSystem
{
  public:
	AudioSystem();
	AudioSystem(const AudioSystem &other);
	~AudioSystem();
	AudioSystem &operator=(const AudioSystem &other);

	/* With open_device, opens the default output and starts streaming. A
	 * failed device leaves the system usable but silent and returns the
	 * error; the game keeps running. */
	int32_t initialize(bool open_device);
	void shutdown();
	bool device_running() const;

	void set_listener(const ListenerState &listener);
	ListenerState listener() const;
	void set_master_volume(float volume);
	float master_volume() const;

	/* A sound at a place in the world: attenuated by distance and panned
	 * from the listener's point of view. Returns the voice id, or 0 when the
	 * sound is too far to hear or could not start. */
	uint32_t play_at(const std::shared_ptr<const SoundBuffer> &sound, double x,
		double y, double z, float volume, float pitch, float occlusion = 0.0f);
	/* A sound that belongs to the listener (footsteps, UI): no distance. */
	uint32_t play_local(const std::shared_ptr<const SoundBuffer> &sound,
		float volume, float pitch);
	/* Loops a sound and returns its voice, for the caller to steer. */
	uint32_t play_loop(const std::shared_ptr<const SoundBuffer> &sound, float volume);
	bool set_voice(uint32_t id, float gain, float pan, float ramp_seconds);
	void stop_voice(uint32_t id, float fade_seconds);

	/* Ambient music: tell it the biome the player is in; it crossfades to the
	 * music of the new biome once the player has really crossed over. */
	void update_music(double delta_seconds, uint32_t biome);
	void stop_music();
	uint32_t music_biome() const;
	bool music_playing() const;
	bool music_crossfading() const;
	/* Mixes `frames` stereo frames of 16-bit audio, as the device would. */
	void render(int16_t *stereo, int32_t frames);
	std::size_t active_voices() const;

  private:
	mutable std::mutex _mutex;
	AudioMixer _mixer;
	MusicEngine _music;
	float _master_volume;
	ListenerState _listener;
	ft_sound_device *_device;
	bool _device_running;
	std::vector<float> _scratch;

	static void stream_callback(void *user_data, uint8_t *stream, int32_t length);
};

#endif
