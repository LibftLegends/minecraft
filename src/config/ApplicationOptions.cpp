#include "../../src/config/ApplicationOptions.hpp"

ApplicationOptions::ApplicationOptions() : perf_test_mode(false),
	perf_headless_mode(false), perf_move_mode(false), perf_boost_mode(false),
	analytics_no_exporter(false), analytics_no_instrumentation(false),
	auto_start(false),
	worldgen_probe_mode(false),
	validate_camera_speed_mode(false), validate_collision_mode(false),
	validate_block_edit_mode(false), validate_block_edit_performance_mode(false),
	validate_camera_interaction_mode(false),
	validate_visible_distance_mode(false),
	validate_voxel_determinism_mode(false), validate_world_scale_mode(false),
	validate_caves_mode(false), validate_biomes_mode(false), validate_hostile_mobs_mode(false), validate_clouds_mode(false), validate_sky_mode(false), validate_player_movement_mode(false), validate_audio_mode(false), validate_interface_mode(false), validate_animation_mode(false), validate_stereo_mode(false), validate_villages_mode(false), validate_bow_mode(false), validate_crafting_mode(false), validate_plants_mode(false), validate_fluids_mode(false), validate_blocks_mode(false),
	validate_voxel_configuration_mode(false),
	validate_world_revision_mode(false),
	validate_item_catalog_mode(false), validate_world_items_mode(false),
	validate_wheat_crop_mode(false),
	validate_transaction_journal_mode(false),
	validate_regeneration_cards_mode(false), validate_async_generation_mode(false),
	validate_network_repair_mode(false),
	validate_renderer_publication_mode(false),
	validate_lighting_harness_mode(false),
	validate_lighting_stress_mode(false),
	validate_lighting_scheduled_stress_mode(false),
	validate_lighting_lifecycle_mode(false),
	validate_all_mode(false),
	perf_seconds_limit(10.0)
{
}

ApplicationOptions::ApplicationOptions(const ApplicationOptions &other) : perf_test_mode(false),
	perf_headless_mode(false), perf_move_mode(false), perf_boost_mode(false),
	analytics_no_exporter(false), analytics_no_instrumentation(false),
	auto_start(false),
	worldgen_probe_mode(false),
	validate_camera_speed_mode(false), validate_collision_mode(false),
	validate_block_edit_mode(false), validate_block_edit_performance_mode(false),
	validate_camera_interaction_mode(false),
	validate_visible_distance_mode(false),
	validate_voxel_determinism_mode(false), validate_world_scale_mode(false),
	validate_caves_mode(false), validate_biomes_mode(false), validate_hostile_mobs_mode(false), validate_clouds_mode(false), validate_sky_mode(false), validate_player_movement_mode(false), validate_audio_mode(false), validate_interface_mode(false), validate_animation_mode(false), validate_stereo_mode(false), validate_villages_mode(false), validate_bow_mode(false), validate_crafting_mode(false), validate_plants_mode(false), validate_fluids_mode(false), validate_blocks_mode(false),
	validate_voxel_configuration_mode(false),
	validate_world_revision_mode(false),
	validate_item_catalog_mode(false), validate_world_items_mode(false),
	validate_wheat_crop_mode(false),
	validate_transaction_journal_mode(false),
	validate_regeneration_cards_mode(false), validate_async_generation_mode(false),
	validate_network_repair_mode(false),
	validate_lighting_harness_mode(false),
	validate_lighting_stress_mode(false),
	validate_lighting_scheduled_stress_mode(false),
	validate_lighting_lifecycle_mode(false),
	validate_all_mode(false),
	perf_seconds_limit(10.0)
{
	*this = other;
}

ApplicationOptions::~ApplicationOptions()
{
}

ApplicationOptions &ApplicationOptions::operator=(const ApplicationOptions &other)
{
	if (this != &other)
	{
		perf_test_mode = other.perf_test_mode;
		perf_headless_mode = other.perf_headless_mode;
		perf_move_mode = other.perf_move_mode;
		perf_boost_mode = other.perf_boost_mode;
		analytics_no_exporter = other.analytics_no_exporter;
		analytics_no_instrumentation = other.analytics_no_instrumentation;
		auto_start = other.auto_start;
		worldgen_probe_mode = other.worldgen_probe_mode;
		validate_camera_speed_mode = other.validate_camera_speed_mode;
		validate_collision_mode = other.validate_collision_mode;
		validate_block_edit_mode = other.validate_block_edit_mode;
		validate_block_edit_performance_mode =
			other.validate_block_edit_performance_mode;
		validate_camera_interaction_mode = other.validate_camera_interaction_mode;
		validate_visible_distance_mode = other.validate_visible_distance_mode;
		validate_voxel_determinism_mode = other.validate_voxel_determinism_mode;
		validate_world_scale_mode = other.validate_world_scale_mode;
		validate_caves_mode = other.validate_caves_mode;
		validate_biomes_mode = other.validate_biomes_mode;
		validate_hostile_mobs_mode = other.validate_hostile_mobs_mode;
		validate_clouds_mode = other.validate_clouds_mode;
		validate_sky_mode = other.validate_sky_mode;
		validate_player_movement_mode = other.validate_player_movement_mode;
		validate_audio_mode = other.validate_audio_mode;
		validate_interface_mode = other.validate_interface_mode;
		validate_animation_mode = other.validate_animation_mode;
		validate_stereo_mode = other.validate_stereo_mode;
		validate_villages_mode = other.validate_villages_mode;
		validate_bow_mode = other.validate_bow_mode;
		validate_crafting_mode = other.validate_crafting_mode;
		validate_plants_mode = other.validate_plants_mode;
		validate_fluids_mode = other.validate_fluids_mode;
		validate_blocks_mode = other.validate_blocks_mode;
		validate_voxel_configuration_mode = other.validate_voxel_configuration_mode;
		validate_world_revision_mode = other.validate_world_revision_mode;
		validate_item_catalog_mode = other.validate_item_catalog_mode;
		validate_world_items_mode = other.validate_world_items_mode;
		validate_wheat_crop_mode = other.validate_wheat_crop_mode;
		validate_transaction_journal_mode =
			other.validate_transaction_journal_mode;
		validate_regeneration_cards_mode =
			other.validate_regeneration_cards_mode;
		validate_async_generation_mode = other.validate_async_generation_mode;
		validate_network_repair_mode = other.validate_network_repair_mode;
		validate_renderer_publication_mode = other.validate_renderer_publication_mode;
		validate_lighting_harness_mode = other.validate_lighting_harness_mode;
		validate_lighting_stress_mode = other.validate_lighting_stress_mode;
		validate_lighting_scheduled_stress_mode =
			other.validate_lighting_scheduled_stress_mode;
		validate_lighting_lifecycle_mode =
			other.validate_lighting_lifecycle_mode;
		validate_all_mode = other.validate_all_mode;
		perf_seconds_limit = other.perf_seconds_limit;
	}
	return (*this);
}

int ApplicationOptions::parse(int argc, char **argv)
{
	int	result;

	perf_headless_mode = CommandLine::has_flag(argc, argv,
			"--perf-test-headless");
	perf_test_mode = CommandLine::has_flag(argc, argv, "--perf-test")
		|| perf_headless_mode;
	perf_move_mode = CommandLine::has_flag(argc, argv, "--perf-move");
	perf_boost_mode = CommandLine::has_flag(argc, argv, "--perf-boost");
	analytics_no_exporter = CommandLine::has_flag(argc, argv,
			"--analytics-no-exporter");
	analytics_no_instrumentation = CommandLine::has_flag(argc, argv,
			"--analytics-no-instrumentation");
	auto_start = CommandLine::has_flag(argc, argv, "--auto-start");
	worldgen_probe_mode = CommandLine::has_flag(argc, argv,
		"--worldgen-probe");
	validate_camera_speed_mode = CommandLine::has_flag(argc, argv,
			"--validate-camera-speed");
	validate_collision_mode = CommandLine::has_flag(argc, argv,
			"--validate-collision");
	validate_block_edit_mode = CommandLine::has_flag(argc, argv,
			"--validate-block-edit");
	validate_block_edit_performance_mode = CommandLine::has_flag(argc, argv,
			"--validate-block-edit-performance");
	validate_camera_interaction_mode = CommandLine::has_flag(argc, argv,
			"--validate-camera-interaction");
	validate_visible_distance_mode = CommandLine::has_flag(argc, argv,
			"--validate-visible-distance");
	validate_voxel_determinism_mode = CommandLine::has_flag(argc, argv,
			"--validate-terrain-determinism");
	validate_world_scale_mode = CommandLine::has_flag(argc, argv,
			"--validate-world-scale");
	validate_caves_mode = CommandLine::has_flag(argc, argv, "--validate-caves");
	validate_biomes_mode = CommandLine::has_flag(argc, argv, "--validate-biomes");
	validate_hostile_mobs_mode = CommandLine::has_flag(argc, argv,
			"--validate-hostile-mobs");
	validate_clouds_mode = CommandLine::has_flag(argc, argv, "--validate-clouds");
	validate_sky_mode = CommandLine::has_flag(argc, argv, "--validate-sky");
	validate_player_movement_mode = CommandLine::has_flag(argc, argv,
			"--validate-player-movement");
	validate_audio_mode = CommandLine::has_flag(argc, argv, "--validate-audio");
	validate_interface_mode = CommandLine::has_flag(argc, argv, "--validate-interface");
	validate_animation_mode = CommandLine::has_flag(argc, argv, "--validate-animation");
	validate_stereo_mode = CommandLine::has_flag(argc, argv, "--validate-stereo");
	validate_villages_mode = CommandLine::has_flag(argc, argv, "--validate-villages");
	validate_bow_mode = CommandLine::has_flag(argc, argv, "--validate-bow");
	validate_crafting_mode = CommandLine::has_flag(argc, argv, "--validate-crafting");
	validate_plants_mode = CommandLine::has_flag(argc, argv, "--validate-plants");
	validate_fluids_mode = CommandLine::has_flag(argc, argv, "--validate-fluids");
	validate_blocks_mode = CommandLine::has_flag(argc, argv, "--validate-blocks");
	validate_voxel_configuration_mode = CommandLine::has_flag(argc, argv,
			"--validate-terrain-configuration");
	validate_world_revision_mode = CommandLine::has_flag(argc, argv,
			"--validate-world-revision");
	validate_item_catalog_mode = CommandLine::has_flag(argc, argv,
			"--validate-item-catalog");
	validate_world_items_mode = CommandLine::has_flag(argc, argv,
			"--validate-world-items");
	validate_wheat_crop_mode = CommandLine::has_flag(argc, argv,
			"--validate-wheat-crop");
	validate_transaction_journal_mode = CommandLine::has_flag(argc, argv,
			"--validate-transaction-journal");
	validate_regeneration_cards_mode = CommandLine::has_flag(argc, argv,
			"--validate-regeneration-cards");
	validate_async_generation_mode = CommandLine::has_flag(argc, argv,
			"--validate-async-generation");
	validate_network_repair_mode = CommandLine::has_flag(argc, argv,
			"--validate-network-repair");
	validate_renderer_publication_mode = CommandLine::has_flag(argc, argv,
			"--validate-renderer-publication");
	validate_lighting_harness_mode = CommandLine::has_flag(argc, argv,
			"--validate-lighting-harness");
	validate_lighting_stress_mode = CommandLine::has_flag(argc, argv,
			"--validate-lighting-stress");
	validate_lighting_scheduled_stress_mode = CommandLine::has_flag(argc, argv,
			"--validate-lighting-scheduled-stress");
	validate_lighting_lifecycle_mode = CommandLine::has_flag(argc, argv,
			"--validate-lighting-lifecycle");
	validate_all_mode = CommandLine::has_flag(argc, argv, "--validate-all");
	result = CommandLine::parse_perf_seconds(argc, argv, &perf_seconds_limit);
	if (result < 0)
	{
		std::fputs("Application: invalid --perf-seconds value\n", stderr);
		return (1);
	}
	return (0);
}
