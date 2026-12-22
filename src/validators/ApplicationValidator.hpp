#ifndef APPLICATION_VALIDATOR_HPP
# define APPLICATION_VALIDATOR_HPP

# include "../../src/validators/BlockEditValidator.hpp"
# include "../../src/validators/BlockEditPerformanceValidator.hpp"
# include "../../src/validators/CameraInteractionValidator.hpp"
# include "../../src/validators/CameraSpeedValidator.hpp"
# include "../../src/validators/CollisionValidator.hpp"
# include "../../src/validators/TerrainCaveValidator.hpp"
# include "../../src/validators/TerrainBiomeValidator.hpp"
# include "../../src/validators/HostileMobValidator.hpp"
# include "../../src/validators/CloudValidator.hpp"
# include "../../src/validators/SkyValidator.hpp"
# include "../../src/validators/PlayerMovementValidator.hpp"
# include "../../src/validators/AudioValidator.hpp"
# include "../../src/validators/InterfaceValidator.hpp"
# include "../../src/validators/AnimationValidator.hpp"
# include "../../src/validators/StereoValidator.hpp"
# include "../../src/validators/VillageValidator.hpp"
# include "../../src/validators/BowValidator.hpp"
# include "../../src/validators/CraftingValidator.hpp"
# include "../../src/validators/PlantValidator.hpp"
# include "../../src/validators/FluidValidator.hpp"
# include "../../src/validators/BlockVisualsValidator.hpp"
# include "../../src/validators/TerrainConfigValidator.hpp"
# include "../../src/validators/TerrainDeterminismValidator.hpp"
# include "../../src/validators/WorldAsyncGenerationValidator.hpp"
# include "../../src/validators/WorldRevisionValidator.hpp"
# include "../../src/validators/RegenerationCardValidator.hpp"
# include "../../src/validators/WorldScaleValidator.hpp"
# include "../../src/validators/WorldVisibilityValidator.hpp"
# include "../../src/validators/WorldReplicationValidator.hpp"
# include "../../src/validators/RendererPublicationValidator.hpp"
# include "../../src/validators/LightingTestHarness.hpp"
# include "../../src/validators/ItemCatalogValidator.hpp"
# include "../../src/validators/WorldItemStoreValidator.hpp"
# include "../../src/validators/GameTransactionJournalValidator.hpp"

class ApplicationValidator
{
  public:
	ApplicationValidator();
	ApplicationValidator(const ApplicationValidator &other);
	~ApplicationValidator();
	ApplicationValidator &operator=(const ApplicationValidator &other);

	static int validate_camera_speed();
	static int validate_collision();
	static int validate_block_edit();
	static int validate_block_edit_performance();
	static int validate_camera_interaction();
	static int validate_visible_distance();
	static int validate_voxel_determinism();
	static int validate_world_scale();
	static int validate_caves();
	static int validate_biomes();
	static int validate_hostile_mobs();
	static int validate_clouds();
	static int validate_sky();
	static int validate_player_movement();
	static int validate_audio();
	static int validate_interface();
	static int validate_animation();
	static int validate_stereo();
	static int validate_villages();
	static int validate_bow();
	static int validate_crafting();
	static int validate_plants();
	static int validate_fluids();
	static int validate_blocks();
	static int validate_voxel_configuration();
	static int validate_world_revision();
	static int validate_item_catalog();
	static int validate_world_items();
	static int validate_wheat_crop();
	static int validate_transaction_journal();
	static int validate_regeneration_cards();
	static int validate_async_generation();
	static int validate_network_repair();
	static int validate_renderer_publication();
	static int validate_lighting_harness();
	static int validate_lighting_stress();
	static int validate_lighting_scheduled_stress();
	static int validate_lighting_lifecycle();
	static int validate_all();
};

#endif
