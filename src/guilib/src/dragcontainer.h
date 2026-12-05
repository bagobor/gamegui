#pragma once
#include "window.h"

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
		WindowBase* m_dragSubject;
		
		WindowBase* m_dropTarget;
		point		m_childOffset;		
	};
}