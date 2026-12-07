#pragma once
// Private to guidevtools: what the domains' handlers share.

#include "session.h"

#include <chrono>
#include <cmath>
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

	/// The number obj[key] (obj a param's object, such as an event or a
	/// clip), checked as the params helpers check a param. Absent or null
	/// it is fallback, or kInvalidParams "<prefix><key> is missing" when
	/// required; "<prefix><key> must be a number" for another type, and
	/// "<prefix><key> is out of range" for one past 1e9 either way (a
	/// JSON number too large for a double reads as infinite).
	inline double numberField(const json& obj, const char* key, const std::string& prefix, bool required, double fallback = 0)
	{
		const auto it = obj.find(key);
		if (it == obj.end() || it->is_null())
		{
			if (required)
				throw invalid(prefix + key + " is missing");
			return fallback;
		}
		if (!it->is_number())
			throw invalid(prefix + key + " must be a number");
		const double n = it->get<double>();
		if (!std::isfinite(n) || std::fabs(n) > 1e9)
			throw invalid(prefix + key + " is out of range");
		return n;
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
