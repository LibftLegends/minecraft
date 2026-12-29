#include "../../src/gpur/GpuRenderer.hpp"
#include <algorithm>
#include <vector>
#include "../font/FontRenderer.hpp"

const char *GpuRenderer::SHADER_DIR = "src/gpur/shaders/";

GpuRenderer::GpuRenderer() : _sky_vao(0), _crosshair_vao(0), _crosshair_vbo(0),
	_ready(false), _width(0), _height(0)
{
}

GpuRenderer::GpuRenderer(const GpuRenderer &other) : _sky_vao(0),
	_crosshair_vao(0), _crosshair_vbo(0), _ready(false), _width(0), _height(0)
{
	(void)other;
}

GpuRenderer::~GpuRenderer()
{
	destroy();
}

GpuRenderer &GpuRenderer::operator=(const GpuRenderer &other)
{
	(void)other;
	return (*this);
}

bool GpuRenderer::initialize(int width, int height)
{
	destroy();
	glGenVertexArrays(1, &_sky_vao);
	glGenVertexArrays(1, &_crosshair_vao);
	glGenBuffers(1, &_crosshair_vbo);
	std::string d = SHADER_DIR;
	if (!_overlay.initialize(_sky_vao, d))
		return (false);
	if (!_world.initialize(width, height, _sky_vao, _crosshair_vao,
			_crosshair_vbo, d))
		return (false);
	_width = width;
	_height = height;
	_ready = true;
	return (true);
}

void GpuRenderer::destroy()
{
	_world.destroy();
	_overlay.destroy();
	_ready = false;
	if (_sky_vao != 0)
	{
		glDeleteVertexArrays(1, &_sky_vao);
		_sky_vao = 0;
	}
	if (_crosshair_vao != 0)
	{
		glDeleteVertexArrays(1, &_crosshair_vao);
		_crosshair_vao = 0;
	}
	if (_crosshair_vbo != 0)
	{
		glDeleteBuffers(1, &_crosshair_vbo);
		_crosshair_vbo = 0;
	}
}

void GpuRenderer::resize(int width, int height)
{
    if (_width == width && _height == height)
        return;
    _width = width;
    _height = height;
    _world.resize(width, height);
    glViewport(0, 0, width, height);
}

void GpuRenderer::render(const Camera &camera, const World &world,
	const WorldItemRenderQuery *drops)
{
	if (!_ready)
		return ;
	_world.render(camera, world, drops);
}

void GpuRenderer::upload_overlay(const uint32_t *pixels, int w, int h)
{
	_overlay.upload_overlay(pixels, w, h);
}

void GpuRenderer::upload_overlay_region(const uint32_t *pixels, int w, int h,
	int x, int y, int region_width, int region_height)
{
	_overlay.upload_overlay_region(pixels, w, h, x, y, region_width, region_height);
}

void GpuRenderer::draw_overlay()
{
	_overlay.draw_overlay(_width, _height);
}

void GpuRenderer::draw_item_markers(
	const GpuOverlayRenderer::ItemMarker *markers, std::size_t count,
	int canvas_w, int canvas_h)
{
	_overlay.draw_item_markers(markers, count, canvas_w, canvas_h, _width,
		_height);
}

void GpuRenderer::draw_tint(float r, float g, float b, float a)
{
	if (_ready)
		_overlay.draw_tint(r, g, b, a);
}

void GpuRenderer::clear_screen()
{
	_overlay.clear_screen();
}

void GpuRenderer::upload_menu(const uint32_t *pixels, int w, int h)
{
	_overlay.upload_menu(pixels, w, h);
}

void GpuRenderer::draw_menu(float alpha)
{
	(void)alpha;
	_overlay.draw_menu();
}

bool GpuRenderer::is_ready() const
{
	return (_ready);
}

uint32_t GpuRenderer::gpu_mb_approx() const
{
	return (static_cast<uint32_t>(_world.gpu_bytes() / (1024UL * 1024UL)));
}

bool GpuRenderer::uploaded_identity_matches(int32_t slot, uint64_t revision,
	int32_t chunk_x, int32_t chunk_z, uint64_t voxel_revision) const
{
	return (_ready && _world.uploaded_identity_matches(slot, revision,
		chunk_x, chunk_z, voxel_revision));
}

GpuGeometryBatch::FrameStats GpuRenderer::frame_stats() const
{
	return (_world.frame_stats());
}

void GpuRenderer::set_arm_pose(const ArmPose &pose)
{
	_world.set_arm_pose(pose);
}

void GpuRenderer::set_hud(const HudState &state)
{
	_hud_state = state;
}

int GpuRenderer::gui_scale() const
{
	/* The largest whole factor that still fits a 320 by 240 GUI, at most
	 * 4, as Minecraft's "auto" setting. */
	int scale = std::min(_width / 320, _height / 240);
	return (std::max(1, std::min(4, scale)));
}

void GpuRenderer::capture_debug_frame()
{
	if (_ready && !_menu_open)
		_world.capture_debug_frame();
}

void GpuRenderer::capture_menu_frame()
{
	if (_ready)
		_world.capture_debug_frame();
}

void GpuRenderer::draw_death_screen()
{
	static const int WIDTH = 480;
	static const int HEIGHT = 80;

	/* Minecraft's death screen: the world behind a red veil. */
	_overlay.draw_tint(0.55f, 0.0f, 0.0f, 0.45f);
	if (!_death_uploaded)
	{
		/* White text on black, then brightness becomes coverage: the font
		 * blends into whatever the buffer holds. */
		std::vector<uint32_t> text(static_cast<std::size_t>(WIDTH * HEIGHT), 0U);
		std::vector<uint32_t> shadow(text.size(), 0U);
		FontRenderer &font = FontRenderer::instance();

		if (!font.is_loaded())
			(void)font.load(16.0f);
		font.draw_text_centered(text.data(), WIDTH, HEIGHT, WIDTH / 2, 8,
			"You died", 0xFFFFFFU, 28.0f);
		font.draw_text_centered(text.data(), WIDTH, HEIGHT, WIDTH / 2, 52,
			"Press Space to respawn", 0xFFFFFFU, 14.0f);
		font.draw_text_centered(shadow.data(), WIDTH, HEIGHT, WIDTH / 2 + 2, 10,
			"You died", 0xFFFFFFU, 28.0f);
		font.draw_text_centered(shadow.data(), WIDTH, HEIGHT, WIDTH / 2 + 1, 53,
			"Press Space to respawn", 0xFFFFFFU, 14.0f);
		std::vector<uint32_t> argb(text.size(), 0U);
		for (std::size_t index = 0; index < text.size(); ++index)
		{
			const uint32_t ink = text[index] & 0xFFU;
			const uint32_t dark = (shadow[index] & 0xFFU) * 3U / 5U;

			if (ink != 0U)
				argb[index] = (std::max(ink, dark) << 24U) | 0xFFFFFFU;
			else if (dark != 0U)
				argb[index] = dark << 24U;
		}
		_overlay.upload_hud(argb.data(), WIDTH, HEIGHT, 1);
		_death_uploaded = true;
	}
	const int scale = std::max(1, this->gui_scale() - 1);
	const int width = WIDTH * scale;
	const int height = HEIGHT * scale;
	_overlay.draw_hud((_width - width) / 2, _height / 3, width, height,
		_width, _height, 1);
}

void GpuRenderer::draw_hud()
{
	if (!_ready || !_hud_state.visible)
		return ;
	if (_hud_state.dead)
	{
		this->draw_death_screen();
		return ;
	}
	if (_hud_canvas.update(_hud_state))
		_overlay.upload_hud(_hud_canvas.pixels(), HudCanvas::WIDTH,
			HudCanvas::HEIGHT);
	const int scale = this->gui_scale();
	const int width = HudCanvas::WIDTH * scale;
	const int height = HudCanvas::HEIGHT * scale;
	_overlay.draw_hud((_width - width) / 2, _height - height - scale, width,
		height, _width, _height);
}
