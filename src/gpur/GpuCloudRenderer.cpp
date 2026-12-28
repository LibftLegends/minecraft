#include "../../src/gpur/GpuCloudRenderer.hpp"
#include <chrono>
#include <cmath>
#include <cstddef>

namespace
{
	static const uint64_t CLOUD_SEED = 0x636C6F7564734654ULL;
	static const float CLOUD_ALPHA = 0.82f;
}

GpuCloudRenderer::GpuCloudRenderer() : _vao(0), _vbo(0), _u_mvp(-1),
	_u_offset(-1), _u_alpha(-1), _u_fade_range(-1), _vertex_count(0),
	_built(false), _anchor_cell_x(0), _anchor_cell_z(0)
{
}

GpuCloudRenderer::GpuCloudRenderer(const GpuCloudRenderer &other) : _vao(0),
	_vbo(0), _u_mvp(-1), _u_offset(-1), _u_alpha(-1), _u_fade_range(-1),
	_vertex_count(0), _built(false), _anchor_cell_x(0), _anchor_cell_z(0)
{
	(void)other;
}

GpuCloudRenderer::~GpuCloudRenderer()
{
	destroy();
}

GpuCloudRenderer &GpuCloudRenderer::operator=(const GpuCloudRenderer &other)
{
	(void)other;
	return (*this);
}

bool GpuCloudRenderer::initialize(const std::string &shader_dir)
{
	const std::string vert_path = shader_dir + "cloud.vert.glsl";
	const std::string frag_path = shader_dir + "cloud.frag.glsl";
	const std::string vert = GlslLoader::load(vert_path.c_str());
	const std::string frag = GlslLoader::load(frag_path.c_str());

	destroy();
	if (vert.empty() || frag.empty())
		return (false);
	if (_shader.initialize(vert.c_str(), frag.c_str()) != FT_ERR_SUCCESS)
		return (false);
	_u_mvp = _shader.uniform("u_mvp");
	_u_offset = _shader.uniform("u_offset");
	_u_alpha = _shader.uniform("u_alpha");
	_u_fade_range = _shader.uniform("u_fade_range");
	_u_tint = _shader.uniform("u_tint");
	glGenVertexArrays(1, &_vao);
	glGenBuffers(1, &_vbo);
	glBindVertexArray(_vao);
	glBindBuffer(GL_ARRAY_BUFFER, _vbo);
	glBufferData(GL_ARRAY_BUFFER, 0, nullptr, GL_STATIC_DRAW);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
		static_cast<GLsizei>(sizeof(CloudVertex)),
		nullptr);
	static_assert(offsetof(CloudVertex, position) == 0,
		"position must stay the first attribute");
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE,
		static_cast<GLsizei>(sizeof(CloudVertex)),
		reinterpret_cast<const void *>(offsetof(CloudVertex, color)));
	glEnableVertexAttribArray(1);
	glBindVertexArray(0);
	_built = false;
	return (true);
}

void GpuCloudRenderer::destroy()
{
	(void)_shader.destroy();
	if (_vao != 0)
	{
		glDeleteVertexArrays(1, &_vao);
		_vao = 0;
	}
	if (_vbo != 0)
	{
		glDeleteBuffers(1, &_vbo);
		_vbo = 0;
	}
	_vertex_count = 0;
	_built = false;
	_vertices.clear();
}

void GpuCloudRenderer::render(const Camera &camera, const float *mvp,
	const float tint[3])
{
	const double time_seconds = std::chrono::duration<double>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
	const double drift = CloudField::drift(time_seconds);
	const double cell_size = static_cast<double>(CloudField::CELL_SIZE);
	/* Where the camera sits in cloud space, which moves with the wind. */
	const int32_t camera_cell_x = static_cast<int32_t>(
			std::floor((camera.x - drift) / cell_size));
	const int32_t camera_cell_z = static_cast<int32_t>(
			std::floor(camera.z / cell_size));

	if (_vao == 0)
		return ;
	if (!_built
		|| std::abs(camera_cell_x - _anchor_cell_x) > CloudField::REBUILD_DISTANCE_CELLS
		|| std::abs(camera_cell_z - _anchor_cell_z) > CloudField::REBUILD_DISTANCE_CELLS)
	{
		_anchor_cell_x = camera_cell_x;
		_anchor_cell_z = camera_cell_z;
		CloudField::build(_vertices, CLOUD_SEED, _anchor_cell_x, _anchor_cell_z);
		_vertex_count = static_cast<GLsizei>(_vertices.size());
		glBindBuffer(GL_ARRAY_BUFFER, _vbo);
		glBufferData(GL_ARRAY_BUFFER,
			static_cast<GLsizeiptr>(_vertices.size() * sizeof(CloudVertex)),
			_vertices.data(), GL_STATIC_DRAW);
		_built = true;
	}
	if (_vertex_count == 0)
		return ;
	_shader.use();
	glUniformMatrix4fv(_u_mvp, 1, GL_FALSE, mvp);
	glUniform3f(_u_offset,
		static_cast<float>(static_cast<double>(_anchor_cell_x) * cell_size
			+ drift - camera.x),
		static_cast<float>(CloudField::BASE_HEIGHT - camera.y),
		static_cast<float>(static_cast<double>(_anchor_cell_z) * cell_size
			- camera.z));
	glUniform1f(_u_alpha, CLOUD_ALPHA);
	glUniform3fv(_u_tint, 1, tint);
	glUniform2f(_u_fade_range, 170.0f, 235.0f);
	glBindVertexArray(_vao);
	glDisable(GL_CULL_FACE);
	/* Depth-only prepass so a cloud blends once, not once per face layer. */
	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
	glDrawArrays(GL_TRIANGLES, 0, _vertex_count);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDepthFunc(GL_LEQUAL);
	glDepthMask(GL_FALSE);
	glDrawArrays(GL_TRIANGLES, 0, _vertex_count);
	glDepthMask(GL_TRUE);
	glDepthFunc(GL_LESS);
	glDisable(GL_BLEND);
	glEnable(GL_CULL_FACE);
	glBindVertexArray(0);
}
