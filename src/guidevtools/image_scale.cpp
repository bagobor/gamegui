#include "image_scale.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace gui::devtools
{

	std::vector<unsigned char> downscaleRgba(const unsigned char* rgba, int width, int height, int maxWidth, int maxHeight,
		int& outWidth, int& outHeight)
	{
		double scale = 1.0;
		if (maxWidth > 0 && width > maxWidth)
			scale = std::min(scale, static_cast<double>(maxWidth) / width);
		if (maxHeight > 0 && height > maxHeight)
			scale = std::min(scale, static_cast<double>(maxHeight) / height);
		outWidth = std::max(1, static_cast<int>(width * scale));
		outHeight = std::max(1, static_cast<int>(height * scale));
		const size_t bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
		if (outWidth == width && outHeight == height)
			return std::vector<unsigned char>(rgba, rgba + bytes);

		std::vector<unsigned char> out(static_cast<size_t>(outWidth) * static_cast<size_t>(outHeight) * 4u);
		for (int y = 0; y < outHeight; ++y)
		{
			const int y0 = static_cast<int>(static_cast<long long>(y) * height / outHeight);
			const int y1 = std::max(y0 + 1, static_cast<int>(static_cast<long long>(y + 1) * height / outHeight));
			for (int x = 0; x < outWidth; ++x)
			{
				const int x0 = static_cast<int>(static_cast<long long>(x) * width / outWidth);
				const int x1 = std::max(x0 + 1, static_cast<int>(static_cast<long long>(x + 1) * width / outWidth));
				std::uint64_t sum[4] = { 0, 0, 0, 0 };
				for (int sy = y0; sy < y1; ++sy)
					for (int sx = x0; sx < x1; ++sx)
					{
						const unsigned char* p = rgba + (static_cast<size_t>(sy) * static_cast<size_t>(width) + static_cast<size_t>(sx)) * 4u;
						for (int c = 0; c < 4; ++c)
							sum[c] += p[c];
					}
				const auto n = static_cast<std::uint64_t>(y1 - y0) * static_cast<std::uint64_t>(x1 - x0);
				unsigned char* q = &out[(static_cast<size_t>(y) * static_cast<size_t>(outWidth) + static_cast<size_t>(x)) * 4u];
				for (int c = 0; c < 4; ++c)
					q[c] = static_cast<unsigned char>((sum[c] + n / 2) / n);
			}
		}
		return out;
	}

}
