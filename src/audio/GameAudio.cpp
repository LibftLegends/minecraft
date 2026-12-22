#include "GameAudio.hpp"
#include "../entities/EntityState.hpp"
#include "../movement/PlayerMovement.hpp"
#include "../physics/PlayerGeometry.hpp"
#include <cmath>

GameAudio::GameAudio() : _audio(nullptr), _variation(12345U)
{
}

GameAudio::GameAudio(const GameAudio &other) : _audio(nullptr), _variation(12345U)
{
	(void)other;
}

GameAudio::~GameAudio()
{
}

GameAudio &GameAudio::operator=(const GameAudio &other)
{
	(void)other;
	return (*this);
}

void GameAudio::bind(AudioSystem *audio)
{
	_audio = audio;
}

void GameAudio::reset()
{
	_movement.reset();
}

/* Small deterministic variation so repeated sounds are not identical. */
float GameAudio::jitter(float amount)
{
	_variation = _variation * 1664525U + 1013904223U;
	return ((static_cast<float>((_variation >> 8) & 0xFFFFU) / 65535.0f * 2.0f - 1.0f)
		* amount);
}

void GameAudio::play_local(SoundId id, float volume, float pitch_spread)
{
	if (_audio == nullptr)
		return ;
	(void)_audio->play_local(SoundBank::get(id), volume * (1.0f + jitter(0.1f)),
		1.0f + jitter(pitch_spread));
}

void GameAudio::play_at(SoundId id, double x, double y, double z, float volume,
	float pitch_spread)
{
	if (_audio == nullptr)
		return ;
	(void)_audio->play_at(SoundBank::get(id), x, y, z,
		volume * (1.0f + jitter(0.1f)), 1.0f + jitter(pitch_spread));
}

SoundId GameAudio::footstep_for_block(uint32_t block_id)
{
	switch (block_id)
	{
		case VOXEL_GENERATOR_GRASS_BLOCK:
		case VOXEL_GENERATOR_PODZOL_BLOCK:
		case VOXEL_GENERATOR_MOSS_ROCK_BLOCK:
		case VOXEL_GENERATOR_OAK_LEAVES_BLOCK:
		case VOXEL_GENERATOR_PINE_LEAVES_BLOCK:
		case VOXEL_GENERATOR_BIRCH_LEAVES_BLOCK:
		case VOXEL_GENERATOR_TALL_GRASS_BLOCK:
		case VOXEL_GENERATOR_FERN_BLOCK:
		case VOXEL_GENERATOR_SHRUB_BLOCK:
		case VOXEL_GENERATOR_LILY_PAD_BLOCK:
			return (SoundId::FOOTSTEP_GRASS);
		case VOXEL_GENERATOR_DIRT_BLOCK:
		case VOXEL_GENERATOR_COARSE_DIRT_BLOCK:
		case VOXEL_GENERATOR_MUD_BLOCK:
		case VOXEL_GENERATOR_CLAY_BLOCK:
			return (SoundId::FOOTSTEP_DIRT);
		case VOXEL_GENERATOR_SAND_BLOCK:
		case VOXEL_GENERATOR_RED_SAND_BLOCK:
		case VOXEL_GENERATOR_WET_SAND_BLOCK:
		case VOXEL_GENERATOR_SALT_BLOCK:
			return (SoundId::FOOTSTEP_SAND);
		case VOXEL_GENERATOR_SNOW_BLOCK:
		case VOXEL_GENERATOR_PACKED_SNOW_BLOCK:
		case VOXEL_GENERATOR_PERMAFROST_BLOCK:
			return (SoundId::FOOTSTEP_SNOW);
		case VOXEL_GENERATOR_GRAVEL_BLOCK:
			return (SoundId::FOOTSTEP_GRAVEL);
		case VOXEL_GENERATOR_OAK_LOG_BLOCK:
		case VOXEL_GENERATOR_PINE_LOG_BLOCK:
		case VOXEL_GENERATOR_BIRCH_LOG_BLOCK:
		case VOXEL_GENERATOR_MUSHROOM_STEM_BLOCK:
		case VOXEL_GENERATOR_CACTUS_BLOCK:
			return (SoundId::FOOTSTEP_WOOD);
		default:
			return (SoundId::FOOTSTEP_STONE);
	}
}

SoundId GameAudio::sound_for_hostile_attack(bool kind_known, uint32_t kind,
	int32_t damage)
{
	/* A creeper is gone the moment it explodes, and its blast is the only
	 * hostile attack that hurts this much. */
	if (!kind_known || damage >= 10)
		return (SoundId::EXPLOSION);
	if (kind == static_cast<uint32_t>(EntityState::Kind::SKELETON))
		return (SoundId::SKELETON_SHOT);
	if (kind == static_cast<uint32_t>(EntityState::Kind::SPIDER))
		return (SoundId::SPIDER_HISS);
	return (SoundId::ZOMBIE_ATTACK);
}

void GameAudio::update_player(const Camera &camera, const World &world,
	double previous_x, double previous_z, double delta_seconds, bool sprinting)
{
	MovementSample sample;
	MovementSoundEvent events[MovementSounds::MAXIMUM_EVENTS];
	int32_t count;

	if (_audio == nullptr || delta_seconds <= 0.0)
		return ;
	sample.on_ground = camera.on_ground;
	sample.in_water = !camera.flying && PlayerMovement::in_water(camera, world);
	sample.flying = camera.flying;
	sample.horizontal_distance = std::hypot(camera.x - previous_x, camera.z - previous_z);
	sample.delta_seconds = delta_seconds;
	sample.vertical_velocity = camera.vertical_velocity;
	count = _movement.update(sample, events);
	for (int32_t index = 0; index < count; ++index)
	{
		uint32_t below = 0U;

		switch (events[index])
		{
			case MovementSoundEvent::FOOTSTEP:
				(void)world.block_id_at(static_cast<int32_t>(std::floor(camera.x)),
					static_cast<int32_t>(std::floor(camera.y - PlayerGeometry::PLAYER_EYE_HEIGHT - 0.1)),
					static_cast<int32_t>(std::floor(camera.z)), &below);
				play_local(footstep_for_block(below), sprinting ? 0.55f : 0.4f, 0.08f);
				break ;
			case MovementSoundEvent::LANDING:
				play_local(SoundId::LANDING, 0.5f + static_cast<float>(
						std::min(0.5, _movement.last_fall_speed() / 40.0)), 0.05f);
				break ;
			case MovementSoundEvent::SPLASH_ENTER:
				play_local(SoundId::SPLASH_ENTER, 0.7f, 0.06f);
				break ;
			case MovementSoundEvent::SPLASH_EXIT:
				play_local(SoundId::SPLASH_EXIT, 0.55f, 0.06f);
				break ;
			case MovementSoundEvent::SWIM_STROKE:
				play_local(SoundId::SWIM_STROKE, 0.5f, 0.06f);
				break ;
		}
	}
}

void GameAudio::player_attack(const Camera &camera, bool hit)
{
	double forward_x = std::sin(camera.yaw);
	double forward_z = std::cos(camera.yaw);

	play_local(SoundId::PLAYER_SWING, 0.5f, 0.1f);
	if (hit)
		play_at(SoundId::PLAYER_HIT, camera.x + forward_x * 1.5, camera.y,
			camera.z + forward_z * 1.5, 0.8f, 0.08f);
}

void GameAudio::player_hurt()
{
	play_local(SoundId::PLAYER_HURT, 0.75f, 0.05f);
}

void GameAudio::villager_talk(double x, double y, double z)
{
	play_at(SoundId::VILLAGER_HMM, x, y, z, 0.6f, 0.12f);
}

void GameAudio::trade_result(bool accepted)
{
	play_local(accepted ? SoundId::VILLAGER_YES : SoundId::VILLAGER_NO, 0.6f,
		0.04f);
}

void GameAudio::bow_draw()
{
	play_local(SoundId::BOW_DRAW, 0.45f, 0.04f);
}

void GameAudio::bow_release(float power)
{
	const float clamped = std::max(0.0f, std::min(1.0f, power));

	play_local(SoundId::BOW_RELEASE, 0.4f + 0.4f * clamped, 0.06f);
}

void GameAudio::arrow_hit_mob(double x, double y, double z, bool lethal)
{
	play_at(SoundId::ARROW_HIT_FLESH, x, y, z, lethal ? 0.9f : 0.75f, 0.08f);
}

void GameAudio::arrow_hit_block(double x, double y, double z)
{
	play_at(SoundId::ARROW_HIT_BLOCK, x, y, z, 0.7f, 0.1f);
}

void GameAudio::arrow_hit_player()
{
	/* The grunt of pain comes with the damage itself. */
	play_local(SoundId::ARROW_HIT_FLESH, 0.85f, 0.05f);
}

void GameAudio::hostile_attack(double x, double y, double z, bool kind_known,
	uint32_t kind, int32_t damage)
{
	const SoundId id = sound_for_hostile_attack(kind_known, kind, damage);

	play_at(id, x, y, z, id == SoundId::EXPLOSION ? 1.0f : 0.8f, 0.06f);
}
