#pragma once

#include <string>

namespace gui::devtools
{
	/// data in base64 (RFC 4648, the standard alphabet, padded with '=').
	std::string base64Encode(const std::string& data);
}
