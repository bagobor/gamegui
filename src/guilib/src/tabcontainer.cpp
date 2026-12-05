#include "stdafx.h"
#include "tabcontainer.h"

#include "system.h"
#include "windowmanager.h"
#include "renderer.h"
#include "font.h"
#include "utils.h"
#include "eventtypes.h"

#include "../xml/xml.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace gui
{
	TabContainer::TabContainer(System& sys, const std::string& name) :
		Panel(sys, name)
	{
		m_selectedTextColor = sys.getSchemeColor("selectedTabText", m_foreColor);
		m_ownsHover = true;
	}

	TabContainer::~TabContainer()
	{
	}

	WindowBase* TabContainer::getPage(size_t i) const
	{
		return i < m_children.size() ? m_children[i].get() : nullptr;
	}

	int TabContainer::getSelected() const
	{
		for (size_t i = 0; i < m_children.size(); ++i)
			if (m_children[i].get() == m_selected)
				return (int)i;
		return -1;
	}

	void TabContainer::setSelected(int i)
	{
		if (m_loading)
			m_wantSelected = i;
		if (i >= 0 && (size_t)i < m_children.size())
			select(m_children[i].get(), false);
	}

	bool TabContainer::selectPage(const std::string& name)
	{
		for (const window_ptr& page : m_children)
		{
			if (page->getName() == name)
			{
				select(page.get(), false);
				return true;
			}
		}
		return false;
	}

	std::string TabContainer::getTabTitle(size_t i) const
	{
		const WindowBase* page = getPage(i);
		if (!page)
			return std::string();
		auto set = m_pageTitles.find(page);
		if (set != m_pageTitles.end())
			return set->second;
		auto it = m_titles.find(page->getName());
		return it != m_titles.end() ? it->second : page->getName();
	}

	void TabContainer::setTabTitle(size_t i, const std::string& title)
	{
		const WindowBase* page = getPage(i);
		if (!page)
			return;
		m_pageTitles[page] = title;
		invalidate();
	}

	void TabContainer::setHeaderHeight(float h)
	{
		m_headerHeight = (std::max)(0.f, h);
		layoutPages();
		invalidate();
	}

	void TabContainer::setTabPadding(float p)
	{
		m_tabPadding = (std::max)(0.f, p);
		invalidate();
	}

	void TabContainer::setPagePadding(float p)
	{
		m_pagePadding = (std::max)(0.f, p);
		layoutPages();
	}

	void TabContainer::setFont(const std::string& font)
	{
		if (font.empty())
			return;
		if (FontPtr f = m_system.getWindowManager().loadFont(font))
		{
			m_font = f;
			invalidate();
		}
	}

	const std::string& TabContainer::getFontName() const
	{
		static const std::string empty;
		return m_font ? m_font->getName() : empty;
	}

	float TabContainer::tabWidth(size_t i) const
	{
		float text = 0.f;
		if (m_font)
			text = std::ceil(m_font->getTextExtent(getTabTitle(i)));
		return text + 2.f * m_tabPadding;
	}

	Rect TabContainer::getTabRect(size_t i) const
	{
		float x = 0.f;
		for (size_t t = 0; t < i && t < m_children.size(); ++t)
			x += tabWidth(t);
		return Rect(point(x, 0.f), Size(tabWidth(i), m_headerHeight));
	}

	int TabContainer::tabAt(const point& pt) const
	{
		if (pt.y < 0.f || pt.y >= m_headerHeight || pt.x < 0.f)
			return -1;
		float x = 0.f;
		for (size_t i = 0; i < m_children.size(); ++i)
		{
			const float w = tabWidth(i);
			if (pt.x < x + w)
				return (int)i;
			x += w;
		}
		return -1;
	}

	int TabContainer::tabUnderCursor() const
	{
		if (!isCursorInside())
			return -1;
		const point pt = transformToWndCoord(m_system.getCursor().getPosition()) - m_area.getPosition();
		return tabAt(pt);
	}

	void TabContainer::layoutPages()
	{
		const Rect area(point(m_pagePadding, m_headerHeight + m_pagePadding),
			Size((std::max)(0.f, m_area.getWidth() - 2.f * m_pagePadding),
				(std::max)(0.f, m_area.getHeight() - m_headerHeight - 2.f * m_pagePadding)));
		for (const window_ptr& page : m_children)
		{
			if (page->getArea() != area)
				page->setArea(area);
			const bool show = page.get() == m_selected;
			if (page->getVisible() != show)
				page->setVisible(show);
		}
	}

	void TabContainer::select(WindowBase* page, bool user)
	{
		if (page == m_selected)
			return;
		WindowBase* old = m_selected;
		m_selected = page;

		// the focus does not stay in a page that is hidden
		if (old)
		{
			for (const WindowBase* w = m_system.getWindowWithFocus(); w; w = w->getParent())
			{
				if (w == old)
				{
					m_system.queryInputFocus(this);
					break;
				}
			}
		}

		layoutPages();
		invalidate();
		if (user)
		{
			EventArgs a;
			a.name = "On_TabChanged";
			callHandler(&a);
			send(events::TabChangedEvent());
		}
	}

	void TabContainer::onChildAdd(window_ptr& node)
	{
		Panel::onChildAdd(node);
		// TreeNode::add can insert the page anywhere, not only at the end
		const auto at = std::find(m_children.begin(), m_children.end(), node);
		const int index = (int)(at - m_children.begin());
		if (!m_selected || (m_loading && index == m_wantSelected))
			m_selected = node.get();
		layoutPages();
		invalidate();
	}

	void TabContainer::onChildRemove(window_ptr& node)
	{
		Panel::onChildRemove(node);
		m_pageTitles.erase(node.get());
		// the page leaves the container's hiding behind
		if (!node->getVisible())
			node->setVisible(true);
		if (node.get() == m_selected)
			m_selected = m_children.empty() ? nullptr : m_children.front().get();
		m_hoverTab = -1;
		m_pressedTab = -1;
		layoutPages();
		invalidate();
	}

	bool TabContainer::onLoad()
	{
		// <Selected> picks among the pages the layout loads; pages
		// added later do not take the selection
		m_wantSelected = -1;
		m_loading = false;
		layoutPages();
		return Panel::onLoad();
	}

	bool TabContainer::onSized(bool update)
	{
		layoutPages();
		return Panel::onSized(update);
	}

	bool TabContainer::onMouseEnter()
	{
		onMouseMove();
		return Panel::onMouseEnter();
	}

	bool TabContainer::onMouseLeave()
	{
		if (m_hoverTab != -1)
		{
			m_hoverTab = -1;
			setStateBits(State::Hovered, false);
			invalidate();
		}
		return Panel::onMouseLeave();
	}

	bool TabContainer::onMouseMove()
	{
		const int tab = tabUnderCursor();
		if (tab != m_hoverTab)
		{
			m_hoverTab = tab;
			setStateBits(State::Hovered, tab >= 0);
			invalidate();
		}
		return Panel::onMouseMove();
	}

	bool TabContainer::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
	{
		// raises On_MouseButton for scripts
		const bool handled = Panel::onMouseButton(btn, state);
		if (btn != EventArgs::Left)
			return handled;
		const int tab = tabUnderCursor();
		if (state == EventArgs::Down)
		{
			m_pressedTab = tab;
			if (tab >= 0)
				m_system.queryCaptureInput(this);
		}
		else if (m_pressedTab >= 0)
		{
			const int pressed = m_pressedTab;
			m_pressedTab = -1;
			m_system.queryCaptureInput(nullptr);
			if (tab == pressed)
				select(m_children[pressed].get(), true);
		}
		invalidate();
		return true;
	}

	bool TabContainer::onCaptureLost()
	{
		if (m_pressedTab >= 0)
		{
			m_pressedTab = -1;
			invalidate();
		}
		return Panel::onCaptureLost();
	}

	bool TabContainer::onNavigate(EventArgs::Keys arrow)
	{
		const int at = getSelected();
		int next = at;
		if (arrow == EventArgs::K_LEFT)
			next = at - 1;
		else if (arrow == EventArgs::K_RIGHT)
			next = at + 1;
		if (next == at || next < 0 || (size_t)next >= m_children.size())
			return false;
		select(m_children[next].get(), true);
		return true;
	}

	bool TabContainer::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		if (Panel::onKeyboardButton(key, state))
			return true;
		bool used = false;
		if (arrowKeyAsStep(key, state, used))
			return used;
		if (m_children.empty())
			return false;
		const int last = (int)m_children.size() - 1;
		int to = -1;
		switch (key)
		{
		case EventArgs::K_LEFT:		to = (std::max)(0, getSelected() - 1); break;
		case EventArgs::K_RIGHT:	to = (std::min)(last, getSelected() + 1); break;
		case EventArgs::K_HOME:		to = 0; break;
		case EventArgs::K_END:		to = last; break;
		default:
			return false;
		}
		if (state == EventArgs::Down)
			select(m_children[to].get(), true);
		return true;
	}

	void TabContainer::render(const Rect& finalRect, const Rect& finalClip)
	{
		// the page area below the row of tabs
		Rect body(finalRect);
		body.m_top += m_headerHeight;
		if (body.getHeight() > 0.f)
			renderFrame(body, finalClip);

		Renderer& r = m_system.getRenderer();
		const int selected = getSelected();
		float x = finalRect.m_left;
		for (size_t i = 0; i < m_children.size(); ++i)
		{
			const float w = tabWidth(i);
			const Rect tab(point(x, finalRect.m_top), Size(w, m_headerHeight));
			x += w;
			const bool isSelected = (int)i == selected;

			const Image* back = isSelected && m_tabSelected ? m_tabSelected : m_tabNormal;
			if (back)
				r.draw(*back, tab, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			const Image* layer = nullptr;
			if ((int)i == m_pressedTab && (int)i == m_hoverTab)
				layer = m_tabPushed ? m_tabPushed : m_tabHovered;
			else if ((int)i == m_hoverTab && m_pressedTab < 0)
				layer = m_tabHovered;
			if (layer)
				r.draw(*layer, tab, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			if (isSelected && m_tabIndicator)
			{
				const float h = m_tabIndicator->size().height;
				const Rect line(point(tab.m_left, tab.m_bottom - h), Size(w, h));
				r.draw(*m_tabIndicator, line, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			}

			if (m_font)
			{
				const std::string title = getTabTitle(i);
				Rect text(tab);
				const float height = m_font->getLineSpacing();
				text.offset(point(0.f, std::floor((tab.getHeight() - height) / 2.f)));
				const Color& color = isSelected ? m_selectedTextColor : m_foreColor;
				m_font->drawText(title, text, 1.f, finalClip, Centred, color, 1.f, 1.f);
			}
		}
	}

	void TabContainer::init(xml::node& node)
	{
		Panel::init(node);

		xml::node font = node("Font");
		if (!font.empty())
			setFont(font.first_child().value());

		xml::node setting = node("HeaderHeight");
		if (!setting.empty())
			m_headerHeight = (std::max)(0.f, (float)atof(setting.first_child().value()));
		setting = node("TabPadding");
		if (!setting.empty())
			m_tabPadding = (std::max)(0.f, (float)atof(setting.first_child().value()));
		setting = node("PagePadding");
		if (!setting.empty())
			m_pagePadding = (std::max)(0.f, (float)atof(setting.first_child().value()));
		setting = node("Selected");
		if (!setting.empty())
			setSelected(atoi(setting.first_child().value()));
		setting = node("SelectedTextColor");
		if (!setting.empty())
			m_selectedTextColor = StringToColor(setting.first_child().value());

		for (xml::node title = node("TabTitle"); !title.empty(); title = title.next_sibling("TabTitle"))
			m_titles[title["page"].value()] = title.first_child().value();

		xml::node imagery = node("TabImagery");
		if (!imagery.empty())
		{
			m_tabImgset = m_system.getWindowManager().loadImageset(imagery["imageset"].value());
			if (m_tabImgset)
			{
				const Imageset& set = *m_tabImgset;
				m_tabNormal = set[imagery("Normal")["Image"].value()];
				m_tabHovered = set[imagery("Hovered")["Image"].value()];
				m_tabPushed = set[imagery("Pushed")["Image"].value()];
				m_tabSelected = set[imagery("Selected")["Image"].value()];
				m_tabIndicator = set[imagery("Indicator")["Image"].value()];
			}
		}
		layoutPages();
	}
}
