#pragma once
// Private to guidevtools: frames as PNG, for screenshots.

#include <cstddef>
#include <string>

namespace gui::devtools
{
	/// The PNG of an RGBA image, 8 bits a channel, width x height pixels
	/// (each at least 1), the top row first; a row starts stride bytes
	/// after the one above it (width * 4 for rows packed together, more for
	/// a part cut from a wider image). Alpha goes in as it is. Empty when
	/// libpng fails.
	std::string encodePng(const unsigned char* rgba, int width, int height, size_t stride);
}
