#ifndef AUDIO_MIXER_HPP
# define AUDIO_MIXER_HPP

# include "SoundBuffer.hpp"
# include <cstddef>
# include <cstdint>
# include <memory>
# include <vector>

/*
 * A small software mixer: any number of mono voices (one-shot or looping),
 * each with its own gain, stereo position and playback speed, summed into
 * interleaved stereo. Gain and pan changes glide over a few milliseconds so
 * nothing clicks, which is also what makes music crossfades smooth. Not
 * thread-safe by itself; AudioSystem serialises access.
 */
class AudioMixer
{
  public:
	static constexpr int32_t SAMPLE_RATE = 44100;
	static constexpr std::size_t MAXIMUM_VOICES = 48;

	struct VoiceParameters
	{
		float gain;
		float pan;
		float pitch;
		bool loop;
	};

	AudioMixer();
	AudioMixer(const AudioMixer &other);
	~AudioMixer();
	AudioMixer &operator=(const AudioMixer &other);

	/* Starts a voice and returns its id (never 0). When every voice is busy
	 * the quietest one-shot is replaced; 0 means nothing could be started. */
	uint32_t play(const std::shared_ptr<const SoundBuffer> &sound,
		const VoiceParameters &parameters);
	/* Moves a voice's gain and pan towards new targets; ramp_seconds is how
	 * long the glide takes. Returns false for an unknown voice. */
	bool set_voice(uint32_t id, float gain, float pan, float ramp_seconds);
	/* Fades a voice to silence over `fade_seconds`, then frees it. */
	void stop(uint32_t id, float fade_seconds);
	bool is_playing(uint32_t id) const;
	std::size_t active_voices() const;
	void set_master_gain(float gain);
	float master_gain() const;
	/* Mixes `frames` stereo frames, interleaved, as floats (not clipped). */
	void render(float *stereo, int32_t frames);

  private:
	struct Voice
	{
		uint32_t id;
		std::shared_ptr<const SoundBuffer> sound;
		double position;
		float pitch;
		float gain;
		float gain_target;
		float gain_step;
		float pan;
		float pan_target;
		float pan_step;
		bool loop;
		bool stopping;
		bool active;
		uint64_t age;
	};

	std::vector<Voice> _voices;
	uint32_t _next_id;
	float _master_gain;
	uint64_t _clock;

	Voice *find(uint32_t id);
	const Voice *find(uint32_t id) const;
};

#endif
