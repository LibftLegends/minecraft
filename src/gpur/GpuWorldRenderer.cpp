#include "../../src/gpur/GpuWorldRenderer.hpp"
#include "../../src/diagnostics/FrameProfiler.hpp"
#include "../../src/diagnostics/RuntimeAnalytics.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

GpuWorldRenderer::GpuWorldRenderer() : _sky_vao(0), _crosshair_vao(0),
	_crosshair_vbo(0), _shadow_vao(0), _shadow_vbo(0), _barrier_vao(0),
	_barrier_vbo(0), _width(0), _height(0), _u_mvp(-1), _u_chunk_offset(-1),
	_u_atlas(-1), _u_atlas_loaded(-1), _u_block_table(-1),
	_u_sky_darkening(-1),
	_u_sky_size(-1), _u_crosshair_color(-1), _u_shadow_mvp(-1),
	_u_shadow_center(-1), _u_shadow_radius(-1), _u_shadow_y(-1),
	_u_shadow_alpha(-1), _u_barrier_mvp(-1), _u_barrier_origin_whole(-1),
	_u_barrier_origin_fraction(-1),
	_barrier_selection_revision(0U), _barrier_geometry_valid(false)
{
}

GpuWorldRenderer::GpuWorldRenderer(const GpuWorldRenderer &other) : _sky_vao(0),
	_crosshair_vao(0), _crosshair_vbo(0), _shadow_vao(0), _shadow_vbo(0),
	_barrier_vao(0), _barrier_vbo(0), _width(0), _height(0), _u_mvp(-1),
	_u_chunk_offset(-1), _u_atlas(-1), _u_atlas_loaded(-1), _u_block_table(-1),
	_u_sky_darkening(-1), _u_sky_size(-1),
	_u_crosshair_color(-1), _u_shadow_mvp(-1), _u_shadow_center(-1),
	_u_shadow_radius(-1), _u_shadow_y(-1), _u_shadow_alpha(-1),
	_u_barrier_mvp(-1), _u_barrier_origin_whole(-1),
	_u_barrier_origin_fraction(-1), _barrier_selection_revision(0U),
	_barrier_geometry_valid(false)
{
	(void)other;
}

GpuWorldRenderer::~GpuWorldRenderer()
{
	destroy();
}

GpuWorldRenderer &GpuWorldRenderer::operator=(const GpuWorldRenderer &other)
{
	(void)other;
	return (*this);
}

bool GpuWorldRenderer::compile_shader_from_file(ft_gpu_shader &shader,
	const char *vert_path, const char *frag_path)
{
	std::string vert = GlslLoader::load(vert_path);
	std::string frag = GlslLoader::load(frag_path);
	if (vert.empty() || frag.empty())
		return (false);
	return (shader.initialize(vert.c_str(), frag.c_str()) == FT_ERR_SUCCESS);
}

bool GpuWorldRenderer::compile_shaders(const std::string &d)
{
	const std::string world_vert = d + "world.vert.glsl";
	const std::string world_frag = d + "world.frag.glsl";
	const std::string sky_vert = d + "sky.vert.glsl";
	const std::string sky_frag = d + "sky.frag.glsl";
	const std::string cross_vert = d + "overlay.vert.glsl";
	const std::string cross_frag = d + "overlay.frag.glsl";
	const std::string shadow_vert = d + "shadow.vert.glsl";
	const std::string shadow_frag = d + "shadow.frag.glsl";
	const std::string shadow_map_vert = d + "shadowmap.vert.glsl";
	const std::string shadow_map_frag = d + "shadowmap.frag.glsl";
	const std::string ssao_vert = d + "sky.vert.glsl";
	const std::string ssao_frag = d + "ssao.frag.glsl";
	const std::string ssao_apply_frag = d + "ssao_apply.frag.glsl";
	const std::string barrier_vert = d + "barrier.vert.glsl";
	const std::string barrier_frag = d + "barrier.frag.glsl";
	if (!compile_shader_from_file(_world_shader, world_vert.c_str(),
			world_frag.c_str()))
		return (false);
	if (!compile_shader_from_file(_sky_shader, sky_vert.c_str(),
			sky_frag.c_str()))
		return (false);
	if (!compile_shader_from_file(_crosshair_shader, cross_vert.c_str(),
			cross_frag.c_str()))
		return (false);
	if (!compile_shader_from_file(_shadow_shader, shadow_vert.c_str(),
			shadow_frag.c_str()))
		return (false);
	if (!compile_shader_from_file(_shadow_map_shader, shadow_map_vert.c_str(),
			shadow_map_frag.c_str()))
		return (false);
	if (!compile_shader_from_file(_ssao_shader, ssao_vert.c_str(),
			ssao_frag.c_str()))
		return (false);
	if (!compile_shader_from_file(_ssao_apply_shader, ssao_vert.c_str(),
			ssao_apply_frag.c_str()))
		return (false);
	if (!compile_shader_from_file(_barrier_shader, barrier_vert.c_str(),
			barrier_frag.c_str()))
		return (false);
	return (true);
}

void GpuWorldRenderer::cache_uniforms()
{
	_u_mvp = _world_shader.uniform("u_mvp");
	_u_chunk_offset = _world_shader.uniform("u_chunk_offset");
	_u_atlas = _world_shader.uniform("u_atlas");
	_u_atlas_loaded = _world_shader.uniform("u_atlas_loaded");
	_u_block_table = _world_shader.uniform("u_block_table");
	_u_sky_darkening = _world_shader.uniform("u_sky_darkening");
	_u_fog_color = _world_shader.uniform("u_fog_color");
	_u_sun_dir = _world_shader.uniform("u_sun_dir");
	_u_shadow_map_sampler = _world_shader.uniform("u_shadow_map");
	_u_shadow_matrix = _world_shader.uniform("u_shadow_matrix");
	_u_shadow_params = _world_shader.uniform("u_shadow_params");
	_u_sm_mvp = _shadow_map_shader.uniform("u_mvp");
	_u_ssao_depth = _ssao_shader.uniform("u_scene_depth");
	_u_ssao_viewport = _ssao_shader.uniform("u_viewport");
	_u_ssao_near_far = _ssao_shader.uniform("u_near_far");
	_u_ssao_tan_extent = _ssao_shader.uniform("u_tan_extent");
	_u_ssao_radius = _ssao_shader.uniform("u_radius");
	_u_ssao_strength = _ssao_shader.uniform("u_strength");
	_u_ssao_fade = _ssao_shader.uniform("u_fade_range");
	_u_sm_offset = _shadow_map_shader.uniform("u_chunk_offset");
	_u_ssao_apply_ao = _ssao_apply_shader.uniform("u_ao");
	_u_ssao_apply_depth = _ssao_apply_shader.uniform("u_scene_depth");
	_u_ssao_apply_near_far = _ssao_apply_shader.uniform("u_near_far");
	_water_uniforms.scene_depth = _world_shader.uniform("u_scene_depth");
	_water_uniforms.viewport = _world_shader.uniform("u_viewport");
	_water_uniforms.near_far = _world_shader.uniform("u_near_far");
	_water_uniforms.time = _world_shader.uniform("u_time");
	_water_uniforms.wave_origin = _world_shader.uniform("u_wave_origin");
	_water_uniforms.sky_zenith = _world_shader.uniform("u_sky_zenith");
	_water_uniforms.sky_horizon = _world_shader.uniform("u_sky_horizon");
	_u_daylight = _world_shader.uniform("u_daylight");
	_u_fog_range = _world_shader.uniform("u_fog_range");
	_u_sky_size = _sky_shader.uniform("u_sky_size");
	_sky_uniforms.cam_right = _sky_shader.uniform("u_cam_right");
	_sky_uniforms.cam_up = _sky_shader.uniform("u_cam_up");
	_sky_uniforms.cam_forward = _sky_shader.uniform("u_cam_forward");
	_sky_uniforms.tan_extent = _sky_shader.uniform("u_tan_extent");
	_sky_uniforms.sun_dir = _sky_shader.uniform("u_sun_dir");
	_sky_uniforms.zenith_color = _sky_shader.uniform("u_zenith_color");
	_sky_uniforms.horizon_color = _sky_shader.uniform("u_horizon_color");
	_sky_uniforms.daylight = _sky_shader.uniform("u_daylight");
	_sky_uniforms.twilight = _sky_shader.uniform("u_twilight");
	_u_crosshair_color = _crosshair_shader.uniform("u_overlay_color");
	_u_shadow_mvp = _shadow_shader.uniform("u_mvp");
	_u_shadow_center = _shadow_shader.uniform("u_shadow_center");
	_u_shadow_radius = _shadow_shader.uniform("u_shadow_radius");
	_u_shadow_y = _shadow_shader.uniform("u_shadow_y");
	_u_shadow_alpha = _shadow_shader.uniform("u_shadow_alpha");
	_u_barrier_mvp = _barrier_shader.uniform("u_mvp");
	_u_barrier_origin_whole = _barrier_shader.uniform("u_origin_whole");
	_u_barrier_origin_fraction = _barrier_shader.uniform("u_origin_fraction");
}

void GpuWorldRenderer::upload_atlas_uniforms()
{
	_world_shader.use();
	glUniform1i(_u_atlas, 0);
	glUniform1i(_u_atlas_loaded, _atlas.is_loaded() ? 1 : 0);
	glUniform1i(_u_block_table, 3);
	glUniform1i(_u_sky_darkening, 0);
	/* Every sampler needs its own unit up front: two samplers of different
	 * types left on the same unit make a draw call invalid. */
	glUniform1i(_water_uniforms.scene_depth, 1);
	glUniform1i(_u_shadow_map_sampler, 2);
	glUniform4f(_u_shadow_params, 0.0f, 0.0f, 1.0f, 0.0f);
	_shadow_map_shader.use();
	glUniform1i(_shadow_map_shader.uniform("u_atlas"), 0);
	glUniform1i(_shadow_map_shader.uniform("u_atlas_loaded"), _atlas.is_loaded() ? 1 : 0);
	glUniform1i(_shadow_map_shader.uniform("u_block_table"), 3);
	_world_shader.use();
}

bool GpuWorldRenderer::initialize(int width, int height, GLuint sky_vao,
	GLuint crosshair_vao, GLuint crosshair_vbo, const std::string &shader_dir)
{
	destroy();
	_sky_vao = sky_vao;
	_crosshair_vao = crosshair_vao;
	_crosshair_vbo = crosshair_vbo;
	glGenVertexArrays(1, &_shadow_vao);
	glGenBuffers(1, &_shadow_vbo);
	glGenVertexArrays(1, &_barrier_vao);
	glGenBuffers(1, &_barrier_vbo);
	glBindVertexArray(_barrier_vao);
	glBindBuffer(GL_ARRAY_BUFFER, _barrier_vbo);
	glBufferData(GL_ARRAY_BUFFER, 0, nullptr, GL_DYNAMIC_DRAW);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
		static_cast<GLsizei>(3U * sizeof(float)), nullptr);
	glEnableVertexAttribArray(0);
	glBindVertexArray(0);
	const float shadow_vertices[] = {-1.0f, -1.0f, 1.0f, -1.0f,
		1.0f, 1.0f, -1.0f, 1.0f};
	glBindVertexArray(_shadow_vao);
	glBindBuffer(GL_ARRAY_BUFFER, _shadow_vbo);
	glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(sizeof(shadow_vertices)),
		shadow_vertices, GL_STATIC_DRAW);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE,
		static_cast<GLsizei>(2 * sizeof(float)), nullptr);
	glEnableVertexAttribArray(0);
	glBindVertexArray(0);
	if (!compile_shaders(shader_dir))
		return (false);
	cache_uniforms();
	if (!_batch.initialize())
		return (false);
	if (!_entities.initialize(shader_dir))
		return (false);
	if (!_clouds.initialize(shader_dir))
		return (false);
	const TextureAtlas &cpu_atlas = TextureAtlas::instance();
	_atlas.upload(cpu_atlas);
	_atlas.upload_block_table(cpu_atlas);
	_atlas.bind_block_table(3);
	upload_atlas_uniforms();
	_width = width;
	_height = height;
	if (!_scene_depth.initialize(width, height))
		return (false);
	if (!_ambient_occlusion.initialize(width, height))
		return (false);
	if (!_shadow_map.initialize())
		return (false);
	_shadow_map.bind_texture(2);
	update_crosshair_geometry();
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LESS);
	glEnable(GL_CULL_FACE);
	glCullFace(GL_BACK);
	return (true);
}

void GpuWorldRenderer::destroy()
{
	_atlas.destroy();
	_batch.destroy();
	_entities.destroy();
	_scene_depth.destroy();
	_ambient_occlusion.destroy();
	_shadow_map.destroy();
	(void)_shadow_map_shader.destroy();
	(void)_ssao_shader.destroy();
	(void)_ssao_apply_shader.destroy();
	_clouds.destroy();
	(void)_world_shader.destroy();
	(void)_sky_shader.destroy();
	(void)_crosshair_shader.destroy();
	(void)_shadow_shader.destroy();
	(void)_barrier_shader.destroy();
	if (_shadow_vao != 0)
	{
		glDeleteVertexArrays(1, &_shadow_vao);
		_shadow_vao = 0;
	}
	if (_shadow_vbo != 0)
	{
		glDeleteBuffers(1, &_shadow_vbo);
		_shadow_vbo = 0;
	}
	if (_barrier_vao != 0)
	{
		glDeleteVertexArrays(1, &_barrier_vao);
		_barrier_vao = 0;
	}
	if (_barrier_vbo != 0)
	{
		glDeleteBuffers(1, &_barrier_vbo);
		_barrier_vbo = 0;
	}
	_barrier_vertices.clear();
	_barrier_geometry_valid = false;
}

void GpuWorldRenderer::resize(int width, int height)
{
	if (_width == width && _height == height)
		return ;
	_width = width;
	_height = height;
	_scene_depth.resize(width, height);
	_ambient_occlusion.resize(width, height);
	update_crosshair_geometry();
}

void GpuWorldRenderer::update_crosshair_geometry()
{
	const float	sx = 8.0f / static_cast<float>(_width);
	const float	sy = 8.0f / static_cast<float>(_height);
	const float	verts[] = {-sx, 0.0f, sx, 0.0f, 0.0f, -sy, 0.0f, sy};

	if (_width <= 0 || _height <= 0)
		return ;
	glBindVertexArray(_crosshair_vao);
	glBindBuffer(GL_ARRAY_BUFFER, _crosshair_vbo);
	glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(sizeof(verts)), verts,
		GL_STATIC_DRAW);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(2
			* sizeof(float)), nullptr);
	glEnableVertexAttribArray(0);
	glBindVertexArray(0);
}

/* Debugging aid: with FT_VOX_CAPTURE_PATH set, write the rendered world to a
 * PPM file once FT_VOX_CAPTURE_SECONDS (default 10) have passed, so the real
 * GL output can be inspected without a screenshot tool. */
void GpuWorldRenderer::capture_debug_frame()
{
	static const char *path = std::getenv("FT_VOX_CAPTURE_PATH");
	static const char *delay = std::getenv("FT_VOX_CAPTURE_SECONDS");

	if (_debug_capture_done || path == nullptr || path[0] == '\0')
		return ;
	const double seconds = std::chrono::duration<double>(
		std::chrono::steady_clock::now() - _clock_start).count();
	if (seconds < (delay != nullptr ? std::atof(delay) : 10.0))
		return ;
	_debug_capture_done = true;
	std::vector<unsigned char> pixels(static_cast<size_t>(_width)
		* static_cast<size_t>(_height) * 3U);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadBuffer(GL_BACK);
	glReadPixels(0, 0, _width, _height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
	FILE *file = std::fopen(path, "wb");
	if (file == nullptr)
		return ;
	std::fprintf(file, "P6\n%d %d\n255\n", _width, _height);
	/* OpenGL rows run bottom to top. */
	for (int row = _height - 1; row >= 0; --row)
		std::fwrite(pixels.data() + static_cast<size_t>(row)
			* static_cast<size_t>(_width) * 3U, 1,
			static_cast<size_t>(_width) * 3U, file);
	std::fclose(file);
	std::fprintf(stderr, "Captured %dx%d frame to %s\n", _width, _height, path);
}

/* Renders the solid terrain from the sun into the shadow map and hands the
 * world shader what it needs to look shadows up. Skipped (shadows off) when
 * the sun is low or down, or the camera is under water. */
void GpuWorldRenderer::render_shadow_map(const Camera &camera)
{
	/* How far the camera may drift from the centre of the covered square
	 * before the map is drawn again, in blocks. The shadows fade out a little
	 * sooner to make up for the margin. */
	static const double DRIFT = 10.0;
	/* A changed world or a moved sun only redraw the map this often. */
	static const double REFRESH_SECONDS = 0.25;
	const bool enabled = _shadow_map.ready() && !_underwater
		&& _atmosphere.daylight > 0.1f && _atmosphere.sun_direction[1] > 0.12f;
	float matrix[16];

	if (enabled)
	{
		const double now = std::chrono::duration<double>(
			std::chrono::steady_clock::now() - _clock_start).count();
		double wanted[3];
		double offset_x;
		double offset_y;
		double offset_depth;
		const float *sun = _atmosphere.sun_direction;
		const double sun_alignment = static_cast<double>(sun[0] * _shadow_sun[0]
			+ sun[1] * _shadow_sun[1] + sun[2] * _shadow_sun[2]);
		bool redraw = !_shadow_valid;

		GpuShadowMap::snapped_centre(wanted, camera.x, camera.y, camera.z, sun);
		/* The camera in the map's light space, against the map's centre. */
		{
			float probe[16];

			GpuShadowMap::build_matrix_for_centre(probe, camera.x, camera.y,
				camera.z, _shadow_sun, _shadow_centre);
			offset_x = static_cast<double>(probe[12]) * GpuShadowMap::EXTENT;
			offset_y = static_cast<double>(probe[13]) * GpuShadowMap::EXTENT;
			offset_depth = static_cast<double>(probe[14]) * GpuShadowMap::DEPTH_RANGE;
		}
		if (std::fabs(offset_x) > DRIFT || std::fabs(offset_y) > DRIFT
			|| std::fabs(offset_depth) > DRIFT
			|| sun_alignment < 0.9)
			redraw = true;
		if (!redraw && (sun_alignment < 0.99999
				|| _shadow_generation != GpuChunkMesh::generation())
			&& now - _shadow_time >= REFRESH_SECONDS)
			redraw = true;
		if (redraw)
		{
			_shadow_centre[0] = wanted[0];
			_shadow_centre[1] = wanted[1];
			_shadow_centre[2] = wanted[2];
			_shadow_sun[0] = sun[0];
			_shadow_sun[1] = sun[1];
			_shadow_sun[2] = sun[2];
			_shadow_time = now;
			_shadow_generation = GpuChunkMesh::generation();
			_shadow_valid = true;
			GpuShadowMap::build_matrix_for_centre(matrix, camera.x, camera.y,
				camera.z, sun, _shadow_centre);
			_shadow_map_shader.use();
			_atlas.bind(0);
			_atlas.bind_block_table(3);
			glEnable(GL_POLYGON_OFFSET_FILL);
			glPolygonOffset(2.0f, 4.0f);
			_shadow_map.begin();
			_batch.flush_shadow_casters(_u_sm_mvp, _u_sm_offset, matrix, camera,
				GpuShadowMap::EXTENT * 2.6);
			_shadow_map.end(_width, _height);
			glDisable(GL_POLYGON_OFFSET_FILL);
		}
		/* The map as drawn (the sun and the rest may have moved a little
		 * since), seen from where the camera is now. */
		GpuShadowMap::build_matrix_for_centre(matrix, camera.x, camera.y,
			camera.z, _shadow_sun, _shadow_centre);
	}
	_world_shader.use();
	if (enabled)
		glUniformMatrix4fv(_u_shadow_matrix, 1, GL_FALSE, matrix);
	glUniform4f(_u_shadow_params, enabled ? 1.0f : 0.0f,
		static_cast<float>(GpuShadowMap::texel_size()),
		static_cast<float>((GpuShadowMap::EXTENT - 10.0) * 0.9),
		1.0f / static_cast<float>(GpuShadowMap::RESOLUTION));
	_shadow_map.bind_texture(2);
}

/* Darkens creases and corners: reads the depth of the opaque scene and
 * multiplies the colour drawn so far by how open the sky above each point is.
 * FT_VOX_SSAO=0 switches it off. */
void GpuWorldRenderer::draw_ssao(const Camera &camera, float far_z)
{
	float right[3];
	float up[3];
	float forward[3];
	float tan_extent[2];

	if (!_ssao_enabled || !_ambient_occlusion.ready())
		return ;
	GpuMvpBuilder::view_basis(right, up, forward, tan_extent, camera, _width,
		_height);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_BLEND);
	glBindVertexArray(_sky_vao);
	/* First the occlusion itself, at half the size... */
	_ambient_occlusion.begin();
	_ssao_shader.use();
	glUniform1i(_u_ssao_depth, 1);
	glUniform2f(_u_ssao_viewport, static_cast<float>(_ambient_occlusion.width()),
		static_cast<float>(_ambient_occlusion.height()));
	glUniform2f(_u_ssao_near_far, 0.08f, far_z);
	glUniform2fv(_u_ssao_tan_extent, 1, tan_extent);
	glUniform1f(_u_ssao_radius, 0.9f);
	glUniform1f(_u_ssao_strength, 0.85f);
	glUniform2f(_u_ssao_fade, 28.0f, 70.0f);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	_ambient_occlusion.end(_width, _height);
	/* ...then spread over the picture: destination = destination * occlusion. */
	_ambient_occlusion.bind_texture(4);
	_scene_depth.bind(1);
	_ssao_apply_shader.use();
	glUniform1i(_u_ssao_apply_ao, 4);
	glUniform1i(_u_ssao_apply_depth, 1);
	glUniform2f(_u_ssao_apply_near_far, 0.08f, far_z);
	glEnable(GL_BLEND);
	glBlendFunc(GL_ZERO, GL_SRC_COLOR);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glBindVertexArray(0);
	glDisable(GL_BLEND);
	glEnable(GL_CULL_FACE);
	glEnable(GL_DEPTH_TEST);
}

void GpuWorldRenderer::prepare_water_pass(const Camera &camera, float far_z)
{
	const double seconds = std::chrono::duration<double>(
		std::chrono::steady_clock::now() - _clock_start).count();
	double wave_x = std::fmod(camera.x, 64.0);
	double wave_z = std::fmod(camera.z, 64.0);

	if (wave_x < 0.0)
		wave_x += 64.0;
	if (wave_z < 0.0)
		wave_z += 64.0;
	/* The water shades itself from how far away the scene behind it is, so
	 * give it a copy of the depth buffer as the opaque geometry left it. */
	_scene_depth.bind(1);
	/* The shadow and entity passes leave their own programs bound. */
	_world_shader.use();
	glUniform1i(_water_uniforms.scene_depth, 1);
	glUniform2f(_water_uniforms.viewport, static_cast<float>(_width),
		static_cast<float>(_height));
	glUniform2f(_water_uniforms.near_far, 0.08f, far_z);
	glUniform1f(_water_uniforms.time, static_cast<float>(std::fmod(seconds, 60.0)));
	glUniform2f(_water_uniforms.wave_origin, static_cast<float>(wave_x),
		static_cast<float>(wave_z));
	glUniform3fv(_water_uniforms.sky_zenith, 1, _atmosphere.zenith_color);
	glUniform3fv(_water_uniforms.sky_horizon, 1, _atmosphere.horizon_color);
}

void GpuWorldRenderer::draw_sky(const Camera &camera)
{
	float right[3];
	float up[3];
	float forward[3];
	float tan_extent[2];

	GpuMvpBuilder::view_basis(right, up, forward, tan_extent, camera, _width,
		_height);
	_sky_shader.use();
	glUniform2f(_u_sky_size, static_cast<float>(_width),
		static_cast<float>(_height));
	glUniform3fv(_sky_uniforms.cam_right, 1, right);
	glUniform3fv(_sky_uniforms.cam_up, 1, up);
	glUniform3fv(_sky_uniforms.cam_forward, 1, forward);
	glUniform2fv(_sky_uniforms.tan_extent, 1, tan_extent);
	glUniform3fv(_sky_uniforms.sun_dir, 1, _atmosphere.sun_direction);
	glUniform3fv(_sky_uniforms.zenith_color, 1, _atmosphere.zenith_color);
	glUniform3fv(_sky_uniforms.horizon_color, 1, _atmosphere.horizon_color);
	glUniform1f(_sky_uniforms.daylight, _atmosphere.daylight);
	glUniform1f(_sky_uniforms.twilight, _atmosphere.twilight);
	glBindVertexArray(_sky_vao);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glBindVertexArray(0);
}

void GpuWorldRenderer::draw_crosshair() const
{
	int32_t analytics_error;

	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::GPU_DRAW_CROSSHAIR);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: crosshair scope start failed (%d)\n",
			analytics_error);
	glBindVertexArray(_crosshair_vao);
	const float color[4] = {0.96f, 0.96f, 0.92f, 1.0f};
	_crosshair_shader.use();
	glUniform4fv(_u_crosshair_color, 1, color);
	glDisable(GL_DEPTH_TEST);
	glDrawArrays(GL_LINES, 0, 4);
	glEnable(GL_DEPTH_TEST);
	glBindVertexArray(0);
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: crosshair scope end failed (%d)\n",
			analytics_error);
}

static ft_bool gpu_shadow_solid_lookup(void *user_data, int32_t world_x,
	int32_t world_y, int32_t world_z) noexcept
{
	const World *world = static_cast<const World *>(user_data);
	if (world == nullptr)
		return (FT_FALSE);
	return (world->solid_block_at(world_x, world_y, world_z) ? FT_TRUE : FT_FALSE);
}

void GpuWorldRenderer::draw_player_shadow(const Camera &camera,
	const World &world, const float *mvp)
{
	const double entity_bottom_y = camera.y - 1.5;
	const int32_t world_x = static_cast<int32_t>(std::floor(camera.x));
	const int32_t world_z = static_cast<int32_t>(std::floor(camera.z));
	const int32_t start_y = static_cast<int32_t>(std::floor(entity_bottom_y));
	int32_t receiver_y = 0;
	if (voxel_shadow_find_receiver(world_x, start_y, world_z, 8,
			gpu_shadow_solid_lookup, const_cast<World *>(&world), &receiver_y)
		!= FT_ERR_SUCCESS)
		return ;
	const double alpha = voxel_shadow_height_fade(entity_bottom_y, receiver_y,
		8.0) * 0.42;
	if (alpha <= 0.0)
		return ;
	_shadow_shader.use();
	glUniformMatrix4fv(_u_shadow_mvp, 1, GL_FALSE, mvp);
	/* The shadow sits under the camera, so its centre is the origin in
	 * camera-relative space; only the height is offset. */
	glUniform2f(_u_shadow_center, 0.0f, 0.0f);
	glUniform1f(_u_shadow_radius, 0.38f);
	glUniform1f(_u_shadow_y, static_cast<float>(
		static_cast<double>(receiver_y + 1) + 0.012 - camera.y));
	glUniform1f(_u_shadow_alpha, static_cast<float>(alpha));
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDisable(GL_CULL_FACE);
	glBindVertexArray(_shadow_vao);
	glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
	glBindVertexArray(0);
	glEnable(GL_CULL_FACE);
	glDisable(GL_BLEND);
}

static bool gpu_barrier_has_chunk(
	const std::vector<World::RevisionChunkCoordinate> &chunks,
	int32_t chunk_x, int32_t chunk_z)
{
	for (const World::RevisionChunkCoordinate &chunk : chunks)
	{
		if (chunk.chunk_x == chunk_x && chunk.chunk_z == chunk_z)
			return (true);
	}
	return (false);
}

void GpuWorldRenderer::draw_revision_barriers(const Camera &camera,
	const World &world, const float *mvp)
{
	const World::WorldRevision revision = world.world_revision();
	const float top = static_cast<float>(GAME_VOXEL_CHUNK_HEIGHT);
	bool geometry_changed = false;
	if (!world.revision_barriers_active()
		|| revision.selected_count == 0U)
		return ;
	if (!_barrier_geometry_valid
		|| _barrier_selection_revision != revision.selection_revision)
	{
		std::vector<World::RevisionChunkCoordinate> chunks;
		std::vector<float> staged_vertices;
		try
		{
			if (world.copy_selected_revision_chunks(chunks)
				!= FT_ERR_SUCCESS)
				return ;
			staged_vertices.reserve(chunks.size() * 4U * 18U);
			for (const World::RevisionChunkCoordinate &chunk : chunks)
			{
				const float x0 = static_cast<float>(
					static_cast<double>(chunk.chunk_x)
						* GAME_VOXEL_CHUNK_WIDTH);
				const float x1 = x0
					+ static_cast<float>(GAME_VOXEL_CHUNK_WIDTH);
				const float z0 = static_cast<float>(
					static_cast<double>(chunk.chunk_z)
						* GAME_VOXEL_CHUNK_DEPTH);
				const float z1 = z0
					+ static_cast<float>(GAME_VOXEL_CHUNK_DEPTH);
				const auto stage_quad = [&staged_vertices, top](float ax,
					float az, float bx, float bz)
				{
					const float quad[18] = {ax, 0.0f, az, bx, 0.0f, bz,
						bx, top, bz, ax, 0.0f, az, bx, top, bz,
						ax, top, az};
					staged_vertices.insert(staged_vertices.end(), quad,
						quad + 18);
				};
				if (chunk.chunk_x == INT32_MIN
					|| !gpu_barrier_has_chunk(chunks, chunk.chunk_x - 1,
						chunk.chunk_z))
					stage_quad(x0, z0, x0, z1);
				if (chunk.chunk_x == INT32_MAX
					|| !gpu_barrier_has_chunk(chunks, chunk.chunk_x + 1,
						chunk.chunk_z))
					stage_quad(x1, z0, x1, z1);
				if (chunk.chunk_z == INT32_MIN
					|| !gpu_barrier_has_chunk(chunks, chunk.chunk_x,
						chunk.chunk_z - 1))
					stage_quad(x0, z0, x1, z0);
				if (chunk.chunk_z == INT32_MAX
					|| !gpu_barrier_has_chunk(chunks, chunk.chunk_x,
						chunk.chunk_z + 1))
					stage_quad(x0, z1, x1, z1);
			}
		}
		catch (...)
		{
			return ;
		}
		_barrier_vertices.swap(staged_vertices);
		_barrier_selection_revision = revision.selection_revision;
		_barrier_geometry_valid = true;
		geometry_changed = true;
	}
	if (_barrier_vertices.empty())
		return ;
	_barrier_shader.use();
	glUniformMatrix4fv(_u_barrier_mvp, 1, GL_FALSE, mvp);
	{
		float	origin_whole[3];
		float	origin_fraction[3];

		GpuMvpBuilder::split_origin(origin_whole, origin_fraction, camera);
		glUniform3fv(_u_barrier_origin_whole, 1, origin_whole);
		glUniform3fv(_u_barrier_origin_fraction, 1, origin_fraction);
	}
	glBindVertexArray(_barrier_vao);
	if (geometry_changed)
	{
		glBindBuffer(GL_ARRAY_BUFFER, _barrier_vbo);
		glBufferData(GL_ARRAY_BUFFER,
			static_cast<GLsizeiptr>(_barrier_vertices.size() * sizeof(float)),
			_barrier_vertices.data(), GL_DYNAMIC_DRAW);
	}
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE);
	glDepthMask(GL_FALSE);
	glDisable(GL_CULL_FACE);
	glDrawArrays(GL_TRIANGLES, 0,
		static_cast<GLsizei>(_barrier_vertices.size() / 3U));
	glEnable(GL_CULL_FACE);
	glDepthMask(GL_TRUE);
	glDisable(GL_BLEND);
	glBindVertexArray(0);
}

/* Debugging aid: FT_VOX_VIEW="dx,dy,dz,yaw,pitch" renders from a point offset
 * from the real camera and looking in the given direction. */
static Camera gpu_debug_view(const Camera &camera)
{
	static const char *spec = std::getenv("FT_VOX_VIEW");
	Camera view = camera;
	double values[5];

	if (spec == nullptr || spec[0] == '\0')
		return (view);
	if (std::sscanf(spec, "%lf,%lf,%lf,%lf,%lf", &values[0], &values[1],
			&values[2], &values[3], &values[4]) != 5)
		return (view);
	view.x += values[0];
	view.y += values[1];
	view.z += values[2];
	view.yaw = values[3];
	view.pitch = values[4];
	return (view);
}

bool GpuWorldRenderer::is_underwater(const Camera &camera, const World &world)
{
	uint32_t eye_block = 0U;

	return (world.block_id_at(static_cast<int32_t>(std::floor(camera.x)),
			static_cast<int32_t>(std::floor(camera.y)),
			static_cast<int32_t>(std::floor(camera.z)), &eye_block)
		&& voxel_block_is_water_fluid(eye_block) == FT_TRUE);
}

/* Charges the time since the last mark to a section of the frame; with
 * FT_VOX_PROFILE=2 it first waits for the GPU so GPU work lands in its own
 * section. */
static void profile_mark(const char *name)
{
	if (!FrameProfiler::enabled())
		return ;
	if (FrameProfiler::wait_for_gpu())
		glFinish();
	FrameProfiler::mark(name);
}

void GpuWorldRenderer::render(const Camera &input_camera, const World &world,
	const WorldItemRenderQuery *drops)
{
	const Camera camera = gpu_debug_view(input_camera);
	float	mvp[16];
	float	far_z;
	int32_t analytics_error;
#if defined(DEBUG)
	static bool startup_render_reported = false;
#endif

	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::GPU_CLEAR_SKY);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: GPU clear scope start failed (%d)\n",
			analytics_error);
	glViewport(0, 0, _width, _height);
	glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
	_atmosphere = GpuAtmosphere::state_at(GpuAtmosphere::day_fraction_at(
				std::chrono::duration<double>(std::chrono::steady_clock::now()
					- _clock_start).count()));
	{
		/* The environment cannot change under a running game: ask once. */
		static const bool ssao_on = []()
		{
			const char *ssao_setting = std::getenv("FT_VOX_SSAO");

			return (!(ssao_setting != nullptr && ssao_setting[0] == '0'));
		}();

		_ssao_enabled = ssao_on;
	}
	_world_shader.use();
	glUniform1i(_u_sky_darkening, _atmosphere.sky_darkening);
	_fog = GpuAtmosphere::fog_for(_atmosphere, static_cast<double>(
				world.active_render_distance));
	_underwater = is_underwater(camera, world);
	if (_underwater)
	{
		/* Under water the world fades into the water's own colour within a
		 * few blocks, and the sky seen through the surface matches it. */
		_fog = GpuAtmosphere::underwater_fog(_atmosphere);
		for (int channel = 0; channel < 3; ++channel)
		{
			_atmosphere.zenith_color[channel] = _fog.color[channel] * 1.6f;
			_atmosphere.horizon_color[channel] = _fog.color[channel];
		}
	}
	glUniform3fv(_u_fog_color, 1, _fog.color);
	glUniform3fv(_u_sun_dir, 1, _atmosphere.sun_direction);
	glUniform1f(_u_daylight, _atmosphere.daylight);
	glUniform2f(_u_fog_range, _fog.start, _fog.end);
	profile_mark("gpu prep");
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: GPU clear scope end failed (%d)\n",
			analytics_error);
	far_z = static_cast<float>(world.active_render_distance) + 64.0f;
	GpuMvpBuilder::build(mvp, camera, _width, _height, 0.08f, far_z);
	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::GPU_BATCH_COLLECT);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: GPU collect scope start failed (%d)\n",
			analytics_error);
#if defined(DEBUG)
	if (!startup_render_reported)
		std::fprintf(stderr, "[Startup] GPU world: before batch collect\n");
#endif
	_batch.collect(camera, world, _width, _height);
	profile_mark("gpu collect");
#if defined(DEBUG)
	if (!startup_render_reported)
		std::fprintf(stderr, "[Startup] GPU world: after batch collect\n");
#endif
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: GPU collect scope end failed (%d)\n",
			analytics_error);
	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::GPU_SOLID_FLUSH);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: GPU solid scope start failed (%d)\n",
			analytics_error);
	render_shadow_map(camera);
	profile_mark("gpu shadow");
	_atlas.bind_block_table(3);
	_world_shader.use();
#if defined(DEBUG)
	if (!startup_render_reported)
		std::fprintf(stderr, "[Startup] GPU world: before solid flush\n");
#endif
	_batch.flush_solid(0, _u_mvp, _u_chunk_offset, mvp, camera, _atlas);
#if defined(DEBUG)
	if (!startup_render_reported)
		std::fprintf(stderr, "[Startup] GPU world: after solid flush\n");
#endif
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: GPU solid scope end failed (%d)\n",
			analytics_error);
	profile_mark("gpu solid");
	draw_player_shadow(camera, world, mvp);
	_entities.render(camera, world, mvp, _fog, drops);
	profile_mark("gpu entities");
	/* The sky goes in last, only where nothing was drawn: it is the most
	 * expensive full-screen shader and most of the screen is usually covered
	 * by the world. It still writes its depth, as it always did. */
	draw_sky(camera);
	profile_mark("gpu sky");
	analytics_error = RuntimeAnalytics::begin_scope(
		RuntimeAnalyticsScope::GPU_WATER_FLUSH);
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: GPU water scope start failed (%d)\n",
			analytics_error);
	_scene_depth.capture();
	_scene_depth.bind(1);
	profile_mark("gpu depth copy");
	draw_ssao(camera, far_z);
	profile_mark("gpu ssao");
	prepare_water_pass(camera, far_z);
	/* The surface must also be visible from below. */
	if (_underwater)
		glDisable(GL_CULL_FACE);
	_batch.flush_water(0, _u_mvp, _u_chunk_offset, mvp, camera, _atlas);
	if (_underwater)
		glEnable(GL_CULL_FACE);
	profile_mark("gpu water");
#if defined(DEBUG)
	if (!startup_render_reported)
		std::fprintf(stderr, "[Startup] GPU world: after water flush\n");
	startup_render_reported = true;
#endif
	analytics_error = RuntimeAnalytics::end_scope();
	if (analytics_error != FT_ERR_SUCCESS)
		std::fprintf(stderr, "Analytics: GPU water scope end failed (%d)\n",
			analytics_error);
	float cloud_tint[3];

	GpuAtmosphere::cloud_tint(cloud_tint, _atmosphere);
	_clouds.render(camera, mvp, cloud_tint);
	profile_mark("gpu clouds");
	draw_revision_barriers(camera, world, mvp);
	if (_arm_pose.visible)
	{
		std::vector<EntityModelVertex> arm;
		float right[3];
		float up[3];
		float forward[3];
		float tangents[2];
		uint8_t light_level = 15U;
		float brightness = 1.0f;

		GpuMvpBuilder::view_basis(right, up, forward, tangents, camera, _width,
			_height);
		if (world.light_level_at(static_cast<int32_t>(std::floor(camera.x)),
				static_cast<int32_t>(std::floor(camera.y)),
				static_cast<int32_t>(std::floor(camera.z)), &light_level))
			brightness = 0.3f + 0.7f * static_cast<float>(light_level) / 15.0f;
		FirstPersonArm::build(arm, _arm_pose, right, up, forward, brightness);
		_entities.draw_on_top(arm, mvp);
	}
	draw_crosshair();
	capture_debug_frame();
	profile_mark("gpu arm hud");
}

size_t GpuWorldRenderer::gpu_bytes() const
{
	size_t b = _batch.gpu_bytes();
	b += static_cast<size_t>(_atlas.is_loaded() ? 384 * 384 * 4 : 0);
	return (b);
}

bool GpuWorldRenderer::uploaded_identity_matches(int32_t slot,
	uint64_t revision, int32_t chunk_x, int32_t chunk_z,
	uint64_t voxel_revision) const
{
	return (this->_batch.uploaded_identity_matches(slot, revision, chunk_x,
		chunk_z, voxel_revision));
}

GpuGeometryBatch::FrameStats GpuWorldRenderer::frame_stats() const
{
	return (this->_batch.frame_stats());
}

void GpuWorldRenderer::set_arm_pose(const ArmPose &pose)
{
	_arm_pose = pose;
}
