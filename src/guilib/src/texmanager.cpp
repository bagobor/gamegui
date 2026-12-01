#include "stdafx.h"
#include "texmanager.h"
#include "texture.h"
#include "renderer.h"

namespace gui
{

namespace
{
	// Approximate memory a texture takes, for the reuse budget.
	std::size_t textureBytes(const Texture& tex)
	{
		const Size& size = tex.getSize();
		const double pixels = (double)size.width * (double)size.height;
		double bytesPerPixel = 4.0;
		switch (tex.getPixelFormat())
		{
		case Texture::PF_RGB888:	bytesPerPixel = 3.0; break;
		case Texture::PF_RGB565:
		case Texture::PF_RGBA4444:
		case Texture::PF_RGB5A1:	bytesPerPixel = 2.0; break;
		case Texture::PF_PVRTC4:	bytesPerPixel = 0.5; break;
		case Texture::PF_PVRTC2:	bytesPerPixel = 0.25; break;
		default: break;
		}
		return (std::size_t)(pixels * bytesPerPixel);
	}
}

TextureCache::TextureCache(Renderer& render) :
	m_textures([&render](const std::string& filename) { return render.createTextureInstance(filename); },
		textureBytes)
{
}

TexturePtr TextureCache::createTexture(const std::string& filename)
{
	return m_textures.get(filename);
}

void TextureCache::cleanup()
{
	m_textures.clear();
}

}
