#include "stdafx.h"
#include "automation.h"

#include "properties.h"
#include "renderer.h"
#include "selector.h"
#include "system.h"
#include "window.h"

#include <algorithm>
#include <cctype>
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
	// nor would it hear of the highlighted or hovered window's destruction
	endPick();
	m_swallowLeftUp = false;
	m_swallowDbClick = false;
	// the system draws its overlay no more (it noted the one last drawn)
	m_overlayDrawn = Overlay();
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
	// one function, so the console (ScriptSystem::Evaluate) says the same
	return wnd.getPath();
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
	const unsigned added = frames < room ? frames : room;
	m_steps += added;
	m_stepsAsked += added;
}

unsigned Automation::withdrawSteps(unsigned n)
{
	const unsigned taken = n < m_steps ? n : m_steps;
	m_steps -= taken;
	m_stepsAsked -= taken;
	return taken;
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
	{
		--m_steps;
		++m_stepsRun;
	}
	if (m_timeMode == TimeMode::Real)
		return hostDelta;
	return stepping ? m_timeStep : 0.f;
}

ActionResult Automation::acted(const ActionResult& result)
{
	if (result.ok && m_timeMode == TimeMode::Lockstep)
	{
		// a batch's calls share the step its scope runs when it ends
		if (m_batchDepth > 0)
			m_batchActed = true;
		else
			step(1);
	}
	return result;
}

Automation::StepBatch::StepBatch(Automation& a)
	: m_automation(a)
{
	++m_automation.m_batchDepth;
}

Automation::StepBatch::~StepBatch()
{
	if (--m_automation.m_batchDepth > 0 || !m_automation.m_batchActed)
		return;
	m_automation.m_batchActed = false;
	m_automation.step(1);
}

int Automation::wait(const WaitCondition& cond, unsigned timeoutFrames, WaitDone done)
{
	Wait w;
	std::string why;
	const bool selects = cond.kind != WaitCondition::Idle && cond.kind != WaitCondition::LuaTruthy;
	// only the attached automation's waits are checked (afterTick)
	if (!attached())
		why = "this automation is not attached to its system";
	else if (selects && !parseSelector(cond.selector, w.selector, why))
		why = cond.selector + ": " + why;
	if (!why.empty())
	{
		if (done)
			done(false, why);
		return 0;
	}

	// a window matched now and destroyed before the first check no longer
	// exists; it was not "never found"
	if (selects)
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
		std::string detail;
		bool failed = false;
		const bool ok = holds(found->second, detail, failed);
		// A Lua check may have reached host code (a print listener) that
		// cancelled this wait: look it up again.
		found = m_waits.find(id);
		if (found == m_waits.end())
			continue;
		Wait& w = found->second;
		++w.frames;
		if (!ok && !failed && w.frames < w.timeoutFrames)
			continue;
		WaitDone done = std::move(w.done);
		m_waits.erase(found);
		if (done)
			done(ok, detail);
	}
}

namespace
{
	// how long a Lua wait's expression may run at each check
	const double kLuaWaitSeconds = 0.1;

	// The property of that name, in that letter case first, else in any
	// (as the DevTools' getProperty finds it); null when there is none.
	const props::property* propertyNamed(const props::object_ref& obj, const std::string& name)
	{
		const props::property& exact = obj.type().get(name);
		if (exact)
			return &exact;
		const auto sameLetter = [](char a, char b) {
			return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
		};
		const props::property* found = nullptr;
		obj.type().for_each([&found, &name, &sameLetter](const props::property& p) {
			if (!found && p.name.size() == name.size() && std::equal(p.name.begin(), p.name.end(), name.begin(), sameLetter))
				found = &p;
		});
		return found;
	}
}

bool Automation::holds(Wait& w, std::string& detail, bool& failed)
{
	const WaitCondition& cond = w.cond;
	if (cond.kind == WaitCondition::LuaTruthy)
	{
		// The evaluation may reach host code that cancels this wait, and
		// w with it: what is needed after it is copied first.
		const std::string lua = cond.lua;
		const EvalResult r = m_system.getScriptSystem().Evaluate(lua, "wait", kLuaWaitSeconds);
		if (!r.ok)
		{
			detail = lua + ": " + r.error;
			failed = true;
			return false;
		}
		detail = lua + ": " + r.text;
		return r.type != "nil" && !(r.type == "boolean" && r.text == "false");
	}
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
		const props::property* p = propertyNamed(obj, cond.property);
		if (!p)
		{
			detail += ", no property " + cond.property;
			return false;
		}
		const std::string text = propertyText(*p, obj);
		detail += ", " + p->name + " = \"" + text + "\"";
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

int Automation::addLogListener(std::function<void(log::level, const std::string&)> listener)
{
	const int id = m_nextListenerId++;
	m_logListeners.emplace(id, std::move(listener));
	return id;
}

void Automation::removeLogListener(int id)
{
	m_logListeners.erase(id);
}

int Automation::addPrintListener(std::function<void(const std::string&)> listener)
{
	const int id = m_nextListenerId++;
	m_printListeners.emplace(id, std::move(listener));
	return id;
}

void Automation::removePrintListener(int id)
{
	m_printListeners.erase(id);
}

namespace
{
	// Calls each listener with args. The ids are taken first and each is
	// looked up again, and called by a copy: a listener may remove itself
	// or another, and one added meanwhile is told from the next time on.
	template <class Listeners, class... Args>
	void tell(const Listeners& listeners, const Args&... args)
	{
		std::vector<int> ids;
		ids.reserve(listeners.size());
		for (const auto& listener : listeners)
			ids.push_back(listener.first);
		for (int id : ids)
		{
			auto found = listeners.find(id);
			if (found == listeners.end() || !found->second)
				continue;
			const auto call = found->second;
			call(args...);
		}
	}

	// Sets a flag for its own life: cleared even when a listener throws.
	class FlagSet
	{
	public:
		explicit FlagSet(bool& flag) : m_flag(flag) { m_flag = true; }
		~FlagSet() { m_flag = false; }
		FlagSet(const FlagSet&) = delete;
		FlagSet& operator=(const FlagSet&) = delete;

	private:
		bool& m_flag;
	};
}

void Automation::logged(log::level level, const std::string& message)
{
	// what a listener logs while it is told goes to the host's log alone
	if (m_telling)
		return;
	const FlagSet telling(m_telling);
	tell(m_logListeners, level, message);
}

void Automation::printed(const std::string& text)
{
	if (m_telling)
		return;
	const FlagSet telling(m_telling);
	tell(m_printListeners, text);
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

void Automation::childMoved(WindowBase& parent, WindowBase& child, size_t index)
{
	notify([&](TreeObserver& l) { l.childMoved(parent, child, index); });
}

void Automation::destroyed(WindowBase& wnd)
{
	notify([&](TreeObserver& l) { l.destroyed(wnd); });

	if (m_highlight == &wnd)
		clearHighlight();
	if (m_pickHover == &wnd)
		m_pickHover = nullptr;

	auto found = m_ids.find(&wnd);
	if (found == m_ids.end())
		return;
	m_windows.erase(found->second);
	m_ids.erase(found);
}

void Automation::setHighlight(WindowBase* wnd, const Color& fill, const Color& border)
{
	if (!attached())
		return;
	m_highlight = wnd;
	m_highlightFill = fill;
	m_highlightBorder = border;
}

void Automation::clearHighlight()
{
	m_highlight = nullptr;
}

void Automation::setPickMode(bool on, std::function<void(WindowBase*)> hovered, std::function<void(WindowBase*)> picked)
{
	if (!on)
	{
		if (m_picking)
			endPick();
		return;
	}
	if (!attached())
		return;
	m_picking = true;
	m_onHovered = std::move(hovered);
	m_onPicked = std::move(picked);
}

void Automation::endPick()
{
	m_picking = false;
	m_pickHover = nullptr;
	m_onHovered = nullptr;
	m_onPicked = nullptr;
	clearHighlight();
}

namespace
{
	// on the screen: shown, and in the root window's tree
	bool onScreen(const WindowBase& wnd, const WindowBase& root)
	{
		const WindowBase* top = &wnd;
		while (top->getParent())
			top = top->getParent();
		return top == &root && isShown(wnd);
	}
}

Automation::Overlay Automation::overlay() const
{
	Overlay o;
	// a frame being captured shows the GUI alone
	if (!m_highlight || *m_capturesPending > 0 || !onScreen(*m_highlight, m_system.getRootWindow()))
		return o;
	// a window with no width or height has no box to show
	o.box = screenBox(*m_highlight);
	if (o.box.empty())
		return Overlay();
	o.shown = true;
	o.fill = m_highlightFill;
	o.border = m_highlightBorder;
	return o;
}

bool Automation::overlayChanged() const
{
	return !(overlay() == m_overlayDrawn);
}

void Automation::drawOverlay(Renderer& render)
{
	m_overlayDrawn = overlay();
	const Overlay& o = m_overlayDrawn;
	if (!o.shown)
		return;

	render.immediateFill(o.box, o.fill);
	// the outline, one unit wide, inside the box
	const float l = o.box.m_left, t = o.box.m_top, r = o.box.m_right, b = o.box.m_bottom;
	render.immediateFill(Rect(l, t, r, t + 1.f), o.border);
	render.immediateFill(Rect(l, b - 1.f, r, b), o.border);
	if (b - t > 2.f)
	{
		render.immediateFill(Rect(l, t + 1.f, l + 1.f, b - 1.f), o.border);
		render.immediateFill(Rect(r - 1.f, t + 1.f, r, b - 1.f), o.border);
	}
}

void Automation::setFrameCapture(std::function<void(FramePixels)> host)
{
	m_frameCapture = std::move(host);
}

bool Automation::captureFrame(FramePixels done)
{
	if (!m_frameCapture)
		return false;

	++*m_capturesPending;
	// The host may hold the callback past the automation's life, call it
	// more than once, or drop it uncalled: the count is checked out once,
	// by the first call or else when the last copy is gone, and done is
	// called only while the automation is there.
	struct Request
	{
		std::weak_ptr<unsigned> pending;
		bool answered = false;

		explicit Request(const std::weak_ptr<unsigned>& count) : pending(count) {}
		~Request() { checkOut(); }
		Request(const Request&) = delete;
		Request& operator=(const Request&) = delete;

		// true the first time, while the automation is there
		bool checkOut()
		{
			if (answered)
				return false;
			answered = true;
			const std::shared_ptr<unsigned> count = pending.lock();
			if (!count)
				return false;
			--*count;
			return true;
		}
	};
	const std::shared_ptr<Request> request = std::make_shared<Request>(m_capturesPending);
	FramePixels handBack = [request, done](bool ok, const std::vector<unsigned char>& rgba, int width, int height) {
		if (request->checkOut() && done)
			done(ok, rgba, width, height);
	};
	// a copy: the host may set another capture from inside its own
	const std::function<void(FramePixels)> host = m_frameCapture;
	host(handBack);
	return true;
}

}
