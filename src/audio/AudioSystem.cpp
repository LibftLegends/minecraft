#include "AudioSystem.hpp"
#include "../../Libft/Modules/DUMB/sound_device.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

AudioSystem::AudioSystem() : _master_volume(1.0f), _device(nullptr),
	_device_running(false)
{
	_listener.x = 0.0;
	_listener.y = 0.0;
	_listener.z = 0.0;
	_listener.yaw = 0.0;
}

AudioSystem::AudioSystem(const AudioSystem &other) : _master_volume(1.0f),
	_device(nullptr), _device_running(false)
{
	(void)other;
	_listener.x = 0.0;
	_listener.y = 0.0;
	_listener.z = 0.0;
	_listener.yaw = 0.0;
}

AudioSystem::~AudioSystem()
{
	shutdown();
}

AudioSystem &AudioSystem::operator=(const AudioSystem &other)
{
	(void)other;
	return (*this);
}

void AudioSystem::stream_callback(void *user_data, uint8_t *stream, int32_t length)
{
	AudioSystem *system = static_cast<AudioSystem *>(user_data);

	if (system == nullptr || stream == nullptr || length <= 0)
		return ;
	system->render(reinterpret_cast<int16_t *>(stream),
		length / static_cast<int32_t>(2 * sizeof(int16_t)));
}

int32_t AudioSystem::initialize(bool open_device)
{
	ft_sound_spec spec;
	int32_t result;

	if (!open_device || _device != nullptr)
		return (FT_ERR_SUCCESS);
	_device = ft_create_sound_device();
	if (_device == nullptr)
		return (FT_ERR_NO_MEMORY);
	spec.freq = AudioMixer::SAMPLE_RATE;
	spec.channels = 2;
	spec.samples = 1024;
	spec.callback = &AudioSystem::stream_callback;
	spec.userdata = this;
	result = _device->open(&spec);
	if (result == FT_ERR_SUCCESS)
		result = _device->start_stream();
	if (result != FT_ERR_SUCCESS)
	{
		std::fprintf(stderr, "Audio: no sound output (%d); continuing silently\n",
			result);
		_device->close();
		delete _device;
		_device = nullptr;
		return (result);
	}
	_device_running = true;
	return (FT_ERR_SUCCESS);
}

void AudioSystem::shutdown()
{
	if (_device == nullptr)
		return ;
	/* stop() waits for the audio thread, so no callback runs after it. */
	_device->stop();
	_device->close();
	delete _device;
	_device = nullptr;
	_device_running = false;
}

bool AudioSystem::device_running() const
{
	return (_device_running);
}

void AudioSystem::set_listener(const ListenerState &listener)
{
	std::lock_guard<std::mutex> lock(_mutex);

	_listener = listener;
}

ListenerState AudioSystem::listener() const
{
	std::lock_guard<std::mutex> lock(_mutex);

	return (_listener);
}

void AudioSystem::set_master_volume(float volume)
{
	std::lock_guard<std::mutex> lock(_mutex);

	_master_volume = volume < 0.0f ? 0.0f : volume;
}

float AudioSystem::master_volume() const
{
	std::lock_guard<std::mutex> lock(_mutex);

	return (_master_volume);
}

uint32_t AudioSystem::play_at(const std::shared_ptr<const SoundBuffer> &sound,
	double x, double y, double z, float volume, float pitch, float occlusion)
{
	std::lock_guard<std::mutex> lock(_mutex);
	AudioMixer::VoiceParameters parameters;
	SpatialResult placed;

	placed = SpatialAudio::compute_occluded(_listener, x, y, z, occlusion);
	parameters.gain = placed.gain * volume;
	if (parameters.gain < 0.002f)
		return (0U);
	parameters.pan = placed.pan;
	parameters.pitch = pitch;
	parameters.loop = false;
	parameters.binaural = true;
	parameters.front = placed.front;
	parameters.darkness = placed.darkness;
	parameters.delay_left = placed.delay_left;
	parameters.delay_right = placed.delay_right;
	return (_mixer.play(sound, parameters));
}

uint32_t AudioSystem::play_local(const std::shared_ptr<const SoundBuffer> &sound,
	float volume, float pitch)
{
	std::lock_guard<std::mutex> lock(_mutex);
	AudioMixer::VoiceParameters parameters;

	parameters.gain = volume;
	parameters.pan = 0.0f;
	parameters.pitch = pitch;
	parameters.loop = false;
	return (_mixer.play(sound, parameters));
}

uint32_t AudioSystem::play_loop(const std::shared_ptr<const SoundBuffer> &sound,
	float volume)
{
	std::lock_guard<std::mutex> lock(_mutex);
	AudioMixer::VoiceParameters parameters;

	parameters.gain = volume;
	parameters.pan = 0.0f;
	parameters.pitch = 1.0f;
	parameters.loop = true;
	return (_mixer.play(sound, parameters));
}

bool AudioSystem::set_voice(uint32_t id, float gain, float pan, float ramp_seconds)
{
	std::lock_guard<std::mutex> lock(_mutex);

	return (_mixer.set_voice(id, gain, pan, ramp_seconds));
}

void AudioSystem::stop_voice(uint32_t id, float fade_seconds)
{
	std::lock_guard<std::mutex> lock(_mutex);

	_mixer.stop(id, fade_seconds);
}

std::size_t AudioSystem::active_voices() const
{
	std::lock_guard<std::mutex> lock(_mutex);

	return (_mixer.active_voices());
}

void AudioSystem::update_music(double delta_seconds, uint32_t biome)
{
	std::lock_guard<std::mutex> lock(_mutex);

	_music.update(delta_seconds, biome);
}

void AudioSystem::stop_music()
{
	std::lock_guard<std::mutex> lock(_mutex);

	_music.reset();
}

uint32_t AudioSystem::music_biome() const
{
	std::lock_guard<std::mutex> lock(_mutex);

	return (_music.playing_biome());
}

bool AudioSystem::music_playing() const
{
	std::lock_guard<std::mutex> lock(_mutex);

	return (_music.playing());
}

bool AudioSystem::music_crossfading() const
{
	std::lock_guard<std::mutex> lock(_mutex);

	return (_music.crossfading());
}

void AudioSystem::render(int16_t *stereo, int32_t frames)
{
	std::lock_guard<std::mutex> lock(_mutex);

	if (frames <= 0)
		return ;
	if (_scratch.size() < static_cast<std::size_t>(frames) * 2U)
		_scratch.resize(static_cast<std::size_t>(frames) * 2U);
	_mixer.render(_scratch.data(), frames);
	_music.render_add(_scratch.data(), frames);
	for (int32_t index = 0; index < frames * 2; ++index)
	{
		/* Soft limiter: clean below 0.8, then a smooth knee towards 1, so
		 * loud overlaps bend instead of clipping harshly. */
		const float value = _scratch[static_cast<std::size_t>(index)] * _master_volume;
		const float magnitude = std::fabs(value);
		float clamped = value;

		if (magnitude > 0.8f)
		{
			const float knee = 0.8f + 0.2f * std::tanh((magnitude - 0.8f) / 0.2f);

			clamped = value < 0.0f ? -knee : knee;
		}
		stereo[index] = static_cast<int16_t>(clamped * 32767.0f);
	}
}
