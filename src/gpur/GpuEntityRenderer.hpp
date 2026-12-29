#ifndef GPU_ENTITY_RENDERER_HPP
# define GPU_ENTITY_RENDERER_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif
# include "../../src/camera/Camera.hpp"
# include "../../src/entities/EntityModel.hpp"
# include "../../src/gpur/GlslLoader.hpp"
# include "../../src/gpur/GpuAtmosphere.hpp"
# include "../../src/world/World.hpp"
# include "../ft_vox.hpp"
# include <string>
# include <memory>
# include <unordered_map>
# include <vector>

/*
 * Draws the hostile mobs as coloured blocky models. Geometry is rebuilt every
 * frame from the entity store (a few dozen boxes per mob) with positions
 * relative to the camera, so it follows the same camera-relative convention
 * as the world meshes.
 */
class GpuEntityRenderer
{
  public:
	GpuEntityRenderer();
	GpuEntityRenderer(const GpuEntityRenderer &other);
	~GpuEntityRenderer();
	GpuEntityRenderer &operator=(const GpuEntityRenderer &other);

	bool initialize(const std::string &shader_dir);
	void destroy();
	void render(const Camera &camera, const World &world, const float *mvp,
		const FogParameters &fog, const WorldItemRenderQuery *drops);
	/* Draws a model on top of the finished scene (the held arm): the depth
	 * buffer is cleared first so it never disappears into a wall. */
	void draw_on_top(const std::vector<EntityModelVertex> &vertices, const float *mvp);

  private:
	ft_gpu_shader _shader;
	GLuint _vao;
	GLuint _vbo;
	GLint _u_mvp;
	GLint _u_fog_color = -1;
	GLint _u_fog_range = -1;
	std::size_t _capacity_bytes;
	std::vector<EntityModelVertex> _vertices;
	/* Health seen last frame and when each creature was last hurt, to tint
	 * it red for HURT_SECONDS after any damage. */
	struct HurtTrack
	{
		int32_t health;
		double hurt_at;
		bool seen;
	};
	static constexpr double HURT_SECONDS = 0.4;
	std::unordered_map<uint32_t, HurtTrack> _hurt;
	/* Items lying in the world, drawn as small spinning blocks. */
	static constexpr double DROPPED_ITEM_RADIUS = 32.0;
	std::unique_ptr<class MinecraftItemCatalog> _item_catalog;
	/* Item icons for items drawn as sprites, by item id. */
	std::unordered_map<int32_t, std::vector<uint32_t>> _item_icons;
	void build_dropped_items(const Camera &camera, const World &world,
		const WorldItemRenderQuery *drops, double time_seconds);
};

#endif
