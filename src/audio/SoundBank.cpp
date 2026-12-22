#include "SoundBank.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace
{
	static const double TWO_PI = 6.283185307179586;

	/* Small deterministic noise source (xorshift), -1..1. */
	struct Noise
	{
		uint32_t state;

		explicit Noise(uint32_t seed) : state(seed != 0U ? seed : 1U)
		{
		}

		float next()
		{
			state ^= state << 13;
			state ^= state >> 17;
			state ^= state << 5;
			return (static_cast<float>(state) / 2147483648.0f - 1.0f);
		}
	};

	static std::size_t frames_for(double seconds)
	{
		return (static_cast<std::size_t>(seconds * SoundBank::SAMPLE_RATE));
	}

	static double time_of(std::size_t index)
	{
		return (static_cast<double>(index) / static_cast<double>(SoundBank::SAMPLE_RATE));
	}

	static std::vector<float> white(Noise &noise, double seconds)
	{
		std::vector<float> samples(frames_for(seconds));

		for (float &sample : samples)
			sample = noise.next();
		return (samples);
	}

	/* One-pole low-pass. */
	static void lowpass(std::vector<float> &samples, double cutoff)
	{
		const double alpha = 1.0 - std::exp(-TWO_PI * cutoff / SoundBank::SAMPLE_RATE);
		double state = 0.0;

		for (float &sample : samples)
		{
			state += alpha * (static_cast<double>(sample) - state);
			sample = static_cast<float>(state);
		}
	}

	/* High-pass as the input minus its low-passed copy. */
	static void highpass(std::vector<float> &samples, double cutoff)
	{
		std::vector<float> low = samples;

		lowpass(low, cutoff);
		for (std::size_t index = 0; index < samples.size(); ++index)
			samples[index] -= low[index];
	}

	/* Low-pass whose cutoff glides from one frequency to another. */
	static void sweep_lowpass(std::vector<float> &samples, double from, double to)
	{
		double state = 0.0;

		for (std::size_t index = 0; index < samples.size(); ++index)
		{
			const double t = samples.size() > 1
				? static_cast<double>(index) / static_cast<double>(samples.size() - 1) : 0.0;
			const double cutoff = from + (to - from) * t;
			const double alpha = 1.0 - std::exp(-TWO_PI * cutoff / SoundBank::SAMPLE_RATE);

			state += alpha * (static_cast<double>(samples[index]) - state);
			samples[index] = static_cast<float>(state);
		}
	}

	/* Fast attack, exponential decay (time constants in seconds). */
	static void envelope(std::vector<float> &samples, double attack, double decay)
	{
		for (std::size_t index = 0; index < samples.size(); ++index)
		{
			const double t = time_of(index);
			const double rise = attack > 0.0 ? std::min(1.0, t / attack) : 1.0;

			samples[index] = static_cast<float>(samples[index] * rise
					* std::exp(-t / decay));
		}
	}

	/* Smooth swell and fade over the whole sound. */
	static void hann(std::vector<float> &samples)
	{
		for (std::size_t index = 0; index < samples.size(); ++index)
		{
			const double t = static_cast<double>(index)
				/ static_cast<double>(std::max<std::size_t>(1, samples.size() - 1));

			samples[index] = static_cast<float>(samples[index]
					* (0.5 - 0.5 * std::cos(TWO_PI * t)));
		}
	}

	static void add_tone(std::vector<float> &samples, double from_frequency,
		double to_frequency, double decay, double level)
	{
		double phase = 0.0;

		for (std::size_t index = 0; index < samples.size(); ++index)
		{
			const double t = samples.size() > 1
				? static_cast<double>(index) / static_cast<double>(samples.size() - 1) : 0.0;
			const double frequency = from_frequency + (to_frequency - from_frequency) * t;

			phase += TWO_PI * frequency / SoundBank::SAMPLE_RATE;
			samples[index] += static_cast<float>(std::sin(phase) * level
					* std::exp(-time_of(index) / decay));
		}
	}

	static void mix_into(std::vector<float> &target, const std::vector<float> &source,
		std::size_t offset, float level)
	{
		for (std::size_t index = 0; index < source.size() && index + offset < target.size(); ++index)
			target[index + offset] += source[index] * level;
	}

	static void normalise(std::vector<float> &samples, float peak)
	{
		float largest = 0.0f;

		/* Start and end at zero so a sound never clicks, then scale. */
		for (std::size_t index = 0; index < std::min<std::size_t>(samples.size() / 2U, 64U); ++index)
		{
			const float fade = static_cast<float>(index) / 64.0f;

			samples[index] *= fade;
			samples[samples.size() - 1 - index] *= fade;
		}
		for (float sample : samples)
			largest = std::max(largest, std::fabs(sample));
		if (largest <= 1e-6f)
			return ;
		for (float &sample : samples)
			sample *= peak / largest;
	}

	/* A burst of grains (gravel and snow): short filtered noise clicks
	 * scattered over the sound's length. */
	static std::vector<float> grains(Noise &noise, double seconds, int count,
		double low_cutoff, double high_cutoff, double decay)
	{
		std::vector<float> result(frames_for(seconds), 0.0f);

		for (int grain = 0; grain < count; ++grain)
		{
			std::vector<float> click = white(noise, 0.03);
			const std::size_t offset = static_cast<std::size_t>(
					(noise.next() * 0.5f + 0.5f) * 0.7f * static_cast<float>(result.size()));

			lowpass(click, high_cutoff);
			highpass(click, low_cutoff);
			envelope(click, 0.0, decay);
			mix_into(result, click, offset, 0.6f + 0.4f * (noise.next() * 0.5f + 0.5f));
		}
		return (result);
	}

	static std::vector<float> build_footstep(SoundId id)
	{
		Noise noise(1000U + static_cast<uint32_t>(id));
		std::vector<float> samples;

		switch (id)
		{
			case SoundId::FOOTSTEP_GRASS:
				samples = white(noise, 0.18);
				lowpass(samples, 3500.0);
				highpass(samples, 500.0);
				envelope(samples, 0.006, 0.05);
				break ;
			case SoundId::FOOTSTEP_DIRT:
				samples = white(noise, 0.2);
				lowpass(samples, 900.0);
				envelope(samples, 0.003, 0.06);
				add_tone(samples, 120.0, 90.0, 0.05, 0.5);
				break ;
			case SoundId::FOOTSTEP_STONE:
				samples = white(noise, 0.15);
				highpass(samples, 1500.0);
				envelope(samples, 0.0, 0.018);
				add_tone(samples, 330.0, 300.0, 0.03, 0.6);
				break ;
			case SoundId::FOOTSTEP_SAND:
				samples = white(noise, 0.22);
				lowpass(samples, 5000.0);
				highpass(samples, 1200.0);
				envelope(samples, 0.02, 0.07);
				break ;
			case SoundId::FOOTSTEP_SNOW:
				samples = grains(noise, 0.25, 6, 2500.0, 8000.0, 0.012);
				break ;
			case SoundId::FOOTSTEP_GRAVEL:
				samples = grains(noise, 0.25, 9, 1000.0, 4500.0, 0.01);
				break ;
			default:
				samples = white(noise, 0.2);
				highpass(samples, 2500.0);
				envelope(samples, 0.0, 0.006);
				add_tone(samples, 190.0, 170.0, 0.08, 0.8);
				add_tone(samples, 380.0, 360.0, 0.05, 0.3);
				break ;
		}
		return (samples);
	}

	static std::vector<float> build_sound(SoundId id)
	{
		Noise noise(77U + static_cast<uint32_t>(id) * 7919U);
		std::vector<float> samples;

		switch (id)
		{
			case SoundId::LANDING:
				samples = white(noise, 0.3);
				lowpass(samples, 450.0);
				envelope(samples, 0.002, 0.08);
				add_tone(samples, 80.0, 55.0, 0.1, 0.9);
				break ;
			case SoundId::SWIM_STROKE:
				samples = white(noise, 0.55);
				sweep_lowpass(samples, 500.0, 2600.0);
				highpass(samples, 200.0);
				hann(samples);
				break ;
			case SoundId::SPLASH_ENTER:
				samples = white(noise, 0.8);
				sweep_lowpass(samples, 6500.0, 700.0);
				envelope(samples, 0.004, 0.22);
				break ;
			case SoundId::SPLASH_EXIT:
				samples = white(noise, 0.45);
				sweep_lowpass(samples, 4000.0, 600.0);
				envelope(samples, 0.01, 0.12);
				break ;
			case SoundId::PLAYER_SWING:
				samples = white(noise, 0.25);
				sweep_lowpass(samples, 900.0, 4200.0);
				highpass(samples, 500.0);
				hann(samples);
				break ;
			case SoundId::PLAYER_HIT:
				samples = white(noise, 0.25);
				highpass(samples, 1000.0);
				envelope(samples, 0.0, 0.02);
				add_tone(samples, 150.0, 100.0, 0.07, 0.9);
				break ;
			case SoundId::PLAYER_HURT:
				samples = white(noise, 0.35);
				lowpass(samples, 1200.0);
				envelope(samples, 0.004, 0.1);
				add_tone(samples, 430.0, 170.0, 0.18, 0.7);
				break ;
			case SoundId::ZOMBIE_GROAN:
			{
				double phase = 0.0;

				samples.assign(frames_for(0.9), 0.0f);
				for (std::size_t index = 0; index < samples.size(); ++index)
				{
					const double t = time_of(index);
					const double frequency = 92.0 + 8.0 * std::sin(TWO_PI * 5.0 * t)
						- 14.0 * t;
					const double saw = 2.0 * (phase - std::floor(phase + 0.5));

					phase += frequency / SoundBank::SAMPLE_RATE;
					samples[index] = static_cast<float>(saw);
				}
				lowpass(samples, 650.0);
				for (std::size_t index = 0; index < samples.size(); ++index)
					samples[index] += 0.15f * noise.next();
				hann(samples);
				break ;
			}
			case SoundId::ZOMBIE_ATTACK:
			{
				std::vector<float> thud = white(noise, 0.3);

				samples.assign(frames_for(0.3), 0.0f);
				add_tone(samples, 150.0, 70.0, 0.12, 0.9);
				lowpass(thud, 900.0);
				envelope(thud, 0.002, 0.05);
				mix_into(samples, thud, 0, 0.8f);
				break ;
			}
			case SoundId::CREEPER_FUSE:
				samples = white(noise, 1.5);
				highpass(samples, 2500.0);
				for (std::size_t index = 0; index < samples.size(); ++index)
					samples[index] *= static_cast<float>(0.2 + 0.8 * time_of(index) / 1.5);
				break ;
			case SoundId::EXPLOSION:
			{
				std::vector<float> boom;

				samples = white(noise, 1.6);
				sweep_lowpass(samples, 3500.0, 180.0);
				envelope(samples, 0.003, 0.45);
				boom.assign(samples.size(), 0.0f);
				add_tone(boom, 60.0, 38.0, 0.35, 1.0);
				mix_into(samples, boom, 0, 0.9f);
				break ;
			}
			case SoundId::SKELETON_SHOT:
			{
				std::vector<float> click = white(noise, 0.3);

				samples.assign(frames_for(0.3), 0.0f);
				add_tone(samples, 420.0, 210.0, 0.09, 0.8);
				highpass(click, 2000.0);
				envelope(click, 0.0, 0.006);
				mix_into(samples, click, 0, 0.5f);
				break ;
			}
			case SoundId::BOW_DRAW:
				/* Wood and string creaking as the bow bends. */
				samples = white(noise, 0.55);
				sweep_lowpass(samples, 260.0, 1100.0);
				highpass(samples, 90.0);
				envelope(samples, 0.12, 0.4);
				add_tone(samples, 110.0, 175.0, 0.4, 0.35);
				break ;
			case SoundId::BOW_RELEASE:
			{
				std::vector<float> whoosh = white(noise, 0.4);

				/* The string snaps forward and rings, with a puff of air. */
				samples.assign(frames_for(0.4), 0.0f);
				add_tone(samples, 230.0, 205.0, 0.11, 0.8);
				add_tone(samples, 460.0, 410.0, 0.06, 0.35);
				highpass(whoosh, 1500.0);
				envelope(whoosh, 0.0, 0.035);
				mix_into(samples, whoosh, 0, 0.5f);
				break ;
			}
			case SoundId::ARROW_HIT_FLESH:
			{
				std::vector<float> thud = white(noise, 0.25);

				samples.assign(frames_for(0.25), 0.0f);
				add_tone(samples, 130.0, 70.0, 0.06, 0.9);
				lowpass(thud, 800.0);
				envelope(thud, 0.001, 0.04);
				mix_into(samples, thud, 0, 0.7f);
				break ;
			}
			case SoundId::ARROW_HIT_BLOCK:
			{
				std::vector<float> tick = white(noise, 0.2);

				/* A short wooden knock: the shaft stops dead in the block. */
				samples.assign(frames_for(0.2), 0.0f);
				add_tone(samples, 620.0, 380.0, 0.025, 0.7);
				highpass(tick, 1500.0);
				envelope(tick, 0.0, 0.008);
				mix_into(samples, tick, 0, 0.6f);
				break ;
			}
			case SoundId::VILLAGER_HMM:
			{
				double phase = 0.0;

				/* A nasal "hmm": a wobbling hum through a narrow filter. */
				samples.assign(frames_for(0.55), 0.0f);
				for (std::size_t index = 0; index < samples.size(); ++index)
				{
					const double t = time_of(index);
					const double frequency = 175.0 - 35.0 * t
						+ 6.0 * std::sin(TWO_PI * 6.0 * t);
					const double saw = 2.0 * (phase - std::floor(phase + 0.5));

					phase += frequency / SoundBank::SAMPLE_RATE;
					samples[index] = static_cast<float>(saw);
				}
				lowpass(samples, 900.0);
				hann(samples);
				break ;
			}
			case SoundId::VILLAGER_YES:
				/* Two rising notes. */
				samples.assign(frames_for(0.5), 0.0f);
				add_tone(samples, 230.0, 260.0, 0.12, 0.8);
				{
					std::vector<float> second(frames_for(0.3), 0.0f);

					add_tone(second, 330.0, 380.0, 0.14, 0.8);
					mix_into(samples, second, frames_for(0.17), 1.0f);
				}
				break ;
			case SoundId::VILLAGER_NO:
				/* One low note that sags. */
				samples.assign(frames_for(0.45), 0.0f);
				add_tone(samples, 190.0, 120.0, 0.2, 0.85);
				lowpass(samples, 700.0);
				break ;
			case SoundId::SPIDER_HISS:
				samples = white(noise, 0.5);
				highpass(samples, 2500.0);
				lowpass(samples, 7000.0);
				hann(samples);
				break ;
			default:
				samples = build_footstep(id);
				break ;
		}
		return (samples);
	}
}

std::shared_ptr<SoundBuffer> SoundBank::synthesize(SoundId id)
{
	std::shared_ptr<SoundBuffer> sound = std::make_shared<SoundBuffer>();

	sound->samples = build_sound(id);
	normalise(sound->samples, 0.8f);
	return (sound);
}

std::shared_ptr<const SoundBuffer> SoundBank::get(SoundId id)
{
	static std::array<std::shared_ptr<const SoundBuffer>,
		static_cast<std::size_t>(SoundId::COUNT)> cache;
	static std::mutex mutex;
	const std::size_t index = static_cast<std::size_t>(id);
	std::lock_guard<std::mutex> lock(mutex);

	if (index >= cache.size())
		return (nullptr);
	if (!cache[index])
		cache[index] = synthesize(id);
	return (cache[index]);
}
