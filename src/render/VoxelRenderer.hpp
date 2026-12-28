#ifndef VOXEL_RENDERER_HPP
# define VOXEL_RENDERER_HPP

# include <array>

# include "../../src/assets/TextureAtlas.hpp"
# include "../../src/camera/Camera.hpp"
# include "../../src/debug/DebugOverlayRenderer.hpp"
# include "../../src/debug/RenderDebug.hpp"
# include "../../src/frame/RenderCache.hpp"
# include "../../src/frame/RenderTarget.hpp"
# include "../../src/frame/RendererColor.hpp"
# include "../../src/geometry/ScreenVertex.hpp"
# include "../../src/geometry/TriangleTexture.hpp"
# include "../../src/gpur/GpuRenderer.hpp"
# include "../../src/meshes/ChunkMeshRenderer.hpp"
# include "../../src/sky/SkyboxRenderer.hpp"
# include "../../src/world/World.hpp"
# include "../ft_vox.hpp"

class VoxelRenderer
{
  public:
	VoxelRenderer();
	VoxelRenderer(const VoxelRenderer &other);
	~VoxelRenderer();
	VoxelRenderer &operator=(const VoxelRenderer &other);

	void render_world(ft_render_framebuffer &framebuffer, const Camera &camera,
		const World &world, double display_fps);
	void render_world(ft_render_framebuffer &framebuffer, const Camera &camera,
		const World &world, const RenderDebug *debug);
	void preload_assets();
	int32_t initialize_gpu(int width, int height);
	void resize_gpu(int width, int height);
	GpuRenderer *get_gpu_renderer();
	/* Size in pixels of the statistics overlay. */
	static const int OVERLAY_W;
	static const int OVERLAY_H;

  private:

	uint32_t _debug_overlay_buf[512 * 640] = {};
	ft_render_framebuffer _debug_overlay_fb;
	uint64_t _overlay_frame;
	bool _gpu_debug_overlay_valid;
	uint64_t _gpu_debug_overlay_retry_frame = 0U;
	uint64_t _software_diagnostic_frame;
	bool _software_visibility_cache_valid;
	uint64_t _software_visibility_geometry_signature;
	double _software_visibility_camera_x;
	double _software_visibility_camera_y;
	double _software_visibility_camera_z;
	double _software_visibility_camera_yaw;
	double _software_visibility_camera_pitch;
	int _software_visibility_width;
	int _software_visibility_height;
	int _software_visibility_render_distance;
	int32_t _software_visibility_loaded_chunk_count;
	int32_t _software_visibility_center_chunk_x;
	int32_t _software_visibility_center_chunk_z;
	std::vector<int32_t> _software_visible_chunk_slots;
	struct ItemVisibility
	{
		uint64_t entity_id = 0U;
		uint64_t checked_frame = 0U;
		bool visible = false;
	};

	std::array<ItemVisibility, GpuOverlayRenderer::MAX_ITEM_MARKERS>
		_item_visibility = {};
	WorldItemRenderQuery _marker_query;
	const WorldItemStore *_marker_store = nullptr;
	const World *_marker_world = nullptr;
	uint64_t _marker_world_epoch = 0U;
	uint64_t _marker_frame = 0U;
	uint64_t _marker_query_frame = 0U;
	std::size_t _marker_ray_cursor = 0U;
	RenderTarget target;
	ChunkMeshRenderer mesh_renderer;
	GpuRenderer gpu;

	void render_world_gpu(const Camera &camera, const World &world,
		const RenderDebug *debug);
	void render_gpu_overlay(const RenderDebug *debug, const Camera &camera,
		const World &world);
	void refresh_world_items(const Camera &camera, const World &world);
	std::size_t collect_world_item_markers(int32_t width, int32_t height,
		const Camera &camera, const World &world,
		GpuOverlayRenderer::ItemMarker *markers);
	void draw_world_item_markers(ft_render_framebuffer &framebuffer,
		const Camera &camera, const World &world);
	void render_world_software(ft_render_framebuffer &framebuffer,
		const Camera &camera, const World &world, const RenderDebug *debug);
};

#endif
