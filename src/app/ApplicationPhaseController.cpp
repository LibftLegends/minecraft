#include "../../src/app/ApplicationPhaseController.hpp"
#include "../../src/diagnostics/RuntimeAnalytics.hpp"
#include <cstdio>

ApplicationPhaseController::ApplicationPhaseController()
{
}

ApplicationPhaseController::ApplicationPhaseController(const ApplicationPhaseController &other)
{
	(void)other;
}

ApplicationPhaseController::~ApplicationPhaseController()
{
}

ApplicationPhaseController &ApplicationPhaseController::operator=(const ApplicationPhaseController &other)
{
	(void)other;
	return (*this);
}

MenuCanvas::MenuInput ApplicationPhaseController::collect_menu_input(ApplicationWindow &window)
{
	int	gw;
	int	gh;

	MenuCanvas::MenuInput in = {};
	gw = (window.is_gpu_mode()
			&& window.get_gpu_window()) ? window.get_gpu_window()->get_width() : MenuCanvas::W;
	gh = (window.is_gpu_mode()
			&& window.get_gpu_window()) ? window.get_gpu_window()->get_height() : MenuCanvas::H;
	in.mouse_x = window.mouse_x() * MenuCanvas::W / (gw > 0 ? gw : 1);
	in.mouse_y = window.mouse_y() * MenuCanvas::H / (gh > 0 ? gh : 1);
	in.mouse_clicked = window.was_mouse_clicked();
	in.key_up = ft_dumb_control_was_pressed(FT_DUMB_CONTROL_UP) == FT_TRUE;
	in.key_down = ft_dumb_control_was_pressed(FT_DUMB_CONTROL_DOWN) == FT_TRUE;
	in.key_enter = ft_dumb_control_was_pressed(FT_DUMB_CONTROL_CONFIRM) == FT_TRUE;
	in.key_escape = ft_dumb_control_was_pressed(FT_DUMB_CONTROL_BACK) == FT_TRUE;
	in.key_inventory = ft_dumb_control_was_pressed(FT_DUMB_CONTROL_INVENTORY)
		== FT_TRUE;
	in.mouse_right_clicked = ft_dumb_control_was_pressed(
		FT_DUMB_CONTROL_MOUSE_SECONDARY) == FT_TRUE;
	in.mouse_down = ft_dumb_control_is_down(FT_DUMB_CONTROL_MOUSE_PRIMARY)
		== FT_TRUE;
	in.mouse_right_down = ft_dumb_control_is_down(
		FT_DUMB_CONTROL_MOUSE_SECONDARY) == FT_TRUE;
	in.shift_down = ft_dumb_control_is_down(FT_DUMB_CONTROL_SNEAK) == FT_TRUE;
	in.number_key = 0;
	for (int digit = 0; digit < 9; ++digit)
		if (ft_dumb_control_was_pressed(static_cast<ft_dumb_control>(
				FT_DUMB_CONTROL_SLOT_1 + digit)) == FT_TRUE)
			in.number_key = digit + 1;
	return (in);
}

ApplicationPhaseController::Phase ApplicationPhaseController::tick_menu(Phase phase,
	ApplicationWindow &window, MenuController &menu, GameSession &session,
	VoxelRenderer &renderer, int &loading_frames,
	const RenderDistanceStrategy &strategy)
{
	MenuCanvas::MenuInput in = collect_menu_input(window);
	menu.update(in);
	if (phase == Phase::MAIN_MENU)
	{
		if (menu.wants_start()
			&& session.configure_local_processing_station_authorizer()
				== FT_ERR_SUCCESS
			&& session.start(menu.start_seed(), window, renderer)
				== FT_ERR_SUCCESS)
		{
			menu.show_loading();
			menu.clear_flags();
			loading_frames = 0;
			return (Phase::LOADING);
		}
		return (phase);
	}
	if (session.loading_tick(strategy) != FT_ERR_SUCCESS)
	{
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
		std::fprintf(stderr,
			"[Application] loading failed; returning to main menu error=%d\n",
			session.error_code());
	#endif
		if (session.stop() != FT_ERR_SUCCESS)
			return (Phase::LOADING);
		menu.show_main_menu();
		return (Phase::MAIN_MENU);
	}
	if (session.is_ready_to_play() && ++loading_frames >= 30)
	{
		session.activate_configured_render_distance();
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
		std::fprintf(stderr, "World loading: playable area ready; entering game\n");
	#endif
		window.set_cursor_visible(false);
		return (Phase::IN_GAME);
	}
	return (phase);
}

ApplicationPhaseController::Phase ApplicationPhaseController::tick_in_game(ApplicationWindow &window,
	MenuController &menu, GameSession &session, VoxelRenderer &renderer,
	double dt, const RenderDistanceStrategy &strategy)
{
	(void)renderer;
	GameSession::Action action = session.update(dt, strategy, window);
	if (action == GameSession::Action::OPEN_SETTINGS)
	{
		menu.show_in_game_settings();
		window.set_cursor_visible(true);
		return (Phase::IN_GAME_SETTINGS);
	}
	if (action == GameSession::Action::OPEN_INVENTORY)
	{
		InventoryScreenModel model = {};

		if (session.build_inventory_screen(model) == FT_ERR_SUCCESS)
		{
			menu.show_inventory();
			menu.inventory_scene().set_model(model);
			window.set_cursor_visible(true);
			return (Phase::INVENTORY);
		}
		return (Phase::IN_GAME);
	}
	if (action == GameSession::Action::OPEN_TRADE)
	{
		TradeScreenModel model = {};

		if (session.build_trade_screen(model) == FT_ERR_SUCCESS)
		{
			menu.show_trade();
			menu.trade_scene().set_model(model);
			window.set_cursor_visible(true);
			return (Phase::TRADE);
		}
		session.close_trade();
		return (Phase::IN_GAME);
	}
	if (action == GameSession::Action::EXIT_TO_MENU
		|| action == GameSession::Action::FAILED)
	{
	#if defined(DEBUG) || defined(LIBFT_ENABLE_ANALYTICS)
		if (action == GameSession::Action::EXIT_TO_MENU)
			std::fprintf(stderr,
				"[Application] explicit back input; returning to main menu\n");
		else
			std::fprintf(stderr,
				"[Application] session failed; returning to main menu error=%d\n",
				session.error_code());
	#endif
		const int32_t stop_error = session.stop();
		if (stop_error != FT_ERR_SUCCESS)
		{
			/* Keep the unsaved session, but stop retrying its failing update
			 * and checkpoint on every frame. Give the player menu controls. */
			std::fprintf(stderr, "[Application] unable to save/stop session error=%d; "
				"opening pause menu with session retained\n", stop_error);
			menu.show_in_game_settings();
			window.set_cursor_visible(true);
			return (Phase::IN_GAME_SETTINGS);
		}
		menu.show_main_menu();
		window.set_cursor_visible(true);
		return (Phase::MAIN_MENU);
	}
	return (Phase::IN_GAME);
}

ApplicationPhaseController::Phase ApplicationPhaseController::tick_in_game_settings(ApplicationWindow &window,
	MenuController &menu, GameSession &session)
{
	MenuCanvas::MenuInput in = collect_menu_input(window);
	menu.update(in);
	ft_dumb_controls_set_keyboard_layout(Settings::instance().keyboard_layout());
	if (menu.dismissed_in_game())
	{
		menu.clear_flags();
		window.set_cursor_visible(false);
		return (Phase::IN_GAME);
	}
	if (menu.wants_main_menu())
	{
		const int32_t stop_error = session.stop();
		if (stop_error != FT_ERR_SUCCESS)
		{
			std::fprintf(stderr, "[Application] unable to save/stop session error=%d; "
				"session retained\n", stop_error);
			menu.clear_flags();
			return (Phase::IN_GAME_SETTINGS);
		}
		menu.show_main_menu();
		menu.clear_flags();
		window.set_cursor_visible(true);
		return (Phase::MAIN_MENU);
	}
	return (Phase::IN_GAME_SETTINGS);
}

ApplicationPhaseController::Phase ApplicationPhaseController::tick_inventory(
	ApplicationWindow &window, MenuController &menu, GameSession &session)
{
	MenuCanvas::MenuInput in = collect_menu_input(window);
	InventoryScreenRequest request = {};
	InventoryScreenModel model = {};

	menu.update(in);
	if (menu.inventory_scene().take_request(request))
	{
		const int32_t result = session.apply_inventory_request(request);

		if (result == FT_ERR_SUCCESS)
			menu.inventory_scene().set_message(inventory_success_text(request));
		else
		{
			char text[64];

			std::snprintf(text, sizeof(text),
				"That did not work (error %d).", result);
			menu.inventory_scene().set_message(text);
		}
		if (session.build_inventory_screen(model) == FT_ERR_SUCCESS)
			menu.inventory_scene().set_model(model);
		menu.request_redraw();
	}
	if (menu.inventory_scene().wants_close())
	{
		menu.inventory_scene().clear_close();
		window.set_cursor_visible(false);
		return (Phase::IN_GAME);
	}
	return (Phase::INVENTORY);
}

ApplicationPhaseController::Phase ApplicationPhaseController::tick_trade(
	ApplicationWindow &window, MenuController &menu, GameSession &session)
{
	MenuCanvas::MenuInput in = collect_menu_input(window);
	TradeScreenRequest request = {};
	TradeScreenModel model = {};

	menu.update(in);
	if (menu.trade_scene().take_request(request))
	{
		const int32_t result = session.apply_trade_request(request);

		if (result == FT_ERR_SUCCESS)
			menu.trade_scene().set_message("Done.");
		else if (result == FT_ERR_NOT_FOUND)
			menu.trade_scene().set_message("Not now.");
		else
		{
			char text[64];

			std::snprintf(text, sizeof(text),
				"That did not work (error %d).", result);
			menu.trade_scene().set_message(text);
		}
		menu.request_redraw();
	}
	/* The villager walked off or was hurt: the conversation is over. */
	if (session.build_trade_screen(model) != FT_ERR_SUCCESS)
		menu.trade_scene().request_close();
	else
		menu.trade_scene().set_model(model);
	if (menu.trade_scene().wants_close())
	{
		menu.trade_scene().clear_close();
		session.close_trade();
		window.set_cursor_visible(false);
		return (Phase::IN_GAME);
	}
	return (Phase::TRADE);
}

const char *ApplicationPhaseController::inventory_success_text(
	const InventoryScreenRequest &request)
{
	if (request.kind == InventoryScreenRequest::CRAFT)
		return ("Crafted.");
	if (request.kind == InventoryScreenRequest::EQUIP)
		return ("Equipped.");
	if (request.kind == InventoryScreenRequest::UNEQUIP)
		return ("Taken off.");
	if (request.kind == InventoryScreenRequest::SELECT_BLOCK)
		return ("Ready to place.");
	return ("");
}

ApplicationPhaseController::Phase ApplicationPhaseController::tick_phase(Phase phase,
	ApplicationWindow &window, MenuController &menu, GameSession &session,
	VoxelRenderer &renderer, double dt, int &loading_frames,
	const RenderDistanceStrategy &strategy)
{
	if (phase == Phase::MAIN_MENU || phase == Phase::LOADING)
		return (tick_menu(phase, window, menu, session, renderer,
				loading_frames, strategy));
	if (phase == Phase::IN_GAME)
		return (tick_in_game(window, menu, session, renderer, dt, strategy));
	if (phase == Phase::INVENTORY)
		return (tick_inventory(window, menu, session));
	if (phase == Phase::TRADE)
		return (tick_trade(window, menu, session));
	return (tick_in_game_settings(window, menu, session));
}

void ApplicationPhaseController::render_gpu_frame(Phase phase,
	ApplicationWindow &window, MenuController &menu, GameSession &session,
	VoxelRenderer &renderer)
{
	GpuRenderer	*gpu;
	int32_t		window_width;
	int32_t		window_height;

	gpu = renderer.get_gpu_renderer();
	window_width = window.get_gpu_window()->get_width();
	window_height = window.get_gpu_window()->get_height();
	if (window_width > 0 && window_height > 0)
		renderer.resize_gpu(window_width, window_height);
	if (phase == Phase::MAIN_MENU || phase == Phase::LOADING)
	{
		menu.render(gpu);
		gpu->capture_menu_frame();
	}
	else if (phase == Phase::IN_GAME)
	{
		gpu->set_menu_open(false);
		session.render(window, renderer, true);
	}
	else if (phase == Phase::IN_GAME_SETTINGS || phase == Phase::INVENTORY
		|| phase == Phase::TRADE)
	{
		gpu->set_menu_open(true);
		session.render(window, renderer, false);
		menu.render_overlay(gpu);
		gpu->capture_menu_frame();
	}
}

void ApplicationPhaseController::render_cpu_frame(Phase phase,
	ApplicationWindow &window, MenuController &menu, GameSession &session,
	VoxelRenderer &renderer)
{
	if (phase == Phase::MAIN_MENU || phase == Phase::LOADING)
		menu.render(window.framebuffer());
	else if (phase == Phase::IN_GAME)
		session.render(window, renderer, true);
	else if (phase == Phase::IN_GAME_SETTINGS || phase == Phase::INVENTORY
		|| phase == Phase::TRADE)
	{
		session.render(window, renderer, false);
		menu.render_overlay(window.framebuffer());
	}
}

void ApplicationPhaseController::render_frame(Phase phase,
	ApplicationWindow &window, MenuController &menu, GameSession &session,
	VoxelRenderer &renderer)
{
	GpuRenderer	*gpu;
	int32_t analytics_error;

	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::APPLICATION_RENDER);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: application render scope start failed (%d)\n",
			analytics_error);
	gpu = renderer.get_gpu_renderer();
	if (window.is_gpu_mode() && gpu != nullptr)
		render_gpu_frame(phase, window, menu, session, renderer);
	else
		render_cpu_frame(phase, window, menu, session, renderer);
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: application render scope end failed (%d)\n",
			analytics_error);
}
