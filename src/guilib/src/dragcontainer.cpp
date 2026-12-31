#include "stdafx.h"
#include "dragcontainer.h"

#include "system.h"

namespace gui
{
	DragContainer::DragContainer(System& sys, const std::string& name)
		: WindowBase(sys, name)
	{
		reset();
	}

	void DragContainer::rise()
	{
		// on top of every other child, always on top or not
		if (m_parent)
			m_parent->moveChild(*this, m_parent->getChildren().size() - 1);
	}

	WindowBase* DragContainer::present(const WindowHandle& wnd) const
	{
		WindowBase* w = wnd.get();
		// a window a handler removed during this event is as good as gone
		return (w && !m_system.isLeaving(w)) ? w : nullptr;
	}

	void DragContainer::update(WindowBase* target, const point& pt)
	{
		m_dropTarget = target;
		setPosition(pt - m_childOffset);
	}

	bool DragContainer::forgetWindow(WindowBase* wnd)
	{
		if (m_dropTarget.get() == wnd)
			m_dropTarget = nullptr;

		if (m_dragSubject.get() != wnd)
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
		de.subj = subj;
		subj->callHandler(&de);

		// the handler removed the window: there is nothing to drag
		if (!subject())
		{
			reset();
			return false;
		}

		m_childOffset = de.offset;
		return de.handled;
	}

	bool DragContainer::stopDrag(void)
	{
		WindowBase* subj = subject();
		if (subj)
		{
			// with no window under the cursor, or one that is gone, the
			// root is the target
			WindowBase* target = dropTarget();
			if (!target)
				target = m_system.getRootPtr().get();

			// a disabled window takes no drop: the subject is dropped on nothing
			if (target && target->isAcceptDrop() && target->isEnabled())
			{
				DragEventArgs de;
				de.name = "On_DragDropped";
				de.subj = subj;
				target->callHandler(&de);
				// the drop may have removed the window dragged
				subj = subject();
			}
		}

		// The window dragged is gone: the drag ends with it, and it is not
		// told so.
		if (!subj)
		{
			reset();
			return true;
		}

		if (!m_system.isDragFrozen())
		{
			DragEventArgs de;
			de.name = "On_DragStopped";
			de.subj = subj;
			subj->callHandler(&de);

			if (de.handled)
			{
				reset();
				return true;
			}
		}

		return false;
	}
}
