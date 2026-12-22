#ifndef GPU_AMBIENT_OCCLUSION_HPP
# define GPU_AMBIENT_OCCLUSION_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif
# include "../ft_vox.hpp"

/* A one-channel texture at half the screen's width and height that the
 * ambient occlusion is worked out into, then spread back over the full-size
 * image: the occlusion is soft by nature, so a quarter of the pixels gives
 * the same picture for a quarter of the cost. */
class GpuAmbientOcclusion
{
  public:
	GpuAmbientOcclusion();
	GpuAmbientOcclusion(const GpuAmbientOcclusion &other);
	~GpuAmbientOcclusion();
	GpuAmbientOcclusion &operator=(const GpuAmbientOcclusion &other);

	bool initialize(int screen_width, int screen_height);
	void destroy();
	void resize(int screen_width, int screen_height);
	/* Draws into the texture from here until end(). */
	void begin();
	void end(int screen_width, int screen_height);
	void bind_texture(int unit) const;
	int width() const;
	int height() const;
	bool ready() const;

  private:
	GLuint _fbo;
	GLuint _texture;
	int _width;
	int _height;

	void allocate();
};

#endif
