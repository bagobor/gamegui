#pragma once
#include "panel.h"

namespace gui
{
	class Font;
	typedef std::shared_ptr<Font> FontPtr;

	struct  MenuItem
	{
		MenuItem() : icon(nullptr) {}
		MenuItem(const MenuItem& item) : text(item.text), icon(item.icon), col(item.col), selcol(item.selcol) {}

		std::string text;
		const Image* icon;
		Color col;
		Color selcol;
	};

	class  Menu : public Panel
	{
	public:
		typedef Menu self_t;
		Menu(System& sys, const std::string& name = std::string());
		virtual ~Menu(void);

		static const char* GetType() { return "Menu"; }
		const char* getType() const override { return self_t::GetType(); }

		void rise() override;
		void setFont(const std::string& font);

		void reset(void);

		void show(point& pt);

		float getFadeIn() const { return m_fadein; }
		float getFadeOut() const { return m_fadeout; }
		
		void setFadeIn(float f) { m_fadein = f; }
		void setFadeOut(float f) { m_fadeout = f; }

		void		addItem(MenuItem item);
		MenuItem*	getItem(std::string text);
		MenuItem*	getItem(size_t id);
		void		clear();
		size_t		getItemCount() const { return m_items.size(); }
		/// The item the cursor or the arrows are on, or -1 for none.
		int			getSelected() const { return m_selected < m_items.size() ? (int)m_selected : -1; }

		/// The height of one item, margins included. A menu given a shorter
		/// area than its items need shows as many whole items as fit and
		/// scrolls through the rest: wheel, arrows, Home and End.
		float		getRowHeight() const { return 2 * m_margin + m_itemHeight; }
		/// The first item shown.
		size_t		getScroll() const { return firstShown(); }
		void		setScroll(size_t first);
		/// How many items the area shows at once.
		size_t		getVisibleRows() const;

		void init(xml::node& node) override;
		void render(const Rect& finalRect, const Rect& finalClip) override;

		bool onMouseMove(void) override;
		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state) override;
		bool onMouseWheel(int delta) override;
		bool onMouseDouble(EventArgs::MouseButtons btn) override;
		bool onMouseEnter(void) override;
		bool onMouseLeave(void) override;

	protected:
		FontPtr m_font;
		const Image* m_selImg;
		size_t m_selected;
		size_t m_first;	///< the first item shown
		bool m_arrowPressed;	///< the left button went down on a scroll arrow
		bool m_arrowLastPress;	///< the last left press was on a scroll arrow

		typedef std::vector<MenuItem> MenuItemVector;
		MenuItemVector	m_items;
		
		float	m_fadein;
		float	m_fadeout;

		float	m_itemHeight;
		float	m_maxWidth;
		float	m_minWidth;
		float	m_margin;
		float	m_rightPadding;	// room after the longest item's text, on top of the margin
		float	m_actualWidth;

	private:
		/// Scrolls just enough to show the selected item.
		void showSelected();
		/// The first item shown when scrolled to the end.
		size_t lastScroll() const;
		/// m_first, kept within the area as it is now.
		size_t firstShown() const;
		/// -1 or 1 when the point, in the area's coordinates, is on the up
		/// or the down scroll arrow; 0 elsewhere.
		int arrowAt(const point& pt) const;
		/// Scrolls when the cursor is on an arrow; false when it is not.
		bool pressArrow();
		/// Sends On_MenuClicked for the selected item, if any.
		bool choose(EventArgs::MouseButtons btn, EventArgs::ButtonState state);
	};
}