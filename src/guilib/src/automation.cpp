#include "stdafx.h"
#include "automation.h"

#include "properties.h"
#include "selector.h"
#include "system.h"
#include "window.h"

#include <cmath>
#include <limits>

namespace gui
{

Automation::Automation(System& sys)
	: m_system(sys)
{
	if (m_system.automation())
	{
		m_system.logEvent(log::error, "Automation: this system already has one attached; "
			"the new one stays detached, hears nothing and gives out no ids");
		return;
	}
	m_system.attachAutomation(this);
}

Automation::~Automation()
{
	if (attached())
		m_system.attachAutomation(nullptr);
}

bool Automation::attached() const
{
	return m_system.automation() == this;
}

void Automation::detached()
{
	m_ids.clear();
	m_windows.clear();
	// the system's clock is the host's again: so is its double-click timer
	if (m_timeMode == TimeMode::Lockstep)
	{
		m_timeMode = TimeMode::Real;
		m_system.setDoubleClickTime(m_savedDoubleClickTime);
	}
}

int Automation::nodeId(WindowBase& wnd)
{
	if (!attached())
		return 0;

	auto found = m_ids.find(&wnd);
	if (found != m_ids.end())
		return found->second;

	const int id = m_nextId++;
	m_ids.emplace(&wnd, id);
	m_windows.emplace(id, &wnd);
	return id;
}

WindowBase* Automation::window(int id) const
{
	if (!attached())
		return nullptr;

	auto found = m_windows.find(id);
	return found == m_windows.end() ? nullptr : found->second;
}

std::vector<WindowBase*> Automation::query(const std::string& selector, WindowBase* root, bool all, std::string& error)
{
	Selector parsed;
	if (!parseSelector(selector, parsed, error))
		return std::vector<WindowBase*>();
	return matchSelector(m_system, parsed, root ? *root : m_system.getRootWindow(), all);
}

std::string Automation::pathOf(const WindowBase& wnd) const
{
	const WindowBase* top = &m_system.getRootWindow();
	std::string path = wnd.getName();
	if (&wnd == top)
		return path;
	for (const WindowBase* a = wnd.getParent(); a && a != top; a = a->getParent())
		path = a->getName() + "." + path;
	return path;
}

Rect Automation::screenBox(const WindowBase& wnd) const
{
	// transformToRootCoord only reads, though it is not declared const
	const Rect& area = wnd.getArea();
	return Rect(const_cast<WindowBase&>(wnd).transformToRootCoord(area.getPosition()), area.getSize());
}

void Automation::setTimeMode(TimeMode mode, float seconds)
{
	if (!attached())
		return;
	if (mode == TimeMode::Lockstep && seconds > 0.f && std::isfinite(seconds))
		m_timeStep = seconds;
	if (mode == m_timeMode)
		return;
	m_timeMode = mode;
	if (mode == TimeMode::Lockstep)
	{
		m_savedDoubleClickTime = m_system.getDoubleClickTime();
		m_system.setDoubleClickTime(0.f);
	}
	else
		m_system.setDoubleClickTime(m_savedDoubleClickTime);
}

void Automation::step(unsigned frames)
{
	// only the attached automation's steps are run (tickDelta)
	if (!attached())
		return;
	const unsigned room = std::numeric_limits<unsigned>::max() - m_steps;
	m_steps += frames < room ? frames : room;
}

unsigned Automation::pendingSteps() const
{
	if (m_steps == 0 && m_timeMode == TimeMode::Lockstep && !m_waits.empty())
		return 1;
	return m_steps;
}

float Automation::tickDelta(float hostDelta)
{
	const bool stepping = pendingSteps() > 0;
	if (m_steps > 0)
		--m_steps;
	if (m_timeMode == TimeMode::Real)
		return hostDelta;
	return stepping ? m_timeStep : 0.f;
}

ActionResult Automation::acted(const ActionResult& result)
{
	if (result.ok && m_timeMode == TimeMode::Lockstep)
		step(1);
	return result;
}

int Automation::wait(const WaitCondition& cond, unsigned timeoutFrames, WaitDone done)
{
	Wait w;
	std::string why;
	// only the attached automation's waits are checked (afterTick)
	if (!attached())
		why = "this automation is not attached to its system";
	else if (cond.kind == WaitCondition::LuaTruthy)
		why = "Lua waits need ScriptSystem::Evaluate";
	else if (cond.kind != WaitCondition::Idle && !parseSelector(cond.selector, w.selector, why))
		why = cond.selector + ": " + why;
	if (!why.empty())
	{
		if (done)
			done(false, why);
		return 0;
	}

	// a window matched now and destroyed before the first check no longer
	// exists; it was not "never found"
	if (cond.kind != WaitCondition::Idle)
		w.matched = !matchSelector(m_system, w.selector, m_system.getRootWindow(), false).empty();
	w.cond = cond;
	w.drawCount = m_system.getDrawCount();
	w.timeoutFrames = timeoutFrames;
	w.done = std::move(done);
	const int id = m_nextWaitId++;
	m_waits.emplace(id, std::move(w));
	return id;
}

void Automation::cancelWait(int id)
{
	m_waits.erase(id);
}

void Automation::afterTick()
{
	// A done may start waits, cancel them or step. The ids are taken first
	// and each is looked up again: a wait started meanwhile is checked from
	// the next tick, and one cancelled meanwhile is not checked at all.
	std::vector<int> ids;
	ids.reserve(m_waits.size());
	for (const auto& pending : m_waits)
		ids.push_back(pending.first);

	for (int id : ids)
	{
		auto found = m_waits.find(id);
		if (found == m_waits.end())
			continue;
		Wait& w = found->second;
		std::string detail;
		const bool ok = holds(w, detail);
		++w.frames;
		if (!ok && w.frames < w.timeoutFrames)
			continue;
		WaitDone done = std::move(w.done);
		m_waits.erase(found);
		if (done)
			done(ok, detail);
	}
}

bool Automation::holds(Wait& w, std::string& detail)
{
	const WaitCondition& cond = w.cond;
	if (cond.kind == WaitCondition::Idle)
	{
		// Some looks start to change in the first frame drawn after the
		// change: a window's fade to disabled, an edit box's focus. A host
		// that had drawn nothing when the wait began may never draw, and
		// is not waited for.
		if (w.drawCount != 0 && m_system.getDrawCount() == w.drawCount)
		{
			detail = "no frame drawn since the wait began";
			return false;
		}
		detail = busy();
		if (!detail.empty())
			return false;
		detail = "idle";
		return true;
	}

	const std::vector<WindowBase*> found = matchSelector(m_system, w.selector, m_system.getRootWindow(), false);
	if (found.empty())
	{
		detail = cond.selector + (w.matched ? ": no longer exists" : ": matches nothing");
		return cond.kind == WaitCondition::Detached || cond.kind == WaitCondition::Hidden;
	}
	w.matched = true;

	WindowBase& wnd = *found.front();
	const bool shown = isShown(wnd);
	const bool enabled = wnd.isEnabled();
	const bool focused = m_system.getWindowWithFocus() == &wnd;
	detail = pathOf(wnd) + (shown ? ": visible" : ": hidden") + (enabled ? ", enabled" : ", disabled");
	if (focused)
		detail += ", focused";

	switch (cond.kind)
	{
	case WaitCondition::Attached: return true;
	case WaitCondition::Visible: return shown;
	case WaitCondition::Hidden: return !shown;
	case WaitCondition::Enabled: return enabled;
	case WaitCondition::Disabled: return !enabled;
	case WaitCondition::Focused: return focused;
	case WaitCondition::PropertyEquals:
	{
		const props::object_ref obj = windowProperties(wnd);
		const props::property& p = obj.type().get(cond.property);
		if (!p)
		{
			detail += ", no property " + cond.property;
			return false;
		}
		const std::string text = propertyText(p, obj);
		detail += ", " + cond.property + " = \"" + text + "\"";
		return text == cond.value;
	}
	case WaitCondition::Detached:
	case WaitCondition::LuaTruthy:
	case WaitCondition::Idle:
		break;
	}
	return false;
}

namespace
{
	// The first window in document order whose change of look is showing:
	// a state transition, or the fade between enabled and disabled.
	const WindowBase* changingLook(const WindowBase& wnd)
	{
		if (wnd.isTransitioning() || wnd.isEnabledFading())
			return &wnd;
		for (const window_ptr& child : wnd.getChildren())
		{
			if (const WindowBase* found = changingLook(*child))
				return found;
		}
		return nullptr;
	}
}

std::string Automation::busy() const
{
	if (const WindowBase* wnd = changingLook(m_system.getRootWindow()))
		return pathOf(*wnd) + (wnd->isTransitioning() ? " is transitioning" : " is fading between enabled and disabled");
	if (m_system.isTouchScrolling())
		return "a touch scroll is coasting";
	if (m_system.pendingLayoutCount() > 0)
		return "a layout waits to be solved";
	// A running animator track (PR 51) will count here too.
	return std::string();
}

bool Automation::isIdle() const
{
	return busy().empty();
}

void Automation::addTreeListener(TreeObserver* listener)
{
	if (!listener || std::find(m_listeners.begin(), m_listeners.end(), listener) != m_listeners.end())
		return;
	m_listeners.push_back(listener);
}

void Automation::removeTreeListener(TreeObserver* listener)
{
	auto found = std::find(m_listeners.begin(), m_listeners.end(), listener);
	if (found == m_listeners.end())
		return;
	if (m_notifying)
		*found = nullptr;
	else
		m_listeners.erase(found);
}

template <class Call>
void Automation::notify(Call call)
{
	// by index: a listener added meanwhile is appended and hears this too
	++m_notifying;
	for (size_t i = 0; i < m_listeners.size(); ++i)
	{
		if (m_listeners[i])
			call(*m_listeners[i]);
	}
	if (--m_notifying == 0)
		m_listeners.erase(std::remove(m_listeners.begin(), m_listeners.end(), nullptr), m_listeners.end());
}

void Automation::childAdded(WindowBase& parent, WindowBase& child, size_t index)
{
	notify([&](TreeObserver& l) { l.childAdded(parent, child, index); });
}

void Automation::childRemoved(WindowBase& parent, WindowBase& child)
{
	notify([&](TreeObserver& l) { l.childRemoved(parent, child); });
}

void Automation::destroyed(WindowBase& wnd)
{
	notify([&](TreeObserver& l) { l.destroyed(wnd); });

	auto found = m_ids.find(&wnd);
	if (found == m_ids.end())
		return;
	m_windows.erase(found->second);
	m_ids.erase(found);
}

}
