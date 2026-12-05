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
#include <cstdio>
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

	// System reads a host's mouse and touch positions in its viewport's
	// units and scales them into GUI units by the renderer's original size
	// over the viewport (Cursor::getPosition). This is that scale, GUI units
	// per host unit, worked out as Cursor works it out. False, with scale
	// of no use, while the original size or the viewport is empty.
	bool hostScale(System& sys, point& scale)
	{
		Renderer& render = sys.getRenderer();
		const RenderDevice::ViewPort& vp = render.renderDevice().getViewport();
		if (vp.w == 0 || vp.h == 0)
			return false;
		const Size& original = render.getOriginalSize();
		scale = point(original.width / static_cast<float>(vp.w), original.height / static_cast<float>(vp.h));
		return scale.x > 0.f && scale.y > 0.f && std::isfinite(scale.x) && std::isfinite(scale.y);
	}

	std::string units(float value)
	{
		char text[32];
		snprintf(text, sizeof(text), "%g", static_cast<double>(value));
		return text;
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

	// pick mode's highlight: Chrome's own content colour, with a solid edge
	const Color kPickFill(111.f / 255.f, 168.f / 255.f, 220.f / 255.f, 0.66f);
	const Color kPickBorder(111.f / 255.f, 168.f / 255.f, 220.f / 255.f, 1.f);

	// the window a press at pt goes to: over none, the root window
	WindowBase& windowAt(System& sys, const point& pt)
	{
		WindowBase* wnd = sys.getTargetWindow(pt);
		return wnd ? *wnd : sys.getRootWindow();
	}
}

bool Automation::handlePickEvent(const event& e)
{
	if ((e.type & event_type_filter) != event_mouse)
		return false;
	const int what = e.mouse.type & mouse_event_filter;

	// A host that reports its own double clicks sends the second press of
	// one as a double click: one right after the press that picked is part
	// of the pick too, and so is its release.
	if (what == mouse_dbclick && e.mouse.button == button_left)
	{
		if (!m_swallowDbClick)
			return false;
		m_swallowDbClick = false;
		m_swallowLeftUp = true;
		return true;
	}

	if (what == mouse_button && e.mouse.button == button_left)
	{
		if (!(e.mouse.type & event_key_down))
		{
			// the release of the press that picked, or of its double click
			const bool swallow = m_swallowLeftUp;
			m_swallowLeftUp = false;
			return swallow;
		}
		// a press: a release still awaited was lost on the way (the host
		// lost the focus in between), and a double click after it is the
		// GUI's
		m_swallowLeftUp = false;
		m_swallowDbClick = false;
		if (!m_picking)
			return false;

		// where the system's pointer is, which is where the press would go
		WindowBase& wnd = windowAt(m_system, m_system.getCursor().getPosition());
		const std::function<void(WindowBase*)> picked = std::move(m_onPicked);
		endPick();
		m_swallowLeftUp = true;
		m_swallowDbClick = true;
		if (picked)
			picked(&wnd);
		return true;
	}

	if (what == mouse_move && m_picking)
	{
		// The move has not reached the system yet: the point it will put
		// its pointer on, worked out as Cursor::getPosition works it out.
		point scale;
		if (!hostScale(m_system, scale))
			return false;
		const point pt(static_cast<float>(e.mouse.x) * scale.x, static_cast<float>(e.mouse.y) * scale.y);
		WindowBase& wnd = windowAt(m_system, pt);
		if (&wnd != m_pickHover)
		{
			m_pickHover = &wnd;
			setHighlight(&wnd, kPickFill, kPickBorder);
			// a copy: hovered may end pick mode, or start it afresh
			const std::function<void(WindowBase*)> hovered = m_onHovered;
			if (hovered)
				hovered(&wnd);
		}
	}
	// the move goes on: the system's pointer follows it
	return false;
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

	WindowBase& wnd = *target.window;
	const WindowBase* root = &m_system.getRootWindow();
	// a window out of the tree is not on the screen either
	const WindowBase* top = &wnd;
	while (top->getParent())
		top = top->getParent();
	// forced, the window need only be in the GUI
	if (target.force)
		return top == root ? ActionResult() : refused(pathOf(wnd) + " is not in the root window's tree");
	if (!isShown(wnd) || top != root)
		return refused(pathOf(wnd) + " is hidden");
	if (!wnd.isEnabled())
		return refused(pathOf(wnd) + " is disabled");

	// System::getTargetWindow passes by a window that ignores input, and
	// everything in it. The root window is never tested, and it may be
	// the target: no window is above it.
	for (const WindowBase* w = &wnd; w && w != root; w = w->getParent())
	{
		if (w->getIgnoreInputEvents())
			return refused(pathOf(wnd) + " ignores input");
	}

	// From here on hitTest fails only where the point is outside the
	// window's area: outside the target's own, the point misses it;
	// outside a window that holds it, a scroll pane for one, the target
	// is cut off there.
	if (!wnd.hitTest(pt))
		return refused(pathOf(wnd) + " is not under the point " + units(pt.x) + " " + units(pt.y));
	for (WindowBase* a = wnd.getParentConst(); a && a != root; a = a->getParentConst())
	{
		if (!a->hitTest(pt))
			return refused(pathOf(wnd) + " is out of view");
	}

	// The point reaches the target unless a window on top takes it first;
	// with no window there a press goes to the root window. A window that
	// holds the mouse capture would take a press wherever it lands
	// (System::routeMouseButton): that is not checked here.
	WindowBase* hit = m_system.getTargetWindow(pt);
	if (!hit)
		hit = &m_system.getRootWindow();
	if (hit != &wnd && !hit->isChildrenOf(&wnd))
		return refused(pathOf(wnd) + " is covered by " + pathOf(*hit));
	return ActionResult();
}

ActionResult Automation::hostPoint(const Target& target, point& host, point& landed) const
{
	// a forced target names a window; none is one destroyed, not a point
	if (target.force && !target.window)
		return refused("a forced target has no window");
	point scale;
	if (!hostScale(m_system, scale))
		return refused("no GUI units on the screen yet: the renderer's original size or viewport is empty");

	// A host's mouse is on whole units of its own, and so is the pointer a
	// finger works: the nearest one to the point, which System scales back.
	const point inGui = targetPoint(target);
	host = point(roundf(inGui.x / scale.x), roundf(inGui.y / scale.y));
	landed = point(host.x * scale.x, host.y * scale.y);
	return ActionResult();
}

ActionResult Automation::aim(const Target& target, point& host) const
{
	point landed;
	const ActionResult converted = hostPoint(target, host, landed);
	if (!converted.ok)
		return converted;
	// the check looks where the pointer lands
	return actionable(target, landed);
}

ActionResult Automation::move(const Target& target)
{
	point host;
	const ActionResult checked = aim(target, host);
	if (checked.ok)
		sendMouseMove(m_system, host);
	return acted(checked);
}

ActionResult Automation::click(const Target& target, int button, int count)
{
	if (!isMouseButton(button))
		return refused("unknown mouse button " + std::to_string(button));
	if (count != 1 && count != 2)
		return refused("a click is 1 or 2 presses, not " + std::to_string(count));

	// moved here, not by move(): the click as a whole runs one step
	point host;
	const ActionResult moved = aim(target, host);
	if (!moved.ok)
		return moved;
	sendMouseMove(m_system, host);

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
	return acted(moved);
}

ActionResult Automation::buttonDown(int button, int count)
{
	if (!isMouseButton(button))
		return refused("unknown mouse button " + std::to_string(button));
	if (count != 1 && count != 2)
		return refused("a press is the first or second of a click, not " + std::to_string(count));
	if (count == 2)
	{
		event e = makeEvent(event_mouse | mouse_dbclick);
		e.mouse.button = button;
		m_system.handle_event(e);
	}
	else
		sendMouseButton(m_system, button, true);
	return acted(ActionResult());
}

ActionResult Automation::buttonUp(int button)
{
	if (!isMouseButton(button))
		return refused("unknown mouse button " + std::to_string(button));
	sendMouseButton(m_system, button, false);
	return acted(ActionResult());
}

ActionResult Automation::wheel(int delta)
{
	event e = makeEvent(event_mouse | mouse_wheel);
	e.mouse.delta = delta;
	m_system.handle_event(e);
	return acted(ActionResult());
}

ActionResult Automation::key(EventArgs::Keys k)
{
	sendKey(m_system, k, true);
	sendKey(m_system, k, false);
	return acted(ActionResult());
}

ActionResult Automation::keyDown(EventArgs::Keys k)
{
	sendKey(m_system, k, true);
	return acted(ActionResult());
}

ActionResult Automation::keyUp(EventArgs::Keys k)
{
	sendKey(m_system, k, false);
	return acted(ActionResult());
}

ActionResult Automation::text(const std::string& utf8)
{
	// UTF8ToUTF16 turns a byte that is not UTF-8 into U+FFFD; a character
	// past U+FFFF comes out of it as a pair of surrogates, made one here
	const std::wstring utf16 = UTF8ToUTF16(utf8);
	for (size_t i = 0; i < utf16.size(); ++i)
	{
		unsigned int code = static_cast<unsigned int>(utf16[i]);
		if (code >= 0xD800 && code <= 0xDBFF && i + 1 < utf16.size())
		{
			const unsigned int low = static_cast<unsigned int>(utf16[i + 1]);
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
	return acted(ActionResult());
}

ActionResult Automation::compose(const std::string& utf8)
{
	m_system.handleComposition(utf8);
	return acted(ActionResult());
}

ActionResult Automation::touch(int id, touch_phase phase, const Target& target)
{
	const int code = static_cast<int>(phase);
	if (code < touch_began || code > touch_cancelled)
		return refused("unknown touch phase " + std::to_string(code));

	// Only a finger going down is checked. One that is down already moves,
	// lifts or is taken away wherever its window went, hidden or covered
	// meanwhile: the system must hear it end, or it ignores every finger
	// after it.
	point host, landed;
	const ActionResult checked = phase == touch_began ? aim(target, host) : hostPoint(target, host, landed);
	if (!checked.ok)
		return checked;

	event e = makeEvent(event_touch);
	e.touch.id = id;
	e.touch.phase = code;
	e.touch.x = host.x;
	e.touch.y = host.y;
	m_system.handle_event(e);
	return acted(checked);
}

ActionResult Automation::focus(WindowBase& wnd)
{
	const WindowBase* top = &wnd;
	while (top->getParent())
		top = top->getParent();
	if (top != &m_system.getRootWindow() || !isShown(wnd))
		return refused(pathOf(wnd) + " is hidden");
	if (!wnd.isEnabled())
		return refused(pathOf(wnd) + " is disabled");
	// the window that loses the focus may run handlers that destroy wnd
	const window_ptr held = wnd.ptr();
	m_system.queryInputFocus(&wnd);
	// or that hand the focus on
	if (m_system.getWindowWithFocus() != &wnd)
		return refused(pathOf(wnd) + " did not take the focus");
	return acted(ActionResult());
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
	return acted(ActionResult());
}

}
