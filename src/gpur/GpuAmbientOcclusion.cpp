#include "../../src/gpur/GpuAmbientOcclusion.hpp"
#include <algorithm>

GpuAmbientOcclusion::GpuAmbientOcclusion() : _fbo(0), _texture(0), _width(0),
	_height(0)
{
}

GpuAmbientOcclusion::GpuAmbientOcclusion(const GpuAmbientOcclusion &other)
	: _fbo(0), _texture(0), _width(0), _height(0)
{
	(void)other;
}

GpuAmbientOcclusion::~GpuAmbientOcclusion()
{
	destroy();
}

GpuAmbientOcclusion &GpuAmbientOcclusion::operator=(
	const GpuAmbientOcclusion &other)
{
	(void)other;
	return (*this);
}

void GpuAmbientOcclusion::allocate()
{
	if (_texture == 0 || _width <= 0 || _height <= 0)
		return ;
	glBindTexture(GL_TEXTURE_2D, _texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, _width, _height, 0, GL_RED,
		GL_UNSIGNED_BYTE, nullptr);
	glBindTexture(GL_TEXTURE_2D, 0);
}

bool GpuAmbientOcclusion::initialize(int screen_width, int screen_height)
{
	GLenum status;

	destroy();
	_width = std::max(1, screen_width / 2);
	_height = std::max(1, screen_height / 2);
	glGenTextures(1, &_texture);
	glBindTexture(GL_TEXTURE_2D, _texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindTexture(GL_TEXTURE_2D, 0);
	allocate();
	glGenFramebuffers(1, &_fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, _fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
		_texture, 0);
	status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	if (status != GL_FRAMEBUFFER_COMPLETE)
	{
		destroy();
		return (false);
	}
	return (true);
}

void GpuAmbientOcclusion::destroy()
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
	_width = 0;
	_height = 0;
}

void GpuAmbientOcclusion::resize(int screen_width, int screen_height)
{
	const int width = std::max(1, screen_width / 2);
	const int height = std::max(1, screen_height / 2);

	if (_texture == 0 || (width == _width && height == _height))
		return ;
	_width = width;
	_height = height;
	allocate();
}

void GpuAmbientOcclusion::begin()
{
	glBindFramebuffer(GL_FRAMEBUFFER, _fbo);
	glViewport(0, 0, _width, _height);
}

void GpuAmbientOcclusion::end(int screen_width, int screen_height)
{
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glViewport(0, 0, screen_width, screen_height);
}

void GpuAmbientOcclusion::bind_texture(int unit) const
{
	glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
	glBindTexture(GL_TEXTURE_2D, _texture);
	glActiveTexture(GL_TEXTURE0);
}

int GpuAmbientOcclusion::width() const
{
	return (_width);
}

int GpuAmbientOcclusion::height() const
{
	return (_height);
}

bool GpuAmbientOcclusion::ready() const
{
	return (_fbo != 0 && _texture != 0);
}
