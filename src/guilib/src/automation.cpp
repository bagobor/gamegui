#include "stdafx.h"
#include "automation.h"

#include "selector.h"
#include "system.h"
#include "window.h"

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
