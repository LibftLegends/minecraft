#include "../../src/validators/ApplicationValidator.hpp"

#include <cstdio>

ApplicationValidator::ApplicationValidator()
{
}

ApplicationValidator::ApplicationValidator(const ApplicationValidator &other)
{
	*this = other;
}

ApplicationValidator::~ApplicationValidator()
{
}

ApplicationValidator &ApplicationValidator::operator=(const ApplicationValidator &other)
{
	(void)other;
	return (*this);
}

int ApplicationValidator::validate_camera_speed()
{
	return (CameraSpeedValidator().validate());
}

int ApplicationValidator::validate_collision()
{
	return (CollisionValidator().validate());
}

int ApplicationValidator::validate_block_edit()
{
	return (BlockEditValidator().validate());
}

int ApplicationValidator::validate_block_edit_performance()
{
	return (BlockEditPerformanceValidator().validate());
}

int ApplicationValidator::validate_camera_interaction()
{
	return (CameraInteractionValidator().validate());
}

int ApplicationValidator::validate_visible_distance()
{
	return (WorldVisibilityValidator().validate());
}

int ApplicationValidator::validate_voxel_determinism()
{
	return (TerrainDeterminismValidator().validate());
}

int ApplicationValidator::validate_world_scale()
{
	return (WorldScaleValidator().validate());
}

int ApplicationValidator::validate_caves()
{
	return (TerrainCaveValidator().validate());
}

int ApplicationValidator::validate_biomes()
{
	return (TerrainBiomeValidator().validate());
}

int ApplicationValidator::validate_hostile_mobs()
{
	return (HostileMobValidator().validate());
}

int ApplicationValidator::validate_clouds()
{
	return (CloudValidator().validate());
}

int ApplicationValidator::validate_sky()
{
	return (SkyValidator().validate());
}

int ApplicationValidator::validate_player_movement()
{
	return (PlayerMovementValidator().validate());
}

int ApplicationValidator::validate_audio()
{
	return (AudioValidator().validate());
}

int ApplicationValidator::validate_interface()
{
	return (InterfaceValidator().validate());
}

int ApplicationValidator::validate_animation()
{
	return (AnimationValidator().validate());
}

int ApplicationValidator::validate_stereo()
{
	return (StereoValidator().validate());
}

int ApplicationValidator::validate_villages()
{
	return (VillageValidator().validate());
}

int ApplicationValidator::validate_bow()
{
	return (BowValidator().validate());
}

int ApplicationValidator::validate_crafting()
{
	return (CraftingValidator().validate());
}

int ApplicationValidator::validate_plants()
{
	return (PlantValidator().validate());
}

int ApplicationValidator::validate_fluids()
{
	return (FluidValidator().validate());
}

int ApplicationValidator::validate_blocks()
{
	return (BlockVisualsValidator().validate());
}

int ApplicationValidator::validate_voxel_configuration()
{
	return (TerrainConfigValidator().validate());
}

int ApplicationValidator::validate_world_revision()
{
	return (WorldRevisionValidator().validate());
}

int ApplicationValidator::validate_item_catalog()
{
	return (ItemCatalogValidator().validate());
}

int ApplicationValidator::validate_world_items()
{
	int result = BlockEditValidator::validate_mining_drop();
	if (result != 0)
		return (result);
	return (WorldItemStoreValidator().validate());
}

int ApplicationValidator::validate_wheat_crop()
{
	return (BlockEditValidator::validate_wheat_crop());
}

int ApplicationValidator::validate_transaction_journal()
{
	return (GameTransactionJournalValidator().validate());
}

int ApplicationValidator::validate_regeneration_cards()
{
	return (RegenerationCardValidator().validate());
}

int ApplicationValidator::validate_async_generation()
{
	return (WorldAsyncGenerationValidator().validate());
}

int ApplicationValidator::validate_network_repair()
{
	return (WorldReplicationValidator().validate());
}

int ApplicationValidator::validate_renderer_publication()
{
	return (RendererPublicationValidator().validate());
}

int ApplicationValidator::validate_lighting_harness()
{
	return (LightingTestHarness().validate());
}

int ApplicationValidator::validate_lighting_stress()
{
	return (LightingTestHarness::validate_stress(1000U, "stress"));
}

int ApplicationValidator::validate_lighting_scheduled_stress()
{
	return (LightingTestHarness::validate_stress(10000U,
		"scheduled-stress"));
}

int ApplicationValidator::validate_lighting_lifecycle()
{
	return (LightingTestHarness::validate_lifecycle());
}

int ApplicationValidator::validate_all()
{
	int error_code;
	int failure_count;

	failure_count = 0;
	std::fprintf(stderr, "[Validator] validate-all: begin\n");
	std::fprintf(stderr, "[Validator] camera-speed: begin\n");
	error_code = ApplicationValidator::validate_camera_speed();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] camera-speed failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] collision: begin\n");
	error_code = ApplicationValidator::validate_collision();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] collision failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] block-edit: begin\n");
	error_code = ApplicationValidator::validate_block_edit();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] block-edit failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] camera-interaction: begin\n");
	error_code = ApplicationValidator::validate_camera_interaction();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] camera-interaction failed: %d\n",
			error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] visible-distance: begin\n");
	error_code = ApplicationValidator::validate_visible_distance();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] visible-distance failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] terrain-determinism: begin\n");
	error_code = ApplicationValidator::validate_voxel_determinism();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] terrain-determinism failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] world-scale: begin\n");
	error_code = ApplicationValidator::validate_world_scale();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] world-scale failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] caves: begin\n");
	error_code = ApplicationValidator::validate_caves();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] caves failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] biomes: begin\n");
	error_code = ApplicationValidator::validate_biomes();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] biomes failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] hostile-mobs: begin\n");
	error_code = ApplicationValidator::validate_hostile_mobs();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] hostile-mobs failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] clouds: begin\n");
	error_code = ApplicationValidator::validate_clouds();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] clouds failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] sky: begin\n");
	error_code = ApplicationValidator::validate_sky();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] sky failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] player-movement: begin\n");
	error_code = ApplicationValidator::validate_player_movement();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] player-movement failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] audio: begin\n");
	error_code = ApplicationValidator::validate_audio();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] audio failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] interface: begin\n");
	error_code = ApplicationValidator::validate_interface();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] interface failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] animation: begin\n");
	error_code = ApplicationValidator::validate_animation();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] animation failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] stereo: begin\n");
	error_code = ApplicationValidator::validate_stereo();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] stereo failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] villages: begin\n");
	error_code = ApplicationValidator::validate_villages();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] villages failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] bow: begin\n");
	error_code = ApplicationValidator::validate_bow();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] bow failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] crafting: begin\n");
	error_code = ApplicationValidator::validate_crafting();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] crafting failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] plants: begin\n");
	error_code = ApplicationValidator::validate_plants();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] plants failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] fluids: begin\n");
	error_code = ApplicationValidator::validate_fluids();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] fluids failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] blocks: begin\n");
	error_code = ApplicationValidator::validate_blocks();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] blocks failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] terrain-configuration: begin\n");
	error_code = ApplicationValidator::validate_voxel_configuration();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] terrain-configuration failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] world-revision: begin\n");
	error_code = ApplicationValidator::validate_world_revision();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] world-revision failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] item-catalog: begin\n");
	error_code = ApplicationValidator::validate_item_catalog();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] item-catalog failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] world-items: begin\n");
	error_code = ApplicationValidator::validate_world_items();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] world-items failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] transaction-journal: begin\n");
	error_code = ApplicationValidator::validate_transaction_journal();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] transaction-journal failed: %d\n",
			error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] regeneration-cards: begin\n");
	error_code = ApplicationValidator::validate_regeneration_cards();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] regeneration-cards failed: %d\n",
			error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] async-generation: begin\n");
	error_code = ApplicationValidator::validate_async_generation();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] async-generation failed: %d\n", error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] lighting-harness: begin\n");
	error_code = ApplicationValidator::validate_lighting_harness();
	if (error_code != 0)
	{
		std::fprintf(stderr, "[Validator] lighting-harness failed: %d\n",
			error_code);
		failure_count += 1;
	}
	std::fprintf(stderr, "[Validator] validate-all: %s failures=%d\n",
		failure_count == 0 ? "passed" : "failed", failure_count);
	return (failure_count == 0 ? 0 : 1);
}
