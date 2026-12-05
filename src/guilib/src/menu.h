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

		void init(xml::node& node) override;
		void render(const Rect& finalRect, const Rect& finalClip) override;

		bool onMouseMove(void) override;
		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state) override;
		bool onMouseEnter(void) override;
		bool onMouseLeave(void) override;

	protected:
		FontPtr m_font;
		const Image* m_selImg;
		size_t m_selected;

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
	};
}