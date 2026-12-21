#ifndef MUSIC_HPP
# define MUSIC_HPP

# include <cstddef>
# include <cstdint>
# include <memory>
# include <vector>

/*
 * Ambient music made up on the fly, so the repository carries no recordings.
 * Each biome has its own musical character (key, scale, tempo, how busy it
 * is, and the instrument: plucks, bells or slow pads). A MusicGenerator
 * plays one biome's music, deterministically; the MusicEngine follows the
 * player and crossfades between biomes.
 */
struct MusicProfile
{
	const char *name;
	/* MIDI note of the tonic, and the scale as semitone offsets from it. */
	int32_t root;
	int32_t scale[7];
	int32_t scale_size;
	double tempo;
	/* Chance of a melody note on each eighth note. */
	double density;
	/* MIDI note around which the melody wanders. */
	int32_t melody_register;
	/* 0 pluck, 1 bell, 2 pad. */
	int32_t melody_shape;
	float pad_level;
	bool drone;
	float echo;
};

class MusicProfiles
{
  public:
	static constexpr uint32_t COUNT = 10U;

	/* Biomes beyond the built-in ten (custom worlds) reuse the profiles. */
	static const MusicProfile &for_biome(uint32_t biome);
};

class MusicGenerator
{
  public:
	static constexpr int32_t SAMPLE_RATE = 44100;

	MusicGenerator(uint32_t biome, uint32_t seed);
	MusicGenerator(const MusicGenerator &other);
	~MusicGenerator();
	MusicGenerator &operator=(const MusicGenerator &other);

	/* Writes `frames` stereo frames (interleaved, replacing the content). The
	 * result is the same whatever block sizes the audio is pulled in. */
	void render(float *stereo, int32_t frames);
	uint32_t biome() const;
	uint32_t notes_started() const;

  private:
	struct Note
	{
		double frequency;
		double phase;
		double age;
		double duration;
		float level;
		int32_t shape;
		float pan;
		double attack;
		double release;
	};

	const MusicProfile *_profile;
	uint32_t _biome;
	uint32_t _random;
	std::vector<Note> _notes;
	int32_t _countdown;
	int32_t _step;
	int32_t _degree;
	uint32_t _notes_started;
	uint64_t _frames_rendered;
	std::vector<float> _echo_left;
	std::vector<float> _echo_right;
	std::size_t _echo_position;

	float next_random();
	double frequency_of(int32_t scale_degree, int32_t octave_offset) const;
	void start_note(double frequency, double duration, float level, int32_t shape,
		double attack, double release);
	void on_step();
	float voice(Note &note);
};

class MusicEngine
{
  public:
	static constexpr double CROSSFADE_SECONDS = 4.0;
	/* A biome must hold for this long before the music follows. */
	static constexpr double DWELL_SECONDS = 1.5;
	static constexpr float VOLUME = 0.3f;

	MusicEngine();
	MusicEngine(const MusicEngine &other);
	~MusicEngine();
	MusicEngine &operator=(const MusicEngine &other);

	void reset();
	/* Game thread: the biome the player stands in. */
	void update(double delta_seconds, uint32_t biome);
	/* Audio thread: adds the music to `stereo`. */
	void render_add(float *stereo, int32_t frames);

	bool playing() const;
	uint32_t playing_biome() const;
	std::size_t generator_count() const;
	/* Gains of the newest and the outgoing music (equal-power: their squares
	 * add up to one while a crossfade runs). */
	float current_gain() const;
	float previous_gain() const;
	bool crossfading() const;

  private:
	std::unique_ptr<MusicGenerator> _current;
	std::unique_ptr<MusicGenerator> _previous;
	/* 0 when the newest music starts, 1 once it has fully replaced the old. */
	double _fade;
	uint32_t _candidate;
	double _candidate_time;
	bool _has_candidate;
	uint32_t _switches;
	std::vector<float> _current_buffer;
	std::vector<float> _previous_buffer;
};

#endif
