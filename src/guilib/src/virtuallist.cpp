#include "stdafx.h"

#include "virtuallist.h"

#include "system.h"
#include "windowmanager.h"
#include "renderer.h"
#include "utils.h"
#include "eventtypes.h"
#include "scrollpane.h"
#include "states.h"

#include <cmath>

namespace gui
{
	VirtualList::VirtualList(System& sys, const std::string& name)
		: Panel(sys, name)
		, m_borders(0.f, 0.f, 0.f, 0.f)
	{
		m_system.subscribeDraw(this);
	}

	VirtualList::~VirtualList()
	{
	}

	void VirtualList::setBinder(Binder binder)
	{
		m_binder = std::move(binder);
		updateRows(true);
	}

	void VirtualList::setItemTemplate(const std::string& file)
	{
		if (file == m_template)
			return;
		dropRows();
		m_template = file;
		m_templateSize = Size(0.f, 0.f);
		updateContent();
	}

	void VirtualList::setItemCount(int count)
	{
		if (count < 0)
			count = 0;
		m_count = count;
		if (m_selected >= m_count)
		{
			m_selected = -1;
			selectionChanged();
		}
		updateContent(true);
	}

	void VirtualList::setItemHeight(float h)
	{
		m_itemHeight = h > 0.f ? h : 0.f;
		updateContent();
	}

	float VirtualList::getItemHeight() const
	{
		return m_itemHeight > 0.f ? m_itemHeight : m_templateSize.height;
	}

	void VirtualList::setColumns(unsigned int columns)
	{
		m_columns = columns > 0 ? columns : 1;
		updateContent();
	}

	void VirtualList::setColumnWidth(float w)
	{
		m_colWidth = w > 0.f ? w : 0.f;
		updateContent();
	}

	float VirtualList::getColumnWidth() const
	{
		return m_colWidth > 0.f ? m_colWidth : m_templateSize.width;
	}

	void VirtualList::refresh()
	{
		updateRows(true);
	}

	void VirtualList::refreshItem(int index)
	{
		for (size_t r = 0; r < m_rows.size(); ++r)
		{
			if (m_rowItem[r] == index && index >= 0)
			{
				bind(m_rows[r], index);
				return;
			}
		}
	}

	Rect VirtualList::getItemArea(int index) const
	{
		const int columns = (int)m_columns;
		const int row = index / columns;
		const int col = index % columns;
		const float height = getItemHeight();
		const float width = columns > 1 ? getColumnWidth()
			: (std::max)(m_area.getWidth() - m_borders.m_left - m_borders.m_right, 0.f);
		const float x = m_borders.m_left + (float)col * (columns > 1 ? getColumnWidth() : 0.f);
		return Rect(point(x, m_borders.m_top + (float)row * height), Size(width, height));
	}

	int VirtualList::itemAt(const point& pt) const
	{
		const float height = getItemHeight();
		if (height <= 0.f || m_count == 0)
			return -1;
		const float y = pt.y - m_borders.m_top;
		const float x = pt.x - m_borders.m_left;
		if (y < 0.f || x < 0.f)
			return -1;
		const int row = (int)(y / height);
		int col = 0;
		if (m_columns > 1)
		{
			const float width = getColumnWidth();
			if (width <= 0.f)
				return -1;
			col = (int)(x / width);
			if (col >= (int)m_columns)
				return -1;
		}
		const long long index = (long long)row * m_columns + col;
		return index < m_count ? (int)index : -1;
	}

	int VirtualList::getItemIndex(const WindowBase* wnd) const
	{
		while (wnd && wnd->getParent() != this)
			wnd = wnd->getParent();
		if (!wnd)
			return -1;
		for (size_t r = 0; r < m_rows.size(); ++r)
		{
			if (m_rows[r].get() == wnd)
				return m_rowItem[r];
		}
		return -1;
	}

	WindowBase* VirtualList::getItemWindow(int index) const
	{
		if (index < 0)
			return nullptr;
		for (size_t r = 0; r < m_rows.size(); ++r)
		{
			if (m_rowItem[r] == index)
				return m_rows[r].get();
		}
		return nullptr;
	}

	// What the ancestors leave of the list: each clips what is drawn in it.
	// A list in no window shows nothing.
	Rect VirtualList::visibleArea() const
	{
		Rect view(point(0.f, 0.f), m_area.getSize());
		point origin(0.f, 0.f);	// the list's corner, in the ancestor's coordinates
		const WindowBase* wnd = this;
		const WindowBase* parent = wnd->getParent();
		if (!parent)
			return Rect(0.f, 0.f, 0.f, 0.f);
		while (parent)
		{
			origin += wnd->getPosition();
			Rect clip(point(0.f, 0.f), parent->getSize());
			clip.offset(point(-origin.x, -origin.y));
			view = view.getIntersection(clip);
			if (view.empty())
				return Rect(0.f, 0.f, 0.f, 0.f);
			wnd = parent;
			parent = parent->getParent();
		}
		return view;
	}

	// Whether `wnd` is `row` or a window inside it.
	static bool rowHolds(const WindowBase& row, const WindowBase* wnd)
	{
		for (; wnd; wnd = wnd->getParent())
		{
			if (wnd == &row)
				return true;
		}
		return false;
	}

	window_ptr VirtualList::makeRow()
	{
		if (m_template.empty())
			return window_ptr();
		window_ptr row = m_system.getWindowManager().loadXml(m_template);
		if (!row)
		{
			m_system.logEvent(log::error, "VirtualList " + getName() + ": can't make a row from " + m_template);
			m_template.clear();
			return row;
		}
		if (m_templateSize.width <= 0.f && m_templateSize.height <= 0.f)
			m_templateSize = row->getSize();
		row->setVisible(false);
		add(row);
		m_rows.push_back(row);
		m_rowItem.push_back(-1);
		return row;
	}

	void VirtualList::dropRows()
	{
		const bool updating = m_updating;
		m_updating = true;
		for (auto& row : m_rows)
			remove(row);
		m_updating = updating;
		m_rows.clear();
		m_rowItem.clear();
		m_first = 0;
		m_shown = 0;
		++m_generation;
	}

	void VirtualList::bind(window_ptr row, int index)
	{
		row->setStateBits(State::Checked, index == m_selected);
		if (m_binder)
		{
			// a copy: the binder may set another one while it runs
			const Binder binder = m_binder;
			binder(*row, index);
		}
		ItemEventArgs e;
		e.name = "On_BindItem";
		e.index = index;
		e.item = row.get();
		callHandler(&e);
	}

	void VirtualList::updateContent(bool rebind)
	{
		m_placeRows = true;
		++m_generation;
		if (rebind)
			m_rebindPending = true;
		if (m_updating)
		{
			m_contentPending = true;
			return;
		}
		m_contentPending = false;
		// the first row tells the rows' size when the list sets none
		if (m_count > 0 && m_rows.empty() && !m_template.empty()
			&& (m_itemHeight <= 0.f || (m_columns > 1 && m_colWidth <= 0.f)))
		{
			// a script the row runs as it loads may change the list: that
			// waits for updateRows() below
			m_updating = true;
			makeRow();
			m_updating = false;
		}

		const float height = getItemHeight();
		const int rows = (m_count + (int)m_columns - 1) / (int)m_columns;
		const float content = m_borders.m_top + m_borders.m_bottom + (height > 0.f ? (float)rows * height : 0.f);
		if (content != m_area.getHeight())
		{
			m_updating = true;
			m_ownResize = true;
			setSize(Size(m_area.getWidth(), content));
			m_ownResize = false;
			m_updating = false;
		}
		updateRows(rebind);
		invalidate();
	}

	void VirtualList::visibleRange(int& first, int& end) const
	{
		const float height = getItemHeight();
		first = 0;
		end = 0;
		const Rect view = visibleArea();
		if (height > 0.f && m_count > 0 && !m_template.empty() && !view.empty())
		{
			const int columns = (int)m_columns;
			const int rows = (m_count + columns - 1) / columns;
			// a row needs more than a sliver in sight: a scroll position
			// rounded a hair short of a row's edge leaves it out
			const float sliver = 0.01f;
			int firstRow = (int)std::floor((view.m_top - m_borders.m_top + sliver) / height);
			int lastRow = (int)std::ceil((view.m_bottom - m_borders.m_top - sliver) / height) - 1;
			firstRow = (std::max)(firstRow, 0);
			lastRow = (std::min)(lastRow, rows - 1);
			if (lastRow >= firstRow)
			{
				first = firstRow * columns;
				end = (std::min)((lastRow + 1) * columns, m_count);
			}
		}
	}

	void VirtualList::updateRows(bool rebind)
	{
		// while the rows are being filled, or while nobody sees the list,
		// the work waits for the next pass
		if (m_updating || !isShown())
		{
			m_placeRows = true;
			if (rebind)
				m_rebindPending = true;
			return;
		}
		if (m_contentPending)
		{
			updateContent();
			return;
		}
		rebind = rebind || m_rebindPending;
		m_updating = true;

		int first = 0;
		int end = 0;
		visibleRange(first, end);
		// nothing came into sight or left it
		if (!rebind && !m_placeRows && first == m_first && end - first == m_shown)
		{
			m_updating = false;
			return;
		}
		const int need = end - first;
		m_placeRows = false;
		m_rebindPending = false;
		// a binder, or a row's script as it loads, changed the rows or the
		// items: what this pass worked out is stale, and the next one redoes it
		const unsigned int generation = m_generation;
		auto stale = [this, generation]()
		{
			if (m_generation == generation)
				return false;
			m_placeRows = true;
			m_updating = false;
			return true;
		};

		// a row that already shows an item still in sight keeps it
		std::vector<int> rowFor((size_t)(need > 0 ? need : 0), -1);
		std::vector<int> spare;
		for (size_t r = 0; r < m_rows.size(); ++r)
		{
			const int item = m_rowItem[r];
			if (item >= first && item < end && rowFor[(size_t)(item - first)] < 0)
				rowFor[(size_t)(item - first)] = (int)r;
			else
				spare.push_back((int)r);
		}
		// the rows in `spare` start showing other items or hide: the focus
		// in one would stay with a window that no longer shows its item
		if (const WindowBase* focus = m_system.getWindowWithFocus())
		{
			for (int r : spare)
			{
				if (rowHolds(*m_rows[(size_t)r], focus))
				{
					m_system.queryInputFocus(this);
					break;
				}
			}
			if (stale())
				return;
		}

		for (int k = 0; k < need; ++k)
		{
			if (rowFor[(size_t)k] >= 0)
				continue;
			if (!spare.empty())
			{
				rowFor[(size_t)k] = spare.back();
				spare.pop_back();
				m_rowItem[(size_t)rowFor[(size_t)k]] = -1;
			}
			else
			{
				window_ptr row = makeRow();
				if (!row || m_generation != generation)
					break;
				rowFor[(size_t)k] = (int)m_rows.size() - 1;
			}
		}

		if (stale())
			return;

		int shown = 0;
		for (int k = 0; k < need; ++k)
		{
			const int r = rowFor[(size_t)k];
			if (r < 0)
				continue;
			const int index = first + k;
			const window_ptr row = m_rows[(size_t)r];
			const Rect area = getItemArea(index);
			if (row->getArea() != area)
				row->setArea(area);
			if (!row->getVisible())
				row->setVisible(true);
			if (rebind || m_rowItem[(size_t)r] != index)
			{
				m_rowItem[(size_t)r] = index;
				bind(row, index);
				if (stale())
					return;
			}
			++shown;
		}
		for (int r : spare)
		{
			m_rowItem[(size_t)r] = -1;
			if (m_rows[(size_t)r]->getVisible())
				m_rows[(size_t)r]->setVisible(false);
		}

		m_first = first;
		m_shown = shown;
		m_updating = false;
	}

	void VirtualList::selectionChanged()
	{
		for (size_t r = 0; r < m_rows.size(); ++r)
		{
			if (m_rowItem[r] >= 0)
				m_rows[r]->setStateBits(State::Checked, m_rowItem[r] == m_selected);
		}
		invalidate();
		ItemEventArgs e;
		e.name = "On_SelectionChanged";
		e.index = m_selected;
		e.item = getItemWindow(m_selected);
		callHandler(&e);
	}

	void VirtualList::setSelectedIndex(int index)
	{
		if (index < 0 || index >= m_count)
			index = -1;
		if (index != m_selected)
		{
			m_selected = index;
			selectionChanged();
		}
		if (index >= 0)
			scrollToItem(index);
	}

	void VirtualList::scrollToItem(int index)
	{
		if (index < 0 || index >= m_count)
			return;
		if (ScrollPane* pane = dynamic_cast<ScrollPane*>(getParentConst()))
		{
			if (pane->getTarget() == this)
				pane->showRect(getItemArea(index));
		}
	}

	void VirtualList::clickItem(int index, EventArgs::MouseButtons btn)
	{
		ItemEventArgs e;
		e.name = "On_ItemClicked";
		e.index = index;
		e.item = getItemWindow(index);
		callHandler(&e);
		MouseEventArgs m;
		m.name = "On_Clicked";
		m.mbutton = btn;
		m.mstate = EventArgs::Up;
		callHandler(&m);
		send(events::ClickEvent());
	}

	bool VirtualList::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
	{
		const point pt = transformToWndCoord(m_system.getCursor().getPosition()) - m_area.getPosition();
		const int index = itemAt(pt);
		if (state == EventArgs::Down)
		{
			m_pressed = index;
			if (index >= 0)
				setSelectedIndex(index);
		}
		else
		{
			// a click is a press and a release on the same item
			const int pressed = m_pressed;
			m_pressed = -1;
			if (index >= 0 && index == pressed && index == m_selected)
				clickItem(index, btn);
		}
		WindowBase::onMouseButton(btn, state);
		return true;
	}

	bool VirtualList::onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		if (Panel::onKeyboardButton(key, state))
			return true;
		bool used = false;
		if (arrowKeyAsStep(key, state, used))
			return used;
		return keySelect(key, state);
	}

	bool VirtualList::onNavigate(EventArgs::Keys arrow)
	{
		if ((arrow == EventArgs::K_LEFT || arrow == EventArgs::K_RIGHT) && m_columns < 2)
			return false;
		const int before = m_selected;
		keySelect(arrow, EventArgs::Down);
		keySelect(arrow, EventArgs::Up);
		return m_selected != before;
	}

	// The items a page holds: what the pane around the list shows of it,
	// less one row, as a ListBox pages.
	int VirtualList::pageItems() const
	{
		const float height = getItemHeight();
		int rows = (m_count + (int)m_columns - 1) / (int)m_columns;
		const ScrollPane* pane = dynamic_cast<const ScrollPane*>(getParent());
		if (pane && pane->getTarget() == this && height > 0.f)
			rows = (std::max)(1, (int)(pane->getSize().height / height) - 1);
		return rows * (int)m_columns;
	}

	bool VirtualList::keySelect(EventArgs::Keys key, EventArgs::ButtonState state)
	{
		const int count = m_count;
		const int columns = (int)m_columns;
		const int now = m_selected;
		int to = now;
		switch (key)
		{
		case EventArgs::K_UP:		to = now < 0 ? count - 1 : now - columns; break;
		case EventArgs::K_DOWN:		to = now < 0 ? 0 : now + columns; break;
		case EventArgs::K_LEFT:
		case EventArgs::K_RIGHT:
			if (columns < 2)
				return false;
			to = now < 0 ? 0 : now + (key == EventArgs::K_LEFT ? -1 : 1);
			break;
		case EventArgs::K_HOME:		to = 0; break;
		case EventArgs::K_END:		to = count - 1; break;
		case EventArgs::K_PRIOR:
		case EventArgs::K_NEXT:
			{
				const int step = pageItems();
				if (now < 0)
					to = key == EventArgs::K_PRIOR ? 0 : (std::min)(step, count - 1);
				else
					to = key == EventArgs::K_PRIOR ? now - step : now + step;
			}
			break;
		case EventArgs::K_RETURN:
		case EventArgs::K_EXECUTE:
		case EventArgs::K_SPACE:
			if (m_selected < 0)
				return false;
			if (state == EventArgs::Up)
				clickItem(m_selected, EventArgs::Left);
			return true;
		default:
			return false;
		}
		if (state == EventArgs::Down && count > 0)
		{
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

	void VirtualList::render(const Rect& finalRect, const Rect& finalClip)
	{
		if (m_drawpanel)
			renderFrame(finalRect, finalClip);

		// the selection is drawn under the rows: a row with a background of
		// its own shows it with a look for State::Checked instead
		if (m_selection && m_selected >= 0)
		{
			Rect rc(getItemArea(m_selected));
			rc.offset(finalRect.getPosition());
			if (!rc.getIntersection(finalClip).empty())
			{
				Renderer& r = m_system.getRenderer();
				const ImageOps horz = m_selection->hasFieldLayers() ? ImageOps::Stretch : ImageOps::Tile;
				r.draw(*m_selection, rc, 1.f, finalClip, m_backColor, horz, ImageOps::Stretch);
			}
		}
	}

	// The list is as tall as all of its rows: a mark around it would show
	// as a line down its side.
	Rect VirtualList::focusMarkArea(const Rect& dest) const
	{
		Rect area = m_selected >= 0 ? getItemArea(m_selected) : visibleArea();
		if (area.empty())
			return dest;
		area.offset(dest.getPosition());
		return area;
	}

	void VirtualList::init(xml::node& node)
	{
		Panel::init(node);

		xml::node setting = node("HasFrame");
		if (!setting.empty())
			m_drawpanel = StringToBool(setting.first_child().value());
		setting = node("Columns");
		if (!setting.empty())
		{
			const int columns = atoi(setting.first_child().value());
			m_columns = columns > 0 ? (unsigned int)columns : 1;
		}
		setting = node("ColumnWidth");
		if (!setting.empty())
			m_colWidth = (std::max)((float)atof(setting.first_child().value()), 0.f);
		setting = node("ItemHeight");
		if (!setting.empty())
			m_itemHeight = (std::max)((float)atof(setting.first_child().value()), 0.f);
		setting = node("Borders");
		if (!setting.empty())
			m_borders = StringToRect(setting.first_child().value());
		setting = node("ItemTemplate");
		if (!setting.empty())
		{
			dropRows();
			m_template = setting.first_child().value();
			m_templateSize = Size(0.f, 0.f);
		}
		setting = node("ItemCount");
		if (!setting.empty())
			m_count = (std::max)(atoi(setting.first_child().value()), 0);

		xml::node frame = node("SelectImagery");
		if (!frame.empty())
		{
			m_listImgset = m_system.getWindowManager().loadImageset(frame["imageset"].value());
			if (m_listImgset)
			{
				const Imageset& set = *m_listImgset;
				m_selection = set[frame["Image"].value()];
			}
		}
	}

	bool VirtualList::onLoad()
	{
		const bool ret = Panel::onLoad();
		updateContent();
		return ret;
	}

	bool VirtualList::onMoved()
	{
		Panel::onMoved();
		updateRows(false);
		return true;
	}

	bool VirtualList::onSized(bool update)
	{
		Panel::onSized(update);
		if (m_ownResize)
			return true;
		// a new width makes the rows of a one-column list as wide; while
		// the rows are being filled that waits for the next updateRows()
		updateContent();
		return true;
	}

	void VirtualList::onParentChange(WindowBase* old_parent)
	{
		Panel::onParentChange(old_parent);
		updateRows(false);
	}

	// Whatever moved since (a window around the pane, the pane coming back
	// on the screen), the rows in sight are there before they are drawn.
	void VirtualList::prepareDraw()
	{
		updateRows(false);
	}

	bool VirtualList::isShown() const
	{
		const WindowBase* wnd = this;
		for (; wnd->getParent(); wnd = wnd->getParent())
		{
			if (!wnd->getVisible())
				return false;
		}
		// no root while the system is made or torn down: nothing shows
		const WindowBase* root = m_system.findRootWindow();
		return root && wnd == root && wnd->getVisible();
	}
}
