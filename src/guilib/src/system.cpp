#include "stdafx.h"
#include <climits>
#include <cmath>
#include <stdexcept>
#include <cstdlib>
#include "system.h"
#include "styleengine.h"
#include "animator.h"

#include "automation.h"
#include "selector.h"
#include "renderer.h"
#include "renderhelper.h"
#include "utils.h"
#include "dragcontainer.h"
#include "tooltip.h"
#include "menu.h"
#include "windowmanager.h"
#include "layout.h"

namespace gui
{

log s_null_log;

const std::string& filesystem::get_root_dir(size_t root_index) {
	static std::string empty_string;
	if (root_index >= m_roots.size()) return empty_string;
	return m_roots[root_index];
}

System::System(Renderer& render, const std::string& scheme,
			   lua_State* externalLua, log& l)
: 	m_render(render),
	m_renderHelper(new RenderHelper(render)),
	m_filesystem(render.filesystem()),
	m_scriptSys(render.filesystem(), externalLua),
	m_cursor(render),
	m_exclusiveInputWindow(nullptr),
	m_rootWindow(nullptr),
	m_focusWindow(nullptr),
	m_captureWindow(nullptr),
	m_containsMouse(nullptr),
	m_isContextMenu(false),
	m_ttdelay(2.f),
	m_ttlifetime(0.f),
	m_tttime(0.f),
	m_activateTooltip(false),
	m_dragging(false),
	m_dragfreeze(false),
	m_dragfired(false),
	m_dragThreshold(8.f),
	m_dragWindow(nullptr),
	m_systemkeys(0),
	m_logger(l),
	m_inTick(false),
	m_tickClear(false),
	m_flushingLayouts(false),
	m_layoutSolves(0)
{
	if (const char* mode = std::getenv("GAMEGUI_DRAW_CACHE"))
	{
		const std::string m(mode);
		if (m == "0" || m == "off")
			m_drawCacheMode = DrawCacheOff;
		else if (m == "verify")
			m_drawCacheMode = DrawCacheVerify;
		else if (m == "1" || m == "on" || m.empty())
			m_drawCacheMode = DrawCacheOn;
		else
			logEvent(log::warning, "GAMEGUI_DRAW_CACHE: unknown mode '" + m + "', use 0, 1 or verify");
	}
	logEvent(log::system, "GUI system initialization started");
	m_animator.reset(new Animator(*this));
	m_styles.reset(new StyleEngine(*this));
	m_windowMgr.reset(new WindowManager(*this, scheme));
	m_cursor.setImageset(m_windowMgr->loadImageset("Cursors"));
	logEvent(log::system, "GUI system initialization ended");

	// print goes to the log too (a state of the host's keeps its own print)
	m_scriptSys.setPrintHandler([this](const std::string& text) { logPrint(text); });
	// makes the bindings too
	reset(true);
}

System::~System(void)
{
	// Destroy the window tree while the rest of the system is still alive:
	// window destructors call back into onWindowDestroyed().
	m_animator->clear(false);
	m_tickedWnd.clear();
	m_subscribeTickWnd.clear();
	m_dirtyLayouts.clear();
	m_dirtyLayoutSet.clear();
	m_focusWindow = nullptr;
	m_captureWindow = nullptr;
	m_containsMouse = nullptr;
	m_hoverSent = false;
	m_exclusiveInputWindow = nullptr;
	m_dragWindow = nullptr;
	m_touchScroller = nullptr;
	m_touchCandidate = nullptr;

	m_released.clear();
	m_rootWindow.reset();
	m_dragContainer.reset();
	m_tooltipWindow.reset();
	m_menuWindow.reset();
}

void System::attachAutomation(Automation* a)
{
	Automation* old = m_automation;
	m_automation = a;
	if (old && old != a)
	{
		// its overlay, if the last frame showed one, goes with it: the next
		// draw() is a change, or a host that keeps the last image keeps it
		if (old->overlayShown())
			m_overlayDropped = true;
		old->detached();
	}
}

void System::setMouseHover(WindowBase* wnd, bool on)
{
	if (!wnd) return;
	if (!wnd->ownsHover())
		wnd->setStateBits(State::Hovered, on);
	if (on)
		wnd->onMouseEnter();
	else
		wnd->onMouseLeave();
}

void System::refreshHover()
{
	const Dispatch dispatch(*this);
	WindowBase* wnd = hoverWnd();
	if (!wnd) return;
	const bool hovered = wnd->isEnabled();
	if (hovered == m_hoverSent) return;
	// before the handler, which may call back in here
	m_hoverSent = hovered;
	setMouseHover(wnd, hovered);
}

void System::onWindowDestroyed(WindowBase* wnd)
{
	if (!wnd) return;

	// the automation first, while the system still holds its pointers
	if (m_automation)
		m_automation->destroyed(*wnd);

	// No handlers are called here: the window is already half destroyed.
	// Its handles still name it, a leaving window's too: read them as they
	// are, not through resolve().
	if (wnd->getTransformInput()) countInputTransform(false);
	if (m_focusWindow.get() == wnd)
		m_focusWindow = nullptr;
	if (m_captureWindow.get() == wnd)
		m_captureWindow = nullptr;
	if (m_containsMouse.get() == wnd)
	{
		// its Hovered bit stays as it is: nothing reads the state of a
		// window that is going, and nothing here may write it
		m_containsMouse = nullptr;
		m_hoverSent = false;
		m_activateTooltip = false;
	}
	if (m_exclusiveInputWindow.get() == wnd)
		m_exclusiveInputWindow = nullptr;
	if (m_touchScroller.get() == wnd)
	{
		m_touchScroller = nullptr;
		m_touchDragging = false;
	}
	if (m_touchCandidate.get() == wnd)
		m_touchCandidate = nullptr;
	if (m_dragWindow.get() == wnd)
	{
		m_dragWindow = nullptr;
		m_dragging = false;
	}

	if (m_dragContainer && m_dragContainer.get() != wnd)
	{
		if (getDragContainer()->forgetWindow(wnd))
			m_dragfired = false;
	}

	const auto same = [wnd](const WindowHandle& h) { return h.get() == wnd; };
	if (m_inTick)
	{
		// tick() is iterating m_tickedWnd: blank the slot instead of
		// erasing it; tick() skips and removes empty slots.
		std::replace_if(m_tickedWnd.begin(), m_tickedWnd.end(), same, WindowHandle());
	}
	else
	{
		m_tickedWnd.erase(std::remove_if(m_tickedWnd.begin(), m_tickedWnd.end(), same), m_tickedWnd.end());
	}
	m_subscribeTickWnd.erase(std::remove_if(m_subscribeTickWnd.begin(), m_subscribeTickWnd.end(), same), m_subscribeTickWnd.end());
	unsubscribeDraw(wnd);
	if (m_dirtyLayoutSet.erase(wnd))
		m_dirtyLayouts.erase(std::remove(m_dirtyLayouts.begin(), m_dirtyLayouts.end(), wnd), m_dirtyLayouts.end());
	if (wnd->hasTracks())
		m_animator->forget(*wnd);
	if (wnd->hasStyleData() || wnd->styleQueued())
		m_styles->windowDestroyed(*wnd);
}

void System::windowRemoved(WindowBase& wnd)
{
	// outside an event nothing of the system's is running in the window
	if (m_dispatchDepth > 0)
		m_released.push_back(wnd.ptr());
}

bool System::isLeaving(const WindowBase* wnd) const
{
	if (!wnd || m_released.empty())
		return false;
	// the top of what it is in: a window put back in the tree has the root there
	const WindowBase* top = wnd;
	while (const WindowBase* parent = top->getParentConst())
		top = parent;
	if (top == m_rootWindow.get())
		return false;
	for (const window_ptr& held : m_released)
	{
		if (held.get() == top)
			return true;
	}
	return false;
}

void System::endDispatch()
{
	if (--m_dispatchDepth > 0 || m_released.empty())
		return;
	// The event is done: the windows its handlers removed go, in the order
	// they were removed. Their destructors run handlers that may remove
	// more; those are outside the event and go at once.
	std::vector<window_ptr> gone;
	gone.swap(m_released);
	for (window_ptr& wnd : gone)
		wnd.reset();
}

template <class Offer>
bool System::bubble(WindowBase* from, Offer offer)
{
	WindowHandle at(from);
	for (;;)
	{
		WindowBase* wnd = resolve(at);
		if (!wnd)
			return false;
		if (offer(*wnd))
			return true;
		// the handler may have destroyed the window
		wnd = at.get();
		if (!wnd)
			return false;
		at = WindowHandle(wnd->getParentConst());
	}
}

void System::reset()
{
	reset(true);
}

void System::reset(bool complete)
{
	reset(complete, complete);
}

void System::reset(bool resources, bool scripts)
{
	// before the windows and the script state go: no track outlives either
	m_animator->clear();
	m_render.cleanup(resources);
	m_windowMgr->reset(resources);

	logEvent(log::system, "Resetting window tree...");
	// a window the host keeps across the reset must not keep bits that
	// name a hover and a focus the system no longer knows
	if (WindowBase* hovered = hoverWnd())
		hovered->setStateBits(State::Hovered, false);
	if (WindowBase* focus = focusWnd())
		focus->resetInputFocus();
	m_tickedWnd.clear();
	m_subscribeTickWnd.clear();
	m_dirtyLayouts.clear();
	m_dirtyLayoutSet.clear();
	m_dragContainer = nullptr;
	m_tooltipWindow = nullptr;
	m_dragWindow = nullptr;
	m_rootWindow = nullptr;
	m_containsMouse = nullptr;
	m_hoverSent = false;
	m_focusWindow = nullptr;
	m_exclusiveInputWindow = nullptr;
	m_captureWindow = nullptr;
	m_touchScroller = nullptr;
	m_touchCandidate = nullptr;
	m_touchDragging = false;
	m_touchId = -1;
	m_dragging = false;
	m_dragfired = false;
	m_dragfreeze = false;

	m_rootWindow.reset();
	m_dragContainer.reset();
	m_tooltipWindow.reset();
	m_menuWindow.reset();
	// Windows a handler removed during the event that led here go with the
	// tree, ahead of the script state they belong to. Their destructors may
	// remove more.
	while (!m_released.empty())
	{
		std::vector<window_ptr> gone;
		gone.swap(m_released);
	}

	if (scripts) {
		// a host's state stays the host's: the scripts go on running in it
		m_scriptSys.reset(m_scriptSys.hostState());
		makeLuaBinding();
	}

	m_rootWindow = std::make_shared<WindowBase>(*this, "systemroot");
	if(!m_rootWindow)
		throw std::runtime_error("Couldn't create root window!");

	auto drag = std::make_shared<DragContainer>(*this, "systemdrag");
	m_dragContainer = drag;
	if (!m_dragContainer)
		throw std::runtime_error("Couldn't create drag window!");

	drag->reset();

	auto tooltip = std::make_shared<Tooltip>(*this, "systemtooltip");
	m_tooltipWindow = tooltip;
	if(!tooltip)
		throw std::runtime_error("Couldn't create tooltip window!");

	tooltip->reset();

	auto menu = std::make_shared<Menu>(*this, "systemmenu");
	m_menuWindow = menu;
	if (!m_menuWindow)
		throw std::runtime_error("Couldn't create menu window!");
	m_windowMgr->loadLeafWindow(m_menuWindow, "base/menu.xml");

	menu->reset();

	m_rootWindow->setArea(Rect(point(.0f, .0f), m_render.getSize())); // full window area
	m_rootWindow->setVisible(true);
	m_rootWindow->add(m_dragContainer);
	m_rootWindow->add(m_tooltipWindow);
	m_rootWindow->add(m_menuWindow);
	m_rootWindow->setAcceptDrop(true);




	logEvent(log::system, "Gui subsystem is ready");
}

window_ptr System::getRootPtr()
{
	return m_rootWindow;
}

Tooltip* System::getTooltip() const
{
	return static_cast<Tooltip*>(m_tooltipWindow.get());
}

DragContainer* System::getDragContainer() const
{
	return static_cast<DragContainer*>(m_dragContainer.get());
}

Color System::getSchemeColor(const std::string& name, const Color& fallback) const
{
	// windows made before the scheme is loaded get the fallback
	return m_windowMgr ? m_windowMgr->getSchemeColor(name, fallback) : fallback;
}

Menu* System::getMenu() const
{
	return static_cast<Menu*>(m_menuWindow.get());
}

WindowBase* System::createWindow(WindowBase* parent, const std::string& name, const std::string& type)
{
	if(!parent) return nullptr;

	window_ptr p = m_windowMgr->createWindow(type, name);
	if(!p) return nullptr;

	parent->add(p);
	return p.get();
}

WindowBase* System::loadXml(WindowBase& parent, const std::string& filename)
{
	window_ptr p = loadXml_(filename);
	if(!p) return nullptr;

	assert(!p->getParent() && "This window must be parentless!");
	parent.add(p);
	updateLayouts();
	return p.get();
}
WindowBase*	System::loadXml(const std::string& filename)
{
	window_ptr p = loadXml_(filename);
	if(!p) return nullptr;

	// only a <root> file loads into the root window; any other window would
	// have no parent and be freed when p goes out of scope
	if(p.get() != &getRootWindow())
	{
		logEvent(log::error, filename + " has a " + p->getType() + " at the top, not <root>: "
			"load it with loadXml(parent, filename) (loadWindow in scripts)");
		return nullptr;
	}
	updateLayouts();
	return p.get();
}

window_ptr System::loadXml_(const std::string& filename)
{
	logEvent(log::system, std::string("Loading ") + filename);
	window_ptr p = m_windowMgr->loadXml(filename);
	if(p)
		logEvent(log::system, filename + " successfully loaded.");
	else
		logEvent(log::warning, filename + " failed to load.");

	return p;
}

void System::init()
{
	 getRootWindow().onGameEvent("On_Init");
}

bool System::handle_event(event e)
{
	static EventArgs::MouseButtons mouse_button_maping[] = {
		EventArgs::Left, EventArgs::Middle, EventArgs::Right
	};

	const Dispatch dispatch(*this);
	// pick mode takes the press that picks, and its release
	if (m_automation && m_automation->handlePickEvent(e))
		return true;

	int event_type = e.type & event_type_filter;
	int mouse_event = e.mouse.type & mouse_event_filter;

	switch(event_type)
	{
	case event_mouse:
		{
			switch(mouse_event)
			{
			case mouse_move:
				return handleMouseMove(e.mouse.x, e.mouse.y);
				break;
			case mouse_wheel:
				return handleMouseWheel(e.mouse.delta);
				break;
			case mouse_button:
				return handleMouseButton(mouse_button_maping[e.mouse.button],
					e.mouse.type & event_key_down ? EventArgs::Down : EventArgs::Up);
				break;
			case mouse_dbclick:
				return handleMouseDouble(mouse_button_maping[e.mouse.button]);
				break;
			}
		}
		break;
	case event_keyboard:
			return handleKeyboard(e.keyboard.key,
				e.keyboard.type & event_key_down ? EventArgs::Down : EventArgs::Up);
		break;
	case event_char:
		return handleChar(e.text.code);
		break;
	case event_touch:
		return handleTouch(e.touch.id, (touch_phase)e.touch.phase, e.touch.x, e.touch.y);
		break;
	case event_navigate:
		if (e.navigate.code >= nav_left && e.navigate.code <= nav_down)
			return (e.type & event_key_up) ? false : handleNavigation((nav_code)e.navigate.code);
		if (e.navigate.code == nav_accept || e.navigate.code == nav_cancel)
			return handleAction((nav_code)e.navigate.code, !(e.type & event_key_up));
		return false;
	case event_focus:
		handleFocusLost();
		break;
	case event_viewport_resize:
		handleViewportChange();
		break;
	}
	return false;
}

bool System::handleMouseMove(int x, int y)
{
	const Dispatch dispatch(*this);
	if (WindowBase* exclusive = exclusiveWnd())
		return exclusive->onMouseMove();

	const point pt((float)x, (float)y);
	m_cursor.setPosition(pt);

	if(m_rootWindow)
	{
		if (WindowBase* subject = m_dragging ? dragWnd() : nullptr)
		{
			// Quietly drop the capture: it is not needed while dragging
			m_captureWindow = nullptr;

			if(!m_dragfired)
			{
				point t = m_cursor.getPosition() - m_dragOffset;
				if(sqrt(t.x*t.x + t.y*t.y) > m_dragThreshold)
				{
					point off = subject->transformToWndCoord(m_dragOffset);
					off -= subject->getPosition();
					if (!startDrag(subject, off))
					{
						m_dragging = false;
						m_dragWindow = nullptr;
					}
				}
			}
		}

		WindowBase* mouseWnd = getTargetWindow(m_cursor.getPosition());
		if(m_dragfired)
		{
			getDragContainer()->update(mouseWnd, m_cursor.getPosition());
			// the drop handlers may have removed or moved the window found above
			mouseWnd = getTargetWindow(m_cursor.getPosition());
		}
		if ((mouseWnd != hoverWnd()) && !captureWnd())
		{
			// How the new window relates to the current one
			//bool isChild = mouseWnd ? mouseWnd->isChildrenOf(m_containsMouse) : false;
			//bool isParent = m_containsMouse ? m_containsMouse->isChildrenOf(mouseWnd) : false;

			m_activateTooltip = false;

			if (hoverWnd())
			{
				hideTooltip(hoverWnd());

				// a disabled window was told it left when it was disabled,
				// or never told it came
				if (m_hoverSent)
				{
					m_hoverSent = false;
					// asked again: the tooltip handler may have removed it
					setMouseHover(hoverWnd(), false);
				}
				// the tooltip and leave handlers may have destroyed or moved
				// the window found above: look again
				mouseWnd = getTargetWindow(m_cursor.getPosition());
			}

			m_containsMouse = mouseWnd;

			if (WindowBase* entered = hoverWnd())
			{
				if (entered->hasTooltip())
				{
					m_activateTooltip = true;
					m_tttime = 0.f;
				}
				// a disabled window shows its tooltip and no hover
				if (entered->isEnabled())
				{
					m_hoverSent = true;
					setMouseHover(entered, true);
				}
			}
		}

		// asked after the hover handlers, which may have removed either
		WindowBase* target = captureWnd();
		if (!target)
			target = hoverWnd();
		if(!target)
			target = m_rootWindow.get();

		return bubble(target, [](WindowBase& wnd) { return wnd.isEnabled() && wnd.onMouseMove(); });
	}

	return false;
}

bool System::handleMouseWheel(int diff)
{
	const Dispatch dispatch(*this);
	if (WindowBase* exclusive = exclusiveWnd())
		return exclusive->onMouseWheel(diff);

	m_activateTooltip = false;
	hideTooltip(hoverWnd());

	if(m_rootWindow)
	{
		WindowBase* target = captureWnd();
		if (!target)
			target = hoverWnd();
		if(!target)
			target = m_rootWindow.get();

		// the wheel over a disabled window still scrolls an enabled one
		// that holds it
		return bubble(target, [diff](WindowBase& wnd) { return wnd.isEnabled() && wnd.onMouseWheel(diff); });
	}

	return false;
}

bool System::handleMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
{
	const Dispatch dispatch(*this);
	// the second press of a pair is a double click as well
	bool second = false;
	if (state == EventArgs::Down && m_doubleClickTime > 0.f)
	{
		const point pos = m_cursor.getPosition();
		const float reach = 4.f;
		second = m_lastPressTime >= 0. && btn == m_lastPressButton
			&& m_clock - m_lastPressTime <= m_doubleClickTime
			&& fabsf(pos.x - m_lastPressPos.x) <= reach && fabsf(pos.y - m_lastPressPos.y) <= reach;
		// a third press starts over: it is not a second double click
		m_lastPressTime = second ? -1. : m_clock;
		m_lastPressPos = pos;
		m_lastPressButton = btn;
	}

	bool handled = routeMouseButton(btn, state);
	if (second)
		handled = handleMouseDouble(btn) || handled;
	return handled;
}

bool System::routeMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
{
	if (WindowBase* exclusive = exclusiveWnd())
		return exclusive->onMouseButton(btn, state);

	m_activateTooltip = false;
	hideTooltip(hoverWnd());

	if (!m_rootWindow) return false;

	WindowBase* target = captureWnd();
	if (!target)
		target = hoverWnd();
	if(!target)
		target = m_rootWindow.get();

	// the mouse is in use: the focus mark is the keyboard's
	if (state == EventArgs::Down)
		showFocusMark(false);

	// a press on a disabled window goes nowhere: not to the window, not to
	// the one behind it, and the focus stays where it is
	if (!target->isEnabled())
	{
		getMenu()->reset();
		if (btn == EventArgs::Left && state == EventArgs::Up)
		{
			if (!m_dragfired)
			{
				// a press that could still have become a drag ends here too
				m_dragging = false;
			}
			else
			{
				// The release that ends a drag is not lost on it: the
				// windows around the disabled one are told, whose handlers
				// end the drag.
				while (target && !target->isEnabled())
					target = target->getParentConst();
				bubble(target, [btn, state](WindowBase& wnd) { return wnd.onMouseButton(btn, state); });
			}
		}
		return true;
	}

	// The focus goes to the window pressed or, when that takes none, to
	// the nearest one around it that does: a slider's thumb gives it to
	// the slider.
	if (focusWnd() != target)
	{
		WindowBase* focusTo = target;
		while (focusTo && !focusTo->isTabStop())
			focusTo = focusTo->getParentConst();
		if (focusWnd() != focusTo)
		{
			const WindowHandle pressed(target);
			queryInputFocus(focusTo);
			// a handler of the focus change removed the window pressed: the
			// press goes nowhere, as one on a disabled window does
			if (!resolve(pressed))
				return true;
		}
	}

	// Drag'n'Drop support
	if(btn == EventArgs::Left && !m_dragfired)
	{
		if (target != m_rootWindow.get() && target != captureWnd())
		{
			if(target->isDraggable() && state == EventArgs::Down)
			{
				m_dragfired = false;
				m_dragOffset = m_cursor.getPosition();
				m_dragWindow = target;
				++m_pointerGesture;
				m_dragging = true;
			}
		}

		if(state == EventArgs::Up && m_dragging)
		{
			m_dragging = false;
		}
	}

	target->rise();

	if(target != m_menuWindow.get())
		getMenu()->reset();

	return bubble(target, [btn, state](WindowBase& wnd) { return wnd.onMouseButton(btn, state); });
}

bool System::handleMouseDouble(EventArgs::MouseButtons btn)
{
	const Dispatch dispatch(*this);
	if (WindowBase* exclusive = exclusiveWnd())
		return exclusive->onMouseDouble(btn);

	m_activateTooltip = false;
	hideTooltip(hoverWnd());

	if(m_rootWindow)
	{
		WindowBase* target = captureWnd();
		if (!target)
			target = hoverWnd();
		if(!target)
			target = m_rootWindow.get();

		if (!target->isEnabled())
			return true;

		target->rise();

		return bubble(target, [btn](WindowBase& wnd) { return wnd.onMouseDouble(btn); });
	}
	return false;
}

bool System::handleKeyboard(EventArgs::Keys key, EventArgs::ButtonState state)
{
	const Dispatch dispatch(*this);
	// a Tab that moved the focus is a key the interface used, whatever
	// the window it arrived at makes of it. Only compared, never used.
	const WindowBase* before = focusWnd();
	// Ctrl+Tab is first offered to the focus and the windows around it
	// (a tab container switches tabs), ahead of a control that takes every
	// key; unused, it is a Tab. A window that has all the input, or an
	// open context menu, gets it as a key.
	const bool menuOpen = m_isContextMenu && m_menuWindow && m_menuWindow->getVisible();
	if (key == EventArgs::K_TAB && (m_systemkeys & (CONTROL | RCONTROL)) && !exclusiveWnd() && !menuOpen)
	{
		const bool backward = (m_systemkeys & (SHIFT | RSHIFT)) != 0;
		if (bubble(focusWnd(), [backward, state](WindowBase& wnd) { return wnd.isEnabled() && wnd.onCtrlTab(backward, state); }))
			return true;
	}
	proceedSystemKey(key, state);
	const bool moved = key == EventArgs::K_TAB && focusWnd() != before;
	return routeKey(key, state) || moved;
}

bool System::routeKey(EventArgs::Keys key, EventArgs::ButtonState state)
{

	// whoever presses a key is shown where the keys go; a modifier alone
	// (Shift held for a click) is no such sign
	if (state == EventArgs::Down)
	{
		switch (key)
		{
		case EventArgs::K_SHIFT: case EventArgs::K_LSHIFT: case EventArgs::K_RSHIFT:
		case EventArgs::K_CONTROL: case EventArgs::K_LCONTROL: case EventArgs::K_RCONTROL:
		case EventArgs::K_MENU: case EventArgs::K_LMENU: case EventArgs::K_RMENU:
		case EventArgs::K_LWIN: case EventArgs::K_RWIN:
			break;
		default:
			showFocusMark(true);
			break;
		}
	}

	if (WindowBase* exclusive = exclusiveWnd())
		return exclusive->onKeyboardButton(key, state);

	// an open context menu takes the keys that move in it and close it
	if (m_isContextMenu && m_menuWindow && m_menuWindow->getVisible()
		&& m_menuWindow->onKeyboardButton(key, state))
		return true;

	WindowBase* focus = focusWnd();
	if (focus && focus->isEnabled())
	{
		// a key that moved the focus, or removed the window that had it, was used
		if (focus->onKeyboardButton(key, state) || focusWnd() != focus)
			return true;
		// an arrow nobody used moves the focus, where the host asked for it
		if (m_arrowNavigation && key >= EventArgs::K_LEFT && key <= EventArgs::K_DOWN)
		{
			static const nav_code ways[] = { nav_left, nav_up, nav_right, nav_down };
			const nav_code way = ways[key - EventArgs::K_LEFT];
			if (state == EventArgs::Down ? focusToward(way) : focusTarget(focus, way) != nullptr)
				return true;
			focus = focusWnd();
		}
		// what the focused window has no use for is offered to the
		// windows around it
		return bubble(focus ? focus->getParentConst() : nullptr,
			[key, state](WindowBase& wnd) { return wnd.isEnabled() && wnd.onUnusedKey(key, state); });
	}
	else
		return m_rootWindow->onKeyboardButton(key, state);
}

bool System::handleChar(unsigned int code)
{
	const Dispatch dispatch(*this);
	// Windows take the character as a terminated wide string. wchar_t is
	// 16 bits wide on Windows and 32 elsewhere, so the code is copied into
	// one rather than read in place; past U+FFFF a 16-bit one gets the
	// surrogate pair.
	if (code > 0x10FFFF)
		return false;
	wchar_t text[3] = { (wchar_t)code, 0, 0 };
	if (sizeof(wchar_t) == 2 && code > 0xFFFF)
	{
		text[0] = (wchar_t)(0xD800 + ((code - 0x10000) >> 10));
		text[1] = (wchar_t)(0xDC00 + ((code - 0x10000) & 0x3FF));
	}

	if (WindowBase* exclusive = exclusiveWnd())
		return exclusive->onChar(text);

	WindowBase* focus = focusWnd();
	if (!focus || !focus->isEnabled())
		return false;

	if(code <= 31) // skip ctrl codes
		return true;

	return focus->onChar(text);
}

namespace
{
	// Where the pointer goes when no finger is down: over no window.
	const int NoPointer = -100000;
}

// The window a finger on the one under it scrolls, if any: the nearest
// around it that scrolls, unless a control on the way keeps the drag.
// A window further out that took the press, as a frame window does to be
// moved, comes after the scroller inside it.
WindowBase* System::touchScroller() const
{
	// a window picked up to be dropped elsewhere goes with the finger
	if (m_dragging || m_dragfired)
		return nullptr;
	for (WindowBase* wnd = hoverWnd(); wnd; wnd = wnd->getParentConst())
	{
		if (wnd->dragsWithPointer())
			return nullptr;
		if (wnd->scrollsByTouch())
		{
			// behind a window that takes all the input nothing scrolls
			if (const WindowBase* exclusive = exclusiveWnd())
			{
				const WindowBase* in = wnd;
				while (in && in != exclusive)
					in = in->getParentConst();
				if (!in)
					return nullptr;
			}
			return wnd;
		}
	}
	return nullptr;
}

bool System::handleTouch(int id, touch_phase phase, float x, float y)
{
	const Dispatch dispatch(*this);
	const point at(x, y);
	if (phase == touch_began)
	{
		// one finger works the pointer: a second one does nothing
		if (m_touchId != -1)
			return false;
		m_touchId = id;
		// a finger down stops what was coasting
		m_touchScroller = nullptr;
		m_touchDragging = false;
		m_touchVelocity = m_touchMoved = point(0.f, 0.f);
		m_touchStart = m_touchLast = at;
		handleMouseMove((int)x, (int)y);
		const bool used = handleMouseButton(EventArgs::Left, EventArgs::Down);
		m_touchCandidate = touchScroller();
		return used || resolve(m_touchCandidate);
	}
	if (id != m_touchId)
		return false;

	if (phase == touch_moved)
	{
		if (resolve(m_touchCandidate))
		{
			// Until the finger has gone far enough to tell a scroll from a
			// drag, the pointer stays where it went down: a window that
			// moves with the pointer does not creep under a scrolling finger.
			const point moved = at - m_touchStart;
			if (fabsf(moved.x) <= m_touchSlop && fabsf(moved.y) <= m_touchSlop)
				return true;
			const WindowHandle scroller = m_touchCandidate;
			m_touchCandidate = nullptr;
			if (fabsf(moved.y) > fabsf(moved.x))
			{
				// The press is taken back: whoever held it lets go, and the
				// button comes up over no window, where it clicks nothing.
				queryCaptureInput(nullptr);
				handleMouseMove(NoPointer, NoPointer);
				handleMouseButton(EventArgs::Left, EventArgs::Up);
				// taking the press back ran handlers: with the window gone
				// there is nothing to scroll, and the finger is a pointer again
				if (resolve(scroller))
				{
					m_touchScroller = scroller;
					m_touchDragging = true;
				}
				// from here on: what the finger moved before is not scrolled
				m_touchLast = at;
				return true;
			}
			// sideways it is a drag of the pointer from here on
		}
		if (m_touchDragging)
		{
			const point moved = at - m_touchLast;
			m_touchLast = at;
			if (WindowBase* scroller = resolve(m_touchScroller))
				scroller->onTouchScroll(moved.x, moved.y);
			m_touchMoved += moved;
			return true;
		}
		m_touchLast = at;
		return handleMouseMove((int)x, (int)y);
	}

	// lifted, or taken away
	m_touchId = -1;
	m_touchCandidate = nullptr;
	if (m_touchDragging)
	{
		m_touchDragging = false;
		// a finger that was taken away, or rested before it lifted, leaves the window where it is
		const float speed = fabsf(m_touchVelocity.y);
		if (phase == touch_cancelled || speed < 30.f)
		{
			m_touchScroller = nullptr;
			m_touchVelocity = point(0.f, 0.f);
		}
		return true;
	}

	bool used = false;
	if (phase == touch_ended)
	{
		handleMouseMove((int)x, (int)y);
		used = handleMouseButton(EventArgs::Left, EventArgs::Up);
		// the finger is gone: nothing is under it
		handleMouseMove(NoPointer, NoPointer);
	}
	else
	{
		// The pointer leaves before the button comes up, so that the
		// release clicks nothing. A press that had not yet become a drag is
		// dropped first: the way out is no drag across the screen.
		if (m_dragging && !m_dragfired)
		{
			m_dragging = false;
			m_dragWindow = nullptr;
		}
		handleMouseMove(NoPointer, NoPointer);
		used = handleMouseButton(EventArgs::Left, EventArgs::Up);
	}
	return used;
}

// The speed of a scrolling finger, measured once a frame, and the
// coasting after it lifted: the speed falls to a fifth in half a second.
void System::tickTouch(float delta)
{
	if (delta <= 0.f)
		return;
	if (m_touchDragging)
	{
		const point speed(m_touchMoved.x / delta, m_touchMoved.y / delta);
		m_touchVelocity = point(m_touchVelocity.x * 0.4f + speed.x * 0.6f, m_touchVelocity.y * 0.4f + speed.y * 0.6f);
		m_touchMoved = point(0.f, 0.f);
		return;
	}
	WindowBase* scroller = resolve(m_touchScroller);
	if (!scroller)
		return;
	const bool scrolled = scroller->onTouchScroll(m_touchVelocity.x * delta, m_touchVelocity.y * delta);
	const float keep = expf(-3.2f * delta);
	m_touchVelocity = point(m_touchVelocity.x * keep, m_touchVelocity.y * keep);
	if (!scrolled || fabsf(m_touchVelocity.y) < 12.f)
	{
		m_touchScroller = nullptr;
		m_touchVelocity = point(0.f, 0.f);
	}
}

bool System::handleComposition(const std::string& text, int caret)
{
	const Dispatch dispatch(*this);
	WindowBase* focus = focusWnd();
	if (!focus || !focus->isEnabled())
		return false;

	// the caret counts characters; the windows count wchar_t units
	const std::wstring units = UTF8ToUTF16(text);
	size_t at = units.length();
	if (caret >= 0)
	{
		at = 0;
		for (int i = 0; i < caret && at < units.length(); ++i)
		{
			const unsigned c = (unsigned)units[at];
			at += (c >= 0xD800 && c <= 0xDBFF && at + 1 < units.length()) ? 2 : 1;
		}
	}
	return focus->onComposition(units, at);
}

bool System::getTextInputRect(Rect& out)
{
	WindowBase* focus = focusWnd();
	return focus && focus->isEnabled() && focus->getTextInputRect(out);
}

bool System::wantsTextInput() const
{
	const WindowBase* focus = focusWnd();
	return focus && focus->isEnabled() && focus->wantsTextInput();
}

bool System::getTextInputState(TextInputState& out)
{
	out = TextInputState();
	WindowBase* focus = focusWnd();
	return focus && focus->isEnabled() && focus->getTextInputState(out);
}

bool System::replaceTextInput(size_t start, size_t end, const std::string& text)
{
	const Dispatch dispatch(*this);
	WindowBase* focus = focusWnd();
	if (!focus || !focus->isEnabled())
		return false;
	return focus->replaceTextInput(start, end, UTF8ToUTF16(text));
}

bool System::setTextInputSelection(size_t anchor, size_t caret)
{
	const Dispatch dispatch(*this);
	WindowBase* focus = focusWnd();
	return focus && focus->isEnabled() && focus->setTextInputSelection(anchor, caret);
}

namespace
{
	struct AreaWalk
	{
		std::vector<System::TextInputArea>& out;
		std::vector<WindowBase*> boxes;	// the window of each box entry in out
		WindowBase* focus;

		bool inside(const WindowBase* wnd, const WindowBase* box) const
		{
			for (; wnd; wnd = wnd->getParent())
				if (wnd == box)
					return true;
			return false;
		}

		// draw order, which is also tap order: a later window takes taps
		// over an earlier one (GetTargetWindow)
		void visit(WindowBase& wnd, const Rect& clip, bool enabled, bool top)
		{
			if (!wnd.getVisible() || wnd.getIgnoreInputEvents())
				return;
			enabled = enabled && wnd.getEnabled();
			const Rect area = wnd.getArea();
			const Rect onScreen(wnd.transformToRootCoord(area.getPosition()), area.getSize());
			const Rect shown = onScreen.getIntersection(clip);
			if (shown.getWidth() <= 0.f || shown.getHeight() <= 0.f)
				return;
			TextInputState kind;
			if (enabled && wnd.wantsTextInput() && wnd.getTextInputKind(kind))
			{
				System::TextInputArea a;
				a.rect = shown;
				a.multiLine = kind.multiLine;
				a.numeric = kind.numeric;
				a.password = kind.password;
				a.focused = &wnd == focus;
				out.push_back(a);
				boxes.push_back(&wnd);
			}
			else if (!top)
			{
				// what this window hides of the boxes before it; a part of
				// a box (its scroll bar) leaves the tap to the box
				const size_t count = boxes.size();
				for (size_t i = 0; i < count; ++i)
				{
					if (!boxes[i] || inside(&wnd, boxes[i]))
						continue;
					const Rect hidden = shown.getIntersection(out[i].rect);
					if (hidden.getWidth() <= 0.f || hidden.getHeight() <= 0.f)
						continue;
					System::TextInputArea c;
					c.rect = hidden;
					c.cover = true;
					out.push_back(c);
					boxes.push_back(nullptr);
				}
			}
			for (const auto& child : wnd.getChildren())
				if (child)
					visit(*child, shown, enabled, false);
		}
	};
}

void System::getTextInputAreas(std::vector<TextInputArea>& out)
{
	out.clear();
	WindowBase& root = getRootWindow();
	AreaWalk walk{ out, {}, focusWnd() };
	walk.visit(root, Rect(point(0.f, 0.f), root.getArea().getSize()), true, true);
}

float System::revealTextInput(float visibleBottom)
{
	Rect caret;
	if (!getTextInputRect(caret))
		return 0.f;
	// inner panes first; the caret's top stays inside each pane
	const Dispatch dispatch(*this);
	WindowBase* focus = focusWnd();
	for (WindowBase* outer = focus ? focus->getParentConst() : nullptr; outer && caret.m_bottom > visibleBottom; outer = outer->getParentConst())
	{
		if (!outer->scrollsByTouch())
			continue;
		const float top = outer->transformToRootCoord(outer->getArea().getPosition()).y;
		const float by = (std::min)(caret.m_bottom - visibleBottom, caret.m_top - top);
		if (by <= 0.f)
			continue;
		outer->onTouchScroll(0.f, -by);
		// the scroll ran handlers: the caret, or the pane, may be gone
		if (!getTextInputRect(caret) || isLeaving(outer))
			return 0.f;
	}
	return (std::max)(0.f, caret.m_bottom - visibleBottom);
}

void System::handleViewportChange()
{
	Size viewport = m_render.getViewportSize();
	updateSize(viewport);
}

void System::handleFocusLost()
{
	const Dispatch dispatch(*this);
	// the releases of keys held now go to another window
	m_systemkeys = 0;
	LeaveExclusiveInputMode();
	queryCaptureInput(nullptr);
	queryInputFocus(nullptr);
}

namespace
{
	// The tab stops under a window, in the order of the layout. A hidden or
	// disabled window is passed by with all that is in it, a control built
	// of parts keeps its parts to itself, and another tab scope (a frame
	// window) is not entered.
	void collectTabStops(WindowBase* from, std::vector<WindowBase*>& stops)
	{
		WindowBase::children_t& children = from->getChildren();
		for (size_t i = 0; i < children.size(); ++i)
		{
			WindowBase* child = children[i].get();
			if (!child || !child->getVisible() || !child->getEnabled())
				continue;
			if (child->isTabScope())
				continue;
			if (child->isTabStop())
				stops.push_back(child);
			if (child->tabsInside())
				collectTabStops(child, stops);
		}
	}
}

std::vector<WindowBase*> System::tabOrder(WindowBase* from) const
{
	std::vector<WindowBase*> stops;
	if (!m_rootWindow)
		return stops;

	// the scope: the frame window the window is in, the window that has
	// all the input, or the root
	WindowBase* scope = nullptr;
	for (WindowBase* w = from; w && !scope; w = w->getParentConst())
	{
		if (w->isTabScope() || w == exclusiveWnd())
			scope = w;
	}
	if (!scope && !from)
	{
		// no window to start from: the frame window in front
		WindowBase::children_t& top = m_rootWindow->getChildren();
		for (size_t i = top.size(); i-- > 0 && !scope;)
		{
			WindowBase* w = top[i].get();
			if (w && w->isTabScope() && w->getVisible() && w->getEnabled() && w != m_menuWindow.get())
				scope = w;
		}
	}
	if (!scope)
		scope = m_rootWindow.get();
	if (!scope->getVisible() || !scope->isEnabled())
		return stops;

	collectTabStops(scope, stops);
	// those given a place come first, lowest first; equal ones and the
	// rest keep the order of the layout
	std::stable_sort(stops.begin(), stops.end(), [](const WindowBase* a, const WindowBase* b)
	{
		const int ia = a->getTabIndex() > 0 ? a->getTabIndex() : INT_MAX;
		const int ib = b->getTabIndex() > 0 ? b->getTabIndex() : INT_MAX;
		return ia < ib;
	});
	return stops;
}

bool System::focusNext(bool backward)
{
	const Dispatch dispatch(*this);
	WindowBase* focus = focusWnd();
	const std::vector<WindowBase*> stops = tabOrder(focus);
	if (stops.empty())
		return false;

	const size_t count = stops.size();
	size_t at = 0;
	while (at < count && stops[at] != focus)
		++at;
	WindowBase* next;
	if (at == count)
		next = backward ? stops[count - 1] : stops[0];	// the focus is on none of them
	else
		next = stops[backward ? (at + count - 1) % count : (at + 1) % count];
	if (next == focus)
		return false;
	return moveFocus(next);
}

// The focus goes to a window and what scrolls around it shows it.
bool System::moveFocus(WindowBase* to)
{
	const Dispatch dispatch(*this);
	if (!to || !queryInputFocus(to) || focusWnd() != to)
		return false;
	for (WindowBase* outer = to->getParentConst(); outer; outer = outer->getParentConst())
		outer->showDescendant(*to);
	return true;
}

namespace
{
	Rect rootRect(WindowBase* wnd)
	{
		const Rect area = wnd->getArea();
		return Rect(wnd->transformToRootCoord(area.getPosition()), area.getSize());
	}

	bool shownInTree(const WindowBase* wnd)
	{
		for (; wnd; wnd = wnd->getParent())
			if (!wnd->getVisible())
				return false;
		return true;
	}
}

WindowBase* System::focusTarget(WindowBase* from, nav_code direction) const
{
	if (!from || direction < nav_left || direction > nav_down)
		return nullptr;

	// a window the layout names goes before the nearest one: looked up
	// beside the window first, then from each window around it
	const std::string& link = from->getFocusLink(direction);
	if (!link.empty())
	{
		for (WindowBase* around = from->getParentConst(); around; around = around->getParentConst())
		{
			window_ptr named = around->find(link);
			if (!named)
				continue;
			// its own name keeps the focus where it is
			if (named.get() == from)
				return nullptr;
			if (shownInTree(named.get()) && named->isEnabled())
				return named.get();
			break;	// hidden or disabled: the nearest one instead
		}
	}

	// The nearest tab stop that lies that way. One that the focused window
	// points at (their sides overlap across the direction) goes before one
	// off to a side, however near that is.
	const std::vector<WindowBase*> stops = tabOrder(from);
	const Rect f = rootRect(from);
	const bool across = direction == nav_left || direction == nav_right;
	// Up and down a scrolling window the ones inside it come first: what
	// it has scrolled out of sight lies further off than a window beside
	// it, and is still the next one.
	const WindowBase* scroller = nullptr;
	for (const WindowBase* w = from->getParent(); w && !across && !scroller; w = w->getParent())
	{
		if (w->scrollsByTouch())
			scroller = w;
	}
	WindowBase* best = nullptr;
	bool bestInside = false;
	bool bestFacing = false;
	float bestScore = 0.f;
	for (size_t i = 0; i < stops.size(); ++i)
	{
		WindowBase* stop = stops[i];
		if (stop == from)
			continue;
		const Rect r = rootRect(stop);
		bool ahead = false;
		float gap = 0.f;
		switch (direction)
		{
		case nav_left:
			ahead = (r.m_left < f.m_left || r.m_right <= f.m_left) && r.m_right < f.m_right;
			gap = f.m_left - r.m_right;
			break;
		case nav_right:
			ahead = (r.m_right > f.m_right || r.m_left >= f.m_right) && r.m_left > f.m_left;
			gap = r.m_left - f.m_right;
			break;
		case nav_up:
			ahead = (r.m_top < f.m_top || r.m_bottom <= f.m_top) && r.m_bottom < f.m_bottom;
			gap = f.m_top - r.m_bottom;
			break;
		default:
			ahead = (r.m_bottom > f.m_bottom || r.m_top >= f.m_bottom) && r.m_top > f.m_top;
			gap = r.m_top - f.m_bottom;
			break;
		}
		if (!ahead)
			continue;
		gap = (std::max)(gap, 0.f);

		// the sides across the direction
		const float flo = across ? f.m_top : f.m_left, fhi = across ? f.m_bottom : f.m_right;
		const float rlo = across ? r.m_top : r.m_left, rhi = across ? r.m_bottom : r.m_right;
		const bool facing = rlo < fhi && flo < rhi;
		const float aside = facing ? 0.f : (rlo >= fhi ? rlo - fhi : flo - rhi);
		const float centres = fabsf((rlo + rhi) - (flo + fhi)) * 0.5f;
		const float score = gap + aside * 2.f + centres * 0.05f;
		bool inside = false;
		for (const WindowBase* w = stop->getParent(); w && scroller && !inside; w = w->getParent())
			inside = w == scroller;

		bool better = !best;
		if (!better && inside != bestInside)
			better = inside;
		else if (!better && facing != bestFacing)
			better = facing;
		else if (!better)
			better = score < bestScore;
		if (better)
		{
			best = stop;
			bestInside = inside;
			bestFacing = facing;
			bestScore = score;
		}
	}
	return best;
}

bool System::focusToward(nav_code direction)
{
	WindowBase* focus = focusWnd();
	if (!focus)
		return false;
	return moveFocus(focusTarget(focus, direction));
}

bool System::handleNavigation(nav_code direction)
{
	const Dispatch dispatch(*this);
	if (direction < nav_left || direction > nav_down)
		return false;
	// a window that has all the input (a key binder waiting for a key)
	// keeps the pad off the windows behind it
	if (exclusiveWnd())
		return false;
	static const EventArgs::Keys arrows[] = { EventArgs::K_LEFT, EventArgs::K_RIGHT, EventArgs::K_UP, EventArgs::K_DOWN };
	const EventArgs::Keys arrow = arrows[direction];

	// an open context menu has the pad as it has the keys
	if (m_isContextMenu && m_menuWindow && m_menuWindow->getVisible())
	{
		const bool used = m_menuWindow->onKeyboardButton(arrow, EventArgs::Down);
		m_menuWindow->onKeyboardButton(arrow, EventArgs::Up);
		return used;
	}

	WindowBase* focus = focusWnd();
	if (!focus || !focus->isEnabled())
		return false;
	// whoever steers with a pad is shown where the focus is
	showFocusMark(true);

	if (focus->onNavigate(arrow))
		return true;
	if (focusToward(direction))
		return true;
	// nothing that way to go to: what scrolls around the focus scrolls
	focus = focusWnd();
	return bubble(focus ? focus->getParentConst() : nullptr, [this, arrow](WindowBase& wnd) {
		if (!wnd.isEnabled())
			return false;
		const WindowHandle asked(&wnd);
		if (!wnd.onUnusedKey(arrow, EventArgs::Down))
			return false;
		// the release goes to the window that took the press, if it is still there
		if (WindowBase* still = resolve(asked))
			still->onUnusedKey(arrow, EventArgs::Up);
		return true;
	});
}

bool System::handleAction(nav_code action, bool down)
{
	const Dispatch dispatch(*this);
	const EventArgs::ButtonState state = down ? EventArgs::Down : EventArgs::Up;
	if (action != nav_accept && action != nav_cancel)
		return false;
	// A window that has all the input gets no key made of a pad's button:
	// a key binder would bind Space or Escape to it.
	if (exclusiveWnd())
		return false;
	if (action == nav_cancel)
		return routeKey(EventArgs::K_ESCAPE, state);

	const bool menu = m_isContextMenu && m_menuWindow && m_menuWindow->getVisible();
	WindowBase* focus = menu ? nullptr : focusWnd();
	if (focus && focus->isEnabled())
	{
		if (down)
			showFocusMark(true);
		if (focus->onAccept(state))
			return true;
	}
	return routeKey(EventArgs::K_SPACE, state);
}

bool System::proceedSystemKey(EventArgs::Keys key, EventArgs::ButtonState state)
{
	switch(key)
	{
		case EventArgs::K_TAB:
			// Tab goes round the tab stops of the frame window the focus is
			// in. With no focus it does nothing: a game decides when its
			// interface takes the keyboard (focusNext, setInputFocus).
			if (focusWnd() && state == EventArgs::Down)
				focusNext((m_systemkeys & SHIFT) != 0);

			break;
		case EventArgs::K_SHIFT:
		case EventArgs::K_LSHIFT:
		case EventArgs::K_RSHIFT:
			state == EventArgs::Down ? m_systemkeys |= SHIFT : m_systemkeys &= ~SHIFT;
			break;
		case EventArgs::K_CONTROL:
		case EventArgs::K_LCONTROL:
		case EventArgs::K_RCONTROL:
			state == EventArgs::Down ? m_systemkeys |= CONTROL : m_systemkeys &= ~CONTROL;
			break;
		case EventArgs::K_MENU:
		case EventArgs::K_LMENU:
		case EventArgs::K_RMENU:
			state == EventArgs::Down ? m_systemkeys |= MENU : m_systemkeys &= ~MENU;
			break;
		case EventArgs::K_LWIN:
		case EventArgs::K_RWIN:
			state == EventArgs::Down ? m_systemkeys |= WIN : m_systemkeys &= ~WIN;
			break;
		case EventArgs::K_ESCAPE:
		case EventArgs::K_RETURN:
		default:
			return false;
			break;
	};
	return true;
}

std::string System::getClipboardText()
{
	return m_clipboard ? m_clipboard->getText() : m_clipboardText;
}

void System::setClipboardText(const std::string& text)
{
	if (m_clipboard)
		m_clipboard->setText(text);
	else
		m_clipboardText = text;
}

bool System::isSysKeyPressed(unsigned int key)
{
	return (m_systemkeys & key) > 0;
}

void System::logEvent(log::level level, const std::string& message)
{
	if (message.empty())
		return;
	m_logger.write(level, message);
	if (m_automation)
		m_automation->logged(level, message);
}

void System::logPrint(const std::string& text)
{
	if (!text.empty())
		m_logger.write(log::message, text);
	if (m_automation)
		m_automation->printed(text);
}

WindowBase* System::find(const std::string& name)
{
	if(m_rootWindow)
		return m_rootWindow->findChildWindow(name);

	return nullptr;
}

void System::showFocusMark(bool show)
{
	if (show == m_focusMark)
		return;
	m_focusMark = show;
	if (WindowBase* focus = focusWnd())
		focus->invalidate();
}

bool System::queryInputFocus(WindowBase* wnd)
{
	// focusing the focused window again (a click in a text box does) is
	// no change: it must not tell the window it lost the focus
	const Dispatch dispatch(*this);
	if (wnd && wnd == focusWnd())
		return true;
	const auto available = [wnd] { return !wnd || (wnd->isEnabled() && isShown(*wnd)); };
	if (!available())
		return false;
	const WindowHandle target(wnd);
	if (WindowBase* old = focusWnd())
	{
		// The losing handler can redirect focus, hide the next window or remove it.
		m_focusWindow = nullptr;
		old->resetInputFocus();
		old->onFocusLost(wnd);
		if (focusWnd())
			return focusWnd() == wnd;
		if ((wnd && !resolve(target)) || !available())
			return false;
	}
	m_focusWindow = target;

	if (wnd)
	{
		wnd->setInputFocus(false);
		wnd->onFocusGained();
	}

	// the handler may have moved the focus on, or removed the window
	return focusWnd() == wnd;
}

void System::queryCaptureInput(WindowBase* wnd)
{
	const Dispatch dispatch(*this);
	if (wnd && (!wnd->isEnabled() || !isShown(*wnd)))
		return;
	const uint64_t gesture = ++m_pointerGesture;
	const WindowHandle target(wnd);
	if (WindowBase* old = captureWnd())
	{
		m_captureWindow = nullptr;
		old->onCaptureLost();
		// A listener can replace the capture or remove the destination.
		if (gesture != m_pointerGesture || (wnd && !resolve(target)))
			return;
		if (wnd && (!wnd->isEnabled() || !isShown(*wnd)))
			return;
	}
	m_captureWindow = target;
	if (wnd)
		wnd->onCaptureGained();
}

void System::cancelPointerGesture(uint64_t gesture)
{
	if (!gesture || gesture != m_pointerGesture)
		return;
	const Dispatch dispatch(*this);
	m_lastPressTime = -1.;
	if (m_dragging || m_dragfired)
	{
		m_dragging = false;
		m_dragWindow = nullptr;
		m_dragfreeze = false;
		if (m_dragfired)
		{
			m_dragfired = false;
			getDragContainer()->reset();
		}
	}
	if (m_pointerGesture == gesture)
		queryCaptureInput(nullptr);
}

void System::releaseInputFor(WindowBase& root, WindowBase* fallback)
{
	const Dispatch dispatch(*this);
	auto inside = [&root](WindowBase* w) {
		return w && (w == &root || w->isChildrenOf(&root));
	};
	if (inside(exclusiveWnd()))
		LeaveExclusiveInputMode();
	if (inside(dragWnd()) && (m_dragging || m_dragfired))
		cancelPointerGesture(m_pointerGesture);
	else if (inside(captureWnd()))
		queryCaptureInput(nullptr);
	if (inside(focusWnd()))
		queryInputFocus(fallback);
}

void System::EnterExclusiveInputMode(WindowBase* wnd)
{
	if (wnd && wnd->isEnabled() && isShown(*wnd))
		m_exclusiveInputWindow = wnd;
}
void System::LeaveExclusiveInputMode()
{
	m_exclusiveInputWindow = nullptr;
}

static window_ptr GetTargetWindow(const point& pt, WindowBase::children_t& list)
{
	window_ptr ret;
	WindowBase::child_riter i = list.rbegin();
	WindowBase::child_riter end = list.rend();
	while(i != end)
	{
		window_ptr p = (*i);
		++i;
		if (!p->hitTest(pt)) continue;

		ret = GetTargetWindow(pt, p->getChildren());
		if(!ret) ret = p;
		break;
	}
	return ret;
}

WindowBase* System::getTargetWindow(const point& pt) const
{
	return GetTargetWindow(pt, m_rootWindow->getChildren()).get();
}

void System::executeScript(const std::string& filename, WindowBase* wnd) {
	if (!m_scriptSys.ExecuteFile(filename, wnd))
	{
		logEvent(log::error, std::string("Unable to execute Lua file: ") + m_scriptSys.GetLastError());
	}
}

void System::executeScript(const std::string& filename)
{
	if(!m_scriptSys.ExecuteFile(filename))
	{
		logEvent(log::error, std::string("Unable to execute Lua file: ") + m_scriptSys.GetLastError());
	}
}

void System::setShowCursor(bool visible) {
	m_cursor.setVisible(visible);
}

void System::render()
{
	m_render.doRender();
	// the automation's highlight goes over the GUI, under the cursor
	if (m_automation)
		m_automation->drawOverlay(m_render);
	if(m_cursor.isVisible())
		getCursor().render();
}
namespace
{
	struct tickClear{
		bool operator()(const WindowHandle& slot)
		{
			// empty slots are windows destroyed during the tick
			WindowBase* obj = slot.get();
			return !obj || obj->isUnsubscribePending();
		}
	};
}
void System::tick(float delta)
{
	const Dispatch dispatch(*this);
	delta = m_automation ? m_automation->tickDelta(delta) : delta;
	m_clock += delta;
	tickTouch(delta);
	if (m_animator->hasTracks()) m_animator->step(delta);
	m_inTick = true;
	// While m_inTick is set nothing adds to or erases from m_tickedWnd:
	// new subscribers wait in m_subscribeTickWnd and destroyed windows only
	// blank their slot. Index-based on purpose, so a handler can never
	// leave this loop holding a stale iterator. A window an earlier one
	// removed in this tick is passed by, as a destroyed one is.
	// NOLINTNEXTLINE(modernize-loop-convert): by index, as said above
	for (std::vector<WindowHandle>::size_type n = 0; n < m_tickedWnd.size(); ++n)
	{
		if (WindowBase* wnd = resolve(m_tickedWnd[n]))
			wnd->onTick(delta);
	}
	m_inTick = false;

	// Always sweep: drops unsubscribed windows and slots blanked by
	// windows destroyed during the loop above.
	m_tickedWnd.erase(std::remove_if(m_tickedWnd.begin(), m_tickedWnd.end(), tickClear()), m_tickedWnd.end());
	m_tickClear = false;

	if(!m_subscribeTickWnd.empty())
	{
		m_tickedWnd.insert(m_tickedWnd.end(), m_subscribeTickWnd.begin(), m_subscribeTickWnd.end());
		m_subscribeTickWnd.clear();
	}

	if(m_activateTooltip)
	{
		m_tttime += delta;
		if(m_tttime >= m_ttdelay)
		{
			m_tttime = 0.f;
			m_activateTooltip = false;

			showTooltip(hoverWnd());
		}
	}

	if(m_tooltipWindow->getVisible() && m_ttlifetime > 1.f)
	{
		m_tttime += delta;
		if(m_tttime >= m_ttlifetime)
		{
			hideTooltip(hoverWnd());
		}
	}

	// the automation's waits see the frame as this tick left it
	if (m_automation)
		m_automation->afterTick();
}

void System::subscribeDraw(WindowBase* wnd)
{
	if (wnd && std::find(m_drawPreparedWnd.begin(), m_drawPreparedWnd.end(), wnd) == m_drawPreparedWnd.end())
		m_drawPreparedWnd.push_back(wnd);
}

void System::unsubscribeDraw(WindowBase* wnd)
{
	if (m_inPrepareDraw)
		std::replace(m_drawPreparedWnd.begin(), m_drawPreparedWnd.end(), wnd, (WindowBase*)nullptr);
	else
		m_drawPreparedWnd.erase(std::remove(m_drawPreparedWnd.begin(), m_drawPreparedWnd.end(), wnd), m_drawPreparedWnd.end());
}

// Index-based, as tick() is: a window subscribed on the way is prepared
// too, and one destroyed on the way leaves an empty slot.
void System::prepareWindows()
{
	if (m_drawPreparedWnd.empty())
		return;
	m_inPrepareDraw = true;
	for (std::vector<WindowBase*>::size_type n = 0; n < m_drawPreparedWnd.size(); ++n)
	{
		if (WindowBase* wnd = m_drawPreparedWnd[n])
			wnd->prepareDraw();
	}
	m_inPrepareDraw = false;
	m_drawPreparedWnd.erase(std::remove(m_drawPreparedWnd.begin(), m_drawPreparedWnd.end(), (WindowBase*)nullptr), m_drawPreparedWnd.end());
}

bool System::draw()
{
	++m_drawCount;
	updateLayouts();
	// Before the walk: what these windows run may change the tree, which
	// the walk below must not see change under it. What they change is
	// laid out again here.
	prepareWindows();
	updateLayouts();
	m_render.clearRenderList();

	m_drawCacheStats = DrawCacheStats();
	m_render.beginBatching();

	getRootWindow().draw(
		point(0.f, 0.f),
		Rect(point(0.f, 0.f),
		m_render.getSize())
		);

	m_render.endBatching();

	bool changed = m_drawCacheMode == DrawCacheOff || m_render.frameChanged();
	// Hosts may use a native pointer instead of drawing the GUI cursor.
	const point cursorPos = m_cursor.getPosition();
	if (m_render.updateGlassPointer(m_cursor.hasPosition() ? cursorPos : point(-1.f, -1.f)))
		changed = true;

	// the cursor is drawn by render(), over the GUI
	const bool cursorVisible = m_cursor.isVisible();
	if (cursorVisible != m_drawnCursorVisible || (cursorVisible && (cursorPos != m_drawnCursorPos || m_cursor.getImage() != m_drawnCursorImage)))
		changed = true;
	m_drawnCursorVisible = cursorVisible;
	m_drawnCursorPos = cursorPos;
	m_drawnCursorImage = m_cursor.getImage();
	// and so is the automation's highlight, or the last one's that left
	if ((m_automation && m_automation->overlayChanged()) || m_overlayDropped)
		changed = true;
	m_overlayDropped = false;

	m_lastDrawChanged = changed;
	if (changed)
		++m_frameVersion;
	return changed;
}

void System::setDrawCacheMode(DrawCacheMode mode)
{
	if (mode == m_drawCacheMode)
		return;
	m_drawCacheMode = mode;
	// what was cached before is not trusted: windows may have changed
	// meanwhile without telling anyone
	if (m_rootWindow)
		m_rootWindow->releaseDrawCaches();
	m_render.invalidateDrawCaches();
}

void System::reportDrawCacheMismatch(WindowBase& wnd, std::size_t cached, std::size_t fresh)
{
	++m_drawCacheStats.mismatches;
	++m_drawCacheMismatchTotal;
	logEvent(log::error, std::string("Draw cache: window '") + wnd.getName() + "' (" + wnd.getType()
		+ ") drew differently with nothing invalidated (" + std::to_string(cached) + " cached quads, "
		+ std::to_string(fresh) + " fresh): a change it draws from does not call invalidate()");
}
void System::invalidateLayout(WindowBase* wnd)
{
	if (!wnd) return;
	// the set answers "already queued?" without a scan: a load queues
	// every window it creates, several times over
	if (m_dirtyLayoutSet.insert(wnd).second)
		m_dirtyLayouts.push_back(wnd);
}

namespace
{
	window_ptr holdWindow(WindowBase* wnd)
	{
		if (!wnd) return window_ptr();
		return std::static_pointer_cast<WindowBase>(wnd->weak_from_this().lock());
	}

	/// A suspended container from `wnd` up to `root` (both included).
	bool heldBack(WindowBase* wnd, WindowBase* root)
	{
		for (WindowBase* w = wnd; w; w = w->getParentConst())
		{
			if (w->isLayoutSuspended() && w->isLayoutContainer())
				return true;
			if (w == root)
				break;
		}
		return false;
	}
}

void System::updateStyles()
{
	if (m_styles->pending()) m_styles->flush();
}

void System::updateLayouts()
{
	// styles first: a styled value may change a layout
	updateStyles();
	// A handler run by a solve may ask for another flush: what it queues is
	// solved by the next pass of this one.
	if (m_flushingLayouts || m_dirtyLayouts.empty()) return;
	m_flushingLayouts = true;

	// Windows whose root is suspended; held so none is destroyed under
	// the flush, queued again when it ends.
	std::vector<window_ptr> deferred;
	std::unordered_set<WindowBase*> deferredSet; // what deferred holds
	const int maxPasses = 8;
	for (int pass = 0; pass < maxPasses && !m_dirtyLayouts.empty(); ++pass)
	{
		// Resolve each queued window to the roots it affects: its own, and
		// its parent's (a window that has just left its parent's layout has
		// no root of its own). Nothing here runs a handler.
		std::vector<window_ptr> roots;
		std::unordered_set<WindowBase*> rootSet; // what roots holds
		for (size_t n = 0; n < m_dirtyLayouts.size(); ++n)
		{
			WindowBase* wnd = m_dirtyLayouts[n];
			if (!wnd) continue;
			WindowBase* parent = wnd->getParentConst();
			WindowBase* candidates[2] = {
				wnd->getLayoutRoot(),
				parent && parent->isLayoutContainer() ? parent->getLayoutRoot() : nullptr
			};
			for (WindowBase* root : candidates)
			{
				if (!root) continue;
				// A suspended container on the way to the root (the root
				// too) waits for resumeLayout(): the window stays queued
				// until then.
				if (heldBack(wnd, root))
				{
					if (deferredSet.count(wnd)) continue;
					window_ptr held = holdWindow(wnd);
					if (held)
					{
						deferredSet.insert(wnd);
						deferred.push_back(held);
					}
					continue;
				}
				if (rootSet.count(root)) continue;
				window_ptr held = holdWindow(root);
				if (held)
				{
					rootSet.insert(root);
					roots.push_back(held);
				}
			}
		}
		m_dirtyLayouts.clear();
		m_dirtyLayoutSet.clear();

		// The roots are held: a handler may destroy windows (they leave the
		// queue in onWindowDestroyed) or queue more, never pull a root away
		// from under its solve.
		for (size_t r = 0; r < roots.size(); ++r)
		{
			++m_layoutSolves;
			SolveLayout(*roots[r], *this);
		}
	}

	if (!m_dirtyLayouts.empty())
		logEvent(log::warning, "Layouts kept changing for 8 passes; the rest are solved next frame");
	for (size_t n = 0; n < deferred.size(); ++n)
		if (m_dirtyLayoutSet.insert(deferred[n].get()).second)
			m_dirtyLayouts.push_back(deferred[n].get());
	m_flushingLayouts = false;
}

void System::showTooltip(WindowBase* wnd)
{
	if(wnd && wnd->hasTooltip())
	{
		wnd->onTooltipShow();
	}
	static_cast<Tooltip*>(m_tooltipWindow.get())->show();
}
void System::hideTooltip(WindowBase* wnd)
{
	if(wnd && wnd->hasTooltip())
	{
		wnd->onTooltipHide();
	}
	static_cast<Tooltip*>(m_tooltipWindow.get())->reset();
}

bool System::startDrag(WindowBase* wnd, point offset)
{
	if(!wnd) return false;

	// a script or the host may call this outside an event: a window its
	// handlers remove lives until it returns, as in one
	const Dispatch dispatch(*this);
	m_dragContainer->rise();
	DragContainer* dc = getDragContainer();
	if(wnd->isDraggable() && dc->startDrag(wnd, offset))
	{
		point pt = m_cursor.getPosition() - offset;
		dc->setPosition(pt);
		m_dragfired = true;
		WindowBase* mouseWnd = getTargetWindow(m_cursor.getPosition());
		dc->update(mouseWnd, pt);
		return true;
	}
	return false;
}

bool System::stopDrag(void)
{
	if (m_dragfreeze)
		return false;

	const Dispatch dispatch(*this);
	if(m_dragfired)
	{
		DragContainer* dc = getDragContainer();
		m_dragfired = !dc->stopDrag();
	}

	if (!m_dragfired)
	{
		m_dragfreeze = false;
		m_dragWindow = nullptr;
		m_dragging = false;
	}

	return !m_dragfired;
}

void System::subscribeTick(WindowBase* wnd)
{
	if(!wnd) return;

	const auto same = [wnd](const WindowHandle& h) { return h.get() == wnd; };
	if (std::find_if(m_tickedWnd.begin(), m_tickedWnd.end(), same) != m_tickedWnd.end())
		return;

	if(m_inTick)
	{
		if (std::find_if(m_subscribeTickWnd.begin(), m_subscribeTickWnd.end(), same) != m_subscribeTickWnd.end())
			return;
		m_subscribeTickWnd.emplace_back(wnd);
	}
	else
	{
		m_tickedWnd.emplace_back(wnd);
	}
}

void System::unsubscribeTick(WindowBase* wnd)
{
	if(m_inTick) return;
	if(!wnd) return;

	const auto same = [wnd](const WindowHandle& h) { return h.get() == wnd; };
	std::vector<WindowHandle>::iterator i = std::find_if(m_tickedWnd.begin(), m_tickedWnd.end(), same);
	if(i != m_tickedWnd.end())
		m_tickedWnd.erase(i);
}


void System::updateSize(Size& sz)
{
	if(m_rootWindow)
	{
		m_rootWindow->setSize(sz);
		m_rootWindow->onSized(false);
	}
}

bool System::isMouseInGui() const
{
	if (m_rootWindow && hoverWnd() && hoverWnd() != m_rootWindow.get())
		return true;
	return false;
}

bool System::isMouseInGui(float x, float y) const
{
	if (exclusiveWnd())
		return true;

	// getTargetWindow() looks among the root's children: over the bare root,
	// or outside it, it finds none
	return m_rootWindow && getTargetWindow(point(x, y)) != nullptr;
}

}
