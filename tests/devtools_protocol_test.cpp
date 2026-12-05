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
#include "guilib/src/label.h"
#include "guilib/src/properties.h"
#include "guilib/src/tooltip.h"
#include "guidevtools/devtools.h"
#include "guidevtools/core.h"
#include "guidevtools/json_text.h"
#include "guidevtools/session.h"
#include "guidevtools/socket_shim.h"
#include "test_support.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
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
			"Page.enable", "Profiler.enable", "Runtime.enable",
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
		};
		const char* missing[] = {
			// their results have required fields
			"Page.getResourceTree", "Debugger.enable", "Runtime.getIsolateId",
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
			{ gui::log::system, "verbose" }, { gui::log::message, "info" }, { gui::log::warning, "warning" },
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

		const json el = objectAt(doc, "/children/0");
		const int rootId = a.nodeId(root);
		const json rootAttributes = { "name", root.getName() };
		if (!CHECK(el.value("nodeId", 0) == rootId && el.value("backendNodeId", 0) == rootId && el.value("nodeType", 0) == 1 &&
					el.value("nodeName", "") == std::string(root.getType()) && el.value("localName", "") == "windowbase" &&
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
		CHECK(frameNode.value("nodeName", "") == "FrameWindow" && frameNode.value("localName", "") == "framewindow" &&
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
	test_invalid_utf8_text();
	test_server_reaches_sessions();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	net::cleanup();
	return g_failures ? 1 : 0;
}
