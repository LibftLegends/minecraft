#include "../../src/gpur/GpuShadowMap.hpp"
#include <cmath>

GpuShadowMap::GpuShadowMap() : _fbo(0), _texture(0)
{
}

GpuShadowMap::GpuShadowMap(const GpuShadowMap &other) : _fbo(0), _texture(0)
{
	(void)other;
}

GpuShadowMap::~GpuShadowMap()
{
	destroy();
}

GpuShadowMap &GpuShadowMap::operator=(const GpuShadowMap &other)
{
	(void)other;
	return (*this);
}

double GpuShadowMap::texel_size()
{
	return (2.0 * EXTENT / static_cast<double>(RESOLUTION));
}

void GpuShadowMap::build_matrix(float out[16], double camera_x, double camera_y,
	double camera_z, const float sun_direction[3])
{
	/* The light looks along -sun. */
	double forward[3] = {-static_cast<double>(sun_direction[0]),
		-static_cast<double>(sun_direction[1]),
		-static_cast<double>(sun_direction[2])};
	double right[3];
	double up[3];
	double reference[3] = {0.0, 1.0, 0.0};
	double length;
	double centre[3];
	double snapped_x;
	double snapped_y;
	const double texel = texel_size();

	length = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1]
			+ forward[2] * forward[2]);
	for (int axis = 0; axis < 3; ++axis)
		forward[axis] /= length;
	if (std::fabs(forward[1]) > 0.99)
	{
		reference[0] = 1.0;
		reference[1] = 0.0;
	}
	right[0] = reference[1] * forward[2] - reference[2] * forward[1];
	right[1] = reference[2] * forward[0] - reference[0] * forward[2];
	right[2] = reference[0] * forward[1] - reference[1] * forward[0];
	length = std::sqrt(right[0] * right[0] + right[1] * right[1]
			+ right[2] * right[2]);
	for (int axis = 0; axis < 3; ++axis)
		right[axis] /= length;
	up[0] = forward[1] * right[2] - forward[2] * right[1];
	up[1] = forward[2] * right[0] - forward[0] * right[2];
	up[2] = forward[0] * right[1] - forward[1] * right[0];
	/* The camera in light space, and where it sits once snapped to a texel. */
	centre[0] = right[0] * camera_x + right[1] * camera_y + right[2] * camera_z;
	centre[1] = up[0] * camera_x + up[1] * camera_y + up[2] * camera_z;
	centre[2] = forward[0] * camera_x + forward[1] * camera_y + forward[2] * camera_z;
	snapped_x = std::floor(centre[0] / texel + 0.5) * texel;
	snapped_y = std::floor(centre[1] / texel + 0.5) * texel;
	for (int index = 0; index < 16; ++index)
		out[index] = 0.0f;
	for (int axis = 0; axis < 3; ++axis)
	{
		out[axis * 4 + 0] = static_cast<float>(right[axis] / EXTENT);
		out[axis * 4 + 1] = static_cast<float>(up[axis] / EXTENT);
		out[axis * 4 + 2] = static_cast<float>(forward[axis] / DEPTH_RANGE);
	}
	out[12] = static_cast<float>((centre[0] - snapped_x) / EXTENT);
	out[13] = static_cast<float>((centre[1] - snapped_y) / EXTENT);
	out[14] = 0.0f;
	out[15] = 1.0f;
}

bool GpuShadowMap::initialize()
{
	GLenum status;

	destroy();
	glGenTextures(1, &_texture);
	glBindTexture(GL_TEXTURE_2D, _texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, RESOLUTION, RESOLUTION,
		0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	/* Hardware depth comparison: sampling returns the lit fraction. */
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
	glBindTexture(GL_TEXTURE_2D, 0);
	glGenFramebuffers(1, &_fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, _fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D,
		_texture, 0);
	glDrawBuffer(GL_NONE);
	glReadBuffer(GL_NONE);
	status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	if (status != GL_FRAMEBUFFER_COMPLETE)
	{
		destroy();
		return (false);
	}
	/* Start fully lit, so sampling before the first pass shows no shadow. */
	begin();
	end(0, 0);
	return (true);
}

void GpuShadowMap::destroy()
{
	if (_fbo != 0)
	{
		glDeleteFramebuffers(1, &_fbo);
		_fbo = 0;
	}
	if (_texture != 0)
	{
		glDeleteTextures(1, &_texture);
		_texture = 0;
	}
}

bool GpuShadowMap::ready() const
{
	return (_fbo != 0 && _texture != 0);
}

void GpuShadowMap::begin()
{
	glBindFramebuffer(GL_FRAMEBUFFER, _fbo);
	glViewport(0, 0, RESOLUTION, RESOLUTION);
	glClear(GL_DEPTH_BUFFER_BIT);
}

void GpuShadowMap::end(int width, int height)
{
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	if (width > 0 && height > 0)
		glViewport(0, 0, width, height);
}

void GpuShadowMap::bind_texture(int unit) const
{
	glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
	glBindTexture(GL_TEXTURE_2D, _texture);
	glActiveTexture(GL_TEXTURE0);
}
