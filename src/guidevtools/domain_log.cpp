// The Log domain: what the system logs, as the Console's log entries.
//
// Every gui::log message reaches the connections that enabled Log as
// Log.entryAdded: the host's (System::logEvent), a script's log:msg,
// log:warn and the like, and a script's error, which an event handler's run
// logs as two errors, the handler's name and Luau's message
// (WindowBase::executeScript). The error reaches the Console as these
// entries alone, never also as Runtime.consoleAPICalled: the frontend shows
// both kinds, and each line would show twice. A script's print is
// no log message (Automation's print listeners hear it): it reaches the
// Console once, as Runtime.consoleAPICalled (domain_runtime.cpp).
//
// The Console shows "info" and up by default and hides "verbose", so the
// system's own messages go as "info", like a script's log:msg. The last
// entries since the DevTools was made are kept (Core::kConsoleLines): a
// connection that enables Log hears them first, as Chrome replays its
// console, so a frontend that came later sees what was logged before it.

#include "core.h"
#include "domain_common.h"
#include "json_text.h"
#include "session.h"

#include "guilib/src/system.h"

namespace gui::devtools
{

namespace
{
	// Log.entryAdded's level for a log level.
	const char* entryLevel(log::level level)
	{
		switch (level)
		{
		case log::warning:
			return "warning";
		case log::error:
		case log::critical:
			return "error";
		case log::system:
		case log::message:
		case log::log_levels_num:
			break;
		}
		return "info";
	}

	// Log.enable: the entries kept, then {}. Again, while enabled: {}.
	json enable(Command& cmd)
	{
		if (cmd.session.domains.count("Log") == 0)
		{
			cmd.enableDomain();
			cmd.core.replayConsole(cmd.session, "Log");
		}
		return json::object();
	}

	// Log.clear: the frontend's Clear button. The entries kept go.
	json clear(Command& cmd)
	{
		cmd.core.clearConsole("Log");
		return json::object();
	}
}

void Core::logged(log::level level, const std::string& message)
{
	const json entry = {
		{ "source", "other" },
		{ "level", entryLevel(level) },
		{ "text", jsonSafe(message) },
		{ "timestamp", nowMs() },
	};
	emitConsole("Log", "Log.entryAdded", json{ { "entry", entry } });
}

void addLogMethods(Methods& m)
{
	// Log.disable is the stub every domain has
	m["Log.enable"] = &enable;
	m["Log.clear"] = &clear;
}

}
