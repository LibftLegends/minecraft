#ifndef GPU_CLOUD_RENDERER_HPP
# define GPU_CLOUD_RENDERER_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif
# include "../../src/camera/Camera.hpp"
# include "../../src/gpur/CloudField.hpp"
# include "../../src/gpur/GlslLoader.hpp"
# include "../ft_vox.hpp"
# include <string>
# include <vector>

/* Draws the drifting cloud layer. The slab geometry is built once around an
 * anchor cell and only rebuilt when the camera wanders several cells away. */
class GpuCloudRenderer
{
  public:
	GpuCloudRenderer();
	GpuCloudRenderer(const GpuCloudRenderer &other);
	~GpuCloudRenderer();
	GpuCloudRenderer &operator=(const GpuCloudRenderer &other);

	bool initialize(const std::string &shader_dir);
	void destroy();
	void render(const Camera &camera, const float *mvp, const float tint[3]);

  private:
	ft_gpu_shader _shader;
	GLuint _vao;
	GLuint _vbo;
	GLint _u_mvp;
	GLint _u_offset;
	GLint _u_alpha;
	GLint _u_fade_range;
	GLint _u_tint = -1;
	GLsizei _vertex_count;
	bool _built;
	int32_t _anchor_cell_x;
	int32_t _anchor_cell_z;
	std::vector<CloudVertex> _vertices;
};

#endif
