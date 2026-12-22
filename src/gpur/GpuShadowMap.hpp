#ifndef GPU_SHADOW_MAP_HPP
# define GPU_SHADOW_MAP_HPP

# ifndef GAME_USE_VOXEL_REGION_BACKEND
#  define GAME_USE_VOXEL_REGION_BACKEND
# endif
# include "../ft_vox.hpp"

/*
 * A depth map rendered from the sun. The map covers a square of
 * 2 * EXTENT blocks centred on the camera (in the plane facing the sun), and
 * its matrix works on camera-relative positions like every other matrix here.
 * The centre is snapped to whole texels, so shadow edges stay put instead of
 * shimmering as the camera moves.
 */
class GpuShadowMap
{
  public:
	static constexpr int RESOLUTION = 2048;
	/* Half the width of the covered square, in blocks. */
	static constexpr double EXTENT = 80.0;
	/* Half the depth range along the light, in blocks. */
	static constexpr double DEPTH_RANGE = 400.0;

	GpuShadowMap();
	GpuShadowMap(const GpuShadowMap &other);
	~GpuShadowMap();
	GpuShadowMap &operator=(const GpuShadowMap &other);

	/* Matrix taking a position relative to the camera to light clip space
	 * (column major). Pure maths, used by the renderer and the validator. */
	static void build_matrix(float out[16], double camera_x, double camera_y,
		double camera_z, const float sun_direction[3]);
	/* The map's own centre, in light space (the sun's right and up axes), for
	 * a camera: the camera snapped to whole texels. A map rendered around one
	 * centre can be sampled again later from a camera that moved a little. */
	static void snapped_centre(double out[2], double camera_x, double camera_y,
		double camera_z, const float sun_direction[3]);
	/* The matrix for a map rendered around `centre` (from snapped_centre),
	 * seen from a camera that may have moved since. */
	static void build_matrix_for_centre(float out[16], double camera_x,
		double camera_y, double camera_z, const float sun_direction[3],
		const double centre[2]);
	/* World size of one texel. */
	static double texel_size();

	bool initialize();
	void destroy();
	/* Binds the map for rendering and clears it. */
	void begin();
	/* Back to the default framebuffer. */
	void end(int width, int height);
	/* Makes the depth texture available for sampling on a texture unit. */
	void bind_texture(int unit) const;
	bool ready() const;

  private:
	GLuint _fbo;
	GLuint _texture;
};

#endif
