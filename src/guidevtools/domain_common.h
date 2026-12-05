#pragma once
// Private to guidevtools: what the domains' handlers share.

#include "session.h"

#include <chrono>
#include <string>

namespace gui::devtools
{
	/// A handler's error for params it cannot take: -32602.
	inline ProtocolError invalid(const std::string& what)
	{
		return ProtocolError{ kInvalidParams, what };
	}

	/// A handler's error for a command that cannot be done: -32000.
	inline ProtocolError failed(const std::string& what)
	{
		return ProtocolError{ kServerError, what };
	}

	/// The page's one frame: its id is the target's, as /json/list gives
	/// it. The Page domain's frame and the Runtime's context name it.
	constexpr const char* kFrameId = "0";

	/// Milliseconds since the epoch, as CDP's timestamps count them.
	inline double nowMs()
	{
		return std::chrono::duration<double, std::milli>(std::chrono::system_clock::now().time_since_epoch()).count();
	}
}
