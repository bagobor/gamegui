#include "stdafx.h"
#include "tooltip.h"

namespace gui
{
	Tooltip::Tooltip(System& sys, const std::string& name) :
		WindowBase(sys, name),
		m_fadein(0.f),
		m_fadeout(0.f)
	{
	}

	Tooltip::~Tooltip(void)
	{
	}

	void Tooltip::rise()
	{
		if (getDisableRise() || !m_parent) return;

		children_t& children = m_parent->getChildren();
		if (children.size() < 2) return;

		// changes places with the child on top: that one moves down to
		// the tooltip's place, then the tooltip moves to the top
		const child_iter it = std::find(children.begin(), children.end(), ptr());
		if (it == children.end() || it->get() == children.back().get()) return;
		const size_t at = static_cast<size_t>(it - children.begin());
		const window_ptr top = children.back();
		m_parent->moveChild(*top, at);
		m_parent->moveChild(*this, children.size() - 1);
	}

	void Tooltip::reset(void)
	{
		setVisible(false);
		setIgnoreInputEvents(true);
	}

	void Tooltip::show()
	{
		rise();
		setVisible(true);
	}
}
