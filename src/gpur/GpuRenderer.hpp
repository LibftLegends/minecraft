#ifndef GPUR_RENDERER_HPP
# define GPUR_RENDERER_HPP

# include "../../src/camera/Camera.hpp"
# include "../../src/gpur/GpuOverlayRenderer.hpp"
# include "../../src/gpur/GpuWorldRenderer.hpp"
# include "../../src/world/World.hpp"
# include "../../src/hud/HudCanvas.hpp"
# include "../../src/hud/HudState.hpp"
# include "../ft_vox.hpp"

class GpuRenderer
{
  public:
	GpuRenderer();
	GpuRenderer(const GpuRenderer &other);
	~GpuRenderer();
	GpuRenderer &operator=(const GpuRenderer &other);

	bool initialize(int width, int height);
	void destroy();
	void resize(int width, int height);
	void render(const Camera &camera, const World &world,
		const WorldItemRenderQuery *drops = nullptr);
	void upload_overlay(const uint32_t *pixels, int w, int h);
	void upload_overlay_region(const uint32_t *pixels, int w, int h,
		int x, int y, int region_width, int region_height);
	void draw_overlay();
	void draw_item_markers(const GpuOverlayRenderer::ItemMarker *markers,
		std::size_t count, int canvas_w, int canvas_h);
	void draw_tint(float r, float g, float b, float a);
	void clear_screen();
	void upload_menu(const uint32_t *pixels, int w, int h);
	void draw_menu(float alpha);
	bool is_ready() const;
	uint32_t gpu_mb_approx() const;
	GpuGeometryBatch::FrameStats frame_stats() const;
	void set_arm_pose(const ArmPose &pose);
	/* The hearts and hotbar for this frame, drawn by draw_hud(). */
	void set_hud(const HudState &state);
	void draw_hud();
	/* Writes FT_VOX_CAPTURE_PATH once its time has come. While a menu is
	 * open over the world, only the call made after the menu counts. */
	void capture_debug_frame();
	void capture_menu_frame();
	void set_menu_open(bool open) { _menu_open = open; }
	/* Minecraft's automatic GUI scale for the window size. */
	int gui_scale() const;
	bool uploaded_identity_matches(int32_t slot, uint64_t revision,
		int32_t chunk_x, int32_t chunk_z, uint64_t voxel_revision) const;

  private:
	GpuWorldRenderer _world;
	GpuOverlayRenderer _overlay;
	HudCanvas _hud_canvas;
	HudState _hud_state = {};
	bool _death_uploaded = false;
	void draw_death_screen();

	GLuint _sky_vao;
	GLuint _crosshair_vao;
	GLuint _crosshair_vbo;
	bool _ready;
	bool _menu_open = false;
	int _width;
	int _height;

	static const char *SHADER_DIR;
};

#endif
