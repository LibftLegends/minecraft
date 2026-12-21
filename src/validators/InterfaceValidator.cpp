#include "../../src/validators/InterfaceValidator.hpp"
#include "../../src/debug/DebugOverlayRenderer.hpp"
#include "../../src/debug/RenderDebug.hpp"
#include "../../src/font/FontRenderer.hpp"
#include "../../src/meshes/MeshStats.hpp"
#include "../../src/render/VoxelRenderer.hpp"
#include <cstdio>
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
}

int InterfaceValidator::validate() const
{
	if (check_mesh_stats() != 0 || check_overlay() != 0)
		return (1);
	std::printf("interface: ok triangle and cube counts, statistics overlay\n");
	return (0);
}
