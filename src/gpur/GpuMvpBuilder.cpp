#include "../../src/gpur/GpuMvpBuilder.hpp"

const float GpuMvpBuilder::FOV_X = 0.83909963118f;
const float GpuMvpBuilder::HEIGHT_SCALE = 0.52f;

GpuMvpBuilder::GpuMvpBuilder()
{
}

GpuMvpBuilder::GpuMvpBuilder(const GpuMvpBuilder &other)
{
	(void)other;
}

GpuMvpBuilder::~GpuMvpBuilder()
{
}

GpuMvpBuilder &GpuMvpBuilder::operator=(const GpuMvpBuilder &other)
{
	(void)other;
	return (*this);
}

void GpuMvpBuilder::view_matrix(float view[16], const Camera &camera)
{
	double	cy;
	double	sy;
	double	cp;
	double	sp;

	cy = std::cos(camera.yaw);
	sy = std::sin(camera.yaw);
	cp = std::cos(camera.pitch);
	sp = std::sin(camera.pitch);
	std::memset(view, 0, 16 * sizeof(float));
	view[0] = static_cast<float>(cy);
	view[1] = static_cast<float>(-sy * sp);
	view[2] = static_cast<float>(sy * cp);
	view[5] = static_cast<float>(cp);
	view[6] = static_cast<float>(sp);
	view[8] = static_cast<float>(-sy);
	view[9] = static_cast<float>(-cy * sp);
	view[10] = static_cast<float>(cy * cp);
	view[15] = 1.0f;
}

void GpuMvpBuilder::relative_offset(float out[3], double world_x,
	double world_y, double world_z, const Camera &camera)
{
	out[0] = static_cast<float>(world_x - camera.x);
	out[1] = static_cast<float>(world_y - camera.y);
	out[2] = static_cast<float>(world_z - camera.z);
}

void GpuMvpBuilder::split_origin(float whole[3], float fraction[3],
	const Camera &camera)
{
	const double	position[3] = {camera.x, camera.y, camera.z};
	double			floor_value;
	int				axis;

	axis = 0;
	while (axis < 3)
	{
		floor_value = std::floor(position[axis]);
		whole[axis] = static_cast<float>(floor_value);
		fraction[axis] = static_cast<float>(position[axis] - floor_value);
		axis += 1;
	}
}

void GpuMvpBuilder::proj_matrix(float proj[16], int width, int height,
	float near_z, float far_z)
{
	float	fx;
	float	fy;
	float	fn;
	float	fd;

	fx = 1.0f / FOV_X;
	fy = fx * (static_cast<float>(width) * 0.5f) / (static_cast<float>(height)
			* HEIGHT_SCALE);
	fn = far_z + near_z;
	fd = far_z - near_z;
	std::memset(proj, 0, 16 * sizeof(float));
	proj[0] = fx;
	proj[5] = fy;
	proj[10] = fn / fd;
	proj[11] = 1.0f;
	proj[14] = -2.0f * near_z * far_z / fd;
}

void GpuMvpBuilder::multiply(float out[16], const float proj[16],
	const float view[16])
{
	float	s;

	for (int col = 0; col < 4; ++col)
		for (int row = 0; row < 4; ++row)
		{
			s = 0.0f;
			for (int k = 0; k < 4; ++k)
				s += proj[k * 4 + row] * view[col * 4 + k];
			out[col * 4 + row] = s;
		}
}

void GpuMvpBuilder::unproject(float out[3], float ndc_x, float ndc_y,
	float depth, float near_z, float far_z, const float tan_extent[2])
{
	const float	z = linearize_depth(depth, near_z, far_z);

	out[0] = ndc_x * tan_extent[0] * z;
	out[1] = ndc_y * tan_extent[1] * z;
	out[2] = z;
}

float GpuMvpBuilder::linearize_depth(float depth, float near_z, float far_z)
{
	const float	ndc = depth * 2.0f - 1.0f;

	return (2.0f * near_z * far_z / ((far_z + near_z) - ndc * (far_z - near_z)));
}

void GpuMvpBuilder::view_basis(float right[3], float up[3], float forward[3],
	float tan_extent[2], const Camera &camera, int width, int height)
{
	float	view[16];
	float	proj[16];

	view_matrix(view, camera);
	proj_matrix(proj, width, height, 0.08f, 1000.0f);
	/* The view matrix is a pure rotation: its rows are the camera axes. */
	for (int axis = 0; axis < 3; ++axis)
	{
		right[axis] = view[axis * 4 + 0];
		up[axis] = view[axis * 4 + 1];
		forward[axis] = view[axis * 4 + 2];
	}
	tan_extent[0] = 1.0f / proj[0];
	tan_extent[1] = 1.0f / proj[5];
}

void GpuMvpBuilder::build(float out[16], const Camera &camera, int width,
	int height, float near_z, float far_z)
{
	float	view[16], proj[16];

	view_matrix(view, camera);
	proj_matrix(proj, width, height, near_z, far_z);
	multiply(out, proj, view);
}
