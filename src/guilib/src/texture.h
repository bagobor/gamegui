#pragma once

#include "size.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace gui
{
	struct RenderDevice;


	class Texture
	{
	protected:
		explicit Texture(RenderDevice& owner) : m_owner(owner),
			m_format(PF_INVALID),
			m_image_format(DF_RAW),
			m_size(-1,-1)
		{
		}

	public:
		// texture format flags
		enum PixelFormat
		{
			PF_INVALID = 0x0,
			PF_FLAG_ALPHA = 0x1,
			PF_FLAG_COMPRESSED = 0x02,
			PF_RGB888 = 0x10, //! Each pixel is 3 bytes. RGB in that order.
			PF_RGBA8888 = PF_RGB888 | PF_FLAG_ALPHA,//! Each pixel is 4 bytes. RGBA in that order.
			PF_RGB565 = 0x20, // platform dependent
			PF_RGBA4444 = 0x30 | PF_FLAG_ALPHA, // platform dependent
			PF_RGB5A1 = 0x40 | PF_FLAG_ALPHA,
			PF_PVRTC4 = 0x50 | PF_FLAG_ALPHA | PF_FLAG_COMPRESSED,
			PF_PVRTC2 = 0x60 | PF_FLAG_ALPHA | PF_FLAG_COMPRESSED,
			PF_A8 = 0x70 | PF_FLAG_ALPHA, //! 1 byte of coverage; samples as white with that alpha (glyphs, masks).
			PF_R8 = 0x80, //! 1 byte; samples as (r, 0, 0, 1).
			PF_RG8 = 0x90, //! 2 bytes, red then green; samples as (r, g, 0, 1).
			PF_R16F = 0xA0, //! A 16-bit IEEE half float; samples as (r, 0, 0, 1).
			PF_RGBA16F = 0xB0 | PF_FLAG_ALPHA, //! 4 half floats, RGBA in that order.

			//! Default texture format: RGBA8888
			PF_Default = PF_RGBA8888,

			PF_MASK = 0xFF
		};

		/// Bytes one pixel of an uncompressed format takes; 0 for a
		/// compressed or unknown one.
		static unsigned int bytesPerPixel(PixelFormat format)
		{
			switch (format) {
			case PF_A8:
			case PF_R8:			return 1;
			case PF_RG8:
			case PF_R16F:
			case PF_RGB565:
			case PF_RGBA4444:
			case PF_RGB5A1:		return 2;
			case PF_RGB888:		return 3;
			case PF_RGBA8888:	return 4;
			case PF_RGBA16F:	return 8;
			default:			return 0;
			}
		}

		enum ImageFormat
		{
			DF_FLAG_HARDWARE = 0x10,
			DF_JPG = 0,
			DF_PVR_APPLE = 0x1 | DF_FLAG_HARDWARE,
			DF_PVR_IMAGINATION = 0x2 | DF_FLAG_HARDWARE,
			DF_PNG = 0x3,
			DF_WEBP = 0x4,
			DF_RAW = 0x5,
			DF_UNKNOWN
		};

		virtual ~Texture() { touchGeneration(); }

		// Counts the times a texture went away or changed (Renderer::
		// updateTexture): a window's cached quads that point at one are only
		// drawn again while it is unchanged. See WindowBase::draw.
		static unsigned generation() { return counter().load(std::memory_order_relaxed); }
		static void touchGeneration() { counter().fetch_add(1, std::memory_order_relaxed); }

		const Size& getSize() const { return m_size; }
		virtual float getWidth(void) const { return m_size.width; }
		virtual float getHeight(void) const { return m_size.height; }

		RenderDevice&	getRenderer(void) const { return m_owner; }
		PixelFormat getPixelFormat() const { return m_format; }

		virtual void update(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format) = 0;

		/// data holds the entire updated image in tightly packed rows of width
		/// texels. Only the in-bounds rectangle at (x, y), from the top left,
		/// has changed. Backends without partial uploads can replace the image.
		/// Use Renderer::updateTextureRegion to invalidate cached draws.
		virtual void updateRegion(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format,
			unsigned int /*x*/, unsigned int /*y*/, unsigned int /*regionWidth*/, unsigned int /*regionHeight*/)
		{
			update(data, size, width, height, format);
		}

	private:
		static std::atomic<unsigned>& counter() { static std::atomic<unsigned> c{0}; return c; }

	protected:
		friend class Renderer;
		// The caller supplies the entire image, even for a narrow update.
		// As in copyPixels(), a zero byte count means the size is unspecified.
		static bool validRegion(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format,
			unsigned int x, unsigned int y, unsigned int regionWidth, unsigned int regionHeight)
		{
			const size_t bpp = bytesPerPixel(format);
			if (!data || !bpp || !regionWidth || !regionHeight || x >= width || y >= height ||
				regionWidth > width - x || regionHeight > height - y)
				return false;
			return width <= (size ? size : SIZE_MAX) / bpp / height;
		}

		Texture& operator=(const Texture&) = delete;
		Texture(const Texture&) = delete;

		void setPixelFormat(PixelFormat fmt) { m_format = fmt; }

	protected:
		RenderDevice& m_owner;
		PixelFormat m_format;
		ImageFormat m_image_format;
		Size m_size;
		std::string m_filename;
		std::string m_resourceGroup;
	};

	typedef std::shared_ptr<Texture> TexturePtr;
}
