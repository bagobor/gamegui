#pragma once

#include <string>

namespace gui
{
	/// @brief - type to render
	enum class ImageOps
	{
		Stretch = 0,
		Tile,
		None,
		Zoom,
		Center
	};

	/// Stretch for a name it does not know, as layout XML has it.
	ImageOps StringToImageOps(const std::string& str);
	/// False, leaving `op` as it is, for a name it does not know.
	bool StringToImageOps(const std::string& str, ImageOps& op);
	const std::string& ImageOpsToString(ImageOps op);
}
