#ifndef GPUR_TEXTURE_ATLAS_HPP
# define GPUR_TEXTURE_ATLAS_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif
# include "../../src/assets/TextureAtlas.hpp"
# include "../../src/frame/RendererColor.hpp"
# include "../ft_vox.hpp"

class GpuTextureAtlas
{
  public:
	GpuTextureAtlas();
	GpuTextureAtlas(const GpuTextureAtlas &other);
	~GpuTextureAtlas();
	GpuTextureAtlas &operator=(const GpuTextureAtlas &other);

	bool upload(const TextureAtlas &atlas);
	void bind(int unit) const;
	void destroy();
	bool is_loaded() const;

	/* A texture with one row of atlas regions (u, v, width, height) for every
	 * block face, and one row of per-block data: the fallback colour used
	 * when the atlas is missing, and a flag for water. Covers every block id
	 * up to BLOCK_CAPACITY, so new blocks need no shader change. */
	static constexpr int BLOCK_CAPACITY = 256;
	bool upload_block_table(const TextureAtlas &atlas);
	void bind_block_table(int unit) const;
	/* Fills `table` (4 floats per texel, FACE_COUNT * BLOCK_CAPACITY texels
	 * per row, two rows) as upload_block_table would. */
	static void build_block_table(const TextureAtlas &atlas,
		std::vector<float> &table);
	static constexpr int FACE_COUNT = 6;

  private:
	GLuint _tex;
	GLuint _table_tex;
	bool _loaded;
};

#endif
