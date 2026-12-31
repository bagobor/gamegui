#include "stdafx.h"
#include "scriptbinding.h"
#include "window.h"
#include "framewindow.h"
#include "styleengine.h"

#include "utils.h"
#include "system.h"
#include "windowmanager.h"
#include "automation.h"

#include "eventtypes.h"

#include "../xml/xml.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

namespace gui
{

WindowBase::WindowBase(System& sys, const std::string& name) :
	TreeNode<WindowBase>(name),
	ScriptObject<WindowBase>(sys.getScriptSystem()),
	m_suspended(false),
	m_area(0.f, 0.f, 1.f, 1.f),
	m_alignmentRect(0.f, 0.f, 0.f, 0.f),
	m_alignment(0),
	m_stickRect(0.f, 0.f, 0.f, 0.f),
	m_stick(0),
	m_visible(true),
	m_enabled(true),
	m_userData(0),
	m_alwaysOnTop(false),
	m_focus(false),
	m_ignoreInputEvents(false),
	m_tabstop(false),
	m_draggable(false),
	m_acceptDrop(false),
	m_tooltip(false),
	m_unsubscribePending(false),
	m_customDraw(false),
	m_invalidated(true),
	m_disableRise(false),
	m_layoutSolvedSize(-1.f, -1.f),
	m_layoutAppliedSize(-1.f, -1.f),
	m_notifyingLayout(false),
	m_system(sys),
	m_afterRenderCallback(nullptr)
{
	m_backColor = Color(1.f, 1.f, 1.f);
	m_foreColor = sys.getSchemeColor("text", Color(0.f, 0.f, 0.f));
}


void WindowBase::bringToBack(WindowBase* child)
{
	if (m_children.size() <= 1 || !child || child->getAlwaysOnTop())
		return;
	moveChild(*child, 0);
}

void WindowBase::moveToFront(WindowBase* child)
{
	if (m_children.size() <= 1 || !child) return;

	// in front of every other child, but one not always on top stays
	// behind those that are: it takes the place of the first of them
	size_t index = m_children.size() - 1;
	if (!child->getAlwaysOnTop())
	{
		size_t place = 0;
		for (const node_ptr& other : m_children)
		{
			if (other.get() == child)
				continue;
			if (other->getAlwaysOnTop())
			{
				index = place;
				break;
			}
			++place;
		}
	}
	moveChild(*child, index);
}


void WindowBase::setEnabled(bool enable)
{
	if (m_enabled == enable)
		return;
	m_enabled = enable;
	syncDisabledBits(m_parent && !m_parent->isEnabled());
	invalidate();
	if (!enable)
		m_system.releaseInputFor(*this);
	// a disabled window takes no hover: the one under the cursor leaves it,
	// or gets it back. The system looks the window up again: a handler
	// above may have destroyed the one that was there.
	m_system.refreshHover();
}

void WindowBase::syncDisabledBits(bool parentDisabled)
{
	const bool off = parentDisabled || !m_enabled;
	// the windows inside already match this one's bit
	if (hasState(State::Disabled) == off)
		return;
	setStateBits(State::Disabled, off);
	for (const node_ptr& child : m_children)
		child->syncDisabledBits(off);
}

void WindowBase::onParentChange(WindowBase* /*old_parent*/)
{
	// in a new place: matched at the next style flush, with its subtree
	if (m_parent)
		m_system.styles().windowReady(*this);
	// put into a disabled window, or taken out of one
	syncDisabledBits(m_parent && !m_parent->isEnabled());
	// and the hover with it, once the window is in its new place: a window
	// taken out runs no handler, as its parent may be going
	if (m_parent)
		m_system.refreshHover();
}

const std::string& WindowBase::getFocusLink(int direction) const
{
	static const std::string none;
	if (!m_focusLinks || direction < 0 || direction > 3)
		return none;
	return (*m_focusLinks)[direction];
}

void WindowBase::setFocusLink(int direction, const std::string& name)
{
	if (direction < 0 || direction > 3)
		return;
	if (!m_focusLinks)
	{
		if (name.empty())
			return;
		m_focusLinks = std::make_shared<std::array<std::string, 4> >();
	}
	(*m_focusLinks)[direction] = name;
}

bool WindowBase::isEnabled() const
{
	for (const WindowBase* w = this; w; w = w->getParent())
		if (!w->m_enabled)
			return false;
	return true;
}

float WindowBase::shownOpacity() const
{
	if (drawsDisabledLook())
		return 1.f;
	// how far towards disabled the window has come
	const float w = m_enabledFade.weight();
	const float disabled = m_enabledFade.to() == 1 ? w : 1.f - w;
	if (disabled <= 0.f)
		return 1.f;
	return 1.f + (m_system.getWindowManager().getDisabledOpacity() - 1.f) * disabled;
}

void WindowBase::rise()
{
	if (getDisableRise() || !m_parent) return;
	m_parent->rise();
}


void WindowBase::moveToFront()
{
	if (m_parent)
		m_parent->moveToFront(this);
}

void WindowBase::bringToBack()
{
	if (m_parent)
		m_parent->bringToBack(this);
}

WindowBase::~WindowBase()
{
	send(events::DestroyedEvent());
	m_system.onWindowDestroyed(this);
	// from here on every handle to the window reads as null
	m_handleToken.reset();
}

WindowHandle::WindowHandle(WindowBase* wnd)
	: m_wnd(wnd)
{
	if (!wnd)
		return;
	if (!wnd->m_handleToken)
		wnd->m_handleToken = std::make_shared<char>();
	m_alive = wnd->m_handleToken;
}

namespace
{
	bool layoutLength(float v)
	{
		return std::isfinite(v) && v >= 0.f;
	}

	std::string number(float v)
	{
		char text[32];
		snprintf(text, sizeof(text), "%g", v);
		return text;
	}
}

bool WindowBase::checkLayoutGap(float gap)
{
	if (layoutLength(gap))
		return true;
	m_system.logEvent(log::warning, std::string("Window '") + getName() + "': gap " + number(gap)
		+ " is not a finite value >= 0, the value is kept");
	return false;
}

bool WindowBase::checkLayoutPadding(const Rect& p)
{
	if (layoutLength(p.m_left) && layoutLength(p.m_top) && layoutLength(p.m_right) && layoutLength(p.m_bottom))
		return true;
	m_system.logEvent(log::warning, std::string("Window '") + getName() + "': padding " + number(p.m_left) + " "
		+ number(p.m_top) + " " + number(p.m_right) + " " + number(p.m_bottom)
		+ " has a side that is not a finite value >= 0, the value is kept");
	return false;
}

void WindowBase::setLayoutSpec(const LayoutSpec& spec)
{
	LayoutSpec checked = spec;
	if (!checkLayoutGap(checked.gap))
		checked.gap = m_layout.gap;
	if (!checkLayoutPadding(checked.padding))
		checked.padding = m_layout.padding;
	// queued while still a container too: a window that stops being one
	// is still a change the queue must see
	invalidateLayout();
	m_layout = checked;
	invalidateLayout();
}

void WindowBase::setLayoutDirection(LayoutDirection d)
{
	invalidateLayout();
	m_layout.direction = d;
	invalidateLayout();
}

void WindowBase::setLayoutGap(float gap)
{
	if (!checkLayoutGap(gap))
		return;
	m_layout.gap = gap;
	invalidateLayout();
}

void WindowBase::setLayoutPadding(const Rect& p)
{
	if (!checkLayoutPadding(p))
		return;
	m_layout.padding = p;
	invalidateLayout();
}

void WindowBase::setChildAlign(unsigned int flags)
{
	m_layout.childAlign = flags;
	invalidateLayout();
}

void WindowBase::setLayoutWidth(const SizeRule& r)
{
	m_layout.width = r;
	invalidateLayout();
}

void WindowBase::setLayoutHeight(const SizeRule& r)
{
	m_layout.height = r;
	invalidateLayout();
}

void WindowBase::setLayoutIgnore(bool ignore)
{
	m_layout.ignore = ignore;
	invalidateLayout();
}

bool WindowBase::isLayoutContainer() const
{
	return m_layout.direction != LayoutNone && canBeLayoutContainer();
}

bool WindowBase::letsChildrenBleed() const
{
	// a script or callback that draws on it makes it more than a grouping
	const bool drawsItself = (m_customDraw && !m_drawhandler.empty()) || m_afterRenderCallback;
	return isLayoutContainer() && !drawsItself && std::strcmp(getType(), WindowBase::GetType()) == 0;
}

bool WindowBase::isLaidOutByParent() const
{
	return m_parent && m_parent->isLayoutContainer()
		&& m_visible && !m_layout.ignore && m_stick == 0;
}

WindowBase* WindowBase::getLayoutRoot()
{
	WindowBase* root = isLayoutContainer() ? this : nullptr;
	WindowBase* w = this;
	while (w->isLaidOutByParent())
	{
		w = w->m_parent;
		root = w;
	}
	return root;
}

void WindowBase::invalidateLayout()
{
	// Only a container, or a window its parent places, has a layout to redo.
	// Whatever makes either true later (a direction set, the window added to
	// a container) invalidates by itself.
	if (!isLayoutContainer() && !(m_parent && m_parent->isLayoutContainer()))
		return;
	m_system.invalidateLayout(this);
}

void WindowBase::updateLayout()
{
	invalidateLayout();
	m_system.updateLayouts();
}

unsigned int WindowBase::placeByLayout(const Rect& rc)
{
	// recorded first: the notifications that follow must not queue this again
	m_layoutAppliedSize = rc.getSize();
	if (isLayoutContainer())
		m_layoutSolvedSize = rc.getSize();
	if (rc == m_area)
		return 0;
	unsigned int changes = 0;
	if (rc.getPosition() != m_area.getPosition())
		changes |= LayoutMoved;
	if (rc.getSize() != m_area.getSize())
		changes |= LayoutResized;
	invalidate();
	m_area = rc;
	return changes;
}

void WindowBase::notifyLaidOut(unsigned int changes, bool root)
{
	if (!changes)
		return;
	const bool wasNotifying = m_notifyingLayout;
	m_notifyingLayout = true;
	if (root)
	{
		// as setSize(): align() keeps the anchor from the margins recorded
		// before the resize; onMoved() re-sticks a Stick'ed root
		onSized();
		if (m_stick && !m_alignment)
			onMoved();
	}
	else
	{
		onMoved();
		onSized();
	}
	if (changes & LayoutResized)
		send(events::SizedEvent());
	m_notifyingLayout = wasNotifying;
}

void WindowBase::checkLayoutSize()
{
	// A window being told about its own placement queues nothing for it;
	// every other size change does, even in the middle of a solve: the
	// next pass of the same flush picks it up.
	if (m_notifyingLayout)
		return;
	const Size size = m_area.getSize();
	if (isLayoutContainer())
	{
		if (size != m_layoutSolvedSize)
			invalidateLayout();
	}
	else if (isLaidOutByParent() && size != m_layoutAppliedSize)
	{
		invalidateLayout();
	}
}

void WindowBase::onChildAdd(node_ptr& /*node*/)
{
	invalidateLayout();
	invalidate();
}

void WindowBase::onChildRemove(node_ptr& /*node*/)
{
	invalidateLayout();
	invalidate();
}

void WindowBase::onChildAdded(WindowBase& child, size_t index)
{
	if (Automation* automation = m_system.automation())
		automation->childAdded(*this, child, index);
}

void WindowBase::onChildRemoved(WindowBase& child)
{
	if (Automation* automation = m_system.automation())
		automation->childRemoved(*this, child);
	// last: the system may be all that keeps the child alive from here on
	m_system.windowRemoved(child);
}

void WindowBase::onChildMoved(WindowBase& child, size_t index)
{
	if (Automation* automation = m_system.automation())
		automation->childMoved(*this, child, index);
}

void WindowBase::setArea(const Rect& rc)
{
	if (rc != m_area)
		invalidate();
	m_area = rc;
	onMoved();
	onSized();
}

void WindowBase::setPosition(const point& pt)
{
	if (pt == m_area.getPosition()) return;

	invalidate();
	m_area.setPosition(pt);
	onMoved();
	send(events::MovedEvent());
}

void WindowBase::setSize(const Size& sz)
{
	if (sz == m_area.getSize()) return;

	invalidate();
	m_area.setSize(sz);
	onSized();
	send(events::SizedEvent());
}

bool WindowBase::isCursorInside() const {
	point pt = transformToWndCoord(m_system.getCursor().getPosition());
	return m_area.isPointInRect(pt);
}

void WindowBase::invalidate()
{
	m_invalidated = true;
	// Some windows draw from a child's rect (a slider's thumb, a list's
	// selected item): a child moved, sized, shown or hidden redraws its
	// parent too. Only the parent: this window's own children draw from
	// their own state, and their rect on screen is part of what they check.
	if (m_parent)
		m_parent->m_invalidated = true;
}

void WindowBase::releaseDrawCaches()
{
	m_drawCache.release();
	for (auto& child : m_children)
		child->releaseDrawCaches();
}

void WindowBase::collectDrawCacheBytes(std::size_t& bytes, std::size_t& windows) const
{
	if (m_drawCache.quads.capacity())
	{
		bytes += m_drawCache.bytes();
		++windows;
	}
	for (auto& child : m_children)
		child->collectDrawCacheBytes(bytes, windows);
}

void WindowBase::setVisible(bool visible)
{
	EventArgs a;
	a.name = visible ? "On_Show" : "On_Hide";
	callHandler(&a);
	const bool changed = m_visible != visible;
	m_visible = visible;
	if (changed)
	{
		invalidateLayout();
		invalidate();
		// a hidden window keeps no quads
		if (!visible)
		{
			releaseDrawCaches();
			m_system.releaseInputFor(*this);
		}
	}
}

const char* stateName(unsigned short bit)
{
	static const char* const names[] = { "checked", "focused", "hovered", "pressed", "open", "disabled", "user1", "user2", "user3", "user4" };
	for (int i = 0; i < 10; ++i)
		if (bit == (1u << i))
			return names[i];
	return "";
}

bool parseStateName(const std::string& name, unsigned short& bit)
{
	std::string lower(name);
	for (char& c : lower)
		c = (char)tolower((unsigned char)c);
	for (int i = 0; i < 10; ++i)
	{
		if (lower == stateName((unsigned short)(1u << i)))
		{
			bit = (unsigned short)(1u << i);
			return true;
		}
	}
	return false;
}

void WindowBase::setStateBits(unsigned short bits, bool on)
{
	const unsigned short mask = on ? (unsigned short)(m_stateMask | bits) : (unsigned short)(m_stateMask & ~bits);
	if (mask == m_stateMask) return;
	m_stateMask = mask;
	if (m_style) m_system.styles().stateChanged(*this);
}

void WindowBase::setForcedStates(unsigned short bits)
{
	if (bits == m_forcedStates)
		return;
	m_forcedStates = bits;
	if (m_style)
		m_system.styles().stateChanged(*this);
}

void WindowBase::addClass(const std::string& name)
{
	// a name with spaces adds each word: StyleEngine::setClasses splits it
	if (name.empty() || hasClass(name)) return;
	std::vector<std::string> list = StyleEngine::classes(*this);
	list.push_back(name);
	m_system.styles().setClasses(*this, list);
}

void WindowBase::removeClass(const std::string& name)
{
	// space separated, as addClass takes them
	std::vector<std::string> list = StyleEngine::classes(*this);
	const std::size_t before = list.size();
	std::istringstream words(name);
	std::string word;
	while (words >> word)
		list.erase(std::remove(list.begin(), list.end(), word), list.end());
	if (list.size() != before)
		m_system.styles().setClasses(*this, list);
}

bool WindowBase::hasClass(const std::string& name) const
{
	return StyleEngine::hasClass(*this, name);
}

std::string WindowBase::getClasses() const
{
	return StyleEngine::getClasses(*this);
}

void WindowBase::setClasses(const std::string& spaceSeparated)
{
	std::vector<std::string> list;
	std::istringstream in(spaceSeparated);
	std::string word;
	while (in >> word)
		list.push_back(word);
	m_system.styles().setClasses(*this, list);
}

void WindowBase::setName(const std::string& name)
{
	if (name == getName()) return;
	TreeNode<WindowBase>::setName(name);
	m_system.styles().windowReady(*this);
}

void WindowBase::setInputFocus(bool query)
{
	const bool focus = query ? m_system.queryInputFocus(this) : true;
	if (focus != m_focus)
		invalidate();
	m_focus = focus;
	setStateBits(State::Focused, focus);
}

bool WindowBase::hitTest(const point& pt)
{
	if(!m_visible || m_ignoreInputEvents)
		return false;

	// One test for the whole system: while no window has TransformInput this
	// is the arithmetic it always was, a loop with no call in it. Every
	// pointer move runs it for each window on the way to the one under it.
	if (m_system.hasInputTransforms())
		return hitTestMapped(pt);
	point local(pt);
	for (const WindowBase* p = m_parent; p; p = p->m_parent)
		local -= p->m_area.getPosition();
	return m_area.isPointInRect(local);
}

GUI_NOINLINE bool WindowBase::hitTestMapped(const point& pt) const
{
	// nothing of a window scaled to nothing
	if (m_renderProps && m_renderProps->transformInput && !(m_renderProps->scale.x > 0.f && m_renderProps->scale.y > 0.f))
		return false;
	return m_area.isPointInRect(mappedToWndCoord(pt));
}

namespace
{
	bool finite(const point& p) { return std::isfinite(p.x) && std::isfinite(p.y); }
}

WindowBase::RenderProps& WindowBase::renderProps()
{
	if (!m_renderProps)
		m_renderProps.reset(new RenderProps);
	return *m_renderProps;
}

void WindowBase::renderPropsChanged()
{
	if (m_renderProps && m_renderProps->isDefault())
		m_renderProps.reset();
	invalidate();
}

void WindowBase::setModulate(Color c)
{
	if (!std::isfinite(c.getRed()) || !std::isfinite(c.getGreen()) || !std::isfinite(c.getBlue()) || !std::isfinite(c.getAlpha()))
		return;
	const Color now = getModulate();
	if (now.getRed() == c.getRed() && now.getGreen() == c.getGreen() && now.getBlue() == c.getBlue() && now.getAlpha() == c.getAlpha())
		return;
	renderProps().modulate = c;
	renderPropsChanged();
}

void WindowBase::setOpacity(float alpha)
{
	if (std::isnan(alpha))
		return;
	Color c = getModulate();
	c.setAlpha(alpha < 0.f ? 0.f : alpha > 1.f ? 1.f : alpha);
	setModulate(c);
}

void WindowBase::setTranslate(point t)
{
	if (!finite(t) || t == getTranslate())
		return;
	renderProps().translate = t;
	renderPropsChanged();
}

void WindowBase::setScale(point s)
{
	if (!finite(s))
		return;
	if (s.x < 0.f) s.x = 0.f;
	if (s.y < 0.f) s.y = 0.f;
	if (s == getScale())
		return;
	renderProps().scale = s;
	renderPropsChanged();
}

void WindowBase::setPivot(point share)
{
	if (!finite(share) || share == getPivot())
		return;
	renderProps().pivot = share;
	renderPropsChanged();
}

void WindowBase::setTransformInput(bool on)
{
	if (on == getTransformInput())
		return;
	renderProps().transformInput = on;
	m_system.countInputTransform(on);
	renderPropsChanged();
}

bool WindowBase::drawnToLayout(point& p) const
{
	const RenderProps& own = *m_renderProps;
	if (!(own.scale.x > 0.f) || !(own.scale.y > 0.f))
		return false;
	const point pivot(m_area.m_left + own.pivot.x * m_area.getWidth(), m_area.m_top + own.pivot.y * m_area.getHeight());
	p.x = (p.x - own.translate.x - pivot.x) / own.scale.x + pivot.x;
	p.y = (p.y - own.translate.y - pivot.y) / own.scale.y + pivot.y;
	return true;
}

void WindowBase::layoutToDrawn(point& p) const
{
	const RenderProps& own = *m_renderProps;
	const point pivot(m_area.m_left + own.pivot.x * m_area.getWidth(), m_area.m_top + own.pivot.y * m_area.getHeight());
	p.x = (p.x - pivot.x) * own.scale.x + pivot.x + own.translate.x;
	p.y = (p.y - pivot.y) * own.scale.y + pivot.y + own.translate.y;
}

WindowBase* WindowBase::findChildWindow(const std::string& name)
{
	window_ptr p = find(name);
	return p.get();
}

std::string WindowBase::getPath() const
{
	const WindowBase* top = &m_system.getRootWindow();
	std::string path = getName();
	if (this == top)
		return path;
	for (const WindowBase* a = getParent(); a && a != top; a = a->getParent())
		path = a->getName() + "." + path;
	return path;
}

void WindowBase::addChildWindow(WindowBase* wnd)
{
	// 'wnd' must already be owned by a shared_ptr (every window made by the
	// factory is). Reuse that ownership: wrapping the raw pointer in a new
	// shared_ptr would create a second owner and delete the window twice.
	if(wnd) add(wnd->ptr());
}

namespace
{
	// Keep the environment and the exact outer userdata on the Luau stack
	// while the handler runs. Each nested call saves its own pair.
	class EventArgsScope
	{
	public:
		EventArgsScope(lua_State* state, EventArgs& args)
			: m_state(state)
			, m_top(lua_gettop(state))
		{
			pushScriptEnvironment(state);
			if (lua_rawgetfield(state, -1, "eventArgs") == LUA_TNIL)
			{
				// After the first top-level event, scripts expect zero.
				lua_pop(state, 1);
				lua_pushinteger(state, 0);
			}
			if (!script::pushEvent(state, &args))
				lua_pushnil(state);
			lua_rawsetfield(state, -3, "eventArgs");
		}

		~EventArgsScope()
		{
			lua_settop(m_state, m_top + 2);
			lua_rawsetfield(m_state, -2, "eventArgs");
			lua_pop(m_state, 1);
		}

		EventArgsScope(const EventArgsScope&) = delete;
		EventArgsScope& operator=(const EventArgsScope&) = delete;

	private:
		lua_State* m_state;
		int m_top;
	};
}

void WindowBase::callHandler(EventArgs* arg)
{
	if(!arg) return;

	HandlerMap::iterator it = m_handlers.find(arg->name);
	if (it == m_handlers.end()) return;

	std::string& handler = it->second;
	if (handler.empty()) return;

	EventArgsScope scope(m_system.getScriptSystem().getLuaState(), *arg);
	executeScript(arg->name, handler);
}

bool WindowBase::pushSelf(lua_State* state)
{
	return script::pushWindow(state, this);
}

void WindowBase::executeScript(const std::string& env, const std::string& script)
{
	if (m_system.getScriptSystem().ExecuteString(script, this, env)) return;

	std::string err = m_system.getScriptSystem().GetLastError();
	m_system.logEvent(log::error, std::string("Unable to execute Lua handler '")+ env + std::string("' in object ") + getName());
	m_system.logEvent(log::error, err);
}

bool WindowBase::onMouseEnter(void)
{
	MouseEventArgs m;
	m.name = "On_MouseEnter";
	callHandler(&m);
	return m.handled;
}
bool WindowBase::onMouseLeave(void)
{
	MouseEventArgs m;
	m.name = "On_MouseLeave";
	callHandler(&m);
	return m.handled;
}
bool WindowBase::onMouseMove(void)
{
	MouseEventArgs m;
	m.name = "On_MouseMove";
	point pt = m_system.getCursor().getPosition();
	m.mouseX = pt.x;
	m.mouseY = pt.y;
	callHandler(&m);
	return m.handled;
}
bool WindowBase::onMouseWheel(int delta)
{
	MouseEventArgs m;
	m.name = "On_MouseWheel";
	m.wheelDelta = delta;
	callHandler(&m);
	return m.handled;
}
bool WindowBase::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
{
	MouseEventArgs m;
	m.name = "On_MouseButton";
	m.mbutton = btn;
	m.mstate = state;
	callHandler(&m);
	return m.handled;
}
bool WindowBase::onMouseDouble(EventArgs::MouseButtons btn)
{
	MouseEventArgs m;
	m.name = "On_MouseDouble";
	m.mbutton = btn;
	callHandler(&m);
	return m.handled;
}
bool WindowBase::onChar(const wchar_t* text)
{
	KeyEventArgs k;
	k.name = "On_Char";
	k.ch = text;
	callHandler(&k);
	return k.handled;
}
bool WindowBase::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
{
	KeyEventArgs k;
	k.name = "On_KeyboardButton";
	k.button = key;
	k.state = state;
	callHandler(&k);
	return k.handled;
}
bool WindowBase::arrowKeyAsStep(EventArgs::Keys key, EventArgs::ButtonState state, bool& used)
{
	if (!m_system.getArrowKeyNavigation() || key < EventArgs::K_LEFT || key > EventArgs::K_DOWN)
		return false;
	// the step is taken as the key goes down, as a pad's is
	used = state == EventArgs::Down && onNavigate(key);
	return true;
}
bool WindowBase::onCaptureGained(void)
{
	EventArgs a;
	a.name = "On_CaptureGained";
	callHandler(&a);
	return a.handled;
}
bool WindowBase::onCaptureLost(void)
{
	EventArgs a;
	a.name = "On_CaptureLost";
	callHandler(&a);
	return a.handled;
}

bool WindowBase::onSuspendLayout(void)
{
	EventArgs a;
	a.name = "On_SuspendLayout";
	callHandler(&a);
	return a.handled;
}
bool WindowBase::onResumeLayout(void)
{
	EventArgs a;
	a.name = "On_ResumeLayout";
	callHandler(&a);
	return a.handled;
}

bool WindowBase::onFocusGained(void)
{
	EventArgs a;
	a.name = "On_FocusGained";
	callHandler(&a);
	return a.handled;
}
bool WindowBase::onFocusLost(WindowBase* /*newFocus*/)
{
	EventArgs a;
	a.name = "On_FocusLost";
	callHandler(&a);
	return a.handled;
}

bool WindowBase::onLoad(void)
{
	onMoved();
	if(m_alwaysOnTop)
		moveToFront();

	HandlerMap::iterator it = m_handlers.find("On_Draw");
	if(it != m_handlers.end())
	{
		m_drawhandler = it->second;
		if(!m_drawhandler.empty())
		{
			m_customDraw = true;
		}
	}

	EventArgs a;
	a.name = "On_Load";
	callHandler(&a);
	return a.handled;
}

bool WindowBase::onSized(bool update)
{
	checkLayoutSize();

	if(update)
	{
		align();
		if(m_alignment)
			onMoved();
	}

	child_iter i = m_children.begin();
	child_iter end = m_children.end();
	while(i != end)
	{
		(*i)->onSized();
		++i;
	}
	EventArgs a;
	a.name = "On_Sized";
	callHandler(&a);

	return true;
}

void WindowBase::align()
{
	if(!m_parent)
		return;
	// the parent's layout places this window
	if(isLaidOutByParent())
		return;
	if(!m_alignment)
		return;

	point pos = m_area.getPosition();
	Size sz = m_area.getSize();
	Size parent_size(m_parent->getSize());

	if(m_alignment & HCenter)
	{
		float original_width = m_alignmentRect.m_left + m_alignmentRect.m_right;
		float x = 0.f;
		if(original_width > 0.f)
		{
			float width = parent_size.width - sz.width;
			x = width * m_alignmentRect.m_left / original_width;
		}
		m_area.setPosition(point(x, pos.y));
	}
	else
	{
		if(m_alignment & Left)
		{
			m_area.setPosition(point(m_alignmentRect.m_left, pos.y));
		}
		else if(m_alignment & Right)
		{
			m_area.setPosition(point(parent_size.width - sz.width - m_alignmentRect.m_right, pos.y));
		}
	}

	pos = m_area.getPosition();

	if(m_alignment & VCenter)
	{
		float original_height = m_alignmentRect.m_top + m_alignmentRect.m_bottom;
		float y = 0.f;
		if(original_height > 0.f)
		{
			float height = parent_size.height - sz.height;
			y = height * m_alignmentRect.m_top / original_height;
		}
		m_area.setPosition(point(pos.x, y));
	}
	else
	{
		if(m_alignment & Top)
		{
			m_area.setPosition(point(pos.x, m_alignmentRect.m_top));
		}
		else if(m_alignment & Bottom)
		{
			m_area.setPosition(point(pos.x, parent_size.height - sz.height - m_alignmentRect.m_bottom));
		}
	}
}

void WindowBase::stick()
{
	if(!m_parent)
		return;
	if(!m_stick)
		return;

	Size sz = m_area.getSize();
	Size parent_size(m_parent->getSize());

	if(m_stick & HCenter)
	{
		m_area.setPosition(point((parent_size.width - sz.width) / 2, m_area.m_top));
	}
	else
	{
		if(m_stick & Left)
		{
			m_area.setPosition(point(m_stickRect.m_left, m_area.m_top));
		}
		else if(m_stick & Right)
		{
			m_area.setPosition(point(parent_size.width - sz.width - m_stickRect.m_right, m_area.m_top));
		}
	}

	if(m_stick & VCenter)
	{
		m_area.setPosition(point(m_area.m_left, (parent_size.height - sz.height) / 2));
	}
	else
	{
		if(m_stick & Top)
		{
			m_area.setPosition(point(m_area.m_left, m_stickRect.m_top));
		}
		else if(m_stick & Bottom)
		{
			m_area.setPosition(point(m_area.m_left, parent_size.height - sz.height - m_stickRect.m_bottom));
		}
	}
}

bool WindowBase::onMoved(void)
{
	if(m_parent)
	{
		stick();
		const Rect& pr = m_parent->getArea();
		Rect area(m_area);
		area.offset(pr.getPosition());

		m_alignmentRect.m_left = area.m_left - pr.m_left;
		m_alignmentRect.m_top = area.m_top - pr.m_top;
		m_alignmentRect.m_right = pr.m_right - area.m_right;
		m_alignmentRect.m_bottom = pr.m_bottom - area.m_bottom;
	}
	invalidate();
	EventArgs a;
	a.name = "On_Moved";
	callHandler(&a);
	return true;
}

bool WindowBase::onTick(float delta)
{
	if (m_animationTick)
	{
		const bool was = m_transition.isRunning() || m_enabledFade.isRunning();
		const bool look = m_transition.advance(delta);
		const bool fade = m_enabledFade.advance(delta);
		if (!look && !fade)
			stopAnimationTick();
		if (was)
			invalidate();
	}
	// a window ticked only for its own animations has no On_Tick to send
	if (!m_scriptTick)
		return false;
	TickEventArgs a;
	a.name = "On_Tick";
	a.delta = delta;
	callHandler(&a);
	return a.handled;
}

bool WindowBase::onTooltipShow()
{
	EventArgs a;
	a.name = "On_TooltipShow";
	callHandler(&a);
	return a.handled;
}

bool WindowBase::onTooltipHide()
{
	EventArgs a;
	a.name = "On_TooltipHide";
	callHandler(&a);
	return a.handled;
}

void WindowBase::startTick(void)
{
	m_scriptTick = true;
	m_unsubscribePending = false;
	m_system.subscribeTick(this);
}

void WindowBase::stopTick(void)
{
	m_scriptTick = false;
	if (m_animationTick)
		return;
	m_unsubscribePending = true;
	m_system.setTickClear();
}

void WindowBase::startAnimationTick(void)
{
	m_animationTick = true;
	m_unsubscribePending = false;
	m_system.subscribeTick(this);
}

void WindowBase::stopAnimationTick(void)
{
	m_animationTick = false;
	if (m_scriptTick)
		return;
	m_unsubscribePending = true;
	m_system.setTickClear();
}

void WindowBase::syncVisualState()
{
	const int state = visualState();
	if (!m_visualKnown)
	{
		// the scheme's timing, unless the window has its own
		const WindowManager& wm = m_system.getWindowManager();
		if (!m_customDuration)
			m_transition.setDuration(wm.getTransitionDuration());
		if (!m_customEasing)
			m_transition.setEasing(wm.getTransitionEasing());
		// the first look a window shows is not a change
		m_visualKnown = true;
		m_transition.finish();
		m_transition.change(state, state);
		return;
	}
	if (state == m_transition.to())
		return;
	if (m_transition.change(m_transition.to(), state))
		startAnimationTick();
	invalidate();
}

void WindowBase::setTransition(float seconds)
{
	m_customDuration = true;
	m_transition.setDuration(seconds);
	invalidate();
}

float WindowBase::getTransition() const
{
	return m_customDuration || m_visualKnown ? m_transition.getDuration() : m_system.getWindowManager().getTransitionDuration();
}

bool WindowBase::setTransitionEasing(const std::string& easing)
{
	Easing e;
	if (!Easing::parse(easing, e))
		return false;
	m_customEasing = true;
	m_transition.setEasing(e);
	return true;
}

const Easing& WindowBase::getTransitionEasing() const
{
	return m_customEasing || m_visualKnown ? m_transition.getEasing() : m_system.getWindowManager().getTransitionEasing();
}

void WindowBase::initTransition(xml::node& imagery)
{
	xml::attribute duration = imagery["transition"];
	if (!duration.empty())
	{
		float seconds = 0.f;
		if (StateTransition::parseDuration(duration.value(), seconds))
			setTransition(seconds);
		else
			m_system.logEvent(log::warning, std::string("The window ") + getName() + " has a transition time it cannot read: \""
				+ duration.value() + "\". It keeps the scheme's.");
	}
	xml::attribute easing = imagery["easing"];
	if (!easing.empty() && !setTransitionEasing(easing.value()))
		m_system.logEvent(log::warning, std::string("The window ") + getName() + " has an easing it cannot read: \""
			+ easing.value() + "\". It keeps the scheme's.");
}

void WindowBase::init(xml::node& node)
{
	xml::node setting = node("Visible");
	const bool visibility = !setting.empty();
	if(visibility)
	{
		m_visible = StringToBool(setting.first_child().value());
	}

	setting = node("Enabled");
	if(!setting.empty())
	{
		m_enabled = StringToBool(setting.first_child().value());
		syncDisabledBits(m_parent && !m_parent->isEnabled());
	}

	setting = node("Align");
	if(!setting.empty())
	{
		m_alignment = StringToAlignment(setting.first_child().value());
	}
	setting = node("Stick");
	if(!setting.empty())
	{
		m_stick = StringToAlignment(setting.first_child().value());
	}
	setting = node("StickRect");
	if(!setting.empty())
	{
		m_stickRect = StringToRect(setting.first_child().value());
	}
	setting = node("Area");
	if(!setting.empty())
	{
		m_area = StringToArea(setting.first_child().value());
	}
	setting = node("Backcolor");
	if(!setting.empty())
	{
		m_backColor = StringToColor(setting.first_child().value());
	}
	setting = node("Forecolor");
	if(!setting.empty())
	{
		m_foreColor = StringToColor(setting.first_child().value());
	}
	// <TextOutline width="1">r g b a</TextOutline>
	setting = node("TextOutline");
	if(!setting.empty())
	{
		m_textEffects.outlineColor = StringToColor(setting.first_child().value());
		if (xml::attribute width = setting["width"])
			m_textEffects.outlineWidth = width.as_float();
	}
	// <TextGlow size="4">r g b a</TextGlow>
	setting = node("TextGlow");
	if(!setting.empty())
	{
		m_textEffects.glowColor = StringToColor(setting.first_child().value());
		if (xml::attribute size = setting["size"])
			m_textEffects.glowSize = size.as_float();
	}
	// <TextShadow offset="2 2" softness="1.5">r g b a</TextShadow>
	setting = node("TextShadow");
	if(!setting.empty())
	{
		m_textEffects.shadowColor = StringToColor(setting.first_child().value());
		if (xml::attribute offset = setting["offset"])
		{
			float x = 0.f, y = 0.f;
			if (sscanf(offset.value(), "%f %f", &x, &y) == 2)
				m_textEffects.shadowOffset = point(x, y);
		}
		if (xml::attribute softness = setting["softness"])
			m_textEffects.shadowSoftness = softness.as_float();
	}
	setting = node("TabStop");
	if(!setting.empty())
	{
		m_tabstop = StringToBool(setting.first_child().value());
	}
	setting = node("Draggable");
	if(!setting.empty())
	{
		m_draggable = StringToBool(setting.first_child().value());
	}
	setting = node("AcceptDrop");
	if(!setting.empty())
	{
		m_acceptDrop = StringToBool(setting.first_child().value());
	}
	setting = node("TabIndex");
	if(!setting.empty())
	{
		m_tabIndex = atoi(setting.first_child().value());
	}
	static const char* const links[] = { "FocusLeft", "FocusRight", "FocusUp", "FocusDown" };
	for (int i = 0; i < 4; ++i)
	{
		setting = node(links[i]);
		if (!setting.empty())
			setFocusLink(i, setting.first_child().value());
	}
	setting = node("AlwaysOnTop");
	if(!setting.empty())
	{
		m_alwaysOnTop = StringToBool(setting.first_child().value());
	}
	setting = node("Tooltip");
	if(!setting.empty())
	{
		m_tooltip = StringToBool(setting.first_child().value());
	}
	setting = node("Size");
	if(!setting.empty())
	{
		setSize(StringToSize(setting.first_child().value()));
	}
	setting = node("Pos");
	if(!setting.empty())
	{
		setPosition(StringToPoint(setting.first_child().value()));
	}
	setting = node("IgnoreInputEvents");
	if(!setting.empty())
	{
		setIgnoreInputEvents(StringToBool(setting.first_child().value()));
	}

	setting = node("DisableRise");
	if (!setting.empty())
	{
		setDisableRise(StringToBool(setting.first_child().value()));
	}

	setting = node("CacheDraw");
	if (!setting.empty())
	{
		setCacheDraw(StringToBool(setting.first_child().value()));
	}

	if (initLayout(node) || visibility)
		invalidateLayout();

	onMoved();
}

namespace
{
	/// The layout properties, by their XML names.
	const char* const s_layoutProperties[] = { "Layout", "Padding", "Gap", "ChildAlign", "Width", "Height", "LayoutIgnore" };
}

bool WindowBase::readLayoutProperty(const std::string& property, const std::string& value)
{
	bool ok = true;
	if (property == "Layout")
	{
		LayoutDirection d = m_layout.direction;
		ok = StringToLayoutDirection(value, d);
		if (ok)
		{
			m_layout.direction = d;
			if (d != LayoutNone && !canBeLayoutContainer())
				m_system.logEvent(log::warning, std::string("Window '") + getName() + "': a " + getType()
					+ " places its own children, Layout is ignored");
		}
	}
	else if (property == "Padding")
		ok = StringToPadding(value, m_layout.padding);
	else if (property == "Gap")
	{
		ok = StringToLength(value, m_layout.gap);
	}
	else if (property == "ChildAlign")
	{
		unsigned int flags = StringToAlignment(value);
		ok = flags != 0;
		if (ok)
			m_layout.childAlign = flags;
	}
	else if (property == "Width")
		ok = StringToSizeRule(value, m_layout.width);
	else if (property == "Height")
		ok = StringToSizeRule(value, m_layout.height);
	else if (property == "LayoutIgnore")
		m_layout.ignore = StringToBool(value);
	else
	{
		m_system.logEvent(log::warning, std::string("Window '") + getName() + "': no layout property '" + property + "'");
		return false;
	}

	if (!ok)
		m_system.logEvent(log::warning, std::string("Window '") + getName() + "': can't read " + property
			+ " '" + value + "', the value is kept");
	return ok;
}

bool WindowBase::setLayoutProperty(const std::string& property, const std::string& value)
{
	if (!readLayoutProperty(property, value))
		return false;
	invalidateLayout();
	return true;
}

bool WindowBase::initLayout(xml::node& node)
{
	bool any = false;
	for (const char* property : s_layoutProperties)
	{
		xml::node setting = node(property);
		if (setting.empty())
			continue;
		any = true;
		readLayoutProperty(property, setting.first_child().value());
	}
	return any;
}

void WindowBase::parseEventHandlers(xml::node& node)
{
	if (node.empty()) return;

	xml::node handler = node.first_child();

	if (handler.empty()) {
		m_handlers.clear();
		return;
	}

	while(!handler.empty())
	{
		addScriptEventHandler(handler.name(), handler.first_child().value());
		handler = handler.next_sibling();
	}
}

void WindowBase::addScriptEventHandler(std::string name, std::string handler)
{
	if (name.empty() || handler.empty()) return;
	m_handlers[name] = handler;
}

void WindowBase::callAfterRenderCallback(const Rect& dest, const Rect& clip)
{
	if (!m_afterRenderCallback) return;
	Renderer& r = m_system.getRenderer();
	// the callback draws by itself: it is told where the window is on screen
	if (const RenderTransform* transform = r.getRenderTransform())
	{
		r.addCallback(m_afterRenderCallback, this, transform->map(dest), transform->map(clip).getIntersection(transform->clip));
		return;
	}
	r.addCallback(m_afterRenderCallback, this, dest, clip);
}

Rect WindowBase::textEffectsClip(const Rect& dest) const
{
	// one more unit for the effects' antialiased edge
	const float e = m_textEffects.extent() + 1.f;
	return Rect(dest.m_left - e, dest.m_top - e, dest.m_right + e, dest.m_bottom + e).getIntersection(m_parentClip);
}

void WindowBase::draw(const point& offset, const Rect& clip)
{
	if (!m_visible || m_area.getWidth() < 1.f)
		return;

	if (m_renderProps)
	{
		drawTransformed(offset, clip);
		return;
	}
	drawBody(offset, clip, nullptr);
}

namespace
{
	// r, a rectangle drawn at p * scale + offset, before it was mapped
	Rect unmapped(const Rect& r, const point& scale, const point& offset)
	{
		return Rect((r.m_left - offset.x) / scale.x, (r.m_top - offset.y) / scale.y,
			(r.m_right - offset.x) / scale.x, (r.m_bottom - offset.y) / scale.y);
	}
}

GUI_NOINLINE void WindowBase::drawTransformed(const point& offset, const Rect& clip)
{
	const RenderProps& own = *m_renderProps;
	if (own.drawsPlain())
	{
		drawBody(offset, clip, nullptr);
		return;
	}
	const Rect bleed = (m_parent && m_parent->letsChildrenBleed()) ? m_parent->m_bleedRegion : clip;
	// nothing of a window scaled to nothing
	if (!(own.scale.x > 0.f) || !(own.scale.y > 0.f))
		return;

	Renderer& renderer = m_system.getRenderer();
	const RenderTransform* outer = renderer.getRenderTransform();

	// This window's own: a point p draws at p * scale + move, which leaves
	// the pivot in place before Translate moves it.
	const point pivot(m_area.m_left + offset.x + own.pivot.x * m_area.getWidth(),
		m_area.m_top + offset.y + own.pivot.y * m_area.getHeight());
	const point move(pivot.x * (1.f - own.scale.x) + own.translate.x, pivot.y * (1.f - own.scale.y) + own.translate.y);

	// with the one the windows above set
	RenderTransform composed;
	if (outer)
	{
		composed.scale = vec2(own.scale.x * outer->scale.x, own.scale.y * outer->scale.y);
		composed.offset = outer->map(move);
		composed.modulate = Color(own.modulate.getRed() * outer->modulate.getRed(), own.modulate.getGreen() * outer->modulate.getGreen(),
			own.modulate.getBlue() * outer->modulate.getBlue(), own.modulate.getAlpha() * outer->modulate.getAlpha());
		// on screen, no further than the parent lets this window draw
		composed.clip = outer->map(bleed).getIntersection(outer->clip);
	}
	else
	{
		composed.scale = own.scale;
		composed.offset = move;
		composed.modulate = own.modulate;
		composed.clip = bleed;
	}
	// The cached quads of this window and of the windows in it are kept
	// while they draw under the same transform: a new id draws them again.
	RenderTransform& last = m_renderProps->composed;
	if (last.id == 0 || !last.sameAs(composed))
	{
		composed.id = renderer.nextTransformId();
		last = composed;
	}
	else
		composed.id = last.id;

	// The window draws in its own space, as it does without a transform:
	// it is given the clip and the bleed region as they lie there, so a
	// window moved into its parent draws and one moved out of it does not.
	// A handler that runs inside may set the properties again: the renderer
	// reads the copy made here.
	renderer.setRenderTransform(&composed);
	const Rect innerBleed = unmapped(bleed, own.scale, move);
	drawBody(offset, unmapped(clip, own.scale, move), &innerBleed);
	renderer.setRenderTransform(outer);
}

void WindowBase::drawBody(const point& offset, const Rect& clip, const Rect* bleed)
{
	Rect destrect(m_area);
	destrect.offset(offset);
	Rect cliprect(destrect);
	cliprect = cliprect.getIntersection(clip);
	m_parentClip = clip;
	// given back on the way out: what is drawn after the children of this
	// window, or after the GUI, is not left with the last child's
	const Rect outerBleedClip = m_system.getRenderer().getBleedClip();

	// skin images with a shadow may draw past the window, inside its
	// parent, or further when the parent is only a layout grouping
	m_bleedRegion = bleed ? *bleed : (m_parent && m_parent->letsChildrenBleed()) ? m_parent->m_bleedRegion : clip;
	Renderer& renderer = m_system.getRenderer();
	renderer.setBleedClip(m_bleedRegion);

	// A change of look since the last frame starts its transition. A
	// window that was not drawn then (hidden, or its parent was) shows
	// its look as it is now: a change made off screen is not replayed.
	const size_t drawCount = m_system.getDrawCount();
	if (m_lastDrawn + 1 != drawCount)
		m_visualKnown = false;
	m_lastDrawn = drawCount;
	const bool firstLook = !m_visualKnown;
	syncVisualState();
	// the same for being enabled or not: the window fades between the two
	{
		const int disabled = isEnabled() ? 0 : 1;
		if (firstLook)
		{
			m_enabledFade.setDuration(m_transition.getDuration());
			m_enabledFade.setEasing(m_transition.getEasing());
			m_enabledFade.finish();
			m_enabledFade.change(disabled, disabled);
		}
		else if (disabled != m_enabledFade.to())
		{
			if (m_enabledFade.change(m_enabledFade.to(), disabled))
				startAnimationTick();
			invalidate();
		}
	}
	const float outerAlpha = renderer.getAlphaScale();
	renderer.setAlphaScale(shownOpacity());

	// Nothing of a window shows when its rectangle is clipped away, unless
	// its text effects reach back into the clip from outside it. The
	// children are still visited: they clip to this window, so each of
	// them takes this same way out.
	if (!cliprect.empty() || (textEffects() && !textEffectsClip(destrect).empty()))
	{
		// Decide overlap in paint order, including when replaying a cached frame.
		const bool glassFrame = renderer.m_frameBackdrop && dynamic_cast<FrameWindow*>(this);
		if (glassFrame)
			renderer.beginGlassWindow(cliprect);
		drawSelf(destrect, cliprect);
		if (glassFrame)
			renderer.endGlassWindow();
	}
	else
		m_drawCache.clear();
	m_invalidated = false;
	renderer.setAlphaScale(outerAlpha);

	auto pos = destrect.getPosition();
	for (auto& child : m_children)
	{
		child->draw(pos, cliprect);
	}

	if (m_customDraw && !m_drawhandler.empty())
	{
		EventArgs a;
		a.name = "On_Draw";

		EventArgsScope scope(m_system.getScriptSystem().getLuaState(), a);
		executeScript(a.name, m_drawhandler);
	}

	// tested here: most windows have none, and the call is then not made
	if (m_afterRenderCallback)
		callAfterRenderCallback(destrect, cliprect);

	m_system.getRenderer().setBleedClip(outerBleedClip);
}

// What the window draws, and round it the scheme's focus mark while it has
// the keyboard focus and the keyboard is in use. The mark lies outside the
// window, so it is let past the window's clip the way a skin's shadow is.
void WindowBase::renderWithMark(const Rect& dest, const Rect& clip)
{
	render(dest, clip);

	if (!m_focus || !m_system.isFocusMarkShown() || m_system.getWindowWithFocus() != this || drawsFocusLook())
		return;
	const WindowManager::FocusMark& mark = m_system.getWindowManager().getFocusMark();
	if (!mark.image)
		return;

	Renderer& r = m_system.getRenderer();
	const float out = mark.outset;
	const Rect area = focusMarkArea(dest);
	const Rect box(area.m_left - out, area.m_top - out, area.m_right + out, area.m_bottom + out);
	const Rect markClip = out > 0.f ? r.applyBleed(Rect(out, out, out, out), dest, clip) : clip;
	const Color white(1.f, 1.f, 1.f, 1.f);
	if (mark.spacing <= 0.f)
	{
		r.draw(*mark.image, box, 1.f, markClip, white, ImageOps::Stretch, ImageOps::Stretch);
		return;
	}

	// a dotted line: the image at its own size, along the four sides
	const Size dot = mark.image->size();
	const float right = box.m_right - dot.width;
	const float bottom = box.m_bottom - dot.height;
	for (float x = box.m_left; x <= right; x += mark.spacing)
	{
		r.draw(*mark.image, Rect(point(x, box.m_top), dot), 1.f, markClip, white, ImageOps::Stretch, ImageOps::Stretch);
		r.draw(*mark.image, Rect(point(x, bottom), dot), 1.f, markClip, white, ImageOps::Stretch, ImageOps::Stretch);
	}
	for (float y = box.m_top + mark.spacing; y < bottom; y += mark.spacing)
	{
		r.draw(*mark.image, Rect(point(box.m_left, y), dot), 1.f, markClip, white, ImageOps::Stretch, ImageOps::Stretch);
		r.draw(*mark.image, Rect(point(right, y), dot), 1.f, markClip, white, ImageOps::Stretch, ImageOps::Stretch);
	}
}

void WindowBase::drawSelf(const Rect& destrect, const Rect& cliprect)
{
	Renderer& renderer = m_system.getRenderer();
	const System::DrawCacheMode mode = m_system.getDrawCacheMode();
	if (mode == System::DrawCacheOff || !renderer.isQueueingEnabled())
	{
		m_system.countDrawnWindow(false);
		renderWithMark(destrect, cliprect);
		return;
	}

	// The quads of the last render() are drawn again while nothing they
	// were made from changed: the window's rect on screen and its clip
	// (so moving a window redraws it and every window in it), how far
	// its skins may bleed, the state of its change of look, the textures
	// (Texture::generation), and nothing called invalidate().
	DrawCache::Key key;
	key.dest = destrect;
	key.clip = m_parentClip;
	key.bleed = m_bleedRegion;
	key.from = shownFrom();
	key.to = shownTo();
	key.weight = shownWeight();
	key.opacity = renderer.getAlphaScale();
	key.generation = renderer.drawCacheGeneration();
	if (const RenderTransform* transform = renderer.getRenderTransform())
		key.xform = transform->id;

	// a window with CacheDraw off renders every frame, still into its cache:
	// comparing with the last frame's quads is what tells System::draw
	// whether the frame changed
	const bool hit = m_cacheDraw && m_drawCache.valid && !m_invalidated && key == m_drawCache.key;
	if (hit && mode == System::DrawCacheVerify)
	{
		// renders anyway, into a copy, and reports any difference: a change
		// that should have called invalidate() and did not
		DrawCache& fresh = m_system.drawCacheScratch();
		fresh.quads.assign(m_drawCache.quads.begin(), m_drawCache.quads.begin() + m_drawCache.count);
		fresh.count = m_drawCache.count;
		fresh.bounds = m_drawCache.bounds;
		fresh.valid = true;
		const Renderer::Capture outer = renderer.beginCapture(fresh);
		renderWithMark(destrect, cliprect);
		if (renderer.endCapture(outer))
		{
			m_system.reportDrawCacheMismatch(*this, m_drawCache.count, fresh.count);
			m_drawCache.quads.assign(fresh.quads.begin(), fresh.quads.begin() + fresh.count);
			m_drawCache.count = fresh.count;
			m_drawCache.bounds = fresh.bounds;
		}
		m_system.countDrawnWindow(true);
	}
	else if (hit)
	{
		m_system.countDrawnWindow(true);
	}
	else
	{
		m_system.countDrawnWindow(false);
		const Renderer::Capture outer = renderer.beginCapture(m_drawCache);
		renderWithMark(destrect, cliprect);
		renderer.endCapture(outer);
		m_drawCache.key = key;
	}
	renderer.appendCached(m_drawCache);
}

point WindowBase::transformToWndCoord(const point& global) const
{
	if (m_system.hasInputTransforms())
		return mappedToWndCoord(global);
	point out(global);
	for (const WindowBase* p = m_parent; p; p = p->m_parent)
		out -= p->m_area.getPosition();
	return out;
}

// A window with TransformInput takes the point where it draws: from the
// outermost window in, the point goes back through each one's Translate and
// Scale.
GUI_NOINLINE point WindowBase::mappedToWndCoord(const point& global) const
{
	point out(global);
	if (const WindowBase* parent = m_parent)
	{
		out = parent->mappedToWndCoord(out);
		out -= parent->m_area.getPosition();
	}
	// its own too: a control with the flag gets the pointer in the
	// coordinates of its area
	if (m_renderProps && m_renderProps->transformInput)
		drawnToLayout(out);
	return out;
}

point WindowBase::transformToRootCoord(const point& local)
{
	WindowBase* parent = m_parent;
	point out(local);
	// a window with TransformInput is on screen where it draws
	if (m_renderProps && m_renderProps->transformInput)
		layoutToDrawn(out);
	if(parent)
	{
		out += parent->getArea().getPosition();
		out = parent->transformToRootCoord(out);
	}
	return out;
}

void WindowBase::subscribeNamedEvent(std::string name, WindowBase* source, luabridge::LuaRef script_callback)
{
	//if (!script_callback) return;
	//luabind::call_function<void>(std::ref(script_callback));
	//	return; //nothing to do!
	// http://stackoverflow.com/questions/11529883/callback-to-lua-member-function/11529955#11529955
	if (name.empty()) return;

	// subscribing a name again replaces its handler
	NamedEventEntry entry = std::make_pair(name, source);
	m_scriptevents.insert_or_assign(entry, script_callback);

	// support for a script events
	subscribe<events::NamedEvent, WindowBase> (&WindowBase::onNamedEvent, source);
}

void WindowBase::unsubscribeNamedEvent(std::string name, WindowBase* source)
{
	if (name.empty()) return;

	NamedEventEntry entry = std::make_pair(name, source);
	NamedEventsMap::iterator it = m_scriptevents.find(entry);
	if (it == m_scriptevents.end()) return;

	m_scriptevents.erase(it);

	// One subscription carries every name from a sender (nullptr: from any
	// sender): it goes with the last of them.
	for (const auto& left : m_scriptevents)
		if (left.first.second == source)
			return;
	unsubscribe<events::NamedEvent>(source);
}

void WindowBase::sendNamedEvent(std::string name)
{
	if (name.empty()) return;
	send(events::NamedEvent(name, this));
}

void WindowBase::onNamedEvent(events::NamedEvent& e)
{
	NamedEventEntry entry = std::make_pair(e.m_name, e.m_sender);
	NamedEventsMap::iterator it = m_scriptevents.find(entry);
	if (it == m_scriptevents.end()) {
		entry = std::make_pair(e.m_name, nullptr);
		it = m_scriptevents.find(entry);
		if (it == m_scriptevents.end()) return;
	}

	luabridge::LuaRef script_callback = it->second;
	if (!script_callback.isCallable()) return;

	EventArgs arg("On_ScriptEvent");

	EventArgsScope scope(m_system.getScriptSystem().getLuaState(), arg);
	auto result = script_callback(std::string(arg.name));
	if (!result)
		m_system.logEvent(log::error, std::string("Script event handler failed: ") + result.message());
}

std::string WindowBase::getEventScript(const std::string& ev)
{
	HandlerMap::iterator it = m_handlers.find(ev);
	if (it == m_handlers.end()) return std::string();

	const std::string& handler = it->second;
	return handler;
}

bool WindowBase::onGameEvent(const std::string& ev)
{
	HandlerMap::iterator it = m_handlers.find(ev);
	if (it == m_handlers.end()) return false;

	std::string& handler = it->second;
	if (handler.empty()) return false;

	EventArgs arg;
	arg.name = ev.c_str();

	lua_State* L = m_system.getScriptSystem().getLuaState();

	setScriptGlobal(L, &arg, "gameEventArgs");
	executeScript(ev, handler);
	setScriptGlobal(L, 0, "gameEventArgs");
	return arg.handled;
}

bool WindowBase::isChildrenOf(const WindowBase* wnd)
{
	if (!wnd || !m_parent) return false;
	if (m_parent == wnd) return true;
	return m_parent->isChildrenOf(wnd);
}

}
