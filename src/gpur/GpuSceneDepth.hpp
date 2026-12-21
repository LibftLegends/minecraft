#ifndef GPU_SCENE_DEPTH_HPP
# define GPU_SCENE_DEPTH_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif
# include "../ft_vox.hpp"

/* A texture holding a copy of the depth buffer after the opaque geometry, so
 * later passes (water now, ambient occlusion later) can ask how far away the
 * scene behind a pixel is. Bound on texture unit 1. */
class GpuSceneDepth
{
  public:
	GpuSceneDepth();
	GpuSceneDepth(const GpuSceneDepth &other);
	~GpuSceneDepth();
	GpuSceneDepth &operator=(const GpuSceneDepth &other);

	bool initialize(int width, int height);
	void destroy();
	void resize(int width, int height);
	/* Copies the current depth buffer into the texture. */
	void capture();
	void bind(int unit) const;

  private:
	GLuint _texture;
	int _width;
	int _height;

	void allocate();
};

#endif
