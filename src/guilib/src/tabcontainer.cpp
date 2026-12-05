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
	namespace
	{
		// visualState(): (selected + 1) << 11 | (tab lit + 1) << 1 | pushed
		const int MaxLitTab = 1022;
		int StateSelected(int s) { return (s >> 11) - 1; }
		int StateLit(int s) { return ((s >> 1) & 1023) - 1; }
		bool StatePushed(int s) { return (s & 1) != 0; }

		float Mix(float a, float b, float t) { return a + (b - a) * t; }
		Color MixColor(const Color& a, const Color& b, float t)
		{
			return Color(Mix(a.getRed(), b.getRed(), t), Mix(a.getGreen(), b.getGreen(), t),
				Mix(a.getBlue(), b.getBlue(), t), Mix(a.getAlpha(), b.getAlpha(), t));
		}
		// how much of a disabled tab's text shows
		const float DisabledTextAlpha = 0.4f;
	}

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

	bool TabContainer::isTabDisabled(size_t i) const
	{
		const WindowBase* page = getPage(i);
		if (!page)
			return false;
		auto set = m_pageDisabled.find(page);
		if (set != m_pageDisabled.end())
			return set->second;
		return m_disabledNames.count(page->getName()) != 0;
	}

	void TabContainer::setTabDisabled(size_t i, bool disabled)
	{
		const WindowBase* page = getPage(i);
		if (!page)
			return;
		m_pageDisabled[page] = disabled;
		if (disabled && (int)i == m_pressedTab)
		{
			m_pressedTab = -1;
			m_system.queryCaptureInput(nullptr);
		}
		invalidate();
	}

	int TabContainer::nextTab(int from, int step, bool wrap) const
	{
		const int count = (int)m_children.size();
		int at = from;
		for (int tries = 0; tries < count; ++tries)
		{
			at += step;
			if (at < 0 || at >= count)
			{
				if (!wrap)
					return -1;
				at = ((at % count) + count) % count;
			}
			if (!isTabDisabled((size_t)at))
				return at;
		}
		return -1;
	}

	int TabContainer::visualState()
	{
		int lit = m_hoverTab;
		if (lit >= 0 && isTabDisabled((size_t)lit))
			lit = -1;
		// held on one tab and moved to another: neither lights
		if (m_pressedTab >= 0 && lit != m_pressedTab)
			lit = -1;
		if (lit > MaxLitTab)
			lit = -1;
		const bool pushed = lit >= 0 && lit == m_pressedTab;
		return ((getSelected() + 1) << 11) | ((lit + 1) << 1) | (pushed ? 1 : 0);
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
		m_pageDisabled.erase(node.get());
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
			setStateBits(State::Hovered, tab >= 0 && !isTabDisabled((size_t)tab));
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
		int tab = tabUnderCursor();
		if (tab >= 0 && isTabDisabled((size_t)tab))
			tab = -1;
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
		int next = -1;
		if (arrow == EventArgs::K_LEFT)
			next = nextTab(getSelected(), -1, false);
		else if (arrow == EventArgs::K_RIGHT)
			next = nextTab(getSelected(), 1, false);
		if (next < 0)
			return false;
		select(m_children[next].get(), true);
		return true;
	}

	bool TabContainer::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		if (Panel::onKeyboardButton(key, state))
			return true;
		if (cycleKey(key, state))
			return true;
		bool used = false;
		if (arrowKeyAsStep(key, state, used))
			return used;
		if (m_children.empty())
			return false;
		const int count = (int)m_children.size();
		int to = -1;
		switch (key)
		{
		case EventArgs::K_LEFT:		to = nextTab(getSelected(), -1, false); break;
		case EventArgs::K_RIGHT:	to = nextTab(getSelected(), 1, false); break;
		case EventArgs::K_HOME:		to = nextTab(-1, 1, false); break;
		case EventArgs::K_END:		to = nextTab(count, -1, false); break;
		default:
			return false;
		}
		// at the end of the row the key is still the container's
		if (state == EventArgs::Down && to >= 0)
			select(m_children[to].get(), true);
		return true;
	}

	bool TabContainer::onUnusedKey(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		// a key the focused window inside a page had no use for
		return cycleKey(key, state) || Panel::onUnusedKey(key, state);
	}

	bool TabContainer::cycleKey(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		const size_t keys = m_system.GetSystemKeys();
		if (key != EventArgs::K_TAB || !(keys & (CONTROL | RCONTROL)))
			return false;
		if (state != EventArgs::Down)
			return true;
		const int step = (keys & (SHIFT | RSHIFT)) ? -1 : 1;
		const int to = nextTab(getSelected(), step, true);
		if (to >= 0)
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

		// the row eases from one look to the next: the old state under the
		// new one, the new one `weight` opaque
		Renderer& r = m_system.getRenderer();
		const int from = shownFrom();
		const int to = shownTo();
		const float weight = shownWeight();
		const auto backImage = [&](int i, int st) {
			return i == StateSelected(st) && m_tabSelected ? m_tabSelected : m_tabNormal;
		};
		const auto layerImage = [&](int i, int st) -> const Image* {
			if (i != StateLit(st))
				return nullptr;
			return StatePushed(st) && m_tabPushed ? m_tabPushed : m_tabHovered;
		};

		Rect indicatorFrom, indicatorTo;
		float x = finalRect.m_left;
		for (size_t t = 0; t < m_children.size(); ++t)
		{
			const int i = (int)t;
			const float w = tabWidth(t);
			const Rect tab(point(x, finalRect.m_top), Size(w, m_headerHeight));
			x += w;
			if (i == StateSelected(from))
				indicatorFrom = tab;
			if (i == StateSelected(to))
				indicatorTo = tab;

			r.drawBlend(backImage(i, from), backImage(i, to), weight, tab, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			r.drawBlend(layerImage(i, from), layerImage(i, to), weight, tab, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);

			if (m_font)
			{
				const std::string title = getTabTitle(t);
				Rect text(tab);
				const float height = m_font->getLineSpacing();
				text.offset(point(0.f, std::floor((tab.getHeight() - height) / 2.f)));
				const float selected = Mix(i == StateSelected(from) ? 1.f : 0.f, i == StateSelected(to) ? 1.f : 0.f, weight);
				Color color = MixColor(m_foreColor, m_selectedTextColor, selected);
				if (isTabDisabled(t))
					color.setAlpha(color.getAlpha() * DisabledTextAlpha);
				m_font->drawText(title, text, 1.f, finalClip, Centred, color, 1.f, 1.f);
			}
		}

		// the indicator slides from the old tab to the new one; with no
		// tab on one side it fades
		if (m_tabIndicator)
		{
			const float h = m_tabIndicator->size().height;
			const bool hasFrom = StateSelected(from) >= 0 && indicatorFrom.getWidth() > 0.f;
			const bool hasTo = StateSelected(to) >= 0 && indicatorTo.getWidth() > 0.f;
			if (hasFrom && hasTo)
			{
				const float left = Mix(indicatorFrom.m_left, indicatorTo.m_left, weight);
				const float right = Mix(indicatorFrom.m_right, indicatorTo.m_right, weight);
				const Rect line(point(left, indicatorTo.m_bottom - h), Size(right - left, h));
				r.draw(*m_tabIndicator, line, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			}
			else if (hasFrom || hasTo)
			{
				const Rect& tab = hasTo ? indicatorTo : indicatorFrom;
				const Rect line(point(tab.m_left, tab.m_bottom - h), Size(tab.getWidth(), h));
				r.drawBlend(hasFrom ? m_tabIndicator : nullptr, hasTo ? m_tabIndicator : nullptr, weight,
					line, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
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
		for (xml::node off = node("TabDisabled"); !off.empty(); off = off.next_sibling("TabDisabled"))
		{
			const std::string page = off["page"].value();
			const std::string value = off.first_child().value();
			// <TabDisabled page="x"/> or <TabDisabled page="x">true</TabDisabled>
			if (value.empty() || StringToBool(value))
				m_disabledNames.insert(page);
			else
				m_disabledNames.erase(page);
		}

		xml::node imagery = node("TabImagery");
		if (!imagery.empty())
		{
			initTransition(imagery);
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
