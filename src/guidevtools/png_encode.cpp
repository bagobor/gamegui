#include "png_encode.h"

#include <png.h>

#include <climits>
#include <cstring>

namespace gui::devtools
{

std::string encodePng(const unsigned char* rgba, int width, int height, size_t stride)
{
	if (!rgba || width < 1 || height < 1 || stride < static_cast<size_t>(width) * 4u || stride > static_cast<size_t>(INT_MAX))
		return std::string();
	png_image image;
	std::memset(&image, 0, sizeof(image));
	image.version = PNG_IMAGE_VERSION;
	image.width = static_cast<png_uint_32>(width);
	image.height = static_cast<png_uint_32>(height);
	image.format = PNG_FORMAT_RGBA;
	// in components, which are bytes at 8 bits a channel
	const png_int_32 rowStride = static_cast<png_int_32>(stride);

	// the size first, then the PNG into a buffer of that size
	png_alloc_size_t size = 0;
	if (!png_image_write_to_memory(&image, nullptr, &size, 0, rgba, rowStride, nullptr) || size == 0)
	{
		png_image_free(&image);
		return std::string();
	}
	std::string png(size, '\0');
	if (!png_image_write_to_memory(&image, &png[0], &size, 0, rgba, rowStride, nullptr))
	{
		png_image_free(&image);
		return std::string();
	}
	png.resize(size);
	return png;
}

}
