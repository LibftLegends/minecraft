#ifndef PROCEDURAL_TILES_HPP
# define PROCEDURAL_TILES_HPP

# include <cstdint>
# include <vector>

/*
 * Textures for the blocks the painted atlas has no tile for: building blocks,
 * the workbench and furnace, crops, saplings, flowers and the like. They are
 * drawn from noise and a few shapes the first time the atlas is loaded and
 * appended below its last row, in the same noisy hand-painted style, so there
 * are no new image files to ship.
 *
 * Pixels are 0x00RRGGBB like the rest of the atlas; a pixel with a non-zero
 * top byte (CUTOUT_FLAG) is see-through. Plants and glass use that, and the
 * GPU turns it into an alpha test so a sapling is two crossed quads with a
 * sapling drawn on them rather than a cube.
 */
class ProceduralTiles
{
  public:
	static constexpr uint32_t CUTOUT_FLAG = 0xFF000000U;
	static constexpr int32_t COLUMNS = 8;
	/* Rows added below the painted atlas. */
	static constexpr int32_t ROWS = 5;
	/* First row of the generated region, in tiles from the top. */
	static constexpr int32_t FIRST_ROW = 8;

	enum Tile : int32_t
	{
		/* row 8 */
		PLANKS = 0, COBBLESTONE, GLASS, HAY_SIDE, HAY_TOP, PATH_TOP,
		PATH_SIDE, BOOKSHELF_SIDE,
		/* row 9 */
		WORKBENCH_TOP, WORKBENCH_SIDE, FARMLAND_SIDE, FURNACE_FRONT,
		FURNACE_SIDE, FARMLAND_TOP, LAVA, LADDER,
		/* row 10 */
		RED_FLOWER, YELLOW_FLOWER, TALL_GRASS, FERN, DEAD_BUSH,
		RED_MUSHROOM, BROWN_MUSHROOM, SEAGRASS,
		/* row 11 */
		SAPLING_OAK, SAPLING_BIRCH, SAPLING_PINE, WHEAT_YOUNG, WHEAT_RIPE,
		REED_RIPE, REED_YOUNG, TORCH,
		/* row 12 */
		TRAPDOOR, SHRUB,
		TILE_COUNT
	};

	/* Column and row (in the whole atlas) of a generated tile. */
	static void position_of(Tile tile, int32_t *column, int32_t *row);
	/* Appends ROWS rows of `tile_width` x `tile_height` tiles to the atlas
	 * pixels (which must be COLUMNS tiles wide), updating `height`. */
	static void append_to(std::vector<uint32_t> &pixels, int32_t width,
		int32_t &height, int32_t tile_width, int32_t tile_height);
	/* One generated tile at 48 x 48, for tests. */
	static std::vector<uint32_t> render(Tile tile);
};

#endif
