#include "stdafx.h"

#include "button.h"

#include "system.h"
#include "windowmanager.h"
#include "renderer.h"
#include "eventtypes.h"
#include "utils.h"

#include "../xml/xml.h"

namespace gui
{

namespace
{
	// the size of an end piece part way between two states
	Size pieceSize(const Image* a, const Image* b, float w)
	{
		if (!a || !b)
			return (a ? a : b)->size();
		const Size& sa = a->size();
		const Size& sb = b->size();
		return Size(sa.width + (sb.width - sa.width) * w, sa.height + (sb.height - sa.height) * w);
	}
}

Button::Button(System& sys, const std::string& name) :
	Label(sys, name),
	m_state(Normal)
{
	const WindowManager& wm = sys.getWindowManager();
	m_transition.setDuration(wm.getTransitionDuration());
	m_transition.setEasing(wm.getTransitionEasing());
}

void Button::setState(States st)
{
	const States old = m_state;
	m_state = st;
	if (m_transition.change(old, st))
		startAnimationTick();
	invalidate();
}

bool Button::onTick(float delta)
{
	const bool was = m_transition.isRunning();
	if (!m_transition.advance(delta))
		stopAnimationTick();
	if (was)
		invalidate();
	return Label::onTick(delta);
}

void Button::setTransition(float seconds)
{
	m_transition.setDuration(seconds);
	invalidate();
}

bool Button::setTransitionEasing(const std::string& easing)
{
	Easing e;
	if (!Easing::parse(easing, e))
		return false;
	m_transition.setEasing(e);
	return true;
}

const Button::StateImagery& Button::imagery(States st) const
{
	static const StateImagery none = { 0, 0, 0 };
	StateMap::const_iterator it = m_states.find(st);
	return it != m_states.end() ? it->second : none;
}

void Button::initTransition(xml::node& states)
{
	xml::attribute duration = states["transition"];
	if (!duration.empty())
		setTransition((float)atof(duration.value()));
	xml::attribute easing = states["easing"];
	if (!easing.empty() && !setTransitionEasing(easing.value()))
		m_system.logEvent(log::warning, std::string("The button ") + getName() + " has an easing it cannot read: \""
			+ easing.value() + "\". It keeps the scheme's.");
}

Button::~Button(void)
{
}

bool Button::onMouseEnter(void)
{
	invalidate();
	setState(Hovered);
	return Label::onMouseEnter();
}

bool Button::onMouseLeave(void)
{
	invalidate();
	setState(Normal);
	return Label::onMouseLeave();
}

bool Button::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
{
	if(btn == EventArgs::Left)
	{
		if(state == EventArgs::Down)
		{
			m_system.queryCaptureInput(this);
			setState(Pushed);
			invalidate();
		}
		else if (m_state == Pushed)
		{
			m_system.queryCaptureInput(0);
			setState(Hovered);
			
			//point pt = transformToWndCoord(m_system.getCursor().getPosition());
			if(isCursorInside())
			{
				MouseEventArgs m;
				m.name = "On_Clicked";
				callHandler(&m);

				send(events::ClickEvent());
			}
			invalidate();
		}
	}
	Label::onMouseButton(btn, state);
	return true;
}

bool Button::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
{
	Label::onKeyboardButton(key, state);

	switch(key)
	{
	case EventArgs::K_SPACE:
	case EventArgs::K_RETURN:
	case EventArgs::K_EXECUTE:
		if(state == EventArgs::Down)
		{
			//m_system.queryCaptureInput(this);
			setState(Pushed);
		}
		else
		{
			//m_system.queryCaptureInput(0);
			setState(Normal);
			MouseEventArgs m;
			m.name = "On_Clicked";
			callHandler(&m);

			send(events::ClickEvent());
		}
		invalidate();
		return true;
		break;
	};
	return false;
}

bool Button::onCaptureLost(void)
{
	setState(Normal);
	invalidate();
	return true;
}

void Button::render(const Rect& finalRect, const Rect& finalClip)
{
	/*	if(m_pushed) st = Pushed;
		else if(m_hovered || m_focus) st = Hovered;
		else st = Normal;*/
	const StateImagery& a = imagery(shownFrom());
	const StateImagery& b = imagery(m_state);
	const float w = shownWeight();
	float left = 0;
	float right = 0;
	Rect componentRect;
	Size imgSize;

	Renderer& r = m_system.getRenderer();

	// left image
    if (a.leftImg || b.leftImg)
    {
        // calculate final destination area
		imgSize = pieceSize(a.leftImg, b.leftImg, w);
        componentRect.m_left = finalRect.m_left;
        componentRect.m_top  = finalRect.m_top;
		componentRect.m_right = finalRect.m_left + imgSize.width;
        componentRect.m_bottom = finalRect.m_bottom;
        componentRect = finalRect.getIntersection (componentRect);

		left  = imgSize.width;

        // draw this element.
		r.drawBlend(a.leftImg, b.leftImg, w, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
    }
	// right image
    if (a.rightImg || b.rightImg)
    {
		imgSize = pieceSize(a.rightImg, b.rightImg, w);
        componentRect.m_left = finalRect.m_right - imgSize.width;
        componentRect.m_top  = finalRect.m_top;
        componentRect.m_right = finalRect.m_right;
		componentRect.m_bottom = finalRect.m_bottom;
        componentRect = finalRect.getIntersection (componentRect);

		right = imgSize.width;

        // draw this element.
		r.drawBlend(a.rightImg, b.rightImg, w, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
    }
	// center image
    if (a.backImg || b.backImg)
    {
		componentRect = finalRect;
		componentRect.m_left += left;
		componentRect.m_right -= right;
        
		// draw this element.
		r.drawBlend(a.backImg, b.backImg, w, componentRect, 1.f, finalClip, m_backColor, ImageOps::Tile, ImageOps::Stretch);
    }

	Label::render(finalRect, finalClip);	
}

Size Button::getPreferredSize()
{
	// room either side of the caption: at least the end pieces of the
	// normal state's imagery, and never less than a fixed margin
	const float margin = 12.f;
	Size text;
	if (!measureText(text))
		return WindowBase::getPreferredSize();

	float left = margin, right = margin;
	StateMap::const_iterator normal = m_states.find(Normal);
	if (normal != m_states.end())
	{
		if (normal->second.leftImg)
			left = (std::max)(left, normal->second.leftImg->size().width);
		if (normal->second.rightImg)
			right = (std::max)(right, normal->second.rightImg->size().width);
	}
	return Size(text.width + left + right, getSize().height);
}

void Button::init(xml::node& node)
{
	Label::init(node);

	xml::node frame = node("States");
	if (frame.empty()) return;
	initTransition(frame);

	std::string setname = frame["imageset"].value();
	m_imgset = m_system.getWindowManager().loadImageset(setname);			
	if (!m_imgset) return;

	const Imageset& set = *m_imgset;
	xml::node statenode = frame.first_child();

	while(!statenode.empty())
	{
		std::string stateName = statenode.name();
		States st = getStateByString(stateName);

		StateImagery &s = m_states[st];
		s.backImg = set[statenode["Background"].value()];
		s.leftImg = set[statenode["Left"].value()];
		s.rightImg = set[statenode["Right"].value()];

		statenode = statenode.next_sibling();
	}
}

Button::States Button::getStateByString(const std::string& type)
{
	if(type == "Hovered") return Hovered;
	else if(type == "Pushed") return Pushed;
	else if (type == "Disabled") return Disabled;
	return Normal;
}

ImageButton::ImageButton(System& sys, const std::string& name) :
	Button(sys, name)
{
}

ImageButton::~ImageButton(void)
{
}


const Image* ImageButton::stateImage(States st) const
{
	StateImages::const_iterator it = m_stateimg.find(st);
	return it != m_stateimg.end() ? it->second : 0;
}

void ImageButton::render(const Rect& finalRect, const Rect& finalClip)
{

	//if(m_pushed) 
	//	st = Pushed;
	//else if(m_hovered || m_focus) 
	//	st = Hovered;
	
	Renderer& r = m_system.getRenderer();
	r.drawBlend(stateImage(shownFrom()), stateImage(m_state), shownWeight(), finalRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);

	Label::render(finalRect, finalClip);
}

void ImageButton::init(xml::node& node)
{
	Label::init(node);

	xml::node frame = node("States");
	if (frame.empty()) return;
	initTransition(frame);

	std::string setname = frame["imageset"].value();
	m_imgset = m_system.getWindowManager().loadImageset(setname);
	if (!m_imgset) return;

	const Imageset& set = *m_imgset;
	xml::node statenode = frame.first_child();
	while(!statenode.empty())
	{
		States st = getStateByString(statenode.name());
		m_stateimg[st] = set[statenode["image"].value()];

		statenode = statenode.next_sibling();
	}
}

Thumb::Thumb(System& sys, const std::string& name) :
	ImageButton(sys, name),
	m_movable(true),
	m_horiz(true),
	m_offset(0.f, 0.f)
{
}

Thumb::~Thumb(void)
{
}

bool Thumb::onMouseMove(void)
{
	if(m_state == Pushed)
	{
		point pt = transformToWndCoord(m_system.getCursor().getPosition());
		point newpos = pt - m_offset;
		Rect testarea(m_area);
		testarea.setPosition(newpos);

		Size me = m_area.getSize();

		if(testarea.m_left < m_trackarea.m_left)
			testarea.m_left = m_trackarea.m_left;
		if(testarea.m_top < m_trackarea.m_top)
			testarea.m_top = m_trackarea.m_top;
		if(testarea.m_right > m_trackarea.m_right)
			testarea.m_left = m_trackarea.m_right - me.width;
		if(testarea.m_bottom > m_trackarea.m_bottom)
			testarea.m_top = m_trackarea.m_bottom - me.height;

		testarea.setSize(me);
		invalidate();
	
		m_area = testarea;
		send(events::TrackEvent());
	}
	return true;
}

bool Thumb::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
{
	if(btn == EventArgs::Left)
	{
		if(state == EventArgs::Down && m_movable)
		{
			m_system.queryCaptureInput(this);
			setState(Pushed);

			point pt = transformToWndCoord(m_system.getCursor().getPosition());
			m_offset = pt - m_area.getPosition();

		}
		else
		{
			if(m_state == Pushed)
				m_system.queryCaptureInput(0);

			setState(Hovered);
		}
		invalidate();
	}
	return true;
}

float Thumb::getProgress(void) const
{
	float width = m_trackarea.getWidth();
	float height = m_trackarea.getHeight();

	point pos = m_area.getPosition() - m_trackarea.getPosition();
	Size sz = m_area.getSize();

	if(m_horiz)
	{
		if(width < 1.f || width == sz.width)
			return 0.f;

		return pos.x / (width - sz.width);
	}
	else
	{
		if(height < 1.f || height == sz.height)
			return 0.f;

		return pos.y / (height - sz.height);
	}
}

void Thumb::setProgress(float p)
{
	Size sz = m_area.getSize();
	float width = m_trackarea.getWidth();
	float height = m_trackarea.getHeight();
	point pt(m_trackarea.getPosition());
	point z(pt);

	if(m_horiz)
	{
		if(width > 0.f)
			pt.x += p * (width - sz.width);
		if(pt.x < z.x)
			pt.x = z.x;
		if(pt.x > z.x + width - sz.width)
			pt.x = z.x + width - sz.width;
	}
	else
	{
		if(height > 0.f)
			pt.y += p * (height - sz.height);
		if(pt.y < z.y)
			pt.y = z.y;
		if(pt.y > z.y + height - sz.height)
			pt.y = z.y + height - sz.height;
	}
	invalidate();
	m_area.setPosition(pt);
	send(events::TrackEvent());
}

void Thumb::setTrackarea(const Rect& rc)
{
	float progress = getProgress();
	m_trackarea = rc;
	setProgress(progress);
	invalidate();
}

void Thumb::render(const Rect& finalRect, const Rect& finalClip)
{
	ImageButton::render(finalRect, finalClip);
}

void Thumb::init(xml::node& node)
{
	ImageButton::init(node);
	
	xml::node setting = node("TrackArea");
	if(!setting.empty())
	{
		setTrackarea(StringToArea(setting.first_child().value()));
	}

	setting = node("Horizontal");
	if(!setting.empty())
	{
		m_horiz = StringToBool(setting.first_child().value());
	}

	setting = node("Progress");
	if(!setting.empty())
	{
		setProgress((float)atof(setting.first_child().value()));
	}

	setting = node("Movable");
	if(!setting.empty())
	{
		m_movable = StringToBool(setting.first_child().value());
	}
}

ScrollThumb::ScrollThumb(System& sys, const std::string& name) :
	Thumb(sys, name)
{
}

ScrollThumb::~ScrollThumb(void)
{
}

void ScrollThumb::render(const Rect& finalRect, const Rect& finalClip)
{
/*	if(m_pushed) st = Pushed;
	else if(m_hovered || m_focus) st = Hovered;
	else st = Normal;*/	
	const StateImagery& a = imagery(shownFrom());
	const StateImagery& b = imagery(m_state);
	const float w = shownWeight();
	float left = 0;
	float right = 0;
	Rect componentRect;
	Size imgSize;

	Renderer& r = m_system.getRenderer();

	if(m_horiz)
	{
		// left image
		if (a.leftImg || b.leftImg)
		{
			// calculate final destination area
			imgSize = pieceSize(a.leftImg, b.leftImg, w);
			componentRect.m_left = finalRect.m_left;
			componentRect.m_top  = finalRect.m_top;
			componentRect.setSize(imgSize);
			componentRect = finalRect.getIntersection (componentRect);
			left  = imgSize.width;

			// draw this element.
			r.drawBlend(a.leftImg, b.leftImg, w, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
		// right image
		if (a.rightImg || b.rightImg)
		{
			imgSize = pieceSize(a.rightImg, b.rightImg, w);
			componentRect.m_left = finalRect.m_right - imgSize.width;
			componentRect.m_top  = finalRect.m_top;
			componentRect.setSize(imgSize);
			componentRect = finalRect.getIntersection (componentRect);

			right = imgSize.width;

			// draw this element.
			r.drawBlend(a.rightImg, b.rightImg, w, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
		// center image
		if (a.backImg || b.backImg)
		{
			componentRect = finalRect;
			componentRect.m_left += left;
			componentRect.m_right -= right;
	        
			// draw this element.
			r.drawBlend(a.backImg, b.backImg, w, componentRect, 1.f, finalClip, m_backColor, ImageOps::Tile, ImageOps::Stretch);
		}
	}
	else
	{
		// top image
		if (a.leftImg || b.leftImg)
		{
			// calculate final destination area
			imgSize = pieceSize(a.leftImg, b.leftImg, w);
			componentRect.m_left = finalRect.m_left;
			componentRect.m_top  = finalRect.m_top;
			componentRect.setSize(imgSize);
			componentRect = finalRect.getIntersection (componentRect);
			left  = imgSize.height;

			// draw this element.
			r.drawBlend(a.leftImg, b.leftImg, w, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
		// bottom image
		if (a.rightImg || b.rightImg)
		{
			imgSize = pieceSize(a.rightImg, b.rightImg, w);
			componentRect.m_left = finalRect.m_left;
			componentRect.m_top  = finalRect.m_bottom - imgSize.height;
			componentRect.setSize(imgSize);
			componentRect = finalRect.getIntersection (componentRect);

			right = imgSize.height;

			// draw this element.
			r.drawBlend(a.rightImg, b.rightImg, w, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
		// center image
		if (a.backImg || b.backImg)
		{
			componentRect = finalRect;
			componentRect.m_top += left;
			componentRect.m_bottom -= right;
	        
			// draw this element.
			r.drawBlend(a.backImg, b.backImg, w, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Tile);
		}
	}
}

void ScrollThumb::init(xml::node& node)
{
	Thumb::init(node);
	Button::init(node);	
}

}
