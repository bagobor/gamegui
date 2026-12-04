#include "stdafx.h"
#include "texmanager.h"
#include "texture.h"
#include "renderer.h"

namespace gui
{

std::size_t textureMemoryBytes(const Texture& tex)
{
	const Size& size = tex.getSize();
	const double pixels = (double)size.width * (double)size.height;
	// a render device reports the format it stores, which may be wider than the one it was given
	double bytesPerPixel = Texture::bytesPerPixel(tex.getPixelFormat());
	switch (tex.getPixelFormat())
	{
	case Texture::PF_PVRTC4:	bytesPerPixel = 0.5; break;
	case Texture::PF_PVRTC2:	bytesPerPixel = 0.25; break;
	default:
		if (bytesPerPixel == 0.0)
			bytesPerPixel = 4.0;
		break;
	}
	return (std::size_t)(pixels * bytesPerPixel);
}

TextureCache::TextureCache(Renderer& render) :
	m_textures([&render](const std::string& filename) { return render.createTextureInstance(filename); },
		textureMemoryBytes)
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
