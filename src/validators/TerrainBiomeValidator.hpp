#ifndef TERRAIN_BIOME_VALIDATOR_HPP
# define TERRAIN_BIOME_VALIDATOR_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif

# include "../../src/validators/IValidator.hpp"
# include "../ft_vox.hpp"

/* Checks the biome requirements of the subject: at least five distinct
 * biomes that really occur in the world, each with its own geography,
 * elevation and vegetation, and a safe temperate spawn. */
class TerrainBiomeValidator : public IValidator
{
  private:
	static int validate_distribution(const voxel_generation_config &config);
	static int validate_distinct_definitions(
		const voxel_generation_config &config);
	static int validate_spawn(const voxel_generation_config &config);
	static int validate_island_has_sea(const voxel_generation_config &config);
	static int validate_smooth_transitions(const voxel_generation_config &config);
	static int validate_dry_spawn(const voxel_generation_config &config);
	static int validate_rivers_and_lakes(const voxel_generation_config &config);
	static int validate_tree_variety(const voxel_generation_config &config);

  public:
	TerrainBiomeValidator();
	TerrainBiomeValidator(const TerrainBiomeValidator &other);
	~TerrainBiomeValidator();
	TerrainBiomeValidator &operator=(const TerrainBiomeValidator &other);

	virtual int validate() const override;
};

#endif
