#include "Music.hpp"
#include <algorithm>
#include <cmath>

namespace
{
	static const double TWO_PI = 6.283185307179586;

	static const MusicProfile PROFILES[MusicProfiles::COUNT] = {
		/* name, root, scale, size, tempo, density, register, shape, pad, drone, echo */
		{"plains", 60, {0, 2, 4, 7, 9, 0, 0}, 5, 72.0, 0.30, 72, 0, 0.22f, false, 0.25f},
		{"hills", 62, {0, 2, 4, 6, 7, 9, 11}, 7, 66.0, 0.28, 74, 0, 0.25f, false, 0.30f},
		{"desert", 64, {0, 1, 4, 5, 7, 8, 10}, 7, 58.0, 0.22, 64, 0, 0.12f, true, 0.20f},
		{"snow", 57, {0, 3, 5, 7, 10, 0, 0}, 5, 50.0, 0.18, 81, 1, 0.15f, false, 0.45f},
		{"mountains", 50, {0, 2, 3, 5, 7, 9, 10}, 7, 46.0, 0.16, 62, 2, 0.35f, true, 0.40f},
		{"canyon", 55, {0, 2, 4, 5, 7, 9, 10}, 7, 64.0, 0.32, 67, 0, 0.18f, true, 0.30f},
		{"swamp", 48, {0, 1, 3, 5, 6, 8, 10}, 7, 54.0, 0.20, 60, 2, 0.30f, true, 0.40f},
		{"sequoia forest", 53, {0, 2, 4, 5, 7, 9, 0}, 6, 58.0, 0.24, 69, 2, 0.30f, false, 0.35f},
		{"savanna", 57, {0, 2, 4, 7, 9, 0, 0}, 5, 84.0, 0.45, 69, 0, 0.14f, true, 0.20f},
		{"island", 58, {0, 2, 4, 7, 9, 0, 0}, 5, 92.0, 0.40, 79, 1, 0.16f, false, 0.30f}
	};

	static const int32_t SHAPE_PLUCK = 0;
	static const int32_t SHAPE_BELL = 1;
	static const int32_t SHAPE_PAD = 2;
	static const int32_t SHAPE_DRONE = 3;

	static double midi_to_frequency(double midi)
	{
		return (440.0 * std::pow(2.0, (midi - 69.0) / 12.0));
	}
}

const MusicProfile &MusicProfiles::for_biome(uint32_t biome)
{
	return (PROFILES[biome % COUNT]);
}

MusicGenerator::MusicGenerator(uint32_t biome, uint32_t seed)
	: _profile(&MusicProfiles::for_biome(biome)), _biome(biome),
	_random(seed * 2654435761U + biome * 40503U + 1U), _countdown(0), _step(0),
	_degree(0), _notes_started(0U), _frames_rendered(0U), _echo_left(static_cast<std::size_t>(
			0.29 * SAMPLE_RATE), 0.0f), _echo_right(static_cast<std::size_t>(
			0.37 * SAMPLE_RATE), 0.0f), _echo_position(0U)
{
	_degree = _profile->scale_size;
}

MusicGenerator::MusicGenerator(const MusicGenerator &other)
	: _profile(other._profile), _biome(other._biome), _random(other._random),
	_notes(other._notes), _countdown(other._countdown), _step(other._step),
	_degree(other._degree), _notes_started(other._notes_started),
	_frames_rendered(other._frames_rendered), _echo_left(other._echo_left), _echo_right(other._echo_right),
	_echo_position(other._echo_position)
{
}

MusicGenerator::~MusicGenerator()
{
}

MusicGenerator &MusicGenerator::operator=(const MusicGenerator &other)
{
	if (this != &other)
	{
		_profile = other._profile;
		_biome = other._biome;
		_random = other._random;
		_notes = other._notes;
		_countdown = other._countdown;
		_step = other._step;
		_degree = other._degree;
		_notes_started = other._notes_started;
		_frames_rendered = other._frames_rendered;
		_echo_left = other._echo_left;
		_echo_right = other._echo_right;
		_echo_position = other._echo_position;
	}
	return (*this);
}

uint32_t MusicGenerator::biome() const
{
	return (_biome);
}

uint32_t MusicGenerator::notes_started() const
{
	return (_notes_started);
}

float MusicGenerator::next_random()
{
	_random = _random * 1664525U + 1013904223U;
	return (static_cast<float>((_random >> 8) & 0xFFFFFFU) / 16777215.0f);
}

/* Frequency of a degree of the profile's scale; degrees run past the scale
 * size into the next octave (and below zero into the previous). */
double MusicGenerator::frequency_of(int32_t scale_degree, int32_t octave_offset) const
{
	const int32_t size = _profile->scale_size;
	int32_t octave = scale_degree / size;
	int32_t index = scale_degree % size;

	if (index < 0)
	{
		index += size;
		octave -= 1;
	}
	/* The tonic in the octave of the melody register. */
	const int32_t base = _profile->root
		+ ((_profile->melody_register - _profile->root) / 12) * 12;

	return (midi_to_frequency(static_cast<double>(base + _profile->scale[index]
				+ (octave + octave_offset) * 12)));
}

void MusicGenerator::start_note(double frequency, double duration, float level,
	int32_t shape, double attack, double release)
{
	Note note;

	if (_notes.size() >= 24U)
		return ;
	note.frequency = frequency;
	note.phase = static_cast<double>(next_random()) * TWO_PI;
	note.age = 0.0;
	note.duration = duration;
	note.level = level;
	note.shape = shape;
	note.pan = (next_random() - 0.5f) * 1.0f;
	note.attack = attack;
	note.release = release;
	_notes.push_back(note);
	++_notes_started;
}

/* One eighth note of the piece. */
void MusicGenerator::on_step()
{
	const double step_seconds = 60.0 / _profile->tempo * 0.5;
	const int32_t size = _profile->scale_size;

	/* A new chord every four beats: pad notes on three scale degrees. */
	if (_step % 8 == 0)
	{
		const int32_t chord_root = static_cast<int32_t>(next_random() * static_cast<float>(size));
		const double length = step_seconds * 9.0;

		for (int32_t voice_index = 0; voice_index < 3; ++voice_index)
			start_note(frequency_of(chord_root + voice_index * 2 - size, 0),
				length, _profile->pad_level * 0.55f, SHAPE_PAD, 1.2, 1.6);
	}
	if (_profile->drone && _step % 16 == 0)
		start_note(midi_to_frequency(static_cast<double>(_profile->root) - 12.0),
			step_seconds * 17.0, _profile->pad_level * 0.9f, SHAPE_DRONE, 2.0, 2.0);
	/* A melody note, now and then, by a small random walk over the scale. */
	if (static_cast<double>(next_random()) < _profile->density)
	{
		const float move = next_random();

		if (move < 0.35f)
			_degree -= 1;
		else if (move < 0.7f)
			_degree += 1;
		else if (move < 0.85f)
			_degree += 2;
		else
			_degree -= 2;
		_degree = std::max(0, std::min(_degree, size * 2));
		if (_profile->melody_shape == SHAPE_BELL)
			start_note(frequency_of(_degree, 0), step_seconds * 6.0, 0.28f, SHAPE_BELL, 0.002, 0.2);
		else if (_profile->melody_shape == SHAPE_PAD)
			start_note(frequency_of(_degree, 0), step_seconds * 5.0, 0.2f, SHAPE_PAD, 0.5, 0.8);
		else
			start_note(frequency_of(_degree, 0), step_seconds * 3.0, 0.3f, SHAPE_PLUCK, 0.004, 0.25);
	}
	++_step;
}

float MusicGenerator::voice(Note &note)
{
	const double age = note.age;
	double envelope;
	double value;

	if (age < note.attack)
		envelope = age / note.attack;
	else
		envelope = 1.0;
	if (note.shape == SHAPE_PLUCK)
		envelope *= std::exp(-age * 3.2);
	else if (note.shape == SHAPE_BELL)
		envelope *= std::exp(-age * 1.1);
	else if (age > note.duration)
		envelope *= std::max(0.0, 1.0 - (age - note.duration) / note.release);
	if (note.shape == SHAPE_PLUCK)
		value = std::sin(note.phase) + 0.45 * std::sin(2.0 * note.phase) * std::exp(-age * 6.0)
			+ 0.2 * std::sin(3.0 * note.phase) * std::exp(-age * 10.0);
	else if (note.shape == SHAPE_BELL)
		value = std::sin(note.phase) + 0.5 * std::sin(2.756 * note.phase) * std::exp(-age * 1.4)
			+ 0.25 * std::sin(5.404 * note.phase) * std::exp(-age * 2.8)
			+ 0.12 * std::sin(8.933 * note.phase) * std::exp(-age * 5.0);
	else
		value = 0.6 * std::sin(note.phase) + 0.3 * std::sin(1.004 * note.phase)
			+ 0.2 * std::sin(0.5 * note.phase) + 0.1 * std::sin(2.0 * note.phase);
	note.phase += TWO_PI * note.frequency / SAMPLE_RATE;
	note.age += 1.0 / SAMPLE_RATE;
	return (static_cast<float>(value * envelope * static_cast<double>(note.level)));
}

void MusicGenerator::render(float *stereo, int32_t frames)
{
	const double step_seconds = 60.0 / _profile->tempo * 0.5;
	const int32_t step_frames = static_cast<int32_t>(step_seconds * SAMPLE_RATE);

	for (int32_t frame = 0; frame < frames; ++frame)
	{
		float dry_left = 0.0f;
		float dry_right = 0.0f;
		float wet_left;
		float wet_right;

		if (_countdown <= 0)
		{
			on_step();
			_countdown = step_frames;
		}
		--_countdown;
		for (Note &note : _notes)
		{
			const float sample = voice(note);
			const float angle = (note.pan + 1.0f) * 0.78539816f;

			dry_left += sample * std::cos(angle) * 1.4142135f;
			dry_right += sample * std::sin(angle) * 1.4142135f;
		}
		/* Drop notes that have faded out completely. */
		if ((_frames_rendered & 255U) == 0U)
			_notes.erase(std::remove_if(_notes.begin(), _notes.end(),
					[](const Note &note)
					{
						return (note.shape >= SHAPE_PAD
							? note.age > note.duration + note.release
							: (note.shape == SHAPE_PLUCK ? note.age > 4.0 : note.age > 10.0));
					}), _notes.end());
		/* A cross-fed echo gives the music some space. */
		wet_left = _echo_left[_echo_position % _echo_left.size()];
		wet_right = _echo_right[_echo_position % _echo_right.size()];
		_echo_left[_echo_position % _echo_left.size()] = dry_left + wet_right * 0.45f;
		_echo_right[_echo_position % _echo_right.size()] = dry_right + wet_left * 0.45f;
		++_echo_position;
		++_frames_rendered;
		stereo[frame * 2] = (dry_left + wet_left * _profile->echo) * 0.5f;
		stereo[frame * 2 + 1] = (dry_right + wet_right * _profile->echo) * 0.5f;
	}
}

MusicEngine::MusicEngine() : _fade(1.0), _candidate(0U), _candidate_time(0.0),
	_has_candidate(false), _switches(0U)
{
}

MusicEngine::MusicEngine(const MusicEngine &other) : _fade(1.0), _candidate(0U),
	_candidate_time(0.0), _has_candidate(false), _switches(0U)
{
	(void)other;
}

MusicEngine::~MusicEngine()
{
}

MusicEngine &MusicEngine::operator=(const MusicEngine &other)
{
	(void)other;
	return (*this);
}

void MusicEngine::reset()
{
	_current.reset();
	_previous.reset();
	_fade = 1.0;
	_has_candidate = false;
	_candidate_time = 0.0;
}

void MusicEngine::update(double delta_seconds, uint32_t biome)
{
	if (_current && _current->biome() == biome)
	{
		_has_candidate = false;
		return ;
	}
	/* Do not stack crossfades: wait for the running one to finish. */
	if (_current && _fade < 1.0)
		return ;
	if (!_has_candidate || _candidate != biome)
	{
		_candidate = biome;
		_candidate_time = 0.0;
		_has_candidate = true;
	}
	_candidate_time += delta_seconds;
	/* The first music of a session starts at once; later changes wait until
	 * the player has really crossed into the new biome. */
	if (_current && _candidate_time < DWELL_SECONDS)
		return ;
	_previous = std::move(_current);
	_current.reset(new MusicGenerator(biome, ++_switches));
	_fade = 0.0;
	_has_candidate = false;
}

void MusicEngine::render_add(float *stereo, int32_t frames)
{
	const double step = 1.0 / (CROSSFADE_SECONDS * MusicGenerator::SAMPLE_RATE);

	if (!_current || frames <= 0)
		return ;
	if (_current_buffer.size() < static_cast<std::size_t>(frames) * 2U)
	{
		_current_buffer.resize(static_cast<std::size_t>(frames) * 2U);
		_previous_buffer.resize(static_cast<std::size_t>(frames) * 2U);
	}
	_current->render(_current_buffer.data(), frames);
	if (_previous)
		_previous->render(_previous_buffer.data(), frames);
	for (int32_t frame = 0; frame < frames; ++frame)
	{
		const float in_gain = static_cast<float>(std::sin(_fade * 1.5707963267948966));
		const float out_gain = static_cast<float>(std::cos(_fade * 1.5707963267948966));
		const std::size_t index = static_cast<std::size_t>(frame) * 2U;

		stereo[index] += _current_buffer[index] * in_gain * VOLUME;
		stereo[index + 1] += _current_buffer[index + 1] * in_gain * VOLUME;
		if (_previous)
		{
			stereo[index] += _previous_buffer[index] * out_gain * VOLUME;
			stereo[index + 1] += _previous_buffer[index + 1] * out_gain * VOLUME;
		}
		if (_fade < 1.0)
			_fade = std::min(1.0, _fade + step);
	}
	if (_fade >= 1.0)
		_previous.reset();
}

bool MusicEngine::playing() const
{
	return (static_cast<bool>(_current));
}

uint32_t MusicEngine::playing_biome() const
{
	return (_current ? _current->biome() : 0U);
}

std::size_t MusicEngine::generator_count() const
{
	return ((_current ? 1U : 0U) + (_previous ? 1U : 0U));
}

float MusicEngine::current_gain() const
{
	return (static_cast<float>(std::sin(_fade * 1.5707963267948966)));
}

float MusicEngine::previous_gain() const
{
	return (_previous ? static_cast<float>(std::cos(_fade * 1.5707963267948966)) : 0.0f);
}

bool MusicEngine::crossfading() const
{
	return (static_cast<bool>(_previous) && _fade < 1.0);
}
