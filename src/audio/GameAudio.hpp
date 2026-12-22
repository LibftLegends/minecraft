#ifndef GAME_AUDIO_HPP
# define GAME_AUDIO_HPP

# include "AudioSystem.hpp"
# include "MovementSounds.hpp"
# include "SoundBank.hpp"
# include "../camera/Camera.hpp"
# include "../world/World.hpp"

/*
 * Turns what happens in the game into sound: the player's footsteps, landings
 * and swimming, their own attacks and pain, and the attacks of hostile mobs
 * heard from where they happen.
 */
class GameAudio
{
  public:
	GameAudio();
	GameAudio(const GameAudio &other);
	~GameAudio();
	GameAudio &operator=(const GameAudio &other);

	void bind(AudioSystem *audio);
	void reset();
	/* Call once a frame after the player has moved. `previous_x/z` is where
	 * the camera was before this frame's movement. */
	void update_player(const Camera &camera, const World &world,
		double previous_x, double previous_z, double delta_seconds, bool sprinting);
	void player_attack(const Camera &camera, bool hit);
	void player_hurt();
	/* A hostile mob's attack at (x, z); `kind_known` is false when the mob
	 * is already gone (a creeper that exploded). */
	void hostile_attack(double x, double y, double z, bool kind_known,
		uint32_t kind, int32_t damage);

	/* The bow: the string creaking back, the arrow loosed (louder for a
	 * harder pull), and where arrows land. */
	void bow_draw();
	void bow_release(float power);
	void arrow_hit_mob(double x, double y, double z, bool lethal);
	void arrow_hit_block(double x, double y, double z);
	void arrow_hit_player();
	/* Villagers: a mutter from where one stands, and the answer to a trade. */
	void villager_talk(double x, double y, double z);
	void trade_result(bool accepted);

	/* The footstep sound for the block a player stands on. */
	static SoundId footstep_for_block(uint32_t block_id);
	static SoundId sound_for_hostile_attack(bool kind_known, uint32_t kind,
		int32_t damage);

  private:
	AudioSystem *_audio;
	MovementSounds _movement;
	uint32_t _variation;

	float jitter(float amount);
	void play_local(SoundId id, float volume, float pitch_spread);
	void play_at(SoundId id, double x, double y, double z, float volume,
		float pitch_spread);
};

#endif
