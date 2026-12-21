#ifndef GPU_ENTITY_RENDERER_HPP
# define GPU_ENTITY_RENDERER_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif
# include "../../src/camera/Camera.hpp"
# include "../../src/entities/EntityModel.hpp"
# include "../../src/gpur/GlslLoader.hpp"
# include "../../src/world/World.hpp"
# include "../ft_vox.hpp"
# include <string>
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
	void render(const Camera &camera, const World &world, const float *mvp);

  private:
	ft_gpu_shader _shader;
	GLuint _vao;
	GLuint _vbo;
	GLint _u_mvp;
	std::size_t _capacity_bytes;
	std::vector<EntityModelVertex> _vertices;
};

#endif
