#pragma once
// Private to guidevtools: frames made smaller, for the screencast.

#include <vector>

namespace gui::devtools
{
	/// rgba (width x height, four bytes a pixel, rows packed, the top row
	/// first) made to fit maxWidth x maxHeight, its aspect kept, each pixel
	/// the mean of the ones it covers. Never larger: a frame that fits, and
	/// a limit of 0 or less, give a copy. outWidth and outHeight tell its
	/// size, each at least 1.
	std::vector<unsigned char> downscaleRgba(const unsigned char* rgba, int width, int height, int maxWidth, int maxHeight,
		int& outWidth, int& outHeight);
}
