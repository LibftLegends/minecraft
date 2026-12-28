#include "../../src/validators/StereoValidator.hpp"
#include "../../src/audio/AudioMixer.hpp"
#include "../../src/audio/AudioSystem.hpp"
#include "../../src/audio/GameAudio.hpp"
#include "../../src/audio/SoundBank.hpp"
#include "../../src/audio/SpatialAudio.hpp"
#include "../../src/coordinates/WorldCoordinates.hpp"
#include "../../src/world/World.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

StereoValidator::StereoValidator()
{
}

StereoValidator::StereoValidator(const StereoValidator &other)
	: IValidator(other)
{
	*this = other;
}

StereoValidator::~StereoValidator()
{
}

StereoValidator &StereoValidator::operator=(const StereoValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	static int fail(const char *message)
	{
		std::fprintf(stderr, "stereo: %s\n", message);
		return (1);
	}

	static bool nearly_equal(double left, double right, double tolerance)
	{
		return (std::fabs(left - right) <= tolerance);
	}

	/* A click followed by silence, and a burst of noise. */
	static std::shared_ptr<const SoundBuffer> click_sound()
	{
		std::shared_ptr<SoundBuffer> sound = std::make_shared<SoundBuffer>();

		sound->samples.assign(2000U, 0.0f);
		sound->samples[100] = 1.0f;
		return (sound);
	}

	static std::shared_ptr<const SoundBuffer> noise_sound()
	{
		std::shared_ptr<SoundBuffer> sound = std::make_shared<SoundBuffer>();
		uint32_t state = 12345U;

		sound->samples.resize(8000U);
		for (float &sample : sound->samples)
		{
			state = state * 1664525U + 1013904223U;
			sample = static_cast<float>(state >> 8) / 8388608.0f - 1.0f;
		}
		return (sound);
	}

	static std::size_t peak_index(const std::vector<float> &stereo, int32_t channel)
	{
		std::size_t best = 0U;
		float best_value = 0.0f;

		for (std::size_t frame = 0U; frame < stereo.size() / 2U; ++frame)
		{
			const float value = std::fabs(stereo[frame * 2U
				+ static_cast<std::size_t>(channel)]);

			if (value > best_value)
			{
				best_value = value;
				best = frame;
			}
		}
		return (best);
	}

	/* How much of a channel's energy is in the fast changes (the highs):
	 * energy of the first difference over energy of the signal. */
	static double brightness(const std::vector<float> &stereo, int32_t channel)
	{
		double signal = 0.0;
		double change = 0.0;
		float previous = 0.0f;

		for (std::size_t frame = 0U; frame < stereo.size() / 2U; ++frame)
		{
			const float value = stereo[frame * 2U
				+ static_cast<std::size_t>(channel)];

			signal += static_cast<double>(value) * value;
			change += static_cast<double>(value - previous) * (value - previous);
			previous = value;
		}
		return (signal > 0.0 ? change / signal : 0.0);
	}

	static double energy(const std::vector<float> &stereo, int32_t channel)
	{
		double total = 0.0;

		for (std::size_t frame = 0U; frame < stereo.size() / 2U; ++frame)
		{
			const float value = stereo[frame * 2U
				+ static_cast<std::size_t>(channel)];

			total += static_cast<double>(value) * value;
		}
		return (total);
	}

	static int check_maths()
	{
		ListenerState listener = {0.0, 0.0, 0.0, 0.0};
		SpatialResult right;
		SpatialResult left;
		SpatialResult ahead;
		SpatialResult behind;
		SpatialResult near_source;
		SpatialResult far_source;
		SpatialResult open;
		SpatialResult blocked;

		if (!nearly_equal(SpatialAudio::interaural_delay(0.0f), 0.0, 1.0e-9)
			|| !nearly_equal(SpatialAudio::interaural_delay(1.0f), 0.00066, 0.00004)
			|| !nearly_equal(SpatialAudio::interaural_delay(-1.0f), -0.00066, 0.00004)
			|| SpatialAudio::interaural_delay(0.5f) >= SpatialAudio::interaural_delay(1.0f)
			|| SpatialAudio::interaural_delay(0.5f) <= 0.0f)
			return (fail("the delay between the ears is about 0.66 ms at the "
					"side and grows with the angle"));
		if (!nearly_equal(SpatialAudio::cutoff_for_darkness(0.0f), 18000.0, 1.0)
			|| !nearly_equal(SpatialAudio::cutoff_for_darkness(1.0f), 700.0, 1.0)
			|| SpatialAudio::cutoff_for_darkness(0.5f)
				>= SpatialAudio::cutoff_for_darkness(0.2f))
			return (fail("darker sounds are filtered harder"));
		/* Yaw 0 faces +z, and the listener's right is +x. */
		right = SpatialAudio::compute(listener, 8.0, 0.0, 0.0);
		left = SpatialAudio::compute(listener, -8.0, 0.0, 0.0);
		if (!(right.delay_left > 0.0003f) || !nearly_equal(right.delay_right, 0.0, 1.0e-9)
			|| !(left.delay_right > 0.0003f) || !nearly_equal(left.delay_left, 0.0, 1.0e-9)
			|| !nearly_equal(right.delay_left, left.delay_right, 1.0e-6)
			|| right.pan <= 0.9f || left.pan >= -0.9f)
			return (fail("a sound on the right reaches the left ear later"));
		ahead = SpatialAudio::compute(listener, 0.0, 0.0, 10.0);
		behind = SpatialAudio::compute(listener, 0.0, 0.0, -10.0);
		if (!nearly_equal(ahead.front, 1.0, 1.0e-6) || !nearly_equal(behind.front, -1.0, 1.0e-6)
			|| !nearly_equal(ahead.delay_left, 0.0, 1.0e-9) || !nearly_equal(ahead.delay_right, 0.0, 1.0e-9)
			|| !(behind.gain < ahead.gain * 0.9f)
			|| !(behind.darkness > ahead.darkness))
			return (fail("sounds behind are quieter and duller"));
		near_source = SpatialAudio::compute(listener, 0.0, 0.0, 5.0);
		far_source = SpatialAudio::compute(listener, 0.0, 0.0, 40.0);
		if (!nearly_equal(near_source.darkness, 0.0, 1.0e-9) || !(far_source.darkness > 0.3f)
			|| far_source.darkness > 1.0f)
			return (fail("distant sounds lose their highs, near ones do not"));
		listener.yaw = 1.5707963267948966;
		right = SpatialAudio::compute(listener, 0.0, 0.0, -8.0);
		if (!(right.pan > 0.9f) || !(right.delay_left > 0.0003f))
			return (fail("turning the head turns the stereo image"));
		listener.yaw = 0.0;
		open = SpatialAudio::compute_occluded(listener, 0.0, 0.0, 6.0, 0.0f);
		blocked = SpatialAudio::compute_occluded(listener, 0.0, 0.0, 6.0, 1.0f);
		if (!nearly_equal(open.gain, SpatialAudio::compute(listener, 0.0, 0.0, 6.0).gain,
				1.0e-6) || !(blocked.gain < open.gain * 0.6f)
			|| !(blocked.darkness > open.darkness + 0.5f)
			|| blocked.darkness > 1.0f
			|| !nearly_equal(SpatialAudio::compute_occluded(listener, 0.0, 0.0, 6.0, 5.0f).gain,
				blocked.gain, 1.0e-9))
			return (fail("rock in the way makes a sound quieter and duller"));
		return (0);
	}

	static std::vector<float> render_voice(float pan, float front, float darkness,
		float delay_left, float delay_right, bool binaural,
		std::shared_ptr<const SoundBuffer> sound)
	{
		AudioMixer mixer;
		AudioMixer::VoiceParameters parameters;
		std::vector<float> stereo(2U * 1000U);

		parameters.gain = 1.0f;
		parameters.pan = pan;
		parameters.pitch = 1.0f;
		parameters.loop = false;
		parameters.binaural = binaural;
		parameters.front = front;
		parameters.darkness = darkness;
		parameters.delay_left = delay_left;
		parameters.delay_right = delay_right;
		(void)mixer.play(sound, parameters);
		mixer.render(stereo.data(), 1000);
		return (stereo);
	}

	static int check_mixer()
	{
		const float full = SpatialAudio::interaural_delay(1.0f);
		const std::size_t expected = static_cast<std::size_t>(std::lround(
			full * static_cast<float>(AudioMixer::SAMPLE_RATE)));
		std::vector<float> plain = render_voice(1.0f, 1.0f, 0.0f, 0.0f, 0.0f,
			false, click_sound());
		std::vector<float> heard = render_voice(0.9f, 1.0f, 0.0f, full, 0.0f,
			true, click_sound());
		std::vector<float> mirrored = render_voice(-0.9f, 1.0f, 0.0f, 0.0f, full,
			true, click_sound());

		/* Without ear cues both channels hear the click at the same moment. */
		if (peak_index(plain, 0) != peak_index(plain, 1) || peak_index(plain, 1) != 100U)
			return (fail("a plain voice reaches both channels together"));
		/* With them the far ear (left, for a source on the right) is late by
		 * the interaural delay, and the near ear is on time. */
		if (peak_index(heard, 1) != 100U || peak_index(heard, 0) < 100U + expected - 1U
			|| peak_index(heard, 0) > 100U + expected + 1U)
			return (fail("the far ear hears the click about 29 samples late"));
		if (peak_index(mirrored, 0) != 100U || peak_index(mirrored, 1) < 100U + expected
			- 1U)
			return (fail("a source on the left is heard by the left ear first"));
		/* The far ear is also duller. */
		{
			std::vector<float> noisy = render_voice(0.9f, 1.0f, 0.0f, full, 0.0f,
				true, noise_sound());
			std::vector<float> flat = render_voice(1.0f, 1.0f, 0.0f, 0.0f, 0.0f,
				false, noise_sound());

			if (!(brightness(noisy, 0) < brightness(noisy, 1) * 0.8)
				|| !nearly_equal(brightness(flat, 0), brightness(flat, 1), 0.05))
				return (fail("the far ear hears fewer highs than the near one"));
		}
		/* A dark voice is dull in both ears, a clear one is not. */
		{
			std::vector<float> clear = render_voice(0.0f, 1.0f, 0.0f, 0.0f, 0.0f,
				true, noise_sound());
			std::vector<float> dull = render_voice(0.0f, 1.0f, 0.9f, 0.0f, 0.0f,
				true, noise_sound());

			if (!(brightness(dull, 0) < brightness(clear, 0) * 0.3)
				|| !(brightness(dull, 1) < brightness(clear, 1) * 0.3)
				|| !nearly_equal(brightness(clear, 0), brightness(clear, 1), 0.02))
				return (fail("darkness takes the highs from both ears"));
			if (energy(dull, 0) > energy(clear, 0) * 1.05)
				return (fail("filtering never adds energy"));
		}
		/* The sum stays sane. */
		for (float sample : heard)
			if (!(std::fabs(sample) <= 1.5f))
				return (fail("the output stays in range"));
		return (0);
	}

	static std::vector<float> render_system(AudioSystem &audio, double x, double y,
		double z, float occlusion)
	{
		std::vector<int16_t> pcm(2U * 9000U);
		std::vector<float> stereo(pcm.size());

		(void)audio.play_at(noise_sound(), x, y, z, 1.0f, 1.0f, occlusion);
		audio.render(pcm.data(), 9000);
		for (std::size_t index = 0U; index < pcm.size(); ++index)
			stereo[index] = static_cast<float>(pcm[index]) / 32768.0f;
		return (stereo);
	}

	static int check_system()
	{
		AudioSystem audio;
		ListenerState listener = {0.0, 0.0, 0.0, 0.0};

		if (audio.initialize(false) != FT_ERR_SUCCESS)
			return (fail("the audio system starts without a device"));
		audio.set_listener(listener);
		/* The same noise, at the same distance, from four sides. */
		const std::vector<float> from_right = render_system(audio, 6.0, 0.0, 0.0,
			0.0f);
		const std::vector<float> from_left = render_system(audio, -6.0, 0.0, 0.0,
			0.0f);
		const std::vector<float> ahead = render_system(audio, 0.0, 0.0, 6.0, 0.0f);
		const std::vector<float> behind = render_system(audio, 0.0, 0.0, -6.0,
			0.0f);
		const std::vector<float> through_rock = render_system(audio, 0.0, 0.0, 6.0,
			1.0f);

		if (!(energy(from_right, 1) > energy(from_right, 0) * 1.5)
			|| !(energy(from_left, 0) > energy(from_left, 1) * 1.5))
			return (fail("a sound is louder in the ear it is nearer to"));
		if (!(brightness(from_right, 0) < brightness(from_right, 1) * 0.9))
			return (fail("the far ear of a real sound is duller"));
		if (!nearly_equal(energy(ahead, 0), energy(ahead, 1), energy(ahead, 0) * 0.05)
			|| !nearly_equal(brightness(ahead, 0), brightness(ahead, 1), 0.02))
			return (fail("a sound straight ahead is the same in both ears"));
		if (!(energy(behind, 0) + energy(behind, 1)
				< (energy(ahead, 0) + energy(ahead, 1)) * 0.85)
			|| !(brightness(behind, 0) < brightness(ahead, 0)))
			return (fail("behind is quieter and duller than ahead"));
		if (!(energy(through_rock, 0) + energy(through_rock, 1)
				< (energy(ahead, 0) + energy(ahead, 1)) * 0.5)
			|| !(brightness(through_rock, 0) < brightness(ahead, 0) * 0.5))
			return (fail("a sound through rock is quieter and duller"));
		audio.shutdown();
		return (0);
	}

	static bool load_arena(World &world, double x, double z)
	{
		const std::chrono::steady_clock::time_point deadline =
			std::chrono::steady_clock::now() + std::chrono::seconds(60);
		const int32_t chunk_x = WorldCoordinates::floor_divide(
			static_cast<int32_t>(std::floor(x)), GAME_VOXEL_CHUNK_WIDTH);
		const int32_t chunk_z = WorldCoordinates::floor_divide(
			static_cast<int32_t>(std::floor(z)), GAME_VOXEL_CHUNK_DEPTH);

		while (std::chrono::steady_clock::now() < deadline)
		{
			bool ready = true;

			if (world.update_around(x, z, 0, 96) != FT_ERR_SUCCESS)
				return (false);
			for (int32_t dz = -2; dz <= 2 && ready; ++dz)
				for (int32_t dx = -2; dx <= 2 && ready; ++dx)
				{
					const WorldChunk *chunk = world.find_chunk(chunk_x + dx,
						chunk_z + dz);

					if (chunk == nullptr || !chunk->initialized)
						ready = false;
				}
			if (ready)
				return (true);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		return (false);
	}

	static int check_occlusion_and_mobs()
	{
		std::unique_ptr<World> world(new (std::nothrow) World());
		AudioSystem audio;
		GameAudio game_audio;
		ListenerState listener = {0.5, 0.0, 0.5, 0.0};
		double top = 0.0;

		if (!world || world->initialize("integration-seed") != FT_ERR_SUCCESS
			|| audio.initialize(false) != FT_ERR_SUCCESS)
			return (fail("the occlusion world did not start"));
		if (!load_arena(*world, 0.5, 0.5) || !world->surface_top_at(0, 0, &top))
			return (fail("the occlusion arena did not load"));
		listener.y = std::floor(top) + 1.5;
		audio.set_listener(listener);
		game_audio.bind(&audio);
		if (!nearly_equal(game_audio.occlusion_to(0.5, listener.y, 0.5), 0.0, 1.0e-9))
			return (fail("no world, no occlusion... and none at the listener"));
		game_audio.bind_world(world.get());
		if (!nearly_equal(game_audio.occlusion_to(0.5, listener.y + 10.0, 0.5), 0.0, 1.0e-9))
			return (fail("a sound above in the open air is not muffled"));
		if (!(game_audio.occlusion_to(0.5, listener.y - 9.0, 0.5) >= 0.99f))
			return (fail("a sound deep underground is muffled by the ground"));
		if (!(game_audio.occlusion_to(0.5, listener.y - 6.0, 0.5) > 0.5f)
			|| !(game_audio.occlusion_to(0.5, listener.y - 6.0, 0.5)
				< game_audio.occlusion_to(0.5, listener.y - 9.0, 0.5) + 0.001f))
			return (fail("muffling grows with the rock in the way"));
		/* Mob sounds come from where the mob is. */
		{
			const std::size_t before = audio.active_voices();

			game_audio.mob_ambient(static_cast<uint32_t>(EntityState::Kind::ZOMBIE),
				4.5, std::floor(top), 0.5);
			game_audio.creeper_fuse(0.5, std::floor(top), 5.5);
			game_audio.mob_ambient(static_cast<uint32_t>(EntityState::Kind::SPIDER),
				-4.5, std::floor(top), 0.5);
			game_audio.mob_ambient(static_cast<uint32_t>(EntityState::Kind::COW),
				2.5, std::floor(top), 0.5);
			if (audio.active_voices() != before + 3U)
				return (fail("zombies, spiders and creepers make their own "
						"sounds and cows do not"));
		}
		audio.shutdown();
		world->destroy();
		return (0);
	}
}

int StereoValidator::validate() const
{
	int status = check_maths();

	if (status == 0)
		status = check_mixer();
	if (status == 0)
		status = check_system();
	if (status == 0)
		status = check_occlusion_and_mobs();
	if (status == 0)
		std::printf("stereo: ear delay, head shadow, rear and distance, rock "
			"in the way and mob sounds ok\n");
	return (status);
}
