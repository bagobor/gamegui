#include "base64.h"

namespace gui::devtools
{

std::string base64Encode(const std::string& data)
{
	static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

	std::string out;
	out.reserve((data.size() + 2) / 3 * 4);
	size_t i = 0;
	for (; i + 3 <= data.size(); i += 3)
	{
		const unsigned int n = (static_cast<unsigned char>(data[i]) << 16) |
			(static_cast<unsigned char>(data[i + 1]) << 8) | static_cast<unsigned char>(data[i + 2]);
		out += alphabet[(n >> 18) & 63];
		out += alphabet[(n >> 12) & 63];
		out += alphabet[(n >> 6) & 63];
		out += alphabet[n & 63];
	}
	const size_t rest = data.size() - i;
	if (rest)
	{
		unsigned int n = static_cast<unsigned int>(static_cast<unsigned char>(data[i]) << 16);
		if (rest == 2)
			n |= static_cast<unsigned int>(static_cast<unsigned char>(data[i + 1]) << 8);
		out += alphabet[(n >> 18) & 63];
		out += alphabet[(n >> 12) & 63];
		out += rest == 2 ? alphabet[(n >> 6) & 63] : '=';
		out += '=';
	}
	return out;
}

}
