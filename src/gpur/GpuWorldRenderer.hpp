#ifndef GPU_WORLD_RENDERER_HPP
# define GPU_WORLD_RENDERER_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif
# include "../../src/assets/TextureAtlas.hpp"
# include "../../src/camera/Camera.hpp"
# include "../../src/gpur/GlslLoader.hpp"
# include "../../src/gpur/GpuAtmosphere.hpp"
# include "../../src/gpur/GpuCloudRenderer.hpp"
# include "../../src/entities/FirstPersonArm.hpp"
# include "../../src/gpur/GpuEntityRenderer.hpp"
# include "../../src/gpur/GpuGeometryBatch.hpp"
# include "../../src/gpur/GpuMvpBuilder.hpp"
# include "../../src/gpur/GpuSceneDepth.hpp"
# include "../../src/gpur/GpuAmbientOcclusion.hpp"
# include "../../src/gpur/GpuShadowMap.hpp"
# include "../../src/gpur/GpuTextureAtlas.hpp"
# include "../../src/world/World.hpp"
# include "../../Libft/Modules/Voxel/voxel_shadow.hpp"
# include "../ft_vox.hpp"
# include <chrono>
# include <vector>

class GpuWorldRenderer
{
  public:
	/* Debugging aid: writes the finished frame (HUD included) to
	 * FT_VOX_CAPTURE_PATH; called once the frame is complete. */
	void capture_debug_frame();
	GpuWorldRenderer();
	GpuWorldRenderer(const GpuWorldRenderer &other);
	~GpuWorldRenderer();
	GpuWorldRenderer &operator=(const GpuWorldRenderer &other);

	bool initialize(int width, int height, GLuint sky_vao, GLuint crosshair_vao,
		GLuint crosshair_vbo, const std::string &shader_dir);
	void destroy();
	void resize(int width, int height);
	void render(const Camera &camera, const World &world,
		const WorldItemRenderQuery *drops = nullptr);
	size_t gpu_bytes() const;
	GpuGeometryBatch::FrameStats frame_stats() const;
	/* The pose of the arm held in view; call before render(). */
	void set_arm_pose(const ArmPose &pose);
	/* True when the camera's eye is inside a water block. */
	static bool is_underwater(const Camera &camera, const World &world);
	bool uploaded_identity_matches(int32_t slot, uint64_t revision,
		int32_t chunk_x, int32_t chunk_z, uint64_t voxel_revision) const;

  private:
	ft_gpu_shader _world_shader;
	ft_gpu_shader _sky_shader;
	ft_gpu_shader _crosshair_shader;
	ft_gpu_shader _shadow_shader;
	ft_gpu_shader _barrier_shader;
	GpuTextureAtlas _atlas;
	GpuGeometryBatch _batch;
	GpuEntityRenderer _entities;
	GpuCloudRenderer _clouds;
	GpuSceneDepth _scene_depth;
	GpuShadowMap _shadow_map;
	/* The shadow map is only redrawn when it has to be: the camera left the
	 * middle of the area it covers, the sun moved, or the world changed. */
	bool _shadow_valid = false;
	double _shadow_centre[3] = {};
	float _shadow_sun[3] = {0.0f, 1.0f, 0.0f};
	double _shadow_time = 0.0;
	uint64_t _shadow_generation = 0U;
	ft_gpu_shader _shadow_map_shader;
	ft_gpu_shader _ssao_shader;
	ft_gpu_shader _ssao_apply_shader;
	GpuAmbientOcclusion _ambient_occlusion;
	GLint _u_ssao_apply_ao = -1;
	GLint _u_ssao_apply_depth = -1;
	GLint _u_ssao_apply_near_far = -1;
	GLint _u_ssao_depth = -1;
	GLint _u_ssao_viewport = -1;
	GLint _u_ssao_near_far = -1;
	GLint _u_ssao_tan_extent = -1;
	GLint _u_ssao_radius = -1;
	GLint _u_ssao_strength = -1;
	GLint _u_ssao_fade = -1;
	bool _ssao_enabled = true;
	GLint _u_sm_mvp = -1;
	GLint _u_sm_offset = -1;
	GLint _u_shadow_map_sampler = -1;
	GLint _u_shadow_matrix = -1;
	GLint _u_shadow_params = -1;

	GLuint _sky_vao;
	GLuint _crosshair_vao;
	GLuint _crosshair_vbo;
	GLuint _shadow_vao;
	GLuint _shadow_vbo;
	GLuint _barrier_vao;
	GLuint _barrier_vbo;
	int _width;
	int _height;

	GLint _u_mvp;
	GLint _u_chunk_offset;
	GLint _u_atlas;
	GLint _u_atlas_loaded;
	GLint _u_block_table;
	GLint _u_sky_darkening;
	GLint _u_sky_size;
	GLint _u_crosshair_color;
	GLint _u_shadow_mvp;
	GLint _u_shadow_center;
	GLint _u_shadow_radius;
	GLint _u_shadow_y;
	GLint _u_shadow_alpha;
	GLint _u_barrier_mvp;
	GLint _u_barrier_origin_whole;
	GLint _u_barrier_origin_fraction;
	struct SkyUniforms
	{
		GLint cam_right = -1;
		GLint cam_up = -1;
		GLint cam_forward = -1;
		GLint tan_extent = -1;
		GLint sun_dir = -1;
		GLint zenith_color = -1;
		GLint horizon_color = -1;
		GLint daylight = -1;
		GLint twilight = -1;
	};
	struct WaterUniforms
	{
		GLint scene_depth = -1;
		GLint viewport = -1;
		GLint near_far = -1;
		GLint time = -1;
		GLint wave_origin = -1;
		GLint sky_zenith = -1;
		GLint sky_horizon = -1;
	};
	WaterUniforms _water_uniforms;
	SkyUniforms _sky_uniforms;
	bool _debug_capture_done = false;
	bool _underwater = false;
	ArmPose _arm_pose = {false, 0.0f, 0.0f, 0.0f, false, 0.0f};
	GLint _u_fog_color = -1;
	GLint _u_sun_dir = -1;
	GLint _u_daylight = -1;
	GLint _u_fog_range = -1;
	AtmosphereState _atmosphere = GpuAtmosphere::state_at(0.25);
	FogParameters _fog = GpuAtmosphere::fog_for(_atmosphere, 260.0);
	std::chrono::steady_clock::time_point _clock_start
		= std::chrono::steady_clock::now();
	uint64_t _barrier_selection_revision;
	bool _barrier_geometry_valid;
	std::vector<float> _barrier_vertices;

	bool compile_shaders(const std::string &shader_dir);
	void cache_uniforms();
	void upload_atlas_uniforms();
	void update_crosshair_geometry();
	void draw_sky(const Camera &camera);
	void prepare_water_pass(const Camera &camera, float far_z);
	void render_shadow_map(const Camera &camera);
	void draw_ssao(const Camera &camera, float far_z);
	void draw_crosshair() const;
	void draw_player_shadow(const Camera &camera, const World &world,
		const float *mvp);
	void draw_revision_barriers(const Camera &camera, const World &world,
		const float *mvp);

	static bool compile_shader_from_file(ft_gpu_shader &shader,
		const char *vert_path, const char *frag_path);
};

#endif
