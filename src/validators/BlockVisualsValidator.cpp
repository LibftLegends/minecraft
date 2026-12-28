#include "../../src/validators/BlockVisualsValidator.hpp"
#include "../../src/assets/ProceduralTiles.hpp"
#include "../../src/assets/TextureAtlas.hpp"
#include "../../src/gpur/GpuTextureAtlas.hpp"
#include <cstdio>
#include <set>
#include <vector>

BlockVisualsValidator::BlockVisualsValidator()
{
}

BlockVisualsValidator::BlockVisualsValidator(const BlockVisualsValidator &other)
	: IValidator(other)
{
	*this = other;
}

BlockVisualsValidator::~BlockVisualsValidator()
{
}

BlockVisualsValidator &BlockVisualsValidator::operator=(
	const BlockVisualsValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	static int fail(const char *message, uint32_t block_id)
	{
		std::fprintf(stderr, "block-visuals: %s (block %u)\n", message, block_id);
		return (1);
	}

	/* Share of a tile's pixels that are see-through. */
	static double cutout_share(const TextureAtlas &atlas, int32_t tile_x, int32_t tile_y)
	{
		std::size_t cutout = 0;
		std::size_t total = 0;

		for (int32_t y = 0; y < atlas.get_tile_height(); ++y)
			for (int32_t x = 0; x < atlas.get_tile_width(); ++x)
			{
				const uint32_t pixel = atlas.pixel_at(tile_x * atlas.get_tile_width() + x,
						tile_y * atlas.get_tile_height() + y);

				if ((pixel & ProceduralTiles::CUTOUT_FLAG) != 0U)
					++cutout;
				++total;
			}
		return (static_cast<double>(cutout) / static_cast<double>(total));
	}

	static bool is_cutout_block(uint32_t block_id)
	{
		return (voxel_block_is_cross_plant(block_id) == FT_TRUE
			|| block_id == VOXEL_GENERATOR_GLASS_BLOCK
			|| block_id == VOXEL_GENERATOR_LADDER_BLOCK);
	}

	static int check_tiles()
	{
		const TextureAtlas &atlas = TextureAtlas::instance();
		std::set<uint32_t> plant_tiles;

		if (!atlas.is_loaded())
		{
			std::fprintf(stderr, "block-visuals: the texture atlas did not load\n");
			return (1);
		}
		if (atlas.get_width() != 8 * atlas.get_tile_width()
			|| atlas.get_height() != (8 + ProceduralTiles::ROWS) * atlas.get_tile_height())
		{
			std::fprintf(stderr, "block-visuals: the atlas has the wrong size %dx%d\n",
				atlas.get_width(), atlas.get_height());
			return (1);
		}
		for (uint32_t block_id = 1U; block_id < VOXEL_BUILTIN_BLOCK_COUNT; ++block_id)
		{
			for (uint8_t face = 0U; face < 6U; ++face)
			{
				int32_t tile_x = -1;
				int32_t tile_y = -1;
				double share;

				TextureAtlas::atlas_tile_for_block(block_id, face, &tile_x, &tile_y);
				if (tile_x < 0 || tile_x >= 8 || tile_y < 0 || tile_y >= 8 + ProceduralTiles::ROWS)
					return (fail("a block's tile is outside the atlas", block_id));
				share = cutout_share(atlas, tile_x, tile_y);
				if (is_cutout_block(block_id))
				{
					/* Ladders and glass keep their frame; plants are mostly air. */
					if (share < 0.05 || share > 0.97)
						return (fail("a cut-out block has no sensible cut-out", block_id));
				}
				else if (share > 0.0)
					return (fail("a solid block's tile has see-through pixels", block_id));
			}
			if (voxel_block_is_cross_plant(block_id) == FT_TRUE)
			{
				int32_t tile_x = 0;
				int32_t tile_y = 0;

				TextureAtlas::atlas_tile_for_block(block_id, 0U, &tile_x, &tile_y);
				plant_tiles.insert(static_cast<uint32_t>(tile_y * 8 + tile_x));
			}
		}
		/* Every plant has a tile of its own (shrub, reeds, saplings...). */
		{
			std::size_t plants = 0;

			for (uint32_t block_id = 1U; block_id < VOXEL_BUILTIN_BLOCK_COUNT; ++block_id)
				if (voxel_block_is_cross_plant(block_id) == FT_TRUE)
					++plants;
			if (plant_tiles.size() != plants)
			{
				std::fprintf(stderr, "block-visuals: %zu plants share %zu tiles\n", plants,
					plant_tiles.size());
				return (1);
			}
		}
		/* The generated tiles are deterministic and all different. */
		{
			std::set<std::vector<uint32_t> > seen;

			for (int32_t tile = 0; tile < static_cast<int32_t>(ProceduralTiles::TILE_COUNT); ++tile)
			{
				const std::vector<uint32_t> first = ProceduralTiles::render(
						static_cast<ProceduralTiles::Tile>(tile));

				if (first != ProceduralTiles::render(static_cast<ProceduralTiles::Tile>(tile)))
				{
					std::fprintf(stderr, "block-visuals: tile %d is not deterministic\n", tile);
					return (1);
				}
				if (!seen.insert(first).second)
				{
					std::fprintf(stderr, "block-visuals: tile %d repeats another tile\n", tile);
					return (1);
				}
			}
		}
		return (0);
	}

	static int check_block_table()
	{
		const TextureAtlas &atlas = TextureAtlas::instance();
		std::vector<float> table;
		const std::size_t width = static_cast<std::size_t>(GpuTextureAtlas::BLOCK_CAPACITY)
			* GpuTextureAtlas::FACE_COUNT;

		GpuTextureAtlas::build_block_table(atlas, table);
		if (table.size() != width * 2U * 4U)
		{
			std::fprintf(stderr, "block-visuals: the block table has the wrong size\n");
			return (1);
		}
		for (uint32_t block_id = 0U; block_id < static_cast<uint32_t>(GpuTextureAtlas::BLOCK_CAPACITY);
			++block_id)
		{
			const bool water = table[(width + block_id) * 4U + 3U] > 0.5f;
			const bool should_be_water = voxel_block_is_water_fluid(block_id) == FT_TRUE;

			if (water != should_be_water)
				return (fail("the water flag is wrong in the block table", block_id));
			if (block_id == 0U || block_id >= VOXEL_BUILTIN_BLOCK_COUNT)
				continue ;
			for (int face = 0; face < GpuTextureAtlas::FACE_COUNT; ++face)
			{
				const std::size_t index = (static_cast<std::size_t>(block_id)
						* GpuTextureAtlas::FACE_COUNT + static_cast<std::size_t>(face)) * 4U;

				if (table[index] < 0.0f || table[index + 1] < 0.0f
					|| table[index] + table[index + 2] > 1.0001f
					|| table[index + 1] + table[index + 3] > 1.0001f
					|| table[index + 2] <= 0.0f || table[index + 3] <= 0.0f)
					return (fail("a block's atlas region is invalid", block_id));
			}
		}
		/* The water-like blocks, and only those. */
		if (voxel_block_is_water_fluid(VOXEL_GENERATOR_FLOWING_WATER_3_BLOCK) != FT_TRUE
			|| voxel_block_is_water_fluid(VOXEL_GENERATOR_LAVA_BLOCK) != FT_FALSE)
			return (fail("water detection is wrong", 0U));
		return (0);
	}

	static uint32_t vertices_of(const chunk_mesh &mesh, uint32_t block_id)
	{
		uint32_t count = 0U;

		for (ft_size_t index = 0; index < mesh.vertices.size(); ++index)
			if (mesh.vertices[index].block_id == block_id)
				++count;
		return (count);
	}

	static int check_meshes()
	{
		game_voxel_chunk chunk;
		chunk_mesh mesh;

		if (chunk.initialize() != FT_ERR_SUCCESS || chunk_mesh_initialize(mesh) != FT_ERR_SUCCESS)
			return (fail("could not set up a chunk", 0U));
		/* A plant: two quads crossing, each from both sides. */
		chunk.write_block(4, 60, 4, VOXEL_GENERATOR_SAPLING_OAK_BLOCK);
		chunk_mesh_generate_from_chunk(mesh, chunk);
		if (mesh.vertices.size() != 16U || mesh.solid_indices.size() != 24U
			|| mesh.water_indices.size() != 0U)
			return (fail("a sapling is not two crossed quads", VOXEL_GENERATOR_SAPLING_OAK_BLOCK));
		/* The quads really cross: their corners reach opposite corners of
		 * the block. */
		{
			bool low_corner = false;
			bool high_corner = false;

			for (ft_size_t index = 0; index < mesh.vertices.size(); ++index)
			{
				const chunk_mesh_vertex &vertex = mesh.vertices[index];

				if (vertex.coordinate_x == 4U && vertex.coordinate_z == 4U)
					low_corner = true;
				if (vertex.coordinate_x == 5U && vertex.coordinate_z == 5U)
					high_corner = true;
			}
			if (!low_corner || !high_corner)
				return (fail("the plant quads do not span the block", 0U));
		}
		chunk_mesh_destroy(mesh);
		/* Every crossed plant must leave the supporting face exposed.
		 * Sample the light in the plant cell, not inside the ground. */
		voxel_light_chunk light;
		if (light.initialize(0U) != FT_ERR_SUCCESS
			|| light.set(4, 60, 4, voxel_light_pack(15U, 0U)) != FT_ERR_SUCCESS
			|| chunk.write_block(4, 59, 4, VOXEL_GENERATOR_GRASS_BLOCK) != FT_ERR_SUCCESS)
			return (fail("could not set up lit grass", 0U));
		for (uint32_t plant = 1U; plant < VOXEL_BUILTIN_BLOCK_COUNT; ++plant)
		{
			if (!voxel_block_is_cross_plant(plant))
				continue ;
			if (chunk.write_block(4, 60, 4, plant) != FT_ERR_SUCCESS
				|| chunk_mesh_initialize(mesh) != FT_ERR_SUCCESS
				|| chunk_mesh_generate_from_chunk_with_light(mesh, chunk, light) != FT_ERR_SUCCESS)
				return (fail("could not mesh plant over grass", plant));
			int lit_top = 0;
			for (ft_size_t index = 0U; index < mesh.vertices.size(); ++index)
			{
				const auto &vertex = mesh.vertices[index];
				if (vertex.block_id == VOXEL_GENERATOR_GRASS_BLOCK
					&& vertex.face == CHUNK_MESH_FACE_UP && vertex.coordinate_y == 60U
					&& voxel_light_sky(vertex.packed_light) == 15U)
					++lit_top;
			}
			const bool valid = lit_top == 4 && vertices_of(mesh, VOXEL_GENERATOR_GRASS_BLOCK) == 24U
				&& vertices_of(mesh, plant) == 16U;
			chunk_mesh_destroy(mesh);
			if (!valid)
				return (fail("plant obscures or darkens the face below it", plant));
		}
		light.destroy();
		/* Flowing water is water: translucent partition, sides shown. */
		chunk.write_block(4, 60, 4, VOXEL_GENERATOR_FLOWING_WATER_3_BLOCK);
		chunk_mesh_initialize(mesh);
		chunk_mesh_generate_from_chunk(mesh, chunk);
		if (mesh.water_indices.size() != 5U * 6U)
			return (fail("flowing water over grass is not a top and four sides",
					VOXEL_GENERATOR_FLOWING_WATER_3_BLOCK));
		chunk_mesh_destroy(mesh);
		/* Water beside water has no wall between the two. */
		chunk.write_block(5, 60, 4, VOXEL_GENERATOR_WATER_BLOCK);
		chunk_mesh_initialize(mesh);
		chunk_mesh_generate_from_chunk(mesh, chunk);
		if (mesh.water_indices.size() != 8U * 6U)
			return (fail("two neighbouring waters keep a wall between them", 0U));
		chunk_mesh_destroy(mesh);
		return (0);
	}
}

int BlockVisualsValidator::validate() const
{
	if (check_tiles() != 0 || check_block_table() != 0 || check_meshes() != 0)
		return (1);
	std::printf("block-visuals: ok tiles, cut-outs, block table, plant and water meshes\n");
	return (0);
}
