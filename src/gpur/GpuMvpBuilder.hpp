#ifndef GPU_MVP_BUILDER_HPP
# define GPU_MVP_BUILDER_HPP

# include "../../src/camera/Camera.hpp"
# include "../ft_vox.hpp"

class GpuMvpBuilder
{
  public:
	GpuMvpBuilder();
	GpuMvpBuilder(const GpuMvpBuilder &other);
	~GpuMvpBuilder();
	GpuMvpBuilder &operator=(const GpuMvpBuilder &other);

	/* The matrix only rotates: it has no translation. Every world position
	 * must reach the shader already relative to the camera, so values stay
	 * small and float precision does not degrade far from the origin (the
	 * world extends to +-5,000,000 blocks, where a float resolves only 0.5). */
	static void build(float out[16], const Camera &camera, int width,
		int height, float near_z, float far_z);
	/* (world - camera), subtracted in double and then narrowed to float. */
	static void relative_offset(float out[3], double world_x, double world_y,
		double world_z, const Camera &camera);
	/* Camera position as an exact whole part and a small fraction. For data
	 * stored in absolute float coordinates (for example a vertex buffer of
	 * integer corners), compute (position - whole) - fraction in the shader. */
	static void split_origin(float whole[3], float fraction[3],
		const Camera &camera);

  private:
	static const float FOV_X;
	static const float HEIGHT_SCALE;

	static void view_matrix(float view[16], const Camera &camera);
	static void proj_matrix(float proj[16], int width, int height, float near_z,
		float far_z);
	static void multiply(float out[16], const float proj[16],
		const float view[16]);
};

#endif
