#include "stdafx.h"
#include "radiobutton.h"

#include "system.h"

#include "../xml/xml.h"

#include <algorithm>

namespace gui
{
	RadioButton::RadioButton(System& sys, const std::string& name) :
		Checkbox(sys, name)
	{
	}

	RadioButton::~RadioButton()
	{
	}

	void RadioButton::setGroup(const std::string& group)
	{
		m_group = group;
		// joining a group that already has a checked button: keep that one
		if (m_checked)
		{
			RadioButton* other = nullptr;
			for (RadioButton* b : groupButtons())
				if (b != this && b->isChecked())
					other = b;
			if (other)
				Checkbox::setChecked(false);
		}
	}

	std::vector<RadioButton*> RadioButton::groupButtons() const
	{
		std::vector<RadioButton*> out;
		const WindowBase* parent = getParent();
		if (!parent)
		{
			out.push_back(const_cast<RadioButton*>(this));
			return out;
		}
		for (const window_ptr& child : parent->getChildren())
		{
			RadioButton* b = dynamic_cast<RadioButton*>(child.get());
			if (b && b->m_group == m_group)
				out.push_back(b);
		}
		return out;
	}

	RadioButton* RadioButton::checkedInGroup() const
	{
		for (RadioButton* b : groupButtons())
			if (b->isChecked())
				return b;
		return nullptr;
	}

	void RadioButton::uncheckOthers()
	{
		for (RadioButton* b : groupButtons())
			if (b != this && b->isChecked())
				b->Checkbox::setChecked(false);
	}

	void RadioButton::setChecked(bool check)
	{
		if (check)
			uncheckOthers();
		Checkbox::setChecked(check);
	}

	void RadioButton::activate()
	{
		if (m_checked)
		{
			syncStateBits();
			return;
		}
		uncheckOthers();
		m_checked = true;
		// before the handler: it reads the state the buttons are in now
		syncStateBits();
		notifyStateChanged();
	}

	bool RadioButton::checkSibling(int step, bool wrap)
	{
		std::vector<RadioButton*> group = groupButtons();
		const auto self = std::find(group.begin(), group.end(), this);
		if (self == group.end())
			return false;
		const int count = (int)group.size();
		int at = (int)(self - group.begin());
		// skip buttons that take no input: hidden or disabled
		for (int tries = 1; tries < count; ++tries)
		{
			at += step;
			if (at < 0 || at >= count)
			{
				if (!wrap)
					return false;
				at = (at + count) % count;
			}
			RadioButton* next = group[at];
			if (!next->getVisible() || !next->isEnabled())
				continue;
			next->setInputFocus(true);
			next->activate();
			next->invalidate();
			return true;
		}
		return false;
	}

	bool RadioButton::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		// where the arrows move the focus, they move it through the group
		bool used = false;
		if (arrowKeyAsStep(key, state, used))
			return used;
		switch (key)
		{
		case EventArgs::K_LEFT:
		case EventArgs::K_UP:
			if (state == EventArgs::Down)
				checkSibling(-1, true);
			return true;
		case EventArgs::K_RIGHT:
		case EventArgs::K_DOWN:
			if (state == EventArgs::Down)
				checkSibling(1, true);
			return true;
		default:
			break;
		}
		return Checkbox::onKeyboardButton(key, state);
	}

	bool RadioButton::onNavigate(EventArgs::Keys arrow)
	{
		switch (arrow)
		{
		case EventArgs::K_LEFT:
		case EventArgs::K_UP:
			return checkSibling(-1, false);
		case EventArgs::K_RIGHT:
		case EventArgs::K_DOWN:
			return checkSibling(1, false);
		default:
			return false;
		}
	}

	bool RadioButton::onLoad()
	{
		// a layout that checks two buttons of a group keeps the last one
		if (m_checked)
			uncheckOthers();
		return Checkbox::onLoad();
	}

	void RadioButton::init(xml::node& node)
	{
		Checkbox::init(node);

		xml::node group = node("Group");
		if (!group.empty())
			setGroup(group.first_child().value());
	}
}
