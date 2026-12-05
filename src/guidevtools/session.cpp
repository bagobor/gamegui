#include "session.h"

#include "core.h"

#include "guilib/src/selector.h"
#include "guilib/src/system.h"

#include <climits>
#include <exception>
#include <initializer_list>
#include <utility>

namespace gui::devtools
{

std::string toText(const json& value)
{
	return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

json errorReply(const json& id, int code, const std::string& message)
{
	json reply = { { "error", { { "code", code }, { "message", message } } } };
	if (!id.is_null())
		reply["id"] = id;
	return reply;
}

namespace
{
	ProtocolError invalid(const char* key, const std::string& what)
	{
		return ProtocolError{ kInvalidParams, std::string(key) + " " + what };
	}

	long long checkedInteger(const char* key, const json& value, long long min, long long max)
	{
		long long n = 0;
		bool inRange = false;
		if (value.is_number_unsigned())
		{
			// above LLONG_MAX it would wrap to a negative long long
			const uint64_t u = value.get<uint64_t>();
			inRange = max >= 0 && u <= static_cast<uint64_t>(max);
			if (inRange)
			{
				n = static_cast<long long>(u);
				inRange = n >= min;
			}
		}
		else if (value.is_number_integer())
		{
			n = value.get<long long>();
			inRange = n >= min && n <= max;
		}
		else
			throw invalid(key, "must be an integer");
		if (!inRange)
			throw invalid(key, "must be from " + std::to_string(min) + " to " + std::to_string(max));
		return n;
	}

	// Methods with nothing to do and nothing to say: {}.
	json answerEmpty(Command&)
	{
		return json::object();
	}

	// <Domain>.enable and .disable: the domain's events reach the
	// connection from now on, or no more.
	json enableDomain(Command& cmd)
	{
		cmd.enableDomain();
		return json::object();
	}

	json disableDomain(Command& cmd)
	{
		cmd.disableDomain();
		return json::object();
	}

	// GameGUI.setTimePolicy {mode: "real" | "lockstep", step = 1/60 s}
	json setTimePolicy(Command& cmd)
	{
		const std::string mode = cmd.string("mode");
		if (mode == "real")
			cmd.core.setRealTime();
		else if (mode == "lockstep")
			cmd.core.setLockstep(cmd.session, static_cast<float>(cmd.number("step", 1.0 / 60.0, 0.0001, 60.0)));
		else
			throw invalid("mode", "must be \"real\" or \"lockstep\"");
		return json::object();
	}

	// GameGUI.step {frames}: {} once the frames ran (Core::pump holds it)
	json step(Command& cmd)
	{
		const unsigned frames = static_cast<unsigned>(cmd.integer("frames", 0, UINT_MAX));
		// a detached automation would take the steps and never run them
		if (!cmd.core.attached())
			throw ProtocolError{ kServerError, "the automation is detached from its system: no steps run" };
		cmd.core.automation().step(frames);
		return json::object();
	}

	// GameGUI.waitFor {selector, state = "attached", timeoutFrames = 600}:
	// {} once the selector's first match is in that state; when the frames
	// run out, -32000 "timed out after N frames: <what the wait saw last>".
	json waitFor(Command& cmd)
	{
		static const std::pair<const char*, WaitCondition::Kind> kStates[] = {
			{ "attached", WaitCondition::Attached },
			{ "detached", WaitCondition::Detached },
			{ "visible", WaitCondition::Visible },
			{ "hidden", WaitCondition::Hidden },
			{ "enabled", WaitCondition::Enabled },
			{ "disabled", WaitCondition::Disabled },
			{ "focused", WaitCondition::Focused },
		};
		WaitCondition cond;
		cond.selector = cmd.string("selector");
		const std::string state = cmd.string("state", "attached");
		bool known = false;
		for (const auto& s : kStates)
		{
			if (state == s.first)
			{
				cond.kind = s.second;
				known = true;
			}
		}
		if (!known)
			throw invalid("state", "must be attached, detached, visible, hidden, enabled, disabled or focused");
		Selector parsed;
		std::string why;
		if (!parseSelector(cond.selector, parsed, why))
			throw ProtocolError{ kInvalidParams, cond.selector + ": " + why };
		const unsigned frames = static_cast<unsigned>(cmd.integer("timeoutFrames", 600, 1, UINT_MAX));

		Core* core = &cmd.core;
		const Later later = cmd.defer();
		const int started = cmd.core.wait(cmd.session, cond, frames, [core, later, frames](bool ok, const std::string& detail) {
			if (ok)
				core->answer(later, json::object());
			else
				core->answerError(later, kServerError, "timed out after " + std::to_string(frames) + " frames: " + detail);
		}, why);
		if (!started)
			core->answerError(later, kServerError, why);
		return json();
	}

	Methods makeMethods()
	{
		Methods m;

		// Each domain's methods: m[name] = handler. They may come before
		// or after the stubs below, which go in only where no handler is.
		addDomMethods(m);
		addCssMethods(m);
		addOverlayMethods(m);
		addPageMethods(m);
		addRuntimeMethods(m);
		addLogMethods(m);
		addInputMethods(m);
		m["GameGUI.setTimePolicy"] = &setTimePolicy;
		m["GameGUI.step"] = &step;
		m["GameGUI.waitFor"] = &waitFor;

		// What Chrome's frontend calls on connect (and the chrome://inspect
		// window, Page.startScreencast), whose results have no required
		// field. Those whose results have one (Debugger.enable,
		// Runtime.getIsolateId, Page.addScriptToEvaluateOnNewDocument and
		// others) are not here: -32601 is an answer the frontend takes, {}
		// is not. The DOM's, the CSS', the Page's and the Runtime's
		// (DOM.pushNodesByBackendIdsToFrontend, CSS.takeComputedStyleUpdates,
		// Page.getResourceTree, Runtime.globalLexicalScopeNames) have their
		// domain's handlers.
		static const char* const kEmpty[] = {
			"Network.configureDurableMessages", "Network.setAttachDebugStack",
			"Network.setBlockedURLs", "Network.overrideNetworkState",
			"Debugger.setPauseOnExceptions", "Debugger.setAsyncCallStackDepth", "Debugger.setBlackboxPatterns",
			"DOMDebugger.setBreakOnCSPViolation",
			"Log.startViolationsReport",
			"Overlay.setShowViewportSizeOnResize", "Overlay.setShowGridOverlays", "Overlay.setShowFlexOverlays",
			"Overlay.setShowScrollSnapOverlays", "Overlay.setShowContainerQueryOverlays",
			"Overlay.setShowIsolatedElements",
			"Emulation.setEmulatedMedia", "Emulation.setEmulatedVisionDeficiency",
			"Emulation.setFocusEmulationEnabled",
			"Autofill.setAddresses",
			"Target.setAutoAttach", "Target.setDiscoverTargets", "Target.setRemoteLocations",
			"Runtime.addBinding", "Runtime.runIfWaitingForDebugger",
			"CSS.trackComputedStyleUpdates",
			"Page.setAdBlockingEnabled", "Page.startScreencast",
		};
		for (const char* name : kEmpty)
			m.emplace(name, &answerEmpty);

		// the domains whose enable the frontend calls (Debugger's has a
		// required result field), with their disable
		static const char* const kDomains[] = {
			"Accessibility", "Animation", "Audits", "Autofill", "CSS", "DOM", "Inspector", "Log",
			"Network", "Overlay", "Page", "Profiler", "Runtime", "ServiceWorker",
		};
		for (const char* domain : kDomains)
		{
			m.emplace(std::string(domain) + ".enable", &enableDomain);
			m.emplace(std::string(domain) + ".disable", &disableDomain);
		}
		return m;
	}
}

const Methods& methods()
{
	static const Methods table = makeMethods();
	return table;
}

json execute(Core& core, Session& session, const std::string& text)
{
	const json message = json::parse(text, nullptr, false);
	if (message.is_discarded())
		return errorReply(json(), kParseError, "Message must be a valid JSON");
	if (!message.is_object())
		return errorReply(json(), kInvalidRequest, "Message must be an object");
	const auto id = message.find("id");
	if (id == message.end() || !id->is_number_integer())
		return errorReply(json(), kInvalidRequest, "Message must have integer 'id' property");
	const auto name = message.find("method");
	if (name == message.end() || !name->is_string())
		return errorReply(*id, kInvalidRequest, "Message must have string 'method' property");
	const auto params = message.find("params");
	const bool noParams = params == message.end() || params->is_null();
	if (!noParams && !params->is_object())
		return errorReply(*id, kInvalidParams, "'params' must be an object");

	const std::string& method = name->get_ref<const std::string&>();
	const Methods& table = methods();
	const auto handler = table.find(method);
	if (handler == table.end())
		return errorReply(*id, kMethodNotFound, "'" + method + "' wasn't found");

	const json none = json::object();
	Command cmd(core, session, method, *id, noParams ? none : *params);
	// The error a handler threw. One that deferred its reply answers
	// through its Later, which drops the error when the reply went already:
	// a command gets one reply, whatever its handler did before it threw.
	const auto failure = [&cmd, &id](int code, const std::string& why) {
		if (!cmd.deferred())
			return errorReply(*id, code, why);
		cmd.core.answerError(cmd.later(), code, why);
		return json();
	};
	try
	{
		json result = handler->second(cmd);
		if (cmd.deferred())
			return json();
		if (result.is_null())
			result = json::object();
		return json{ { "id", *id }, { "result", std::move(result) } };
	}
	catch (const ProtocolError& e)
	{
		return failure(e.code, e.message);
	}
	catch (const json::exception& e)
	{
		// the params helpers throw ProtocolError: this is the handler's bug
		return failure(kInternalError, e.what());
	}
	catch (const std::exception& e)
	{
		return failure(kInternalError, e.what());
	}
}

Command::Command(Core& c, Session& s, std::string name, json id, const json& p)
	: core(c)
	, session(s)
	, method(std::move(name))
	, params(p)
	, m_id(std::move(id))
{
}

std::string Command::domain() const
{
	return method.substr(0, method.find('.'));
}

void Command::enableDomain()
{
	session.domains.insert(domain());
}

void Command::disableDomain()
{
	session.domains.erase(domain());
}

const json* Command::find(const char* key) const
{
	const auto it = params.find(key);
	if (it == params.end() || it->is_null())
		return nullptr;
	return &*it;
}

bool Command::has(const char* key) const
{
	return find(key) != nullptr;
}

std::string Command::string(const char* key) const
{
	const json* value = find(key);
	if (!value)
		throw invalid(key, "is missing");
	if (!value->is_string())
		throw invalid(key, "must be a string");
	return value->get<std::string>();
}

std::string Command::string(const char* key, const std::string& fallback) const
{
	return has(key) ? string(key) : fallback;
}

long long Command::integer(const char* key, long long min, long long max) const
{
	const json* value = find(key);
	if (!value)
		throw invalid(key, "is missing");
	return checkedInteger(key, *value, min, max);
}

long long Command::integer(const char* key, long long fallback, long long min, long long max) const
{
	const json* value = find(key);
	return value ? checkedInteger(key, *value, min, max) : fallback;
}

bool Command::boolean(const char* key, bool fallback) const
{
	const json* value = find(key);
	if (!value)
		return fallback;
	if (!value->is_boolean())
		throw invalid(key, "must be a boolean");
	return value->get<bool>();
}

const json& Command::object(const char* key) const
{
	static const json none = json::object();
	const json* value = find(key);
	if (!value)
		return none;
	if (!value->is_object())
		throw invalid(key, "must be an object");
	return *value;
}

const json& Command::array(const char* key) const
{
	static const json none = json::array();
	const json* value = find(key);
	if (!value)
		return none;
	if (!value->is_array())
		throw invalid(key, "must be an array");
	return *value;
}

double Command::number(const char* key, double fallback, double min, double max) const
{
	const json* value = find(key);
	if (!value)
		return fallback;
	if (!value->is_number())
		throw invalid(key, "must be a number");
	const double n = value->get<double>();
	if (!(n >= min && n <= max))
		throw invalid(key, "must be from " + json(min).dump() + " to " + json(max).dump());
	return n;
}

WindowBase& Command::window(const char* key) const
{
	const long long id = integer(key, INT_MIN, INT_MAX);
	if (id == Automation::kDocumentId)
		throw ProtocolError{ kServerError, "node " + std::to_string(id) + " is the document, not a window" };
	if (WindowBase* wnd = core.automation().window(static_cast<int>(id)))
		return *wnd;
	if (id > Automation::kDocumentId && id <= core.highestNodeId())
		throw ProtocolError{ kServerError, "node " + std::to_string(id) + " no longer exists" };
	throw ProtocolError{ kServerError, "no node with id " + std::to_string(id) };
}

WindowBase& Command::node() const
{
	if (has("nodeId"))
		return window("nodeId");
	if (has("backendNodeId"))
		return window("backendNodeId");
	throw ProtocolError{ kServerError, "Either nodeId or backendNodeId must be specified" };
}

WindowBase& Command::nodeOrDocument() const
{
	for (const char* key : { "nodeId", "backendNodeId" })
	{
		if (!has(key))
			continue;
		if (integer(key, INT_MIN, INT_MAX) == Automation::kDocumentId)
			return core.system().getRootWindow();
		return window(key);
	}
	return node();
}

int Command::nodeId(WindowBase& wnd)
{
	return core.nodeId(wnd);
}

Later Command::defer()
{
	if (!m_later.answered)
	{
		m_later.conn = session.conn;
		m_later.id = m_id;
		m_later.answered = std::make_shared<bool>(false);
	}
	return m_later;
}

}
