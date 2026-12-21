#ifndef SOUND_BUFFER_HPP
# define SOUND_BUFFER_HPP

# include <cstdint>
# include <vector>

/* A mono sound at the mixer's sample rate, as floats in -1..1. */
struct SoundBuffer
{
	std::vector<float> samples;
};

#endif
