#include "image_decode.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <csetjmp>
#include <cstring>

#include "png.h"

#ifdef _MSC_VER
// libpng reports a decode error by longjmp; MSVC warns of every setjmp in C++
#	pragma warning(disable: 4611)
#endif

namespace gui
{
	namespace platform_common
	{
		namespace
		{
			struct ImageSource
			{
				const unsigned char* data;
				size_t size;
				size_t offset;
			};

			void pngReadCallback(png_structp png_ptr, png_bytep data, png_size_t length)
			{
				ImageSource* isource = (ImageSource*)png_get_io_ptr(png_ptr);

				if (length <= isource->size - isource->offset)
				{
					memcpy(data, isource->data + isource->offset, length);
					isource->offset += length;
				}
				else
				{
					png_error(png_ptr, "pngReaderCallback failed");
				}
			}

			// Upper bound for either side of a decoded image. Keeps the size
			// arithmetic below well inside 32 bits and rejects hostile headers.
			const png_uint_32 MAX_PNG_DIMENSION = 16384;

			// All buffers are owned by the caller, so the libpng longjmp on
			// error never has to unwind an object that owns memory.
			bool decodePNGInto(const void* src, size_t src_size,
				std::vector<png_byte>& pixels, std::vector<png_bytep>& rows,
				unsigned int& out_width, unsigned int& out_height)
			{
				const size_t PNG_SIG_SIZE = 8;
				if (!src || src_size < PNG_SIG_SIZE) return false;
				if (src_size > (size_t)INT_MAX) return false;
				if (png_sig_cmp((png_const_bytep)src, 0, PNG_SIG_SIZE)) return false;

				png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
				if (!png_ptr) return false;

				png_infop info_ptr = png_create_info_struct(png_ptr);
				if (!info_ptr)
				{
					png_destroy_read_struct(&png_ptr, nullptr, nullptr);
					return false;
				}

				// libpng reports every decode error by jumping back here.
				if (setjmp(png_jmpbuf(png_ptr)))
				{
					png_destroy_read_struct(&png_ptr, &info_ptr, nullptr);
					return false;
				}

				ImageSource imageSource;
				imageSource.data = (const unsigned char*)src;
				imageSource.size = src_size;
				imageSource.offset = 0;
				png_set_read_fn(png_ptr, &imageSource, pngReadCallback);

				png_read_info(png_ptr, info_ptr);

				const png_uint_32 width = png_get_image_width(png_ptr, info_ptr);
				const png_uint_32 height = png_get_image_height(png_ptr, info_ptr);
				if (!width || !height || width > MAX_PNG_DIMENSION || height > MAX_PNG_DIMENSION)
					png_error(png_ptr, "unsupported image size");

				const int bit_depth = png_get_bit_depth(png_ptr, info_ptr);
				const int color_type = png_get_color_type(png_ptr, info_ptr);

				// Request every transformation BEFORE png_read_update_info, so
				// the row size it reports matches what png_read_image writes.
				if (color_type == PNG_COLOR_TYPE_PALETTE)
					png_set_palette_to_rgb(png_ptr);
				if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8)
					png_set_expand_gray_1_2_4_to_8(png_ptr);
				if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS))
					png_set_tRNS_to_alpha(png_ptr);
				if (bit_depth == 16)
					png_set_strip_16(png_ptr);
				if (bit_depth < 8)
					png_set_packing(png_ptr);
				if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA)
					png_set_gray_to_rgb(png_ptr);
				// Images without alpha get an opaque alpha channel; libpng
				// skips the filler for rows that already carry alpha.
				png_set_filler(png_ptr, 0xFF, PNG_FILLER_AFTER);
				png_set_interlace_handling(png_ptr);

				png_read_update_info(png_ptr, info_ptr);

				const size_t rowbytes = png_get_rowbytes(png_ptr, info_ptr);
				if (rowbytes != (size_t)width * 4)
					png_error(png_ptr, "unexpected row size");

				pixels.resize(rowbytes * height);
				rows.resize(height);
				for (png_uint_32 i = 0; i < height; ++i)
					rows[i] = &pixels[0] + (size_t)i * rowbytes;

				png_read_image(png_ptr, &rows[0]);
				png_read_end(png_ptr, nullptr);

				png_destroy_read_struct(&png_ptr, &info_ptr, nullptr);

				out_width = width;
				out_height = height;
				return true;
			}

			// Expands an n-bit channel to 8 bits.
			inline uint8_t expand(unsigned value, unsigned bits)
			{
				const unsigned max = (1u << bits) - 1u;
				return (uint8_t)((value * 255u + max / 2u) / max);
			}

			// Reads a native-endian IEEE half float, clamped to [0, 1], as 8 bits.
			inline uint8_t halfToUnorm8(const uint8_t* p)
			{
				uint16_t h; memcpy(&h, p, 2);
				const unsigned exponent = (h >> 10) & 0x1f;
				const unsigned mantissa = h & 0x3ff;
				float v;
				if (exponent == 0)
					v = std::ldexp((float)mantissa, -24);
				else if (exponent == 31)
					v = mantissa ? 0.f : 1.f;	// NaN reads as 0, infinity as the most
				else
					v = std::ldexp((float)(mantissa | 0x400), (int)exponent - 25);
				if (h & 0x8000)
					v = 0.f;
				return (uint8_t)(std::min(v, 1.f) * 255.f + 0.5f);
			}
		}

		bool decodePNG(const void* src, size_t src_size,
			std::vector<uint8_t>& rgba, unsigned int& width, unsigned int& height)
		{
			std::vector<png_bytep> rows;
			return decodePNGInto(src, src_size, rgba, rows, width, height);
		}

		bool loadImageFile(filesystem& fs, const std::string& filename,
			std::vector<uint8_t>& rgba, unsigned int& width, unsigned int& height)
		{
			std::string lowerCase(filename);
			for (size_t i = 0; i < lowerCase.length(); ++i)
				lowerCase[i] = (char)tolower((unsigned char)lowerCase[i]);

			if (std::string::npos == lowerCase.find(".png"))
				return false;

			data_ptr data = fs.load_binary(filename);
			if (!data || !data->ptr)
				return false;

			return decodePNG(data->ptr, data->size, rgba, width, height);
		}

		bool convertToRGBA8(const void* data, size_t size, unsigned int width, unsigned int height,
			Texture::PixelFormat format, std::vector<uint8_t>& rgba)
		{
			const size_t pixels = (size_t)width * height;
			rgba.assign(pixels * 4, 0);
			if (!pixels)
				return false;

			const size_t bytes_per_pixel = Texture::bytesPerPixel(format);
			if (!bytes_per_pixel)
				return false;

			if (!data)
				return true;
			if (size && size < pixels * bytes_per_pixel)
				return false;

			const uint8_t* src = (const uint8_t*)data;
			uint8_t* dst = &rgba[0];

			switch (format) {
			case Texture::PF_RGBA8888:
				memcpy(dst, src, pixels * 4);
				break;

			case Texture::PF_RGB888:
				for (size_t i = 0; i < pixels; ++i, src += 3, dst += 4) {
					dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = 255;
				}
				break;

			// The 16-bit formats are native-endian words, laid out the way
			// OpenGL reads GL_UNSIGNED_SHORT_5_6_5 and friends: red in the
			// highest bits.
			case Texture::PF_RGB565:
				for (size_t i = 0; i < pixels; ++i, src += 2, dst += 4) {
					uint16_t v; memcpy(&v, src, 2);
					dst[0] = expand((v >> 11) & 0x1f, 5);
					dst[1] = expand((v >> 5) & 0x3f, 6);
					dst[2] = expand(v & 0x1f, 5);
					dst[3] = 255;
				}
				break;

			case Texture::PF_RGBA4444:
				for (size_t i = 0; i < pixels; ++i, src += 2, dst += 4) {
					uint16_t v; memcpy(&v, src, 2);
					dst[0] = expand((v >> 12) & 0xf, 4);
					dst[1] = expand((v >> 8) & 0xf, 4);
					dst[2] = expand((v >> 4) & 0xf, 4);
					dst[3] = expand(v & 0xf, 4);
				}
				break;

			case Texture::PF_RGB5A1:
				for (size_t i = 0; i < pixels; ++i, src += 2, dst += 4) {
					uint16_t v; memcpy(&v, src, 2);
					dst[0] = expand((v >> 11) & 0x1f, 5);
					dst[1] = expand((v >> 6) & 0x1f, 5);
					dst[2] = expand((v >> 1) & 0x1f, 5);
					dst[3] = (v & 1) ? 255 : 0;
				}
				break;

			case Texture::PF_A8:
				for (size_t i = 0; i < pixels; ++i, ++src, dst += 4) {
					dst[0] = dst[1] = dst[2] = 255;
					dst[3] = src[0];
				}
				break;

			case Texture::PF_R8:
				for (size_t i = 0; i < pixels; ++i, ++src, dst += 4) {
					dst[0] = src[0]; dst[3] = 255;
				}
				break;

			case Texture::PF_RG8:
				for (size_t i = 0; i < pixels; ++i, src += 2, dst += 4) {
					dst[0] = src[0]; dst[1] = src[1]; dst[3] = 255;
				}
				break;

			case Texture::PF_R16F:
				for (size_t i = 0; i < pixels; ++i, src += 2, dst += 4) {
					dst[0] = halfToUnorm8(src); dst[3] = 255;
				}
				break;

			case Texture::PF_RGBA16F:
				for (size_t i = 0; i < pixels; ++i, src += 8, dst += 4)
					for (int c = 0; c < 4; ++c)
						dst[c] = halfToUnorm8(src + c * 2);
				break;

			default:
				return false;
			}

			return true;
		}

		bool copyPixels(const void* data, size_t size, unsigned int width, unsigned int height,
			Texture::PixelFormat format, std::vector<uint8_t>& out)
		{
			const size_t bytes = (size_t)width * height * Texture::bytesPerPixel(format);
			out.assign(bytes, 0);
			if (!bytes)
				return false;
			if (!data)
				return true;
			if (size && size < bytes)
				return false;
			memcpy(&out[0], data, bytes);
			return true;
		}
	}
}
