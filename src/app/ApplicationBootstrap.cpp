#include "../../src/app/ApplicationBootstrap.hpp"
#include <cstdio>
#include <filesystem>

ApplicationBootstrap::ApplicationBootstrap()
{
}

ApplicationBootstrap::ApplicationBootstrap(const ApplicationBootstrap &other)
{
	(void)other;
}

ApplicationBootstrap::~ApplicationBootstrap()
{
}

ApplicationBootstrap &ApplicationBootstrap::operator=(const ApplicationBootstrap &other)
{
	(void)other;
	return (*this);
}

int ApplicationBootstrap::run_validators(const ApplicationOptions &options)
{
	if (options.validate_all_mode || options.validate_block_edit_performance_mode
		|| options.validate_world_revision_mode || options.validate_world_items_mode
		|| options.validate_transaction_journal_mode
		|| options.validate_lighting_harness_mode || options.validate_lighting_stress_mode
		|| options.validate_lighting_scheduled_stress_mode
		|| options.validate_lighting_lifecycle_mode)
	{
		std::error_code error;
		std::filesystem::create_directories("build_logs", error);
		if (error)
		{
			std::fprintf(stderr, "Validators: unable to create build_logs: %s\n",
				error.message().c_str());
			return (1);
		}
	}
	if (options.validate_all_mode)
		return (ApplicationValidator::validate_all());
	if (options.validate_camera_speed_mode)
		return (ApplicationValidator::validate_camera_speed());
	if (options.validate_collision_mode)
		return (ApplicationValidator::validate_collision());
	if (options.validate_block_edit_mode)
		return (ApplicationValidator::validate_block_edit());
	if (options.validate_block_edit_performance_mode)
		return (ApplicationValidator::validate_block_edit_performance());
	if (options.validate_camera_interaction_mode)
		return (ApplicationValidator::validate_camera_interaction());
	if (options.validate_visible_distance_mode)
		return (ApplicationValidator::validate_visible_distance());
	if (options.validate_voxel_determinism_mode)
		return (ApplicationValidator::validate_voxel_determinism());
	if (options.validate_world_scale_mode)
		return (ApplicationValidator::validate_world_scale());
	if (options.validate_caves_mode)
		return (ApplicationValidator::validate_caves());
	if (options.validate_biomes_mode)
		return (ApplicationValidator::validate_biomes());
	if (options.validate_hostile_mobs_mode)
		return (ApplicationValidator::validate_hostile_mobs());
	if (options.validate_clouds_mode)
		return (ApplicationValidator::validate_clouds());
	if (options.validate_sky_mode)
		return (ApplicationValidator::validate_sky());
	if (options.validate_player_movement_mode)
		return (ApplicationValidator::validate_player_movement());
	if (options.validate_audio_mode)
		return (ApplicationValidator::validate_audio());
	if (options.validate_interface_mode)
		return (ApplicationValidator::validate_interface());
	if (options.validate_animation_mode)
		return (ApplicationValidator::validate_animation());
	if (options.validate_stereo_mode)
		return (ApplicationValidator::validate_stereo());
	if (options.validate_villages_mode)
		return (ApplicationValidator::validate_villages());
	if (options.validate_bow_mode)
		return (ApplicationValidator::validate_bow());
	if (options.validate_crafting_mode)
		return (ApplicationValidator::validate_crafting());
	if (options.validate_plants_mode)
		return (ApplicationValidator::validate_plants());
	if (options.validate_fluids_mode)
		return (ApplicationValidator::validate_fluids());
	if (options.validate_blocks_mode)
		return (ApplicationValidator::validate_blocks());
	if (options.validate_voxel_configuration_mode)
		return (ApplicationValidator::validate_voxel_configuration());
	if (options.validate_world_revision_mode)
		return (ApplicationValidator::validate_world_revision());
	if (options.validate_item_catalog_mode)
		return (ApplicationValidator::validate_item_catalog());
	if (options.validate_world_items_mode)
		return (ApplicationValidator::validate_world_items());
	if (options.validate_wheat_crop_mode)
		return (ApplicationValidator::validate_wheat_crop());
	if (options.validate_transaction_journal_mode)
		return (ApplicationValidator::validate_transaction_journal());
	if (options.validate_regeneration_cards_mode)
		return (ApplicationValidator::validate_regeneration_cards());
	if (options.validate_async_generation_mode)
		return (ApplicationValidator::validate_async_generation());
	if (options.validate_network_repair_mode)
		return (ApplicationValidator::validate_network_repair());
	if (options.validate_renderer_publication_mode)
		return (ApplicationValidator::validate_renderer_publication());
	if (options.validate_lighting_harness_mode)
		return (ApplicationValidator::validate_lighting_harness());
	if (options.validate_lighting_stress_mode)
		return (ApplicationValidator::validate_lighting_stress());
	if (options.validate_lighting_scheduled_stress_mode)
		return (ApplicationValidator::validate_lighting_scheduled_stress());
	if (options.validate_lighting_lifecycle_mode)
		return (ApplicationValidator::validate_lighting_lifecycle());
	return (-1);
}

int ApplicationBootstrap::setup_launch_config(ApplicationOptions &options,
	LaunchSettings &launch_settings)
{
	const char				*cfg = "ft_vox_config.json";
	ft_dumb_keyboard_layout	detected;

	if (!options.perf_test_mode && !options.perf_headless_mode)
	{
		if (launch_settings.load(cfg) != 0)
		{
			if (LaunchSettingsMenu::run(launch_settings) != 0)
				return (1);
			if (launch_settings.save(cfg) != 0)
				std::fprintf(stderr,
					"Application: unable to save settings to %s\n", cfg);
			PlatformLaunchSupport::wait_for_escape_release();
			PlatformLaunchSupport::clear_pending_quit_messages();
		}
	}
	if (launch_settings.keyboard_layout == FT_DUMB_KEYBOARD_LAYOUT_QWERTY)
	{
		detected = PlatformLaunchSupport::detect_system_layout();
		if (detected != FT_DUMB_KEYBOARD_LAYOUT_QWERTY)
			launch_settings.keyboard_layout = detected;
	}
	ft_dumb_controls_set_keyboard_layout(launch_settings.keyboard_layout);
	Settings::instance().set_keyboard_layout(launch_settings.keyboard_layout);
	return (0);
}

int ApplicationBootstrap::setup_window(ApplicationWindow &window,
	VoxelRenderer &renderer, const LaunchSettings &launch_settings)
{
	int32_t	error_code;
#if defined(LIBFT_ENABLE_ANALYTICS)
	bool	gpu_initialised;
#endif

	#if defined(LIBFT_ENABLE_ANALYTICS)
	gpu_initialised = false;
	#endif
	if (window.initialize(false, launch_settings.resolution_width(),
			launch_settings.resolution_height(), launch_settings.fullscreen,
			true) != 0)
		return (1);
	FontRenderer::instance().load(22.0f);
	if (window.is_gpu_mode())
	{
		error_code = renderer.initialize_gpu(window.get_gpu_window()->get_width(),
				window.get_gpu_window()->get_height());
		if (error_code != FT_ERR_SUCCESS)
		{
			window.destroy();
			return (ApplicationError::fail("GPU renderer initialization",
				 error_code));
		}
		#if defined(LIBFT_ENABLE_ANALYTICS)
		gpu_initialised = true;
		#endif
	}
	#if defined(LIBFT_ENABLE_ANALYTICS)
	std::fprintf(stderr,
		"[Analytics] renderer_backend=%s gpu_initialization=%s resolution=%dx%d\n",
		gpu_initialised ? "gpu" : "software",
		gpu_initialised ? "succeeded" : "not_requested",
		launch_settings.resolution_width(), launch_settings.resolution_height());
	#endif
	renderer.preload_assets();
	window.set_cursor_visible(true);
	return (0);
}
