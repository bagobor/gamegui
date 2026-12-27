#include "stdafx.h"
#include "checkbox.h"

#include "system.h"
#include "windowmanager.h"
#include "renderer.h"
#include "utils.h"
#include "eventtypes.h"

#include "../xml/xml.h"

namespace gui
{
	Checkbox::Checkbox(System& sys, const std::string& name):
		Label(sys, name),
		m_checked(false),
		m_hovered(false),
		m_pushed(false),
		m_imgUnchecked(nullptr),
		m_imgChecked(nullptr)
	{
		m_imgUncheckedHovered = nullptr;
		m_imgCheckedHovered = nullptr;
		m_imgUnchecked = nullptr;
		m_imgChecked = nullptr;
		m_imgUncheckedPushed = nullptr;
		m_imgCheckedPushed = nullptr;
		m_ownsHover = true;
	}

	Checkbox::~Checkbox(void)
	{
	}

	void Checkbox::syncStateBits()
	{
		const int look = visualState();
		setStateBits(State::Checked, (look & 1) != 0);
		setStateBits(State::Hovered, (look & 2) != 0);
		setStateBits(State::Pressed, (look & 4) != 0);
	}

	bool Checkbox::onMouseEnter(void)
	{
		m_hovered = true;
		syncStateBits();
		invalidate();
		return true;
	}

	bool Checkbox::onMouseLeave(void)
	{
		m_hovered = false;
		syncStateBits();
		invalidate();
		return true;
	}

	bool Checkbox::onMouseMove(void)
	{
		// held down, the box shows pushed only while the cursor is on it
		if (m_pushed)
			syncStateBits();
		return Label::onMouseMove();
	}

	bool Checkbox::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
	{
		// as a button: the left mouse button only
		if(btn != EventArgs::Left)
			return true;

		if(state == EventArgs::Down)
		{
			m_system.queryCaptureInput(this);
			m_pushed = true;
			syncStateBits();
		}
		else if (m_pushed)
		{
			m_pushed = false;
			m_system.queryCaptureInput(nullptr);

			if (isCursorInside())
				activate();
			else
				syncStateBits();
		}
		invalidate();
		return true;
	}

	// The press was taken away (a finger went on to scroll, the box was
	// disabled): a release that comes later toggles nothing.
	bool Checkbox::onCaptureLost(void)
	{
		if (m_pushed)
		{
			m_pushed = false;
			syncStateBits();
			invalidate();
		}
		return Label::onCaptureLost();
	}

	bool Checkbox::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		switch (key)
		{
		case EventArgs::K_SPACE:
		case EventArgs::K_RETURN:
		case EventArgs::K_EXECUTE:
			if (state == EventArgs::Down)
			{
				if (hasInputFocus())
					m_activationKey = key;
			}
			else if (m_activationKey == key)
			{
				m_activationKey = {};
				activate();
				invalidate();
			}
			return true;
		default:
			return false;
		}
	}

	bool Checkbox::onFocusLost(WindowBase* newFocus)
	{
		m_activationKey = {};
		return Label::onFocusLost(newFocus);
	}

	void Checkbox::activate()
	{
		m_checked = !m_checked;
		// before the handler: it reads the state the box is in now
		syncStateBits();
		notifyStateChanged();
	}

	void Checkbox::notifyStateChanged()
	{
		EventArgs a;
		a.name = "On_StateChanged";
		callHandler(&a);
		send(events::StateChangedEvent());
	}

	int Checkbox::visualState()
	{
		// held down, with the cursor still on it: releasing here toggles the box
		const bool pushed = m_pushed && isCursorInside();
		return (m_checked ? 1 : 0) | (m_hovered ? 2 : 0) | (pushed ? 4 : 0);
	}

	const Image* Checkbox::boxImage(int state) const
	{
		const bool checked = (state & 1) != 0;
		if (state & 4)
		{
			// a skin without pushed images shows the hovered ones
			const Image* pushed = checked ? m_imgCheckedPushed : m_imgUncheckedPushed;
			if (pushed)
				return pushed;
		}
		const Image* states[] = { m_imgUnchecked, m_imgChecked, m_imgUncheckedHovered, m_imgCheckedHovered };
		return states[(checked ? 1 : 0) + ((state & 6) ? 2 : 0)];
	}

	void Checkbox::render(const Rect& finalRect, const Rect& finalClip)
	{
		Renderer& r = m_system.getRenderer();

		const Image* from = boxImage(shownFrom());
		const Image* to = boxImage(shownTo());
		const float w = shownWeight();
		float offset = 0.f;
		if(from || to)
		{
			Size imgSize = Renderer::blendSize(from, to, w);
			Rect dest(finalRect);
			// the box fills the height and keeps its image's shape, so a
			// check box taller than its image draws a bigger box, not a
			// stretched one
			const float boxWidth = BoxWidth(imgSize, finalRect.getHeight());
			dest.setWidth(boxWidth);
			offset += boxWidth;
			r.drawBlend(from, to, w, dest, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}

		Rect desttext(finalRect);
		desttext.m_left += offset + TextSpacing;

		Label::render(desttext, finalClip);
	}

	float Checkbox::BoxWidth(const Size& image, float height)
	{
		if (image.height <= 0.f) return image.width;
		return image.width * height / image.height;
	}

	Size Checkbox::getPreferredSize()
	{
		Size text;
		if (!measureText(text))
			return WindowBase::getPreferredSize();
		Size box;
		if (m_imgUnchecked)
			box = m_imgUnchecked->size();
		// the box is drawn as tall as the window and as wide as that height
		// makes it, so its width is the one at the height asked for
		const float height = (std::max)(std::ceil(box.height), text.height);
		return Size(std::ceil(BoxWidth(box, height)) + TextSpacing + text.width, height);
	}

	void Checkbox::init(xml::node& node)
	{
		Label::init(node);

		xml::node setting = node("Checked");
		if(!setting.empty())
		{
			m_checked = StringToBool(setting.first_child().value());
			syncStateBits();
		}

		xml::node state = node("StateImagery");
		if(!state.empty())
		{
			initTransition(state);
			std::string setname = state["imageset"].value();
			m_imgset = m_system.getWindowManager().loadImageset(setname);
			if(m_imgset)
			{
				const Imageset& set = *m_imgset;
				m_imgChecked = set[state("Checked")["Image"].value()];
				m_imgUnchecked = set[state("Unchecked")["Image"].value()];
				m_imgCheckedHovered = set[state("CheckedHovered")["Image"].value()];
				if (!m_imgCheckedHovered) {
					m_imgCheckedHovered = m_imgChecked;
				}

				m_imgUncheckedHovered = set[state("UncheckedHovered")["Image"].value()];
				if (!m_imgUncheckedHovered) {
					m_imgUncheckedHovered = m_imgUnchecked;
				}

				// a skin without them shows the hovered images while pressed
				m_imgCheckedPushed = set[state("CheckedPushed")["Image"].value()];
				m_imgUncheckedPushed = set[state("UncheckedPushed")["Image"].value()];
			}
		}
	}

	void Checkbox::setChecked(bool check)
	{
		m_checked = check;
		syncStateBits();
		syncVisualState();
		invalidate();
	}
}
