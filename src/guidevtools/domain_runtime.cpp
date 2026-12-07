// The Runtime domain: the Console's prompt, on the script system.
//
// One execution context, Luau's, in the page's frame. Runtime.evaluate runs
// what is typed through ScriptSystem::Evaluate (an expression, else a chunk,
// with a layout script's rights) and replies a RemoteObject made of the
// value's type and text: no object ids, so nothing is held for the client,
// and returnByValue, generatePreview and objectGroup change nothing. A
// script's print reaches the connections that enabled Runtime as
// consoleAPICalled "log" (Core::printed); errors and warnings reach the
// Console through the Log domain (domain_log.cpp).

#include "core.h"
#include "domain_common.h"
#include "json_text.h"
#include "session.h"

#include "guilib/src/scripthost.h"
#include "guilib/src/system.h"

namespace gui::devtools
{

namespace
{
	// The one execution context's id.
	const int kContextId = 1;

	// exceptionDetails for text, with the connection's next id.
	json exceptionDetails(Session& session, const std::string& text)
	{
		return {
			{ "exceptionId", session.nextException++ },
			{ "text", text },
			{ "lineNumber", 0 },
			{ "columnNumber", 0 },
		};
	}

	// A number's RemoteObject from Luau's text of it: its value, or for
	// what JSON has no number for (NaN, the infinities, -0) its
	// unserializableValue.
	json numberObject(const std::string& text)
	{
		const char* special = nullptr;
		if (text == "nan" || text == "-nan")
			special = "NaN";
		else if (text == "inf")
			special = "Infinity";
		else if (text == "-inf")
			special = "-Infinity";
		else if (text == "-0")
			special = "-0";
		if (special)
			return { { "type", "number" }, { "unserializableValue", special }, { "description", special } };
		// JSON's own parse, which no locale changes: "2" stays an integer
		const json value = json::parse(text, nullptr, false);
		if (value.is_number())
			return { { "type", "number" }, { "value", value }, { "description", text } };
		return { { "type", "number" }, { "description", jsonSafe(text) } };
	}

	// The RemoteObject of a value Evaluate gave back.
	json remoteObject(const EvalResult& value)
	{
		const std::string& type = value.type;
		if (type == "nil")
			return { { "type", "undefined" } };
		if (type == "number")
			return numberObject(value.text);
		if (type == "string")
			return { { "type", "string" }, { "value", jsonSafe(value.text) } };
		if (type == "boolean")
			return { { "type", "boolean" }, { "value", value.text == "true" } };
		if (type == "function")
			return { { "type", "function" }, { "description", jsonSafe(value.text) } };
		// tables, windows ("<Type> <path>") and other userdata, threads,
		// vectors and buffers
		return { { "type", "object" }, { "description", jsonSafe(value.text) } };
	}

	// Runtime.enable: the context, the lines printed before (kept, the
	// first time this connection enables Runtime), then {}.
	json enable(Command& cmd)
	{
		const bool first = cmd.session.domains.count("Runtime") == 0;
		cmd.enableDomain();
		const json context = {
			{ "id", kContextId },
			{ "origin", cmd.core.pageUrl() },
			{ "name", "Luau" },
			{ "uniqueId", "gamegui-luau" },
			{ "auxData", { { "isDefault", true }, { "type", "default" }, { "frameId", kFrameId } } },
		};
		cmd.core.event(cmd.session, "Runtime.executionContextCreated", json{ { "context", context } });
		if (first)
			cmd.core.replayConsole(cmd.session, "Runtime");
		return json::object();
	}

	// Runtime.discardConsoleEntries: the Console's clear button. The
	// lines kept go.
	json discardConsoleEntries(Command& cmd)
	{
		cmd.core.clearConsole("Runtime");
		return json::object();
	}

	// Runtime.evaluate {expression, throwOnSideEffect}
	json evaluate(Command& cmd)
	{
		const std::string expression = cmd.string("expression");
		// The Console evaluates what is typed, as it is typed, to preview
		// its value, and asks for nothing with side effects. gamegui cannot
		// tell what Luau changes before it runs, so it runs none of it and
		// replies what Chrome replies for a side effect.
		if (cmd.boolean("throwOnSideEffect", false))
		{
			return {
				{ "result", { { "type", "undefined" } } },
				{ "exceptionDetails", exceptionDetails(cmd.session, "EvalError: Possible side-effect in debug-evaluate") },
			};
		}
		// within Evaluate's default limit, whatever timeout the client asks
		const EvalResult value = cmd.core.system().getScriptSystem().Evaluate(expression, "console");
		if (!value.ok)
		{
			const std::string error = jsonSafe(value.error);
			return {
				{ "result", { { "type", "object" }, { "subtype", "error" }, { "description", error } } },
				{ "exceptionDetails", exceptionDetails(cmd.session, error) },
			};
		}
		return { { "result", remoteObject(value) } };
	}

	// What the Console sends as one types (compileScript, to check the
	// text), and its Clear button and object groups: nothing to do.
	json nothing(Command&)
	{
		return json::object();
	}

	// Runtime.globalLexicalScopeNames: Luau has no lexical globals (its
	// locals end with the chunk).
	json globalLexicalScopeNames(Command&)
	{
		return { { "names", json::array() } };
	}
}

void Core::printed(const std::string& text)
{
	const json params = {
		{ "type", "log" },
		{ "args", json::array({ { { "type", "string" }, { "value", jsonSafe(text) } } }) },
		{ "executionContextId", kContextId },
		{ "timestamp", nowMs() },
	};
	emitConsole("Runtime", "Runtime.consoleAPICalled", params);
}

void addRuntimeMethods(Methods& m)
{
	// Runtime.disable is the stub every domain has
	m["Runtime.enable"] = &enable;
	m["Runtime.evaluate"] = &evaluate;
	m["Runtime.compileScript"] = &nothing;
	m["Runtime.releaseObjectGroup"] = &nothing;
	m["Runtime.discardConsoleEntries"] = &discardConsoleEntries;
	m["Runtime.globalLexicalScopeNames"] = &globalLexicalScopeNames;
}

}
