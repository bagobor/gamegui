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
		void init(xml::node& node) override;

		void setTarget(WindowBase* target);

		void onTrack(const events::TrackEvent& e);
		void onTargetSized(const events::SizedEvent& e);

	protected:
		void layoutTarget();

	protected:
		ScrollBar*	m_scroll;
		WindowBase* m_target;
	};
}