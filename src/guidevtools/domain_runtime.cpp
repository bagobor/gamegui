// The Runtime domain: the Console's prompt, on the script system.
//
// One execution context, Luau's, in the page's frame. Runtime.evaluate runs
// what is typed through ScriptSystem::Evaluate (an expression, else a chunk,
// with a layout script's rights) and replies with a RemoteObject. An
// objectGroup lets the Console expand returned tables and windows. A
// script's print reaches the connections that enabled Runtime as
// consoleAPICalled "log" (Core::printed); errors and warnings reach the
// Console through the Log domain (domain_log.cpp).

#include "core.h"
#include "domain_common.h"
#include "json_text.h"
#include "session.h"

#include "guilib/src/scripthost.h"
#include "guilib/src/properties.h"
#include "guilib/src/system.h"
#include "guilib/src/window.h"

#include <charconv>
#include <vector>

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

	// The type the preview names for a value's type.
	const char* previewType(const std::string& type)
	{
		if (type == "nil")
			return "undefined";
		if (type == "number" || type == "string" || type == "boolean" || type == "function")
			return type.c_str();
		return "object";
	}

	// The RemoteObject of a window: its node, as the Elements panel has it.
	json windowObject(Core& core, WindowBase& wnd)
	{
		return {
			{ "type", "object" },
			{ "className", jsonSafe(wnd.getType()) },
			{ "description", jsonSafe(std::string(wnd.getType()) + " " + wnd.getPath()) },
			{ "objectId", "node:" + std::to_string(core.nodeId(wnd)) },
		};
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

	// The refs the session holds died with the scripts' last reset: they
	// are forgotten, not released.
	void syncObjects(Command& cmd)
	{
		const unsigned generation = cmd.core.system().getScriptSystem().generation();
		if (cmd.session.objectGeneration != generation)
		{
			cmd.session.objects.clear();
			cmd.session.objectGeneration = generation;
		}
	}

	std::string luaObjectPrefix(unsigned generation)
	{
		return "lua:" + std::to_string(generation) + ":";
	}

	// A session object ID from this script generation, or 0.
	uint64_t luaObjectId(const Command& cmd, const std::string& id)
	{
		const std::string prefix = luaObjectPrefix(cmd.session.objectGeneration);
		if (id.compare(0, prefix.size(), prefix) != 0)
			return 0;
		uint64_t number = 0;
		const char* end = id.data() + id.size();
		const auto parsed = std::from_chars(id.data() + prefix.size(), end, number);
		return parsed.ec == std::errc{} && parsed.ptr == end ? number : 0;
	}

	// Holds value's ref for session in group: its objectId. A window is
	// its node and holds nothing; past kMaxObjects the value goes.
	std::string holdObject(Command& cmd, EvalResult& value, const std::string& group)
	{
		ScriptSystem& scripts = cmd.core.system().getScriptSystem();
		if (!value.ref)
			return std::string();
		// refs from before a reset count nothing against the cap
		syncObjects(cmd);
		if (!value.windowPath.empty() || cmd.session.objects.size() >= Session::kMaxObjects || cmd.session.nextObjectId == 0)
		{
			scripts.releaseValue(value.ref);
			value.ref = 0;
			return std::string();
		}
		const uint64_t number = cmd.session.nextObjectId++;
		cmd.session.objects.emplace(number, Session::HeldObject{ value.ref, group });
		return luaObjectPrefix(cmd.session.objectGeneration) + std::to_string(number);
	}

	// value's RemoteObject, with an objectId (and for a table a preview)
	// when it is held or is a window.
	json objectFor(Command& cmd, EvalResult& value, const std::string& group)
	{
		if (const std::shared_ptr<WindowBase> wnd = value.window.lock())
		{
			cmd.core.system().getScriptSystem().releaseValue(value.ref);
			return windowObject(cmd.core, *wnd);
		}
		json object = remoteObject(value);
		const std::string id = holdObject(cmd, value, group);
		if (id.empty())
			return object;
		object["objectId"] = id;
		object["className"] = value.type == "table" ? "table" : jsonSafe(value.type);
		if (value.type == "table")
		{
			std::vector<ValueField> fields;
			bool overflow = false;
			cmd.core.system().getScriptSystem().fields(value.ref, fields, false, 5, &overflow);
			json props = json::array();
			for (const ValueField& field : fields)
			{
				const EvalResult& v = field.value;
				props.push_back({ { "name", jsonSafe(field.name) }, { "type", v.ok ? previewType(v.type) : "object" },
					{ "value", jsonSafe(v.ok ? v.text : v.error) } });
			}
			object["preview"] = { { "type", "object" }, { "description", object["description"] }, { "overflow", overflow },
				{ "properties", std::move(props) } };
		}
		return object;
	}

	// The window objectId names, or the error the Console shows.
	WindowBase& objectWindow(Command& cmd, const std::string& id)
	{
		int node = 0;
		const char* end = id.data() + id.size();
		const auto parsed = std::from_chars(id.data(), end, node);
		if (parsed.ec != std::errc{} || parsed.ptr != end || node <= 0)
			throw ProtocolError{ kServerError, "the object is gone" };
		WindowBase* wnd = cmd.core.automation().window(node);
		if (!wnd)
			throw ProtocolError{ kServerError, "the object is gone" };
		return *wnd;
	}

	json descriptor(const std::string& name, json value)
	{
		return { { "name", jsonSafe(name) }, { "value", std::move(value) }, { "enumerable", true }, { "configurable", true },
			{ "writable", true }, { "isOwn", true } };
	}

	// Runtime.getProperties {objectId, accessorPropertiesOnly}: a table's
	// fields, a window's properties and children, or a window's children.
	json getProperties(Command& cmd)
	{
		const std::string id = cmd.string("objectId");
		json list = json::array();
		if (cmd.boolean("accessorPropertiesOnly", false))
			return { { "result", list } };
		if (id.compare(0, 4, "lua:") == 0)
		{
			syncObjects(cmd);
			const ScriptSystem::FieldBudget budget(cmd.core.system().getScriptSystem(), 1.0);
			const auto held = cmd.session.objects.find(luaObjectId(cmd, id));
			std::vector<ValueField> fields;
			if (held == cmd.session.objects.end() || !cmd.core.system().getScriptSystem().fields(held->second.ref, fields, true))
				throw ProtocolError{ kServerError, "the object is gone" };
			const std::string group = held->second.group;
			for (ValueField& f : fields)
				list.push_back(descriptor(f.name, f.value.ok ? objectFor(cmd, f.value, group) : json{ { "type", "object" }, { "subtype", "error" }, { "description", jsonSafe(f.value.error) } }));
		}
		else if (id.compare(0, 5, "node:") == 0)
		{
			WindowBase& wnd = objectWindow(cmd, id.substr(5));
			const props::object_ref obj = windowProperties(wnd);
			for (const props::property* p : propertiesOf(obj))
				list.push_back(descriptor(p->name, { { "type", "string" }, { "value", jsonSafe(propertyText(*p, obj)) } }));
			if (!wnd.getChildren().empty())
			{
				const std::string count = std::to_string(wnd.getChildren().size());
				list.push_back(descriptor("children", { { "type", "object" }, { "subtype", "array" }, { "className", "Array" }, { "description", "Array(" + count + ")" }, { "objectId", "children:" + id.substr(5) } }));
			}
		}
		else if (id.compare(0, 9, "children:") == 0)
		{
			WindowBase& wnd = objectWindow(cmd, id.substr(9));
			int i = 0;
			for (const window_ptr& child : wnd.getChildren())
				list.push_back(descriptor(std::to_string(i++), windowObject(cmd.core, *child)));
		}
		else
			throw ProtocolError{ kServerError, "the object is gone" };
		return { { "result", std::move(list) } };
	}

	// Runtime.releaseObject {objectId}
	json releaseObject(Command& cmd)
	{
		const std::string id = cmd.string("objectId");
		if (id.compare(0, 4, "lua:") == 0)
		{
			syncObjects(cmd);
			const auto held = cmd.session.objects.find(luaObjectId(cmd, id));
			if (held != cmd.session.objects.end())
			{
				cmd.core.system().getScriptSystem().releaseValue(held->second.ref);
				cmd.session.objects.erase(held);
			}
		}
		return json::object();
	}

	// Runtime.releaseObjectGroup {objectGroup}
	json releaseObjectGroup(Command& cmd)
	{
		const std::string group = cmd.string("objectGroup", std::string());
		ScriptSystem& scripts = cmd.core.system().getScriptSystem();
		syncObjects(cmd);
		for (auto it = cmd.session.objects.begin(); it != cmd.session.objects.end();)
		{
			if (it->second.group == group)
			{
				scripts.releaseValue(it->second.ref);
				it = cmd.session.objects.erase(it);
			}
			else
				++it;
		}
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
		// with an object group (the Console's "console"), a table or
		// window comes back as an object to expand
		const std::string group = cmd.has("objectGroup") ? cmd.string("objectGroup") : std::string();
		const bool keep = !group.empty() && !cmd.boolean("returnByValue", false);
		ScriptSystem& scripts = cmd.core.system().getScriptSystem();
		EvalResult value = scripts.Evaluate(expression, "console", 5.0, keep);
		if (!value.ok)
		{
			const std::string error = jsonSafe(value.error);
			return {
				{ "result", { { "type", "object" }, { "subtype", "error" }, { "description", error } } },
				{ "exceptionDetails", exceptionDetails(cmd.session, error) },
			};
		}
		const ScriptSystem::FieldBudget budget(scripts, 1.0);
		return { { "result", keep ? objectFor(cmd, value, group) : remoteObject(value) } };
	}

	// The Console asks for compileScript as the user types.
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

void objectsClosed(Core& core, Session& session)
{
	ScriptSystem& scripts = core.system().getScriptSystem();
	// refs from before the scripts' last reset died with them
	if (session.objectGeneration == scripts.generation())
		for (const auto& held : session.objects)
			scripts.releaseValue(held.second.ref);
	session.objects.clear();
}

void addRuntimeMethods(Methods& m)
{
	m["Runtime.getProperties"] = &getProperties;
	m["Runtime.releaseObject"] = &releaseObject;
	// Runtime.disable is the stub every domain has
	m["Runtime.enable"] = &enable;
	m["Runtime.evaluate"] = &evaluate;
	m["Runtime.compileScript"] = &nothing;
	m["Runtime.releaseObjectGroup"] = &releaseObjectGroup;
	m["Runtime.discardConsoleEntries"] = &discardConsoleEntries;
	m["Runtime.globalLexicalScopeNames"] = &globalLexicalScopeNames;
}

}
