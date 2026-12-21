// The DevTools protocol, mostly through the in-process loopback: the
// JSON-RPC envelope and its errors, the methods Chrome's frontend calls on
// connect, discovery (/json/list, /json/version) with and without a token,
// the listening line, which automation the DevTools drives, a connection's
// queue held while the steps it asked for run, events only to the
// connections that enabled their domain, time put back to real when the
// connection that froze it closes, a queue that cannot grow without bound,
// replies that stay valid JSON whatever bytes the GUI holds, and the node
// helper the domains use. Then the DOM, CSS and Overlay domains: the
// document and the events that keep the frontend's copy of it in step,
// selectors and search, boxes, outer HTML, attributes and styles set
// through the properties, highlight and inspect mode, UI DevTools' input,
// destroyed nodes and text that is not UTF-8. One test goes over real
// sockets, to see the server's connections reach the same sessions.
// Arguments: the bin/data directory, then the tests/data directory.

#include "guilib.h"
#include "guilib/src/automation.h"
#include "guilib/src/dragcontainer.h"
#include "guilib/src/label.h"
#include "guilib/src/properties.h"
#include "guilib/src/tooltip.h"
#include "guidevtools/devtools.h"
#include "guidevtools/core.h"
#include "guidevtools/image_scale.h"
#include "guidevtools/json_text.h"
#include "guidevtools/session.h"
#include "guidevtools/socket_shim.h"
#include "test_support.h"

#include <nlohmann/json.hpp>
#include <png.h>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace test_support;
using json = nlohmann::json;
namespace net = gui::devtools::net;

namespace
{
	std::string g_root;
	std::string g_testRoot;

	const char* kReplacement = "\xEF\xBF\xBD";	// U+FFFD in UTF-8

	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;
		gui::DevTools devtools;

		explicit Fixture(const gui::DevToolsOptions& options = gui::DevToolsOptions())
			// bin/data, with the layouts under automation/ read from tests/data
			: fs(std::make_shared<TestDataFilesystem>(g_root, g_testRoot, "automation/"))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
			, devtools(system, options)
		{
			log.quiet = true;
		}

		~Fixture()
		{
			if (!log.errors.empty())
				CHECK(false, "no errors logged");
		}

		bool load(const char* layout)
		{
			return CHECK(system.loadXml(layout) != nullptr, (std::string("loads ") + layout).c_str());
		}

		// one host frame: the GUI ticks, then DevTools runs what arrived
		void frame(float delta = 1.f / 60.f)
		{
			system.tick(delta);
			devtools.update();
		}

		// What conn was sent since the last take, each message parsed.
		std::vector<json> take(int conn)
		{
			std::vector<json> out;
			for (const std::string& text : devtools.takeLoopback(conn))
			{
				json parsed = json::parse(text, nullptr, false);
				if (!CHECK(!parsed.is_discarded(), "every message is valid JSON"))
					printf("  message: %s\n", text.c_str());
				out.push_back(parsed);
			}
			return out;
		}

		// Sends message from conn, runs update(), and returns what conn got.
		std::vector<json> send(int conn, const std::string& message)
		{
			devtools.sendLoopback(conn, message);
			devtools.update();
			return take(conn);
		}

		// Sends one command from conn and returns its reply; what came
		// before the reply (events) goes into events when given.
		int nextId = 1000;
		json call(int conn, const std::string& method, const json& params = json::object(), std::vector<json>* events = nullptr)
		{
			const int id = nextId++;
			json reply;
			for (const json& m : send(conn, json({ { "id", id }, { "method", method }, { "params", params } }).dump()))
			{
				if (m.is_object() && m.contains("id") && m["id"] == id)
					reply = m;
				else if (events && reply.is_null())
					events->push_back(m);
			}
			return reply;
		}

		// The automation's id of the window at path (System::find).
		int id(const char* path)
		{
			gui::WindowBase* wnd = system.find(path);
			CHECK(wnd != nullptr, (std::string("the tree has ") + path).c_str());
			return wnd ? devtools.automation().nodeId(*wnd) : 0;
		}
	};

	// What pointer names in j (as "/result/root/nodeId"), or null.
	json at(const json& j, const std::string& pointer)
	{
		try
		{
			return j.at(json::json_pointer(pointer));
		}
		catch (const json::exception&)
		{
			return json();
		}
	}

	// What pointer names in j when it is an object, else an empty object:
	// value() reads it safely.
	json objectAt(const json& j, const std::string& pointer)
	{
		const json found = at(j, pointer);
		return found.is_object() ? found : json::object();
	}

	// What pointer names in j when it is a string, else "".
	std::string textAt(const json& j, const std::string& pointer)
	{
		const json found = at(j, pointer);
		return found.is_string() ? found.get<std::string>() : std::string();
	}

	// What pointer names in j when it is an integer, else 0.
	int intAt(const json& j, const std::string& pointer)
	{
		const json found = at(j, pointer);
		return found.is_number_integer() ? found.get<int>() : 0;
	}

	// The reply's error message, or "" when it is no error.
	std::string errorText(const json& reply)
	{
		const json message = at(reply, "/error/message");
		return message.is_string() ? message.get<std::string>() : std::string();
	}

	// The events among messages with this method.
	std::vector<json> named(const std::vector<json>& messages, const std::string& method)
	{
		std::vector<json> out;
		for (const json& m : messages)
			if (m.is_object() && m.value("method", "") == method)
				out.push_back(m);
		return out;
	}

	// A window's corners as a quad: top left, top right, bottom right,
	// bottom left.
	json quadOf(const gui::Rect& r)
	{
		return json::array({ r.m_left, r.m_top, r.m_right, r.m_top, r.m_right, r.m_bottom, r.m_left, r.m_bottom });
	}

	// The frontend's copy of the tree, built from a getDocument reply and
	// kept up by the events, as Chrome's DOM model keeps it: each node with
	// its attributes and, when the frontend has them, its children.
	struct Mirror
	{
		struct Node
		{
			json attributes;
			bool hasChildren = false;
			std::vector<int> children;
			int count = 0;	// childNodeCount
		};
		std::map<int, Node> nodes;
		std::vector<std::string> errors;

		void add(const json& node)
		{
			if (!node.is_object())
			{
				errors.push_back("not a node: " + node.dump());
				return;
			}
			const int id = intAt(node, "/nodeId");
			Node& n = nodes[id];
			n.attributes = at(node, "/attributes");
			n.count = intAt(node, "/childNodeCount");
			n.hasChildren = node.contains("children");
			n.children.clear();
			for (const json& child : at(node, "/children"))
			{
				nodes[id].children.push_back(intAt(child, "/nodeId"));
				add(child);
			}
		}

		void forget(int id)
		{
			auto found = nodes.find(id);
			if (found == nodes.end())
				return;
			const std::vector<int> children = found->second.children;
			nodes.erase(found);
			for (int child : children)
				forget(child);
		}

		void apply(const std::vector<json>& messages)
		{
			for (const json& m : messages)
			{
				const std::string method = textAt(m, "/method");
				const json p = objectAt(m, "/params");
				if (method == "DOM.setChildNodes")
				{
					const int parent = intAt(p, "/parentId");
					if (!nodes.count(parent))
					{
						errors.push_back("setChildNodes for unknown node " + std::to_string(parent));
						continue;
					}
					for (int child : nodes[parent].children)
						forget(child);
					Node& n = nodes[parent];
					n.hasChildren = true;
					n.children.clear();
					for (const json& child : at(p, "/nodes"))
					{
						nodes[parent].children.push_back(intAt(child, "/nodeId"));
						add(child);
					}
					nodes[parent].count = static_cast<int>(nodes[parent].children.size());
				}
				else if (method == "DOM.childNodeInserted")
				{
					const int parent = intAt(p, "/parentNodeId");
					const int previous = intAt(p, "/previousNodeId");
					if (!nodes.count(parent) || !nodes[parent].hasChildren)
					{
						errors.push_back("childNodeInserted under " + std::to_string(parent) + ", whose children are unknown");
						continue;
					}
					std::vector<int>& children = nodes[parent].children;
					auto where = children.begin();
					if (previous)
					{
						where = std::find(children.begin(), children.end(), previous);
						if (where == children.end())
						{
							errors.push_back("childNodeInserted after unknown node " + std::to_string(previous));
							continue;
						}
						++where;
					}
					children.insert(where, intAt(p, "/node/nodeId"));
					nodes[parent].count = static_cast<int>(children.size());
					add(at(p, "/node"));
				}
				else if (method == "DOM.childNodeRemoved")
				{
					const int parent = intAt(p, "/parentNodeId");
					const int id = intAt(p, "/nodeId");
					std::vector<int>* children = nodes.count(parent) ? &nodes[parent].children : nullptr;
					auto found = children ? std::find(children->begin(), children->end(), id) : std::vector<int>::iterator();
					if (!children || found == children->end())
					{
						errors.push_back("childNodeRemoved of unknown node " + std::to_string(id));
						continue;
					}
					children->erase(found);
					nodes[parent].count = static_cast<int>(children->size());
					forget(id);
				}
				else if (method == "DOM.childNodeCountUpdated")
				{
					const int id = intAt(p, "/nodeId");
					if (!nodes.count(id) || nodes[id].hasChildren)
						errors.push_back("childNodeCountUpdated for node " + std::to_string(id) + ", unknown or with its children known");
					else
						nodes[id].count = intAt(p, "/childNodeCount");
				}
				else if (method == "DOM.attributeModified" || method == "DOM.attributeRemoved")
				{
					const int id = intAt(p, "/nodeId");
					if (!nodes.count(id))
					{
						errors.push_back(method + " for unknown node " + std::to_string(id));
						continue;
					}
					json& attrs = nodes[id].attributes;
					json updated = json::array();
					bool set = false;
					for (size_t i = 0; i + 1 < attrs.size(); i += 2)
					{
						if (attrs[i] == at(p, "/name"))
						{
							if (method == "DOM.attributeRemoved")
								continue;
							set = true;
							updated.push_back(attrs[i]);
							updated.push_back(at(p, "/value"));
							continue;
						}
						updated.push_back(attrs[i]);
						updated.push_back(attrs[i + 1]);
					}
					if (method == "DOM.attributeModified" && !set)
					{
						updated.push_back(at(p, "/name"));
						updated.push_back(at(p, "/value"));
					}
					attrs = updated;
				}
			}
		}

		// Whether the copy of wnd's subtree, as far as the frontend has it,
		// is the GUI's: the same children in the same order, the same
		// counts; what differs goes into errors.
		bool matches(gui::Automation& a, gui::WindowBase& wnd)
		{
			const int id = a.nodeId(wnd);
			auto found = nodes.find(id);
			if (found == nodes.end())
			{
				errors.push_back(wnd.getName() + " is not in the copy");
				return false;
			}
			const Node& n = found->second;
			bool ok = n.count == static_cast<int>(wnd.getChildren().size());
			if (!ok)
				errors.push_back(wnd.getName() + ": count " + std::to_string(n.count));
			if (!n.hasChildren)
				return ok;
			std::vector<int> real;
			for (const gui::window_ptr& child : wnd.getChildren())
				real.push_back(a.nodeId(*child));
			if (real != n.children)
			{
				errors.push_back(wnd.getName() + ": children differ");
				return false;
			}
			for (const gui::window_ptr& child : wnd.getChildren())
				ok = matches(a, *child) && ok;
			return ok;
		}

		void print() const
		{
			for (const std::string& e : errors)
				printf("  mirror: %s\n", e.c_str());
		}
	};

	// The reply with this id among messages, or null.
	json replyTo(const std::vector<json>& messages, int id)
	{
		for (const json& m : messages)
			if (m.is_object() && m.contains("id") && m["id"] == id)
				return m;
		return json();
	}

	bool isError(const json& reply, int code)
	{
		return reply.is_object() && reply.contains("error") && reply["error"].value("code", 0) == code;
	}

	bool isEmptyResult(const json& reply)
	{
		return reply.is_object() && reply.contains("result") && reply["result"] == json::object();
	}

	void dump(const std::vector<json>& messages)
	{
		for (const json& m : messages)
			printf("  got: %s\n", m.dump(-1, ' ', false, json::error_handler_t::replace).c_str());
	}

	// An unknown method gets -32601 with Chrome's wording.
	void test_unknown_method()
	{
		Fixture f;
		const int c = f.devtools.openLoopback();
		const std::vector<json> got = f.send(c, R"({"id":1,"method":"Foo.bar"})");
		const json expected = json::parse(R"({"id":1,"error":{"code":-32601,"message":"'Foo.bar' wasn't found"}})");
		if (!CHECK(got.size() == 1 && got[0] == expected, "unknown method: -32601, 'Foo.bar' wasn't found"))
			dump(got);
	}

	// Messages that are not commands get an error, and the connection goes on.
	void test_malformed_json()
	{
		Fixture f;
		const int c = f.devtools.openLoopback();

		std::vector<json> got = f.send(c, "{not json");
		if (!CHECK(got.size() == 1 && isError(got[0], -32700) && !got[0].contains("id"), "malformed: -32700, no id"))
			dump(got);
		got = f.send(c, R"({"id":2,"method":"Foo.bar"})");
		CHECK(isError(replyTo(got, 2), -32601), "malformed: the connection stays open");

		struct Case
		{
			const char* message;
			int code;
			int id;		// 0: the reply has no id
		};
		const Case cases[] = {
			{ "[1,2]", -32600, 0 },
			{ "\"text\"", -32600, 0 },
			{ R"({"method":"Foo.bar"})", -32600, 0 },
			{ R"({"id":"7","method":"Foo.bar"})", -32600, 0 },
			{ R"({"id":1.5,"method":"Foo.bar"})", -32600, 0 },
			{ R"({"id":3})", -32600, 3 },
			{ R"({"id":4,"method":7})", -32600, 4 },
			{ R"({"id":5,"method":"Log.enable","params":[1]})", -32602, 5 },
			{ R"({"id":6,"method":"GameGUI.setTimePolicy","params":{"mode":7}})", -32602, 6 },
			{ R"({"id":7,"method":"GameGUI.setTimePolicy","params":{"mode":"sideways"}})", -32602, 7 },
			{ R"({"id":8,"method":"GameGUI.setTimePolicy"})", -32602, 8 },
			{ R"({"id":9,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep","step":0}})", -32602, 9 },
			{ R"({"id":10,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep","step":"fast"}})", -32602, 10 },
			{ R"({"id":11,"method":"GameGUI.step","params":{"frames":-1}})", -32602, 11 },
			{ R"({"id":12,"method":"GameGUI.step","params":{"frames":1.5}})", -32602, 12 },
			{ R"({"id":13,"method":"GameGUI.step","params":{"frames":18446744073709551615}})", -32602, 13 },
			{ R"({"id":14,"method":"GameGUI.step"})", -32602, 14 },
			{ R"({"id":15,"method":"GameGUI.waitFor","params":{"selector":"#("}})", -32602, 15 },
			{ R"({"id":16,"method":"GameGUI.waitFor","params":{"selector":"#A","state":"melted"}})", -32602, 16 },
			{ R"({"id":17,"method":"GameGUI.waitFor","params":{"selector":"#A","timeoutFrames":0}})", -32602, 17 },
			{ R"({"id":18,"method":"GameGUI.waitFor","params":{}})", -32602, 18 },
		};
		for (const Case& k : cases)
		{
			got = f.send(c, k.message);
			const bool ok = got.size() == 1 && isError(got[0], k.code) &&
				(k.id ? got[0].value("id", 0) == k.id : !got[0].contains("id"));
			if (!CHECK(ok, (std::string("malformed: ") + k.message).c_str()))
				dump(got);
		}

		// deep nesting is no crash: the parser and the value it builds do not recurse
		std::string deep(100000, '[');
		deep += std::string(100000, ']');
		got = f.send(c, deep);
		CHECK(got.size() == 1 && isError(got[0], -32600), "malformed: 100000 nested arrays are not a message");

		// a large id comes back as it was sent
		got = f.send(c, R"({"id":9007199254740993,"method":"Foo.bar"})");
		CHECK(got.size() == 1 && got[0]["id"] == json::parse("9007199254740993"), "malformed: a large id comes back unchanged");

		got = f.send(c, R"({"id":20,"method":"Log.enable","params":null})");
		CHECK(isEmptyResult(replyTo(got, 20)), "malformed: and after all that, a command still runs");
	}

	// What Chrome's frontend sends on connect (the spike's list, and
	// Page.startScreencast from the chrome://inspect window): {} where
	// CDP's result has no required field, -32601 where it has one and
	// gamegui does not answer it (yet).
	void test_connect_methods()
	{
		Fixture f;
		const int c = f.devtools.openLoopback();
		const char* empty[] = {
			"Network.enable", "Network.configureDurableMessages", "Network.setAttachDebugStack",
			"Page.enable", "Profiler.enable",
			"Debugger.setPauseOnExceptions", "Debugger.setAsyncCallStackDepth",
			"Log.enable", "Log.startViolationsReport", "DOM.enable", "CSS.enable",
			"Overlay.enable", "Overlay.setShowViewportSizeOnResize",
			"Emulation.setEmulatedMedia", "Emulation.setEmulatedVisionDeficiency",
			"Accessibility.enable", "Animation.enable", "Autofill.enable", "Autofill.setAddresses",
			"Audits.enable", "ServiceWorker.enable", "Inspector.enable",
			"Target.setAutoAttach", "Target.setDiscoverTargets", "Target.setRemoteLocations",
			"Runtime.addBinding", "CSS.trackComputedStyleUpdates",
			"Network.setBlockedURLs", "Network.overrideNetworkState",
			"Debugger.setBlackboxPatterns", "DOMDebugger.setBreakOnCSPViolation",
			"Runtime.runIfWaitingForDebugger", "Page.setAdBlockingEnabled",
			"Emulation.setFocusEmulationEnabled", "Overlay.setShowGridOverlays",
			"Overlay.setShowFlexOverlays", "Overlay.setShowScrollSnapOverlays",
			"Overlay.setShowContainerQueryOverlays", "Overlay.setShowIsolatedElements",
			"Page.startScreencast",
			// what the Console sends as one types, and its Clear button
			"Runtime.compileScript", "Runtime.releaseObjectGroup", "Runtime.discardConsoleEntries", "Log.clear",
		};
		const char* missing[] = {
			// their results have required fields
			"Debugger.enable", "Runtime.getIsolateId",
			"Network.emulateNetworkConditionsByRule", "Page.addScriptToEvaluateOnNewDocument",
			"Page.getNavigationHistory",
		};
		int id = 1;
		for (const char* method : empty)
		{
			const std::vector<json> got = f.send(c, json({ { "id", id }, { "method", method }, { "params", json::object() } }).dump());
			if (!CHECK(got.size() == 1 && isEmptyResult(replyTo(got, id)), (std::string("connect: {} for ") + method).c_str()))
				dump(got);
			++id;
		}
		for (const char* method : missing)
		{
			const std::vector<json> got = f.send(c, json({ { "id", id }, { "method", method } }).dump());
			if (!CHECK(got.size() == 1 && isError(replyTo(got, id), -32601), (std::string("connect: -32601 for ") + method).c_str()))
				dump(got);
			++id;
		}

		// the DOM and CSS ones with required fields, as the frontend calls them
		CHECK(at(f.call(c, "DOM.pushNodesByBackendIdsToFrontend", { { "backendNodeIds", json::array() } }), "/result/nodeIds") == json::array(),
			"connect: DOM.pushNodesByBackendIdsToFrontend [] gives []");
		CHECK(at(f.call(c, "CSS.takeComputedStyleUpdates"), "/result/nodeIds") == json::array(), "connect: CSS.takeComputedStyleUpdates");
		CHECK(at(f.call(c, "DOM.getDocument"), "/result/root/nodeName") == "#document", "connect: DOM.getDocument with {}");
		const int rootId = f.devtools.automation().nodeId(f.system.getRootWindow());
		CHECK(at(f.call(c, "CSS.getComputedStyleForNode", { { "nodeId", rootId } }), "/result/computedStyle").is_array(),
			"connect: CSS.getComputedStyleForNode");

		// the Page and Runtime ones with required fields
		const json frame = {
			{ "id", "0" },
			{ "loaderId", "0" },
			{ "url", "gamegui://gamegui" },
			{ "domainAndRegistry", "" },
			{ "securityOrigin", "gamegui://gamegui" },
			{ "mimeType", "text/html" },
			{ "secureContextType", "Secure" },
			{ "crossOriginIsolatedContextType", "NotIsolated" },
			{ "gatedAPIFeatures", json::array() },
		};
		const json tree = f.call(c, "Page.getResourceTree");
		if (!CHECK(at(tree, "/result/frameTree/frame") == frame && at(tree, "/result/frameTree/resources") == json::array(),
				"connect: Page.getResourceTree, one frame at gamegui://<title> and no resources"))
			dump({ tree });
		CHECK(at(f.call(c, "Runtime.globalLexicalScopeNames"), "/result/names") == json::array(),
			"connect: Runtime.globalLexicalScopeNames: Luau has no lexical globals");
		std::vector<json> events;
		CHECK(isEmptyResult(f.call(c, "Runtime.enable", json::object(), &events)) && events.size() == 1,
			"connect: Runtime.enable, after its context");
	}

	// The body of a GET, parsed; an empty object for a 404 or a body that
	// does not parse, so that value() reads it safely.
	json getJson(Fixture& f, const std::string& path)
	{
		const json body = json::parse(f.devtools.httpGet(path), nullptr, false);
		return body.is_discarded() ? json::object() : body;
	}

	// /json/list (and /json) describe one target; /json/version names
	// gamegui; with a token every route carries it.
	void test_json_list_shape()
	{
		gui::DevToolsOptions options;
		options.port = 0;
		options.title = "Shapes";
		{
			Fixture f(options);
			std::string error;
			if (!CHECK(f.devtools.start(error), ("json list: starts: " + error).c_str()))
				return;
			const std::string port = std::to_string(f.devtools.port());
			const std::string frontend = std::string("devtools://devtools/bundled/devtools_app.html?ws=127.0.0.1:") + port + "/0";
			CHECK(f.devtools.port() > 0 && f.devtools.frontendUrl() == frontend, "json list: frontendUrl() is the prefix and the socket");
			CHECK(std::string(gui::DevTools::kFrontendUrlPrefix) == "devtools://devtools/bundled/devtools_app.html?ws=",
				"json list: the frontend URL prefix the spike chose");

			const json list = getJson(f, "/json/list");
			const json expected = {
				{ "id", "0" },
				{ "type", "page" },
				{ "title", "Shapes" },
				{ "url", "gamegui://Shapes" },
				{ "webSocketDebuggerUrl", "ws://127.0.0.1:" + port + "/0" },
				{ "devtoolsFrontendUrl", frontend },
			};
			if (!CHECK(list.is_array() && list.size() == 1 && list[0] == expected, "json list: one page target"))
				printf("  got: %s\n", list.dump().c_str());
			CHECK(getJson(f, "/json") == list, "json list: /json is the same list");

			const json version = getJson(f, "/json/version");
			CHECK(version.is_object() && version.size() == 2 && version.value("Protocol-Version", "") == "1.3" &&
					version.value("Browser", "").compare(0, 8, "gamegui/") == 0 && version.value("Browser", "").size() > 8,
				"json version: Browser gamegui/<version>, Protocol-Version 1.3");

			// nothing a GET could change: no new, close or activate
			const char* none[] = { "/json/new", "/json/new?about:blank", "/json/close/0", "/json/activate/0", "/", "/json/list/", "/0" };
			for (const char* path : none)
				CHECK(f.devtools.httpGet(path).empty(), (std::string("json list: no route ") + path).c_str());
		}

		// with a token: the routes, the socket and the frontend URL carry it
		options.token = "abc";
		{
			Fixture f(options);
			std::string error;
			if (!CHECK(f.devtools.start(error), ("json list, token: starts: " + error).c_str()))
				return;
			const std::string port = std::to_string(f.devtools.port());
			const std::string socket = "127.0.0.1:" + port + "/abc/0";
			CHECK(f.devtools.frontendUrl() == gui::DevTools::kFrontendUrlPrefix + socket, "json list, token: frontendUrl() carries it");
			const json list = getJson(f, "/abc/json/list");
			CHECK(list.is_array() && list.size() == 1 && list[0].value("webSocketDebuggerUrl", "") == "ws://" + socket &&
					list[0].value("devtoolsFrontendUrl", "") == f.devtools.frontendUrl(),
				"json list, token: /<token>/json/list, its URLs carry the token");
			CHECK(getJson(f, "/abc/json") == list, "json list, token: /<token>/json");
			CHECK(getJson(f, "/abc/json/version").value("Protocol-Version", "") == "1.3", "json list, token: /<token>/json/version");
			const char* none[] = { "/json/list", "/json", "/json/version", "/abcd/json/list", "/ab/json/list", "/abc/json/new" };
			for (const char* path : none)
				CHECK(f.devtools.httpGet(path).empty(), (std::string("json list, token: 404 for ") + path).c_str());
		}

		// a title that is not UTF-8 still makes valid JSON
		gui::DevToolsOptions odd;
		odd.title = "T\xff";
		Fixture f(odd);
		const std::string body = f.devtools.httpGet("/json/list");
		const json list = json::parse(body, nullptr, false);
		CHECK(!list.is_discarded() && list.size() == 1 && list[0].value("title", "") == std::string("T") + kReplacement &&
				list[0].value("url", "") == std::string("gamegui://T") + kReplacement,
			"json list: a byte that is not UTF-8 becomes U+FFFD");
	}

	void test_listening_line()
	{
		gui::DevToolsOptions options;
		options.port = 0;
		{
			Fixture f(options);
			std::string error;
			if (!CHECK(f.devtools.start(error), ("listening: starts: " + error).c_str()))
				return;
			const std::string expected = "DevTools listening on ws://127.0.0.1:" + std::to_string(f.devtools.port()) + "/0";
			if (!CHECK(f.devtools.port() > 0 && f.devtools.listeningLine() == expected, "listening: the line, as Chrome prints it"))
				printf("  got: %s\n", f.devtools.listeningLine().c_str());
			std::string again;
			CHECK(!f.devtools.start(again) && !again.empty(), "listening: a second start fails, and says why");
		}
		options.token = "s3cret";
		Fixture f(options);
		std::string error;
		if (!CHECK(f.devtools.start(error), ("listening, token: starts: " + error).c_str()))
			return;
		const std::string expected = "DevTools listening on ws://127.0.0.1:" + std::to_string(f.devtools.port()) + "/s3cret/0";
		CHECK(f.devtools.listeningLine() == expected, "listening, token: the line carries the token");

		// a token the WebSocket path cannot carry is refused
		gui::DevToolsOptions bad;
		bad.port = 0;
		bad.token = "a/b";
		Fixture g(bad);
		CHECK(!g.devtools.start(error) && !error.empty(), "listening: a token with a slash is refused");
	}

	// One automation per system: the DevTools drives the one attached, and
	// brings its own only when there is none.
	void test_uses_attached_automation()
	{
		CollectingLog log;
		log.quiet = true;
		NullDevice device;
		gui::filesystem_ptr fs = std::make_shared<DiskFilesystem>(g_root);
		gui::Renderer renderer(device, fs);
		gui::System system(renderer, "default", nullptr, log);
		{
			gui::DevTools devtools(system);
			CHECK(system.automation() == &devtools.automation(), "automation: with none attached the DevTools attaches its own");

			// the host's readback goes to that automation
			CHECK(!devtools.automation().captureFrame([](bool, const std::vector<unsigned char>&, int, int) {}),
				"automation: no capture before the host gives one");
			devtools.setFrameCapture([](gui::Automation::FramePixels done) { done(false, std::vector<unsigned char>(), 0, 0); });
			bool answered = false;
			CHECK(devtools.automation().captureFrame([&](bool, const std::vector<unsigned char>&, int, int) { answered = true; }) && answered,
				"automation: setFrameCapture gives it the host's");

			int code = 7;
			CHECK(!devtools.exitRequested(code) && code == 7, "automation: no exit asked for");
		}
		CHECK(system.automation() == nullptr, "automation: and it goes with the DevTools");

		gui::Automation host(system);
		{
			gui::DevTools devtools(system);
			CHECK(&devtools.automation() == &host && system.automation() == &host, "automation: the host's, when it has one");
		}
		CHECK(system.automation() == &host, "automation: the host's stays attached");
		CHECK(log.errors.empty(), "automation: no second automation was made");
	}

	// Review Focus 2: a client that froze time and died leaves the game
	// running.
	void test_disconnect_restores_real_time()
	{
		Fixture f;
		if (!f.load("automation/time.xml"))
			return;
		// a host whose platform reports no double clicks turns the library's timer on
		f.system.setDoubleClickTime(0.4f);
		gui::Automation& a = f.devtools.automation();
		const int holder = f.devtools.openLoopback();
		const int other = f.devtools.openLoopback();
		const int bystander = f.devtools.openLoopback();

		std::vector<json> got = f.send(holder, R"({"id":1,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep"}})");
		CHECK(isEmptyResult(replyTo(got, 1)) && a.timeMode() == gui::TimeMode::Lockstep && a.timeStep() == 1.f / 60.f &&
				f.system.getDoubleClickTime() == 0.f,
			"disconnect: lockstep of 1/60 s, the double-click timer off");

		// the holder waits for a window that never comes, the other for Late to show
		f.devtools.sendLoopback(holder, R"({"id":2,"method":"GameGUI.waitFor","params":{"selector":"#Nothing"}})");
		f.devtools.sendLoopback(other, R"({"id":1,"method":"GameGUI.waitFor","params":{"selector":"#Late","state":"visible"}})");
		f.devtools.update();
		CHECK(f.take(holder).empty() && f.take(other).empty() && a.pendingSteps() == 1,
			"disconnect: two waits pending, stepping in lockstep");

		f.devtools.closeLoopback(bystander);
		f.devtools.update();
		CHECK(a.timeMode() == gui::TimeMode::Lockstep && f.system.getDoubleClickTime() == 0.f,
			"disconnect: a connection that did not set lockstep leaves time alone");

		f.devtools.closeLoopback(holder);
		f.devtools.update();
		CHECK(a.timeMode() == gui::TimeMode::Real && f.system.getDoubleClickTime() == 0.4f,
			"disconnect: the holder gone, time is real and the double-click time is back");

		// the other connection's wait stays: Late shows after 0.1 s of real time
		json late;
		for (int i = 0; i < 20 && late.is_null(); ++i)
		{
			f.frame(0.05f);
			late = replyTo(f.take(other), 1);
		}
		CHECK(isEmptyResult(late), "disconnect: another connection's wait goes on and completes");

		// the holder's wait went with it: in lockstep no wait is left to step
		got = f.send(other, R"({"id":2,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep","step":0.02}})");
		CHECK(isEmptyResult(replyTo(got, 2)) && a.timeMode() == gui::TimeMode::Lockstep && a.timeStep() == 0.02f &&
				a.pendingSteps() == 0,
			"disconnect: the closed connection's wait was dropped");

		// a second connection that asks for lockstep too keeps it while it stays
		const int second = f.devtools.openLoopback();
		got = f.send(second, R"({"id":1,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep"}})");
		f.devtools.closeLoopback(other);
		f.devtools.update();
		CHECK(a.timeMode() == gui::TimeMode::Lockstep, "disconnect: lockstep stays while another connection holds it");
		f.devtools.closeLoopback(second);
		f.devtools.update();
		CHECK(a.timeMode() == gui::TimeMode::Real && f.system.getDoubleClickTime() == 0.4f,
			"disconnect: the last holder gone, time is real");

		// lockstep the host set itself is the host's: a connection's close leaves it
		a.setTimeMode(gui::TimeMode::Lockstep);
		const int visitor = f.devtools.openLoopback();
		got = f.send(visitor, R"({"id":1,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep"}})");
		f.devtools.closeLoopback(visitor);
		f.devtools.update();
		CHECK(a.timeMode() == gui::TimeMode::Lockstep, "disconnect: the host's lockstep stays");

		// "real" from any connection ends lockstep for all
		const int third = f.devtools.openLoopback();
		got = f.send(third, R"({"id":1,"method":"GameGUI.setTimePolicy","params":{"mode":"real"}})");
		CHECK(isEmptyResult(replyTo(got, 1)) && a.timeMode() == gui::TimeMode::Real && f.system.getDoubleClickTime() == 0.4f,
			"disconnect: mode real puts time back");
	}

	// Events of a domain go only to the connections that enabled it, and a
	// reply only to the connection that asked.
	void test_two_connections_independent()
	{
		Fixture f;
		const int a = f.devtools.openLoopback();
		const int b = f.devtools.openLoopback();
		CHECK(isEmptyResult(replyTo(f.send(a, R"({"id":1,"method":"Log.enable"})"), 1)), "two connections: a enables Log");

		f.system.logEvent(gui::log::warning, "only for a");
		std::vector<json> toA = f.take(a);
		CHECK(toA.size() == 1 && toA[0].value("method", "") == "Log.entryAdded" &&
				toA[0]["params"]["entry"].value("text", "") == "only for a" &&
				toA[0]["params"]["entry"].value("level", "") == "warning" &&
				toA[0]["params"]["entry"].value("source", "") == "other" &&
				toA[0]["params"]["entry"]["timestamp"].is_number(),
			"two connections: a hears the log entry");
		CHECK(f.take(b).empty(), "two connections: b, which did not enable Log, hears nothing");

		std::vector<json> toB = f.send(b, R"({"id":7,"method":"Foo.bar"})");
		CHECK(toB.size() == 1 && isError(replyTo(toB, 7), -32601) && f.take(a).empty(), "two connections: a reply goes to the asker alone");

		f.send(b, R"({"id":8,"method":"Log.enable"})");
		f.system.logEvent(gui::log::message, "for both");
		toA = f.take(a);
		toB = f.take(b);
		CHECK(toA.size() == 1 && toB.size() == 1 && toB[0]["params"]["entry"].value("level", "") == "info",
			"two connections: both hear it once both enabled Log");

		CHECK(isEmptyResult(replyTo(f.send(a, R"({"id":2,"method":"Log.disable"})"), 2)), "two connections: a disables Log");
		f.system.logEvent(gui::log::message, "for b");
		CHECK(f.take(a).empty() && f.take(b).size() == 1, "two connections: then only b hears");

		// the levels, as Log.entryAdded names them
		f.log.quietErrors = true;
		const std::pair<gui::log::level, const char*> levels[] = {
			{ gui::log::system, "info" }, { gui::log::message, "info" }, { gui::log::warning, "warning" },
			{ gui::log::error, "error" }, { gui::log::critical, "error" },
		};
		for (const auto& l : levels)
		{
			f.system.logEvent(l.first, "level");
			toB = f.take(b);
			CHECK(toB.size() == 1 && toB[0]["params"]["entry"].value("level", "") == l.second,
				(std::string("two connections: level ") + l.second).c_str());
		}
		f.log.errors.clear();
	}

	// A command that asks for steps holds its connection's queue, and its
	// reply, until the steps ran; other connections go on meanwhile. A wait
	// holds nothing.
	void test_steps_block_own_queue()
	{
		Fixture f;
		gui::Automation& a = f.devtools.automation();
		const int c = f.devtools.openLoopback();
		const int other = f.devtools.openLoopback();
		f.send(c, R"({"id":1,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep"}})");

		const double start = f.system.getClock();
		f.devtools.sendLoopback(c, R"({"id":2,"method":"GameGUI.step","params":{"frames":3}})");
		f.devtools.sendLoopback(c, R"({"id":3,"method":"Foo.bar"})");
		f.devtools.sendLoopback(other, R"({"id":1,"method":"Foo.bar"})");
		f.devtools.update();
		CHECK(f.take(c).empty() && a.pendingSteps() == 3, "steps: the step command waits for its steps, and holds the next");
		CHECK(isError(replyTo(f.take(other), 1), -32601), "steps: another connection goes on");

		f.frame();
		f.frame();
		CHECK(f.take(c).empty(), "steps: two frames ran two steps: still held");
		f.frame();
		const std::vector<json> got = f.take(c);
		if (!CHECK(got.size() == 2 && isEmptyResult(got[0]) && got[0]["id"] == 2 && isError(got[1], -32601) && got[1]["id"] == 3,
				"steps: the third frame frees the step's reply, then the next command runs"))
			dump(got);
		CHECK(std::fabs(f.system.getClock() - start - 3.0 / 60.0) < 1e-6, "steps: three steps of 1/60 s ran");

		// zero frames: at once
		CHECK(isEmptyResult(replyTo(f.send(c, R"({"id":4,"method":"GameGUI.step","params":{"frames":0}})"), 4)), "steps: 0 frames reply at once");

		// a wait replies later but holds nothing
		f.devtools.sendLoopback(c, R"({"id":5,"method":"GameGUI.waitFor","params":{"selector":"#Nothing","timeoutFrames":2}})");
		f.devtools.sendLoopback(c, R"({"id":6,"method":"Foo.bar"})");
		f.devtools.update();
		std::vector<json> waited = f.take(c);
		CHECK(waited.size() == 1 && isError(replyTo(waited, 6), -32601), "steps: a pending wait holds no command after it");
		f.frame();
		f.frame();
		waited = f.take(c);
		const json timeout = replyTo(waited, 5);
		if (!CHECK(isError(timeout, -32000) && timeout["error"].value("message", "") == "timed out after 2 frames: #Nothing: matches nothing",
				"steps: the wait times out after its frames, with what it saw"))
			dump(waited);

		// in real time a step is a host frame
		f.send(c, R"({"id":7,"method":"GameGUI.setTimePolicy","params":{"mode":"real"}})");
		f.devtools.sendLoopback(c, R"({"id":8,"method":"GameGUI.step","params":{"frames":2}})");
		f.devtools.update();
		CHECK(f.take(c).empty(), "steps: real time: held");
		f.frame(0.5f);
		f.frame(0.5f);
		CHECK(isEmptyResult(replyTo(f.take(c), 8)), "steps: real time: two host frames later, the reply");

		// a connection that closes while held loses its queue, and nothing breaks
		f.send(c, R"({"id":9,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep"}})");
		f.devtools.sendLoopback(c, R"({"id":10,"method":"GameGUI.step","params":{"frames":5}})");
		f.devtools.sendLoopback(c, R"({"id":11,"method":"GameGUI.setTimePolicy","params":{"mode":"real"}})");
		f.devtools.closeLoopback(c);
		f.devtools.update();
		for (int i = 0; i < 6; ++i)
			f.frame();
		CHECK(a.timeMode() == gui::TimeMode::Real && f.take(c).empty(), "steps: closed while held, its queue is dropped");
	}

	// The steps a connection asked for that had not run when it closed are
	// taken back: a connection after it sees no frame it did not ask for,
	// one that asked after it waits for its own steps alone, and one that
	// asked before it is not freed early.
	void test_closed_connection_steps_withdrawn()
	{
		Fixture f;
		gui::Automation& a = f.devtools.automation();
		// the host's lockstep: it stays when the connections close
		a.setTimeMode(gui::TimeMode::Lockstep);
		const int gone = f.devtools.openLoopback();
		f.devtools.sendLoopback(gone, R"({"id":1,"method":"GameGUI.step","params":{"frames":10}})");
		f.devtools.update();
		f.frame();
		f.frame();
		f.devtools.closeLoopback(gone);
		f.devtools.update();
		CHECK(a.pendingSteps() == 0 && a.stepsRun() == a.stepsAsked(), "withdrawn: the eight steps left are taken back");
		const double clock = f.system.getClock();
		const int next = f.devtools.openLoopback();
		f.frame();
		f.frame();
		CHECK(f.system.getClock() == clock && f.take(next).empty(), "withdrawn: the next connection sees no frame it did not ask for");

		// one that asked after it: its three steps, no more
		const int first = f.devtools.openLoopback();
		const int second = f.devtools.openLoopback();
		f.devtools.sendLoopback(first, R"({"id":1,"method":"GameGUI.step","params":{"frames":5}})");
		f.devtools.sendLoopback(second, R"({"id":1,"method":"GameGUI.step","params":{"frames":3}})");
		f.devtools.update();
		f.frame();
		f.frame();
		f.devtools.closeLoopback(first);
		f.devtools.update();
		json reply;
		int frames = 0;
		while (reply.is_null() && frames < 10)
		{
			f.frame();
			++frames;
			reply = replyTo(f.take(second), 1);
		}
		if (!CHECK(isEmptyResult(reply) && frames == 3 && a.pendingSteps() == 0,
				"withdrawn: a connection that asked after it gets its reply after its own three steps"))
			printf("  frames: %d, pending: %u\n", frames, a.pendingSteps());

		// one that asked before it: its last step still runs first
		const int before = f.devtools.openLoopback();
		const int after = f.devtools.openLoopback();
		f.devtools.sendLoopback(before, R"({"id":1,"method":"GameGUI.step","params":{"frames":3}})");
		f.devtools.sendLoopback(after, R"({"id":1,"method":"GameGUI.step","params":{"frames":5}})");
		f.devtools.update();
		f.frame();
		f.frame();
		f.devtools.closeLoopback(after);
		f.devtools.update();
		CHECK(f.take(before).empty() && a.pendingSteps() == 1, "withdrawn: one that asked before it still waits for its third step");
		f.frame();
		CHECK(isEmptyResult(replyTo(f.take(before), 1)) && a.pendingSteps() == 0, "withdrawn: which runs, and nothing after it");
	}

	// An automation the host took off its system runs no steps: a command
	// held for steps gets an error when that happens, rather than {}, and a
	// step asked for then is refused.
	void test_detached_automation()
	{
		Fixture f;
		const int c = f.devtools.openLoopback();
		f.send(c, R"({"id":1,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep"}})");
		f.devtools.sendLoopback(c, R"({"id":2,"method":"GameGUI.step","params":{"frames":3}})");
		f.devtools.sendLoopback(c, R"({"id":3,"method":"Foo.bar"})");
		f.devtools.update();
		CHECK(f.take(c).empty(), "detached: the step command is held");

		f.system.attachAutomation(nullptr);
		f.devtools.update();
		std::vector<json> got = f.take(c);
		const json held = replyTo(got, 2);
		if (!CHECK(got.size() == 2 && isError(held, -32000) &&
					held["error"].value("message", "") == "the automation was detached from its system before the steps ran" &&
					isError(replyTo(got, 3), -32601),
				"detached: the held command fails, and the next one runs"))
			dump(got);

		got = f.send(c, R"({"id":4,"method":"GameGUI.step","params":{"frames":1}})");
		const json refused = replyTo(got, 4);
		CHECK(got.size() == 1 && isError(refused, -32000) &&
				refused["error"].value("message", "") == "the automation is detached from its system: no steps run",
			"detached: a step asked for now is refused");
		CHECK(isError(replyTo(f.send(c, R"({"id":5,"method":"GameGUI.step","params":{"frames":0}})"), 5), -32000),
			"detached: 0 frames too");

		// steps that all ran before the detach did what the command said:
		// its reply stays a success, even when update() first sees it after
		Fixture g;
		const int d = g.devtools.openLoopback();
		g.send(d, R"({"id":1,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep"}})");
		CHECK(g.send(d, R"({"id":2,"method":"GameGUI.step","params":{"frames":3}})").empty(), "detached after: the step command is held");
		for (int i = 0; i < 3; ++i)
			g.system.tick(1.f / 60.f);
		g.system.attachAutomation(nullptr);
		g.devtools.update();
		got = g.take(d);
		if (!CHECK(got.size() == 1 && isEmptyResult(replyTo(got, 2)), "detached after: steps that ran before the detach reply {}"))
			dump(got);
	}

	// A wait that holds replies {}.
	void test_wait_for_holds()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		const int c = f.devtools.openLoopback();
		std::vector<json> got = f.send(c, R"({"id":1,"method":"GameGUI.waitFor","params":{"selector":"#Button","state":"visible"}})");
		CHECK(got.empty(), "wait: no reply before a tick");
		f.frame();
		got = f.take(c);
		CHECK(got.size() == 1 && isEmptyResult(replyTo(got, 1)), "wait: holds after the tick, {}");
	}

	// A connection whose queue is held cannot grow it without bound: past
	// the limit a command is refused at once.
	void test_queue_limit()
	{
		Fixture f;
		const int c = f.devtools.openLoopback();
		f.send(c, R"({"id":1,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep"}})");
		f.send(c, R"({"id":2,"method":"GameGUI.step","params":{"frames":1}})");

		const std::string pad(15u << 20, 'x');	// 15 MiB, under the 16 MiB message limit
		for (int id = 3; id <= 7; ++id)
			f.devtools.sendLoopback(c, R"({"id":)" + std::to_string(id) + R"(,"method":"Foo.bar","params":{"pad":")" + pad + "\"}}");
		f.devtools.update();
		const std::vector<json> refused = f.take(c);
		if (!CHECK(refused.size() == 1 && isError(replyTo(refused, 7), -32000), "queue: the command past 64 MiB waiting is refused at once"))
			dump(refused);
		f.frame();
		const std::vector<json> ran = f.take(c);
		CHECK(ran.size() == 5 && isEmptyResult(replyTo(ran, 2)) && isError(replyTo(ran, 3), -32601) && isError(replyTo(ran, 6), -32601),
			"queue: the ones queued run once the step ran");
	}

	// Review Focus 3: bytes that are not UTF-8 in what the GUI says become
	// U+FFFD; every message stays valid JSON.
	void test_invalid_utf8_reply()
	{
		Fixture f;
		const int c = f.devtools.openLoopback();
		f.send(c, R"({"id":1,"method":"Log.enable"})");
		f.system.logEvent(gui::log::message, "bad \xff byte \xc3");
		const std::vector<std::string> raw = f.devtools.takeLoopback(c);
		const json parsed = raw.size() == 1 ? json::parse(raw[0], nullptr, false) : json();
		if (!CHECK(!parsed.is_discarded() && parsed.is_object() &&
					parsed["params"]["entry"].value("text", "") == std::string("bad ") + kReplacement + " byte " + kReplacement,
				"utf-8: the log text arrives with U+FFFD for each bad byte"))
		{
			for (const std::string& r : raw)
				printf("  raw: %s\n", r.c_str());
		}
		CHECK(gui::devtools::toText(json(std::string("\x80"))) == std::string("\"") + kReplacement + "\"",
			"utf-8: toText never throws on a bad byte");
	}

	// The one way a handler turns a client's node id into a window: a live
	// window, or an error naming the node, never a window since destroyed.
	void test_node_helper()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::WindowBase* button = f.system.find("Frame.Button");
		gui::WindowBase* label = f.system.find("Frame.Label");
		if (!CHECK(button && label, "node: the tree has its windows"))
			return;

		// a second core drives the automation the fixture's DevTools attached
		gui::devtools::Core core(f.system, gui::DevToolsOptions());
		gui::devtools::Session session(-100);
		const json id = 1;
		json params = json::object();
		gui::devtools::Command cmd(core, session, "Test.node", id, params);
		const int buttonId = cmd.nodeId(*button);
		const int labelId = cmd.nodeId(*label);
		CHECK(buttonId > 1 && labelId > buttonId && core.highestNodeId() >= labelId,
			"node: ids handed out are noted as handed out");

		auto error = [&](const json& value, int& code) {
			json p = { { "nodeId", value } };
			gui::devtools::Command c(core, session, "Test.node", id, p);
			try
			{
				c.window();
			}
			catch (const gui::devtools::ProtocolError& e)
			{
				code = e.code;
				return e.message;
			}
			code = 0;
			return std::string();
		};

		json p = { { "nodeId", buttonId } };
		gui::devtools::Command live(core, session, "Test.node", id, p);
		CHECK(&live.window() == button, "node: a live id gives its window");

		button->getParentConst()->remove(button->ptr());
		int code = 0;
		std::string message = error(buttonId, code);
		CHECK(code == -32000 && message == "node " + std::to_string(buttonId) + " no longer exists", "node: a destroyed one is an error");
		message = error(99999, code);
		CHECK(code == -32000 && message == "no node with id 99999", "node: an id never given is another");
		message = error(1, code);
		CHECK(code == -32000 && message == "node 1 is the document, not a window", "node: the document is no window");
		message = error("5", code);
		CHECK(code == -32602, "node: a string is no node id");
		message = error(json(1ll << 40), code);
		CHECK(code == -32602, "node: nor is a number past int");
		message = error(json(), code);
		CHECK(code == -32602 && !message.empty(), "node: a missing one is an error too");
	}

	// ---- DOM, CSS and Overlay ----

	// The document node holds the root window; each window is an element
	// named by its type, with name, text, visible and enabled as attributes,
	// and children to the depth asked.
	void test_get_document_shape()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::Automation& a = f.devtools.automation();
		gui::WindowBase& root = f.system.getRootWindow();
		gui::WindowBase* frame = f.system.find("Frame");
		const int c = f.devtools.openLoopback();

		const json reply = f.call(c, "DOM.getDocument", { { "depth", 2 } });
		const json doc = objectAt(reply, "/result/root");
		CHECK(doc.value("nodeId", 0) == 1 && doc.value("backendNodeId", 0) == 1 && doc.value("nodeType", 0) == 9 &&
				doc.value("nodeName", "") == "#document" && doc.value("localName", "x").empty() &&
				doc.value("nodeValue", "x").empty() && doc.value("childNodeCount", 0) == 1 &&
				at(doc, "/children").size() == 1,
			"document: node 1, #document, one child");
		// an XML document, as Chromium sends one: type names are case-sensitive
		CHECK(doc.value("xmlVersion", "") == "1.0", "document: xmlVersion 1.0");

		const json el = objectAt(doc, "/children/0");
		const int rootId = a.nodeId(root);
		const json rootAttributes = { "name", root.getName() };
		if (!CHECK(el.value("nodeId", 0) == rootId && el.value("backendNodeId", 0) == rootId && el.value("nodeType", 0) == 1 &&
					el.value("nodeName", "") == std::string(root.getType()) && el.value("localName", "") == "WindowBase" &&
					el.value("nodeValue", "x").empty() && at(el, "/attributes") == rootAttributes &&
					el.value("childNodeCount", 0) == static_cast<int>(root.getChildren().size()) &&
					at(el, "/children").size() == root.getChildren().size(),
				"document: its child, the root window, an element with its children"))
			printf("  got: %s\n", el.dump().c_str());

		bool shallow = true;
		json frameNode = json::object();
		for (const json& child : at(el, "/children"))
		{
			shallow = shallow && !child.contains("children") && child.contains("childNodeCount");
			if (child.value("nodeId", 0) == a.nodeId(*frame))
				frameNode = child;
		}
		CHECK(shallow, "document: depth 2 stops at the root window's children, which have their counts");
		const json frameAttributes = { "name", "Frame" };
		// localName keeps the case, as in an XML document: the frontend
		// shows <FrameWindow>, which a type selector matches
		CHECK(frameNode.value("nodeName", "") == "FrameWindow" && frameNode.value("localName", "") == "FrameWindow" &&
				frameNode["attributes"] == frameAttributes &&
				frameNode.value("childNodeCount", 0) == static_cast<int>(frame->getChildren().size()),
			"document: the frame window, its name and no text (it has no Text property)");

		// the depth by default is 1
		const json shallowDoc = objectAt(f.call(c, "DOM.getDocument"), "/result/root");
		CHECK(!at(shallowDoc, "/children/0").contains("children") && at(shallowDoc, "/children/0/childNodeCount") == root.getChildren().size(),
			"document: depth 1 by default");

		// -1 is the whole tree: text, and hidden and disabled windows
		f.system.find("Frame.Button")->setVisible(false);
		f.system.find("Frame.Panel")->setEnabled(false);
		Mirror m;
		m.add(at(f.call(c, "DOM.getDocument", { { "depth", -1 } }), "/result/root"));
		const json label = { "name", "Label", "text", "Name" };
		const json button = { "name", "Button", "text", "OK", "visible", "false" };
		const json panel = { "name", "Panel", "enabled", "false" };
		const json edit = { "name", "Edit", "text", "" };
		CHECK(m.nodes[f.id("Frame.Label")].attributes == label && m.nodes[f.id("Frame.Button")].attributes == button &&
				m.nodes[f.id("Frame.Panel")].attributes == panel && m.nodes[f.id("Frame.Panel.Edit")].attributes == edit,
			"document: text, visible=false and enabled=false as attributes");
		if (!CHECK(m.matches(a, root), "document: depth -1 holds the whole tree"))
			m.print();
		CHECK(isError(f.call(c, "DOM.getDocument", { { "depth", -2 } }), -32602), "document: depth -2 is no depth");
	}

	// requestChildNodes sends the children as setChildNodes, before its
	// reply, after the path to the node the frontend did not have.
	void test_request_child_nodes_event()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::Automation& a = f.devtools.automation();
		const int panelId = f.id("Frame.Panel");
		const int c = f.devtools.openLoopback();
		Mirror m;
		m.add(at(f.call(c, "DOM.getDocument", { { "depth", 3 } }), "/result/root"));
		CHECK(m.nodes.count(panelId) && !m.nodes[panelId].hasChildren, "children: depth 3 has the panel, not its children");

		std::vector<json> events;
		json reply = f.call(c, "DOM.requestChildNodes", { { "nodeId", panelId } }, &events);
		const json edit = { "name", "Edit", "text", "" };
		if (!CHECK(isEmptyResult(reply) && events.size() == 1 && at(events[0], "/method") == "DOM.setChildNodes" &&
					at(events[0], "/params/parentId") == panelId && at(events[0], "/params/nodes").size() == 1 &&
					at(events[0], "/params/nodes/0/nodeName") == "Editbox" && at(events[0], "/params/nodes/0/attributes") == edit &&
					!at(events[0], "/params/nodes/0").contains("children"),
				"children: setChildNodes with the panel's edit box, then {}"))
			dump(events);
		m.apply(events);

		// a node the frontend does not have yet: the path to it comes first
		const int d = f.devtools.openLoopback();
		Mirror n;
		n.add(at(f.call(d, "DOM.getDocument"), "/result/root"));
		events.clear();
		reply = f.call(d, "DOM.requestChildNodes", { { "nodeId", panelId } }, &events);
		const std::vector<json> sets = named(events, "DOM.setChildNodes");
		if (!CHECK(isEmptyResult(reply) && sets.size() == 3 && events.size() == 3 &&
					at(sets[0], "/params/parentId") == a.nodeId(f.system.getRootWindow()) &&
					at(sets[1], "/params/parentId") == f.id("Frame") && at(sets[2], "/params/parentId") == panelId,
				"children: the root window's, the frame's, then the panel's"))
			dump(events);
		n.apply(events);
		if (!CHECK(n.errors.empty() && n.matches(a, f.system.getRootWindow()), "children: the frontend's copy holds the path"))
			n.print();

		// depth -1: the whole subtree; the document's child
		events.clear();
		f.call(c, "DOM.requestChildNodes", { { "nodeId", f.id("Frame") }, { "depth", -1 } }, &events);
		m.apply(events);
		if (!CHECK(events.size() == 1 && m.errors.empty() && m.nodes[panelId].hasChildren && m.matches(a, f.system.getRootWindow()),
				"children: depth -1 sends the frame's subtree"))
			m.print();
		events.clear();
		reply = f.call(c, "DOM.requestChildNodes", { { "nodeId", 1 } }, &events);
		CHECK(isEmptyResult(reply) && events.size() == 1 && at(events[0], "/params/parentId") == 1 &&
				at(events[0], "/params/nodes/0/nodeId") == a.nodeId(f.system.getRootWindow()),
			"children: the document's child is the root window");
		CHECK(isError(f.call(c, "DOM.requestChildNodes", { { "nodeId", panelId }, { "depth", 0 } }), -32602),
			"children: depth 0 is refused");
	}

	// A window added under a node whose children the frontend has is
	// inserted after its sibling; one removed is removed; under a node whose
	// children it lacks, only the count changes; elsewhere, nothing.
	void test_inserted_and_removed_events()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::Automation& a = f.devtools.automation();
		gui::WindowBase& root = f.system.getRootWindow();
		gui::WindowBase* frame = f.system.find("Frame");
		gui::WindowBase* panel = f.system.find("Frame.Panel");
		gui::WindowBase* edit = f.system.find("Frame.Panel.Edit");
		const int c = f.devtools.openLoopback();
		const int other = f.devtools.openLoopback();
		f.call(other, "DOM.enable");
		Mirror m;
		m.add(at(f.call(c, "DOM.getDocument", { { "depth", 3 } }), "/result/root"));

		const int before = a.nodeId(*frame->getChildren().back());
		gui::WindowBase* added = f.system.createWindow(frame, "Added", "Label");
		if (!CHECK(added != nullptr, "inserted: the label is created"))
			return;
		std::vector<json> got = f.take(c);
		const json attributes = { "name", "Added", "text", "" };
		if (!CHECK(got.size() == 1 && at(got[0], "/method") == "DOM.childNodeInserted" &&
					at(got[0], "/params/parentNodeId") == a.nodeId(*frame) && at(got[0], "/params/previousNodeId") == before &&
					at(got[0], "/params/node/nodeId") == a.nodeId(*added) && at(got[0], "/params/node/nodeName") == "Label" &&
					at(got[0], "/params/node/attributes") == attributes,
				"inserted: childNodeInserted after the frame's last child"))
			dump(got);
		m.apply(got);

		const int addedId = a.nodeId(*added);
		frame->remove(added->ptr());
		got = f.take(c);
		if (!CHECK(got.size() == 1 && at(got[0], "/method") == "DOM.childNodeRemoved" &&
					at(got[0], "/params/parentNodeId") == a.nodeId(*frame) && at(got[0], "/params/nodeId") == addedId,
				"removed: childNodeRemoved, and nothing for its destruction"))
			dump(got);
		m.apply(got);

		// the panel's children are not sent: its count changes
		gui::WindowBase* inner = f.system.createWindow(panel, "Inner", "Label");
		got = f.take(c);
		if (!CHECK(got.size() == 1 && at(got[0], "/method") == "DOM.childNodeCountUpdated" &&
					at(got[0], "/params/nodeId") == a.nodeId(*panel) && at(got[0], "/params/childNodeCount") == 2,
				"count: a node whose children the frontend lacks gets childNodeCountUpdated"))
			dump(got);
		m.apply(got);
		panel->remove(inner->ptr());
		got = f.take(c);
		CHECK(got.size() == 1 && at(got[0], "/params/childNodeCount") == 1, "count: and again when one goes");
		m.apply(got);

		// the edit box is not in the frontend's copy at all
		f.system.createWindow(edit, "Deep", "Label");
		CHECK(f.take(c).empty(), "inserted: nothing under a node the frontend does not have");

		// a subtree moved to the root window: removed, then inserted whole
		root.add(panel->ptr());
		got = f.take(c);
		m.apply(got);
		if (!CHECK(named(got, "DOM.childNodeRemoved").size() == 1 && named(got, "DOM.childNodeInserted").size() == 1 &&
					m.errors.empty() && m.matches(a, root),
				"moved to another parent: the copy follows"))
		{
			dump(got);
			m.print();
		}
		f.system.createWindow(panel, "Later", "Label");
		m.apply(f.take(c));
		if (!CHECK(m.errors.empty() && m.matches(a, root), "moved to another parent: its children are unknown again"))
			m.print();

		CHECK(f.take(other).empty(), "inserted: a connection that holds no document hears nothing");
	}

	// R7: a child brought to the front or sent back is removed and inserted
	// again where it now is, for parents whose children the frontend has.
	void test_child_moved_events()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::Automation& a = f.devtools.automation();
		gui::WindowBase& root = f.system.getRootWindow();
		gui::WindowBase* frame = f.system.find("Frame");
		gui::WindowBase* label = f.system.find("Frame.Label");
		gui::WindowBase* panel = f.system.find("Frame.Panel");
		const int c = f.devtools.openLoopback();
		Mirror m;
		m.add(at(f.call(c, "DOM.getDocument", { { "depth", 3 } }), "/result/root"));

		frame->bringToBack(label);
		std::vector<json> got = f.take(c);
		if (!CHECK(got.size() == 2 && at(got[0], "/method") == "DOM.childNodeRemoved" &&
					at(got[0], "/params/nodeId") == a.nodeId(*label) && at(got[1], "/method") == "DOM.childNodeInserted" &&
					at(got[1], "/params/parentNodeId") == a.nodeId(*frame) && at(got[1], "/params/previousNodeId") == 0 &&
					at(got[1], "/params/node/nodeId") == a.nodeId(*label),
				"moved: removed, then inserted first"))
			dump(got);
		m.apply(got);

		frame->moveToFront(label);
		got = f.take(c);
		m.apply(got);
		if (!CHECK(got.size() == 2 && m.errors.empty() && m.matches(a, root), "moved: moveToFront, and the copy follows"))
		{
			dump(got);
			m.print();
		}

		// the tooltip's rise is a swap: two moves
		f.system.getTooltip()->rise();
		got = f.take(c);
		m.apply(got);
		if (!CHECK(got.size() == 4 && m.errors.empty() && m.matches(a, root), "moved: the tooltip's swap, two moves"))
		{
			dump(got);
			m.print();
		}

		// the panel's children are not in the copy: nothing
		f.system.createWindow(panel, "Second", "Label");
		f.take(c);
		panel->bringToBack(f.system.find("Frame.Panel.Second"));
		CHECK(f.take(c).empty(), "moved: nothing for a parent whose children the frontend lacks");
	}

	// Attribute changes the host or a script makes are sent once per
	// update(): attributeModified, and attributeRemoved for visible and
	// enabled set back.
	void test_attribute_modified_on_text_change()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::WindowBase* label = f.system.find("Frame.Label");
		const int labelId = f.id("Frame.Label");
		const int c = f.devtools.openLoopback();
		const int off = f.devtools.openLoopback();
		const int shallow = f.devtools.openLoopback();
		f.call(c, "DOM.getDocument", { { "depth", -1 } });
		f.call(off, "DOM.getDocument", { { "depth", -1 } });
		f.call(off, "DOM.disable");
		f.call(shallow, "DOM.getDocument");

		CHECK(f.system.getScriptSystem().ExecuteString("gui:find(\"Frame.Label\").text = \"Changed\""), "attributes: the script runs");
		CHECK(f.take(c).empty(), "attributes: nothing before the update");
		f.devtools.update();
		std::vector<json> got = f.take(c);
		const json expected = { { "method", "DOM.attributeModified" },
			{ "params", { { "nodeId", labelId }, { "name", "text" }, { "value", "Changed" } } } };
		if (!CHECK(got.size() == 1 && got[0] == expected, "attributes: the text change, within one update()"))
			dump(got);
		CHECK(f.take(shallow).empty(), "attributes: nothing for a node a connection's copy does not hold");
		f.devtools.update();
		CHECK(f.take(c).empty(), "attributes: and once only");

		label->setVisible(false);
		f.system.find("Frame.Panel")->setEnabled(false);
		f.devtools.update();
		got = f.take(c);
		const json hidden = { { "nodeId", labelId }, { "name", "visible" }, { "value", "false" } };
		const json disabled = { { "nodeId", f.id("Frame.Panel") }, { "name", "enabled" }, { "value", "false" } };
		bool sawHidden = false;
		bool sawDisabled = false;
		for (const json& e : got)
		{
			sawHidden = sawHidden || at(e, "/params") == hidden;
			sawDisabled = sawDisabled || at(e, "/params") == disabled;
		}
		if (!CHECK(got.size() == 2 && sawHidden && sawDisabled, "attributes: visible=false and enabled=false"))
			dump(got);

		label->setVisible(true);
		f.devtools.update();
		got = f.take(c);
		const json removed = { { "method", "DOM.attributeRemoved" }, { "params", { { "nodeId", labelId }, { "name", "visible" } } } };
		if (!CHECK(got.size() == 1 && got[0] == removed, "attributes: shown again, the attribute is removed"))
			dump(got);
		CHECK(f.take(off).empty(), "attributes: a connection that disabled DOM hears nothing");
	}

	// What a step or a wait's ticks change reaches the frontend before the
	// reply those ticks free: a client that steps, then reads its copy of
	// the tree, sees the step's changes.
	void test_attribute_change_during_step()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::WindowBase* label = f.system.find("Frame.Label");
		gui::WindowBase* button = f.system.find("Frame.Button");
		const int c = f.devtools.openLoopback();
		f.call(c, "DOM.getDocument", { { "depth", -1 } });
		f.call(c, "GameGUI.setTimePolicy", { { "mode", "lockstep" } });

		f.devtools.sendLoopback(c, R"({"id":1,"method":"GameGUI.step","params":{"frames":1}})");
		f.devtools.update();
		CHECK(f.take(c).empty(), "step changes: the step is held");
		label->addScriptEventHandler("On_Tick", "this.text = 'Ticked'; this:stopTick()");
		label->startTick();
		f.frame();
		std::vector<json> got = f.take(c);
		const json modified = { { "method", "DOM.attributeModified" },
			{ "params", { { "nodeId", f.id("Frame.Label") }, { "name", "text" }, { "value", "Ticked" } } } };
		if (!CHECK(got.size() == 2 && got[0] == modified && isEmptyResult(got[1]) && got[1]["id"] == 1,
				"step changes: the text the step's tick set, then the step's reply"))
			dump(got);

		button->setVisible(false);
		f.devtools.update();
		f.take(c);
		f.devtools.sendLoopback(c, R"({"id":2,"method":"GameGUI.waitFor","params":{"selector":"#Button","state":"visible"}})");
		f.devtools.update();
		CHECK(f.take(c).empty(), "wait changes: the wait is pending");
		button->addScriptEventHandler("On_Tick", "this.visible = true; this:stopTick()");
		button->startTick();
		f.frame();
		got = f.take(c);
		const json removed = { { "method", "DOM.attributeRemoved" },
			{ "params", { { "nodeId", f.id("Frame.Button") }, { "name", "visible" } } } };
		if (!CHECK(got.size() == 2 && got[0] == removed && isEmptyResult(got[1]) && got[1]["id"] == 2,
				"wait changes: the button shown in the wait's tick, then the wait's reply"))
			dump(got);
	}

	// querySelector and querySelectorAll take the selector grammar, from
	// the document or a node.
	void test_query_selector()
	{
		Fixture f;
		if (!f.load("automation/selectors.xml"))
			return;
		const int c = f.devtools.openLoopback();
		Mirror m;
		m.add(at(f.call(c, "DOM.getDocument"), "/result/root"));

		std::vector<json> events;
		json reply = f.call(c, "DOM.querySelector", { { "nodeId", 1 }, { "selector", "#Ok" } }, &events);
		if (!CHECK(at(reply, "/result/nodeId") == f.id("Left.Ok"), "query: #Ok from the document is Left's Ok"))
			dump({ reply });
		m.apply(events);
		CHECK(m.errors.empty() && m.nodes.count(f.id("Left.Ok")), "query: the node's path is pushed to the frontend first");

		reply = f.call(c, "DOM.querySelectorAll", { { "nodeId", 1 }, { "selector", "#Ok" } });
		const json both = { f.id("Left.Ok"), f.id("Right.Ok") };
		CHECK(at(reply, "/result/nodeIds") == both, "query: querySelectorAll finds both");
		reply = f.call(c, "DOM.querySelector", { { "nodeId", f.id("Right") }, { "selector", "#Ok" } });
		CHECK(at(reply, "/result/nodeId") == f.id("Right.Ok"), "query: from a node, inside it");
		reply = f.call(c, "DOM.querySelector", { { "nodeId", 1 }, { "selector", "#Nothing" } });
		CHECK(at(reply, "/result/nodeId") == 0, "query: no match is node 0");
		reply = f.call(c, "DOM.querySelectorAll", { { "nodeId", 1 }, { "selector", "#Nothing" } });
		CHECK(at(reply, "/result/nodeIds") == json::array(), "query: no match is []");
		reply = f.call(c, "DOM.querySelector", { { "nodeId", 1 }, { "selector", "#(" } });
		CHECK(isError(reply, -32602) && errorText(reply).compare(0, 11, "#(: column ") == 0,
			"query: a selector that does not parse is -32602 with the parser's message");
		for (const char* method : { "DOM.querySelector", "DOM.querySelectorAll" })
		{
			reply = f.call(c, method, { { "selector", "#Ok" } });
			CHECK(isError(reply, -32602) && errorText(reply) == "nodeId is missing", (std::string("query: ") + method + " needs nodeId").c_str());
			reply = f.call(c, method, { { "backendNodeId", f.id("Right") }, { "selector", "#Ok" } });
			CHECK(isError(reply, -32602), (std::string("query: ") + method + " takes no backendNodeId for it").c_str());
		}
	}

	// performSearch finds the query as a selector and as text in names,
	// types and Text; getSearchResults hands out a range of them.
	void test_perform_search_plain_text()
	{
		Fixture f;
		if (!f.load("automation/selectors.xml"))
			return;
		const int c = f.devtools.openLoopback();
		f.call(c, "DOM.getDocument");

		json reply = f.call(c, "DOM.performSearch", { { "query", "Cancel" } });
		const json searchId = at(reply, "/result/searchId");
		CHECK(searchId.is_string() && at(reply, "/result/resultCount") == 2, "search: Cancel, as text, finds two");
		reply = f.call(c, "DOM.getSearchResults", { { "searchId", searchId }, { "fromIndex", 0 }, { "toIndex", 2 } });
		const json cancels = { f.id("Left.Cancel"), f.id("Right.Cancel") };
		CHECK(at(reply, "/result/nodeIds") == cancels, "search: the two Cancel buttons, in document order");
		reply = f.call(c, "DOM.getSearchResults", { { "searchId", searchId }, { "fromIndex", 1 }, { "toIndex", 3 } });
		CHECK(isError(reply, -32000), "search: a range past the results is refused");

		CHECK(at(f.call(c, "DOM.performSearch", { { "query", "cancel" } }), "/result/resultCount") == 2, "search: letter case aside");
		CHECK(at(f.call(c, "DOM.performSearch", { { "query", "#Ok" } }), "/result/resultCount") == 2, "search: a selector");
		CHECK(at(f.call(c, "DOM.performSearch", { { "query", "changes" } }), "/result/resultCount") == 1, "search: a label's text");
		CHECK(at(f.call(c, "DOM.performSearch", { { "query", "#(" } }), "/result/resultCount") == 0,
			"search: a query that is no selector and no text finds nothing");

		CHECK(isEmptyResult(f.call(c, "DOM.discardSearchResults", { { "searchId", searchId } })), "search: discarded");
		reply = f.call(c, "DOM.getSearchResults", { { "searchId", searchId }, { "fromIndex", 0 }, { "toIndex", 1 } });
		CHECK(isError(reply, -32000), "search: a discarded search is gone");

		// a client that never discards its searches keeps the last 16
		const json oldest = at(f.call(c, "DOM.performSearch", { { "query", "Cancel" } }), "/result/searchId");
		json newest;
		for (int i = 0; i < 16; ++i)
			newest = at(f.call(c, "DOM.performSearch", { { "query", "Cancel" } }), "/result/searchId");
		reply = f.call(c, "DOM.getSearchResults", { { "searchId", oldest }, { "fromIndex", 0 }, { "toIndex", 1 } });
		CHECK(isError(reply, -32000), "search: the 17th search drops the oldest");
		reply = f.call(c, "DOM.getSearchResults", { { "searchId", newest }, { "fromIndex", 0 }, { "toIndex", 2 } });
		CHECK(at(reply, "/result/nodeIds") == cancels, "search: the newest stays");
		reply = f.call(c, "DOM.getSearchResults", { { "searchId", "x" }, { "fromIndex", 0 }, { "toIndex", 1 } });
		CHECK(isError(reply, -32000), "search: an id that is no number is no search");
	}

	// The box model's quads are the window's screenBox.
	void test_box_model()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::WindowBase* button = f.system.find("Frame.Button");
		const gui::Rect box = f.devtools.automation().screenBox(*button);
		const json quad = quadOf(box);
		const int c = f.devtools.openLoopback();
		const int id = f.id("Frame.Button");

		json reply = f.call(c, "DOM.getBoxModel", { { "nodeId", id } });
		const json model = objectAt(reply, "/result/model");
		if (!CHECK(model.value("content", json()) == quad && model.value("padding", json()) == quad &&
					model.value("border", json()) == quad && model.value("margin", json()) == quad &&
					model.value("width", 0) == 100 && model.value("height", 0) == 28,
				"box: content, padding, border and margin are the screen box"))
			dump({ reply });
		CHECK(at(f.call(c, "DOM.getBoxModel", { { "backendNodeId", id } }), "/result/model/content") == quad, "box: by backendNodeId");
		CHECK(at(f.call(c, "DOM.getContentQuads", { { "nodeId", id } }), "/result/quads") == json::array({ quad }), "box: content quads");
		const json bounds = { { "x", box.m_left }, { "y", box.m_top }, { "width", box.getWidth() }, { "height", box.getHeight() } };
		CHECK(at(f.call(c, "DOM.getNodeBoundsInScreen", { { "nodeId", id } }), "/result/boundsInScreen") == bounds,
			"box: bounds in screen");
		CHECK(isError(f.call(c, "DOM.getBoxModel"), -32000), "box: no node named is an error");
		f.renderer.setPixelScale(2.f);
		CHECK(at(f.call(c, "DOM.getDeviceScaleFactor", { { "nodeId", id } }), "/result/deviceScaleFactor") == 2.0,
			"box: the device scale factor is the renderer's pixel scale");
	}

	// The cssText's part at a range: columns count UTF-16 units, as the
	// frontend's JavaScript counts them.
	std::string rangeOf(const std::string& text, const json& range)
	{
		if (!range.is_object())
			return "(no range)";
		const size_t start = range.value("startColumn", 0u);
		const size_t end = range.value("endColumn", 0u);
		std::string out;
		size_t unit = 0;
		for (size_t i = 0; i < text.size();)
		{
			const unsigned char lead = static_cast<unsigned char>(text[i]);
			const size_t bytes = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
			if (unit >= start && unit < end)
				out += text.substr(i, bytes);
			unit += bytes == 4 ? 2 : 1;
			i += bytes;
		}
		return out;
	}

	// CSS.setStyleTexts' params: one edit of the style sheet.
	json styleEdit(const std::string& sheet, const std::string& text)
	{
		const json range = { { "startLine", 0 }, { "startColumn", 0 }, { "endLine", 0 }, { "endColumn", 0 } };
		json edit = json::object();
		edit["styleSheetId"] = sheet;
		edit["range"] = range;
		edit["text"] = text;
		json params = json::object();
		params["edits"] = json::array({ edit });
		return params;
	}

	// The inline style of a window: one declaration per registered
	// property, its XML name and its text, with ranges into cssText.
	void test_matched_styles_lists_properties()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::WindowBase* button = f.system.find("Frame.Button");
		const int id = f.id("Frame.Button");
		const int c = f.devtools.openLoopback();
		const json reply = f.call(c, "CSS.getMatchedStylesForNode", { { "nodeId", id } });
		const json style = objectAt(reply, "/result/inlineStyle");
		std::map<std::string, std::string> values;
		bool ranges = style.contains("cssProperties");
		const std::string cssText = style.value("cssText", "");
		for (const json& p : style.value("cssProperties", json::array()))
		{
			values[p.value("name", "")] = p.value("value", "");
			ranges = ranges && rangeOf(cssText, at(p, "/range")) == p.value("text", "?") &&
				p.value("text", "") == p.value("name", "") + ": " + p.value("value", "") + ";";
		}
		size_t registered = 0;
		gui::windowProperties(*button).type().for_each([&registered](const props::property&) { ++registered; });
		if (!CHECK(style.value("styleSheetId", "") == "node-" + std::to_string(id) && values["Text"] == "OK" &&
					values.count("Visible") && values["Pos"] == "10 30" && values["Size"] == "100 28" &&
					values.size() == registered,
				"styles: an inline style with Text = OK, Visible, Pos, Size: every property"))
			dump({ reply });
		CHECK(ranges && at(style, "/range/startColumn") == 0 && at(style, "/range/endColumn") == cssText.size(),
			"styles: each declaration's range picks its text out of cssText, the style's range is all of it");
		CHECK(at(reply, "/result/matchedCSSRules") == json::array() && at(reply, "/result/inherited") == json::array(),
			"styles: no rules besides the inline style");
		const json text = f.call(c, "CSS.getStyleSheetText", { { "styleSheetId", "node-" + std::to_string(id) } });
		CHECK(at(text, "/result/text") == cssText, "styles: the style sheet's text is the cssText");
		CHECK(isError(f.call(c, "CSS.getStyleSheetText", { { "styleSheetId", "sheet-1" } }), -32000), "styles: a style sheet id not ours");
	}

	// setStyleTexts sets each changed declaration through the property; the
	// reply carries the style as it now is; DOM hears of it at once.
	void test_set_style_texts_sets_property()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::Label* button = dynamic_cast<gui::Label*>(f.system.find("Frame.Button"));
		const int id = f.id("Frame.Button");
		const std::string sheet = "node-" + std::to_string(id);
		const int c = f.devtools.openLoopback();
		f.call(c, "CSS.enable");
		f.call(c, "DOM.getDocument", { { "depth", -1 } });
		std::vector<json> events;
		json reply = f.call(c, "CSS.setStyleTexts", styleEdit(sheet, "Text: Yes;"), &events);
		std::string text;
		for (const json& p : at(reply, "/result/styles/0/cssProperties"))
			if (p.value("name", "") == "Text")
				text = p.value("value", "");
		if (!CHECK(button && button->getText() == "Yes" && text == "Yes", "set style: the button says Yes, and the reply shows it"))
			dump({ reply });
		const json modified = { { "nodeId", id }, { "name", "text" }, { "value", "Yes" } };
		CHECK(named(events, "DOM.attributeModified").size() == 1 && named(events, "DOM.attributeModified")[0]["params"] == modified &&
				named(events, "CSS.styleSheetChanged").size() == 1 &&
				at(named(events, "CSS.styleSheetChanged")[0], "/params/styleSheetId") == sheet,
			"set style: attributeModified and styleSheetChanged before the reply");

		// the frontend sends the whole block back with one value changed
		std::string block = textAt(reply, "/result/styles/0/cssText");
		const size_t yes = block.find("Text: Yes;");
		if (yes != std::string::npos)
			block.replace(yes, 10, "Text: Done;");
		events.clear();
		reply = f.call(c, "CSS.setStyleTexts", styleEdit(sheet, block), &events);
		CHECK(!reply.contains("error") && button->getText() == "Done" && named(events, "DOM.attributeModified").size() == 1,
			"set style: the whole block, read-only Type in it, sets only what changed");

		// a value with ; in it is quoted, and comes back the same
		reply = f.call(c, "CSS.setStyleTexts", styleEdit(sheet, "Text: \"a; \\\"b\\\"\";"));
		CHECK(button->getText() == "a; \"b\"", "set style: a quoted value, escapes undone");
		block = textAt(reply, "/result/styles/0/cssText");
		events.clear();
		reply = f.call(c, "CSS.setStyleTexts", styleEdit(sheet, block), &events);
		CHECK(!reply.contains("error") && button->getText() == "a; \"b\"" && named(events, "CSS.styleSheetChanged").empty(),
			"set style: the block sent back as it was changes nothing");
		reply = f.call(c, "CSS.setStyleTexts", styleEdit(sheet, "/* Text: Gone; */ Pos: 12 30;"));
		CHECK(!reply.contains("error") && button->getText() == "a; \"b\"" && button->getPosition() == gui::point(12.f, 30.f),
			"set style: a declaration commented out is left alone");

		// a control character is written \xHH, and read back as it was
		button->setText("a\x01" "b");
		block = textAt(f.call(c, "CSS.getMatchedStylesForNode", { { "nodeId", id } }), "/result/inlineStyle/cssText");
		CHECK(block.find("Text: \"a\\x01b\";") != std::string::npos, "set style: a control character written as \\x01");
		f.devtools.update();
		f.take(c);
		events.clear();
		reply = f.call(c, "CSS.setStyleTexts", styleEdit(sheet, block), &events);
		CHECK(!reply.contains("error") && button->getText() == "a\x01" "b" && named(events, "CSS.styleSheetChanged").empty(),
			"set style: and sent back, it is the same text");
		reply = f.call(c, "CSS.setStyleTexts", styleEdit(sheet, "Text: \"c\\x7Fd\";"));
		CHECK(!reply.contains("error") && button->getText() == "c\x7F" "d", "set style: \\x7F read as the byte");
	}

	// A value the property refuses fails the whole edit: nothing changes,
	// and the error says what the property holds.
	void test_set_style_texts_refused()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::Label* button = dynamic_cast<gui::Label*>(f.system.find("Frame.Button"));
		const int id = f.id("Frame.Button");
		const std::string sheet = "node-" + std::to_string(id);
		const int c = f.devtools.openLoopback();
		f.call(c, "CSS.enable");
		f.call(c, "DOM.getDocument", { { "depth", -1 } });
		auto edit = [&](const std::string& text, std::vector<json>* events = nullptr) {
			return f.call(c, "CSS.setStyleTexts", styleEdit(sheet, text), events);
		};

		std::vector<json> events;
		json reply = edit("Size: banana;", &events);
		if (!CHECK(isError(reply, -32000) && errorText(reply) == "Size does not take \"banana\": it stays \"100 28\"" &&
					button->getSize() == gui::Size(100.f, 28.f) && events.empty(),
				"refused: Size: banana fails, the size stays, no events"))
			dump({ reply });
		reply = edit("Text: Maybe; Size: banana;", &events);
		CHECK(isError(reply, -32000) && button->getText() == "OK" && events.empty(), "refused: and the text set before it is put back");
		reply = edit("Colour: red;");
		CHECK(isError(reply, -32000) && errorText(reply) == "Button has no property Colour", "refused: a property the window has not");
		reply = edit("Type: Label;");
		CHECK(isError(reply, -32000) && errorText(reply).find("Type") != std::string::npos, "refused: a read-only property");
		reply = edit("Text Yes;");
		CHECK(isError(reply, -32000) && button->getText() == "OK", "refused: a declaration with no colon");
		reply = edit("text: Lower;");
		CHECK(!reply.contains("error") && button->getText() == "Lower", "refused: a name in another letter case is taken");
	}

	// Overlay.highlightNode and DOM.highlightNode highlight through the
	// automation; hideHighlight, or the close of the connection that set
	// it, clears it.
	void test_highlight_node()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::Automation& a = f.devtools.automation();
		gui::WindowBase* button = f.system.find("Frame.Button");
		gui::WindowBase* label = f.system.find("Frame.Label");
		const int c = f.devtools.openLoopback();
		const int other = f.devtools.openLoopback();
		const json config = { { "contentColor", { { "r", 255 }, { "g", 0 }, { "b", 0 }, { "a", 0.5 } } } };

		CHECK(isEmptyResult(f.call(c, "Overlay.highlightNode", { { "highlightConfig", config }, { "nodeId", f.id("Frame.Button") } })) &&
				a.highlighted() == button,
			"highlight: the button");
		CHECK(isEmptyResult(f.call(c, "Overlay.hideHighlight")) && a.highlighted() == nullptr, "highlight: hidden");
		CHECK(isEmptyResult(f.call(c, "DOM.highlightNode", { { "highlightConfig", json::object() }, { "backendNodeId", f.id("Frame.Label") } })) &&
				a.highlighted() == label,
			"highlight: DOM.highlightNode, by backendNodeId");
		CHECK(isEmptyResult(f.call(c, "DOM.hideHighlight")) && a.highlighted() == nullptr, "highlight: DOM.hideHighlight");
		CHECK(isEmptyResult(f.call(c, "Overlay.highlightNode", { { "highlightConfig", json::object() }, { "nodeId", 1 } })) &&
				a.highlighted() == &f.system.getRootWindow(),
			"highlight: the document is the root window");
		CHECK(isError(f.call(c, "Overlay.highlightNode", { { "highlightConfig", json::object() } }), -32000), "highlight: no node");
		const json bad = { { "contentColor", { { "r", 300 }, { "g", 0 }, { "b", 0 } } } };
		CHECK(isError(f.call(c, "Overlay.highlightNode", { { "highlightConfig", bad }, { "nodeId", f.id("Frame.Button") } }), -32602),
			"highlight: a colour out of range");

		f.call(c, "Overlay.highlightNode", { { "highlightConfig", config }, { "nodeId", f.id("Frame.Button") } });
		f.devtools.closeLoopback(other);
		f.devtools.update();
		CHECK(a.highlighted() == button, "highlight: another connection's close leaves it");
		f.devtools.closeLoopback(c);
		f.devtools.update();
		CHECK(a.highlighted() == nullptr, "highlight: the close of the connection that set it clears it");
	}

	// setInspectMode searchForNode turns pick mode on: hovering asks the
	// frontend to highlight the node, and the pick sends inspectNodeRequested
	// to the connection that asked, and to no other.
	void test_inspect_mode_pick()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::Automation& a = f.devtools.automation();
		gui::WindowBase* btn = f.system.find("Root.Btn");
		const int btnId = f.id("Root.Btn");
		const int c = f.devtools.openLoopback();
		const int other = f.devtools.openLoopback();
		f.call(c, "Overlay.enable");
		f.call(other, "Overlay.enable");

		json reply = f.call(c, "Overlay.setInspectMode", { { "mode", "searchForNode" }, { "highlightConfig", json::object() } });
		CHECK(isEmptyResult(reply) && a.pickMode(), "inspect: pick mode on");
		gui::Target target;
		target.window = btn;
		CHECK(a.click(target).ok, "inspect: the click goes through");
		std::vector<json> got = f.take(c);
		const std::vector<json> picked = named(got, "Overlay.inspectNodeRequested");
		const std::vector<json> hovered = named(got, "Overlay.nodeHighlightRequested");
		if (!CHECK(picked.size() == 1 && at(picked[0], "/params") == json({ { "backendNodeId", btnId } }) &&
					!hovered.empty() && at(hovered.back(), "/params/nodeId") == btnId,
				"inspect: nodeHighlightRequested on hover, inspectNodeRequested with the button's id"))
			dump(got);
		CHECK(f.take(other).empty(), "inspect: the other connection hears nothing");
		CHECK(!a.pickMode() && f.system.find("Root.Clicks") && dynamic_cast<gui::Label*>(f.system.find("Root.Clicks"))->getText() == "0",
			"inspect: pick mode ends, and the button was not clicked");

		f.call(c, "Overlay.setInspectMode", { { "mode", "searchForNode" } });
		f.call(other, "Overlay.setInspectMode", { { "mode", "none" } });
		CHECK(a.pickMode(), "inspect: another connection's none leaves it on");
		CHECK(isEmptyResult(f.call(c, "Overlay.setInspectMode", { { "mode", "none" } })) && !a.pickMode(), "inspect: none turns it off");
		CHECK(isError(f.call(c, "Overlay.setInspectMode", { { "mode", "showDistances" } }), -32602), "inspect: a mode gamegui lacks");
		f.call(c, "Overlay.setInspectMode", { { "mode", "searchForNode" } });
		f.devtools.closeLoopback(c);
		f.devtools.update();
		CHECK(!a.pickMode(), "inspect: the close of the connection that asked ends it");
	}

	// Pick mode clears the highlight when it ends, by none, by a pick or by
	// the close of the connection that asked: the highlight another
	// connection set comes back, as its frontend still shows it set.
	void test_pick_mode_restores_highlight()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::Automation& a = f.devtools.automation();
		gui::WindowBase* clicks = f.system.find("Root.Clicks");
		gui::WindowBase* btn = f.system.find("Root.Btn");
		const int c = f.devtools.openLoopback();
		const int other = f.devtools.openLoopback();
		const json config = { { "contentColor", { { "r", 255 }, { "g", 0 }, { "b", 0 } } } };
		f.call(c, "Overlay.highlightNode", { { "highlightConfig", config }, { "nodeId", f.id("Root.Clicks") } });
		CHECK(a.highlighted() == clicks, "restore: c highlights the label");

		f.call(other, "Overlay.setInspectMode", { { "mode", "searchForNode" } });
		f.call(other, "Overlay.setInspectMode", { { "mode", "none" } });
		CHECK(!a.pickMode() && a.highlighted() == clicks, "restore: another connection's none gives the label back its highlight");

		f.call(other, "Overlay.setInspectMode", { { "mode", "searchForNode" } });
		gui::Target target;
		target.window = btn;
		a.click(target);
		CHECK(!a.pickMode() && a.highlighted() == clicks, "restore: and so does a pick");

		f.call(other, "Overlay.setInspectMode", { { "mode", "searchForNode" } });
		f.devtools.closeLoopback(other);
		f.devtools.update();
		CHECK(!a.pickMode() && a.highlighted() == clicks, "restore: and the close of the connection that asked");

		const int third = f.devtools.openLoopback();
		f.call(c, "Overlay.hideHighlight");
		f.call(third, "Overlay.setInspectMode", { { "mode", "searchForNode" } });
		f.call(third, "Overlay.setInspectMode", { { "mode", "none" } });
		CHECK(a.highlighted() == nullptr, "restore: a highlight hidden since stays hidden");
	}

	// getOuterHTML: the subtree as tags with the same attributes.
	void test_outer_html()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		const int c = f.devtools.openLoopback();
		json reply = f.call(c, "DOM.getOuterHTML", { { "nodeId", f.id("Frame.Panel") } });
		if (!CHECK(at(reply, "/result/outerHTML") == "<Panel name=\"Panel\"><Editbox name=\"Edit\" text=\"\"></Editbox></Panel>",
				"outer html: the panel and its edit box"))
			dump({ reply });
		dynamic_cast<gui::Label*>(f.system.find("Frame.Label"))->setText("a \"b\" <c> & d");
		f.system.find("Frame.Label")->setVisible(false);
		reply = f.call(c, "DOM.getOuterHTML", { { "nodeId", f.id("Frame.Label") } });
		CHECK(at(reply, "/result/outerHTML") == "<Label name=\"Label\" text=\"a &quot;b&quot; &lt;c&gt; &amp; d\" visible=\"false\"></Label>",
			"outer html: values escaped");
		reply = f.call(c, "DOM.getOuterHTML", { { "nodeId", 1 } });
		CHECK(textAt(reply, "/result/outerHTML").compare(0, 30, "<WindowBase name=\"systemroot\">") == 0,
			"outer html: the document's is the root window's");
	}

	// setAttributeValue and setAttributesAsText set the matching property.
	void test_set_attribute_value_text()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::Label* label = dynamic_cast<gui::Label*>(f.system.find("Frame.Label"));
		const int id = f.id("Frame.Label");
		const int c = f.devtools.openLoopback();
		f.call(c, "DOM.getDocument", { { "depth", -1 } });

		std::vector<json> events;
		json reply = f.call(c, "DOM.setAttributeValue", { { "nodeId", id }, { "name", "text" }, { "value", "Hi" } }, &events);
		const json modified = { { "nodeId", id }, { "name", "text" }, { "value", "Hi" } };
		if (!CHECK(isEmptyResult(reply) && label && label->getText() == "Hi" && events.size() == 1 && events[0]["params"] == modified,
				"attribute: text=Hi sets the label's text, and attributeModified comes at once"))
			dump(events);
		f.devtools.update();
		CHECK(f.take(c).empty(), "attribute: and not again at the next update");

		reply = f.call(c, "DOM.setAttributeValue", { { "nodeId", id }, { "name", "visible" }, { "value", "false" } });
		CHECK(isEmptyResult(reply) && !label->getVisible(), "attribute: visible=false hides it");
		reply = f.call(c, "DOM.setAttributeValue", { { "nodeId", id }, { "name", "nosuch" }, { "value", "1" } });
		CHECK(isError(reply, -32000), "attribute: one with no property");
		reply = f.call(c, "DOM.setAttributeValue", { { "nodeId", id }, { "name", "pos" }, { "value", "left" } });
		CHECK(isError(reply, -32000) && label->getPosition() == gui::point(10.f, 70.f), "attribute: a value refused leaves it");

		reply = f.call(c, "DOM.setAttributesAsText", { { "nodeId", id }, { "text", "text=\"Two words\" visible='true'" } });
		CHECK(isEmptyResult(reply) && label->getText() == "Two words" && label->getVisible(), "attribute: as text, two at once");
		reply = f.call(c, "DOM.setAttributesAsText", { { "nodeId", id }, { "text", "" }, { "name", "text" } });
		CHECK(isEmptyResult(reply) && label->getText().empty(), "attribute: text removed is empty text");
		reply = f.call(c, "DOM.setAttributesAsText", { { "nodeId", id }, { "text", "text=\"open" } });
		CHECK(isError(reply, -32000) && label->getText().empty(), "attribute: text that does not parse changes nothing");

		label->setVisible(false);
		reply = f.call(c, "DOM.setAttributesAsText", { { "nodeId", id }, { "text", "" }, { "name", "visible" } });
		CHECK(isEmptyResult(reply) && label->getVisible(), "attribute: visible removed shows the window");
		reply = f.call(c, "DOM.setAttributesAsText", { { "nodeId", id }, { "text", "text=kept" }, { "name", "name" } });
		if (!CHECK(isError(reply, -32000) && label->getName() == "Label" && label->getText().empty(),
				"attribute: name cannot be removed, and nothing else changes"))
			dump({ reply });
		reply = f.call(c, "DOM.setAttributesAsText", { { "nodeId", id }, { "text", "name=Label text=x" }, { "name", "name" } });
		CHECK(isEmptyResult(reply) && label->getName() == "Label" && label->getText() == "x", "attribute: name kept in the text is no removal");
	}

	// getComputedStyleForNode lists the matched style's properties, flat.
	void test_computed_style()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		const int id = f.id("Frame.Label");
		const int c = f.devtools.openLoopback();
		const json matched = at(f.call(c, "CSS.getMatchedStylesForNode", { { "nodeId", id } }), "/result/inlineStyle/cssProperties");
		const json computed = at(f.call(c, "CSS.getComputedStyleForNode", { { "nodeId", id } }), "/result/computedStyle");
		bool same = matched.is_array() && computed.is_array() && matched.size() == computed.size() && !matched.empty();
		for (size_t i = 0; same && i < matched.size(); ++i)
			same = matched[i].value("name", "") == computed[i].value("name", "x");
		bool text = false;
		for (const json& p : computed)
			text = text || (p.value("name", "") == "Text" && p.value("value", "") == "Name");
		CHECK(same && text, "computed: the same names as the matched style, Text = Name");
		CHECK(at(f.call(c, "CSS.takeComputedStyleUpdates"), "/result/nodeIds") == json::array(), "computed: no updates to take");
	}

	// UI DevTools' DOM.dispatchMouseEvent: x and y from the node's top left.
	void test_dom_dispatch_mouse_event()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::Label* clicks = dynamic_cast<gui::Label*>(f.system.find("Root.Clicks"));
		const int btn = f.id("Root.Btn");
		const int c = f.devtools.openLoopback();
		auto mouse = [&](const char* type, int nodeId, const json& more = json::object()) {
			json event = { { "type", type }, { "x", 5 }, { "y", 5 }, { "button", "left" } };
			event.update(more);
			return f.call(c, "DOM.dispatchMouseEvent", { { "nodeId", nodeId }, { "event", event } });
		};
		CHECK(isEmptyResult(mouse("mousePressed", btn)) && isEmptyResult(mouse("mouseReleased", btn)) && clicks && clicks->getText() == "1",
			"dom mouse: pressed and released on the button click it");
		CHECK(isEmptyResult(mouse("mouseMoved", btn, { { "button", "none" } })), "dom mouse: a move");
		CHECK(isError(mouse("mousePressed", btn, { { "button", "none" } }), -32602), "dom mouse: a press needs a button");
		CHECK(isError(mouse("mouseWheel", btn, { { "wheelDirection", "left" } }), -32602), "dom mouse: no wheel to the side");
		CHECK(isError(mouse("mouseClicked", btn), -32602), "dom mouse: an unknown type");
		CHECK(clicks->getText() == "1", "dom mouse: refused events sent nothing");

		// keys go where the focus is
		gui::Label* edit = dynamic_cast<gui::Label*>(f.system.find("Root.Edit"));
		f.system.find("Root.Edit")->setInputFocus(true);
		auto key = [&](const json& event) {
			return f.call(c, "DOM.dispatchKeyEvent", { { "nodeId", f.id("Root.Edit") }, { "event", event } });
		};
		CHECK(isEmptyResult(key({ { "type", "keyPressed" }, { "keyCode", 0 }, { "isChar", true }, { "key", 120 } })) && edit &&
				edit->getText() == "x",
			"dom key: a character typed");
		CHECK(isEmptyResult(key({ { "type", "keyPressed" }, { "keyCode", 8 }, { "isChar", false } })) &&
				isEmptyResult(key({ { "type", "keyReleased" }, { "keyCode", 8 }, { "isChar", false } })) && edit->getText().empty(),
			"dom key: backspace pressed and released");
	}

	// Review Focus 1: a node destroyed since: every method that takes it
	// answers "node <id> no longer exists".
	void test_stale_node_error()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		const int id = f.id("Frame.Label");
		const std::string sheet = "node-" + std::to_string(id);
		const int c = f.devtools.openLoopback();
		f.call(c, "DOM.getDocument", { { "depth", -1 } });
		f.call(c, "DOM.performSearch", { { "query", "Label" } });
		gui::WindowBase* label = f.system.find("Frame.Label");
		label->getParentConst()->remove(label->ptr());

		const json mouse = { { "type", "mouseMoved" }, { "x", 1 }, { "y", 1 }, { "button", "none" } };
		const json keyEvent = { { "type", "keyPressed" }, { "keyCode", 65 } };
		const std::pair<const char*, json> calls[] = {
			{ "DOM.requestChildNodes", { { "nodeId", id } } },
			{ "DOM.querySelector", { { "nodeId", id }, { "selector", "Label" } } },
			{ "DOM.querySelectorAll", { { "nodeId", id }, { "selector", "Label" } } },
			{ "DOM.getBoxModel", { { "nodeId", id } } },
			{ "DOM.getContentQuads", { { "backendNodeId", id } } },
			{ "DOM.getNodeBoundsInScreen", { { "nodeId", id } } },
			{ "DOM.getOuterHTML", { { "nodeId", id } } },
			{ "DOM.setAttributeValue", { { "nodeId", id }, { "name", "text" }, { "value", "x" } } },
			{ "DOM.setAttributesAsText", { { "nodeId", id }, { "text", "text=x" } } },
			{ "DOM.dispatchMouseEvent", { { "nodeId", id }, { "event", mouse } } },
			{ "DOM.dispatchKeyEvent", { { "nodeId", id }, { "event", keyEvent } } },
			{ "DOM.highlightNode", { { "highlightConfig", json::object() }, { "nodeId", id } } },
			{ "Overlay.highlightNode", { { "highlightConfig", json::object() }, { "backendNodeId", id } } },
			{ "CSS.getMatchedStylesForNode", { { "nodeId", id } } },
			{ "CSS.getComputedStyleForNode", { { "nodeId", id } } },
			{ "CSS.getStyleSheetText", { { "styleSheetId", sheet } } },
			{ "CSS.setStyleTexts", styleEdit(sheet, "Text: x;") },
		};
		const std::string expected = "node " + std::to_string(id) + " no longer exists";
		for (const auto& call : calls)
		{
			const json reply = f.call(c, call.first, call.second);
			if (!CHECK(isError(reply, -32000) && errorText(reply) == expected, (std::string("stale: ") + call.first).c_str()))
				dump({ reply });
		}
		const json pushed = f.call(c, "DOM.pushNodesByBackendIdsToFrontend", { { "backendNodeIds", json::array({ id, f.id("Frame.Button") }) } });
		CHECK(at(pushed, "/result/nodeIds") == json::array({ 0, f.id("Frame.Button") }), "stale: pushNodesByBackendIds gives 0 for it");
		CHECK(at(f.call(c, "DOM.pushNodesByBackendIdsToFrontend", { { "backendNodeIds", json::array() } }), "/result/nodeIds") == json::array(),
			"stale: [] for []");
		const json results = f.call(c, "DOM.getSearchResults", { { "searchId", "1" }, { "fromIndex", 0 }, { "toIndex", 1 } });
		CHECK(at(results, "/result/nodeIds") == json::array(), "stale: a search result destroyed since is left out");
	}

	// System::reset (F5, and guitest's reload when a data file changes)
	// drops the root window and its tree with no childRemoved, and the new
	// root joins no parent. The copies of the tree go, and the connections
	// that enabled DOM hear DOM.documentUpdated once, so the frontend asks
	// for the document again and reads the new tree.
	void test_document_updated_after_reset()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::Automation& a = f.devtools.automation();
		const int oldRoot = a.nodeId(f.system.getRootWindow());
		const int c = f.devtools.openLoopback();
		const int enabled = f.devtools.openLoopback();	// DOM on, no document
		const int quiet = f.devtools.openLoopback();	// no DOM
		f.call(c, "DOM.enable");
		f.call(enabled, "DOM.enable");
		f.call(c, "DOM.getDocument", { { "depth", -1 } });
		f.call(c, "DOM.performSearch", { { "query", "Label" } });
		f.call(c, "Overlay.highlightNode", { { "highlightConfig", json::object() }, { "nodeId", f.id("Frame.Button") } });

		f.system.reset();
		if (!f.load("automation/tree.xml"))
			return;
		f.frame();
		std::vector<json> got = f.take(c);
		if (!CHECK(got.size() == 1 && at(got[0], "/method") == "DOM.documentUpdated" && at(got[0], "/params") == json::object(),
				"reset: one DOM.documentUpdated, no params"))
			dump(got);
		got = f.take(enabled);
		if (!CHECK(got.size() == 1 && at(got[0], "/method") == "DOM.documentUpdated",
				"reset: every connection that enabled DOM hears it"))
			dump(got);
		CHECK(f.take(quiet).empty(), "reset: a connection without DOM hears nothing");
		CHECK(a.highlighted() == nullptr, "reset: no highlight stays on the old tree");
		CHECK(isError(f.call(c, "DOM.getSearchResults", { { "searchId", "1" }, { "fromIndex", 0 }, { "toIndex", 1 } }), -32000),
			"reset: the searches over the old tree are dropped");

		gui::WindowBase& root = f.system.getRootWindow();
		const int newRoot = a.nodeId(root);
		Mirror m;
		const json doc = at(f.call(c, "DOM.getDocument"), "/result/root");
		m.add(doc);
		CHECK(newRoot != oldRoot && at(doc, "/children/0/nodeId") == newRoot, "reset: getDocument holds the new root window");
		std::vector<json> events;
		const json reply = f.call(c, "DOM.requestChildNodes", { { "nodeId", newRoot }, { "depth", -1 } }, &events);
		m.apply(events);
		if (!CHECK(isEmptyResult(reply) && events.size() == 1 && m.errors.empty() && m.matches(a, root),
				"reset: requestChildNodes on the new root sends its tree"))
		{
			dump(events);
			m.print();
		}
		f.system.createWindow(f.system.find("Frame"), "Added", "Label");
		got = f.take(c);
		m.apply(got);
		if (!CHECK(named(got, "DOM.childNodeInserted").size() == 1 && m.errors.empty() && m.matches(a, root),
				"reset: the new tree's changes reach the copy"))
			dump(got);
		CHECK(isError(f.call(c, "DOM.requestChildNodes", { { "nodeId", oldRoot } }), -32000), "reset: the old root is gone");
	}

	// Review Focus 3: text that is not UTF-8 reaches the frontend with
	// U+FFFD for each bad part, and every reply stays valid JSON.
	void test_invalid_utf8_text()
	{
		using gui::devtools::jsonSafe;
		const std::string r = kReplacement;
		const std::pair<std::string, std::string> cases[] = {
			{ "plain", "plain" },
			{ "a\xff b \xF0\x9F\x98\x80", "a" + r + " b \xF0\x9F\x98\x80" },
			{ "\xe2\x82", r },						// cut short
			{ "\xf0\x9f\x98" "a", r + "a" },		// cut short, then a letter
			{ "\xc0\xaf", r + r },					// overlong
			{ "\xed\xa0\x80", r + r + r },			// a surrogate
			{ "\xf4\x90\x80\x80", r + r + r + r },	// past U+10FFFF
			{ "\xc3\xa9\x80", "\xc3\xa9" + r },		// a stray continuation byte
		};
		int n = 0;
		for (const auto& k : cases)
			CHECK(jsonSafe(k.first) == k.second, ("utf-8: jsonSafe, case " + std::to_string(++n)).c_str());

		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		gui::Label* label = dynamic_cast<gui::Label*>(f.system.find("Frame.Label"));
		if (!CHECK(label != nullptr, "utf-8: the label"))
			return;
		label->setText("a\xff b \xF0\x9F\x98\x80");
		label->setName("L\xc3");
		const int id = f.devtools.automation().nodeId(*label);
		const int c = f.devtools.openLoopback();
		f.devtools.sendLoopback(c, R"({"id":1,"method":"DOM.getDocument","params":{"depth":-1}})");
		f.devtools.sendLoopback(c, R"({"id":2,"method":"DOM.getOuterHTML","params":{"nodeId":)" + std::to_string(id) + "}}");
		f.devtools.sendLoopback(c, R"({"id":3,"method":"CSS.getMatchedStylesForNode","params":{"nodeId":)" + std::to_string(id) + "}}");
		f.devtools.update();
		const std::vector<json> got = f.take(c);
		Mirror m;
		m.add(at(replyTo(got, 1), "/result/root"));
		const json attributes = { "name", "L" + r, "text", "a" + r + " b \xF0\x9F\x98\x80" };
		CHECK(got.size() == 3 && m.nodes[id].attributes == attributes, "utf-8: getDocument's reply is valid JSON with a\xEF\xBF\xBD b \xF0\x9F\x98\x80");
		CHECK(at(replyTo(got, 2), "/result/outerHTML") == "<Label name=\"L" + r + "\" text=\"a" + r + " b \xF0\x9F\x98\x80\"></Label>",
			"utf-8: getOuterHTML too");
		const json style = objectAt(replyTo(got, 3), "/result/inlineStyle");
		bool found = false;
		for (const json& p : style.value("cssProperties", json::array()))
		{
			if (p.value("name", "") != "Text")
				continue;
			found = p.value("value", "") == "a" + r + " b \xF0\x9F\x98\x80" &&
				rangeOf(style.value("cssText", ""), at(p, "/range")) == p.value("text", "?");
		}
		CHECK(found, "utf-8: the style's Text, its range counted in UTF-16 units");
	}

	// ---- Page, Runtime, Log and Input ----

	// Runtime.evaluate's reply for expression, with more params.
	json evaluate(Fixture& f, int c, const std::string& expression, const json& more = json::object())
	{
		json params = { { "expression", expression } };
		params.update(more);
		return f.call(c, "Runtime.evaluate", params);
	}

	// A number is a number RemoteObject; what JSON has no number for is
	// its unserializableValue.
	void test_evaluate_number()
	{
		Fixture f;
		const int c = f.devtools.openLoopback();
		const json reply = evaluate(f, c, "1 + 1");
		const json two = json::parse(R"({"result":{"type":"number","value":2,"description":"2"}})");
		if (!CHECK(at(reply, "/result") == two && at(reply, "/result/result/value").is_number_integer(),
				"evaluate: 1 + 1 is {type: number, value: 2, description: \"2\"}"))
			dump({ reply });
		CHECK(at(evaluate(f, c, "2.5"), "/result/result") == json::parse(R"({"type":"number","value":2.5,"description":"2.5"})"),
			"evaluate: 2.5");
		const std::pair<const char*, const char*> special[] = {
			{ "0/0", "NaN" }, { "math.huge", "Infinity" }, { "-math.huge", "-Infinity" }, { "-0", "-0" },
		};
		for (const auto& k : special)
		{
			const json expected = { { "type", "number" }, { "unserializableValue", k.second }, { "description", k.second } };
			const json got = at(evaluate(f, c, k.first), "/result/result");
			if (!CHECK(got == expected, (std::string("evaluate: ") + k.first + " is " + k.second).c_str()))
				dump({ got });
		}
	}

	// nil is undefined, and so is a chunk that returns nothing; strings,
	// booleans, tables, windows and functions are RemoteObjects.
	void test_evaluate_undefined()
	{
		Fixture f;
		if (!f.load("automation/tree.xml"))
			return;
		const int c = f.devtools.openLoopback();
		const json undefined = { { "result", { { "type", "undefined" } } } };
		json reply = evaluate(f, c, "nil");
		if (!CHECK(at(reply, "/result") == undefined, "evaluate: nil is undefined"))
			dump({ reply });
		CHECK(at(evaluate(f, c, "local y = 1"), "/result") == undefined, "evaluate: a statement is undefined");
		CHECK(at(evaluate(f, c, "x = 5"), "/result") == undefined && at(evaluate(f, c, "x"), "/result/result/value") == 5,
			"evaluate: a chunk runs, and its global stays");
		CHECK(at(evaluate(f, c, "'a' .. 'b'"), "/result/result") == json({ { "type", "string" }, { "value", "ab" } }), "evaluate: a string");
		CHECK(at(evaluate(f, c, "1 < 2"), "/result/result") == json({ { "type", "boolean" }, { "value", true } }), "evaluate: a boolean");
		CHECK(at(evaluate(f, c, "{1, 2}"), "/result/result") == json({ { "type", "object" }, { "description", "table (2 entries)" } }),
			"evaluate: a table is an object, described");
		reply = evaluate(f, c, "gui:find('Frame.Button')");
		if (!CHECK(at(reply, "/result/result") == json({ { "type", "object" }, { "description", "Button Frame.Button" } }),
				"evaluate: a window is an object: its type and path"))
			dump({ reply });
		CHECK(at(evaluate(f, c, "print"), "/result/result/type") == "function", "evaluate: a function");
		CHECK(at(evaluate(f, c, "'a\\255'"), "/result/result/value") == std::string("a") + kReplacement,
			"evaluate: a string that is not UTF-8 gets U+FFFD");
		CHECK(isError(f.call(c, "Runtime.evaluate"), -32602), "evaluate: no expression");
	}

	// A failure is a result with exceptionDetails, Luau's message in both.
	void test_evaluate_exception()
	{
		Fixture f;
		const int c = f.devtools.openLoopback();
		json reply = evaluate(f, c, "error('boom', 0)");
		const json expected = json::parse(R"({"result":{"type":"object","subtype":"error","description":"boom"},
			"exceptionDetails":{"exceptionId":1,"text":"boom","lineNumber":0,"columnNumber":0}})");
		if (!CHECK(at(reply, "/result") == expected, "exception: error('boom', 0) gives Luau's message"))
			dump({ reply });
		reply = evaluate(f, c, "nosuch.field");
		const std::string text = textAt(reply, "/result/exceptionDetails/text");
		if (!CHECK(at(reply, "/result/exceptionDetails/exceptionId") == 2 && text.find("console:1:") == 0 &&
					textAt(reply, "/result/result/description") == text,
				"exception: the next one is 2, its message names the console's chunk"))
			dump({ reply });
		reply = evaluate(f, c, "1 +");
		CHECK(at(reply, "/result/result/subtype") == "error" && !textAt(reply, "/result/exceptionDetails/text").empty(),
			"exception: what does not compile");
		const int other = f.devtools.openLoopback();
		CHECK(at(evaluate(f, other, "error('x')"), "/result/exceptionDetails/exceptionId") == 1, "exception: each connection counts its own");
	}

	// The Console evaluates what one types to preview it, with
	// throwOnSideEffect: gamegui runs none of it.
	void test_evaluate_side_effect_preview_not_run()
	{
		Fixture f;
		const int c = f.devtools.openLoopback();
		json reply = evaluate(f, c, "x = 7", { { "throwOnSideEffect", true }, { "timeout", 500 } });
		const json expected = json::parse(R"({"result":{"type":"undefined"},"exceptionDetails":{"exceptionId":1,
			"text":"EvalError: Possible side-effect in debug-evaluate","lineNumber":0,"columnNumber":0}})");
		if (!CHECK(at(reply, "/result") == expected, "preview: x = 7 with throwOnSideEffect gives the EvalError"))
			dump({ reply });
		CHECK(at(evaluate(f, c, "x"), "/result/result") == json({ { "type", "undefined" } }), "preview: and x was never set");
		CHECK(at(evaluate(f, c, "1 + 1", { { "throwOnSideEffect", false } }), "/result/result/value") == 2, "preview: false runs it");
		CHECK(isError(evaluate(f, c, "1", { { "throwOnSideEffect", "yes" } }), -32602), "preview: a flag that is no boolean");
	}

	// print reaches the Console once, as consoleAPICalled, from the Console
	// or from any script; an event handler's error reaches it as a log
	// entry.
	void test_console_api_called_on_print()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		f.system.getScriptSystem().setPrintEcho(false);
		const int c = f.devtools.openLoopback();
		const int logOnly = f.devtools.openLoopback();
		std::vector<json> events;
		json reply = f.call(c, "Runtime.enable", json::object(), &events);
		const json context = {
			{ "id", 1 },
			{ "origin", "gamegui://gamegui" },
			{ "name", "Luau" },
			{ "uniqueId", "gamegui-luau" },
			{ "auxData", { { "isDefault", true }, { "type", "default" }, { "frameId", "0" } } },
		};
		if (!CHECK(isEmptyResult(reply) && events.size() == 1 && at(events[0], "/method") == "Runtime.executionContextCreated" &&
					at(events[0], "/params/context") == context,
				"console: Runtime.enable announces the one context, Luau, in frame 0"))
			dump(events);
		f.call(logOnly, "Log.enable");

		events.clear();
		reply = f.call(c, "Runtime.evaluate", { { "expression", "print('hello', 1)" } }, &events);
		const json args = json::array({ { { "type", "string" }, { "value", "hello\t1" } } });
		if (!CHECK(events.size() == 1 && at(events[0], "/method") == "Runtime.consoleAPICalled" &&
					at(events[0], "/params/type") == "log" && at(events[0], "/params/args") == args &&
					at(events[0], "/params/executionContextId") == 1 && at(events[0], "/params/timestamp").is_number() &&
					at(reply, "/result/result/type") == "undefined",
				"console: print's line as consoleAPICalled, before the reply"))
			dump(events);
		CHECK(f.take(logOnly).empty(), "console: and not as a log entry");

		gui::WindowBase* btn = f.system.find("Root.Btn");
		gui::Target target;
		target.window = btn;
		btn->addScriptEventHandler("On_Clicked", "print('clicked')");
		f.devtools.automation().click(target);
		std::vector<json> got = f.take(c);
		CHECK(got.size() == 1 && at(got[0], "/params/args/0/value") == "clicked", "console: a handler's print too");

		// an error in a handler is logged, once, as an error entry
		f.log.quietErrors = true;
		f.call(c, "Log.enable");
		btn->addScriptEventHandler("On_Clicked", "error('broken handler')");
		f.devtools.automation().click(target);
		got = f.take(c);
		bool logged = false;
		for (const json& m : got)
			logged = logged || (at(m, "/params/entry/level") == "error" && textAt(m, "/params/entry/text").find("broken handler") != std::string::npos);
		if (!CHECK(logged && named(got, "Runtime.consoleAPICalled").empty() && named(got, "Log.entryAdded").size() == got.size(),
				"console: a handler's error is a Log.entryAdded error, and no consoleAPICalled"))
			dump(got);
		f.log.errors.clear();

		f.call(c, "Runtime.disable");
		events.clear();
		reply = f.call(c, "Runtime.evaluate", { { "expression", "print('unheard')" } }, &events);
		CHECK(at(reply, "/result/result/type") == "undefined" && events.empty(), "console: Runtime.disable ends it");
	}

	// What was logged, and printed, before a connection enabled Log, or
	// Runtime, reaches it then, as Chrome replays its console: the lines
	// of the start that came before the frontend.
	void test_console_replays_earlier_lines()
	{
		Fixture f;
		f.system.getScriptSystem().setPrintEcho(false);
		f.system.logEvent(gui::log::system, "before anyone");
		CHECK(f.system.getScriptSystem().ExecuteString("print('printed before')"), "replay: the script runs");

		const int c = f.devtools.openLoopback();
		std::vector<json> events;
		json reply = f.call(c, "Log.enable", json::object(), &events);
		std::vector<json> entries = named(events, "Log.entryAdded");
		bool found = false;
		for (const json& m : entries)
			found = found || (at(m, "/params/entry/text") == "before anyone" && at(m, "/params/entry/level") == "info");
		if (!CHECK(isEmptyResult(reply) && found, "replay: Log.enable sends what was logged before"))
			dump(events);

		events.clear();
		f.call(c, "Log.enable", json::object(), &events);
		CHECK(events.empty(), "replay: a second Log.enable sends nothing again");

		events.clear();
		reply = f.call(c, "Runtime.enable", json::object(), &events);
		if (!CHECK(events.size() == 2 && at(events[0], "/method") == "Runtime.executionContextCreated" &&
					at(events[1], "/method") == "Runtime.consoleAPICalled" &&
					at(events[1], "/params/args/0/value") == "printed before" && at(events[1], "/params/executionContextId") == 1,
				"replay: Runtime.enable sends the context, then what was printed before"))
			dump(events);

		// the Console's clear button: Log.clear and
		// Runtime.discardConsoleEntries forget them, for later connections
		f.call(c, "Log.clear");
		f.call(c, "Runtime.discardConsoleEntries");
		const int later = f.devtools.openLoopback();
		events.clear();
		f.call(later, "Log.enable", json::object(), &events);
		f.call(later, "Runtime.enable", json::object(), &events);
		if (!CHECK(named(events, "Log.entryAdded").empty() && named(events, "Runtime.consoleAPICalled").empty(),
				"replay: nothing after the clear"))
			dump(events);

		// it keeps the last lines alone
		for (int i = 0; i < 1500; ++i)
			f.system.logEvent(gui::log::message, "line " + std::to_string(i));
		f.take(c);
		f.take(later);
		const int third = f.devtools.openLoopback();
		events.clear();
		f.call(third, "Log.enable", json::object(), &events);
		entries = named(events, "Log.entryAdded");
		CHECK(entries.size() == 1000 && at(entries.front(), "/params/entry/text") == "line 500" &&
				at(entries.back(), "/params/entry/text") == "line 1499",
			"replay: the last 1000 entries, oldest first");

		// and no more than 8 MiB of them: 20 lines of 1 MiB leave 7, and a
		// line over the 8 MiB is not kept and drops nothing
		f.system.getScriptSystem().setPrintEcho(false);
		f.call(third, "Log.clear");
		f.call(third, "Log.disable");
		f.call(c, "Log.disable");
		f.call(later, "Log.disable");
		const std::string big(1024 * 1024, 'x');
		for (int i = 0; i < 20; ++i)
			f.system.logEvent(gui::log::message, std::to_string(i) + " " + big);
		f.system.logEvent(gui::log::message, std::string(9 * 1024 * 1024, 'y'));
		const int fourth = f.devtools.openLoopback();
		events.clear();
		f.call(fourth, "Log.enable", json::object(), &events);
		entries = named(events, "Log.entryAdded");
		const auto starts = [&entries](size_t i, const std::string& with) {
			return i < entries.size() &&
				at(entries[i], "/params/entry/text").get<std::string>().compare(0, with.size(), with) == 0;
		};
		CHECK(entries.size() == 7 && starts(0, "13 ") && starts(6, "19 "), "replay: at most 8 MiB of lines, the newest");
	}

	// CSS.forcePseudoState: the :hov box's states, forced on the window
	// for the style engine alone; each connection's own, dropped when it
	// closes.
	void test_css_force_pseudo_state()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::WindowBase* btn = f.system.find("Root.Btn");
		if (!CHECK(btn != nullptr, "force: the button"))
			return;
		const int id = f.devtools.automation().nodeId(*btn);
		const int a = f.devtools.openLoopback();
		const int b = f.devtools.openLoopback();
		auto force = [&](int conn, const json& classes) {
			return f.call(conn, "CSS.forcePseudoState", { { "nodeId", id }, { "forcedPseudoClasses", classes } });
		};
		using gui::State::Hovered;
		using gui::State::Pressed;
		using gui::State::Focused;
		CHECK(isEmptyResult(force(a, { "hover", "active", "focus" })) && btn->getForcedStates() == (Hovered | Pressed | Focused),
			"force: hover, active and focus");
		CHECK((btn->getStateMask() & (Hovered | Pressed)) == 0, "force: the window's own bits stay");
		force(a, { "focus-visible" });
		CHECK(btn->getForcedStates() == Focused, "force: focus-visible is focused, and the list replaces the last");
		force(a, { "checked", "disabled" });
		CHECK(btn->getForcedStates() == (gui::State::Checked | gui::State::Disabled), "force: checked and disabled");
		CHECK(isEmptyResult(force(a, { "visited" })) && btn->getForcedStates() == 0, "force: a state gamegui has not is ignored");
		CHECK(isError(f.call(a, "CSS.forcePseudoState", { { "nodeId", id }, { "forcedPseudoClasses", "hover" } }), -32602),
			"force: the list must be a list");

		force(a, { "hover" });
		force(b, { "active" });
		CHECK(btn->getForcedStates() == (Hovered | Pressed), "force: two connections, the union");
		f.devtools.closeLoopback(a);
		f.devtools.update();
		CHECK(btn->getForcedStates() == Pressed, "force: a closes, its hover goes");
		f.devtools.closeLoopback(b);
		f.devtools.update();
		CHECK(btn->getForcedStates() == 0, "force: b closes, nothing forced");
	}

	// Runtime.evaluate with an objectGroup hands out tables and windows as
	// objects the Console expands (Runtime.getProperties), until released.
	// Review fixes: one expand shares one budget, a window is itself (the
	// root has no path), and ids from before a script reset are gone.
	void test_console_objects_review()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		const int c = f.devtools.openLoopback();
		f.call(c, "Runtime.enable");
		auto eval = [&](const char* source) {
			return f.call(c, "Runtime.evaluate", { { "expression", source }, { "objectGroup", "console" } });
		};

		json reply = eval("local p = newproxy(true) getmetatable(p).__tostring = function() while true do end end "
						  "local t = {} for i = 1, 4 do t[i] = {p} end return t");
		const std::string loops = textAt(reply, "/result/result/objectId");
		const auto started = std::chrono::steady_clock::now();
		reply = f.call(c, "Runtime.getProperties", { { "objectId", loops } });
		const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
		CHECK(at(reply, "/result/result").size() == 4 && took < 3.5, "objects: four nested previews share one budget");

		const int rootId = f.devtools.automation().nodeId(f.system.getRootWindow());
		reply = eval("gui:getRootWindow()");
		CHECK(textAt(reply, "/result/result/objectId") == "node:" + std::to_string(rootId), "objects: the root window is its node");

		reply = eval("{a = 1}");
		const std::string before = textAt(reply, "/result/result/objectId");
		f.system.reset(false, true);
		// enough new values that one takes the old one's registry number
		for (int i = 0; i < 64; ++i)
			eval("{z = 9}");
		reply = f.call(c, "Runtime.getProperties", { { "objectId", before } });
		CHECK(isError(reply, -32000), "objects: an id from before the scripts reset is gone");
	}

	void test_console_remote_objects()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::ScriptSystem& scripts = f.system.getScriptSystem();
		const size_t keptBefore = scripts.keptValues();
		const int c = f.devtools.openLoopback();
		f.call(c, "Runtime.enable");
		auto eval = [&](const char* source) {
			return f.call(c, "Runtime.evaluate", { { "expression", source }, { "objectGroup", "console" } });
		};

		json reply = eval("{a = 1, b = {c = 2}}");
		const json table = objectAt(reply, "/result/result");
		const std::string tableId = table.value("objectId", "");
		const json previewProps = json::array({ { { "name", "a" }, { "type", "number" }, { "value", "1" } },
			{ { "name", "b" }, { "type", "object" }, { "value", "table (1 entry)" } } });
		if (!CHECK(table.value("type", "") == "object" && tableId.compare(0, 4, "lua:") == 0 &&
					at(table, "/preview/properties") == previewProps && at(table, "/preview/overflow") == false,
				"objects: a table is an object with an id and a preview"))
			printf("%s\n", reply.dump().c_str());

		reply = f.call(c, "Runtime.getProperties", { { "objectId", tableId }, { "ownProperties", true } });
		const json props = at(reply, "/result/result");
		std::string bId;
		if (CHECK(props.is_array() && props.size() == 2 && at(props[0], "/name") == "a" && at(props[0], "/value/value") == 1 &&
					at(props[1], "/name") == "b",
				"objects: getProperties lists a and b"))
			bId = textAt(props[1], "/value/objectId");
		reply = f.call(c, "Runtime.getProperties", { { "objectId", bId } });
		CHECK(at(reply, "/result/result/0/name") == "c" && at(reply, "/result/result/0/value/value") == 2, "objects: b expands to c");
		reply = f.call(c, "Runtime.getProperties", { { "objectId", tableId }, { "accessorPropertiesOnly", true } });
		CHECK(at(reply, "/result/result") == json::array(), "objects: no accessors");

		// a window is its node
		gui::WindowBase* btn = f.system.find("Root.Btn");
		const int btnId = f.devtools.automation().nodeId(*btn);
		reply = eval("gui:find('Root.Btn')");
		const json wnd = objectAt(reply, "/result/result");
		CHECK(wnd.value("objectId", "") == "node:" + std::to_string(btnId) && wnd.value("className", "") == btn->getType(),
			"objects: a window's id is its node's");
		reply = f.call(c, "Runtime.getProperties", { { "objectId", "node:" + std::to_string(btnId) } });
		bool hasText = false;
		for (const json& p : objectAt(reply, "/result").value("result", json::array()))
			hasText = hasText || p.value("name", "") == "Text";
		CHECK(hasText, "objects: a window lists its properties");
		const int rootId = f.devtools.automation().nodeId(f.system.getRootWindow());
		reply = f.call(c, "Runtime.getProperties", { { "objectId", "node:" + std::to_string(rootId) } });
		std::string childrenId;
		for (const json& p : objectAt(reply, "/result").value("result", json::array()))
			if (p.value("name", "") == "children")
				childrenId = textAt(p, "/value/objectId");
		reply = f.call(c, "Runtime.getProperties", { { "objectId", childrenId } });
		CHECK(!childrenId.empty() && at(reply, "/result/result/0/value/objectId").is_string(), "objects: and its children");

		for (const std::string& prefix : { std::string("node:"), std::string("children:") })
		{
			for (const std::string& suffix : { std::to_string(rootId) + "abc", "+" + std::to_string(rootId), " " + std::to_string(rootId),
					 std::string("0"), std::string("-1"), std::string("99999999999999999999999"), std::string() })
				CHECK(isError(f.call(c, "Runtime.getProperties", { { "objectId", prefix + suffix } }), -32000),
					"objects: malformed window ids never resolve to live nodes");
		}

		// gone
		btn->getParentConst()->remove(btn->ptr());
		CHECK(isError(f.call(c, "Runtime.getProperties", { { "objectId", "node:" + std::to_string(btnId) } }), -32000),
			"objects: a destroyed window's object is gone");
		CHECK(isEmptyResult(f.call(c, "Runtime.releaseObjectGroup", { { "objectGroup", "console" } })), "objects: the group goes");
		CHECK(isError(f.call(c, "Runtime.getProperties", { { "objectId", tableId } }), -32000), "objects: its table too");
		CHECK(isError(f.call(c, "Runtime.getProperties", { { "objectId", "lua:999999" } }), -32000), "objects: an unknown id");

		eval("{1}");
		const json kept = objectAt(eval("{2}"), "/result/result");
		CHECK(isEmptyResult(f.call(c, "Runtime.releaseObject", { { "objectId", kept.value("objectId", "") } })), "objects: release one");
		f.devtools.closeLoopback(c);
		f.devtools.update();
		CHECK(scripts.keptValues() == keptBefore, "objects: the connection closed, nothing stays kept");
	}

	void test_console_object_limits()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		const int c = f.devtools.openLoopback();
		auto eval = [&](const char* source) {
			return f.call(c, "Runtime.evaluate", { { "expression", source }, { "objectGroup", "console" } });
		};
		auto expand = [&](const std::string& id) {
			return f.call(c, "Runtime.getProperties", { { "objectId", id } });
		};
		auto release = [&](const std::string& id) {
			return f.call(c, "Runtime.releaseObject", { { "objectId", id } });
		};

		const auto first = textAt(eval("{first = 1}"), "/result/result/objectId");
		CHECK(isEmptyResult(release(first)), "objects: release the first table");
		const auto second = textAt(eval("{second = 2}"), "/result/result/objectId");
		CHECK(!first.empty() && !second.empty() && first != second && isError(expand(first), -32000),
			"objects: a released id stays gone after evaluating a new table");
		CHECK(isEmptyResult(release(first)) && at(expand(second), "/result/result/0/name") == "second",
			"objects: releasing the old id again leaves the new table alone");

		const auto preview = eval("previewCalls = 0; local p = newproxy(true); "
								  "getmetatable(p).__tostring = function() previewCalls += 1; return 'value' end; "
								  "return {p, p, p, p, p, p, p}");
		CHECK(at(preview, "/result/result/preview/properties").size() == 5 && at(preview, "/result/result/preview/overflow") == true && at(eval("previewCalls"), "/result/result/value") == 5,
			"objects: only the five visible preview values are described");

		const auto cyclic = textAt(eval("local t = {} for i = 1, 8000 do t[i] = t end return t"), "/result/result/objectId");
		if (!CHECK(!cyclic.empty(), "objects: the cyclic table is expandable"))
			return;
		const auto started = std::chrono::steady_clock::now();
		const auto fields = at(expand(cyclic), "/result/result");
		const auto took = std::chrono::steady_clock::now() - started;
		CHECK(fields.is_array() && fields.size() == 500 && at(fields[0], "/name") == "1" && took < std::chrono::seconds(4),
			"objects: the first 500 fields of a large cyclic table expand within a bounded time");
	}

	// Log.entryAdded's level for each gui::log level, from the host and
	// from a script.
	void test_log_entry_added_levels()
	{
		Fixture f;
		f.log.quietErrors = true;
		const int c = f.devtools.openLoopback();
		f.call(c, "Log.enable");
		const std::pair<gui::log::level, const char*> levels[] = {
			{ gui::log::system, "info" }, { gui::log::message, "info" }, { gui::log::warning, "warning" },
			{ gui::log::error, "error" }, { gui::log::critical, "error" },
		};
		for (const auto& l : levels)
		{
			f.system.logEvent(l.first, std::string("at ") + l.second);
			const std::vector<json> got = f.take(c);
			const json entry = got.size() == 1 ? objectAt(got[0], "/params/entry") : json::object();
			CHECK(at(got.empty() ? json() : got[0], "/method") == "Log.entryAdded" && entry.value("level", "") == l.second &&
					entry.value("text", "") == std::string("at ") + l.second && entry.value("source", "") == "other" &&
					at(entry, "/timestamp").is_number(),
				(std::string("log: ") + l.second).c_str());
		}
		CHECK(f.system.getScriptSystem().ExecuteString("log:warn('careful')"), "log: the script runs");
		const std::vector<json> got = f.take(c);
		CHECK(got.size() == 1 && at(got[0], "/params/entry/level") == "warning" && at(got[0], "/params/entry/text") == "careful",
			"log: a script's log:warn is a warning");
		CHECK(isEmptyResult(f.call(c, "Log.clear")), "log: Log.clear");
		f.call(c, "Log.disable");
		f.system.logEvent(gui::log::message, "unheard");
		CHECK(f.take(c).empty(), "log: Log.disable ends it");
		f.log.errors.clear();
	}

	// The middle of wnd's box, in GUI units.
	json centreOf(Fixture& f, gui::WindowBase& wnd)
	{
		const gui::Rect box = f.devtools.automation().screenBox(wnd);
		return { { "x", box.m_left + box.getWidth() / 2 }, { "y", box.m_top + box.getHeight() / 2 } };
	}

	void test_disconnect_cancels_mouse_capture()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		auto* button = f.system.find("Root.Btn");
		auto* edit = f.system.find("Root.Edit");
		auto* clicks = dynamic_cast<gui::Label*>(f.system.find("Root.Clicks"));
		if (!CHECK(button && edit && clicks, "disconnect: input layout"))
			return;
		const int a = f.devtools.openLoopback();
		const int b = f.devtools.openLoopback();
		json press = centreOf(f, *button);
		press.update({ { "type", "mousePressed" }, { "button", "left" } });
		f.call(a, "Input.dispatchMouseEvent", press);
		CHECK(f.system.getCaptureWindow() == button, "disconnect: the button holds capture");
		f.devtools.closeLoopback(a);
		f.devtools.update();
		CHECK(!f.system.getCaptureWindow() && clicks->getText() == "0", "disconnect: capture ends without a click");
		f.call(b, "GameGUI.click", { { "selector", "path:Root.Edit" } });
		CHECK(f.system.getWindowWithFocus() == edit, "disconnect: the next client's first click reaches its target");

		const int c = f.devtools.openLoopback();
		const json event = { { "type", "mousePressed" }, { "button", "left" }, { "x", 5 }, { "y", 5 } };
		f.call(b, "DOM.dispatchMouseEvent", { { "nodeId", f.id("Root.Btn") }, { "event", event } });
		CHECK(f.system.getCaptureWindow() == button, "disconnect: DOM press captured");
		f.call(c, "Input.dispatchMouseEvent", press);
		f.devtools.closeLoopback(b);
		f.devtools.update();
		CHECK(f.system.getCaptureWindow() == button, "disconnect: a newer press on the same button keeps its capture");
		press["type"] = "mouseReleased";
		f.call(c, "Input.dispatchMouseEvent", press);
		CHECK(clicks->getText() == "1", "disconnect: the surviving client completes its click");
		press["type"] = "mousePressed";
		f.call(c, "Input.dispatchMouseEvent", press);
		f.system.queryCaptureInput(edit);
		f.devtools.closeLoopback(c);
		f.devtools.update();
		CHECK(f.system.getCaptureWindow() == edit, "disconnect: the host keeps its own capture");
		f.system.queryCaptureInput(nullptr);

		const int d = f.devtools.openLoopback();
		f.call(d, "DOM.dispatchMouseEvent", { { "nodeId", f.id("Root.Btn") }, { "event", event } });
		f.devtools.closeLoopback(d);
		f.devtools.update();
		CHECK(!f.system.isInputCaptured() && clicks->getText() == "1", "disconnect: a DOM press is canceled without clicking");
	}

	void test_drag_cancellation()
	{
		enum class End
		{
			DisconnectBeforeMove,
			DisconnectDuringDrag,
			DestroyDuringDrag,
			Drop
		};
		for (End end : { End::DisconnectBeforeMove, End::DisconnectDuringDrag, End::DestroyDuringDrag, End::Drop })
		{
			Fixture f;
			if (!f.load("automation/input.xml"))
				return;
			auto* source = f.system.find("Root.Doubles");
			auto* target = dynamic_cast<gui::Label*>(f.system.find("Root.Edit"));
			auto* clicks = dynamic_cast<gui::Label*>(f.system.find("Root.Clicks"));
			if (!CHECK(source && target && clicks, "drag: source, target and click counter"))
				return;
			source->setDraggable(true);
			source->addScriptEventHandler("On_DragStarted", "eventArgs.handled = true");
			source->addScriptEventHandler("On_DragStopped", "eventArgs.handled = true");
			target->setAcceptDrop(true);
			target->addScriptEventHandler("On_DragDropped", "this.text = 'dropped'");

			const int owner = f.devtools.openLoopback();
			const int other = f.devtools.openLoopback();
			auto mouse = [&](int conn, const char* type, gui::WindowBase& window) {
				json params = centreOf(f, window);
				params.update({ { "type", type }, { "button", "left" } });
				CHECK(isEmptyResult(f.call(conn, "Input.dispatchMouseEvent", params)), "drag: mouse event accepted");
			};
			mouse(owner, "mousePressed", *source);
			auto* drag = f.system.getDragContainer();
			CHECK(!drag->getVisible(), "drag: the press alone only arms a drag");
			if (end != End::DisconnectBeforeMove)
			{
				mouse(owner, "mouseMoved", *target);
				CHECK(drag->getVisible(), "drag: moving to the target starts a drag");
			}
			if (end == End::Drop)
			{
				// Prove that a normal drop at these coordinates reaches the target.
				CHECK(f.system.stopDrag() && target->getText() == "dropped", "drag: a completed drag delivers the drop");
				mouse(owner, "mouseReleased", *target);
				continue;
			}
			if (end == End::DestroyDuringDrag)
			{
				const auto weak = source->weak_from_this();
				source->getParentConst()->remove(source->ptr());
				CHECK(weak.expired(), "drag: the subject was destroyed");
			}
			else
			{
				f.devtools.closeLoopback(owner);
				f.devtools.update();
			}
			mouse(other, "mouseMoved", *target);
			CHECK(!drag->getVisible() && !f.system.isInputCaptured(), "drag: cancellation leaves the next client free to move");
			CHECK(f.system.stopDrag() && target->getText().empty(), "drag: a late stop cannot drop a canceled drag");
			f.call(other, "GameGUI.click", { { "selector", "path:Root.Btn" } });
			CHECK(clicks->getText() == "1", "drag: the next client can click once");
		}
	}

	void test_destroy_captured_button()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		auto* button = f.system.find("Root.Btn");
		auto* edit = f.system.find("Root.Edit");
		auto* clicks = dynamic_cast<gui::Label*>(f.system.find("Root.Clicks"));
		if (!CHECK(button && edit && clicks, "capture: input layout"))
			return;
		const int owner = f.devtools.openLoopback();
		json press = centreOf(f, *button);
		press.update({ { "type", "mousePressed" }, { "button", "left" } });
		f.call(owner, "Input.dispatchMouseEvent", press);
		CHECK(f.system.getCaptureWindow() == button, "capture: the button owns the press");
		const auto weak = button->weak_from_this();
		button->getParentConst()->remove(button->ptr());
		CHECK(weak.expired() && !f.system.isInputCaptured(), "capture: destroying the button releases capture");
		f.devtools.closeLoopback(owner);
		f.devtools.update();
		const int other = f.devtools.openLoopback();
		f.call(other, "GameGUI.click", { { "selector", "path:Root.Edit" } });
		CHECK(f.system.getWindowWithFocus() == edit && clicks->getText() == "0", "capture: the next click reaches only the edit box");
	}

	// Input.dispatchMouseEvent: point input in GUI units; clickCount 2 is
	// a double click; modifiers are held around the event.
	void test_input_mouse_click()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::Label* clicks = dynamic_cast<gui::Label*>(f.system.find("Root.Clicks"));
		gui::Label* doubles = dynamic_cast<gui::Label*>(f.system.find("Root.Doubles"));
		gui::WindowBase* btn = f.system.find("Root.Btn");
		if (!CHECK(clicks && doubles && btn, "mouse: the layout"))
			return;
		const json centre = centreOf(f, *btn);
		const int c = f.devtools.openLoopback();
		auto mouse = [&](const char* type, const json& more = json::object()) {
			json params = { { "type", type }, { "button", "left" }, { "clickCount", 1 } };
			params.update(centre);
			params.update(more);
			return f.call(c, "Input.dispatchMouseEvent", params);
		};
		json reply = mouse("mousePressed");
		CHECK(isEmptyResult(reply) && isEmptyResult(mouse("mouseReleased")) && clicks->getText() == "1",
			"mouse: pressed and released at the button's centre click it");
		mouse("mousePressed");
		mouse("mouseReleased");
		mouse("mousePressed", { { "clickCount", 2 } });
		mouse("mouseReleased", { { "clickCount", 2 } });
		CHECK(doubles->getText() == "1", "mouse: the second press with clickCount 2 is a double click");
		CHECK(isEmptyResult(mouse("mouseMoved", { { "button", "none" }, { "x", 1 }, { "y", 1 } })), "mouse: a move");

		// the wheel over the pane: deltaY above 0 scrolls down
		gui::WindowBase* page = f.system.find("Root.Pane.Page");
		const float top = page->getArea().m_top;
		json wheel = centreOf(f, *f.system.find("Root.Pane"));
		wheel.update({ { "type", "mouseWheel" }, { "deltaX", 0 }, { "deltaY", 100 } });
		CHECK(isEmptyResult(f.call(c, "Input.dispatchMouseEvent", wheel)) && page->getArea().m_top < top, "mouse: the wheel scrolls the pane");
		wheel.update({ { "deltaX", 100 }, { "deltaY", 0 } });
		CHECK(isError(f.call(c, "Input.dispatchMouseEvent", wheel), -32602), "mouse: no wheel to the side");

		// each modifier held while the click lands, none after
		btn->addScriptEventHandler("On_Clicked",
			"local s = '' "
			"if gui:isSysKeyPressed(16) then s = s .. 'alt ' end "
			"if gui:isSysKeyPressed(4) then s = s .. 'ctrl ' end "
			"if gui:isSysKeyPressed(64) then s = s .. 'meta ' end "
			"if gui:isSysKeyPressed(1) then s = s .. 'shift' end "
			"gui:find('Root.Clicks').text = s");
		const unsigned all = gui::SHIFT | gui::CONTROL | gui::MENU | gui::WIN;
		mouse("mousePressed", { { "modifiers", 15 } });
		mouse("mouseReleased", { { "modifiers", 15 } });
		CHECK(clicks->getText() == "alt ctrl meta shift" && !f.system.isSysKeyPressed(all),
			"mouse: modifiers 15 are Alt, Ctrl, Meta and Shift, held around the event and released after");
		mouse("mousePressed", { { "modifiers", 8 } });
		mouse("mouseReleased", { { "modifiers", 8 } });
		CHECK(clicks->getText() == "shift", "mouse: modifiers 8 is Shift");

		// a modifier the client holds stays held
		f.call(c, "Input.dispatchKeyEvent", { { "type", "rawKeyDown" }, { "windowsVirtualKeyCode", 16 }, { "modifiers", 8 } });
		mouse("mousePressed", { { "modifiers", 8 } });
		mouse("mouseReleased", { { "modifiers", 8 } });
		CHECK(clicks->getText() == "shift" && f.system.isSysKeyPressed(gui::SHIFT), "mouse: a Shift held before stays held after");
		f.call(c, "Input.dispatchKeyEvent", { { "type", "keyUp" }, { "windowsVirtualKeyCode", 16 } });
		CHECK(!f.system.isSysKeyPressed(gui::SHIFT), "mouse: and goes up with its keyUp");

		// an event that fails still releases its modifiers
		const gui::Size original = f.renderer.getOriginalSize();
		f.renderer.setOriginalSize(gui::Size(0.f, 0.f));
		reply = mouse("mousePressed", { { "modifiers", 8 } });
		f.renderer.setOriginalSize(original);
		if (!CHECK(isError(reply, -32000) && !f.system.isSysKeyPressed(all), "mouse: a refused event, its modifiers released"))
			dump({ reply });

		CHECK(isError(mouse("mouseClicked"), -32602), "mouse: an unknown type");
		CHECK(isError(mouse("mousePressed", { { "button", "none" } }), -32602), "mouse: a press needs a button");
		CHECK(isError(mouse("mousePressed", { { "modifiers", 16 } }), -32602), "mouse: modifiers past 15");
		CHECK(isError(f.call(c, "Input.dispatchMouseEvent", { { "type", "mouseMoved" }, { "x", 1 } }), -32602), "mouse: no y");
		CHECK(isError(mouse("mousePressed", { { "x", "left" } }), -32602), "mouse: an x that is no number");
	}

	// Input.dispatchKeyEvent goes where the focus is: keyDown with text
	// types the text, rawKeyDown does not, char types alone; insertText and
	// imeSetComposition as an input method sends them.
	void test_input_key_and_text()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::Label* edit = dynamic_cast<gui::Label*>(f.system.find("Root.Edit"));
		if (!CHECK(edit != nullptr, "keys: the edit box"))
			return;
		f.system.find("Root.Edit")->setInputFocus(true);
		const int c = f.devtools.openLoopback();
		auto key = [&](const json& params) { return f.call(c, "Input.dispatchKeyEvent", params); };
		auto insert = [&](const std::string& text) { return f.call(c, "Input.insertText", { { "text", text } }); };

		CHECK(isEmptyResult(insert("ab")) && edit->getText() == "ab", "keys: insertText types ab");
		CHECK(isEmptyResult(key({ { "type", "keyDown" }, { "windowsVirtualKeyCode", 8 } })) && edit->getText() == "a",
			"keys: keyDown 8 (Backspace) deletes");
		CHECK(isEmptyResult(key({ { "type", "keyUp" }, { "windowsVirtualKeyCode", 8 } })) && edit->getText() == "a", "keys: keyUp 8");
		CHECK(isEmptyResult(insert("x")) && edit->getText() == "ax", "keys: insertText x appends");
		key({ { "type", "keyDown" }, { "windowsVirtualKeyCode", 67 }, { "text", "c" } });
		key({ { "type", "keyUp" }, { "windowsVirtualKeyCode", 67 } });
		CHECK(edit->getText() == "axc", "keys: keyDown with text types it");
		key({ { "type", "rawKeyDown" }, { "windowsVirtualKeyCode", 68 }, { "text", "d" } });
		key({ { "type", "keyUp" }, { "windowsVirtualKeyCode", 68 } });
		CHECK(edit->getText() == "axc", "keys: rawKeyDown types nothing");
		CHECK(isEmptyResult(key({ { "type", "char" }, { "text", "e" } })) && edit->getText() == "axce", "keys: char types its text");
		key({ { "type", "keyDown" }, { "windowsVirtualKeyCode", 13 }, { "text", "\r" } });
		key({ { "type", "keyUp" }, { "windowsVirtualKeyCode", 13 } });
		CHECK(edit->getText() == "axce", "keys: Enter's text \\r is no character typed: the key does its work");

		// a modifier's own key down with its bit set leaves it held
		key({ { "type", "rawKeyDown" }, { "windowsVirtualKeyCode", 17 }, { "modifiers", 2 } });
		CHECK(f.system.isSysKeyPressed(gui::CONTROL), "keys: Control down, with its own bit, stays down");
		key({ { "type", "keyUp" }, { "windowsVirtualKeyCode", 17 } });
		CHECK(!f.system.isSysKeyPressed(gui::CONTROL), "keys: and comes up");
		key({ { "type", "keyDown" }, { "windowsVirtualKeyCode", 70 }, { "modifiers", 8 } });
		CHECK(!f.system.isSysKeyPressed(gui::SHIFT), "keys: a key with Shift held: Shift released after");

		CHECK(isEmptyResult(f.call(c, "Input.imeSetComposition", { { "text", "ni" }, { "selectionStart", 2 }, { "selectionEnd", 2 } })) &&
				edit->getText() == "axce",
			"keys: imeSetComposition composes, the text stays");
		CHECK(isEmptyResult(insert("\xE4\xBD\xA0")) && edit->getText() == "axce\xE4\xBD\xA0", "keys: insertText commits");

		CHECK(isError(key({ { "type", "keyPress" }, { "windowsVirtualKeyCode", 65 } }), -32602), "keys: an unknown type");
		CHECK(isError(key({ { "type", "keyDown" }, { "windowsVirtualKeyCode", 256 } }), -32602), "keys: a key code past 255");
		CHECK(isError(key({ { "type", "keyDown" }, { "windowsVirtualKeyCode", 65 }, { "modifiers", -1 } }), -32602),
			"keys: modifiers below 0");
		CHECK(isError(f.call(c, "Input.insertText"), -32602), "keys: insertText needs text");
		CHECK(isError(f.call(c, "Input.imeSetComposition", { { "text", 5 } }), -32602), "keys: composition text is a string");
		CHECK(edit->getText() == "axce\xE4\xBD\xA0", "keys: refused events typed nothing");

		// a connection that closes with a key down lets it go
		const int d = f.devtools.openLoopback();
		f.call(d, "Input.dispatchKeyEvent", { { "type", "rawKeyDown" }, { "windowsVirtualKeyCode", 16 } });
		CHECK(f.system.isSysKeyPressed(gui::SHIFT), "keys: Shift down for a connection");
		f.devtools.closeLoopback(d);
		f.devtools.update();
		CHECK(!f.system.isSysKeyPressed(gui::SHIFT), "keys: the keys a closed connection held go up");

		// and so do those it sent down through DOM.dispatchKeyEvent
		const int e = f.devtools.openLoopback();
		const json shift = { { "type", "keyPressed" }, { "keyCode", 16 } };
		CHECK(isEmptyResult(f.call(e, "DOM.dispatchKeyEvent", { { "nodeId", f.id("Root.Edit") }, { "event", shift } })) &&
				f.system.isSysKeyPressed(gui::SHIFT),
			"keys: Shift down through the DOM");
		f.devtools.closeLoopback(e);
		f.devtools.update();
		CHECK(!f.system.isSysKeyPressed(gui::SHIFT), "keys: the DOM's keys go up when the connection closes");
	}

	// Input.dispatchTouchEvent: touchStart and touchMove name the fingers
	// down, touchEnd and touchCancel lift them all; a finger is never left
	// down, not even by a connection that closes.
	void test_input_touch()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::Label* clicks = dynamic_cast<gui::Label*>(f.system.find("Root.Clicks"));
		gui::WindowBase* btn = f.system.find("Root.Btn");
		if (!CHECK(clicks && btn, "touch: the layout"))
			return;
		const json centre = centreOf(f, *btn);
		const int c = f.devtools.openLoopback();
		auto touch = [&](int conn, const char* type, const json& points) {
			return f.call(conn, "Input.dispatchTouchEvent", { { "type", type }, { "touchPoints", points } });
		};
		const json one = json::array({ centre });
		CHECK(isEmptyResult(touch(c, "touchStart", one)) && isEmptyResult(touch(c, "touchEnd", json::array())) && clicks->getText() == "1",
			"touch: a tap on the button clicks it");

		json five = centre;
		five["id"] = 5;
		touch(c, "touchStart", json::array({ five }));
		CHECK(isEmptyResult(touch(c, "touchCancel", json::array())) && clicks->getText() == "1", "touch: a cancelled touch clicks nothing");
		touch(c, "touchStart", one);
		json moved = centre;
		moved["x"] = moved["x"].get<double>() + 2;
		CHECK(isEmptyResult(touch(c, "touchMove", json::array({ moved }))), "touch: a finger moved");
		touch(c, "touchEnd", json::array());
		CHECK(clicks->getText() == "2", "touch: and the finger the cancel lifted lets the next one click");

		// a connection that closes with a finger down lifts it
		const int d = f.devtools.openLoopback();
		json nine = centre;
		nine["id"] = 9;
		touch(d, "touchStart", json::array({ nine }));
		f.devtools.closeLoopback(d);
		f.devtools.update();
		touch(c, "touchStart", one);
		touch(c, "touchEnd", json::array());
		CHECK(clicks->getText() == "3", "touch: the finger of a closed connection is lifted");

		CHECK(isError(touch(c, "touchStart", json::array()), -32602), "touch: touchStart names a finger");
		json twice = centre;
		twice["id"] = 1;
		CHECK(isError(touch(c, "touchStart", json::array({ twice, twice })), -32602), "touch: one point per id");
		CHECK(isError(touch(c, "touchHold", one), -32602), "touch: an unknown type");
		CHECK(isError(touch(c, "touchStart", json::array({ { { "x", 1 } } })), -32602), "touch: a point with no y");
		CHECK(isError(touch(c, "touchStart", json::array({ 7 })), -32602), "touch: a point that is no object");
		touch(c, "touchStart", one);
		touch(c, "touchEnd", json::array());
		CHECK(clicks->getText() == "4", "touch: refused events left no finger down");

		// a touchEnd or touchCancel with params it refuses still takes every
		// finger away, with no click: a refused command does nothing it
		// was asked for
		touch(c, "touchStart", one);
		CHECK(isError(touch(c, "touchEnd", json::array({ 7 })), -32602) && clicks->getText() == "4",
			"touch: a malformed touchEnd takes the finger away, no click");
		touch(c, "touchStart", one);
		touch(c, "touchEnd", json::array());
		CHECK(clicks->getText() == "5", "touch: and the pointer is free for the next finger");
		touch(c, "touchStart", one);
		const json cancel = { { "type", "touchCancel" }, { "touchPoints", json::array() }, { "modifiers", 99 } };
		CHECK(isError(f.call(c, "Input.dispatchTouchEvent", cancel), -32602) && clicks->getText() == "5",
			"touch: a malformed touchCancel takes the finger away");
		touch(c, "touchStart", one);
		touch(c, "touchEnd", json::array());
		CHECK(clicks->getText() == "6", "touch: and the pointer is free again");
	}

	// In lockstep one input event runs one step, the modifier keys around
	// it and the move before a press included: the reply, and the command
	// after it, wait until it ran.
	void test_input_lockstep_holds_reply()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::Label* clicks = dynamic_cast<gui::Label*>(f.system.find("Root.Clicks"));
		gui::WindowBase* btn = f.system.find("Root.Btn");
		if (!CHECK(clicks && btn, "lockstep input: the layout"))
			return;
		gui::Automation& a = f.devtools.automation();
		const int c = f.devtools.openLoopback();
		f.send(c, R"({"id":1,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep"}})");
		const json centre = centreOf(f, *btn);
		json press = { { "type", "mousePressed" }, { "button", "left" }, { "clickCount", 1 }, { "modifiers", 8 } };
		press.update(centre);
		f.devtools.sendLoopback(c, json({ { "id", 2 }, { "method", "Input.dispatchMouseEvent" }, { "params", press } }).dump());
		f.devtools.sendLoopback(c, R"({"id":3,"method":"Foo.bar"})");
		f.devtools.update();
		CHECK(f.take(c).empty() && a.pendingSteps() == 1, "lockstep input: the reply waits for the event's one step, and holds the next command");
		f.frame();
		const std::vector<json> got = f.take(c);
		if (!CHECK(got.size() == 2 && isEmptyResult(got[0]) && got[0]["id"] == 2 && isError(got[1], -32601),
				"lockstep input: once it ran, the reply, then the next command"))
			dump(got);

		// each event moves stepsAsked by exactly one
		int id = 10;
		const auto oneStep = [&](const char* method, const json& params) {
			const uint64_t before = a.stepsAsked();
			f.devtools.sendLoopback(c, json({ { "id", id }, { "method", method }, { "params", params } }).dump());
			f.devtools.update();
			const uint64_t steps = a.stepsAsked() - before;
			for (int i = 0; i < 10 && a.pendingSteps() > 0; ++i)
				f.frame();
			const json reply = replyTo(f.take(c), id++);
			if (!CHECK(steps == 1 && isEmptyResult(reply), (std::string("lockstep input: one step for ") + method + " " + params.dump()).c_str()))
			{
				printf("  steps: %llu\n", static_cast<unsigned long long>(steps));
				dump({ reply });
			}
		};
		press["type"] = "mouseReleased";
		oneStep("Input.dispatchMouseEvent", press);
		json plain = press;
		plain.erase("modifiers");
		plain["type"] = "mousePressed";
		oneStep("Input.dispatchMouseEvent", plain);
		plain["type"] = "mouseReleased";
		oneStep("Input.dispatchMouseEvent", plain);
		CHECK(clicks->getText() == "2" && !f.system.isSysKeyPressed(gui::SHIFT), "lockstep input: both clicks landed, Shift up after them");
		oneStep("Input.dispatchKeyEvent", { { "type", "keyDown" }, { "windowsVirtualKeyCode", 65 }, { "text", "a" }, { "modifiers", 10 } });
		oneStep("Input.dispatchKeyEvent", { { "type", "keyUp" }, { "windowsVirtualKeyCode", 65 }, { "modifiers", 10 } });
		oneStep("Input.insertText", { { "text", "ab" } });
		oneStep("Input.imeSetComposition", { { "text", "" } });
		json finger = centre;
		oneStep("Input.dispatchTouchEvent", { { "type", "touchStart" }, { "touchPoints", json::array({ finger }) } });
		finger["x"] = finger["x"].get<double>() + 1;
		oneStep("Input.dispatchTouchEvent", { { "type", "touchMove" }, { "touchPoints", json::array({ finger }) }, { "modifiers", 8 } });
		oneStep("Input.dispatchTouchEvent", { { "type", "touchEnd" }, { "touchPoints", json::array() } });
		const json box = { { "type", "mousePressed" }, { "button", "left" }, { "x", 1 }, { "y", 1 } };
		oneStep("DOM.dispatchMouseEvent", { { "nodeId", f.id("Root.Btn") }, { "event", box } });
		oneStep("DOM.dispatchKeyEvent", { { "nodeId", f.id("Root.Btn") }, { "event", { { "type", "keyPressed" }, { "keyCode", 65 } } } });
	}

	// A connection that closes in lockstep with keys and a finger down lets
	// them all go in one step, as one event.
	void test_close_releases_keys_in_one_step()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::Label* clicks = dynamic_cast<gui::Label*>(f.system.find("Root.Clicks"));
		if (!CHECK(clicks != nullptr, "close: the layout has Root.Clicks"))
			return;
		gui::Automation& a = f.devtools.automation();
		a.setTimeMode(gui::TimeMode::Lockstep);
		const int c = f.devtools.openLoopback();
		f.devtools.sendLoopback(c, R"({"id":1,"method":"Input.dispatchKeyEvent","params":{"type":"rawKeyDown","windowsVirtualKeyCode":16}})");
		f.devtools.sendLoopback(c, R"({"id":2,"method":"Input.dispatchKeyEvent","params":{"type":"rawKeyDown","windowsVirtualKeyCode":17}})");
		// a finger down on the edit box, away from the button
		f.devtools.sendLoopback(c,
			R"({"id":3,"method":"Input.dispatchTouchEvent","params":{"type":"touchStart","touchPoints":[{"id":4,"x":100,"y":90}]}})");
		f.devtools.update();
		for (int i = 0; i < 6; ++i)
			f.frame();
		const std::vector<json> held = f.take(c);
		CHECK(held.size() == 3 && f.system.isSysKeyPressed(gui::SHIFT) && f.system.isSysKeyPressed(gui::CONTROL) && a.pendingSteps() == 0,
			"close: Shift and Control down, a finger down, their steps run");
		const uint64_t before = a.stepsAsked();
		f.devtools.closeLoopback(c);
		f.devtools.update();
		const uint64_t after = a.stepsAsked();
		if (!CHECK(!f.system.isSysKeyPressed(gui::SHIFT | gui::CONTROL) && after == before + 1,
				"close: the keys go up and the finger is taken away, in one step"))
			printf("  steps asked: %llu, then %llu\n", static_cast<unsigned long long>(before), static_cast<unsigned long long>(after));
		for (int i = 0; i < 2; ++i)
			f.frame();

		// the finger is gone: the system takes the next one, which taps the button
		const int d = f.devtools.openLoopback();
		const json btn = { { "id", 0 }, { "x", 80 }, { "y", 44 } };
		f.devtools.sendLoopback(d, json({ { "id", 1 }, { "method", "Input.dispatchTouchEvent" },
										{ "params", { { "type", "touchStart" }, { "touchPoints", json::array({ btn }) } } } })
										.dump());
		f.devtools.sendLoopback(d, json({ { "id", 2 }, { "method", "Input.dispatchTouchEvent" },
										{ "params", { { "type", "touchEnd" }, { "touchPoints", json::array() } } } })
										.dump());
		for (int i = 0; i < 4; ++i)
			f.frame();
		if (!CHECK(clicks->getText() == "1", "close: the next finger taps the button"))
			printf("  clicks: %s\n", clicks->getText().c_str());
	}

	// RFC 4648 base64, padded; "" for text that is not.
	std::string base64Decode(const std::string& text)
	{
		static const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		std::string out;
		unsigned int bits = 0;
		int count = 0;
		for (const char ch : text)
		{
			if (ch == '=')
				break;
			const size_t value = alphabet.find(ch);
			if (value == std::string::npos)
				return std::string();
			bits = (bits << 6) | static_cast<unsigned int>(value);
			count += 6;
			if (count >= 8)
			{
				count -= 8;
				out += static_cast<char>((bits >> count) & 0xFF);
			}
		}
		return out;
	}

	// A PNG's pixels, RGBA; false when it does not decode.
	bool decodePng(const std::string& data, std::vector<unsigned char>& rgba, int& width, int& height)
	{
		png_image image;
		memset(&image, 0, sizeof(image));
		image.version = PNG_IMAGE_VERSION;
		if (!png_image_begin_read_from_memory(&image, data.data(), data.size()))
			return false;
		image.format = PNG_FORMAT_RGBA;
		rgba.resize(PNG_IMAGE_SIZE(image));
		width = static_cast<int>(image.width);
		height = static_cast<int>(image.height);
		if (!png_image_finish_read(&image, nullptr, rgba.data(), 0, nullptr))
		{
			png_image_free(&image);
			return false;
		}
		return true;
	}

	void test_screencast_large_downscale()
	{
		constexpr int width = 4096;
		constexpr int height = 4113;
		const std::vector<unsigned char> white(static_cast<size_t>(width) * height * 4, 255);
		int w = 0;
		int h = 0;
		const auto scaled = gui::devtools::downscaleRgba(white.data(), width, height, 1, 1, w, h);
		CHECK(w == 1 && h == 1 && scaled == std::vector<unsigned char>(4, 255),
			"screencast: downscaling a large white image keeps all four channels at 255");
	}

	// Page.startScreencast: a frame goes out once the GUI changed and the
	// last one was acknowledged, as a PNG no larger than asked, encoded off
	// the main thread.
	void test_screencast()
	{
		const std::vector<unsigned char> red4(4 * 4 * 4, 0);
		std::vector<unsigned char> pixels = red4;
		for (size_t i = 0; i < pixels.size(); i += 4)
		{
			pixels[i] = 255;
			pixels[i + 3] = 255;
		}
		auto waitFor = [](Fixture& f, int conn, const char* method) {
			for (int i = 0; i < 400; ++i)
			{
				f.devtools.update();
				std::vector<json> got = f.take(conn);
				std::vector<json> hit = named(got, method);
				if (!hit.empty())
					return hit[0];
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			}
			return json();
		};
		// a frame that differs from the last: the button shown or hidden
		auto changeFrame = [](Fixture& f) {
			gui::WindowBase* button = f.system.find("Frame.Button");
			if (button)
				button->setVisible(!button->getVisible());
			f.system.draw();
			f.system.render();
		};
		{
			Fixture f;
			if (!f.load("automation/tree.xml"))
				return;
			std::vector<gui::Automation::FramePixels> frames;
			f.devtools.setFrameCapture([&frames](gui::Automation::FramePixels done) { frames.push_back(std::move(done)); });
			const int c = f.devtools.openLoopback();
			CHECK(isEmptyResult(f.call(c, "Page.startScreencast", { { "format", "jpeg" }, { "maxWidth", 2 }, { "maxHeight", 2 } })),
				"screencast: start");
			f.devtools.update();
			if (!CHECK(frames.size() == 1, "screencast: the first frame is asked for at once"))
				return;
			frames[0](true, pixels, 4, 4);
			const json frame = waitFor(f, c, "Page.screencastFrame");
			const std::string png = base64Decode(textAt(frame, "/params/data"));
			std::vector<unsigned char> decoded;
			int w = 0;
			int h = 0;
			CHECK(decodePng(png, decoded, w, h) && w == 2 && h == 2 && decoded.size() == 16 && decoded[0] == 255 && decoded[1] == 0,
				"screencast: the frame, as a 2x2 PNG");
			CHECK(at(frame, "/params/sessionId") == 1 && at(frame, "/params/metadata/pageScaleFactor") == 1 &&
					at(frame, "/params/metadata/deviceWidth").is_number() && at(frame, "/params/metadata/timestamp").is_number(),
				"screencast: its session id and metadata");

			changeFrame(f);
			f.devtools.update();
			CHECK(frames.size() == 1, "screencast: no ack, no next frame");
			CHECK(isEmptyResult(f.call(c, "Page.screencastFrameAck", { { "sessionId", 1 } })), "screencast: ack");
			f.devtools.update();
			CHECK(frames.size() == 2, "screencast: acked, and the GUI changed since: the next frame");
			frames[1](true, pixels, 4, 4);
			const json second = waitFor(f, c, "Page.screencastFrame");
			f.call(c, "Page.screencastFrameAck", { { "sessionId", 2 } });
			f.devtools.update();
			f.devtools.update();
			CHECK(at(second, "/params/sessionId") == 2 && frames.size() == 2, "screencast: acked, nothing changed: no frame");
			changeFrame(f);
			f.devtools.update();
			CHECK(frames.size() == 3, "screencast: a change asks again");
			CHECK(isEmptyResult(f.call(c, "Page.stopScreencast")), "screencast: stop");
			frames[2](true, pixels, 4, 4);
			for (int i = 0; i < 20; ++i)
			{
				f.devtools.update();
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
			}
			changeFrame(f);
			f.devtools.update();
			CHECK(named(f.take(c), "Page.screencastFrame").empty() && frames.size() == 3, "screencast: stopped, nothing more");
		}
		{
			Fixture f;
			if (!f.load("automation/tree.xml"))
				return;
			std::vector<gui::Automation::FramePixels> frames;
			f.devtools.setFrameCapture([&frames](gui::Automation::FramePixels done) { frames.push_back(std::move(done)); });
			const int c = f.devtools.openLoopback();
			f.call(c, "Page.startScreencast", { { "maxWidth", 4 } });
			if (!CHECK(frames.size() == 1, "screencast: a capture before restarting"))
				return;
			frames[0](true, pixels, 4, 4);
			f.devtools.sendLoopback(c, R"({"id":801,"method":"Page.stopScreencast"})");
			f.devtools.sendLoopback(c, R"({"id":802,"method":"Page.startScreencast","params":{"maxWidth":2}})");
			bool oldFrameSent = false;
			for (int i = 0; i < 400 && frames.size() == 1; ++i)
			{
				f.devtools.update();
				oldFrameSent |= !named(f.take(c), "Page.screencastFrame").empty();
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			}
			if (CHECK(!oldFrameSent && frames.size() == 2, "screencast: restart discards the old encode and asks for a fresh frame"))
			{
				const std::vector<unsigned char> white(4 * 4 * 4, 255);
				frames[1](true, white, 4, 4);
				const json frame = waitFor(f, c, "Page.screencastFrame");
				std::vector<unsigned char> decoded;
				int w = 0;
				int h = 0;
				CHECK(decodePng(base64Decode(textAt(frame, "/params/data")), decoded, w, h) && w == 2 && h == 2 && decoded == std::vector<unsigned char>(2 * 2 * 4, 255),
					"screencast: the first frame after restart uses the new pixels and dimensions");
			}
		}
		{
			Fixture f;
			if (!f.load("automation/tree.xml"))
				return;
			std::vector<gui::Automation::FramePixels> frames;
			f.devtools.setFrameCapture([&frames](gui::Automation::FramePixels done) { frames.push_back(std::move(done)); });
			const int c = f.devtools.openLoopback();
			f.call(c, "Page.startScreencast");
			if (!CHECK(frames.size() == 1, "screencast: a capture before checking duplicate ACKs"))
				return;
			frames[0](true, pixels, 4, 4);
			const json first = waitFor(f, c, "Page.screencastFrame");
			if (!CHECK(at(first, "/params/sessionId") == 1, "screencast: the first frame can be acknowledged"))
				return;
			changeFrame(f);
			f.call(c, "Page.screencastFrameAck", { { "sessionId", 1 } });
			f.call(c, "Page.screencastFrameAck", { { "sessionId", 1 } });
			if (CHECK(frames.size() == 2, "screencast: a duplicate ACK leaves the next capture pending"))
			{
				frames[1](true, pixels, 4, 4);
				const json second = waitFor(f, c, "Page.screencastFrame");
				CHECK(at(second, "/params/sessionId") == 2, "screencast: the pending capture supplies the second frame");
			}
		}
		{
			// Review Focus 3: closed while a frame is being encoded, and a
			// fixture gone with one in flight
			Fixture f;
			if (!f.load("automation/tree.xml"))
				return;
			std::vector<gui::Automation::FramePixels> frames;
			f.devtools.setFrameCapture([&frames](gui::Automation::FramePixels done) { frames.push_back(std::move(done)); });
			const int c = f.devtools.openLoopback();
			f.call(c, "Page.startScreencast");
			f.devtools.update();
			const int d = f.devtools.openLoopback();
			f.call(d, "Page.startScreencast");
			f.devtools.update();
			if (!CHECK(frames.size() == 2, "screencast: two connections, a frame each"))
				return;
			frames[0](true, pixels, 4, 4);
			f.devtools.closeLoopback(c);
			f.devtools.update();
			frames[1](true, pixels, 4, 4);
			const json other = waitFor(f, d, "Page.screencastFrame");
			CHECK(at(other, "/params/sessionId") == 1, "screencast: c closed mid-encode, d still gets its own frame");
			frames.clear();
			f.call(d, "Page.screencastFrameAck", { { "sessionId", 1 } });
			changeFrame(f);
			f.devtools.update();
			CHECK(frames.size() == 1, "screencast: and only d asks for the next");
		}
		{
			// a capture the host drops, and a stop and start with the last
			// frame never acknowledged: the screencast goes on
			Fixture f;
			if (!f.load("automation/tree.xml"))
				return;
			std::vector<gui::Automation::FramePixels> frames;
			f.devtools.setFrameCapture([&frames](gui::Automation::FramePixels done) { frames.push_back(std::move(done)); });
			const int c = f.devtools.openLoopback();
			f.call(c, "Page.startScreencast");
			f.devtools.update();
			if (!CHECK(frames.size() == 1, "screencast: asked"))
				return;
			frames.clear();
			changeFrame(f);
			f.devtools.update();
			if (!CHECK(frames.size() == 1, "screencast: the host dropped the capture: asked again"))
				return;
			frames[0](true, pixels, 4, 4);
			CHECK(!waitFor(f, c, "Page.screencastFrame").is_null(), "screencast: the frame after the drop");
			f.call(c, "Page.stopScreencast");
			f.call(c, "Page.startScreencast");
			changeFrame(f);
			f.devtools.update();
			CHECK(frames.size() == 2, "screencast: stopped unacknowledged and started again: asked again");
		}
		{
			// a capture that fails is asked again once the GUI changed, not
			// every update
			Fixture f;
			if (!f.load("automation/tree.xml"))
				return;
			std::vector<gui::Automation::FramePixels> frames;
			f.devtools.setFrameCapture([&frames](gui::Automation::FramePixels done) { frames.push_back(std::move(done)); });
			const int c = f.devtools.openLoopback();
			f.call(c, "Page.startScreencast");
			f.devtools.update();
			if (!CHECK(frames.size() == 1, "screencast: asked before a failure"))
				return;
			frames[0](false, {}, 0, 0);
			f.devtools.update();
			f.devtools.update();
			CHECK(frames.size() == 1, "screencast: a failed capture, nothing changed: not asked again");
			changeFrame(f);
			f.devtools.update();
			if (CHECK(frames.size() == 2, "screencast: the GUI changed: asked again"))
			{
				frames[1](true, pixels, 4, 4);
				CHECK(!waitFor(f, c, "Page.screencastFrame").is_null(), "screencast: and the frame goes out");
			}
		}
		{
			// a capture hook that throws: the screencast stops, and the
			// throw stays out of update()
			Fixture f;
			int calls = 0;
			f.devtools.setFrameCapture([&calls](gui::Automation::FramePixels) {
				++calls;
				throw std::runtime_error("no read-back");
			});
			const int c = f.devtools.openLoopback();
			f.call(c, "Page.startScreencast");
			bool threw = false;
			try
			{
				f.devtools.update();
				f.devtools.update();
			}
			catch (...)
			{
				threw = true;
			}
			CHECK(!threw && calls == 1, "screencast: a throwing capture hook stops the screencast, update() does not throw");
		}
	}

	// A frame of width x height whose pixel (x, y) is (x, y, 100, 255).
	std::vector<unsigned char> gradient(int width, int height)
	{
		std::vector<unsigned char> rgba;
		for (int y = 0; y < height; ++y)
		{
			for (int x = 0; x < width; ++x)
			{
				rgba.push_back(static_cast<unsigned char>(x));
				rgba.push_back(static_cast<unsigned char>(y));
				rgba.push_back(100);
				rgba.push_back(255);
			}
		}
		return rgba;
	}

	// Page.captureScreenshot replies when the host hands the next frame
	// back: a base64 PNG of it, or of the clip's part of it.
	void test_capture_screenshot_png()
	{
		Fixture f;
		std::vector<gui::Automation::FramePixels> frames;
		f.devtools.setFrameCapture([&frames](gui::Automation::FramePixels done) { frames.push_back(std::move(done)); });
		const int c = f.devtools.openLoopback();
		f.devtools.sendLoopback(c, R"({"id":1,"method":"Page.captureScreenshot","params":{"format":"png"}})");
		f.devtools.update();
		if (!CHECK(f.take(c).empty() && frames.size() == 1, "screenshot: no reply before the frame"))
			return;
		const std::vector<unsigned char> red = { 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255 };
		frames[0](true, red, 2, 2);
		std::vector<json> got = f.take(c);
		const std::string png = base64Decode(textAt(replyTo(got, 1), "/result/data"));
		const auto be32 = [&png](size_t at) {
			return png.size() < at + 4 ? 0u : (static_cast<unsigned>(static_cast<unsigned char>(png[at])) << 24) |
				(static_cast<unsigned>(static_cast<unsigned char>(png[at + 1])) << 16) |
				(static_cast<unsigned>(static_cast<unsigned char>(png[at + 2])) << 8) | static_cast<unsigned char>(png[at + 3]);
		};
		if (!CHECK(png.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0 && png.compare(12, 4, "IHDR") == 0 && be32(16) == 2 && be32(20) == 2,
				"screenshot: the frame comes back as a PNG, IHDR 2x2"))
			dump(got);
		std::vector<unsigned char> pixels;
		int width = 0;
		int height = 0;
		CHECK(decodePng(png, pixels, width, height) && pixels == red, "screenshot: its pixels are the frame's");

		// a clip in GUI units, times the pixel scale
		f.renderer.setPixelScale(2.f);
		const json clip = { { "x", 0.5 }, { "y", 1 }, { "width", 1 }, { "height", 0.5 }, { "scale", 1 } };
		f.devtools.sendLoopback(c, json({ { "id", 2 }, { "method", "Page.captureScreenshot" }, { "params", { { "clip", clip } } } }).dump());
		f.devtools.update();
		frames.back()(true, gradient(4, 4), 4, 4);
		const std::vector<unsigned char> part = { 1, 2, 100, 255, 2, 2, 100, 255 };
		got = f.take(c);
		CHECK(decodePng(base64Decode(textAt(replyTo(got, 2), "/result/data")), pixels, width, height) && width == 2 && height == 1 &&
				pixels == part,
			"screenshot: clip 0.5 1 1 0.5 at scale 2 is the frame's pixels 1..2 of row 2");

		// errors
		auto capture = [&](const json& params) {
			const size_t before = frames.size();
			const json reply = f.call(c, "Page.captureScreenshot", params);
			CHECK(frames.size() == before, "screenshot: a refused capture asks the host for nothing");
			return reply;
		};
		CHECK(isError(capture({ { "format", "jpeg" } }), -32602), "screenshot: png alone");
		json bad = clip;
		bad["scale"] = 2;
		CHECK(isError(capture({ { "clip", bad } }), -32602), "screenshot: a clip scale other than 1");
		bad = clip;
		bad["width"] = 0;
		CHECK(isError(capture({ { "clip", bad } }), -32602), "screenshot: a clip with no width");
		bad = clip;
		bad.erase("y");
		CHECK(isError(capture({ { "clip", bad } }), -32602), "screenshot: a clip with no y");

		f.devtools.sendLoopback(c, R"({"id":3,"method":"Page.captureScreenshot"})");
		f.devtools.update();
		frames.back()(false, std::vector<unsigned char>(), 0, 0);
		json reply = replyTo(f.take(c), 3);
		CHECK(isError(reply, -32000) && errorText(reply) == "the host could not read the frame back", "screenshot: the host's failure");
		f.devtools.sendLoopback(c, R"({"id":4,"method":"Page.captureScreenshot","params":{"clip":{"x":10,"y":10,"width":5,"height":5}}})");
		f.devtools.update();
		frames.back()(true, gradient(4, 4), 4, 4);
		reply = replyTo(f.take(c), 4);
		CHECK(isError(reply, -32000) && errorText(reply) == "the clip holds no pixel of the 4x4 frame", "screenshot: a clip off the frame");
		f.devtools.sendLoopback(c, R"({"id":5,"method":"Page.captureScreenshot"})");
		f.devtools.update();
		frames.back()(true, std::vector<unsigned char>(3), 2, 2);
		CHECK(isError(replyTo(f.take(c), 5), -32000), "screenshot: a frame shorter than its size");

		// a connection that closes before its frame: the frame comes to no one
		const int d = f.devtools.openLoopback();
		f.devtools.sendLoopback(d, R"({"id":1,"method":"Page.captureScreenshot"})");
		f.devtools.update();
		f.devtools.closeLoopback(d);
		f.devtools.update();
		frames.back()(true, red, 2, 2);
		CHECK(f.devtools.takeLoopback(d).empty() && f.take(c).empty(), "screenshot: closed before the frame, nothing is sent");

		// the DevTools gone before the frame, the host's automation still there
		CollectingLog log;
		log.quiet = true;
		NullDevice device;
		gui::filesystem_ptr fs = std::make_shared<DiskFilesystem>(g_root);
		gui::Renderer renderer(device, fs);
		gui::System system(renderer, "default", nullptr, log);
		gui::Automation host(system);
		gui::Automation::FramePixels late;
		{
			gui::DevTools devtools(system);
			devtools.setFrameCapture([&late](gui::Automation::FramePixels done) { late = std::move(done); });
			const int e = devtools.openLoopback();
			devtools.sendLoopback(e, R"({"id":1,"method":"Page.captureScreenshot"})");
			devtools.update();
		}
		// handed back after the DevTools went, it reaches nothing (no crash)
		if (CHECK(static_cast<bool>(late), "screenshot: the host holds the request"))
			late(true, red, 2, 2);
	}

	// A host that drops the callback uncalled: the screenshot gets an
	// error, when the host lets go of it, and the connection goes on.
	void test_capture_dropped_by_host()
	{
		Fixture f;
		f.devtools.setFrameCapture([](gui::Automation::FramePixels) {});
		const int c = f.devtools.openLoopback();
		std::vector<json> got = f.send(c, R"({"id":1,"method":"Page.captureScreenshot"})");
		const json reply = replyTo(got, 1);
		if (!CHECK(got.size() == 1 && isError(reply, -32000) && errorText(reply) == "the host dropped the frame",
				"dropped: -32000 when the host drops the frame uncalled"))
			dump(got);
		CHECK(isEmptyResult(f.call(c, "Runtime.compileScript")), "dropped: the connection answers its next command");

		std::vector<gui::Automation::FramePixels> held;
		f.devtools.setFrameCapture([&held](gui::Automation::FramePixels done) { held.push_back(std::move(done)); });
		f.devtools.sendLoopback(c, R"({"id":2,"method":"Page.captureScreenshot"})");
		f.devtools.update();
		CHECK(f.take(c).empty(), "dropped later: no reply while the host holds the frame");
		held.clear();
		got = f.take(c);
		CHECK(got.size() == 1 && isError(replyTo(got, 2), -32000), "dropped later: the error when the host lets go of it");
	}

	// A host with no readback cannot capture.
	void test_capture_without_host_errors()
	{
		Fixture f;
		const int c = f.devtools.openLoopback();
		const json reply = f.call(c, "Page.captureScreenshot", { { "format", "png" } });
		if (!CHECK(isError(reply, -32000) && errorText(reply) == "this host cannot capture frames", "no capture: -32000"))
			dump({ reply });
	}

	// A host whose capture hook throws: the screenshot gets one reply, the
	// error the hook threw, and the connection goes on.
	void test_capture_hook_throws()
	{
		Fixture f;
		f.devtools.setFrameCapture([](gui::Automation::FramePixels) { throw std::runtime_error("the readback failed"); });
		const int c = f.devtools.openLoopback();
		const std::vector<json> got = f.send(c, R"({"id":1,"method":"Page.captureScreenshot"})");
		const json reply = replyTo(got, 1);
		if (!CHECK(got.size() == 1 && isError(reply, -32603) && errorText(reply) == "the readback failed",
				"hook throws: one reply, -32603 with what the hook threw"))
			dump(got);
		CHECK(isEmptyResult(f.call(c, "Runtime.compileScript")), "hook throws: the connection answers its next command");

		// one that throws what is no std::exception
		f.devtools.setFrameCapture([](gui::Automation::FramePixels) { throw 7; });
		std::vector<json> other;
		try
		{
			other = f.send(c, R"({"id":2,"method":"Page.captureScreenshot"})");
		}
		catch (...)
		{
			CHECK(false, "hook throws an int: update() lets nothing out");
		}
		const json unknown = replyTo(other, 2);
		if (!CHECK(other.size() == 1 && isError(unknown, -32603) && errorText(unknown) == "unknown exception",
				"hook throws an int: one reply, -32603 unknown exception"))
			dump(other);
		CHECK(isEmptyResult(f.call(c, "Runtime.compileScript")), "hook throws an int: the connection answers its next command");
	}

	// The server's connections reach the same sessions: discovery over HTTP,
	// one command over a WebSocket, and its close.
	struct RawClient
	{
		net::Socket fd = net::kNoSocket;
		std::string buffer;

		RawClient() = default;
		RawClient(const RawClient&) = delete;
		RawClient& operator=(const RawClient&) = delete;
		~RawClient() { shut(); }

		void shut()
		{
			if (fd != net::kNoSocket)
				net::closeSocket(fd);
			fd = net::kNoSocket;
		}

		bool connectTo(int port)
		{
			fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
			if (fd == net::kNoSocket)
				return false;
			net::setTimeouts(fd, 5000);
			net::noSigPipe(fd);
			const sockaddr_in addr = net::loopback(port);
			return connect(fd, reinterpret_cast<const sockaddr*>(&addr), static_cast<socklen_t>(sizeof(addr))) == 0;
		}

		bool sendAll(const std::string& data)
		{
			size_t sent = 0;
			while (sent < data.size())
			{
				const long long n = net::sendSome(fd, data.data() + sent, data.size() - sent);
				if (n <= 0)
					return false;
				sent += static_cast<size_t>(n);
			}
			return true;
		}

		// Reads what is there within ms; false at the end of the stream.
		bool readFor(int ms)
		{
			net::PollFd p = {};
			p.fd = fd;
			p.events = static_cast<short>(POLLIN);
			if (net::pollSockets(&p, 1, ms) <= 0)
				return true;
			char chunk[4096];
			const long long n = net::recvSome(fd, chunk, sizeof(chunk));
			if (n <= 0)
				return false;
			buffer.append(chunk, static_cast<size_t>(n));
			return true;
		}

		// One unmasked server text frame of under 64 KiB from buffer, if whole.
		bool takeFrame(std::string& payload)
		{
			if (buffer.size() < 2)
				return false;
			size_t header = 2;
			size_t length = static_cast<unsigned char>(buffer[1]) & 0x7f;
			if (length == 126)
			{
				if (buffer.size() < 4)
					return false;
				length = (static_cast<size_t>(static_cast<unsigned char>(buffer[2])) << 8) | static_cast<unsigned char>(buffer[3]);
				header = 4;
			}
			if (buffer.size() < header + length)
				return false;
			payload = buffer.substr(header, length);
			buffer.erase(0, header + length);
			return true;
		}
	};

	std::string maskedText(const std::string& payload)
	{
		std::string out;
		out += static_cast<char>(0x81);
		if (payload.size() < 126)
			out += static_cast<char>(0x80 | static_cast<int>(payload.size()));
		else
		{
			out += static_cast<char>(0x80 | 126);
			out += static_cast<char>((payload.size() >> 8) & 0xff);
			out += static_cast<char>(payload.size() & 0xff);
		}
		const char key[4] = { 0x11, 0x22, 0x33, 0x44 };
		out.append(key, 4);
		for (size_t i = 0; i < payload.size(); ++i)
			out += static_cast<char>(payload[i] ^ key[i % 4]);
		return out;
	}

	void test_server_reaches_sessions()
	{
		gui::DevToolsOptions options;
		options.port = 0;
		options.title = "Wired";
		Fixture f(options);
		std::string error;
		if (!CHECK(f.devtools.start(error), ("server: starts: " + error).c_str()))
			return;
		const int port = f.devtools.port();
		const std::string host = "127.0.0.1:" + std::to_string(port);

		// the server answers a GET on its own thread, and closes the stream
		RawClient http;
		if (CHECK(http.connectTo(port) && http.sendAll("GET /json/list HTTP/1.1\r\nHost: " + host + "\r\n\r\n"), "server: GET /json/list"))
		{
			const auto asked = std::chrono::steady_clock::now();
			while (http.readFor(100) && std::chrono::steady_clock::now() - asked < std::chrono::seconds(5))
			{
			}
		}
		const size_t head = http.buffer.find("\r\n\r\n");
		const json list = head == std::string::npos ? json() : json::parse(http.buffer.substr(head + 4), nullptr, false);
		CHECK(http.buffer.compare(0, 12, "HTTP/1.1 200") == 0 && !list.is_discarded() && list.size() == 1 &&
				list[0].value("title", "") == "Wired",
			"server: the list comes over HTTP");

		RawClient ws;
		const std::string upgrade = "GET /0 HTTP/1.1\r\nHost: " + host +
			"\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n"
			"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n";
		if (!CHECK(ws.connectTo(port) && ws.sendAll(upgrade), "server: the upgrade goes out"))
			return;
		const auto upgrading = std::chrono::steady_clock::now();
		while (ws.buffer.find("\r\n\r\n") == std::string::npos && std::chrono::steady_clock::now() - upgrading < std::chrono::seconds(5))
			if (!ws.readFor(100))
				break;
		const size_t end = ws.buffer.find("\r\n\r\n");
		if (!CHECK(end != std::string::npos && ws.buffer.compare(0, 12, "HTTP/1.1 101") == 0, "server: the upgrade is taken"))
			return;
		ws.buffer.erase(0, end + 4);

		CHECK(ws.sendAll(maskedText(R"({"id":1,"method":"GameGUI.setTimePolicy","params":{"mode":"lockstep"}})")), "server: a command goes out");
		std::string payload;
		const auto start = std::chrono::steady_clock::now();
		while (!ws.takeFrame(payload) && std::chrono::steady_clock::now() - start < std::chrono::seconds(5))
		{
			f.devtools.update();
			if (!ws.readFor(10))
				break;
		}
		const json reply = json::parse(payload, nullptr, false);
		CHECK(isEmptyResult(reply) && reply.value("id", 0) == 1 && f.devtools.automation().timeMode() == gui::TimeMode::Lockstep,
			"server: update() runs it, and the reply comes back over the socket");

		// the socket closes: the session goes, and with it the lockstep it set
		ws.shut();
		const auto closing = std::chrono::steady_clock::now();
		while (f.devtools.automation().timeMode() == gui::TimeMode::Lockstep &&
			std::chrono::steady_clock::now() - closing < std::chrono::seconds(5))
		{
			f.devtools.update();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		CHECK(f.devtools.automation().timeMode() == gui::TimeMode::Real, "server: the socket's close ends its session");
	}
}

int main(int argc, char** argv)
{
	if (argc < 3)
	{
		printf("usage: devtools_protocol_test <bin/data directory> <tests/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';
	g_testRoot = argv[2];
	if (g_testRoot.empty() || g_testRoot[g_testRoot.size() - 1] != '/')
		g_testRoot += '/';
	if (!net::startup())
	{
		printf("cannot start the socket library\n");
		return 1;
	}

	test_unknown_method();
	test_malformed_json();
	test_connect_methods();
	test_json_list_shape();
	test_listening_line();
	test_uses_attached_automation();
	test_disconnect_restores_real_time();
	test_two_connections_independent();
	test_steps_block_own_queue();
	test_closed_connection_steps_withdrawn();
	test_detached_automation();
	test_wait_for_holds();
	test_queue_limit();
	test_invalid_utf8_reply();
	test_node_helper();
	test_get_document_shape();
	test_request_child_nodes_event();
	test_inserted_and_removed_events();
	test_child_moved_events();
	test_attribute_modified_on_text_change();
	test_attribute_change_during_step();
	test_query_selector();
	test_perform_search_plain_text();
	test_box_model();
	test_matched_styles_lists_properties();
	test_set_style_texts_sets_property();
	test_set_style_texts_refused();
	test_highlight_node();
	test_inspect_mode_pick();
	test_pick_mode_restores_highlight();
	test_outer_html();
	test_set_attribute_value_text();
	test_computed_style();
	test_dom_dispatch_mouse_event();
	test_stale_node_error();
	test_document_updated_after_reset();
	test_invalid_utf8_text();
	test_evaluate_number();
	test_evaluate_undefined();
	test_evaluate_exception();
	test_evaluate_side_effect_preview_not_run();
	test_console_api_called_on_print();
	test_log_entry_added_levels();
	test_css_force_pseudo_state();
	test_console_remote_objects();
	test_console_objects_review();
	test_console_object_limits();
	test_screencast();
	test_screencast_large_downscale();
	test_console_replays_earlier_lines();
	test_disconnect_cancels_mouse_capture();
	test_drag_cancellation();
	test_destroy_captured_button();
	test_input_mouse_click();
	test_input_key_and_text();
	test_input_touch();
	test_input_lockstep_holds_reply();
	test_close_releases_keys_in_one_step();
	test_capture_screenshot_png();
	test_capture_dropped_by_host();
	test_capture_without_host_errors();
	test_capture_hook_throws();
	test_server_reaches_sessions();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	net::cleanup();
	return g_failures ? 1 : 0;
}
