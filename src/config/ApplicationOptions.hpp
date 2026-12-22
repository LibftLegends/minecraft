#ifndef APPLICATION_OPTIONS_HPP
# define APPLICATION_OPTIONS_HPP

# include "../../src/config/CommandLine.hpp"
# include "../ft_vox.hpp"

class ApplicationOptions
{
  public:
	bool perf_test_mode;
	bool perf_headless_mode;
	bool perf_move_mode;
	bool perf_boost_mode;
	bool analytics_no_exporter;
	bool analytics_no_instrumentation;
	bool auto_start;
	bool worldgen_probe_mode;
	bool validate_camera_speed_mode;
	bool validate_collision_mode;
	bool validate_block_edit_mode;
	bool validate_block_edit_performance_mode;
	bool validate_camera_interaction_mode;
	bool validate_visible_distance_mode;
	bool validate_voxel_determinism_mode;
	bool validate_world_scale_mode;
	bool validate_caves_mode;
	bool validate_biomes_mode;
	bool validate_hostile_mobs_mode;
	bool validate_clouds_mode;
	bool validate_sky_mode;
	bool validate_player_movement_mode;
	bool validate_audio_mode;
	bool validate_interface_mode;
	bool validate_animation_mode;
	bool validate_stereo_mode;
	bool validate_villages_mode;
	bool validate_bow_mode;
	bool validate_crafting_mode;
	bool validate_plants_mode;
	bool validate_fluids_mode;
	bool validate_blocks_mode;
	bool validate_voxel_configuration_mode;
	bool validate_world_revision_mode;
	bool validate_item_catalog_mode;
	bool validate_world_items_mode;
	bool validate_wheat_crop_mode;
	bool validate_transaction_journal_mode;
	bool validate_regeneration_cards_mode;
	bool validate_async_generation_mode;
	bool validate_network_repair_mode;
	bool validate_renderer_publication_mode;
	bool validate_lighting_harness_mode;
	bool validate_lighting_stress_mode;
	bool validate_lighting_scheduled_stress_mode;
	bool validate_lighting_lifecycle_mode;
	bool validate_all_mode;
	double perf_seconds_limit;

	ApplicationOptions();
	ApplicationOptions(const ApplicationOptions &other);
	~ApplicationOptions();
	ApplicationOptions &operator=(const ApplicationOptions &other);

	int parse(int argc, char **argv);
};

#endif
