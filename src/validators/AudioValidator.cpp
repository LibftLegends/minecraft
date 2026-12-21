#include "../../src/validators/AudioValidator.hpp"
#include "../../src/audio/AudioMixer.hpp"
#include "../../src/audio/AudioSystem.hpp"
#include "../../src/audio/SpatialAudio.hpp"
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

AudioValidator::AudioValidator()
{
}

AudioValidator::AudioValidator(const AudioValidator &other) : IValidator(other)
{
	*this = other;
}

AudioValidator::~AudioValidator()
{
}

AudioValidator &AudioValidator::operator=(const AudioValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	static int fail(const char *message)
	{
		std::fprintf(stderr, "audio: %s\n", message);
		return (1);
	}

	static std::shared_ptr<const SoundBuffer> constant_sound(float value,
		std::size_t length)
	{
		std::shared_ptr<SoundBuffer> sound = std::make_shared<SoundBuffer>();

		sound->samples.assign(length, value);
		return (sound);
	}

	static std::shared_ptr<const SoundBuffer> ramp_sound(std::size_t length)
	{
		std::shared_ptr<SoundBuffer> sound = std::make_shared<SoundBuffer>();

		for (std::size_t index = 0; index < length; ++index)
			sound->samples.push_back(static_cast<float>(index) / static_cast<float>(length));
		return (sound);
	}

	static AudioMixer::VoiceParameters parameters(float gain, float pan, float pitch,
		bool loop)
	{
		AudioMixer::VoiceParameters result;

		result.gain = gain;
		result.pan = pan;
		result.pitch = pitch;
		result.loop = loop;
		return (result);
	}

	static bool near(float a, float b, float tolerance)
	{
		return (std::fabs(a - b) <= tolerance);
	}

	static int check_mixer()
	{
		AudioMixer mixer;
		std::vector<float> out(2048);
		uint32_t id;

		/* Silence with no voices. */
		mixer.render(out.data(), 256);
		for (int index = 0; index < 512; ++index)
			if (out[static_cast<std::size_t>(index)] < 0.0f || out[static_cast<std::size_t>(index)] > 0.0f)
				return (fail("an empty mixer is not silent"));
		/* A one-shot plays its samples once, centred at unit level, then
		 * frees its voice. */
		id = mixer.play(ramp_sound(100), parameters(1.0f, 0.0f, 1.0f, false));
		if (id == 0U || mixer.active_voices() != 1U)
			return (fail("a voice did not start"));
		mixer.render(out.data(), 50);
		for (int frame = 0; frame < 50; ++frame)
			if (!near(out[static_cast<std::size_t>(frame * 2)], static_cast<float>(frame) / 100.0f, 1e-4f)
				|| !near(out[static_cast<std::size_t>(frame * 2 + 1)], static_cast<float>(frame) / 100.0f, 1e-4f))
				return (fail("a centred voice is not played back unchanged"));
		mixer.render(out.data(), 100);
		if (mixer.active_voices() != 0U || mixer.is_playing(id))
			return (fail("a finished one-shot still holds a voice"));
		if (!near(out[2 * 80], 0.0f, 1e-6f))
			return (fail("a finished one-shot keeps sounding"));
		/* Loops wrap around. */
		id = mixer.play(ramp_sound(100), parameters(1.0f, 0.0f, 1.0f, true));
		mixer.render(out.data(), 350);
		if (!mixer.is_playing(id)
			|| !near(out[static_cast<std::size_t>(2 * 305)], 0.05f, 1e-4f))
			return (fail("a looping voice does not wrap"));
		mixer.stop(id, 0.0f);
		/* Pitch 2 plays at double speed. */
		mixer.play(ramp_sound(100), parameters(1.0f, 0.0f, 2.0f, false));
		mixer.render(out.data(), 10);
		if (!near(out[2 * 5], 0.10f, 1e-4f))
			return (fail("double pitch is not double speed"));
		mixer.render(out.data(), 100);
		/* Panning: hard left silences the right channel and vice versa;
		 * the centre keeps unit level on both. */
		mixer.play(constant_sound(0.5f, 1000), parameters(1.0f, -1.0f, 1.0f, false));
		mixer.render(out.data(), 8);
		if (!near(out[2 * 4 + 1], 0.0f, 1e-4f) || out[2 * 4] <= 0.5f)
			return (fail("a hard left voice leaks to the right"));
		mixer.render(out.data(), 1000);
		mixer.play(constant_sound(0.5f, 1000), parameters(1.0f, 1.0f, 1.0f, false));
		mixer.render(out.data(), 8);
		if (!near(out[2 * 4], 0.0f, 1e-4f) || out[2 * 4 + 1] <= 0.5f)
			return (fail("a hard right voice leaks to the left"));
		mixer.render(out.data(), 1000);
		/* Gain changes glide without a step. */
		id = mixer.play(constant_sound(1.0f, 20000), parameters(1.0f, 0.0f, 1.0f, true));
		mixer.render(out.data(), 64);
		mixer.set_voice(id, 0.0f, 0.0f, 0.02f);
		{
			float previous = 1.0f;
			float largest_step = 0.0f;
			int silent_after = -1;

			for (int block = 0; block < 4; ++block)
			{
				mixer.render(out.data(), 512);
				for (int frame = 0; frame < 512; ++frame)
				{
					const float value = out[static_cast<std::size_t>(frame * 2)];

					largest_step = std::max(largest_step, std::fabs(value - previous));
					if (value > previous + 1e-6f)
						return (fail("a fade-out rises again"));
					if (!(value > 0.0f) && silent_after < 0)
						silent_after = block * 512 + frame;
					previous = value;
				}
			}
			if (largest_step > 0.01f)
				return (fail("a gain change jumps instead of gliding"));
			if (silent_after < 700 || silent_after > 1100)
				return (fail("a 20 ms fade does not take about 20 ms"));
		}
		mixer.stop(id, 0.01f);
		mixer.render(out.data(), 1024);
		if (mixer.is_playing(id))
			return (fail("a stopped voice is not freed after its fade"));
		/* The voice limit drops one-shots, never loops. */
		id = mixer.play(constant_sound(0.1f, 100000), parameters(0.5f, 0.0f, 1.0f, true));
		for (int index = 0; index < 100; ++index)
			mixer.play(constant_sound(0.1f, 100000),
				parameters(0.1f + static_cast<float>(index) * 0.001f, 0.0f, 1.0f, false));
		if (mixer.active_voices() > AudioMixer::MAXIMUM_VOICES || !mixer.is_playing(id))
			return (fail("the voice limit is exceeded or evicts a loop"));
		return (0);
	}

	static int check_spatial()
	{
		ListenerState listener = {10.0, 70.0, -5.0, 0.0};
		float previous = 2.0f;

		/* Full volume close, silent far, strictly fading in between. */
		if (!near(SpatialAudio::compute(listener, 10.0, 70.0, -4.0).gain, 1.0f, 1e-6f)
			|| SpatialAudio::compute(listener, 70.0, 70.0, -5.0).gain > 0.0f
			|| SpatialAudio::compute(listener, 10.0 + SpatialAudio::MAXIMUM_DISTANCE,
				70.0, -5.0).gain > 0.0f)
			return (fail("distance attenuation endpoints are wrong"));
		for (int step = 0; step <= 48; ++step)
		{
			const float gain = SpatialAudio::compute(listener, 10.0 + step, 70.0, -5.0).gain;

			if (gain > previous + 1e-6f)
				return (fail("a sound gets louder with distance"));
			previous = gain;
		}
		if (SpatialAudio::compute(listener, 10.0 + 24.0, 70.0, -5.0).gain
			>= SpatialAudio::compute(listener, 10.0 + 8.0, 70.0, -5.0).gain)
			return (fail("distance does not lower the volume"));
		/* Facing +Z (yaw 0), +X is to the right and -X to the left. */
		if (SpatialAudio::compute(listener, 20.0, 70.0, -5.0).pan < 0.9f
			|| SpatialAudio::compute(listener, 0.0, 70.0, -5.0).pan > -0.9f
			|| std::fabs(SpatialAudio::compute(listener, 10.0, 70.0, 20.0).pan) > 0.01f
			|| std::fabs(SpatialAudio::compute(listener, 10.0, 70.0, -30.0).pan) > 0.01f)
			return (fail("panning is wrong for a listener facing +Z"));
		/* Turning right to face +X swings the same sound to the left. */
		listener.yaw = 1.5707963267948966;
		if (SpatialAudio::compute(listener, 10.0, 70.0, 15.0).pan > -0.9f
			|| SpatialAudio::compute(listener, 10.0, 70.0, -25.0).pan < 0.9f
			|| std::fabs(SpatialAudio::compute(listener, 30.0, 70.0, -5.0).pan) > 0.01f)
			return (fail("panning does not follow the listener's yaw"));
		/* A source on top of the listener stays centred. */
		if (std::fabs(SpatialAudio::compute(listener, 10.1, 70.0, -5.0).pan) > 0.1f)
			return (fail("a sound at the listener should be centred"));
		return (0);
	}

	/* Loudest sample of a channel among the first 256 rendered frames. */
	static float peak(const std::vector<int16_t> &frames, int channel)
	{
		float result = 0.0f;

		for (std::size_t index = static_cast<std::size_t>(channel); index < 512U && index < frames.size(); index += 2)
			result = std::max(result, std::fabs(static_cast<float>(frames[index])));
		return (result);
	}

	static int check_system()
	{
		AudioSystem audio;
		ListenerState listener = {0.0, 0.0, 0.0, 0.0};
		std::vector<int16_t> out(4096);
		std::shared_ptr<const SoundBuffer> tone = constant_sound(0.5f, 2000);
		float near_peak;
		float far_peak;

		if (audio.initialize(false) != 0 || audio.device_running())
			return (fail("the device-less system did not start cleanly"));
		audio.set_listener(listener);
		if (audio.play_at(tone, 100.0, 0.0, 0.0, 1.0f, 1.0f) != 0U)
			return (fail("a sound far out of range started anyway"));
		/* Nearer is louder. */
		audio.play_at(tone, 0.0, 0.0, 4.0, 1.0f, 1.0f);
		audio.render(out.data(), 256);
		near_peak = peak(out, 0);
		audio.render(out.data(), 2048);
		audio.play_at(tone, 0.0, 0.0, 30.0, 1.0f, 1.0f);
		audio.render(out.data(), 256);
		far_peak = peak(out, 0);
		audio.render(out.data(), 2048);
		if (near_peak <= far_peak * 2.0f || far_peak <= 0.0f)
			return (fail("a distant sound is not much quieter than a near one"));
		/* A sound on the right is louder in the right channel. */
		audio.play_at(tone, 6.0, 0.0, 0.0, 1.0f, 1.0f);
		audio.render(out.data(), 256);
		if (peak(out, 1) <= peak(out, 0) * 3.0f)
			return (fail("a sound on the right is not heard on the right"));
		audio.render(out.data(), 2048);
		/* Local sounds ignore distance and stay centred. */
		audio.play_local(tone, 1.0f, 1.0f);
		audio.render(out.data(), 256);
		if (std::fabs(peak(out, 0) - peak(out, 1)) > 2.0f || peak(out, 0) < 10000.0f)
			return (fail("a local sound is not centred at full level"));
		audio.render(out.data(), 2048);
		/* Loud overlaps stay inside the 16-bit range and never wrap. */
		for (int index = 0; index < 20; ++index)
			audio.play_local(constant_sound(1.0f, 500), 1.0f, 1.0f);
		audio.render(out.data(), 256);
		for (int index = 0; index < 512; ++index)
			if (out[static_cast<std::size_t>(index)] < 20000)
				return (fail("loud overlaps are not limited cleanly"));
		/* Master volume scales everything. */
		audio.render(out.data(), 2048);
		audio.set_master_volume(0.5f);
		audio.play_local(tone, 1.0f, 1.0f);
		audio.render(out.data(), 256);
		if (peak(out, 0) > 0.55f * 0.5f * 32767.0f * 1.01f || peak(out, 0) < 0.45f * 0.5f * 32767.0f)
			return (fail("the master volume does not scale the output"));
		return (0);
	}
}

int AudioValidator::validate() const
{
	if (check_mixer() != 0 || check_spatial() != 0 || check_system() != 0)
		return (1);
	std::printf("audio: ok mixing, looping, panning, glide, voice limit, "
		"distance volume, listener panning\n");
	return (0);
}
