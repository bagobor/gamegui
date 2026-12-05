// The GameGUI domain: gamegui's own methods for test clients, as
// docs/devtools-protocol.md describes them. Nodes are found by selectors
// (selector.h), described, and read as a tree; properties are read and set
// through the props registry; the actions go through the automation with
// its checks, which force skips; waits, time and screenshots; and the exit
// a client asks of the host.
//
// Coordinates are in GUI units from the screen's top left. In lockstep each
// action is one step, whatever it sends (the modifier keys around a key,
// the move before a press: Automation::StepBatch), and the reply waits for
// that step (Core::pump).

#include "core.h"
#include "domain_common.h"
#include "input_mapping.h"
#include "json_text.h"
#include "session.h"

#include "guilib/src/keynames.h"
#include "guilib/src/properties.h"
#include "guilib/src/selector.h"
#include "guilib/src/system.h"
#include "guilib/src/window.h"

#include <cctype>
#include <climits>
#include <cmath>
#include <string>
#include <vector>

namespace gui::devtools
{

namespace
{
	// A GUI unit as JSON: a whole one as an integer, as the layouts write
	// most.
	json unitsValue(float v)
	{
		const double d = v;
		if (std::fabs(d) < 1e9 && std::nearbyint(d) == d)
			return static_cast<long long>(d);
		return d;
	}

	json boxOf(const Rect& r)
	{
		return { { "x", unitsValue(r.m_left) }, { "y", unitsValue(r.m_top) }, { "width", unitsValue(r.getWidth()) },
			{ "height", unitsValue(r.getHeight()) } };
	}

	// Every property's text, by its name.
	json propertiesJson(const props::object_ref& obj)
	{
		json out = json::object();
		for (const props::property* p : propertiesOf(obj))
			out[jsonSafe(p->name)] = jsonSafe(propertyText(*p, obj));
		return out;
	}

	std::string upperCase(std::string text)
	{
		for (char& c : text)
			c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
		return text;
	}

	// The windows selector matches in the whole GUI, in document order:
	// the first, or all. A selector that does not parse is -32602
	// "<selector>: <the parser's reason>".
	std::vector<WindowBase*> select(Command& cmd, const std::string& selector, bool all)
	{
		std::string error;
		const std::vector<WindowBase*> found = cmd.core.automation().query(selector, nullptr, all, error);
		if (!error.empty())
			throw invalid(jsonSafe(selector) + ": " + jsonSafe(error));
		return found;
	}

	// The first window selector matches; -32000 "<selector>: matches
	// nothing" when none does.
	WindowBase& firstMatch(Command& cmd, const std::string& selector)
	{
		const std::vector<WindowBase*> found = select(cmd, selector, false);
		if (found.empty())
			throw failed(jsonSafe(selector) + ": matches nothing");
		return *found.front();
	}

	// The node a command names: nodeId, or the first match of selector.
	// An id is checked before anything else is done with it: a window
	// since destroyed is "node <id> no longer exists" (Command::window).
	WindowBase& nodeParam(Command& cmd)
	{
		const bool byId = cmd.has("nodeId");
		const bool bySelector = cmd.has("selector");
		if (byId && bySelector)
			throw invalid("nodeId and selector: give one of them");
		if (byId)
			return cmd.window("nodeId");
		if (!bySelector)
			throw invalid("nodeId or selector is missing");
		return firstMatch(cmd, cmd.string("selector"));
	}

	// Where an action goes: a node (nodeId or selector), at its middle or
	// at offset {x, y} from its top left, checked unless force; or a point
	// {x, y}, never checked. Every param is read before the node is looked
	// up, so a bad one is -32602 whatever became of the node.
	Target targetParam(Command& cmd)
	{
		const bool byPoint = cmd.has("x") || cmd.has("y");
		const bool byNode = cmd.has("nodeId") || cmd.has("selector");
		if (!byPoint && !byNode)
			throw invalid("nodeId, selector, or x and y is missing");
		if (byPoint && byNode)
			throw invalid("a point (x and y) and a node (nodeId or selector): give one of them");
		const bool force = cmd.boolean("force", false);
		Target target;
		if (byPoint)
		{
			if (cmd.has("offset"))
				throw invalid("offset is from a node's top left: a point takes none");
			target.at = point(static_cast<float>(numberField(cmd.params, "x", "", true)), static_cast<float>(numberField(cmd.params, "y", "", true)));
			return target;
		}
		if (cmd.has("offset"))
		{
			const json& offset = cmd.object("offset");
			target.hasOffset = true;
			target.offset = point(static_cast<float>(numberField(offset, "x", "offset.", true)),
				static_cast<float>(numberField(offset, "y", "offset.", true)));
		}
		target.force = force;
		target.window = &nodeParam(cmd);
		return target;
	}

	int buttonParam(Command& cmd)
	{
		const std::string name = cmd.string("button", "left");
		if (name == "left")
			return button_left;
		if (name == "middle")
			return button_middle;
		if (name == "right")
			return button_right;
		throw invalid("button must be left, middle or right");
	}

	// A key by its name (keynames.h), in any letter case.
	EventArgs::Keys keyNamed(Command& cmd, const std::string& name, const std::string& param)
	{
		EventArgs::Keys key = EventArgs::Keys();
		if (!keyFromName(upperCase(name), key, &cmd.core.system()))
			throw invalid(param + " \"" + jsonSafe(name) +
				"\" is no key: give a letter, a digit, a name such as RETURN, BACK or LEFT, or a key code from 10 to 255");
		return key;
	}

	// modifiers: names of modifier keys, as CDP's bitmask (HeldModifiers).
	int modifiersParam(Command& cmd)
	{
		const json& names = cmd.array("modifiers");
		int bits = 0;
		for (size_t i = 0; i < names.size(); ++i)
		{
			const std::string param = "modifiers[" + std::to_string(i) + "]";
			if (!names[i].is_string())
				throw invalid(param + " must be a string");
			EventArgs::Keys key = EventArgs::Keys();
			const int bit = keyFromName(upperCase(names[i].get<std::string>()), key, &cmd.core.system()) ? modifierOf(key) : 0;
			if (bit == 0)
				throw invalid(param + " must be Shift, Control, Alt, Win, Command or Word");
			bits |= bit;
		}
		return bits;
	}

	// GameGUI.query {selector, all = false}: {nodeIds}, the first match or
	// every one, in document order; [] for none.
	json query(Command& cmd)
	{
		const std::string selector = cmd.string("selector");
		const bool all = cmd.boolean("all", false);
		json ids = json::array();
		for (WindowBase* wnd : select(cmd, selector, all))
			ids.push_back(cmd.nodeId(*wnd));
		return { { "nodeIds", std::move(ids) } };
	}

	// GameGUI.describe {nodeId}: the node's type, name, path, box, state,
	// and every property's text.
	json describe(Command& cmd)
	{
		WindowBase& wnd = cmd.window("nodeId");
		Automation& a = cmd.core.automation();
		return {
			{ "type", jsonSafe(wnd.getType()) },
			{ "name", jsonSafe(wnd.getName()) },
			{ "path", jsonSafe(a.pathOf(wnd)) },
			{ "box", boxOf(a.screenBox(wnd)) },
			{ "visible", isShown(wnd) },
			{ "enabled", wnd.isEnabled() },
			{ "focused", cmd.core.system().getWindowWithFocus() == &wnd },
			{ "properties", propertiesJson(windowProperties(wnd)) },
		};
	}

	// One node of getTree's reply and, to depth more levels (all when
	// below 0), the nodes under it.
	json treeNode(Command& cmd, WindowBase& wnd, long long depth, bool properties)
	{
		Automation& a = cmd.core.automation();
		const props::object_ref obj = windowProperties(wnd);
		json node = {
			{ "nodeId", cmd.nodeId(wnd) },
			{ "type", jsonSafe(wnd.getType()) },
			{ "name", jsonSafe(wnd.getName()) },
			{ "box", boxOf(a.screenBox(wnd)) },
			{ "visible", isShown(wnd) },
			{ "enabled", wnd.isEnabled() },
		};
		const props::property& text = obj.type().get("Text");
		if (text)
			node["text"] = jsonSafe(propertyText(text, obj));
		if (properties)
			node["properties"] = propertiesJson(obj);
		json children = json::array();
		if (depth != 0)
		{
			for (const window_ptr& child : wnd.getChildren())
				children.push_back(treeNode(cmd, *child, depth < 0 ? depth : depth - 1, properties));
		}
		node["children"] = std::move(children);
		return node;
	}

	// GameGUI.getTree {selector = "", depth = -1, properties = false}: the
	// first match's subtree (the root window's for ""), depth levels down
	// (all for -1), as nested nodes.
	json getTree(Command& cmd)
	{
		const std::string selector = cmd.string("selector", "");
		const long long depth = cmd.integer("depth", -1, -1, INT_MAX);
		const bool properties = cmd.boolean("properties", false);
		WindowBase& top = selector.empty() ? cmd.core.system().getRootWindow() : firstMatch(cmd, selector);
		return treeNode(cmd, top, depth, properties);
	}

	// The property name names on wnd, in any letter case; -32000
	// "<Type> has no property <name>" for none.
	const props::property& propertyNamed(WindowBase& wnd, const props::object_ref& obj, const std::string& name)
	{
		const props::property* p = findProperty(obj, name);
		if (!p)
			throw failed(jsonSafe(wnd.getType()) + " has no property " + jsonSafe(name));
		return *p;
	}

	// GameGUI.getProperty {nodeId, name}: {value}, the property's text.
	json getProperty(Command& cmd)
	{
		const std::string name = cmd.string("name");
		WindowBase& wnd = cmd.window("nodeId");
		const props::object_ref obj = windowProperties(wnd);
		return { { "value", jsonSafe(propertyText(propertyNamed(wnd, obj, name), obj)) } };
	}

	// GameGUI.setProperty {nodeId, name, value}: {value}, the property's
	// text once set, as the property gives it back ("0.5" for "0.50").
	// Refused as setProperties refuses.
	json setProperty(Command& cmd)
	{
		const std::string name = cmd.string("name");
		const std::string value = cmd.string("value");
		WindowBase& wnd = cmd.window("nodeId");
		// a property's setter may take the window out of the tree
		const window_ptr held = wnd.ptr();
		setProperties(cmd.core, wnd, { { name, value } });
		const props::object_ref obj = windowProperties(wnd);
		return { { "value", jsonSafe(propertyText(propertyNamed(wnd, obj, name), obj)) } };
	}

	// GameGUI.click {nodeId | selector | x and y, offset, button = "left",
	// count = 1, force = false}: a click, or with count 2 a double click.
	json click(Command& cmd)
	{
		const int button = buttonParam(cmd);
		const int count = static_cast<int>(cmd.integer("count", 1, 1, 2));
		const Target target = targetParam(cmd);
		Automation& a = cmd.core.automation();
		const Automation::StepBatch batch(a);
		acted(a.click(target, button, count));
		return json::object();
	}

	// GameGUI.move {nodeId | selector | x and y, offset, force = false}: the
	// pointer to the target.
	json movePointer(Command& cmd)
	{
		const Target target = targetParam(cmd);
		Automation& a = cmd.core.automation();
		const Automation::StepBatch batch(a);
		acted(a.move(target));
		return json::object();
	}

	// GameGUI.press {key, modifiers = []}: the key pressed and released, the
	// modifiers held down around it and let go after, also when it fails.
	// A modifier the key is itself is not held again.
	json press(Command& cmd)
	{
		const EventArgs::Keys key = keyNamed(cmd, cmd.string("key"), "key");
		const int modifiers = modifiersParam(cmd) & ~modifierOf(key);
		Automation& a = cmd.core.automation();
		const Automation::StepBatch batch(a);
		const HeldModifiers held(cmd.core.system(), a, modifiers);
		acted(held.result());
		acted(a.key(key));
		return json::object();
	}

	// GameGUI.type {text}: the text typed into the window with the focus,
	// one character at a time.
	json typeText(Command& cmd)
	{
		const std::string text = cmd.string("text");
		Automation& a = cmd.core.automation();
		const Automation::StepBatch batch(a);
		acted(a.text(text));
		return json::object();
	}

	// GameGUI.key {name}: the key pressed and released, alone.
	json tapKey(Command& cmd)
	{
		const EventArgs::Keys key = keyNamed(cmd, cmd.string("name"), "name");
		Automation& a = cmd.core.automation();
		const Automation::StepBatch batch(a);
		acted(a.key(key));
		return json::object();
	}

	// GameGUI.touch {id, phase, nodeId | selector | x and y, offset, force
	// = false}: a finger going down, moving, lifting or taken away. Only a
	// finger going down is checked. The connection's fingers down are
	// taken away when it closes (inputClosed).
	json touch(Command& cmd)
	{
		const int id = static_cast<int>(cmd.integer("id", 0, INT_MAX));
		const std::string phaseName = cmd.string("phase");
		touch_phase phase = touch_began;
		if (phaseName == "down")
			phase = touch_began;
		else if (phaseName == "move")
			phase = touch_moved;
		else if (phaseName == "up")
			phase = touch_ended;
		else if (phaseName == "cancel")
			phase = touch_cancelled;
		else
			throw invalid("phase must be down, move, up or cancel");
		const Target target = targetParam(cmd);
		Automation& a = cmd.core.automation();
		Session& session = cmd.session;
		const Automation::StepBatch batch(a);
		if (phase == touch_ended || phase == touch_cancelled)
		{
			// forgotten first: a finger the system refuses to lift is no
			// longer the connection's to take away
			session.touches.erase(id);
			acted(a.touch(id, phase, target));
			return json::object();
		}
		acted(a.touch(id, phase, target));
		if (phase == touch_began || session.touches.count(id))
			session.touches[id] = a.targetPoint(target);
		return json::object();
	}

	// GameGUI.navigate {direction}: a pad's step left, right, up or down, or
	// its accept or cancel button pressed and released.
	json navigate(Command& cmd)
	{
		static const std::pair<const char*, nav_code> kDirections[] = {
			{ "left", nav_left },
			{ "right", nav_right },
			{ "up", nav_up },
			{ "down", nav_down },
			{ "accept", nav_accept },
			{ "cancel", nav_cancel },
		};
		const std::string direction = cmd.string("direction");
		for (const auto& d : kDirections)
		{
			if (direction != d.first)
				continue;
			Automation& a = cmd.core.automation();
			const Automation::StepBatch batch(a);
			acted(a.navigate(d.second));
			return json::object();
		}
		throw invalid("direction must be left, right, up, down, accept or cancel");
	}

	// GameGUI.focus {nodeId | selector}: the focus to the node
	// (Automation::focus).
	json focus(Command& cmd)
	{
		WindowBase& wnd = nodeParam(cmd);
		Automation& a = cmd.core.automation();
		const Automation::StepBatch batch(a);
		acted(a.focus(wnd));
		return json::object();
	}

	// Starts cond for timeoutFrames (600 by default) and answers {} when it
	// holds; when the frames run out, -32000 "timed out after <n> frames:
	// <what the wait saw last>". A Luau expression that fails ends the wait
	// at once: "the expression failed: <lua>: <error>".
	json startWait(Command& cmd, const WaitCondition& cond)
	{
		const unsigned frames = static_cast<unsigned>(cmd.integer("timeoutFrames", 600, 1, UINT_MAX));
		// a Luau wait that ran out of frames saw a value that is nil or
		// false; anything else it saw is the expression's error
		const bool lua = cond.kind == WaitCondition::LuaTruthy;
		const std::string nil = cond.lua + ": nil";
		const std::string no = cond.lua + ": false";
		Core* core = &cmd.core;
		const Later later = cmd.defer();
		std::string why;
		const int started = core->wait(cmd.session, cond, frames,
			[core, later, frames, lua, nil, no](bool ok, const std::string& detail) {
				if (ok)
					core->answer(later, json::object());
				else if (lua && detail != nil && detail != no)
					core->answerError(later, kServerError, "the expression failed: " + jsonSafe(detail));
				else
					core->answerError(later, kServerError, "timed out after " + std::to_string(frames) + " frames: " + jsonSafe(detail));
			},
			why);
		if (!started)
			core->answerError(later, kServerError, jsonSafe(why));
		return json();
	}

	// GameGUI.waitFor {selector, state = "attached", property, equals, lua,
	// timeoutFrames = 600}: a selector's first match in a state, or with a
	// property whose text is equals; or a Luau expression that is truthy.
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
		if (cmd.has("lua"))
		{
			if (cmd.has("selector") || cmd.has("state") || cmd.has("property") || cmd.has("equals"))
				throw invalid("lua takes no selector, state, property or equals");
			cond.kind = WaitCondition::LuaTruthy;
			cond.lua = cmd.string("lua");
			return startWait(cmd, cond);
		}

		cond.selector = cmd.string("selector");
		if (cmd.has("property") || cmd.has("equals"))
		{
			if (cmd.has("state"))
				throw invalid("state and property: give one of them");
			cond.kind = WaitCondition::PropertyEquals;
			cond.property = cmd.string("property");
			cond.value = cmd.string("equals");
		}
		else
		{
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
				throw invalid("state must be attached, detached, visible, hidden, enabled, disabled or focused");
		}
		Selector parsed;
		std::string error;
		if (!parseSelector(cond.selector, parsed, error))
			throw invalid(jsonSafe(cond.selector) + ": " + jsonSafe(error));
		return startWait(cmd, cond);
	}

	// GameGUI.waitForIdle {timeoutFrames = 600}: {} once nothing on the
	// screen moves by itself, after a frame drawn since the wait began
	// (Automation::isIdle).
	json waitForIdle(Command& cmd)
	{
		WaitCondition cond;
		cond.kind = WaitCondition::Idle;
		return startWait(cmd, cond);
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
			throw invalid("mode must be \"real\" or \"lockstep\"");
		return json::object();
	}

	// GameGUI.step {frames}: {} once the frames ran (Core::pump holds the
	// reply, and the connection's next commands, until then).
	json step(Command& cmd)
	{
		const unsigned frames = static_cast<unsigned>(cmd.integer("frames", 0, UINT_MAX));
		// a detached automation would take the steps and never run them
		if (!cmd.core.attached())
			throw failed("the automation is detached from its system: no steps run");
		cmd.core.automation().step(frames);
		return json::object();
	}

	// GameGUI.screenshot {nodeId}: the next frame drawn in full, or the
	// node's box of it, as {data, width, height} (replyWithFrame).
	json screenshot(Command& cmd)
	{
		Clip clip;
		if (cmd.has("nodeId"))
		{
			WindowBase& wnd = cmd.window("nodeId");
			const Rect box = cmd.core.automation().screenBox(wnd);
			if (!(box.getWidth() > 0 && box.getHeight() > 0))
				throw failed(jsonSafe(cmd.core.automation().pathOf(wnd)) + " has no width or height: nothing to capture");
			clip.set = true;
			clip.x = box.m_left;
			clip.y = box.m_top;
			clip.width = box.getWidth();
			clip.height = box.getHeight();
		}
		replyWithFrame(cmd, clip, true);
		return json();
	}

	// GameGUI.exit {code = 0}: {}, and the host is asked to quit with code
	// (DevTools::exitRequested).
	json exitHost(Command& cmd)
	{
		cmd.core.requestExit(static_cast<int>(cmd.integer("code", 0, 0, 255)));
		return json::object();
	}
}

void addGameGuiMethods(Methods& m)
{
	m["GameGUI.query"] = &query;
	m["GameGUI.describe"] = &describe;
	m["GameGUI.getTree"] = &getTree;
	m["GameGUI.getProperty"] = &getProperty;
	m["GameGUI.setProperty"] = &setProperty;
	m["GameGUI.click"] = &click;
	m["GameGUI.move"] = &movePointer;
	m["GameGUI.press"] = &press;
	m["GameGUI.type"] = &typeText;
	m["GameGUI.key"] = &tapKey;
	m["GameGUI.touch"] = &touch;
	m["GameGUI.navigate"] = &navigate;
	m["GameGUI.focus"] = &focus;
	m["GameGUI.waitFor"] = &waitFor;
	m["GameGUI.waitForIdle"] = &waitForIdle;
	m["GameGUI.setTimePolicy"] = &setTimePolicy;
	m["GameGUI.step"] = &step;
	m["GameGUI.screenshot"] = &screenshot;
	m["GameGUI.exit"] = &exitHost;
}

}
