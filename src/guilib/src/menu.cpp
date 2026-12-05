#include "stdafx.h"
#include "menu.h"

#include "system.h"
#include "windowmanager.h"
#include "renderer.h"
#include "font.h"

#include "../xml/xml.h"


namespace gui
{
	namespace
	{
		struct itemfinder
		{
			std::string txt;
			explicit itemfinder(const std::string& t) : txt(t) {}

			bool operator()(const MenuItem& item)
			{
				return (item.text == txt);
			}
		};

	}

Menu::Menu(System& sys, const std::string& name) :
	Panel(sys, name),
	m_selImg(nullptr),
	m_selected((size_t)-1),
	m_first(0),
	m_arrowPressed(false),
	m_arrowLastPress(false),
	m_fadein(0.f),
	m_fadeout(0.f),
	m_itemHeight(16.f),
	m_maxWidth(512.f),
	m_minWidth(48.f),
	m_margin(1.f),
	m_rightPadding(0.f)
{
	m_items.reserve(32);
	m_actualWidth = m_minWidth;
}

Menu::~Menu(void)
{
	m_items.clear();
}

void Menu::rise()
{
	if (getDisableRise() || !m_parent) return;
	children_t& children = m_parent->getChildren();
	auto temp = ptr();
	child_iter it = std::find(children.begin(), children.end(), temp);
	if (it == children.end()) return;	
	children.erase(it);
	children.push_back(temp);
}

void Menu::setFont(const std::string& font)
{
	invalidate();
	if (font.empty()) {
		m_font.reset();
		return;
	}

	m_font = m_system.getWindowManager().loadFont(font);
}

void Menu::reset(void)
{
	m_system.setContextMenuState(false);
	setVisible(false);
	setStateBits(State::Open, false);
	m_arrowPressed = m_arrowLastPress = false;
}

void Menu::show(point& pt)
{
	m_area.setPosition(m_system.getCursor().getPosition() - pt);
	rise();
	m_system.setContextMenuState(true);
	setVisible(true);
	setStateBits(State::Open, true);
}

void Menu::render(const Rect& finalRect, const Rect& finalClip)
{
	Panel::render(finalRect, finalClip);
	point left = finalRect.getPosition();
	
	Rect itemrect(left, Size(m_actualWidth, m_itemHeight));	
	Rect iconrect(left, Size(m_itemHeight, m_itemHeight));
	
	Renderer& r = m_system.getRenderer();
	const float step = getRowHeight();
	// only the items the area has room for, from the first one scrolled to
	const size_t first = firstShown();
	const size_t last = (std::min)(m_items.size(), first + getVisibleRows());
	// A row with a scroll arrow ends its text before the arrow.
	const bool arrowUp = first > 0, arrowDown = last < m_items.size();
	const float arrowLeft = finalRect.getWidth() - m_itemHeight - m_margin;
	// one row with both arrows: the up arrow goes left of the down one
	const bool sideBySide = arrowUp && arrowDown && last - first == 1;
	const float upLeft = sideBySide ? arrowLeft - m_itemHeight : arrowLeft;
	const Rect textClip = finalClip.getIntersection(
		Rect(left.x, finalRect.m_top, left.x + upLeft, finalRect.m_bottom));

	// The selection and icons first, then every item's text effects, then
	// the text: drawn item by item, an item's glow could cover its
	// neighbour's text.
	float h = 0.f;
	for (size_t index = first; index < last; ++index, h += step)
	{
		const MenuItem& item = m_items[index];
		if(index == m_selected && m_selImg)
		{
			Rect rc(0.f, h, finalRect.getWidth(), h + 2 * m_margin + m_itemHeight);
			rc.offset(finalRect.getPosition());
			r.draw(*m_selImg, rc, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}

		if(item.icon)
		{
			iconrect.setPosition(point(m_margin, h + m_margin));
			iconrect.offset(left);
			r.draw(*item.icon, iconrect, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
		}
	}

	const TextEffects* effects = textEffects();
	for (int pass = effects ? 0 : 1; pass < 2; ++pass)
	{
		h = 0.f;
		for (size_t index = first; index < last; ++index, h += step)
		{
			const MenuItem& item = m_items[index];
			const ColorRect colour(index == m_selected ? item.selcol : item.col);
			itemrect.setPosition(point(3 * m_margin + m_itemHeight, h + m_margin));
			itemrect.offset(left);
			const bool arrowRow = (arrowUp && index == first) || (arrowDown && index + 1 == last);
			const Rect& clip = arrowRow ? textClip : finalClip;
			if (pass == 0)
				m_font->drawTextEffects(item.text, itemrect, 1.0f, clip, LeftAligned, colour, 1.f, 1.f, effects);
			else
				m_font->drawText(item.text, itemrect, 1.0f, clip, LeftAligned, colour, 1.f, 1.f);
		}
	}

	// A scrolled menu marks the side that has more: an arrow at the top
	// right when items lie above, at the bottom right when items lie below,
	// in the items' text colour.
	if (arrowUp || arrowDown)
	{
		const float width = finalRect.getWidth();
		if (arrowUp)
		{
			const ColorRect colour(m_items[first].col);
			Rect up(upLeft, m_margin, upLeft + m_itemHeight, m_margin + m_itemHeight);
			up.offset(left);
			m_font->drawText("\xE2\x96\xB2", up, 1.0f, finalClip, Centred, colour, 1.f, 1.f);	// U+25B2
		}
		if (arrowDown)
		{
			const ColorRect colour(m_items[last - 1].col);
			const float y = (float)(last - first - 1) * step + m_margin;
			Rect down(arrowLeft, y, width - m_margin, y + m_itemHeight);
			down.offset(left);
			m_font->drawText("\xE2\x96\xBC", down, 1.0f, finalClip, Centred, colour, 1.f, 1.f);	// U+25BC
		}
	}
}

size_t Menu::getVisibleRows() const
{
	const size_t count = m_items.size();
	const float step = getRowHeight();
	if (step <= 0.f || m_area.getHeight() >= step * (float)count - 0.5f)
		return count;
	return (std::max)((size_t)1, (size_t)(m_area.getHeight() / step));
}

size_t Menu::lastScroll() const
{
	const size_t count = m_items.size();
	const size_t rows = getVisibleRows();
	return count > rows ? count - rows : 0;
}

size_t Menu::firstShown() const
{
	// a script may have made the area taller since the menu scrolled
	return (std::min)(m_first, lastScroll());
}

void Menu::setScroll(size_t first)
{
	first = (std::min)(first, lastScroll());
	if (first != m_first)
	{
		m_first = first;
		invalidate();
	}
}

void Menu::showSelected()
{
	if (m_selected >= m_items.size())
		return;
	const size_t rows = getVisibleRows();
	const size_t first = firstShown();
	if (m_selected < first)
		setScroll(m_selected);
	else if (m_selected >= first + rows)
		setScroll(m_selected + 1 - rows);
}

int Menu::arrowAt(const point& pt) const
{
	// the arrow's cell: the right end of the first or last row shown, a
	// margin wider than the arrow drawn
	const float step = getRowHeight();
	const float downLeft = m_area.getWidth() - m_itemHeight - 2 * m_margin;
	if (step <= 0.f || pt.x < downLeft - m_itemHeight || pt.y < 0.f)
		return 0;
	const size_t row = (size_t)(pt.y / step);
	const size_t rows = getVisibleRows();
	const size_t first = firstShown();
	const bool up = row == 0 && first > 0;
	const bool down = row + 1 == rows && first + rows < m_items.size();
	// one row with both arrows has them side by side, the up one on the left
	// (split where render draws them)
	if (up && down)
		return pt.x < downLeft + m_margin ? -1 : 1;
	if (pt.x < downLeft)
		return 0;
	return up ? -1 : (down ? 1 : 0);
}

bool Menu::pressArrow()
{
	point pt = transformToWndCoord(m_system.getCursor().getPosition());
	pt -= m_area.getPosition();
	const int side = arrowAt(pt);
	if (!side)
		return false;
	m_arrowPressed = m_arrowLastPress = true;
	const size_t first = firstShown();
	setScroll(side > 0 ? first + 3 : (first > 3 ? first - 3 : 0));
	onMouseMove();
	return true;
}

bool Menu::onMouseDouble(EventArgs::MouseButtons btn)
{
	// A host with double clicks of its own sends the second press as a
	// double click alone. After a press on an arrow it is another press
	// there: it scrolls again if the arrow is still there, and its release
	// chooses nothing. System's own double click follows a press already
	// routed here, which has done all that.
	if (btn == EventArgs::Left && m_arrowLastPress)
	{
		if (!m_arrowPressed && !pressArrow())
			m_arrowPressed = true;
		return true;
	}
	return Panel::onMouseDouble(btn);
}

bool Menu::onMouseWheel(int delta)
{
	// A menu that shows all its items leaves the wheel to its script and
	// the windows round it.
	if (delta == 0 || lastScroll() == 0)
		return Panel::onMouseWheel(delta);
	// three items a turn of the wheel, as an edit box scrolls three lines;
	// only the sign counts, since hosts scale the delta differently (120 a
	// notch on Windows). Turned towards the user (negative), it goes down.
	const size_t first = firstShown();
	if (delta < 0)
		setScroll(first + 3);
	else
		setScroll(first > 3 ? first - 3 : 0);
	// the cursor now points at another item
	onMouseMove();
	return true;
}

void Menu::addItem(MenuItem item)
{
	invalidate();
	std::string& s = item.text;
	float w = m_font->getTextExtent(s);
	w = std::min(std::max(w, m_minWidth), m_maxWidth);	
	m_actualWidth = m_actualWidth > w ? m_actualWidth : w;

	m_area.setWidth(4 * m_margin + m_actualWidth + m_itemHeight + m_rightPadding);
	m_area.setHeight(m_area.getHeight() + 2 * m_margin + m_itemHeight);

	m_items.push_back(item);
}

MenuItem* Menu::getItem(std::string text)
{
	MenuItemVector::iterator i = std::find_if(m_items.begin(), m_items.end(), itemfinder(text));
	// the caller (a script) may change the item it gets
	invalidate();
	if(i != m_items.end())
		return &(*i);
	return nullptr;
}

MenuItem* Menu::getItem(size_t id)
{
	// the caller (a script) may change the item it gets
	invalidate();
	if(id < m_items.size())
		return &m_items[id];
	return nullptr;
}

void Menu::clear()
{
	invalidate();
	m_selected = (size_t)-1;
	m_first = 0;
	m_arrowPressed = m_arrowLastPress = false;
	m_items.clear();
	m_area.setHeight(0.f);
	// the next items set the width again
	m_actualWidth = m_minWidth;
}

void Menu::init(xml::node& node)
{
	Panel::init(node);

	xml::node setting = node("Font");
	if(!setting.empty())
	{
		m_font = m_system.getWindowManager().loadFont(setting.first_child().value());
	}
	setting = node("MinWidth");
	if(!setting.empty())
	{
		m_minWidth = (float)atof(setting.first_child().value());
	}
	setting = node("MaxWidth");
	if(!setting.empty())
	{
		m_maxWidth = (float)atof(setting.first_child().value());
	}
	setting = node("Margin");
	if(!setting.empty())
	{
		m_margin = (float)atof(setting.first_child().value());
	}
	setting = node("RightPadding");
	if(!setting.empty())
	{
		m_rightPadding = (float)atof(setting.first_child().value());
	}
	setting = node("ItemHeight");
	if(!setting.empty())
	{
		m_itemHeight = (float)atof(setting.first_child().value());
	}

	xml::node frame = node("SelectImagery");
	if(!frame.empty())
	{
		m_imgset = m_system.getWindowManager().loadImageset(frame["imageset"].value());
		if(m_imgset)
		{
			const Imageset& set = *m_imgset;
			m_selImg = set[frame["Image"].value()];
		}
	}
}

bool Menu::onMouseEnter(void)
{
	m_selected = (size_t)-1;
	onMouseMove();
	return true;
}

bool Menu::onMouseLeave(void)
{
	invalidate();
	m_arrowPressed = m_arrowLastPress = false;
	m_selected = (size_t)-1;
	return true;
}

bool Menu::onMouseMove(void)
{
	point pt = transformToWndCoord(m_system.getCursor().getPosition());
	pt -= m_area.getPosition();
	
	const float row = pt.y / getRowHeight();
	// a scroll arrow is not its row's item
	m_selected = pt.y < 0.f || row >= (float)getVisibleRows() || arrowAt(pt) != 0
		? (size_t)-1 : firstShown() + (size_t)row;
	if(m_selected >= m_items.size())
		m_selected = (size_t)-1;

	invalidate();
	return true;
}

bool Menu::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
{
	// a press on a scroll arrow scrolls three items that way, as the wheel does
	if (btn == EventArgs::Left && state == EventArgs::Down)
	{
		// a release missed outside the menu must not eat this press's
		m_arrowPressed = m_arrowLastPress = false;
		if (pressArrow())
			return true;
	}
	// The release that ends a press on an arrow chooses nothing, though
	// the scroll has put an item under the cursor.
	if (btn == EventArgs::Left && state == EventArgs::Up && m_arrowPressed)
	{
		m_arrowPressed = false;
		return true;
	}
	return choose(btn, state);
}

bool Menu::choose(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
{
	if(m_selected < m_items.size())
	{
		MenuEventArgs m;
		m.name = "On_MenuClicked";
		m.mbutton = btn;
		m.mstate = state;
		m.id = (unsigned int)m_selected;
		callHandler(&m);
		return m.handled;
	}
	return true;
}

// The keys of an open menu: Up and Down go round its items, Home and End
// to the first and last, Return and Space choose as a click does, Escape
// closes it. The system offers them to the menu before the focused window.
bool Menu::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
{
	const size_t count = m_items.size();
	const bool down = state == EventArgs::Down;
	const bool none = m_selected >= count;
	switch (key)
	{
	case EventArgs::K_ESCAPE:
		if (down)
			reset();
		return true;
	case EventArgs::K_UP:
		if (down && count)
			m_selected = none || m_selected == 0 ? count - 1 : m_selected - 1;
		break;
	case EventArgs::K_DOWN:
		if (down && count)
			m_selected = none || m_selected + 1 >= count ? 0 : m_selected + 1;
		break;
	case EventArgs::K_HOME:
		if (down && count)
			m_selected = 0;
		break;
	case EventArgs::K_END:
		if (down && count)
			m_selected = count - 1;
		break;
	case EventArgs::K_RETURN:
	case EventArgs::K_EXECUTE:
	case EventArgs::K_SPACE:
		if (none)
			return false;
		// the press and the release, as a click on the item sends them, but
		// past the scroll arrows: the key means the item it selected, not
		// whatever the cursor rests on. A key press ends what an earlier
		// press on an arrow began, as a mouse press does.
		if (down)
			m_arrowPressed = m_arrowLastPress = false;
		choose(EventArgs::Left, state);
		return true;
	default:
		return false;
	}
	// the release changes nothing: a script's scroll since the press stays
	if (down)
		showSelected();
	invalidate();
	return true;
}

}
