#ifndef SOUND_BANK_HPP
# define SOUND_BANK_HPP

# include "SoundBuffer.hpp"
# include <cstdint>
# include <memory>

/*
 * Every sound effect in the game, synthesised from noise and tones when first
 * needed, so the repository carries no audio files. Each sound is a short mono
 * buffer at the mixer's sample rate, peaking at about 0.8.
 */
enum class SoundId : uint32_t
{
	FOOTSTEP_GRASS = 0,
	FOOTSTEP_DIRT,
	FOOTSTEP_STONE,
	FOOTSTEP_SAND,
	FOOTSTEP_SNOW,
	FOOTSTEP_GRAVEL,
	FOOTSTEP_WOOD,
	LANDING,
	SWIM_STROKE,
	SPLASH_ENTER,
	SPLASH_EXIT,
	PLAYER_SWING,
	PLAYER_HIT,
	PLAYER_HURT,
	ZOMBIE_GROAN,
	ZOMBIE_ATTACK,
	CREEPER_FUSE,
	EXPLOSION,
	SKELETON_SHOT,
	SPIDER_HISS,
	BOW_DRAW,
	BOW_RELEASE,
	ARROW_HIT_FLESH,
	ARROW_HIT_BLOCK,
	VILLAGER_HMM,
	VILLAGER_YES,
	VILLAGER_NO,
	COUNT
};

class SoundBank
{
  public:
	static constexpr uint32_t SAMPLE_RATE = 44100U;

	/* The shared buffer for a sound (built on first use). */
	static std::shared_ptr<const SoundBuffer> get(SoundId id);
	/* Builds a sound from scratch; deterministic. Used by get() and tests. */
	static std::shared_ptr<SoundBuffer> synthesize(SoundId id);
};

#endif
