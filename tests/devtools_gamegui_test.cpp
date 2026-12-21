// The GameGUI domain, through the in-process loopback: gamegui's own
// methods for test clients. Nodes found by selectors, described and read as
// a tree; properties read and set; the actions (click, move, press, type,
// key, touch, navigate, focus) with the automation's checks, forced past
// them, refused for a node since destroyed, and one lockstep step each;
// waits for a state, a property's text, a Luau expression and idleness,
// with what they saw last when they time out; time; screenshots of the
// frame and of a node's box; and the exit a client asks for.
// Arguments: the bin/data directory, then the tests/data directory.

#include "guilib.h"
#include "guilib/src/automation.h"
#include "guilib/src/label.h"
#include "guidevtools/devtools.h"
#include "test_support.h"

#include <nlohmann/json.hpp>
#include <png.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace test_support;
using json = nlohmann::json;

namespace
{
	std::string g_root;
	std::string g_testRoot;

	// A system with the DevTools, as devtools_protocol_test has it.
	struct Fixture
	{
		CollectingLog log;
		NullDevice device;
		gui::filesystem_ptr fs;
		gui::Renderer renderer;
		gui::System system;
		gui::DevTools devtools;

		Fixture()
			// bin/data, with the layouts under automation/ read from tests/data
			: fs(std::make_shared<TestDataFilesystem>(g_root, g_testRoot, "automation/"))
			, renderer(device, fs)
			, system(renderer, "default", nullptr, log)
			, devtools(system)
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

		// Sends a command from conn, runs update(), and returns its id.
		int nextId = 1000;
		int post(int conn, const std::string& method, const json& params = json::object())
		{
			const int id = nextId++;
			devtools.sendLoopback(conn, json({ { "id", id }, { "method", method }, { "params", params } }).dump());
			devtools.update();
			return id;
		}

		// Sends one command from conn and returns its reply, null when none
		// came in that update().
		json call(int conn, const std::string& method, const json& params = json::object())
		{
			const int id = post(conn, method, params);
			for (const json& m : take(conn))
				if (m.is_object() && m.contains("id") && m["id"] == id)
					return m;
			return json();
		}

		// The reply to id, frames run until it comes (at most limit).
		json replyAfterFrames(int conn, int id, int limit, int* frames = nullptr)
		{
			int ran = 0;
			json reply;
			while (reply.is_null() && ran < limit)
			{
				frame();
				++ran;
				for (const json& m : take(conn))
					if (m.is_object() && m.contains("id") && m["id"] == id)
						reply = m;
			}
			if (frames)
				*frames = ran;
			return reply;
		}

		gui::WindowBase* find(const char* path)
		{
			gui::WindowBase* wnd = system.find(path);
			CHECK(wnd != nullptr, (std::string("the tree has ") + path).c_str());
			return wnd;
		}

		// The automation's id of the window at path (System::find).
		int id(const char* path)
		{
			gui::WindowBase* wnd = find(path);
			return wnd ? devtools.automation().nodeId(*wnd) : 0;
		}

		std::string text(const char* path)
		{
			gui::Label* label = dynamic_cast<gui::Label*>(find(path));
			return label ? label->getText() : std::string("(no label)");
		}
	};

	// What pointer names in j (as "/result/value"), or null.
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

	std::string textAt(const json& j, const std::string& pointer)
	{
		const json found = at(j, pointer);
		return found.is_string() ? found.get<std::string>() : std::string();
	}

	// The reply's error message, or "" when it is no error.
	std::string errorText(const json& reply)
	{
		return textAt(reply, "/error/message");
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

	// reply is -32000 with exactly this message.
	bool failsWith(const json& reply, const std::string& message, const char* name)
	{
		const bool ok = CHECK(isError(reply, -32000) && errorText(reply) == message, name);
		if (!ok)
		{
			printf("  expected: %s\n", message.c_str());
			dump({ reply });
		}
		return ok;
	}

	// reply is -32602.
	bool refusedParams(const json& reply, const char* name)
	{
		const bool ok = CHECK(isError(reply, -32602), name);
		if (!ok)
			dump({ reply });
		return ok;
	}

	json boxOf(Fixture& f, gui::WindowBase& wnd)
	{
		const gui::Rect r = f.devtools.automation().screenBox(wnd);
		return { { "x", r.m_left }, { "y", r.m_top }, { "width", r.getWidth() }, { "height", r.getHeight() } };
	}

	// GameGUI.query: the first match, or every one; a selector that does
	// not parse is -32602 with the parser's reason.
	void test_query()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		const int c = f.devtools.openLoopback();
		json reply = f.call(c, "GameGUI.query", { { "selector", "Button" } });
		if (!CHECK(at(reply, "/result") == json({ { "nodeIds", { f.id("Root.Btn") } } }), "query: the first Button"))
			dump({ reply });
		reply = f.call(c, "GameGUI.query", { { "selector", "Button" }, { "all", true } });
		CHECK(at(reply, "/result/nodeIds") == json::array({ f.id("Root.Btn"), f.id("Root.Pane.Page.Far") }), "query: all: both buttons");
		CHECK(at(f.call(c, "GameGUI.query", { { "selector", "#Nothing" }, { "all", true } }), "/result/nodeIds") == json::array(),
			"query: none matched, []");
		CHECK(at(f.call(c, "GameGUI.query", { { "selector", "path:Root.Pane.Page.Far" } }), "/result/nodeIds") ==
				json::array({ f.id("Root.Pane.Page.Far") }),
			"query: a path");

		reply = f.call(c, "GameGUI.query", { { "selector", "#(" } });
		if (!CHECK(isError(reply, -32602) && errorText(reply).compare(0, 11, "#(: column ") == 0, "query: a parse error, with the parser's reason"))
			dump({ reply });
		refusedParams(f.call(c, "GameGUI.query"), "query: selector is missing");
		refusedParams(f.call(c, "GameGUI.query", { { "selector", "Button" }, { "all", 1 } }), "query: all is a boolean");
	}

	// GameGUI.describe: a node's type, name, path, box, state and every
	// property's text.
	void test_describe()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::WindowBase* btn = f.find("Root.Btn");
		if (!btn)
			return;
		const int c = f.devtools.openLoopback();
		json reply = f.call(c, "GameGUI.describe", { { "nodeId", f.id("Root.Btn") } });
		const json result = at(reply, "/result");
		const bool shape = textAt(result, "/type") == "Button" && textAt(result, "/name") == "Btn" && textAt(result, "/path") == "Root.Btn" &&
			at(result, "/box") == json({ { "x", 30 }, { "y", 30 }, { "width", 100 }, { "height", 28 } }) && at(result, "/visible") == true &&
			at(result, "/enabled") == true && at(result, "/focused") == false;
		if (!CHECK(shape, "describe: Root.Btn: Button, its path, box and state"))
			dump({ reply });
		CHECK(textAt(result, "/properties/Text") == "Click" && textAt(result, "/properties/Type") == "Button" &&
				textAt(result, "/properties/Pos") == "10 10" && textAt(result, "/properties/Size") == "100 28",
			"describe: its properties' text");

		f.system.queryInputFocus(btn);
		reply = f.call(c, "GameGUI.describe", { { "nodeId", f.id("Root.Btn") } });
		if (!CHECK(at(reply, "/result/focused") == true, "describe: focused"))
			dump({ reply });
		f.find("Root")->setEnabled(false);
		reply = f.call(c, "GameGUI.describe", { { "nodeId", f.id("Root.Btn") } });
		if (!CHECK(at(reply, "/result/enabled") == false && textAt(reply, "/result/properties/Enabled") == "1",
				"describe: disabled with its panel, though its own Enabled is 1"))
			dump({ reply });
		f.find("Root")->setEnabled(true);
		CHECK(at(f.call(c, "GameGUI.describe", { { "nodeId", f.id("Root.Cover") } }), "/result/visible") == false, "describe: the hidden cover");

		failsWith(f.call(c, "GameGUI.describe", { { "nodeId", 99999 } }), "no node with id 99999", "describe: an id never given");
		failsWith(f.call(c, "GameGUI.describe", { { "nodeId", 1 } }), "node 1 is the document, not a window", "describe: the document");
		refusedParams(f.call(c, "GameGUI.describe"), "describe: nodeId is missing");
	}

	// Counts the nodes of a getTree reply, and checks that each has its
	// fields and children.
	int countNodes(const json& node, bool properties, bool& shaped)
	{
		shaped = shaped && node.is_object() && node["nodeId"].is_number_integer() && node["type"].is_string() && node["name"].is_string() &&
			node["box"].is_object() && node["visible"].is_boolean() && node["enabled"].is_boolean() && node["children"].is_array() &&
			node.contains("properties") == properties;
		int n = 1;
		if (node.is_object() && node["children"].is_array())
			for (const json& child : node["children"])
				n += countNodes(child, properties, shaped);
		return n;
	}

	int countWindows(gui::WindowBase& wnd)
	{
		int n = 1;
		for (const gui::window_ptr& child : wnd.getChildren())
			n += countWindows(*child);
		return n;
	}

	// GameGUI.getTree: a subtree as one object, to a depth, with every
	// property's text when asked.
	void test_get_tree()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::WindowBase* root = f.find("Root");
		if (!root)
			return;
		const int c = f.devtools.openLoopback();
		json reply = f.call(c, "GameGUI.getTree", { { "selector", "#Root" }, { "depth", 1 } });
		json tree = at(reply, "/result");
		bool shaped = true;
		const int nodes = countNodes(tree, false, shaped);
		if (!CHECK(shaped && nodes == 1 + static_cast<int>(root->getChildren().size()) && at(tree, "/nodeId") == f.id("Root") &&
					textAt(tree, "/type") == "Panel" && at(tree, "/box") == boxOf(f, *root) && !tree.contains("text"),
				"getTree: Root and its children, depth 1"))
			dump({ reply });
		const json btn = at(tree, "/children/0");
		CHECK(at(btn, "/nodeId") == f.id("Root.Btn") && textAt(btn, "/text") == "Click" && at(btn, "/children") == json::array(),
			"getTree: a child with its text, and no children past the depth");
		CHECK(at(tree, "/children/6/name") == "Cover" && at(tree, "/children/6/visible") == false, "getTree: the hidden cover");

		reply = f.call(c, "GameGUI.getTree");
		tree = at(reply, "/result");
		shaped = true;
		CHECK(countNodes(tree, false, shaped) == countWindows(f.system.getRootWindow()) && shaped &&
				textAt(tree, "/name") == f.system.getRootWindow().getName(),
			"getTree: by default, the whole GUI from the root window");

		reply = f.call(c, "GameGUI.getTree", { { "selector", "#Clicks" }, { "properties", true } });
		shaped = true;
		CHECK(countNodes(at(reply, "/result"), true, shaped) == 1 && shaped && textAt(reply, "/result/properties/Text") == "0" &&
				textAt(reply, "/result/text") == "0",
			"getTree: properties when asked");
		CHECK(at(f.call(c, "GameGUI.getTree", { { "selector", "#Root" }, { "depth", 0 } }), "/result/children") == json::array(),
			"getTree: depth 0, the node alone");

		failsWith(f.call(c, "GameGUI.getTree", { { "selector", "#Nothing" } }), "#Nothing: matches nothing", "getTree: no match");
		refusedParams(f.call(c, "GameGUI.getTree", { { "selector", "#(" } }), "getTree: a parse error");
		refusedParams(f.call(c, "GameGUI.getTree", { { "depth", -2 } }), "getTree: depth below -1");
	}

	// GameGUI.getProperty: a property's text, its name in any letter case.
	void test_get_property()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		const int c = f.devtools.openLoopback();
		const int clicks = f.id("Root.Clicks");
		json reply = f.call(c, "GameGUI.getProperty", { { "nodeId", clicks }, { "name", "Text" } });
		if (!CHECK(at(reply, "/result") == json({ { "value", "0" } }), "getProperty: Text is 0"))
			dump({ reply });
		CHECK(textAt(f.call(c, "GameGUI.getProperty", { { "nodeId", clicks }, { "name", "pos" } }), "/result/value") == "120 14",
			"getProperty: pos, in any letter case");
		failsWith(f.call(c, "GameGUI.getProperty", { { "nodeId", clicks }, { "name", "Nope" } }), "Label has no property Nope",
			"getProperty: no such property");
		refusedParams(f.call(c, "GameGUI.getProperty", { { "nodeId", clicks } }), "getProperty: name is missing");
	}

	// GameGUI.setProperty: the property's text after setting it, or the
	// reason it was refused.
	void test_set_property()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		const int c = f.devtools.openLoopback();
		const int clicks = f.id("Root.Clicks");
		json reply = f.call(c, "GameGUI.setProperty", { { "nodeId", clicks }, { "name", "Text" }, { "value", "5" } });
		if (!CHECK(at(reply, "/result") == json({ { "value", "5" } }) && f.text("Root.Clicks") == "5", "setProperty: Text 5"))
			dump({ reply });
		reply = f.call(c, "GameGUI.setProperty", { { "nodeId", clicks }, { "name", "visible" }, { "value", "false" } });
		if (!CHECK(at(reply, "/result/value") == "0" && !f.find("Root.Clicks")->getVisible(), "setProperty: visible false, which reads 0"))
			dump({ reply });
		reply = f.call(c, "GameGUI.setProperty", { { "nodeId", clicks }, { "name", "Transition" }, { "value", "0.50" } });
		CHECK(at(reply, "/result/value") == "0.5", "setProperty: the text the property gives after it is set");

		failsWith(f.call(c, "GameGUI.setProperty", { { "nodeId", clicks }, { "name", "Size" }, { "value", "x" } }),
			"Size does not take \"x\": it stays \"60 20\"", "setProperty: a value refused");
		failsWith(f.call(c, "GameGUI.setProperty", { { "nodeId", clicks }, { "name", "Type" }, { "value", "Button" } }),
			"Type is read-only: it stays \"Label\"", "setProperty: a read-only property");
		failsWith(f.call(c, "GameGUI.setProperty", { { "nodeId", clicks }, { "name", "Nope" }, { "value", "1" } }),
			"Label has no property Nope", "setProperty: no such property");
		refusedParams(f.call(c, "GameGUI.setProperty", { { "nodeId", clicks }, { "name", "Text" }, { "value", 5 } }),
			"setProperty: the value is text");
	}

	// GameGUI.click: on a node by id or selector, at its middle or an
	// offset, or on a point; a double click; checked unless forced.
	void test_click()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		const int c = f.devtools.openLoopback();
		json reply = f.call(c, "GameGUI.click", { { "selector", "#Btn" } });
		if (!CHECK(isEmptyResult(reply) && f.text("Root.Clicks") == "1", "click: a selector's match, {}"))
			dump({ reply });
		CHECK(isEmptyResult(f.call(c, "GameGUI.click", { { "nodeId", f.id("Root.Btn") }, { "offset", { { "x", 2 }, { "y", 2 } } } })) &&
				f.text("Root.Clicks") == "2",
			"click: a node id, at an offset");
		CHECK(isEmptyResult(f.call(c, "GameGUI.click", { { "x", 80 }, { "y", 44 } })) && f.text("Root.Clicks") == "3", "click: a point");
		CHECK(isEmptyResult(f.call(c, "GameGUI.click", { { "selector", "#Btn" }, { "count", 2 } })) && f.text("Root.Doubles") == "1",
			"click: count 2, a double click");
		CHECK(isEmptyResult(f.call(c, "GameGUI.click", { { "selector", "#Btn" }, { "button", "right" } })), "click: the right button");
		const std::string clicked = f.text("Root.Clicks");

		failsWith(f.call(c, "GameGUI.click", { { "selector", "#Btn" }, { "offset", { { "x", 200 }, { "y", 2 } } } }),
			"Root.Btn is not under the point 230 32", "click: an offset past the node");
		failsWith(f.call(c, "GameGUI.click", { { "selector", "#Nothing" } }), "#Nothing: matches nothing", "click: no match");

		// force: the checks skipped, the click sent as a host's
		f.find("Root.Btn")->setEnabled(false);
		failsWith(f.call(c, "GameGUI.click", { { "selector", "#Btn" }, { "force", false } }), "Root.Btn is disabled",
			"click: force false: a disabled button is refused");
		CHECK(isEmptyResult(f.call(c, "GameGUI.click", { { "selector", "#Btn" }, { "force", true } })) && f.text("Root.Clicks") == clicked,
			"click: force true: sent, and the disabled button ignores it");
		f.find("Root.Btn")->setEnabled(true);

		// a node destroyed between the query and the click
		const json found = f.call(c, "GameGUI.query", { { "selector", "#Far" } });
		const json far = at(found, "/result/nodeIds/0");
		gui::WindowBase* farButton = f.find("Root.Pane.Page.Far");
		farButton->getParentConst()->remove(farButton->ptr());
		for (const bool force : { false, true })
			failsWith(f.call(c, "GameGUI.click", { { "nodeId", far }, { "force", force } }), "node " + far.dump() + " no longer exists",
				force ? "click: a destroyed node, forced, is refused" : "click: a destroyed node is refused");

		refusedParams(f.call(c, "GameGUI.click"), "click: no target");
		refusedParams(f.call(c, "GameGUI.click", { { "selector", "#Btn" }, { "nodeId", f.id("Root.Btn") } }), "click: a node id and a selector");
		refusedParams(f.call(c, "GameGUI.click", { { "x", 1 } }), "click: x with no y");
		refusedParams(f.call(c, "GameGUI.click", { { "x", 1 }, { "y", 1 }, { "selector", "#Btn" } }), "click: a point and a selector");
		refusedParams(f.call(c, "GameGUI.click", { { "x", 1 }, { "y", 1 }, { "offset", { { "x", 1 }, { "y", 1 } } } }),
			"click: an offset with a point");
		refusedParams(f.call(c, "GameGUI.click", { { "selector", "#Btn" }, { "offset", { { "x", 1 } } } }), "click: an offset with no y");
		refusedParams(f.call(c, "GameGUI.click", { { "selector", "#Btn" }, { "button", "none" } }), "click: button none");
		refusedParams(f.call(c, "GameGUI.click", { { "selector", "#Btn" }, { "count", 3 } }), "click: count 3");
		refusedParams(f.call(c, "GameGUI.click", { { "selector", "#Btn" }, { "force", "yes" } }), "click: force is a boolean");
		CHECK(f.text("Root.Clicks") == clicked, "click: refused clicks clicked nothing");
	}

	// The cover over the button is named in the error; forced, the click
	// lands on the cover.
	void test_click_covered_error_text()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		f.find("Root.Cover")->setVisible(true);
		const int c = f.devtools.openLoopback();
		failsWith(f.call(c, "GameGUI.click", { { "selector", "#Btn" } }), "Root.Btn is covered by Root.Cover", "covered: the cover is named");
		CHECK(isEmptyResult(f.call(c, "GameGUI.click", { { "selector", "#Btn" }, { "force", true } })) && f.text("Root.Clicks") == "0",
			"covered: forced, the click goes to the point, and the cover takes it");
	}

	// GameGUI.move: the pointer to a node or a point; a hidden node only
	// when forced.
	void test_move()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		const int c = f.devtools.openLoopback();
		const gui::Cursor& cursor = f.system.getCursorConst();
		CHECK(isEmptyResult(f.call(c, "GameGUI.move", { { "selector", "#Btn" } })) && cursor.getPosition() == gui::point(80.f, 44.f),
			"move: to the button's middle");
		CHECK(isEmptyResult(f.call(c, "GameGUI.move", { { "x", 5 }, { "y", 6 } })) && cursor.getPosition() == gui::point(5.f, 6.f),
			"move: to a point");
		failsWith(f.call(c, "GameGUI.move", { { "selector", "#Cover" } }), "Root.Cover is hidden", "move: force false: a hidden node");
		CHECK(isEmptyResult(f.call(c, "GameGUI.move", { { "selector", "#Cover" }, { "force", true } })) &&
				cursor.getPosition() == gui::point(90.f, 44.f),
			"move: force true: to the hidden node's middle");
	}

	// GameGUI.press: a key with modifiers held around it; GameGUI.type
	// types text; GameGUI.key presses a key alone.
	void test_press()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		f.find("Root.Edit")->setInputFocus(true);
		const int c = f.devtools.openLoopback();
		f.call(c, "GameGUI.type", { { "text", "abc" } });
		json reply = f.call(c, "GameGUI.press", { { "key", "LEFT" }, { "modifiers", { "Shift" } } });
		f.call(c, "GameGUI.type", { { "text", "x" } });
		if (!CHECK(isEmptyResult(reply) && f.text("Root.Edit") == "abx" && !f.system.isSysKeyPressed(gui::SHIFT),
				"press: Shift+Left selects c, x replaces it; Shift up after"))
			printf("  text: %s\n", f.text("Root.Edit").c_str());
		CHECK(isEmptyResult(f.call(c, "GameGUI.press", { { "key", "BACK" } })) && f.text("Root.Edit") == "ab", "press: no modifiers");
		CHECK(isEmptyResult(f.call(c, "GameGUI.press", { { "key", "a" }, { "modifiers", { "shift", "CONTROL", "Alt", "win" } } })) &&
				!f.system.isSysKeyPressed(gui::SHIFT | gui::CONTROL | gui::MENU | gui::WIN),
			"press: every modifier, in any letter case, held and let go");

		refusedParams(f.call(c, "GameGUI.press", { { "key", "Hyper" } }), "press: an unknown key");
		refusedParams(f.call(c, "GameGUI.press", { { "key", "A" }, { "modifiers", { "Hyper" } } }), "press: an unknown modifier");
		refusedParams(f.call(c, "GameGUI.press", { { "key", "A" }, { "modifiers", { "A" } } }), "press: a key that is no modifier");
		refusedParams(f.call(c, "GameGUI.press", { { "key", "A" }, { "modifiers", "Shift" } }), "press: modifiers is an array");
		refusedParams(f.call(c, "GameGUI.press"), "press: key is missing");
		CHECK(f.text("Root.Edit") == "ab", "press: refused presses typed nothing");
	}

	void test_type()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		f.find("Root.Edit")->setInputFocus(true);
		const int c = f.devtools.openLoopback();
		json reply = f.call(c, "GameGUI.type", { { "text", "h\xC3\xA9llo" } });
		if (!CHECK(isEmptyResult(reply) && f.text("Root.Edit") == "h\xC3\xA9llo", "type: UTF-8 text, typed"))
			dump({ reply });
		refusedParams(f.call(c, "GameGUI.type"), "type: text is missing");
		refusedParams(f.call(c, "GameGUI.type", { { "text", 7 } }), "type: text is a string");
	}

	void test_key()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		f.find("Root.Edit")->setInputFocus(true);
		const int c = f.devtools.openLoopback();
		f.call(c, "GameGUI.type", { { "text", "abc" } });
		json reply = f.call(c, "GameGUI.key", { { "name", "BACK" } });
		CHECK(isEmptyResult(reply) && f.text("Root.Edit") == "ab", "key: BACK deletes");
		CHECK(isEmptyResult(f.call(c, "GameGUI.key", { { "name", "8" } })) && f.text("Root.Edit") == "ab", "key: a digit is its key");
		refusedParams(f.call(c, "GameGUI.key", { { "name", "Backspace" } }), "key: an unknown name");
		refusedParams(f.call(c, "GameGUI.key"), "key: name is missing");
	}

	// GameGUI.touch: a finger down and up taps; a hidden node is touched
	// only when forced; a finger a closed connection left down is taken
	// away.
	void test_touch()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		const int c = f.devtools.openLoopback();
		json reply = f.call(c, "GameGUI.touch", { { "id", 0 }, { "phase", "down" }, { "selector", "#Btn" } });
		CHECK(isEmptyResult(reply) && isEmptyResult(f.call(c, "GameGUI.touch", { { "id", 0 }, { "phase", "up" }, { "selector", "#Btn" } })) &&
				f.text("Root.Clicks") == "1",
			"touch: down and up on the button tap it");
		CHECK(isEmptyResult(f.call(c, "GameGUI.touch", { { "id", 1 }, { "phase", "down" }, { "x", 80 }, { "y", 44 } })) &&
				isEmptyResult(f.call(c, "GameGUI.touch", { { "id", 1 }, { "phase", "move" }, { "x", 81 }, { "y", 44 } })) &&
				isEmptyResult(f.call(c, "GameGUI.touch", { { "id", 1 }, { "phase", "up" }, { "x", 81 }, { "y", 44 } })) &&
				f.text("Root.Clicks") == "2",
			"touch: at a point, down, move and up");
		failsWith(f.call(c, "GameGUI.touch", { { "id", 2 }, { "phase", "down" }, { "selector", "#Cover" } }), "Root.Cover is hidden",
			"touch: force false: a hidden node");
		CHECK(isEmptyResult(f.call(c, "GameGUI.touch", { { "id", 2 }, { "phase", "down" }, { "selector", "#Cover" }, { "force", true } })) &&
				isEmptyResult(f.call(c, "GameGUI.touch", { { "id", 2 }, { "phase", "cancel" }, { "selector", "#Cover" } })),
			"touch: force true: down on the hidden node, then cancelled");

		// a connection that closes with a finger down: it is taken away, and
		// the next finger works the GUI
		const int d = f.devtools.openLoopback();
		f.call(d, "GameGUI.touch", { { "id", 5 }, { "phase", "down" }, { "selector", "#Edit" } });
		f.devtools.closeLoopback(d);
		f.devtools.update();
		f.call(c, "GameGUI.touch", { { "id", 0 }, { "phase", "down" }, { "selector", "#Btn" } });
		f.call(c, "GameGUI.touch", { { "id", 0 }, { "phase", "up" }, { "selector", "#Btn" } });
		CHECK(f.text("Root.Clicks") == "3", "touch: a closed connection's finger is taken away");

		refusedParams(f.call(c, "GameGUI.touch", { { "id", 0 }, { "phase", "press" }, { "selector", "#Btn" } }), "touch: an unknown phase");
		refusedParams(f.call(c, "GameGUI.touch", { { "phase", "down" }, { "selector", "#Btn" } }), "touch: id is missing");
		refusedParams(f.call(c, "GameGUI.touch", { { "id", -1 }, { "phase", "down" }, { "selector", "#Btn" } }), "touch: id below 0");
	}

	// GameGUI.navigate: a pad's step or button.
	void test_navigate()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::WindowBase* check = f.find("Root.Check");
		if (!check)
			return;
		check->setInputFocus(true);
		const int c = f.devtools.openLoopback();
		const json reply = f.call(c, "GameGUI.navigate", { { "direction", "accept" } });
		const json checked = f.call(c, "GameGUI.getProperty", { { "nodeId", f.id("Root.Check") }, { "name", "Checked" } });
		if (!CHECK(isEmptyResult(reply) && at(checked, "/result/value") == "1", "navigate: accept ticks the focused check box"))
			dump({ reply, checked });
		for (const char* way : { "left", "right", "up", "down", "cancel" })
			CHECK(isEmptyResult(f.call(c, "GameGUI.navigate", { { "direction", way } })), (std::string("navigate: ") + way).c_str());
		refusedParams(f.call(c, "GameGUI.navigate", { { "direction", "back" } }), "navigate: an unknown direction");
	}

	// GameGUI.focus: the focus to a node; a hidden or disabled one refuses it.
	void test_focus()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::WindowBase* edit = f.find("Root.Edit");
		if (!edit)
			return;
		const int c = f.devtools.openLoopback();
		json reply = f.call(c, "GameGUI.focus", { { "selector", "#Edit" } });
		if (!CHECK(isEmptyResult(reply) && f.system.getWindowWithFocus() == edit, "focus: the edit box has it"))
			dump({ reply });
		CHECK(isEmptyResult(f.call(c, "GameGUI.focus", { { "nodeId", f.id("Root.Btn") } })) && f.system.getWindowWithFocus() == f.find("Root.Btn"),
			"focus: by node id");
		failsWith(f.call(c, "GameGUI.focus", { { "selector", "#Cover" } }), "Root.Cover is hidden", "focus: a hidden node");
		edit->setEnabled(false);
		failsWith(f.call(c, "GameGUI.focus", { { "selector", "#Edit" } }), "Root.Edit is disabled", "focus: a disabled node");
		CHECK(f.system.getWindowWithFocus() == f.find("Root.Btn"), "focus: refused, it stays where it was");
		refusedParams(f.call(c, "GameGUI.focus"), "focus: no node");
		refusedParams(f.call(c, "GameGUI.focus", { { "x", 1 }, { "y", 1 } }), "focus: a point is no node");
	}

	// In lockstep each action runs one step, whatever it sends (modifier
	// keys, a move before a press): the reply waits for it.
	void test_one_step_per_action()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		gui::Automation& a = f.devtools.automation();
		const int c = f.devtools.openLoopback();
		f.call(c, "GameGUI.setTimePolicy", { { "mode", "lockstep" } });
		const auto oneStep = [&](const char* method, const json& params) {
			const uint64_t before = a.stepsAsked();
			const int id = f.post(c, method, params);
			const uint64_t steps = a.stepsAsked() - before;
			const bool held = f.take(c).empty();
			const json reply = f.replyAfterFrames(c, id, 5);
			if (!CHECK(steps == 1 && held && isEmptyResult(reply), (std::string("one step: ") + method + " " + params.dump()).c_str()))
			{
				printf("  steps: %llu, held: %d\n", static_cast<unsigned long long>(steps), held ? 1 : 0);
				dump({ reply });
			}
		};
		oneStep("GameGUI.press", { { "key", "A" }, { "modifiers", { "Shift" } } });
		oneStep("GameGUI.press", { { "key", "A" }, { "modifiers", { "Shift", "Control", "Alt" } } });
		oneStep("GameGUI.click", { { "selector", "#Btn" } });
		oneStep("GameGUI.click", { { "selector", "#Btn" }, { "count", 2 } });
		oneStep("GameGUI.move", { { "selector", "#Btn" } });
		oneStep("GameGUI.focus", { { "selector", "#Edit" } });
		oneStep("GameGUI.type", { { "text", "abc" } });
		oneStep("GameGUI.key", { { "name", "BACK" } });
		oneStep("GameGUI.touch", { { "id", 0 }, { "phase", "down" }, { "selector", "#Btn" } });
		oneStep("GameGUI.touch", { { "id", 0 }, { "phase", "up" }, { "selector", "#Btn" } });
		oneStep("GameGUI.navigate", { { "direction", "down" } });

		// a refused action runs none
		const uint64_t before = a.stepsAsked();
		f.call(c, "GameGUI.click", { { "selector", "#Cover" } });
		CHECK(a.stepsAsked() == before, "one step: a refused action runs none");
	}

	// GameGUI.waitFor: a selector's state, a property's text, a Luau
	// expression; {} once it holds.
	void test_wait_for()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		const int c = f.devtools.openLoopback();
		int id = f.post(c, "GameGUI.waitFor", { { "selector", "#Cover" }, { "state", "visible" } });
		CHECK(f.take(c).empty(), "waitFor: no reply while the cover is hidden");
		f.frame();
		CHECK(f.take(c).empty(), "waitFor: nor after a frame");
		f.find("Root.Cover")->setVisible(true);
		CHECK(isEmptyResult(f.replyAfterFrames(c, id, 2)), "waitFor: {} once it shows");
		CHECK(isEmptyResult(f.replyAfterFrames(c, f.post(c, "GameGUI.waitFor", { { "selector", "#Btn" } }), 2)),
			"waitFor: attached by default");

		id = f.post(c, "GameGUI.waitFor", { { "selector", "#Clicks" }, { "property", "Text" }, { "equals", "2" } });
		f.call(c, "GameGUI.click", { { "x", 80 }, { "y", 44 }, { "force", true } });
		f.frame();
		CHECK(f.take(c).empty(), "waitFor: property: no reply while Text is 0");
		f.find("Root.Cover")->setVisible(false);
		f.call(c, "GameGUI.click", { { "selector", "#Btn" } });
		f.call(c, "GameGUI.click", { { "selector", "#Btn" } });
		CHECK(isEmptyResult(f.replyAfterFrames(c, id, 2)), "waitFor: property: {} once Text is 2");

		id = f.post(c, "GameGUI.waitFor", { { "lua", "gui:find('Root.Clicks').text == '3'" } });
		f.frame();
		CHECK(f.take(c).empty(), "waitFor: lua: no reply while it is false");
		f.call(c, "GameGUI.click", { { "selector", "#Btn" } });
		CHECK(isEmptyResult(f.replyAfterFrames(c, id, 2)), "waitFor: lua: {} once it is true");

		// a Luau expression that fails ends the wait at once
		id = f.post(c, "GameGUI.waitFor", { { "lua", "error('no')" }, { "timeoutFrames", 100 } });
		int frames = 0;
		const json failed = f.replyAfterFrames(c, id, 100, &frames);
		if (!CHECK(isError(failed, -32000) && errorText(failed) == "the expression failed: error('no'): wait:1: no" && frames == 1,
				"waitFor: lua: an error ends it after one frame, with the error"))
			dump({ failed });
		// an error whose message reads like a falsy value is still an error
		id = f.post(c, "GameGUI.waitFor", { { "lua", "error('nil', 0)" }, { "timeoutFrames", 100 } });
		const json nilError = f.replyAfterFrames(c, id, 100, &frames);
		if (!CHECK(isError(nilError, -32000) && errorText(nilError) == "the expression failed: error('nil', 0): nil" && frames == 1,
				"waitFor: lua: error('nil', 0) is a failure, not a timeout"))
		{
			printf("  frames: %d\n", frames);
			dump({ nilError });
		}

		refusedParams(f.call(c, "GameGUI.waitFor", { { "selector", "#Btn" }, { "equals", "x" } }), "waitFor: equals with no property");
		refusedParams(f.call(c, "GameGUI.waitFor", { { "selector", "#Btn" }, { "property", "Text" } }), "waitFor: property with no equals");
		refusedParams(f.call(c, "GameGUI.waitFor", { { "selector", "#Btn" }, { "property", "Text" }, { "equals", "x" }, { "state", "visible" } }),
			"waitFor: state with property");
		refusedParams(f.call(c, "GameGUI.waitFor", { { "lua", "true" }, { "selector", "#Btn" } }), "waitFor: lua with a selector");
		refusedParams(f.call(c, "GameGUI.waitFor", { { "lua", "true" }, { "state", "visible" } }), "waitFor: lua with a state");
		refusedParams(f.call(c, "GameGUI.waitFor", { { "lua", 1 } }), "waitFor: lua is text");
		refusedParams(f.call(c, "GameGUI.waitFor", { { "selector", "#(" }, { "property", "Text" }, { "equals", "x" } }),
			"waitFor: a property wait's selector that does not parse");
	}

	// A wait that times out says what it saw last.
	void test_wait_for_timeout_detail()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		const int c = f.devtools.openLoopback();
		struct Case
		{
			json params;
			std::string message;
		};
		const Case cases[] = {
			{ { { "selector", "#Btn" }, { "state", "hidden" }, { "timeoutFrames", 3 } }, "timed out after 3 frames: Root.Btn: visible, enabled" },
			{ { { "selector", "#Nothing" }, { "timeoutFrames", 2 } }, "timed out after 2 frames: #Nothing: matches nothing" },
			{ { { "selector", "#Clicks" }, { "property", "Text" }, { "equals", "9" }, { "timeoutFrames", 2 } },
				"timed out after 2 frames: Root.Clicks: visible, enabled, Text = \"0\"" },
			{ { { "lua", "1 == 2" }, { "timeoutFrames", 2 } }, "timed out after 2 frames: 1 == 2: false" },
			{ { { "lua", "nil" }, { "timeoutFrames", 1 } }, "timed out after 1 frames: nil: nil" },
		};
		for (const Case& k : cases)
		{
			const int id = f.post(c, "GameGUI.waitFor", k.params);
			const int frames = k.params["timeoutFrames"].get<int>();
			int ran = 0;
			const json reply = f.replyAfterFrames(c, id, 10, &ran);
			if (!CHECK(ran == frames && isError(reply, -32000) && errorText(reply) == k.message,
					("timeout detail: " + k.params.dump()).c_str()))
			{
				printf("  frames: %d\n", ran);
				dump({ reply });
			}
		}
	}

	// GameGUI.waitForIdle: {} once nothing moves, after a frame is drawn.
	void test_wait_for_idle()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		const int c = f.devtools.openLoopback();
		f.system.draw();
		const int id = f.post(c, "GameGUI.waitForIdle");
		f.frame();
		CHECK(f.take(c).empty(), "waitForIdle: not before a frame is drawn");
		f.system.draw();
		CHECK(isEmptyResult(f.replyAfterFrames(c, id, 2)), "waitForIdle: {} once one is");

		f.system.draw();
		const int late = f.post(c, "GameGUI.waitForIdle", { { "timeoutFrames", 2 } });
		const json reply = f.replyAfterFrames(c, late, 5);
		failsWith(reply, "timed out after 2 frames: no frame drawn since the wait began", "waitForIdle: the frames run out");
		refusedParams(f.call(c, "GameGUI.waitForIdle", { { "timeoutFrames", 0 } }), "waitForIdle: timeoutFrames 0");
	}

	// GameGUI.setTimePolicy: lockstep with its step, and real time.
	void test_set_time_policy()
	{
		Fixture f;
		gui::Automation& a = f.devtools.automation();
		const int c = f.devtools.openLoopback();
		CHECK(isEmptyResult(f.call(c, "GameGUI.setTimePolicy", { { "mode", "lockstep" } })) && a.timeMode() == gui::TimeMode::Lockstep &&
				a.timeStep() == 1.f / 60.f,
			"setTimePolicy: lockstep, 1/60 s by default");
		CHECK(isEmptyResult(f.call(c, "GameGUI.setTimePolicy", { { "mode", "lockstep" }, { "step", 0.02 } })) && a.timeStep() == 0.02f,
			"setTimePolicy: a step of 0.02 s");
		const double clock = f.system.getClock();
		f.frame(0.5f);
		CHECK(f.system.getClock() == clock, "setTimePolicy: in lockstep a host frame moves nothing");
		CHECK(isEmptyResult(f.call(c, "GameGUI.setTimePolicy", { { "mode", "real" } })) && a.timeMode() == gui::TimeMode::Real, "setTimePolicy: real");
		refusedParams(f.call(c, "GameGUI.setTimePolicy", { { "mode", "fast" } }), "setTimePolicy: an unknown mode");
	}

	// GameGUI.step: {} once the frames ran.
	void test_step()
	{
		Fixture f;
		const int c = f.devtools.openLoopback();
		f.call(c, "GameGUI.setTimePolicy", { { "mode", "lockstep" } });
		const double clock = f.system.getClock();
		const int id = f.post(c, "GameGUI.step", { { "frames", 3 } });
		CHECK(f.take(c).empty(), "step: no reply before the frames ran");
		int frames = 0;
		const json reply = f.replyAfterFrames(c, id, 10, &frames);
		CHECK(isEmptyResult(reply) && frames == 3 && std::fabs(f.system.getClock() - clock - 3.0 / 60.0) < 1e-6,
			"step: {} after three frames of 1/60 s");
	}

	// A command after a step waits for its frames: describe's reply comes
	// after the five host ticks step 5 asked for.
	void test_step_blocks_queue()
	{
		Fixture f;
		if (!f.load("automation/input.xml"))
			return;
		const int c = f.devtools.openLoopback();
		f.call(c, "GameGUI.setTimePolicy", { { "mode", "lockstep" } });
		const int step = f.post(c, "GameGUI.step", { { "frames", 5 } });
		const int describe = f.post(c, "GameGUI.describe", { { "nodeId", f.id("Root.Btn") } });
		CHECK(f.take(c).empty(), "step blocks: nothing before the frames");
		std::vector<json> got;
		int ticks = 0;
		while (got.empty() && ticks < 10)
		{
			f.frame();
			++ticks;
			got = f.take(c);
		}
		if (!CHECK(ticks == 5 && got.size() == 2 && got[0]["id"] == step && isEmptyResult(got[0]) && got[1]["id"] == describe &&
					textAt(got[1], "/result/path") == "Root.Btn",
				"step blocks: after five ticks, the step's reply, then describe's"))
		{
			printf("  ticks: %d\n", ticks);
			dump(got);
		}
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

	// A screenshot reply's PNG, decoded; its width and height must be the
	// reply's.
	bool replyImage(const json& reply, std::vector<unsigned char>& rgba, int& width, int& height)
	{
		return decodePng(base64Decode(textAt(reply, "/result/data")), rgba, width, height) && at(reply, "/result/width") == width &&
			at(reply, "/result/height") == height;
	}

	// GameGUI.screenshot: the frame, as a PNG with its size; one reply
	// whatever the host does with the frame.
	void test_screenshot()
	{
		Fixture f;
		std::vector<gui::Automation::FramePixels> frames;
		f.devtools.setFrameCapture([&frames](gui::Automation::FramePixels done) { frames.push_back(std::move(done)); });
		const int c = f.devtools.openLoopback();
		const int id = f.post(c, "GameGUI.screenshot");
		if (!CHECK(f.take(c).empty() && frames.size() == 1, "screenshot: no reply before the frame"))
			return;
		frames[0](true, gradient(4, 3), 4, 3);
		std::vector<json> got = f.take(c);
		std::vector<unsigned char> pixels;
		int width = 0;
		int height = 0;
		if (!CHECK(got.size() == 1 && got[0]["id"] == id && replyImage(got[0], pixels, width, height) && width == 4 && height == 3 &&
					pixels == gradient(4, 3),
				"screenshot: the whole frame, 4x3"))
			dump(got);

		f.devtools.setFrameCapture([](gui::Automation::FramePixels) {});
		got = f.take(c);
		const json dropped = f.call(c, "GameGUI.screenshot");
		failsWith(dropped, "the host dropped the frame", "screenshot: a frame the host drops");
		CHECK(f.take(c).empty(), "screenshot: answered once");

		f.devtools.setFrameCapture([](gui::Automation::FramePixels) { throw std::runtime_error("the readback failed"); });
		f.post(c, "GameGUI.screenshot");
		got = f.take(c);
		if (!CHECK(got.size() == 1 && isError(got[0], -32603) && errorText(got[0]) == "the readback failed",
				"screenshot: a hook that throws: one reply, what it threw"))
			dump(got);

		gui::Automation::FramePixels late;
		f.devtools.setFrameCapture([&late](gui::Automation::FramePixels done) { late = std::move(done); });
		gui::WindowBase* empty = f.system.createWindow(&f.system.getRootWindow(), "Empty", "Panel");
		empty->setArea(gui::Rect(5.f, 5.f, 5.f, 30.f));
		failsWith(f.call(c, "GameGUI.screenshot", { { "nodeId", f.id("Empty") } }), "Empty has no width or height: nothing to capture",
			"screenshot: a node with no width");
		CHECK(!late, "screenshot: refused, no frame asked for");
	}

	// A node's screenshot: the frame cut to its box times the pixel scale.
	void test_screenshot_node_crop()
	{
		Fixture f;
		std::vector<gui::Automation::FramePixels> frames;
		f.devtools.setFrameCapture([&frames](gui::Automation::FramePixels done) { frames.push_back(std::move(done)); });
		gui::WindowBase* node = f.system.createWindow(&f.system.getRootWindow(), "Shot", "Panel");
		node->setArea(gui::Rect(10.f, 10.f, 30.f, 30.f));
		const int c = f.devtools.openLoopback();
		const int id = f.post(c, "GameGUI.screenshot", { { "nodeId", f.id("Shot") } });
		if (!CHECK(f.take(c).empty() && frames.size() == 1, "crop: the frame is asked for"))
			return;
		frames.back()(true, gradient(100, 100), 100, 100);
		std::vector<json> got = f.take(c);
		std::vector<unsigned char> pixels;
		int width = 0;
		int height = 0;
		if (!CHECK(got.size() == 1 && got[0]["id"] == id && replyImage(got[0], pixels, width, height) && width == 20 && height == 20,
				"crop: box 10,10,20,20 at scale 1 of a 100x100 frame is 20x20"))
			dump(got);
		CHECK(pixels.size() == 20u * 20u * 4u && pixels[0] == 10 && pixels[1] == 10 && pixels[(19 * 20 + 19) * 4] == 29 &&
				pixels[(19 * 20 + 19) * 4 + 1] == 29,
			"crop: its pixels are the frame's 10..29");

		// the pixel scale read when the frame comes
		f.post(c, "GameGUI.screenshot", { { "nodeId", f.id("Shot") } });
		f.system.getWindowManager().setPixelScale(2.f);
		frames.back()(true, gradient(100, 100), 100, 100);
		got = f.take(c);
		CHECK(got.size() == 1 && replyImage(got[0], pixels, width, height) && width == 40 && height == 40 && pixels[0] == 20 && pixels[1] == 20,
			"crop: at scale 2, 40x40 from 20,20");
		f.post(c, "GameGUI.screenshot", { { "nodeId", f.id("Shot") } });
		f.system.getWindowManager().setPixelScale(1.f);
		frames.back()(true, gradient(50, 50), 50, 50);
		got = f.take(c);
		CHECK(got.size() == 1 && replyImage(got[0], pixels, width, height) && width == 20 && height == 20 && pixels[0] == 10 && pixels[1] == 10,
			"crop: back on the 1x display, 20x20 from 10,10");

		// a node off the frame
		node->setArea(gui::Rect(200.f, 200.f, 220.f, 220.f));
		f.post(c, "GameGUI.screenshot", { { "nodeId", f.id("Shot") } });
		frames.back()(true, gradient(100, 100), 100, 100);
		got = f.take(c);
		if (!CHECK(got.size() == 1 && isError(got[0], -32000) && errorText(got[0]) == "the clip holds no pixel of the 100x100 frame",
				"crop: a node off the frame"))
			dump(got);
	}

	// GameGUI.exit: {} goes out, and the host reads the code.
	void test_exit()
	{
		Fixture f;
		int code = -1;
		CHECK(!f.devtools.exitRequested(code), "exit: none asked for at first");
		const int c = f.devtools.openLoopback();
		json reply = f.call(c, "GameGUI.exit", { { "code", 3 } });
		if (!CHECK(isEmptyResult(reply) && f.devtools.exitRequested(code) && code == 3, "exit: {}, and the host reads code 3"))
			dump({ reply });
		CHECK(isEmptyResult(f.call(c, "GameGUI.exit")) && f.devtools.exitRequested(code) && code == 0, "exit: code 0 by default");
		refusedParams(f.call(c, "GameGUI.exit", { { "code", 256 } }), "exit: a code past 255");
		refusedParams(f.call(c, "GameGUI.exit", { { "code", -1 } }), "exit: a code below 0");
	}
}

int main(int argc, char** argv)
{
	if (argc < 3)
	{
		printf("usage: devtools_gamegui_test <bin/data directory> <tests/data directory>\n");
		return 1;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	g_root = argv[1];
	if (g_root.empty() || g_root[g_root.size() - 1] != '/')
		g_root += '/';
	g_testRoot = argv[2];
	if (g_testRoot.empty() || g_testRoot[g_testRoot.size() - 1] != '/')
		g_testRoot += '/';

	test_query();
	test_describe();
	test_get_tree();
	test_get_property();
	test_set_property();
	test_click();
	test_click_covered_error_text();
	test_move();
	test_press();
	test_type();
	test_key();
	test_touch();
	test_navigate();
	test_focus();
	test_one_step_per_action();
	test_wait_for();
	test_wait_for_timeout_detail();
	test_wait_for_idle();
	test_set_time_policy();
	test_step();
	test_step_blocks_queue();
	test_screenshot();
	test_screenshot_node_crop();
	test_exit();

	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
