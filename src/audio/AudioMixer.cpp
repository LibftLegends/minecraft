#include "AudioMixer.hpp"
#include "SpatialAudio.hpp"
#include <algorithm>
#include <cmath>

namespace
{
	/* One sample of a buffer at a fractional position; before the start it is
	 * silent (or wraps around for a looping sound), past the end it holds the
	 * last value. */
	static float sample_at(const std::vector<float> &samples, double position,
		bool loop)
	{
		const double length = static_cast<double>(samples.size());
		double whole;
		double fraction;
		std::size_t first;
		std::size_t second;

		if (samples.empty())
			return (0.0f);
		if (position < 0.0)
		{
			if (!loop)
				return (0.0f);
			position = std::fmod(position, length) + length;
		}
		if (position >= length)
			position = loop ? std::fmod(position, length) : length - 1.0;
		whole = std::floor(position);
		fraction = position - whole;
		first = static_cast<std::size_t>(whole);
		second = first + 1;
		if (second >= samples.size())
			second = loop ? 0 : first;
		return (samples[first] + (samples[second] - samples[first])
			* static_cast<float>(fraction));
	}

	/* The one-pole low-pass coefficient for a cutoff in hertz. */
	static float filter_alpha(float cutoff)
	{
		return (1.0f - std::exp(-6.2831853f * cutoff
			/ static_cast<float>(AudioMixer::SAMPLE_RATE)));
	}

	static float step_towards(float current, float target, float ramp_seconds)
	{
		float frames = ramp_seconds * static_cast<float>(AudioMixer::SAMPLE_RATE);

		if (frames < 1.0f)
			frames = 1.0f;
		return ((target - current) / frames);
	}
}

AudioMixer::AudioMixer() : _next_id(1U), _master_gain(1.0f), _clock(0U)
{
}

AudioMixer::AudioMixer(const AudioMixer &other) : _next_id(1U),
	_master_gain(1.0f), _clock(0U)
{
	*this = other;
}

AudioMixer::~AudioMixer()
{
}

AudioMixer &AudioMixer::operator=(const AudioMixer &other)
{
	if (this != &other)
	{
		_voices = other._voices;
		_next_id = other._next_id;
		_master_gain = other._master_gain;
		_clock = other._clock;
	}
	return (*this);
}

AudioMixer::Voice *AudioMixer::find(uint32_t id)
{
	for (Voice &voice : _voices)
		if (voice.active && voice.id == id)
			return (&voice);
	return (nullptr);
}

const AudioMixer::Voice *AudioMixer::find(uint32_t id) const
{
	for (const Voice &voice : _voices)
		if (voice.active && voice.id == id)
			return (&voice);
	return (nullptr);
}

uint32_t AudioMixer::play(const std::shared_ptr<const SoundBuffer> &sound,
	const VoiceParameters &parameters)
{
	Voice voice;
	Voice *slot = nullptr;

	if (!sound || sound->samples.empty())
		return (0U);
	voice.id = _next_id++;
	if (_next_id == 0U)
		_next_id = 1U;
	voice.sound = sound;
	voice.position = 0.0;
	voice.pitch = parameters.pitch > 0.01f ? parameters.pitch : 1.0f;
	voice.gain = parameters.gain;
	voice.gain_target = parameters.gain;
	voice.gain_step = 0.0f;
	voice.pan = parameters.pan;
	voice.pan_target = parameters.pan;
	voice.pan_step = 0.0f;
	voice.loop = parameters.loop;
	voice.stopping = false;
	voice.active = true;
	voice.age = _clock++;
	voice.binaural = parameters.binaural;
	voice.front = parameters.front;
	voice.darkness = parameters.darkness;
	voice.delay_left = parameters.delay_left;
	voice.delay_right = parameters.delay_right;
	voice.filter_left = 0.0f;
	voice.filter_right = 0.0f;
	for (Voice &candidate : _voices)
		if (!candidate.active)
		{
			slot = &candidate;
			break ;
		}
	if (slot == nullptr && _voices.size() < MAXIMUM_VOICES)
	{
		_voices.push_back(voice);
		return (voice.id);
	}
	if (slot == nullptr)
	{
		/* Full: drop the quietest one-shot; never a looping voice (music). */
		for (Voice &candidate : _voices)
			if (!candidate.loop && (slot == nullptr
					|| std::fabs(candidate.gain) < std::fabs(slot->gain)
					|| (!(std::fabs(candidate.gain) > std::fabs(slot->gain))
						&& candidate.age < slot->age)))
				slot = &candidate;
		if (slot == nullptr)
			return (0U);
	}
	*slot = voice;
	return (voice.id);
}

bool AudioMixer::set_voice(uint32_t id, float gain, float pan, float ramp_seconds)
{
	Voice *voice = find(id);

	if (voice == nullptr)
		return (false);
	voice->gain_target = gain;
	voice->gain_step = step_towards(voice->gain, gain, ramp_seconds);
	voice->pan_target = pan;
	voice->pan_step = step_towards(voice->pan, pan, ramp_seconds);
	return (true);
}

bool AudioMixer::set_voice_cues(uint32_t id, float front, float darkness,
	float delay_left, float delay_right)
{
	Voice *voice = find(id);

	if (voice == nullptr)
		return (false);
	voice->binaural = true;
	voice->front = front;
	voice->darkness = darkness;
	voice->delay_left = delay_left;
	voice->delay_right = delay_right;
	return (true);
}

void AudioMixer::stop(uint32_t id, float fade_seconds)
{
	Voice *voice = find(id);

	if (voice == nullptr)
		return ;
	if (fade_seconds <= 0.0f)
	{
		voice->active = false;
		voice->sound.reset();
		return ;
	}
	voice->stopping = true;
	voice->gain_target = 0.0f;
	voice->gain_step = step_towards(voice->gain, 0.0f, fade_seconds);
}

bool AudioMixer::is_playing(uint32_t id) const
{
	return (find(id) != nullptr);
}

std::size_t AudioMixer::active_voices() const
{
	std::size_t count = 0;

	for (const Voice &voice : _voices)
		if (voice.active)
			++count;
	return (count);
}

void AudioMixer::set_master_gain(float gain)
{
	_master_gain = gain < 0.0f ? 0.0f : gain;
}

float AudioMixer::master_gain() const
{
	return (_master_gain);
}

void AudioMixer::render(float *stereo, int32_t frames)
{
	for (int32_t index = 0; index < frames * 2; ++index)
		stereo[index] = 0.0f;
	for (Voice &voice : _voices)
	{
		if (!voice.active || !voice.sound)
			continue ;
		/* Hold the buffer: a finished voice releases its own reference. */
		const std::shared_ptr<const SoundBuffer> hold = voice.sound;
		const std::vector<float> &samples = hold->samples;
		const double length = static_cast<double>(samples.size());

		for (int32_t frame = 0; frame < frames; ++frame)
		{
			float left_gain;
			float right_gain;
			double whole;
			double fraction;
			std::size_t first;
			std::size_t second;
			float sample;

			if (voice.position >= length)
			{
				if (!voice.loop)
				{
					voice.active = false;
					voice.sound.reset();
					break ;
				}
				voice.position = std::fmod(voice.position, length);
			}
			/* Glide gain and pan to their targets. */
			if (voice.gain_step < 0.0f || voice.gain_step > 0.0f)
			{
				voice.gain += voice.gain_step;
				if ((voice.gain_step >= 0.0f && voice.gain >= voice.gain_target)
					|| (voice.gain_step < 0.0f && voice.gain <= voice.gain_target))
				{
					voice.gain = voice.gain_target;
					voice.gain_step = 0.0f;
				}
			}
			if (voice.pan_step < 0.0f || voice.pan_step > 0.0f)
			{
				voice.pan += voice.pan_step;
				if ((voice.pan_step >= 0.0f && voice.pan >= voice.pan_target)
					|| (voice.pan_step < 0.0f && voice.pan <= voice.pan_target))
				{
					voice.pan = voice.pan_target;
					voice.pan_step = 0.0f;
				}
			}
			if (voice.stopping && voice.gain <= 0.0f)
			{
				voice.active = false;
				voice.sound.reset();
				break ;
			}
			whole = std::floor(voice.position);
			fraction = voice.position - whole;
			first = static_cast<std::size_t>(whole);
			second = first + 1;
			if (second >= samples.size())
				second = voice.loop ? 0 : first;
			sample = samples[first] + (samples[second] - samples[first])
				* static_cast<float>(fraction);
			SpatialAudio::stereo_gains(voice.pan, &left_gain, &right_gain);
			if (voice.binaural)
			{
				/* Each ear hears the sound at its own moment and through its
				 * own filter: the ear turned away from the source is late
				 * (the head is in the way, 0.66 ms at most) and loses its
				 * highs. */
				const float side = voice.pan < 0.0f ? -voice.pan : voice.pan;
				const float dark_left = std::min(1.0f, voice.darkness
					+ (voice.pan > 0.0f ? 0.45f * side : 0.0f));
				const float dark_right = std::min(1.0f, voice.darkness
					+ (voice.pan < 0.0f ? 0.45f * side : 0.0f));
				float heard_left = sample_at(samples, voice.position
					- static_cast<double>(voice.delay_left
						* static_cast<float>(SAMPLE_RATE)) * voice.pitch,
					voice.loop);
				float heard_right = sample_at(samples, voice.position
					- static_cast<double>(voice.delay_right
						* static_cast<float>(SAMPLE_RATE)) * voice.pitch,
					voice.loop);

				if (dark_left > 0.001f)
				{
					voice.filter_left += filter_alpha(
						SpatialAudio::cutoff_for_darkness(dark_left))
						* (heard_left - voice.filter_left);
					heard_left = voice.filter_left;
				}
				else
					voice.filter_left = heard_left;
				if (dark_right > 0.001f)
				{
					voice.filter_right += filter_alpha(
						SpatialAudio::cutoff_for_darkness(dark_right))
						* (heard_right - voice.filter_right);
					heard_right = voice.filter_right;
				}
				else
					voice.filter_right = heard_right;
				stereo[frame * 2] += heard_left * voice.gain * left_gain;
				stereo[frame * 2 + 1] += heard_right * voice.gain * right_gain;
			}
			else
			{
				stereo[frame * 2] += sample * voice.gain * left_gain;
				stereo[frame * 2 + 1] += sample * voice.gain * right_gain;
			}
			voice.position += static_cast<double>(voice.pitch);
		}
	}
	for (int32_t index = 0; index < frames * 2; ++index)
		stereo[index] *= _master_gain;
}
