// The Input domain: CDP's input events, as a host sends its own.
//
// Point input, in GUI units from the screen's top left: no window is
// aimed at, so no actionability check runs (GameGUI's actions have them).
// Modifiers (Alt 1, Ctrl 2, Meta 4, Shift 8) are held down around the
// event and let go after it, also when it fails (HeldModifiers). In
// lockstep one event runs one step, whatever it sends (the modifier keys
// around it, the move before a press: Automation::StepBatch), and the
// reply waits for that step (Core::pump).

#include "core.h"
#include "domain_common.h"
#include "input_mapping.h"
#include "session.h"

#include "guilib/src/system.h"

#include <climits>
#include <initializer_list>
#include <set>
#include <string>
#include <vector>

namespace gui::devtools
{

namespace
{
	// A coordinate in GUI units: params[key], which must be there.
	float coordinate(Command& cmd, const char* key)
	{
		if (!cmd.has(key))
			throw invalid(std::string(key) + " is missing");
		return static_cast<float>(cmd.number(key, 0, -1e9, 1e9));
	}

	int modifiersParam(Command& cmd)
	{
		return static_cast<int>(cmd.integer("modifiers", 0, 0, kAllModifiers));
	}

	// Input.dispatchMouseEvent {type, x, y, button, clickCount, deltaX,
	// deltaY, modifiers}. A press whose clickCount is even is the second of
	// a double click (mouse_dbclick). The wheel turns one step an event, the
	// way deltaY points (above 0 scrolls down); gamegui has no wheel to the
	// side, and with both deltas 0 the event is a move.
	json dispatchMouseEvent(Command& cmd)
	{
		const std::string type = cmd.string("type");
		MouseInput input;
		if (type == "mousePressed")
			input.kind = MouseInput::Press;
		else if (type == "mouseReleased")
			input.kind = MouseInput::Release;
		else if (type == "mouseMoved")
			input.kind = MouseInput::Move;
		else if (type == "mouseWheel")
			input.kind = MouseInput::Wheel;
		else
			throw invalid("type must be mousePressed, mouseReleased, mouseMoved or mouseWheel");
		const point at(coordinate(cmd, "x"), coordinate(cmd, "y"));
		const int modifiers = modifiersParam(cmd);
		input.button = mouseButton(cmd.string("button", "none"), "button");
		if ((input.kind == MouseInput::Press || input.kind == MouseInput::Release) && input.button < 0)
			throw invalid("button must be left, middle or right for " + type);
		const long long clicks = cmd.integer("clickCount", 0, 0, INT_MAX);
		input.count = clicks > 0 && clicks % 2 == 0 ? 2 : 1;
		if (input.kind == MouseInput::Wheel)
		{
			const double deltaX = cmd.number("deltaX", 0, -1e9, 1e9);
			const double deltaY = cmd.number("deltaY", 0, -1e9, 1e9);
			if (deltaY > 0)
				input.delta = -1;
			else if (deltaY < 0)
				input.delta = 1;
			else if (deltaX != 0)
				throw invalid("deltaX: gamegui has no wheel to the side");
			else
				input.kind = MouseInput::Move;
		}

		Automation& a = cmd.core.automation();
		const Automation::StepBatch batch(a);
		const HeldModifiers held(cmd.core.system(), a, modifiers);
		acted(held.result());
		sendMouse(cmd, at, input);
		return json::object();
	}

	// Input.dispatchKeyEvent {type, windowsVirtualKeyCode, text, modifiers}
	// to the window with the focus. keyDown is the key going down and its
	// text typed; rawKeyDown the key alone; char the text alone; keyUp the
	// key coming up. A key code of 0 (or none) is no key. The text's
	// control characters type nothing: the key does their work (Enter's
	// "\r", Backspace's "\b"). A modifier key's own bit in modifiers is that
	// key: it stays down after a keyDown, up after a keyUp.
	json dispatchKeyEvent(Command& cmd)
	{
		const std::string type = cmd.string("type");
		const bool typed = type == "keyDown" || type == "char";
		const bool down = type == "keyDown" || type == "rawKeyDown";
		const bool up = type == "keyUp";
		if (!typed && !down && !up)
			throw invalid("type must be keyDown, rawKeyDown, keyUp or char");
		const int code = static_cast<int>(cmd.integer("windowsVirtualKeyCode", 0, 0, 255));
		const EventArgs::Keys key = static_cast<EventArgs::Keys>(code);
		const std::string text = typedText(cmd.string("text", ""));
		const int modifiers = modifiersParam(cmd) & ~modifierOf(key);

		Automation& a = cmd.core.automation();
		const Automation::StepBatch batch(a);
		const HeldModifiers held(cmd.core.system(), a, modifiers);
		acted(held.result());
		if (code != 0 && down)
		{
			acted(a.keyDown(key));
			cmd.session.keysDown.insert(code);
		}
		else if (code != 0 && up)
		{
			cmd.session.keysDown.erase(code);
			acted(a.keyUp(key));
		}
		if (typed && !text.empty())
			acted(a.text(text));
		return json::object();
	}

	// Input.insertText {text}: typed as an input method commits it, ending
	// any composition, whatever it holds.
	json insertText(Command& cmd)
	{
		const std::string text = cmd.string("text");
		Automation& a = cmd.core.automation();
		const Automation::StepBatch batch(a);
		acted(a.text(text));
		return json::object();
	}

	// Input.imeSetComposition {text, selectionStart, selectionEnd}: the text
	// an input method is composing (System::handleComposition), the caret
	// at its end; "" ends the composing. The selection and replacement
	// range are read, but change nothing.
	json imeSetComposition(Command& cmd)
	{
		const std::string text = cmd.string("text");
		for (const char* key : { "selectionStart", "selectionEnd", "replacementStart", "replacementEnd" })
			cmd.integer(key, 0, INT_MIN, INT_MAX);
		Automation& a = cmd.core.automation();
		const Automation::StepBatch batch(a);
		acted(a.compose(text));
		return json::object();
	}

	// A finger: its id, and where it touches in GUI units.
	struct Finger
	{
		int id = 0;
		point at;
	};

	// touchPoints, checked: each an object with x and y, and an id (its
	// index when it has none) that no other point has.
	std::vector<Finger> fingersParam(Command& cmd)
	{
		const json& points = cmd.array("touchPoints");
		std::vector<Finger> fingers;
		std::set<int> ids;
		for (size_t i = 0; i < points.size(); ++i)
		{
			const json& p = points[i];
			const std::string name = "touchPoints[" + std::to_string(i) + "]";
			if (!p.is_object())
				throw invalid(name + " must be an object");
			Finger f;
			f.at = point(static_cast<float>(numberField(p, "x", name + ".", true)), static_cast<float>(numberField(p, "y", name + ".", true)));
			f.id = static_cast<int>(i);
			const auto id = p.find("id");
			if (id != p.end() && !id->is_null())
			{
				// -1 is the system's "no finger"
				if (!id->is_number_integer() || id->get<long long>() < 0 || id->get<long long>() > INT_MAX)
					throw invalid(name + ".id must be an integer from 0 to " + std::to_string(INT_MAX));
				f.id = static_cast<int>(id->get<long long>());
			}
			if (!ids.insert(f.id).second)
				throw invalid(name + ".id " + std::to_string(f.id) + " is another point's: one point per id");
			fingers.push_back(f);
		}
		return fingers;
	}

	ActionResult touch(Automation& a, int id, touch_phase phase, const point& at)
	{
		Target target;
		target.at = at;
		return a.touch(id, phase, target);
	}

	// Lifts (touch_ended) or takes away (touch_cancelled) each of the
	// session's fingers that keep() does not keep: the session forgets
	// each first, so none stays down when the system refuses one. The
	// first refusal, after all were tried.
	template <class Keep>
	ActionResult liftFingers(Automation& a, Session& session, touch_phase phase, Keep keep)
	{
		ActionResult first;
		for (auto it = session.touches.begin(); it != session.touches.end();)
		{
			if (keep(it->first))
			{
				++it;
				continue;
			}
			const int id = it->first;
			const point at = it->second;
			it = session.touches.erase(it);
			const ActionResult lifted = touch(a, id, phase, at);
			if (first.ok && !lifted.ok)
				first = lifted;
		}
		return first;
	}

	// touchEnd (phase touch_ended) and touchCancel (touch_cancelled): every
	// finger comes up, each where the event lists it or else where it
	// touched last. They come up also when the system refuses one, and when
	// the params are refused: a finger left down would leave the system
	// deaf to every finger after it. A refused command does nothing it was
	// asked for, so then they are taken away (touch_cancelled) and click
	// nothing.
	json endTouches(Command& cmd, touch_phase phase)
	{
		Automation& a = cmd.core.automation();
		Session& session = cmd.session;
		std::vector<Finger> fingers;
		int modifiers = 0;
		try
		{
			fingers = fingersParam(cmd);
			modifiers = modifiersParam(cmd);
		}
		catch (...)
		{
			liftFingers(a, session, touch_cancelled, [](int) { return false; });
			throw;
		}
		const HeldModifiers held(cmd.core.system(), a, modifiers);
		for (const Finger& f : fingers)
		{
			const auto down = session.touches.find(f.id);
			if (down != session.touches.end())
				down->second = f.at;
		}
		const ActionResult lifted = liftFingers(a, session, phase, [](int) { return false; });
		acted(held.result());
		acted(lifted);
		return json::object();
	}

	// Input.dispatchTouchEvent {type, touchPoints, modifiers}. touchStart
	// and touchMove list every finger down after the event: a finger down
	// that the list leaves out lifts, a new one goes down, one that moved
	// moves. touchEnd lifts every finger, touchCancel takes every one
	// away (no click): endTouches. The system follows one finger: the
	// first down works the pointer.
	json dispatchTouchEvent(Command& cmd)
	{
		const std::string type = cmd.string("type");
		const bool start = type == "touchStart";
		const bool move = type == "touchMove";
		const bool end = type == "touchEnd";
		const bool cancel = type == "touchCancel";
		if (!start && !move && !end && !cancel)
			throw invalid("type must be touchStart, touchMove, touchEnd or touchCancel");
		Automation& a = cmd.core.automation();
		const Automation::StepBatch batch(a);
		if (end || cancel)
			return endTouches(cmd, end ? touch_ended : touch_cancelled);

		const std::vector<Finger> fingers = fingersParam(cmd);
		if (fingers.empty())
			throw invalid("touchPoints must hold a point for " + type);
		const int modifiers = modifiersParam(cmd);
		Session& session = cmd.session;
		const HeldModifiers held(cmd.core.system(), a, modifiers);
		acted(held.result());
		std::set<int> listed;
		for (const Finger& f : fingers)
			listed.insert(f.id);
		acted(liftFingers(a, session, touch_ended, [&listed](int id) { return listed.count(id) > 0; }));
		for (const Finger& f : fingers)
		{
			const auto down = session.touches.find(f.id);
			if (down == session.touches.end())
			{
				acted(touch(a, f.id, touch_began, f.at));
				session.touches[f.id] = f.at;
			}
			else if (down->second.x != f.at.x || down->second.y != f.at.y)
			{
				acted(touch(a, f.id, touch_moved, f.at));
				down->second = f.at;
			}
		}
		return json::object();
	}
}

void inputClosed(Core& core, Session& session)
{
	Automation& a = core.automation();
	// in lockstep all of it runs one step, as one event does
	const Automation::StepBatch batch(a);
	core.system().cancelPointerGesture(session.pointerGesture);
	liftFingers(a, session, touch_cancelled, [](int) { return false; });
	for (int code : session.keysDown)
		a.keyUp(static_cast<EventArgs::Keys>(code));
	session.keysDown.clear();
}

void addInputMethods(Methods& m)
{
	m["Input.dispatchMouseEvent"] = &dispatchMouseEvent;
	m["Input.dispatchKeyEvent"] = &dispatchKeyEvent;
	m["Input.insertText"] = &insertText;
	m["Input.imeSetComposition"] = &imeSetComposition;
	m["Input.dispatchTouchEvent"] = &dispatchTouchEvent;
}

}
