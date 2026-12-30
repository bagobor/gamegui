#pragma once
#include "window.h"
#include "windowhandle.h"

namespace gui
{
	class DragContainer : public WindowBase
	{
	public:
		typedef DragContainer self_t;
		DragContainer(System& sys, const std::string& name = std::string());

		static const char* GetType() { return "DragContainer"; }
		const char* getType() const override { return self_t::GetType(); }

		void rise() override;

		void update(WindowBase* target, const point& pt);

		bool startDrag(WindowBase* subj, const point& off);
		bool stopDrag(void);

		void reset(void);

		/// Drops any reference to a window that is being destroyed.
		/// Returns true if that window was the one being dragged.
		bool forgetWindow(WindowBase* wnd);

	protected:
		/// The window dragged, or null when it is gone or leaving the tree.
		WindowBase* subject() const { return present(m_dragSubject); }
		/// The window under the cursor, or null in the same cases.
		WindowBase* dropTarget() const { return present(m_dropTarget); }
		WindowBase* present(const WindowHandle& wnd) const;

		WindowHandle m_dragSubject;

		WindowHandle m_dropTarget;
		point		m_childOffset;
	};
}
