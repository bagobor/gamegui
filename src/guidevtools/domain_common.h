#pragma once
// Private to guidevtools: what the domains' handlers share.

#include "session.h"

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
}
