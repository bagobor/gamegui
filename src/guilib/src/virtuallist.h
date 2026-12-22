#pragma once

#include <functional>
#include <vector>

#include "panel.h"

namespace gui
{
	/// The event a VirtualList sends about one item: On_BindItem when a row
	/// window starts showing an item, On_ItemClicked when an item is clicked
	/// or chosen with Return or Space, On_SelectionChanged when the
	/// selection moves (item is then the row showing it, or null).
	class ItemEventArgs : public EventArgs
	{
	public:
		ItemEventArgs() {}
		virtual ~ItemEventArgs() {}

		int index = -1;				//!< the item, from 0
		WindowBase* item = nullptr;	//!< the row window showing it
	};

	/// A list of any number of items, each drawn by a window made from one
	/// template, that keeps windows only for the rows in sight.
	///
	/// The list owns no item data. It knows how many items there are and
	/// asks the application to fill a row window for an item whenever that
	/// window starts showing it: a C++ binder (setBinder) or the
	/// On_BindItem script event, with eventArgs.index and eventArgs.item.
	/// Scrolling hands the windows that leave the view to the items that
	/// come in, so 10 000 items cost what the twenty or so rows in sight do.
	/// Rows are placed in float coordinates, as every window is: past
	/// 2^24 units of list height (about 200 000 rows of 84) rows land a
	/// unit or more off their place, so keep a list shorter than that.
	///
	/// The rows are filled before the window tree is drawn (prepareDraw),
	/// when the list scrolls or resizes, and when the application asks.
	/// A row that starts showing another item, or hides, gives the input
	/// focus back to the list when the focus is in it.
	///
	/// Put it in a ScrollPane as its target, as a ListBox: the list makes
	/// itself as tall as all of its rows, and the pane scrolls it. Every row
	/// is ItemHeight tall (the template's height when not set); Columns > 1
	/// lays the items out as a grid of ColumnWidth wide cells.
	///
	/// A row window takes the input its controls take (a Buy button clicks
	/// on its own; getItemIndex() tells its handler which item it is in);
	/// a press anywhere else in a row selects its item.
	class VirtualList : public Panel
	{
	public:
		typedef VirtualList self_t;
		VirtualList(System& sys, const std::string& name = std::string());
		virtual ~VirtualList();

		static const char* GetType() { return "VirtualList"; }
		const char* getType() const override { return self_t::GetType(); }

		/// Fills `row`, a window made from the template, for item `index`.
		typedef std::function<void(WindowBase& row, int index)> Binder;
		void setBinder(Binder binder);

		/// The layout file each row window is made from: a single window
		/// (not a <root>), loaded as System::loadXml(parent, file) loads one.
		/// Changing it drops the row windows made from the old one.
		void setItemTemplate(const std::string& file);
		const std::string& getItemTemplate() const { return m_template; }

		/// How many items there are. The rows in sight are filled again;
		/// a selection past the new end is dropped.
		void setItemCount(int count);
		int getItemCount() const { return m_count; }

		/// The height of a row: 0 takes the template's height.
		void setItemHeight(float h);
		float getItemHeight() const;

		void setColumns(unsigned int columns);
		unsigned int getColumns() const { return m_columns; }
		/// The width of a column's cell: 0 takes the template's width.
		void setColumnWidth(float w);
		float getColumnWidth() const;

		/// Fills every row in sight again, after the items changed.
		void refresh();
		/// Fills the row of one item again, when it is in sight.
		void refreshItem(int index);

		/// The selected item, from 0, or -1 for none.
		int getSelectedIndex() const { return m_selected; }
		/// Selects an item and scrolls it into sight; out of range selects none.
		void setSelectedIndex(int index);

		/// Scrolls as little as it takes to show an item, when the list is
		/// the target of a ScrollPane.
		void scrollToItem(int index);

		/// The item the row holding `wnd` (a row window or a window inside
		/// one) shows, or -1 when it is in none.
		int getItemIndex(const WindowBase* wnd) const;
		/// The row window showing an item, or null when it is out of sight.
		WindowBase* getItemWindow(int index) const;

		/// The first item in sight and how many row windows show items.
		int getFirstShown() const { return m_first; }
		int getShownCount() const { return m_shown; }
		/// Row windows made so far: what the view needed at its tallest.
		int getRowWindowCount() const { return (int)m_rows.size(); }

		/// The area of an item, in the list's own coordinates.
		Rect getItemArea(int index) const;

		/// Fills the rows that came into sight; System::draw() calls it.
		void prepareDraw() override;

		void render(const Rect& finalRect, const Rect& finalClip) override;
		/// Around the selected item, or the part of the list in sight.
		Rect focusMarkArea(const Rect& dest) const override;
		void init(xml::node& node) override;
		bool onLoad() override;
		bool onMoved() override;
		bool onSized(bool update = true) override;
		void onParentChange(WindowBase* old_parent) override;

		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		bool onCaptureLost() override;
		bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state) override;
		bool onNavigate(EventArgs::Keys arrow) override;
		/// Moves the selection for an arrow, Page Up, Page Down, Home or End
		/// and clicks the selected item for Return or Space.
		bool keySelect(EventArgs::Keys key, EventArgs::ButtonState state);

		// it places its own children
		bool canBeLayoutContainer() const override { return false; }

	protected:
		/// The part of the list its ancestors leave in sight, in its own
		/// coordinates; empty when none of it shows.
		Rect visibleArea() const;
		/// Whether the list and every window around it up to the root are
		/// visible: only then does it fill rows.
		bool isShown() const;
		/// Makes the list as tall as its rows and shows the ones in sight;
		/// `rebind` as for updateRows().
		void updateContent(bool rebind = false);
		/// The items in sight: [first, end).
		void visibleRange(int& first, int& end) const;
		/// Hands the row windows to the items in sight. `rebind` fills
		/// every one again, even one that keeps its item.
		void updateRows(bool rebind);
		window_ptr makeRow();
		void dropRows();
		/// Fills a row. The binder and On_BindItem may change the list: the
		/// row is held for the call, and updateRows() checks m_generation.
		void bind(window_ptr row, int index);
		void clickItem(int index, EventArgs::MouseButtons btn);
		void selectionChanged();
		int itemAt(const point& pt) const;
		int pageItems() const;

	protected:
		std::string m_template;
		Binder m_binder;
		int m_count = 0;
		float m_itemHeight = 0.f;
		float m_colWidth = 0.f;
		unsigned int m_columns = 1;
		Rect m_borders;
		Size m_templateSize;

		// the row windows, and the item each shows (-1: none)
		std::vector<window_ptr> m_rows;
		std::vector<int> m_rowItem;
		int m_first = 0;
		int m_shown = 0;
		int m_selected = -1;
		bool m_updating = false;
		bool m_placeRows = true;	// the rows' size or places changed
		// A change asked for while the rows are being filled (by a binder,
		// say) waits for the next updateRows(): the list's height, and
		// filling every row again.
		bool m_contentPending = false;
		bool m_rebindPending = false;
		// counts the changes to the rows or the items; a fill loop stops
		// when it moves
		unsigned int m_generation = 0;
		bool m_drawpanel = false;
		bool m_ownResize = false;	// updateContent() sizing the list
		int m_pressed = -1;			// the item a mouse button went down on
		EventArgs::MouseButtons m_pressedButton = EventArgs::Left;

		ImagesetPtr m_listImgset;
		const Image* m_selection = nullptr;
	};
}
