// The automation core's input: the mouse, keys, text, touches and a pad's
// steps, sent through System::handle_event as a host sends them. The replay
// script in app/guitest did this first; its sequences are kept.

#include "stdafx.h"
#include "automation.h"

#include "selector.h"
#include "system.h"
#include "utils.h"
#include "window.h"

#include <cmath>
#include <cstring>

namespace gui
{

namespace
{
	ActionResult refused(const std::string& why)
	{
		ActionResult result;
		result.ok = false;
		result.error = why;
		return result;
	}

	// every field 0 but the type, whatever the union's widest member
	event makeEvent(int type)
	{
		event e;
		std::memset(&e, 0, sizeof(e));
		e.type = type;
		return e;
	}

	bool isMouseButton(int button)
	{
		return button == button_left || button == button_middle || button == button_right;
	}

	// where a host's mouse can be: whole units, as mouse_move takes them
	point wholeUnits(const point& pt)
	{
		return point(static_cast<float>(static_cast<int>(pt.x)), static_cast<float>(static_cast<int>(pt.y)));
	}

	void sendMouseMove(System& sys, const point& pt)
	{
		event e = makeEvent(event_mouse | mouse_move);
		e.mouse.x = static_cast<int>(pt.x);
		e.mouse.y = static_cast<int>(pt.y);
		sys.handle_event(e);
	}

	void sendMouseButton(System& sys, int button, bool down)
	{
		event e = makeEvent(event_mouse | mouse_button | (down ? event_key_down : event_key_up));
		e.mouse.button = button;
		sys.handle_event(e);
	}

	void sendKey(System& sys, EventArgs::Keys k, bool down)
	{
		event e = makeEvent(event_keyboard | (down ? event_key_down : event_key_up));
		e.keyboard.key = k;
		sys.handle_event(e);
	}
}

point Automation::targetPoint(const Target& target) const
{
	if (!target.window)
		return target.at;

	const Rect box = screenBox(*target.window);
	point pt = box.getPosition();
	if (target.hasOffset)
		pt += target.offset;
	else
		pt += point(floorf(box.getWidth() / 2), floorf(box.getHeight() / 2));
	return pt;
}

ActionResult Automation::actionable(const Target& target, const point& pt) const
{
	if (!target.window)
		return ActionResult();

	const WindowBase& wnd = *target.window;
	// a window out of the tree is not on the screen either
	const WindowBase* top = &wnd;
	while (top->getParent())
		top = top->getParent();
	if (!isShown(wnd) || top != &m_system.getRootWindow())
		return refused(pathOf(wnd) + " is hidden");
	if (!wnd.isEnabled())
		return refused(pathOf(wnd) + " is disabled");

	WindowBase* hit = m_system.getTargetWindow(pt);
	if (!hit)
		return refused(pathOf(wnd) + " is not under the point "
			+ std::to_string(static_cast<int>(pt.x)) + " " + std::to_string(static_cast<int>(pt.y)));
	if (hit != &wnd && !hit->isChildrenOf(&wnd))
		return refused(pathOf(wnd) + " is covered by " + pathOf(*hit));
	return ActionResult();
}

ActionResult Automation::move(const Target& target)
{
	const point pt = wholeUnits(targetPoint(target));
	const ActionResult checked = actionable(target, pt);
	if (checked.ok)
		sendMouseMove(m_system, pt);
	return checked;
}

ActionResult Automation::click(const Target& target, int button, int count)
{
	if (!isMouseButton(button))
		return refused("unknown mouse button " + std::to_string(button));
	if (count != 1 && count != 2)
		return refused("a click is 1 or 2 presses, not " + std::to_string(count));

	const ActionResult moved = move(target);
	if (!moved.ok)
		return moved;

	sendMouseButton(m_system, button, true);
	sendMouseButton(m_system, button, false);
	if (count == 2)
	{
		// what a host with double clicks of its own sends: press, release,
		// double click, release
		event e = makeEvent(event_mouse | mouse_dbclick);
		e.mouse.button = button;
		m_system.handle_event(e);
		sendMouseButton(m_system, button, false);
	}
	return moved;
}

ActionResult Automation::buttonDown(int button)
{
	if (!isMouseButton(button))
		return refused("unknown mouse button " + std::to_string(button));
	sendMouseButton(m_system, button, true);
	return ActionResult();
}

ActionResult Automation::buttonUp(int button)
{
	if (!isMouseButton(button))
		return refused("unknown mouse button " + std::to_string(button));
	sendMouseButton(m_system, button, false);
	return ActionResult();
}

ActionResult Automation::wheel(int delta)
{
	event e = makeEvent(event_mouse | mouse_wheel);
	e.mouse.delta = delta;
	m_system.handle_event(e);
	return ActionResult();
}

ActionResult Automation::key(EventArgs::Keys k)
{
	sendKey(m_system, k, true);
	sendKey(m_system, k, false);
	return ActionResult();
}

ActionResult Automation::keyDown(EventArgs::Keys k)
{
	sendKey(m_system, k, true);
	return ActionResult();
}

ActionResult Automation::keyUp(EventArgs::Keys k)
{
	sendKey(m_system, k, false);
	return ActionResult();
}

ActionResult Automation::text(const std::string& utf8)
{
	// UTF8ToUTF16 turns a byte that is not UTF-8 into U+FFFD; a character
	// past U+FFFF comes out of it as a pair of surrogates, made one here
	const std::wstring units = UTF8ToUTF16(utf8);
	for (size_t i = 0; i < units.size(); ++i)
	{
		unsigned int code = static_cast<unsigned int>(units[i]);
		if (code >= 0xD800 && code <= 0xDBFF && i + 1 < units.size())
		{
			const unsigned int low = static_cast<unsigned int>(units[i + 1]);
			if (low >= 0xDC00 && low <= 0xDFFF)
			{
				code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
				++i;
			}
		}
		event e = makeEvent(event_char);
		e.text.code = code;
		m_system.handle_event(e);
	}
	return ActionResult();
}

ActionResult Automation::compose(const std::string& utf8)
{
	m_system.handleComposition(utf8);
	return ActionResult();
}

ActionResult Automation::touch(int id, touch_phase phase, const Target& target)
{
	const int code = static_cast<int>(phase);
	if (code < touch_began || code > touch_cancelled)
		return refused("unknown touch phase " + std::to_string(code));

	// the finger goes where the target points; the pointer it works goes
	// to whole units, and that is where the check looks
	const point pt = targetPoint(target);
	const ActionResult checked = actionable(target, wholeUnits(pt));
	if (!checked.ok)
		return checked;

	event e = makeEvent(event_touch);
	e.touch.id = id;
	e.touch.phase = code;
	e.touch.x = pt.x;
	e.touch.y = pt.y;
	m_system.handle_event(e);
	return checked;
}

ActionResult Automation::navigate(nav_code code)
{
	const int n = static_cast<int>(code);
	if (n < nav_left || n > nav_cancel)
		return refused("unknown navigate code " + std::to_string(n));

	// a step is sent once; accept and cancel go down and come up
	event e = makeEvent(event_navigate | event_key_down);
	e.navigate.code = n;
	m_system.handle_event(e);
	if (code == nav_accept || code == nav_cancel)
	{
		e.type = event_navigate | event_key_up;
		m_system.handle_event(e);
	}
	return ActionResult();
}

}
