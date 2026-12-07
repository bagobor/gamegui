#pragma once

#include <string>

namespace gui::devtools
{
	/// The SHA-1 digest of data, as 20 raw bytes. The WebSocket handshake
	/// needs it (RFC 6455, section 4.2.2); nothing here relies on SHA-1
	/// for security.
	std::string sha1(const std::string& data);
}
