#include "../../src/validators/AudioValidator.hpp"
#include "../../src/audio/AudioMixer.hpp"
#include "../../src/audio/AudioSystem.hpp"
#include "../../src/audio/GameAudio.hpp"
#include "../../src/audio/MovementSounds.hpp"
#include "../../src/audio/Music.hpp"
#include "../../src/audio/SoundBank.hpp"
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

	static bool nearly_equal(float a, float b, float tolerance)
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
			if (!nearly_equal(out[static_cast<std::size_t>(frame * 2)], static_cast<float>(frame) / 100.0f, 1e-4f)
				|| !nearly_equal(out[static_cast<std::size_t>(frame * 2 + 1)], static_cast<float>(frame) / 100.0f, 1e-4f))
				return (fail("a centred voice is not played back unchanged"));
		mixer.render(out.data(), 100);
		if (mixer.active_voices() != 0U || mixer.is_playing(id))
			return (fail("a finished one-shot still holds a voice"));
		if (!nearly_equal(out[2 * 80], 0.0f, 1e-6f))
			return (fail("a finished one-shot keeps sounding"));
		/* Loops wrap around. */
		id = mixer.play(ramp_sound(100), parameters(1.0f, 0.0f, 1.0f, true));
		mixer.render(out.data(), 350);
		if (!mixer.is_playing(id)
			|| !nearly_equal(out[static_cast<std::size_t>(2 * 305)], 0.05f, 1e-4f))
			return (fail("a looping voice does not wrap"));
		mixer.stop(id, 0.0f);
		/* Pitch 2 plays at double speed. */
		mixer.play(ramp_sound(100), parameters(1.0f, 0.0f, 2.0f, false));
		mixer.render(out.data(), 10);
		if (!nearly_equal(out[2 * 5], 0.10f, 1e-4f))
			return (fail("double pitch is not double speed"));
		mixer.render(out.data(), 100);
		/* Panning: hard left silences the right channel and vice versa;
		 * the centre keeps unit level on both. */
		mixer.play(constant_sound(0.5f, 1000), parameters(1.0f, -1.0f, 1.0f, false));
		mixer.render(out.data(), 8);
		if (!nearly_equal(out[2 * 4 + 1], 0.0f, 1e-4f) || out[2 * 4] <= 0.5f)
			return (fail("a hard left voice leaks to the right"));
		mixer.render(out.data(), 1000);
		mixer.play(constant_sound(0.5f, 1000), parameters(1.0f, 1.0f, 1.0f, false));
		mixer.render(out.data(), 8);
		if (!nearly_equal(out[2 * 4], 0.0f, 1e-4f) || out[2 * 4 + 1] <= 0.5f)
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
		if (!nearly_equal(SpatialAudio::compute(listener, 10.0, 70.0, -4.0).gain, 1.0f, 1e-6f)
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

	static double zero_crossing_rate(const SoundBuffer &sound)
	{
		std::size_t crossings = 0;

		for (std::size_t index = 1; index < sound.samples.size(); ++index)
			if ((sound.samples[index - 1] < 0.0f) != (sound.samples[index] < 0.0f))
				++crossings;
		return (static_cast<double>(crossings) / static_cast<double>(sound.samples.size()));
	}

	static int check_sound_bank()
	{
		const SoundId footsteps[7] = {SoundId::FOOTSTEP_GRASS, SoundId::FOOTSTEP_DIRT,
			SoundId::FOOTSTEP_STONE, SoundId::FOOTSTEP_SAND, SoundId::FOOTSTEP_SNOW,
			SoundId::FOOTSTEP_GRAVEL, SoundId::FOOTSTEP_WOOD};

		for (uint32_t index = 0; index < static_cast<uint32_t>(SoundId::COUNT); ++index)
		{
			const std::shared_ptr<const SoundBuffer> sound = SoundBank::get(static_cast<SoundId>(index));
			double energy = 0.0;
			float largest = 0.0f;

			if (!sound || sound->samples.size() < 4000U || sound->samples.size() > 90000U)
				return (fail("a sound is missing or has an odd length"));
			for (float sample : sound->samples)
			{
				if (!std::isfinite(sample))
					return (fail("a sound contains a non-finite sample"));
				largest = std::max(largest, std::fabs(sample));
				energy += static_cast<double>(sample) * static_cast<double>(sample);
			}
			if (largest > 0.801f || largest < 0.79f)
				return (fail("a sound is not normalised to about 0.8"));
			if (std::sqrt(energy / static_cast<double>(sound->samples.size())) < 0.01)
				return (fail("a sound is nearly silent"));
			if (std::fabs(sound->samples.front()) > 0.01f || std::fabs(sound->samples.back()) > 0.01f)
				return (fail("a sound starts or ends with a click"));
			/* The cache hands out the same buffer, and rebuilding gives the
			 * same samples. */
			if (SoundBank::get(static_cast<SoundId>(index)) != sound)
				return (fail("the sound bank rebuilds sounds it already has"));
			if (SoundBank::synthesize(static_cast<SoundId>(index))->samples != sound->samples)
				return (fail("a sound is not deterministic"));
		}
		/* The surfaces really sound different from one another. */
		for (int first = 0; first < 7; ++first)
			for (int second = first + 1; second < 7; ++second)
			{
				const std::shared_ptr<const SoundBuffer> a = SoundBank::get(footsteps[first]);
				const std::shared_ptr<const SoundBuffer> b = SoundBank::get(footsteps[second]);

				if (a->samples == b->samples)
					return (fail("two surfaces make the identical footstep"));
			}
		if (zero_crossing_rate(*SoundBank::get(SoundId::FOOTSTEP_DIRT))
			>= zero_crossing_rate(*SoundBank::get(SoundId::FOOTSTEP_STONE)))
			return (fail("a dirt step should be duller than a stone step"));
		if (SoundBank::get(SoundId::EXPLOSION)->samples.size()
			<= SoundBank::get(SoundId::FOOTSTEP_STONE)->samples.size() * 4U)
			return (fail("an explosion should be much longer than a step"));
		return (0);
	}

	static MovementSample walking(double speed, double seconds, bool on_ground = true)
	{
		MovementSample sample;

		sample.on_ground = on_ground;
		sample.in_water = false;
		sample.flying = false;
		sample.delta_seconds = seconds;
		sample.horizontal_distance = speed * seconds;
		sample.vertical_velocity = 0.0;
		return (sample);
	}

	/* Runs a movement for `seconds` and counts the events of one kind. */
	static int count_events(MovementSounds &sounds, const MovementSample &sample,
		double seconds, MovementSoundEvent kind)
	{
		MovementSoundEvent events[MovementSounds::MAXIMUM_EVENTS];
		int total = 0;

		for (double elapsed = 0.0; elapsed < seconds - 1e-9; elapsed += sample.delta_seconds)
		{
			const int32_t count = sounds.update(sample, events);

			for (int32_t index = 0; index < count; ++index)
				if (events[index] == kind)
					++total;
		}
		return (total);
	}

	static int check_movement_sounds()
	{
		MovementSounds sounds;
		MovementSample sample = walking(1.0, 1.0 / 60.0);
		int steps;

		/* The first sample is only the starting state. */
		sounds.update(sample, nullptr);
		/* Walking 1 block per second for 18 s: a step every 0.9 blocks. */
		steps = count_events(sounds, sample, 18.0, MovementSoundEvent::FOOTSTEP);
		if (steps < 19 || steps > 21)
			return (fail("walking does not make a step every stride"));
		/* Sprinting at 2 blocks per second steps twice as often. */
		sounds.reset();
		sample = walking(2.0, 1.0 / 60.0);
		sounds.update(sample, nullptr);
		steps = count_events(sounds, sample, 9.0, MovementSoundEvent::FOOTSTEP);
		if (steps < 19 || steps > 21)
			return (fail("sprinting does not step twice as fast"));
		/* Standing still, flying and falling make no steps. */
		sounds.reset();
		sample = walking(0.0, 1.0 / 60.0);
		sounds.update(sample, nullptr);
		if (count_events(sounds, sample, 5.0, MovementSoundEvent::FOOTSTEP) != 0)
			return (fail("standing still makes footsteps"));
		sample = walking(5.0, 1.0 / 60.0, false);
		if (count_events(sounds, sample, 5.0, MovementSoundEvent::FOOTSTEP) != 0)
			return (fail("moving through the air makes footsteps"));
		sample = walking(20.0, 1.0 / 60.0);
		sample.flying = true;
		if (count_events(sounds, sample, 5.0, MovementSoundEvent::FOOTSTEP) != 0)
			return (fail("flying makes footsteps"));
		/* A long fall lands with a thud, a hop with a step. */
		sounds.reset();
		sample = walking(0.0, 1.0 / 60.0);
		sounds.update(sample, nullptr);
		sample.on_ground = false;
		sample.vertical_velocity = -12.0;
		count_events(sounds, sample, 0.5, MovementSoundEvent::LANDING);
		sample.on_ground = true;
		sample.vertical_velocity = 0.0;
		if (count_events(sounds, sample, 1.0 / 60.0, MovementSoundEvent::LANDING) != 1)
			return (fail("a long fall does not land with a thud"));
		sample.on_ground = false;
		sample.vertical_velocity = -2.0;
		count_events(sounds, sample, 0.2, MovementSoundEvent::FOOTSTEP);
		sample.on_ground = true;
		sample.vertical_velocity = 0.0;
		if (count_events(sounds, sample, 1.0 / 60.0, MovementSoundEvent::FOOTSTEP) != 1)
			return (fail("a short hop does not land with a footstep"));
		/* Water: a splash in, a stroke about every 1.1 s while moving, a
		 * splash out, no footsteps while wading. */
		sounds.reset();
		sample = walking(0.0, 1.0 / 60.0);
		sounds.update(sample, nullptr);
		sample = walking(0.5, 1.0 / 60.0, false);
		sample.in_water = true;
		if (count_events(sounds, sample, 1.0 / 60.0, MovementSoundEvent::SPLASH_ENTER) != 1)
			return (fail("entering the water does not splash"));
		steps = count_events(sounds, sample, 11.0, MovementSoundEvent::SWIM_STROKE);
		if (steps < 9 || steps > 11)
			return (fail("swimming does not stroke about every 1.1 seconds"));
		sample = walking(0.0, 1.0 / 60.0, false);
		sample.in_water = true;
		if (count_events(sounds, sample, 5.0, MovementSoundEvent::SWIM_STROKE) != 0)
			return (fail("floating still makes strokes"));
		sample = walking(0.5, 1.0 / 60.0);
		if (count_events(sounds, sample, 1.0 / 60.0, MovementSoundEvent::SPLASH_EXIT) != 1)
			return (fail("leaving the water does not splash"));
		return (0);
	}

	static int check_game_audio_mapping()
	{
		if (GameAudio::footstep_for_block(VOXEL_GENERATOR_GRASS_BLOCK) != SoundId::FOOTSTEP_GRASS
			|| GameAudio::footstep_for_block(VOXEL_GENERATOR_DIRT_BLOCK) != SoundId::FOOTSTEP_DIRT
			|| GameAudio::footstep_for_block(VOXEL_GENERATOR_STONE_BLOCK) != SoundId::FOOTSTEP_STONE
			|| GameAudio::footstep_for_block(VOXEL_GENERATOR_SAND_BLOCK) != SoundId::FOOTSTEP_SAND
			|| GameAudio::footstep_for_block(VOXEL_GENERATOR_SNOW_BLOCK) != SoundId::FOOTSTEP_SNOW
			|| GameAudio::footstep_for_block(VOXEL_GENERATOR_GRAVEL_BLOCK) != SoundId::FOOTSTEP_GRAVEL
			|| GameAudio::footstep_for_block(VOXEL_GENERATOR_OAK_LOG_BLOCK) != SoundId::FOOTSTEP_WOOD
			|| GameAudio::footstep_for_block(VOXEL_GENERATOR_BEDROCK_BLOCK) != SoundId::FOOTSTEP_STONE)
			return (fail("a surface makes the wrong footstep"));
		if (GameAudio::sound_for_hostile_attack(true, static_cast<uint32_t>(EntityState::Kind::ZOMBIE), 3)
				!= SoundId::ZOMBIE_ATTACK
			|| GameAudio::sound_for_hostile_attack(true, static_cast<uint32_t>(EntityState::Kind::SKELETON), 2)
				!= SoundId::SKELETON_SHOT
			|| GameAudio::sound_for_hostile_attack(true, static_cast<uint32_t>(EntityState::Kind::SPIDER), 2)
				!= SoundId::SPIDER_HISS
			|| GameAudio::sound_for_hostile_attack(false, static_cast<uint32_t>(EntityState::Kind::CREEPER), 14)
				!= SoundId::EXPLOSION)
			return (fail("a hostile attack makes the wrong sound"));
		return (0);
	}

	static std::vector<float> render_music(uint32_t biome, uint32_t seed, int32_t frames,
		int32_t block)
	{
		MusicGenerator generator(biome, seed);
		std::vector<float> result(static_cast<std::size_t>(frames) * 2U);
		std::vector<float> piece(static_cast<std::size_t>(block) * 2U);

		for (int32_t done = 0; done < frames; done += block)
		{
			const int32_t count = std::min(block, frames - done);

			generator.render(piece.data(), count);
			for (int32_t index = 0; index < count * 2; ++index)
				result[static_cast<std::size_t>(done) * 2U + static_cast<std::size_t>(index)]
					= piece[static_cast<std::size_t>(index)];
		}
		return (result);
	}

	static double rms_of(const std::vector<float> &samples, std::size_t from, std::size_t to)
	{
		double energy = 0.0;

		for (std::size_t index = from; index < to && index < samples.size(); ++index)
			energy += static_cast<double>(samples[index]) * static_cast<double>(samples[index]);
		return (std::sqrt(energy / static_cast<double>(std::max<std::size_t>(1, to - from))));
	}

	static double crossing_rate_of(const std::vector<float> &samples)
	{
		std::size_t crossings = 0;
		std::size_t count = 0;

		for (std::size_t index = 2; index < samples.size(); index += 2)
		{
			if ((samples[index - 2] < 0.0f) != (samples[index] < 0.0f))
				++crossings;
			++count;
		}
		return (static_cast<double>(crossings) / static_cast<double>(std::max<std::size_t>(1, count)));
	}

	static int check_music_profiles()
	{
		for (uint32_t first = 0; first < MusicProfiles::COUNT; ++first)
		{
			const MusicProfile &a = MusicProfiles::for_biome(first);

			if (a.name == nullptr || a.scale_size < 5 || a.scale_size > 7
				|| a.tempo < 40.0 || a.tempo > 100.0 || a.density < 0.1 || a.density > 0.6)
				return (fail("a biome has an unreasonable music profile"));
			for (uint32_t second = first + 1; second < MusicProfiles::COUNT; ++second)
			{
				const MusicProfile &b = MusicProfiles::for_biome(second);
				bool same_scale = a.scale_size == b.scale_size;

				for (int32_t note = 0; note < a.scale_size && same_scale; ++note)
					same_scale = a.scale[note] == b.scale[note];
				if (a.root == b.root && same_scale && std::fabs(a.tempo - b.tempo) < 1.0)
					return (fail("two biomes share the same key, scale and tempo"));
			}
		}
		/* Custom biomes wrap onto the built-in profiles. */
		if (&MusicProfiles::for_biome(13) != &MusicProfiles::for_biome(3))
			return (fail("custom biomes do not reuse a profile"));
		return (0);
	}

	static int check_music_generator()
	{
		const int32_t rate = MusicGenerator::SAMPLE_RATE;

		for (uint32_t biome = 0; biome < MusicProfiles::COUNT; ++biome)
		{
			const std::vector<float> music = render_music(biome, 1U, rate * 12, 1000);
			float largest = 0.0f;

			for (float sample : music)
			{
				if (!std::isfinite(sample))
					return (fail("the music contains a non-finite sample"));
				largest = std::max(largest, std::fabs(sample));
			}
			if (largest > 1.2f)
				return (fail("the music is far too loud"));
			if (rms_of(music, 0U, music.size()) < 0.004 || rms_of(music, 0U, music.size()) > 0.4)
				return (fail("the music is silent or far too loud on average"));
			if (rms_of(music, static_cast<std::size_t>(rate) * 2U * 8U,
					static_cast<std::size_t>(rate) * 2U * 12U) < 0.002)
				return (fail("the music dies away"));
		}
		/* The same music whatever size of blocks the audio is pulled in. */
		for (uint32_t biome = 0; biome < 10; biome += 3)
		{
			const std::vector<float> first = render_music(biome, 7U, rate * 3, 1024);
			const std::vector<float> second = render_music(biome, 7U, rate * 3, 331);
			float worst = 0.0f;

			for (std::size_t index = 0; index < first.size(); ++index)
				worst = std::max(worst, std::fabs(first[index] - second[index]));
			if (worst > 1e-5f)
				return (fail("the music depends on the block size"));
		}
		/* Seeds vary the performance; the biome sets its character. */
		if (render_music(2U, 1U, rate, 1000) != render_music(2U, 1U, rate, 1000))
			return (fail("the music is not deterministic"));
		if (render_music(2U, 1U, rate, 1000) == render_music(2U, 2U, rate, 1000))
			return (fail("a different seed plays the same music"));
		/* High bells over snow against deep pads in the mountains. */
		if (crossing_rate_of(render_music(3U, 1U, rate * 40, 4000))
			<= crossing_rate_of(render_music(4U, 1U, rate * 40, 4000)) * 1.3)
			return (fail("snow music is not brighter than mountain music"));
		/* A busy savanna plays far more notes than the slow mountains. */
		{
			MusicGenerator busy(8U, 1U);
			MusicGenerator slow(4U, 1U);
			std::vector<float> scratch(2000);

			for (int block = 0; block < 60 * rate / 1000; ++block)
			{
				busy.render(scratch.data(), 1000);
				slow.render(scratch.data(), 1000);
			}
			if (busy.notes_started() < slow.notes_started() * 3U / 2U)
				return (fail("the savanna is not busier than the mountains"));
		}
		return (0);
	}

	static int check_music_engine()
	{
		const int32_t rate = MusicGenerator::SAMPLE_RATE;
		MusicEngine engine;
		std::vector<float> out(static_cast<std::size_t>(rate) * 2U);
		float previous_left = 0.0f;
		float largest_step = 0.0f;

		if (engine.playing() || engine.generator_count() != 0U)
			return (fail("the music plays before anyone is anywhere"));
		/* The first music starts at once and fades in from silence. */
		engine.update(0.05, 3U);
		if (!engine.playing() || engine.playing_biome() != 3U || engine.current_gain() > 0.01f)
			return (fail("the first music does not start silent"));
		for (int second = 0; second < 5; ++second)
		{
			std::fill(out.begin(), out.end(), 0.0f);
			engine.render_add(out.data(), rate);
		}
		if (engine.crossfading() || engine.generator_count() != 1U || engine.current_gain() < 0.999f)
			return (fail("the music does not settle after fading in"));
		/* A short visit to another biome changes nothing. */
		for (int step = 0; step < 20; ++step)
			engine.update(0.05, 5U);
		if (engine.playing_biome() != 3U || engine.crossfading())
			return (fail("a brief visit already changed the music"));
		/* Walking back home forgets the visit. */
		engine.update(0.05, 3U);
		/* Flapping at a border never settles on either side. */
		for (int step = 0; step < 40; ++step)
			engine.update(0.5, (step % 2) == 0 ? 5U : 6U);
		if (engine.playing_biome() != 3U || engine.crossfading())
			return (fail("music flaps between biomes at a border"));
		/* Staying put changes the music, with a crossfade. */
		for (int step = 0; step < 40; ++step)
			engine.update(0.05, 5U);
		if (!engine.crossfading() || engine.generator_count() != 2U
			|| engine.playing_biome() != 5U)
			return (fail("staying in a new biome does not start a crossfade"));
		if (engine.current_gain() > 0.01f || engine.previous_gain() < 0.99f)
			return (fail("a crossfade does not start from the old music"));
		for (int block = 0; block < 5; ++block)
		{
			std::fill(out.begin(), out.end(), 0.0f);
			engine.render_add(out.data(), rate / 2);
			if (block == 2)
			{
				const float in_gain = engine.current_gain();
				const float out_gain = engine.previous_gain();

				if (std::fabs(in_gain * in_gain + out_gain * out_gain - 1.0f) > 0.01f
					|| in_gain < 0.4f || in_gain > 0.9f)
					return (fail("a crossfade is not equal-power"));
				/* Another change waits for this crossfade to end. */
				engine.update(3.0, 8U);
				if (engine.playing_biome() != 5U)
					return (fail("a crossfade is interrupted by a new biome"));
			}
			for (int32_t frame = 0; frame < rate / 2; ++frame)
			{
				const float left = out[static_cast<std::size_t>(frame) * 2U];

				if (!std::isfinite(left))
					return (fail("the crossfade produced a non-finite sample"));
				largest_step = std::max(largest_step, std::fabs(left - previous_left));
				previous_left = left;
			}
		}
		if (largest_step > 0.1f)
			return (fail("the crossfade clicks"));
		for (int block = 0; block < 2; ++block)
		{
			std::fill(out.begin(), out.end(), 0.0f);
			engine.render_add(out.data(), rate);
		}
		if (engine.crossfading() || engine.generator_count() != 1U || engine.playing_biome() != 5U)
			return (fail("the old music is not released after the crossfade"));
		/* Through the audio system: audible, and silent at zero volume. */
		{
			AudioSystem audio;
			std::vector<int16_t> frames(4096);
			double energy = 0.0;

			audio.initialize(false);
			audio.update_music(0.1, 7U);
			for (int block = 0; block < 40; ++block)
				audio.render(frames.data(), 2048);
			for (std::size_t index = 0; index < frames.size(); ++index)
				energy += static_cast<double>(frames[index]) * static_cast<double>(frames[index]);
			if (!audio.music_playing() || audio.music_biome() != 7U || energy < 1000.0)
				return (fail("the audio system does not play the music"));
			audio.set_master_volume(0.0f);
			audio.render(frames.data(), 2048);
			for (std::size_t index = 0; index < frames.size(); ++index)
				if (frames[index] != 0)
					return (fail("the master volume does not silence the music"));
			audio.stop_music();
			if (audio.music_playing())
				return (fail("stop_music leaves the music playing"));
		}
		return (0);
	}
}

int AudioValidator::validate() const
{
	if (check_mixer() != 0 || check_spatial() != 0 || check_system() != 0
		|| check_sound_bank() != 0 || check_movement_sounds() != 0
		|| check_game_audio_mapping() != 0 || check_music_profiles() != 0
		|| check_music_generator() != 0 || check_music_engine() != 0)
		return (1);
	std::printf("audio: ok mixing, looping, panning, glide, voice limit, "
		"distance volume, listener panning, sound effects, footsteps, swimming, biome music, crossfade\n");
	return (0);
}
