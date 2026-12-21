#include "../../src/gpur/GpuSceneDepth.hpp"

GpuSceneDepth::GpuSceneDepth() : _texture(0), _width(0), _height(0)
{
}

GpuSceneDepth::GpuSceneDepth(const GpuSceneDepth &other) : _texture(0),
	_width(0), _height(0)
{
	(void)other;
}

GpuSceneDepth::~GpuSceneDepth()
{
	destroy();
}

GpuSceneDepth &GpuSceneDepth::operator=(const GpuSceneDepth &other)
{
	(void)other;
	return (*this);
}

void GpuSceneDepth::allocate()
{
	if (_texture == 0 || _width <= 0 || _height <= 0)
		return ;
	glBindTexture(GL_TEXTURE_2D, _texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, _width, _height, 0,
		GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
	glBindTexture(GL_TEXTURE_2D, 0);
}

bool GpuSceneDepth::initialize(int width, int height)
{
	destroy();
	glGenTextures(1, &_texture);
	glBindTexture(GL_TEXTURE_2D, _texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindTexture(GL_TEXTURE_2D, 0);
	_width = width;
	_height = height;
	allocate();
	return (_texture != 0);
}

void GpuSceneDepth::destroy()
{
	if (_texture != 0)
	{
		glDeleteTextures(1, &_texture);
		_texture = 0;
	}
	_width = 0;
	_height = 0;
}

void GpuSceneDepth::resize(int width, int height)
{
	if (_width == width && _height == height)
		return ;
	_width = width;
	_height = height;
	allocate();
}

void GpuSceneDepth::capture()
{
	if (_texture == 0 || _width <= 0 || _height <= 0)
		return ;
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, _texture);
	glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, _width, _height);
	glActiveTexture(GL_TEXTURE0);
}

void GpuSceneDepth::bind(int unit) const
{
	glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
	glBindTexture(GL_TEXTURE_2D, _texture);
	glActiveTexture(GL_TEXTURE0);
}
