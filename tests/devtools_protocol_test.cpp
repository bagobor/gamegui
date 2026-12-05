// The DevTools protocol, mostly through the in-process loopback: the
// JSON-RPC envelope and its errors, the methods Chrome's frontend calls on
// connect, discovery (/json/list, /json/version) with and without a token,
// the listening line, which automation the DevTools drives, a connection's
// queue held while the steps it asked for run, events only to the
// connections that enabled their domain, time put back to real when the
// connection that froze it closes, a queue that cannot grow without bound,
// replies that stay valid JSON whatever bytes the GUI holds, and the node
// helper later domains use. One test goes over real sockets, to see the
// server's connections reach the same sessions.
// Arguments: the bin/data directory, then the tests/data directory.

#include "guilib.h"
#include "guilib/src/automation.h"
#include "guidevtools/devtools.h"
#include "guidevtools/core.h"
#include "guidevtools/session.h"
#include "guidevtools/socket_shim.h"
#include "test_support.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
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
			"DOM.pushNodesByBackendIdsToFrontend", "CSS.takeComputedStyleUpdates",
			"Network.emulateNetworkConditionsByRule", "Page.addScriptToEvaluateOnNewDocument",
			"DOM.getDocument", "CSS.getComputedStyleForNode", "Page.getNavigationHistory",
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
		CHECK(buttonId > 1 && labelId > buttonId && session.nodesSent.count(buttonId) && session.nodesSent.count(labelId),
			"node: ids handed out are noted as sent");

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
	test_server_reaches_sessions();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	net::cleanup();
	return g_failures ? 1 : 0;
}
