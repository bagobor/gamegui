#pragma once

// Image helpers shared by every render device: they turn whatever guilib
// hands a device (a PNG file, raw pixels in one of Texture::PixelFormat)
// into tightly packed 8-bit RGBA, top row first.

#include <guilib/guilib.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gui
{
	namespace platform_common
	{
		/// Decodes a PNG held in memory. Returns false on a malformed file or
		/// one larger than 16384 pixels on a side.
		bool decodePNG(const void* src, size_t src_size,
			std::vector<uint8_t>& rgba, unsigned int& width, unsigned int& height);

		/// Loads an image file through the GUI file system. Only PNG is
		/// supported; the extension decides.
		bool loadImageFile(filesystem& fs, const std::string& filename,
			std::vector<uint8_t>& rgba, unsigned int& width, unsigned int& height);

		/// Converts raw pixels to RGBA8, for a device that cannot store the
		/// format itself: the result samples as the format would. data may be
		/// null: the result is then transparent black. Returns false for a
		/// format it cannot expand (the compressed PVRTC ones).
		bool convertToRGBA8(const void* data, size_t size, unsigned int width, unsigned int height,
			Texture::PixelFormat format, std::vector<uint8_t>& rgba);

		/// Copies raw pixels of an uncompressed format as they are, for a
		/// device that stores that format; zeros when data is null. Returns
		/// false for a compressed format or a size too small for the image.
		bool copyPixels(const void* data, size_t size, unsigned int width, unsigned int height,
			Texture::PixelFormat format, std::vector<uint8_t>& out);
	}
}
