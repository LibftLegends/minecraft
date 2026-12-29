#include "../../src/validators/InterfaceValidator.hpp"
#include "../../src/debug/DebugOverlayRenderer.hpp"
#include "../../src/debug/RenderDebug.hpp"
#include "../../src/font/FontRenderer.hpp"
#include "../../src/meshes/MeshStats.hpp"
#include "../../src/player/PlayerRoster.hpp"
#include "../../src/render/VoxelRenderer.hpp"
#include "../../src/inventory/InventoryLayout.hpp"
#include "../../src/hud/HudCanvas.hpp"
#include "../../src/menu/MenuController.hpp"
#include "../../src/menu/MainMenuScene.hpp"
#include "../../src/menu/InGameSettingsScene.hpp"
#include "../../src/menu/OptionsPanel.hpp"
#include "../../src/settings/Settings.hpp"
#include "../../src/coordinates/WorldCoordinates.hpp"
#include <cstdlib>
#include <map>
#include <cstdio>
#include <cstring>
#include <vector>

InterfaceValidator::InterfaceValidator()
{
}

InterfaceValidator::InterfaceValidator(const InterfaceValidator &other)
	: IValidator(other)
{
	*this = other;
}

InterfaceValidator::~InterfaceValidator()
{
}

InterfaceValidator &InterfaceValidator::operator=(const InterfaceValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	static int fail(const char *message)
	{
		std::fprintf(stderr, "interface: %s\n", message);
		return (1);
	}

	/* Meshes the blocks of a box (inclusive corners) in an empty chunk. */
	static bool mesh_box(chunk_mesh &mesh, int x0, int y0, int z0, int x1, int y1,
		int z1, uint32_t block, bool hollow)
	{
		game_voxel_chunk chunk;

		if (chunk.initialize() != FT_ERR_SUCCESS || chunk_mesh_initialize(mesh) != FT_ERR_SUCCESS)
			return (false);
		for (int y = y0; y <= y1; ++y)
			for (int z = z0; z <= z1; ++z)
				for (int x = x0; x <= x1; ++x)
				{
					const bool inside = x > x0 && x < x1 && y > y0 && y < y1 && z > z0 && z < z1;

					if (hollow && inside)
						continue ;
					if (chunk.write_block(x, y, z, block) != FT_ERR_SUCCESS)
						return (false);
				}
		return (chunk_mesh_generate_from_chunk(mesh, chunk) == FT_ERR_SUCCESS);
	}

	static int check_mesh_stats()
	{
		chunk_mesh mesh;
		MeshStats stats;

		/* One block: six faces, twelve triangles, one cube. */
		if (!mesh_box(mesh, 5, 60, 5, 5, 60, 5, VOXEL_GENERATOR_STONE_BLOCK, false))
			return (fail("could not mesh a single block"));
		stats = mesh_stats_of(mesh);
		if (stats.cubes != 1U || stats.triangles != 12U)
			return (fail("a single block is not 1 cube and 12 triangles"));
		chunk_mesh_destroy(mesh);
		/* A flat 4 x 1 x 4 slab shows all 16 of its cubes, however the faces
		 * are merged into quads. */
		if (!mesh_box(mesh, 4, 60, 4, 7, 60, 7, VOXEL_GENERATOR_STONE_BLOCK, false))
			return (fail("could not mesh a slab"));
		stats = mesh_stats_of(mesh);
		if (stats.cubes != 16U)
			return (fail("a 4x4 slab does not show 16 cubes"));
		if (stats.triangles < 12U || stats.triangles > 192U)
			return (fail("a slab has an impossible triangle count"));
		chunk_mesh_destroy(mesh);
		/* A solid 3x3x3 cube hides its middle block: 26 cubes show. */
		if (!mesh_box(mesh, 2, 40, 2, 4, 42, 4, VOXEL_GENERATOR_STONE_BLOCK, false))
			return (fail("could not mesh a cube of blocks"));
		stats = mesh_stats_of(mesh);
		if (stats.cubes != 26U)
			return (fail("a solid 3x3x3 block does not show 26 cubes"));
		chunk_mesh_destroy(mesh);
		/* A hollow 5x5x5 shell: all 98 shell blocks show (their inner faces
		 * look into the hollow). */
		if (!mesh_box(mesh, 6, 100, 6, 10, 104, 10, VOXEL_GENERATOR_STONE_BLOCK, true))
			return (fail("could not mesh a shell"));
		stats = mesh_stats_of(mesh);
		if (stats.cubes != 98U)
			return (fail("a hollow shell does not show its blocks"));
		chunk_mesh_destroy(mesh);
		/* Water counts too, and an empty chunk draws nothing. */
		if (!mesh_box(mesh, 3, 70, 3, 4, 70, 4, VOXEL_GENERATOR_WATER_BLOCK, false))
			return (fail("could not mesh water"));
		stats = mesh_stats_of(mesh);
		if (stats.cubes != 4U || stats.triangles == 0U)
			return (fail("water blocks are not counted"));
		chunk_mesh_destroy(mesh);
		if (chunk_mesh_initialize(mesh) != FT_ERR_SUCCESS)
			return (fail("could not make an empty mesh"));
		stats = mesh_stats_of(mesh);
		if (stats.cubes != 0U || stats.triangles != 0U)
			return (fail("an empty chunk reports geometry"));
		chunk_mesh_destroy(mesh);
		return (0);
	}

	/* Draws the overlay and returns the lowest row that has a lit pixel. */
	static int overlay_bottom_row(const RenderDebug &debug, std::vector<uint32_t> &pixels)
	{
		ft_render_framebuffer framebuffer;
		int bottom = -1;

		framebuffer.width = VoxelRenderer::OVERLAY_W;
		framebuffer.height = VoxelRenderer::OVERLAY_H;
		framebuffer.pixels = pixels.data();
		std::fill(pixels.begin(), pixels.end(), 0U);
		DebugOverlayRenderer::draw_debug_overlay(framebuffer, &debug);
		for (int row = 0; row < VoxelRenderer::OVERLAY_H; ++row)
			for (int column = 0; column < VoxelRenderer::OVERLAY_W; ++column)
				if (pixels[static_cast<std::size_t>(row * VoxelRenderer::OVERLAY_W + column)] != 0U)
				{
					bottom = row;
					break ;
				}
		return (bottom);
	}

	static int check_overlay()
	{
		std::vector<uint32_t> first(static_cast<std::size_t>(VoxelRenderer::OVERLAY_W)
			* static_cast<std::size_t>(VoxelRenderer::OVERLAY_H));
		std::vector<uint32_t> second(first.size());
		RenderDebug debug;
		RenderDebug other;

		FontRenderer::instance().load(22.0f);

		debug.fps = 60.0;
		debug.frame_ms = 16.6;
		debug.visible_chunks = 123;
		debug.visible_triangles = 456789U;
		debug.visible_cubes = 98765U;
		debug.loaded_chunks = 797;
		debug.render_distance = 260;
		debug.camera_speed = 1.0;
		debug.boost_speed = 20.0;
		std::snprintf(debug.biome_name, sizeof(debug.biome_name), "%s", "PLAINS");
		std::snprintf(debug.seed, sizeof(debug.seed), "%s", "integration");
		debug.ram_mb = 900U;
		debug.vram_approx_mb = 300U;
		other = debug;
		other.visible_triangles = 12U;
		other.visible_cubes = 7U;
		/* Everything, including the last line, fits inside the buffer. */
		if (overlay_bottom_row(debug, first) < 380)
			return (fail("the overlay is shorter than its lines"));
		if (overlay_bottom_row(debug, first) >= VoxelRenderer::OVERLAY_H - 4)
			return (fail("the overlay runs off the bottom of its buffer"));
		/* The counters are really drawn: other numbers give another picture. */
		overlay_bottom_row(debug, first);
		overlay_bottom_row(other, second);
		if (first == second)
			return (fail("the triangle and cube counters are not drawn"));
		return (0);
	}

	static int check_roster()
	{
		PlayerRoster roster;
		char lines[PlayerRoster::MAXIMUM_PLAYERS + 1U][PlayerRoster::LINE_LENGTH];
		std::size_t written;

		roster.reset("ALEX");
		if (roster.count() != 1U || !roster.entry(0).local
			|| std::strcmp(roster.entry(0).name, "ALEX") != 0)
			return (fail("a new roster is not just the local player"));
		/* Remote players follow, in join order, with their ping. */
		if (!roster.add(7U, "STEVE", 31) || !roster.add(9U, "KAI", 120) || roster.count() != 3U)
			return (fail("players cannot join the roster"));
		if (std::strcmp(roster.entry(1).name, "STEVE") != 0
			|| std::strcmp(roster.entry(2).name, "KAI") != 0)
			return (fail("the roster is not in join order"));
		if (roster.add(0U, "IMPOSTOR", 1))
			return (fail("a remote player took the local player's id"));
		/* Joining twice updates instead of duplicating. */
		roster.add(7U, "STEVE2", 44);
		if (roster.count() != 3U || std::strcmp(roster.entry(1).name, "STEVE2") != 0
			|| roster.entry(1).ping_ms != 44)
			return (fail("a repeated join duplicates the player"));
		if (!roster.update_ping(9U, 77) || roster.entry(2).ping_ms != 77 || roster.update_ping(99U, 1))
			return (fail("ping updates are wrong"));
		written = roster.format_lines(lines, PlayerRoster::MAXIMUM_PLAYERS + 1U);
		if (written != 4U || std::strcmp(lines[0], "PLAYERS  3/16") != 0
			|| std::strcmp(lines[1], "ALEX (YOU)") != 0 || std::strcmp(lines[2], "STEVE2  44 MS") != 0
			|| std::strcmp(lines[3], "KAI  77 MS") != 0)
			return (fail("the roster text is wrong"));
		/* Leaving closes the gap; the local player cannot leave. */
		if (!roster.remove(7U) || roster.count() != 2U || std::strcmp(roster.entry(1).name, "KAI") != 0
			|| roster.remove(7U) || roster.remove(0U))
			return (fail("players cannot leave the roster correctly"));
		/* The list has a limit. */
		for (uint32_t id = 100U; id < 140U; ++id)
			roster.add(id, "FILL", 5);
		if (roster.count() != PlayerRoster::MAXIMUM_PLAYERS)
			return (fail("the roster does not stop at its limit"));
		if (roster.format_lines(lines, 3U) != 3U)
			return (fail("the roster text ignores the line limit"));
		return (0);
	}

	static int check_player_list_overlay()
	{
		std::vector<uint32_t> pixels(static_cast<std::size_t>(VoxelRenderer::OVERLAY_W)
			* static_cast<std::size_t>(VoxelRenderer::OVERLAY_H));
		std::vector<uint32_t> other_pixels(pixels.size());
		RenderDebug debug;
		PlayerRoster roster;
		char lines[PlayerRoster::MAXIMUM_PLAYERS + 1U][PlayerRoster::LINE_LENGTH];
		int statistics_only;
		int list_only;
		int both;

		FontRenderer::instance().load(22.0f);
		debug.fps = 60.0;
		debug.visible_triangles = 1000U;
		roster.reset("ALEX");
		roster.add(2U, "STEVE", 20);
		roster.add(3U, "KAI", 90);
		debug.player_line_count = static_cast<uint32_t>(roster.format_lines(lines, 17U));
		for (uint32_t index = 0; index < debug.player_line_count; ++index)
			std::snprintf(debug.player_lines[index], sizeof(debug.player_lines[index]), "%s", lines[index]);
		/* Hidden: nothing of the list is drawn. */
		debug.player_list_visible = false;
		statistics_only = overlay_bottom_row(debug, pixels);
		overlay_bottom_row(debug, other_pixels);
		/* On its own, the list sits at the top and is short. */
		debug.statistics_visible = false;
		debug.player_list_visible = true;
		list_only = overlay_bottom_row(debug, other_pixels);
		if (list_only < 40 || list_only > 12 + 24 * 5)
			return (fail("the player list on its own is the wrong size"));
		/* With the statistics, it goes below them. */
		debug.statistics_visible = true;
		both = overlay_bottom_row(debug, other_pixels);
		if (both <= statistics_only + 40 || both >= VoxelRenderer::OVERLAY_H - 4)
			return (fail("the player list does not fit below the statistics"));
		/* Different players draw a different list. */
		debug.player_line_count = 1U;
		overlay_bottom_row(debug, pixels);
		debug.player_line_count = 4U;
		overlay_bottom_row(debug, other_pixels);
		if (pixels == other_pixels)
			return (fail("the player names are not drawn"));
		return (0);
	}
}

namespace
{
	static int hud_fail(const char *message)
	{
		std::fprintf(stderr, "interface: %s\n", message);
		return (1);
	}

	/* Minecraft's placement rules for picked-up items and its mouse rules
	 * on the inventory screen. Item 900 stacks to 1, like a tool; item 800
	 * to 16, like an egg; everything else to 64. */
	static int check_hotbar_layout()
	{
		typedef InventoryLayout::Area Area;
		InventoryLayout layout;
		std::map<int32_t, int32_t> counts;

		layout.set_max_stack([](int32_t item_id) -> int32_t
			{ return (item_id == 900 ? 1 : item_id == 800 ? 16 : 64); });
		counts[100] = 5;
		counts[200] = 70;
		layout.sync(counts);
		if (layout.slot(0).item_id != 100 || layout.slot(0).count != 5
			|| layout.slot(1).item_id != 200 || layout.slot(1).count != 64
			|| layout.slot(2).item_id != 200 || layout.slot(2).count != 6)
			return (hud_fail("pickups do not fill stacks of 64 from the left"));
		counts[900] = 2;
		layout.sync(counts);
		if (layout.slot(3).item_id != 900 || layout.slot(4).item_id != 900
			|| layout.slot(3).count != 1)
			return (hud_fail("tools stack"));
		/* Using up an item frees its slot; the others stay where they are. */
		counts.erase(100);
		counts[300] = 1;
		layout.sync(counts);
		if (layout.slot(0).item_id != 300 || layout.slot(1).item_id != 200)
			return (hud_fail("a used-up item's slot is not reused in place"));
		/* Full hotbar: the next item goes to the top row of the inventory. */
		for (int32_t item = 1; item <= 5; ++item)
			counts[1000 + item] = item;
		layout.sync(counts);
		if (layout.slot(InventoryLayout::HOTBAR_SIZE).empty()
			|| layout.totals() != counts)
			return (hud_fail("items beyond the hotbar do not go to the inventory"));

		/* Clicks. */
		layout.clear();
		counts.clear();
		counts[200] = 40;
		counts[800] = 10;
		layout.sync(counts);
		layout.right_click(Area::SLOT, 0);
		if (layout.cursor().count != 20 || layout.slot(0).count != 20)
			return (hud_fail("right click does not pick up half"));
		layout.right_click(Area::SLOT, 20);
		if (layout.slot(20).count != 1 || layout.cursor().count != 19)
			return (hud_fail("right click does not put down one"));
		layout.left_click(Area::SLOT, 0);
		if (!layout.cursor().empty() || layout.slot(0).count != 39)
			return (hud_fail("left click does not merge into a stack"));
		layout.left_click(Area::SLOT, 1);
		layout.left_click(Area::SLOT, 0);
		if (layout.slot(0).item_id != 800 || layout.cursor().item_id != 200)
			return (hud_fail("left click does not swap different items"));
		layout.left_click(Area::SLOT, 1);
		if (layout.totals() != counts)
			return (hud_fail("clicks lost or made items"));
		layout.shift_click(Area::SLOT, 0);
		if (!layout.slot(0).empty() || layout.slot(InventoryLayout::HOTBAR_SIZE)
				.item_id != 800)
			return (hud_fail("shift click does not move the hotbar to the rows"));
		layout.swap_with_hotbar(Area::SLOT, InventoryLayout::HOTBAR_SIZE, 4);
		if (layout.slot(4).item_id != 800)
			return (hud_fail("a number key does not swap with the hotbar"));
		/* The 2 by 2 grid: put items in, close, everything comes back. */
		layout.left_click(Area::SLOT, 1);
		layout.right_click(Area::GRID, 0);
		layout.right_click(Area::GRID, 1);
		if (layout.grid(0).count != 1 || layout.grid(1).count != 1)
			return (hud_fail("items cannot be put in the crafting grid"));
		layout.consume_grid();
		counts[200] -= 2;
		if (!layout.grid(0).empty() || layout.totals() != counts)
			return (hud_fail("crafting does not take one of each ingredient"));
		layout.right_click(Area::GRID, 3);
		(void)layout.return_grid_and_cursor();
		if (!layout.cursor().empty() || !layout.grid(3).empty()
			|| layout.totals() != counts)
			return (hud_fail("closing the screen does not return the grid"));
		layout.select(4);
		layout.scroll(1);
		if (layout.selected() != 5)
			return (hud_fail("scrolling does not move the selection"));
		layout.select(0);
		layout.scroll(-1);
		if (layout.selected() != 8)
			return (hud_fail("scrolling left of the first slot does not wrap"));
		layout.select(42);
		if (layout.selected() != 8)
			return (hud_fail("an invalid slot number changed the selection"));
		return (0);
	}

	static uint32_t pixel(const HudCanvas &canvas, int x, int y)
	{
		return (canvas.pixels()[static_cast<std::size_t>(y) * HudCanvas::WIDTH
			+ static_cast<std::size_t>(x)]);
	}

	/* The HUD picture: hearts, slots, icons and counts land where
	 * Minecraft puts them. FT_VOX_HUD_PREVIEW=path writes it as a PPM. */
	static int check_hud_canvas()
	{
		HudCanvas canvas;
		HudState state = {};

		state.visible = true;
		state.selected = 2;
		state.health = 15;
		state.max_health = 20;
		state.slots[0] = {1, VOXEL_GENERATOR_STONE_BLOCK, 64};
		state.slots[1] = {2, VOXEL_GENERATOR_RED_FLOWER_BLOCK, 3};
		state.slots[2] = {3, 0U, 1};
		if (!canvas.update(state) || canvas.update(state))
			return (hud_fail("the HUD redraws when nothing changed"));
		/* Heart 0 is full, heart 7 half, heart 9 empty: the left half of
		 * heart 7 is red, its right half and heart 9 are grey. */
		const uint32_t full = pixel(canvas, 2, 3);
		const uint32_t half_left = pixel(canvas, 7 * 8 + 1, 3);
		const uint32_t half_right = pixel(canvas, 7 * 8 + 5, 3);
		const uint32_t empty = pixel(canvas, 9 * 8 + 2, 3);
		if (((full >> 16U) & 0xFFU) < 0xC0U || half_left != full
			|| half_right == full || empty == full)
			return (hud_fail("hearts do not show 15 of 20 points"));
		/* The selected slot's frame is bright; others are not. */
		if ((pixel(canvas, 2 * 20, HudCanvas::HOTBAR_TOP + 10) & 0xFFFFFFU) < 0xE0E0E0U
			|| (pixel(canvas, 5 * 20 + 1, HudCanvas::HOTBAR_TOP + 10) & 0xFFFFFFU) >= 0xE0E0E0U)
			return (hud_fail("the selected slot is not framed"));
		/* An item icon covers the middle of its slot; an empty slot shows
		 * the translucent background. */
		if ((pixel(canvas, 1 + 10, HudCanvas::HOTBAR_TOP + 9) >> 24U) != 0xFFU
			|| (pixel(canvas, 1 + 6 * 20 + 10, HudCanvas::HOTBAR_TOP + 10) >> 24U) == 0xFFU)
			return (hud_fail("item icons are not drawn in their slots"));
		/* "64" in white in the stone slot's bottom right corner. */
		bool white = false;
		for (int y = HudCanvas::HOTBAR_TOP + 14; y < HudCanvas::HOTBAR_TOP + 21; ++y)
			for (int x = 12; x < 21; ++x)
				white = white || pixel(canvas, x, y) == 0xFFFFFFFFU;
		if (!white)
			return (hud_fail("the stack count is not drawn"));
		const char *preview = std::getenv("FT_VOX_HUD_PREVIEW");
		if (preview != nullptr && preview[0] != '\0')
		{
			FILE *file = std::fopen(preview, "wb");
			if (file != nullptr)
			{
				std::fprintf(file, "P6\n%d %d\n255\n", HudCanvas::WIDTH * 4,
					HudCanvas::HEIGHT * 4);
				for (int y = 0; y < HudCanvas::HEIGHT * 4; ++y)
					for (int x = 0; x < HudCanvas::WIDTH * 4; ++x)
					{
						const uint32_t argb = pixel(canvas, x / 4, y / 4);
						const uint32_t alpha = argb >> 24U;
						/* Over a sky blue background. */
						const unsigned char rgb[3] = {
							static_cast<unsigned char>((((argb >> 16U) & 0xFFU) * alpha + 120U * (255U - alpha)) / 255U),
							static_cast<unsigned char>((((argb >> 8U) & 0xFFU) * alpha + 170U * (255U - alpha)) / 255U),
							static_cast<unsigned char>(((argb & 0xFFU) * alpha + 240U * (255U - alpha)) / 255U)};
						std::fwrite(rgb, 1, 3, file);
					}
				std::fclose(file);
			}
		}
		return (0);
	}
}

namespace
{
	static MenuCanvas::MenuInput menu_click(int x, int y)
	{
		MenuCanvas::MenuInput in = {};
		in.mouse_x = x + 4;
		in.mouse_y = y + 4;
		in.mouse_clicked = true;
		in.mouse_down = true;
		return (in);
	}

	/* The title screen, Options and the Game Menu work like Minecraft's. */
	static int check_menus()
	{
		MenuController controller;
		Settings &settings = Settings::instance();
		int x = 0;
		int y = 0;
		int w = 0;

		controller.show_main_menu();
		MainMenuScene::button_rect(MainMenuScene::OPTIONS, &x, &y, &w);
		controller.update(menu_click(x, y));
		if (controller.phase() != MenuController::Phase::SETTINGS)
			return (hud_fail("Options... does not open the options"));
		const bool fps = settings.fps_overlay();
		OptionsPanel::control_rect(OptionsPanel::FPS_OVERLAY, &x, &y, &w);
		controller.update(menu_click(x, y));
		controller.update(MenuCanvas::MenuInput());
		if (settings.fps_overlay() == fps)
			return (hud_fail("the FPS overlay button does not toggle"));
		settings.set_fps_overlay(fps);
		const bool speeds = settings.minecraft_speeds();
		OptionsPanel::control_rect(OptionsPanel::MOVEMENT, &x, &y, &w);
		controller.update(menu_click(x, y));
		controller.update(MenuCanvas::MenuInput());
		if (settings.minecraft_speeds() == speeds)
			return (hud_fail("the movement button does not toggle"));
		settings.set_minecraft_speeds(speeds);
		/* The slider changes the distance only when let go. */
		const int distance = settings.render_distance();
		OptionsPanel::control_rect(OptionsPanel::RENDER_DISTANCE, &x, &y, &w);
		MenuCanvas::MenuInput drag = menu_click(x, y);
		drag.mouse_x = x;
		controller.update(drag);
		if (settings.render_distance() != distance)
			return (hud_fail("the render distance changes while dragging"));
		MenuCanvas::MenuInput release = {};
		release.mouse_x = x;
		release.mouse_y = y + 4;
		controller.update(release);
		if (settings.render_distance() != WorldCoordinates::MIN_RENDER_DISTANCE)
			return (hud_fail("letting go of the slider does not apply it"));
		settings.set_render_distance(distance);
		OptionsPanel::control_rect(OptionsPanel::DONE, &x, &y, &w);
		controller.update(menu_click(x, y));
		if (controller.phase() != MenuController::Phase::MAIN_MENU)
			return (hud_fail("Done does not return to the title screen"));
		/* The Game Menu. */
		controller.show_in_game_settings();
		InGameSettingsScene::button_rect(InGameSettingsScene::OPTIONS, &x, &y, &w);
		controller.update(menu_click(x, y));
		MenuCanvas::MenuInput escape = {};
		escape.key_escape = true;
		controller.update(escape);
		if (controller.dismissed_in_game())
			return (hud_fail("Esc in the game's options leaves the game menu"));
		controller.update(escape);
		if (!controller.dismissed_in_game())
			return (hud_fail("Esc in the game menu does not resume"));
		controller.clear_flags();
		controller.show_in_game_settings();
		InGameSettingsScene::button_rect(InGameSettingsScene::SAVE_AND_QUIT,
			&x, &y, &w);
		controller.update(menu_click(x, y));
		if (!controller.wants_main_menu())
			return (hud_fail("Save and Quit to Title does not leave the world"));
		return (0);
	}
}

int InterfaceValidator::validate() const
{
	if (check_hotbar_layout() != 0 || check_hud_canvas() != 0
		|| check_menus() != 0)
		return (1);
	if (check_mesh_stats() != 0 || check_overlay() != 0 || check_roster() != 0
		|| check_player_list_overlay() != 0)
		return (1);
	std::printf("interface: ok triangle and cube counts, statistics overlay, player list, hotbar, hearts, menus\n");
	return (0);
}
