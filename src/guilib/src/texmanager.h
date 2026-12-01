#pragma once

#include <memory>
#include <string>

#include "resourcemanager.h"

namespace gui
{
	class Renderer;
	class Texture;
	typedef std::weak_ptr<Texture> TextureWeakPtr;
	typedef std::shared_ptr<Texture> TexturePtr;

	// Approximate memory a texture takes: its pixels in its pixel format.
	std::size_t textureMemoryBytes(const Texture& tex);

	// Textures loaded from files, shared by file name.
	class TextureCache
	{
	public:
		explicit TextureCache(Renderer& render);

		TexturePtr	createTexture(const std::string& filename);

		// Forgets every texture, e.g. when the graphics context is lost.
		void	cleanup();

		// Statistics, the reuse budget (in bytes of texture memory), a default
		// texture for missing files and so on.
		ResourceManager<Texture>& resources() { return m_textures; }

	private:
		ResourceManager<Texture> m_textures;
	};
}
