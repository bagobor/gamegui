#include "stdafx.h"

#include "slider.h"

#include "system.h"
#include "eventtypes.h"
#include "windowmanager.h"
#include "renderer.h"
#include "utils.h"

namespace gui
{

	Slider::Slider(System& sys, const std::string& name) :
		WindowBase(sys, name),
		m_thumb(nullptr),
		m_activeImg(nullptr),
		m_inactiveImg(nullptr),
		m_stopImg(nullptr),
		m_pos(0.f),
		m_doc(1.f),
		m_step(0.f)
	{
	}

	Slider::~Slider(void)
	{
	}

	float Slider::getScrollPosition() const
	{
		return m_pos;
	}

	void Slider::setScrollPosition(float p)
	{
		m_pos = p;
		if(m_thumb)
		{
			m_thumb->setProgress(p);
		}
		invalidate();
	}

	float Slider::getDocumentSize() const
	{
		return m_doc;
	}

	void Slider::setDocumentSize(float p)
	{
		m_doc = p;

		updateThumb();
	}

	bool Slider::onLoad(void)
	{
		window_ptr thumb = child("thumb");
		if(thumb)
		{
			m_thumb = dynamic_cast<Thumb*>(thumb.get());
			if(m_thumb)
			{
				// Use the lens width for both drawing and pointer capture.
				const Image* face = m_thumb->getStateImage(Button::Normal);
				if (m_thumb->isHorizontal() && face && face->hasGlassLayers() && face->size().width > m_thumb->getSize().width && face->size().width < getSize().width)
					m_thumb->setSize(Size(face->size().width, m_thumb->getSize().height));
				subscribe<events::TrackEvent, Slider> (&Slider::onTrack, m_thumb);
				updateThumb();
			}
		}

		return WindowBase::onLoad();
	}

	bool Slider::onSized(bool /*update*/)
	{
		updateThumb();

		return WindowBase::onSized();
	}

	void Slider::updateThumb()
	{
		if(!m_thumb)
			return;
		m_thumb->setTrackarea(Rect(point(0.f, 0.f), m_area.getSize()));
		m_pos = m_thumb->getProgress();
	}

	void Slider::onTrack(const events::TrackEvent& /*e*/)
	{
		if(m_thumb)
		{
			m_pos = m_thumb->getProgress();

			EventArgs e;
			e.name = "On_Tracked";
			callHandler(&e);

			send(events::TrackEvent());
			invalidate();
		}
	}

	bool Slider::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		if (WindowBase::onKeyboardButton(key, state))
			return true;
		// where the arrows move the focus, the ones across the slider do
		bool used = false;
		if (arrowKeyAsStep(key, state, used))
			return used;
		return keyScroll(key, state);
	}

	// A slider along the x axis grows to the right, and Up and Page Up
	// grow it as Right does. One down the y axis counts from its top, so
	// each arrow moves the thumb the way it points.
	bool Slider::keyScroll(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		if (!m_thumb)
			return false;
		const bool horiz = m_thumb->isHorizontal();
		float pos = m_pos;
		switch (key)
		{
		case EventArgs::K_LEFT:		pos -= keyStep(); break;
		case EventArgs::K_RIGHT:	pos += keyStep(); break;
		case EventArgs::K_UP:		pos += horiz ? keyStep() : -keyStep(); break;
		case EventArgs::K_DOWN:		pos += horiz ? -keyStep() : keyStep(); break;
		case EventArgs::K_PRIOR:	pos += horiz ? pageStep() : -pageStep(); break;
		case EventArgs::K_NEXT:		pos += horiz ? -pageStep() : pageStep(); break;
		case EventArgs::K_HOME:		pos = 0.f; break;
		case EventArgs::K_END:		pos = 1.f; break;
		default:
			return false;
		}
		if (state == EventArgs::Down)
		{
			pos = (std::min)((std::max)(pos, 0.f), 1.f);
			if (pos != m_pos)
				setScrollPosition(pos);
		}
		return true;
	}

	// A pad's steps along the slider move the thumb, also at either end;
	// the steps across it move the focus on.
	bool Slider::onNavigate(EventArgs::Keys arrow)
	{
		if (!m_thumb)
			return false;
		const bool along = m_thumb->isHorizontal()
			? (arrow == EventArgs::K_LEFT || arrow == EventArgs::K_RIGHT)
			: (arrow == EventArgs::K_UP || arrow == EventArgs::K_DOWN);
		if (!along)
			return false;
		keyScroll(arrow, EventArgs::Down);
		keyScroll(arrow, EventArgs::Up);
		return true;
	}

	void Slider::init(xml::node& node)
	{
		WindowBase::init(node);

		xml::node step = node("Step");
		if(!step.empty())
			m_step = (float)atof(step.first_child().value());

		xml::node track = node("Track");
		if(!track.empty())
		{
			m_trackImgset = m_system.getWindowManager().loadImageset(track["imageset"].value());
			if(m_trackImgset)
			{
				const Imageset& set = *m_trackImgset;
				m_activeImg = set[track["Active"].value()];
				m_inactiveImg = set[track["Inactive"].value()];
				m_stopImg = set[track["Stop"].value()];
			}
		}
	}

	void Slider::render(const Rect& finalRect, const Rect& finalClip)
	{
		if(!m_thumb || (!m_activeImg && !m_inactiveImg && !m_stopImg))
			return;

		// A glass thumb refracts the joint between the two track colours.
		// Other skins keep the gap reserved for the thumb.
		Renderer& r = m_system.getRenderer();
		Rect thumb = m_thumb->getArea();
		const Image* face = m_thumb->getStateImage(Button::Normal);
		if (face && face->hasGlassLayers())
		{
			thumb.m_left = thumb.m_right = (thumb.m_left + thumb.m_right) * 0.5f;
			thumb.m_top = thumb.m_bottom = (thumb.m_top + thumb.m_bottom) * 0.5f;
		}
		Rect part(finalRect);
		if(!m_thumb->isHorizontal())
		{
			// the same down the slider: the thumb is dragged from the top
			part.m_bottom = finalRect.m_top + thumb.m_top;
			if(m_activeImg && part.getHeight() > 0.f)
				r.draw(*m_activeImg, part, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			part = finalRect;
			part.m_top = finalRect.m_top + thumb.m_bottom;
			if(m_inactiveImg && part.getHeight() > 0.f)
				r.draw(*m_inactiveImg, part, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			if(m_stopImg && part.getHeight() >= m_stopImg->size().height)
			{
				part.m_top = part.m_bottom - m_stopImg->size().height;
				r.draw(*m_stopImg, part, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			}
			return;
		}
		part.m_right = finalRect.m_left + thumb.m_left;
		if(m_activeImg && part.getWidth() > 0.f)
			r.draw(*m_activeImg, part, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		part = finalRect;
		part.m_left = finalRect.m_left + thumb.m_right;
		if(m_inactiveImg && part.getWidth() > 0.f)
			r.draw(*m_inactiveImg, part, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		// where the track ends, while the thumb is clear of it
		if(m_stopImg && part.getWidth() >= m_stopImg->size().width)
		{
			part.m_left = part.m_right - m_stopImg->size().width;
			r.draw(*m_stopImg, part, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
	}

	ScrollBar::ScrollBar(System& sys, const std::string& name) :
		Slider(sys, name),
		m_incBtn(nullptr),
		m_decBtn(nullptr),
		m_backImg(nullptr),
		m_leftImg(nullptr),
		m_rightImg(nullptr),
		m_horiz(false)	// vertical, as the base template
	{
	}

	ScrollBar::~ScrollBar(void)
	{
	}

	bool ScrollBar::onLoad(void)
	{
		window_ptr c = child("dec");
		if(c)
		{
			m_decBtn = dynamic_cast<Button*>(c.get());
			if(m_decBtn)
				subscribe<events::ClickEvent, ScrollBar> (&ScrollBar::onDecClick, m_decBtn);
		}

		c = child("inc");
		if(c)
		{
			m_incBtn = dynamic_cast<Button*>(c.get());
			if(m_incBtn)
				subscribe<events::ClickEvent, ScrollBar> (&ScrollBar::onIncClick, m_incBtn);
		}

		return Slider::onLoad();
	}

	void ScrollBar::updateThumb()
	{
		if(!m_thumb)
			return;
		float dmin = m_horiz ? m_area.getWidth() : m_area.getHeight();
		if(m_doc < dmin)
			m_doc = dmin;

		Rect thumbArea(point(0.f, 0.f), m_area.getSize());
		Size ibtnsize(0.f, 0.f);
		Size dbtnsize(0.f, 0.f);
		if(m_incBtn)
			ibtnsize = m_incBtn->getArea().getSize();
		if(m_decBtn)
			dbtnsize = m_decBtn->getArea().getSize();

		// A long document would make the thumb too short to see or to
		// take hold of: it is at least as long as the bar is thick.
		Size s(m_thumb->getArea().getSize());
		if(m_horiz)
		{
			thumbArea.m_left += dbtnsize.width;
			thumbArea.m_right -= ibtnsize.width;
			s.width = thumbArea.getWidth() * m_area.getWidth() / m_doc;
			s.width = (std::max)(s.width, (std::min)(m_area.getHeight(), thumbArea.getWidth()));
		}
		else
		{
			thumbArea.m_top += dbtnsize.height;
			thumbArea.m_bottom -= ibtnsize.height;
			s.height = thumbArea.getHeight() * m_area.getHeight() / m_doc;
			s.height = (std::max)(s.height, (std::min)(m_area.getWidth(), thumbArea.getHeight()));
		}
		m_thumb->setSize(s);
		m_thumb->setTrackarea(thumbArea);
		m_thumb->setProgress(m_pos);
	}

	bool ScrollBar::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
	{
		if(btn == EventArgs::Left)
		{
			if(state == EventArgs::Down)
			{
				point pt = transformToWndCoord(m_system.getCursor().getPosition());
				pt -= m_area.getPosition();
				if(m_thumb)
				{
					const Rect& track = m_thumb->getTrackarea();
					float size = m_horiz ? track.getWidth() : track.getHeight();
					if(track.isPointInRect(pt))
					{
						point pos = pt - track.getPosition();
						/*pos.x -= m_thumb->getArea().getWidth() / 2;
						pos.y -= m_thumb->getArea().getHeight() / 2;*/
						m_thumb->setProgress(m_horiz ? pos.x / size : pos.y / size);
					}
				}
			}
		}
		return true;
	}

	bool ScrollBar::onMouseWheel(int delta)
	{
		if(delta < 0)
			onIncClick(events::ClickEvent());
		else if(delta > 0)
			onDecClick(events::ClickEvent());

		return true;
	}

	bool ScrollBar::canScroll() const
	{
		const float view = m_horiz ? m_area.getWidth() : m_area.getHeight();
		return m_thumb && m_doc > view;
	}

	// A page is what the bar's own length shows of the document, less a
	// little so that a line of the page before stays in sight.
	float ScrollBar::pageStep() const
	{
		const float view = m_horiz ? m_area.getWidth() : m_area.getHeight();
		if (m_doc <= view || view <= 0.f)
			return 1.f;
		return 0.9f * view / (m_doc - view);
	}

	// A scroll bar takes the arrows along its own axis only: the other
	// two are left for whatever else wants them.
	bool ScrollBar::keyScroll(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		if (!m_thumb)
			return false;
		float pos = m_pos;
		switch (key)
		{
		case EventArgs::K_LEFT:		if (!m_horiz) return false; pos -= keyStep(); break;
		case EventArgs::K_RIGHT:	if (!m_horiz) return false; pos += keyStep(); break;
		case EventArgs::K_UP:		if (m_horiz) return false; pos -= keyStep(); break;
		case EventArgs::K_DOWN:		if (m_horiz) return false; pos += keyStep(); break;
		case EventArgs::K_PRIOR:	pos -= pageStep(); break;
		case EventArgs::K_NEXT:		pos += pageStep(); break;
		case EventArgs::K_HOME:		pos = 0.f; break;
		case EventArgs::K_END:		pos = 1.f; break;
		default:
			return false;
		}
		if (state == EventArgs::Down)
		{
			pos = (std::min)((std::max)(pos, 0.f), 1.f);
			if (pos != m_pos)
				setScrollPosition(pos);
		}
		return true;
	}

	void ScrollBar::onIncClick(const events::ClickEvent& /*e*/)
	{
		m_pos += m_step;
		if(m_pos > 1.f)
			m_pos = 1.f;
		m_thumb->setProgress(m_pos);
	}

	void ScrollBar::onDecClick(const events::ClickEvent& /*e*/)
	{
		m_pos -= m_step;
		if(m_pos < 0.f)
			m_pos = 0.f;
		m_thumb->setProgress(m_pos);
	}


	void ScrollBar::render(const Rect& finalRect, const Rect& finalClip)
	{
		float left = 0;
		float right = 0;
		Rect componentRect(finalRect);
		Size imgSize;

		Renderer& r = m_system.getRenderer();

		if(m_horiz)
		{
			// left image
			if (m_leftImg)
			{
				// calculate final destination area
				imgSize = m_leftImg->size();
				componentRect.m_left = finalRect.m_left;
				componentRect.m_top  = finalRect.m_top;
				componentRect.setSize(imgSize);
				componentRect = finalRect.getIntersection (componentRect);
				left  = imgSize.width;

				// draw this element.
				r.draw(*m_leftImg, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			}
			// right image
			if (m_rightImg)
			{
				imgSize = m_rightImg->size();
				componentRect.m_left = finalRect.m_right - imgSize.width;
				componentRect.m_top  = finalRect.m_top;
				componentRect.setSize(imgSize);
				componentRect = finalRect.getIntersection (componentRect);

				right = imgSize.width;

				// draw this element.
				r.draw(*m_rightImg, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			}
			// center image
			if (m_backImg)
			{
				componentRect = finalRect;
				componentRect.m_left += left;
				componentRect.m_right -= right;

				// draw this element.
				r.draw(*m_backImg, componentRect, 1.f, finalClip, m_backColor, ImageOps::Tile, ImageOps::Stretch);
			}
		}
		else
		{
			// top image
			if (m_leftImg)
			{
				// calculate final destination area
				imgSize = m_leftImg->size();
				componentRect.m_left = finalRect.m_left;
				componentRect.m_top  = finalRect.m_top;
				componentRect.setSize(imgSize);
				componentRect = finalRect.getIntersection (componentRect);
				left  = imgSize.height;

				// draw this element.
				r.draw(*m_leftImg, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			}
			// bottom image
			if (m_rightImg)
			{
				imgSize = m_rightImg->size();
				componentRect.m_left = finalRect.m_left;
				componentRect.m_top  = finalRect.m_bottom - imgSize.height;
				componentRect.setSize(imgSize);
				componentRect = finalRect.getIntersection (componentRect);

				right = imgSize.height;

				// draw this element.
				r.draw(*m_rightImg, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			}
			// center image
			if (m_backImg)
			{
				componentRect = finalRect;
				componentRect.m_top += left;
				componentRect.m_bottom -= right;

				// draw this element.
				r.draw(*m_backImg, componentRect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Tile);
			}
		}
	}

	void ScrollBar::init(xml::node& node)
	{
		Slider::init(node);

		xml::node setting = node("Horizontal");
		if(!setting.empty())
		{
			m_horiz = StringToBool(setting.first_child().value());
		}

		setting = node("Document");
		if(!setting.empty())
		{
			setDocumentSize((float)atof(setting.first_child().value()));
		}
		xml::node frame = node("Frame");
		if(!frame.empty())
		{
			std::string setname = frame["imageset"].value();
			m_imgset = m_system.getWindowManager().loadImageset(setname);
			if(m_imgset)
			{
				const Imageset& set = *m_imgset;
				m_backImg = set[frame("Background")["Image"].value()];
				m_leftImg = set[frame("Left")["Image"].value()];
				m_rightImg = set[frame("Right")["Image"].value()];
			}
		}
	}
}
