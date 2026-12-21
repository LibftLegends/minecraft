#include "../../src/gpur/GpuTextureAtlas.hpp"
#include <algorithm>

GpuTextureAtlas::GpuTextureAtlas() : _tex(0), _table_tex(0), _loaded(false)
{
}

GpuTextureAtlas::GpuTextureAtlas(const GpuTextureAtlas &other) : _tex(0),
	_table_tex(0), _loaded(false)
{
	(void)other;
}

GpuTextureAtlas::~GpuTextureAtlas()
{
	destroy();
}

GpuTextureAtlas &GpuTextureAtlas::operator=(const GpuTextureAtlas &other)
{
	(void)other;
	return (*this);
}

bool GpuTextureAtlas::upload(const TextureAtlas &atlas)
{
	int			w;
	int			h;
	uint32_t	px;

	destroy();
	if (atlas.is_loaded() == false)
		return (false);
	w = atlas.get_width();
	h = atlas.get_height();
	if (w <= 0 || h <= 0)
		return (false);
	std::vector<uint8_t> rgba;
	rgba.reserve(static_cast<size_t>(w * h * 4));
	for (int y = 0; y < h; ++y)
	{
		for (int x = 0; x < w; ++x)
		{
			px = atlas.pixel_at(x, y);
			rgba.push_back(static_cast<uint8_t>((px >> 16) & 0xFFU));
			rgba.push_back(static_cast<uint8_t>((px >> 8) & 0xFFU));
			rgba.push_back(static_cast<uint8_t>(px & 0xFFU));
			/* New tiles mark see-through pixels in the top byte. */
			rgba.push_back(((px >> 24) & 0xFFU) != 0U ? 0x00U : 0xFFU);
		}
	}
	glGenTextures(1, &_tex);
	glBindTexture(GL_TEXTURE_2D, _tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE,
		rgba.data());
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
		GL_NEAREST_MIPMAP_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	glGenerateMipmap(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, 0);
	_loaded = true;
	return (true);
}

void GpuTextureAtlas::bind(int unit) const
{
	glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
	glBindTexture(GL_TEXTURE_2D, _loaded ? _tex : 0);
}

void GpuTextureAtlas::destroy()
{
	if (_table_tex != 0)
	{
		glDeleteTextures(1, &_table_tex);
		_table_tex = 0;
	}
	if (_tex != 0)
	{
		glDeleteTextures(1, &_tex);
		_tex = 0;
	}
	_loaded = false;
}

void GpuTextureAtlas::build_block_table(const TextureAtlas &atlas,
	std::vector<float> &table)
{
	const std::size_t width = static_cast<std::size_t>(BLOCK_CAPACITY) * FACE_COUNT;

	table.assign(width * 2U * 4U, 0.0f);
	for (uint32_t block_id = 0; block_id < static_cast<uint32_t>(BLOCK_CAPACITY);
		++block_id)
	{
		/* Row 1: fallback colour and the water flag. */
		const uint32_t colour = RendererColor::block_color(block_id,
				static_cast<uint8_t>(CHUNK_MESH_FACE_UP));
		const std::size_t data = (width + block_id) * 4U;

		table[data + 0] = static_cast<float>((colour >> 16) & 0xFFU) / 255.0f;
		table[data + 1] = static_cast<float>((colour >> 8) & 0xFFU) / 255.0f;
		table[data + 2] = static_cast<float>(colour & 0xFFU) / 255.0f;
		table[data + 3] = voxel_block_is_water_fluid(block_id) == FT_TRUE ? 1.0f : 0.0f;
		if (atlas.is_loaded() == false)
			continue ;
		for (int face = 0; face < FACE_COUNT; ++face)
		{
			const float atlas_width = static_cast<float>(atlas.get_width());
			const float atlas_height = static_cast<float>(atlas.get_height());
			const int tile_width = atlas.get_tile_width();
			const int tile_height = atlas.get_tile_height();
			const int margin_x = std::max(2, tile_width / 32);
			const int margin_y = std::max(2, tile_height / 32);
			int tile_x = 2;
			int tile_y = 2;
			const std::size_t index = (static_cast<std::size_t>(block_id)
					* FACE_COUNT + static_cast<std::size_t>(face)) * 4U;

			TextureAtlas::atlas_tile_for_block(block_id, static_cast<uint8_t>(face),
				&tile_x, &tile_y);
			table[index + 0] = static_cast<float>(tile_x * tile_width + margin_x) / atlas_width;
			table[index + 1] = static_cast<float>(tile_y * tile_height + margin_y) / atlas_height;
			table[index + 2] = static_cast<float>(tile_width - margin_x * 2) / atlas_width;
			table[index + 3] = static_cast<float>(tile_height - margin_y * 2) / atlas_height;
		}
	}
}

bool GpuTextureAtlas::upload_block_table(const TextureAtlas &atlas)
{
	std::vector<float> table;

	build_block_table(atlas, table);
	if (_table_tex != 0)
		glDeleteTextures(1, &_table_tex);
	glGenTextures(1, &_table_tex);
	glBindTexture(GL_TEXTURE_2D, _table_tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, BLOCK_CAPACITY * FACE_COUNT, 2, 0,
		GL_RGBA, GL_FLOAT, table.data());
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindTexture(GL_TEXTURE_2D, 0);
	return (true);
}

void GpuTextureAtlas::bind_block_table(int unit) const
{
	glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
	glBindTexture(GL_TEXTURE_2D, _table_tex);
	glActiveTexture(GL_TEXTURE0);
}

bool GpuTextureAtlas::is_loaded() const
{
	return (_loaded);
}
