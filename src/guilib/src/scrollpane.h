#pragma once

#include "window.h"

namespace gui
{
	class ScrollBar;
	class ScrollPane;

	class ScrollPane : public WindowBase
	{
	public:
		typedef ScrollPane self_t;
		ScrollPane(System& sys, const std::string& name = std::string());
		virtual ~ScrollPane();

		static const char* GetType() { return "ScrollPane"; }
		const char* getType() const override { return self_t::GetType(); }

		bool onLoad() override;
		bool onSized(bool update = true) override;
		bool onMouseWheel(int delta) override;
		bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state) override;
		bool onUnusedKey(EventArgs::Keys key, EventArgs::ButtonState state) override;
		bool onNavigate(EventArgs::Keys arrow) override;
		void showDescendant(WindowBase& wnd) override;
		bool scrollsByTouch() const override;
		bool onTouchScroll(float dx, float dy) override;
		void init(xml::node& node) override;

		void setTarget(WindowBase* target);
		WindowBase* getTarget() const { return m_target; }

		/// Scrolls as little as it takes to show a part of the target,
		/// given in the target's own coordinates.
		void showRect(const Rect& part);

		void onTrack(const events::TrackEvent& e);
		void onTargetSized(const events::SizedEvent& e);

	protected:
		void layoutTarget();

	protected:
		ScrollBar*	m_scroll;
		WindowBase* m_target;
	};
}
