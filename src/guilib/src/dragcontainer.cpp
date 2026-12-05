#include "stdafx.h"
#include "dragcontainer.h"

#include "system.h"

namespace gui
{
	DragContainer::DragContainer(System& sys, const std::string& name) :
		WindowBase(sys, name),
		m_dragSubject(nullptr),
		m_dropTarget(nullptr)
	{
		reset();
	}

	void DragContainer::rise()
	{
		if (!m_parent) return;

		children_t& children = m_parent->getChildren();
		child_iter it = std::find(children.begin(), children.end(), ptr());
		if (it == children.end()) return;

		auto temp = *it;
		children.erase(it);
		children.push_back(temp);
	}
	
	void DragContainer::update(WindowBase* target, const point& pt)
	{
		m_dropTarget = target;
		setPosition(pt - m_childOffset);
	}

	bool DragContainer::forgetWindow(WindowBase* wnd)
	{
		if (m_dropTarget == wnd)
			m_dropTarget = nullptr;

		if (m_dragSubject != wnd)
			return false;

		// The window being dragged is gone: abandon the drag. This runs from
		// a window destructor, so the state is cleared directly instead of
		// through reset(), which would call script handlers.
		m_dragSubject = nullptr;
		m_dropTarget = nullptr;
		m_visible = false;
		m_ignoreInputEvents = true;
		return true;
	}

	void DragContainer::reset(void)
	{
		setVisible(false);
		setIgnoreInputEvents(true);
		m_dropTarget = nullptr;
		m_dragSubject = nullptr;
	}

	bool DragContainer::startDrag(WindowBase* subj, const point& off)
	{
		setVisible(true);
		m_dragSubject = subj;
		
		DragEventArgs de;
		de.name = "On_DragStarted";
		de.offset = off;
		de.subj = m_dragSubject;
		subj->callHandler(&de);
		
		m_childOffset = de.offset;
		return de.handled;
	}

	bool DragContainer::stopDrag(void)
	{
		if(!m_dropTarget)
			m_dropTarget = m_system.getRootPtr().get();
		
		// a disabled window takes no drop: the subject is dropped on nothing
		if(m_dropTarget->isAcceptDrop() && m_dropTarget->isEnabled())
		{
			DragEventArgs de;
			de.name = "On_DragDropped";
			de.subj = m_dragSubject;
			m_dropTarget->callHandler(&de);
		}
		
		if (!m_system.isDragFrozen())
		{
			DragEventArgs de;
			de.name = "On_DragStopped";
			de.subj = m_dragSubject;
			m_dragSubject->callHandler(&de);

			if (de.handled)
			{
				reset();
				return true;
			}
		}

		return false;
	}
}