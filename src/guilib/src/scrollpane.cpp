#include "stdafx.h"

#include "scrollpane.h"

#include "slider.h"
#include "eventtypes.h"

namespace gui
{

ScrollPane::ScrollPane(System& sys, const std::string& name) 
	: WindowBase(sys, name)
	, m_scroll(0)
	, m_target(0)
{
}

ScrollPane::~ScrollPane(void)
{
}

void ScrollPane::setTarget(WindowBase* target)
{
	m_target = target;
	if(target && m_scroll)
	{
		// share the window's existing ownership instead of creating a second owner
		addChildWindow(target);
		bringToBack(target);
		layoutTarget();
		subscribe<events::SizedEvent, ScrollPane> (&ScrollPane::onTargetSized, m_target);				
	}
	else if(!target)
	{
		unsubscribe<events::SizedEvent>();
	}

	invalidate();
}

void ScrollPane::layoutTarget()
{
	if(m_target && m_scroll)
	{
		float doc = m_target->getSize().height;
		m_scroll->setDocumentSize(doc);
		float h = m_area.getHeight();

		float pos = m_scroll->getScrollPosition();
		float height = doc > h ? doc - h : doc;
		m_target->setPosition(point(0.f, -pos*height));
	}
}

bool ScrollPane::onLoad(void)
{
	window_ptr scroll = child("scrollbar");
	if(scroll)
	{
		m_scroll = dynamic_cast<ScrollBar*>(scroll.get());
		if(m_scroll)
		{
			subscribe<events::TrackEvent, ScrollPane> (&ScrollPane::onTrack, m_scroll);
			Size sz(m_area.getSize());
			sz.width = m_scroll->getSize().width;
			m_scroll->setSize(sz);
			m_scroll->setAlwaysOnTop(true);
		}
	}

	return WindowBase::onLoad();
}

bool ScrollPane::onSized(bool update)
{
	WindowBase::onSized();

	if(m_scroll)
	{
		// the bar runs the height of the pane, whatever the pane is resized to
		Rect bar(m_scroll->getArea());
		if (bar.m_top != 0.f || bar.getHeight() != m_area.getHeight())
		{
			bar.m_top = 0.f;
			bar.m_bottom = m_area.getHeight();
			m_scroll->setArea(bar);
		}
		if(m_target)
		{
			float doc = m_target->getSize().height;
			m_scroll->setDocumentSize(doc);
		}
	}

	return true;
}

bool ScrollPane::onMouseWheel(int delta)
{
	if(m_scroll)
	{
		return m_scroll->onMouseWheel(delta);
	}
	return false;
}

// With the focus on the pane itself the keys scroll it, and so do the
// ones a focused window inside it has no use for.
bool ScrollPane::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
{
	if (WindowBase::onKeyboardButton(key, state))
		return true;
	return onUnusedKey(key, state);
}

bool ScrollPane::onUnusedKey(EventArgs::Keys key, EventArgs::ButtonState state)
{
	if (!m_scroll || !m_target || !m_scroll->canScroll())
		return false;
	return m_scroll->keyScroll(key, state);
}

bool ScrollPane::scrollsByTouch() const
{
	return m_scroll && m_target && m_scroll->canScroll();
}

// The target follows the finger: dragged up, it shows what is further down.
bool ScrollPane::onTouchScroll(float, float dy)
{
	if (!scrollsByTouch())
		return false;
	const float range = m_target->getSize().height - m_area.getHeight();
	if (range <= 0.f)
		return false;
	const float shown = m_scroll->getScrollPosition() * range;
	const float offset = (std::min)((std::max)(shown - dy, 0.f), range);
	if (offset == shown)
		return false;
	m_scroll->setScrollPosition(offset / range);
	return true;
}

void ScrollPane::showRect(const Rect& part)
{
	if (!m_target || !m_scroll)
		return;
	const float view = m_area.getHeight();
	const float range = m_target->getSize().height - view;
	if (range <= 0.f)
		return;

	const float shown = m_scroll->getScrollPosition() * range;
	float offset = shown;
	if (part.m_top < offset || part.getHeight() > view)
		offset = part.m_top;
	else if (part.m_bottom > offset + view)
		offset = part.m_bottom - view;
	offset = (std::min)((std::max)(offset, 0.f), range);
	if (offset != shown)
		m_scroll->setScrollPosition(offset / range);
}

void ScrollPane::onTrack(const events::TrackEvent& e)
{
	if(m_target && m_scroll)
	{
		float pos = m_scroll->getScrollPosition();
		float doc = m_target->getSize().height - m_area.getHeight();
		m_target->setPosition(point(0.f, -pos*doc));		
	}
}

void ScrollPane::onTargetSized(const events::SizedEvent& e)
{
	layoutTarget();	
}

void ScrollPane::init(xml::node& node)
{
	WindowBase::init(node);
	
	//TODO: ???
}

}