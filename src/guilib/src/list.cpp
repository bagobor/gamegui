#include "stdafx.h"

#include "list.h"

#include "system.h"
#include "windowmanager.h"
#include "renderer.h"
#include "font.h"
#include "utils.h"
#include "label.h"
#include "eventtypes.h"
#include "scrollpane.h"

namespace gui
{
	namespace detail
	{
		struct HitTestTask
		{
			point pt;
			HitTestTask(point p) : pt(p) {}
			bool operator () (window_ptr w) { return w ? w->getArea().isPointInRect(pt) : false; }
			bool operator () (CategorizedList::CategoryPtr cat) { return cat ? cat->clickable.isPointInRect(pt) : false; }
		};
	}

	struct VisibleTask
	{
		bool visible;
		VisibleTask(bool v) : visible(v) {}
		void operator () (window_ptr w) { if (w) w->setVisible(visible); }
	};

	struct HeightCalcTask
	{
		float& height;
		HeightCalcTask(float& h) : height(h) {}
		void operator () (window_ptr w) { if (w) height += w->getArea().getHeight(); }
	};

	BaseList::BaseList(System& sys, const std::string& name) 
	: Panel(sys, name)
	, m_drawpanel(false)
	, m_columns(1)
	, m_colWidth(100.f)
	, m_borders(0.f, 0.f, 0.f, 0.f)
	{
	}

	BaseList::~BaseList(void)
	{
	}

	bool BaseList::onLoad(void)
	{
		layoutItems();
		return WindowBase::onLoad();
	}

	void BaseList::clear()
	{
		// remove() detaches each child and tells onChildRemove, so a ListBox
		// drops its selection; the list is laid out once, at the end
		const bool suspended = m_suspended;
		m_suspended = true;
		const children_t children(m_children);
		for(auto i = children.rbegin(); i != children.rend(); ++i)
			remove(*i);
		m_suspended = suspended;
		layoutItems();
		invalidate();
	}

	void BaseList::onChildAdd(window_ptr& node)
	{
		layoutItems();
		Panel::onChildAdd(node);
	}

	void BaseList::onChildRemove(window_ptr& node)
	{	
		layoutItems();
		Panel::onChildRemove(node);
	}

	bool BaseList::onResumeLayout(void)
	{
		layoutItems();
		return WindowBase::onResumeLayout();
	}

	void BaseList::layoutItems()
	{
		if(m_suspended)
			return;

		invalidate();
		Size sz(m_area.getWidth(), m_borders.m_top);
		child_iter i = m_children.begin();
		child_iter end = m_children.end();
		while(i != end)
		{
			float height = 0.f;
			float width = m_borders.m_left;
			for(unsigned int col = 0; col < m_columns; col++)
			{
				if(i == end)
					break;
				Size child((*i)->getSize());
				(*i)->setPosition(point(m_borders.m_left + col * m_colWidth, sz.height));
				height = height > child.height ? height : child.height;
				width += child.width;
				++i;
			}
			
			sz.height += height;
			float widthWithBorders = width + m_borders.m_right;
			sz.width = widthWithBorders > sz.width ? widthWithBorders : sz.width;
		}
		sz.height += m_borders.m_bottom;
		setSize(sz);
	}

	void BaseList::render(const Rect& finalRect, const Rect& finalClip)
	{
		if(m_drawpanel)
			renderFrame(finalRect, finalClip);
	}

	void BaseList::init(xml::node& node)
	{
		Panel::init(node);

		xml::node setting = node("HasFrame");
		if(!setting.empty())
		{
			m_drawpanel = StringToBool(setting.first_child().value());
		}
		setting = node("Columns");
		if(!setting.empty())
		{
			m_columns = (unsigned int)atoi(setting.first_child().value());
			if(!m_columns)
				m_columns = 1;
		}
		setting = node("ColumnWidth");
		if(!setting.empty())
		{
			m_colWidth = (float)atof(setting.first_child().value());
		}
		setting = node("Borders");
		if(!setting.empty())
		{
			m_borders = StringToRect(setting.first_child().value());
		}
	}

	ListBox::ListBox(System& sys, const std::string& name) 
	: BaseList(sys, name)
	, m_selection(nullptr)
	{
	}

	ListBox::~ListBox(void)
	{
	}

	void ListBox::addItem(const std::string& name)
	{
		if(m_font && !name.empty())
		{
			float w = m_area.getWidth() - m_borders.m_left - m_borders.m_right;
			float h = m_font->getLineSpacing();
			
			std::shared_ptr<Label> st = std::make_shared<Label>(m_system);
			st->setSize(Size(w, h));

			add(st);
			st->setFont(m_font);
			st->setText(name);
			st->setIgnoreInputEvents(true);
			st->setAlwaysOnTop(true);
			st->setVisible(true);
		}
	}

	Label* ListBox::getSelectedItem() const
	{
		return m_selectedItem ? static_cast<Label*>(m_selectedItem.get()) : nullptr;
	}

	void ListBox::render(const Rect& finalRect, const Rect& finalClip)
	{
		BaseList::render(finalRect, finalClip);

		if(m_selection && m_selectedItem)
		{
			// across the list, whatever width the item was made with
			Rect rc(m_selectedItem->getArea());
			rc.m_left = m_borders.m_left;
			rc.m_right = (std::max)(finalRect.getWidth() - m_borders.m_right, rc.m_left);
			rc.offset(finalRect.getPosition());

			Renderer& r = m_system.getRenderer();
			// a shaped selection is one piece: tiled, each tile would get its own corners
			const ImageOps horz = m_selection->hasFieldLayers() ? ImageOps::Stretch : ImageOps::Tile;
			r.draw(*m_selection, rc, 1.f, finalClip, m_backColor, horz, ImageOps::Stretch);
		}
	}

	// The item under the cursor is the selected one. A list that has the
	// keyboard focus keeps its selection when the cursor leaves it, for
	// the arrows to go on from.
	bool ListBox::onMouseEnter(void)
	{
		if (hasInputFocus())
			return true;
		m_selectedItem = nullptr;
		invalidate();
		return true;
	}

	bool ListBox::onMouseLeave(void)
	{
		if (hasInputFocus())
			return true;
		m_selectedItem = nullptr;
		invalidate();
		return true;
	}

	int ListBox::getSelectedIndex() const
	{
		if (!m_selectedItem)
			return -1;
		children_t::const_iterator i = std::find(m_children.begin(), m_children.end(), m_selectedItem);
		return i != m_children.end() ? (int)(i - m_children.begin()) : -1;
	}

	void ListBox::setSelectedIndex(int index)
	{
		window_ptr item;
		if (index >= 0 && index < (int)m_children.size())
			item = m_children[index];
		if (item != m_selectedItem)
		{
			m_selectedItem = item;
			invalidate();
		}
		// a list in a scroll pane keeps the selection in sight
		if (item)
		{
			if (ScrollPane* pane = dynamic_cast<ScrollPane*>(getParentConst()))
			{
				if (pane->getTarget() == this)
					pane->showRect(item->getArea());
			}
		}
	}

	bool ListBox::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		if (BaseList::onKeyboardButton(key, state))
			return true;
		// where the arrows move the focus, one past the list's end does
		bool used = false;
		if (arrowKeyAsStep(key, state, used))
			return used;
		return keySelect(key, state);
	}

	// A pad's step moves the selection while there is an item that way;
	// from the last one the step moves the focus on.
	bool ListBox::onNavigate(EventArgs::Keys arrow)
	{
		if ((arrow == EventArgs::K_LEFT || arrow == EventArgs::K_RIGHT) && m_columns < 2)
			return false;
		const int before = getSelectedIndex();
		keySelect(arrow, EventArgs::Down);
		keySelect(arrow, EventArgs::Up);
		return getSelectedIndex() != before;
	}

	bool ListBox::keySelect(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		const int count = (int)m_children.size();
		const int columns = (int)m_columns;
		const int now = getSelectedIndex();
		int to = now;
		switch (key)
		{
		case EventArgs::K_UP:		to = now < 0 ? count - 1 : now - columns; break;
		case EventArgs::K_DOWN:		to = now < 0 ? 0 : now + columns; break;
		case EventArgs::K_LEFT:
		case EventArgs::K_RIGHT:
			// across the rows of a list of several columns only
			if (columns < 2)
				return false;
			to = now < 0 ? 0 : now + (key == EventArgs::K_LEFT ? -1 : 1);
			break;
		case EventArgs::K_HOME:		to = 0; break;
		case EventArgs::K_END:		to = count - 1; break;
		case EventArgs::K_PRIOR:
		case EventArgs::K_NEXT:
			{
				// a page is what the pane around the list shows of it;
				// a list shown whole goes to its end
				int rows = count;
				ScrollPane* pane = dynamic_cast<ScrollPane*>(getParentConst());
				const float row = m_selectedItem ? m_selectedItem->getSize().height
					: (count ? m_children[0]->getSize().height : 0.f);
				if (pane && pane->getTarget() == this && row > 0.f)
					rows = (std::max)(1, (int)(pane->getSize().height / row) - 1);
				const int step = rows * columns;
				if (now < 0)
					to = key == EventArgs::K_PRIOR ? 0 : (std::min)(step, count - 1);
				else
					to = key == EventArgs::K_PRIOR ? now - step : now + step;
			}
			break;
		case EventArgs::K_RETURN:
		case EventArgs::K_EXECUTE:
		case EventArgs::K_SPACE:
			if (!m_selectedItem)
				return false;
			if (state == EventArgs::Up)
				clickSelected(EventArgs::Left);
			return true;
		default:
			return false;
		}
		if (state == EventArgs::Down && count > 0)
		{
			// past either end the selection stops at it; a step of several
			// columns that would leave the list stays where it is
			if (key == EventArgs::K_UP || key == EventArgs::K_DOWN)
			{
				if (to < 0 || to >= count)
					to = now;
			}
			to = (std::min)((std::max)(to, 0), count - 1);
			setSelectedIndex(to);
		}
		return true;
	}

	void ListBox::clickSelected(EventArgs::MouseButtons btn)
	{
		MouseEventArgs m;
		m.name = "On_Clicked";
		m.mbutton = btn;
		m.mstate = EventArgs::Up;
		callHandler(&m);
		send(events::ClickEvent());
	}

	bool ListBox::onMouseMove(void)
	{
		point pt = transformToWndCoord(m_system.getCursor().getPosition()) - m_area.getPosition();
		child_iter i = std::find_if(m_children.begin(), m_children.end(), detail::HitTestTask(pt));
		if(i != m_children.end())
		{
			if(m_selectedItem == *i)
				return true;
			m_selectedItem = *i;
		}
		else
		{
			// shouldn't be here
			m_selectedItem = nullptr;
		}
		invalidate();
		return true;
	}

	bool ListBox::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
	{
		if(state == EventArgs::Up)
		{
			// the item under the cursor is the selected one at this point
			clickSelected(btn);
		}
		return true;
	}

	void ListBox::onChildRemove(window_ptr& node)
	{
		if(m_selectedItem == node)
			m_selectedItem = nullptr;
		BaseList::onChildRemove(node);
	}

	void ListBox::init(xml::node& node)
	{
		BaseList::init(node);

		xml::node setting = node("Font");
		if(!setting.empty())
		{
			m_font = m_system.getWindowManager().loadFont(setting.first_child().value());
		}
		
		xml::node frame = node("SelectImagery");
		if(!frame.empty())
		{
			m_listImgset = m_system.getWindowManager().loadImageset(frame["imageset"].value());
			if(m_listImgset)
			{
				const Imageset& set = *m_listImgset;
				m_selection = set[frame["Image"].value()];
			}
		}
	}

	CategorizedList::CategorizedList(System& sys, const std::string& name) 
	: BaseList(sys, name)
	, m_indent(0.f)
	, m_folded(nullptr)
	, m_unfolded(nullptr)
	{
	}

	CategorizedList::~CategorizedList(void)
	{
	}

	// Categories place their items themselves; only the layout is told.
	void CategorizedList::onChildAdd(window_ptr& node)
	{
		Panel::onChildAdd(node);
	}

	void CategorizedList::onChildRemove(window_ptr& node)
	{
		Panel::onChildRemove(node);
	}

	void CategorizedList::layoutItems()
	{
		invalidate();

		if(!m_font)
			return;

		float pos = 0.f;
		CategoriesIter i = m_categories.begin();
		CategoriesIter end = m_categories.end();
		while(i != end)
		{
			CategoryPtr p = *i;
			float size = m_font->getLineSpacing();
			p->clickable.m_left = 0.f;
			p->clickable.m_right = m_area.getWidth();
			p->clickable.m_top = pos;
			p->clickable.m_bottom = pos + size;

			if(!p->collapsed)
			{
				size += p->calcHeight();
			}
			p->area.m_top = pos;
			p->area.m_left = m_indent;
			p->area.setSize(Size(m_area.getWidth(), size));

			p->layoutChildren();

			pos += size;

			++i;
		}
		setSize(Size(m_area.getWidth(), pos));
	}

	void CategorizedList::render(const Rect& finalRect, const Rect& finalClip)
	{
		BaseList::render(finalRect, finalClip);

		if(m_font)
		{
			Rect rc(finalRect);
			Renderer& r = m_system.getRenderer();

			CategoriesIter i = m_categories.begin();
			CategoriesIter end = m_categories.end();
			while(i != end)
			{
				CategoryPtr p = *i;

				Rect s(rc);
				s.m_left += p->area.m_left;
				s.m_top += p->area.m_top;

				m_font->drawText(p->name, s, 1.0f, finalClip, LeftAligned, m_foreColor, 1.f, 1.f, textEffects());

				// the mark is m_indent square, centred on the text's ascender to
				// descender box rather than hung from the top of the row
				s.m_left = finalRect.m_left;
				s.m_top += (m_font->getFontHeight() - m_indent) * 0.5f;
				s.setSize(Size(m_indent, m_indent));

				const Image* img = p->collapsed ? m_folded : m_unfolded;
				if(img)
					r.draw(*img, s, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);

				++i;
			}
		}
	}

	void CategorizedList::init(xml::node& node)
	{
		BaseList::init(node);

		xml::node setting = node("Font");
		if(!setting.empty())
		{
			m_font = m_system.getWindowManager().loadFont(setting.first_child().value());
		}

		setting = node("Indent");
		if(!setting.empty())
		{
			m_indent = (float)atof(setting.first_child().value());
		}
		
		xml::node frame = node("Folding");
		if(!frame.empty())
		{
			std::string setname = frame["imageset"].value();
			m_categoryImgset = m_system.getWindowManager().loadImageset(setname);
			if(m_categoryImgset)
			{
				const Imageset& set = *m_categoryImgset;
				m_folded = set[frame("Folded")["Image"].value()];
				m_unfolded = set[frame("Unfolded")["Image"].value()];
			}
		}
	}

	unsigned int CategorizedList::addCategory(const std::string& name)
	{
		CategoryPtr p(new Category(*this, name));
		m_categories.push_back(p);
		layoutItems();
		return (unsigned int)m_categories.size() - 1;
	}

	CategorizedList::Category* CategorizedList::getCategoryByIndex(unsigned int idx)
	{
		if(idx >= m_categories.size())
			return nullptr;

		return m_categories[idx].get();
	}

	unsigned int CategorizedList::getCategoryCount() const
	{
		return (unsigned int)m_categories.size();
	}

	void CategorizedList::removeCategory(unsigned int idx)
	{
		if (idx >= m_categories.size())
			return;
		if (m_current == (int)idx)
			m_current = -1;
		else if (m_current > (int)idx)
			--m_current;

		// the category's items leave the list with it; the category is held
		// here while they go
		CategoryPtr category = m_categories[idx];
		m_categories.erase(m_categories.begin() + idx);
		for (const window_ptr& item : category->children)
			remove(item);
		layoutItems();
	}

	void CategorizedList::clear()
	{
		// the categories hold the item windows too
		m_categories.clear();
		m_current = -1;
		BaseList::clear();
	}

	void CategorizedList::Clear()
	{
		clear();
	}


	void CategorizedList::Category::rename(const std::string& n)
	{
		name = n;
		parent.invalidate();
	}

	unsigned int CategorizedList::Category::add(WindowBase* wnd)
	{
		if(!wnd) return 0;

		// share the window's existing ownership instead of creating a second owner
		children.push_back(wnd->ptr());
		if(collapsed)
			wnd->setVisible(false);
		
		parent.addChildWindow(wnd);
		parent.layoutItems();

		return (unsigned int)children.size() - 1;
	}

	void CategorizedList::Category::remove(unsigned int idx)
	{
		if(idx >= children.size())
			return;
		
		parent.remove(children[idx]);
		children.erase(children.begin() + idx);
		parent.layoutItems();
	}

	WindowBase* CategorizedList::Category::getWndByIndex(unsigned int idx)
	{
		if(idx >= children.size())
			return nullptr;

		return children[idx].get();
	}

	unsigned int CategorizedList::Category::getChildrenCount() const
	{
		return static_cast<unsigned int>(children.size());
	}

	void CategorizedList::Category::fold(bool status)
	{
		collapsed = status;
		std::for_each(children.begin(), children.end(), VisibleTask(!status));
		parent.layoutItems();
	}

	float CategorizedList::Category::calcHeight()
	{
		float height = 0.f;
		HeightCalcTask task(height);
		std::for_each(children.begin(), children.end(), task);
		return task.height;
	}

	void CategorizedList::Category::layoutChildren()
	{
		FontPtr font = parent.getFont();
		float pos = font ? font->getLineSpacing() : 0.f;
		std::vector<window_ptr>::iterator i = children.begin();
		std::vector<window_ptr>::iterator end = children.end();
		while(i != end)
		{
			window_ptr child = *i;
			child->setPosition(point(area.m_left, area.m_top + pos));
			pos += child->getArea().getHeight();

			++i;
		}
	}

	bool CategorizedList::onMouseButton(EventArgs::MouseButtons /*btn*/, EventArgs::ButtonState state)
	{
		if(state == EventArgs::Up)
		{
			point pt = transformToWndCoord(m_system.getCursor().getPosition()) - m_area.getPosition();
			CategoriesIter i = std::find_if(m_categories.begin(), m_categories.end(), detail::HitTestTask(pt));
			if(i != m_categories.end())
			{
				CategoryPtr p = *i;
				m_current = (int)(i - m_categories.begin());
				p->fold(!p->collapsed);
			}
		}
		return true;
	}

	// the mark goes round the current heading, or the whole list without one
	Rect CategorizedList::focusMarkArea(const Rect& dest) const
	{
		if (m_current < 0 || m_current >= (int)m_categories.size())
			return dest;
		Rect heading(m_categories[m_current]->clickable);
		heading.offset(dest.getPosition());
		return heading;
	}

	void CategorizedList::setCurrentCategory(int index)
	{
		if (index < 0 || index >= (int)m_categories.size())
			index = -1;
		if (index != m_current)
		{
			m_current = index;
			invalidate();
		}
		if (index < 0)
			return;
		// a list in a scroll pane keeps the category's name in sight
		if (ScrollPane* pane = dynamic_cast<ScrollPane*>(getParentConst()))
		{
			if (pane->getTarget() == this)
				pane->showRect(m_categories[index]->clickable);
		}
	}

	// Up and Down go from category to category, Right opens the current
	// one and Left closes it, Return and Space do whichever applies.
	bool CategorizedList::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		if (BaseList::onKeyboardButton(key, state))
			return true;
		bool used = false;
		if (arrowKeyAsStep(key, state, used))
			return used;
		return keySelect(key, state);
	}

	// A pad's step up or down goes from category to category and on out
	// of the list past the first and the last; left folds an open
	// category and right unfolds a folded one.
	bool CategorizedList::onNavigate(EventArgs::Keys arrow)
	{
		const int count = (int)m_categories.size();
		const int before = m_current;
		const bool had = before >= 0 && before < count;
		const bool folded = had && m_categories[before]->collapsed;
		keySelect(arrow, EventArgs::Down);
		keySelect(arrow, EventArgs::Up);
		if (m_current != before)
			return true;
		return had && m_current < (int)m_categories.size() && m_categories[m_current]->collapsed != folded;
	}

	bool CategorizedList::keySelect(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		const int count = (int)m_categories.size();
		if (!count)
			return false;
		const bool down = state == EventArgs::Down;
		Category* current = m_current >= 0 && m_current < count ? m_categories[m_current].get() : nullptr;
		switch (key)
		{
		case EventArgs::K_UP:
			if (down) setCurrentCategory(current ? (std::max)(m_current - 1, 0) : count - 1);
			return true;
		case EventArgs::K_DOWN:
			if (down) setCurrentCategory(current ? (std::min)(m_current + 1, count - 1) : 0);
			return true;
		case EventArgs::K_HOME:
			if (down) setCurrentCategory(0);
			return true;
		case EventArgs::K_END:
			if (down) setCurrentCategory(count - 1);
			return true;
		case EventArgs::K_LEFT:
		case EventArgs::K_RIGHT:
			if (!current)
				return false;
			if (down)
			{
				current->fold(key == EventArgs::K_LEFT);
				setCurrentCategory(m_current);
			}
			return true;
		case EventArgs::K_RETURN:
		case EventArgs::K_EXECUTE:
		case EventArgs::K_SPACE:
			if (!current)
				return false;
			if (!down)
			{
				current->fold(!current->collapsed);
				setCurrentCategory(m_current);
			}
			return true;
		default:
			return false;
		}
	}
}
