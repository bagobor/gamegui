#pragma once
#include "panel.h"

#include <map>
#include <set>
#include <vector>

namespace gui
{
	class Font;
	typedef std::shared_ptr<Font> FontPtr;

	/// Pages under a row of tabs. Every child window is a page; one page
	/// shows at a time, below the row, and the others are hidden. The tab
	/// of a page shows the page's name, or the title set for it with a
	/// <TabTitle page="name"> property or setTabTitle(). Tabs run from
	/// left to right in the order of the children.
	///
	/// A click on a tab selects its page. With the keyboard focus on the
	/// container, Left and Right select the tab before or after, and Home
	/// and End the first and the last. Ctrl+Tab and Ctrl+Shift+Tab select
	/// the next and the previous tab, going round, wherever in the
	/// container the focus is. A disabled tab (setTabDisabled, or
	/// <TabDisabled page="name"/>) shows faded and takes no click or key;
	/// code can still select it. The page area below the row is drawn with
	/// the frame imagery of a Panel; the tabs with <TabImagery>, whose
	/// hover, press and selection ease in as the scheme's <Transitions>
	/// (or the imagery's "transition" attribute) says.
	///
	/// On_TabChanged and TabChangedEvent come when the user selects another
	/// tab, not when code calls setSelected().
	class TabContainer : public Panel
	{
	public:
		typedef TabContainer self_t;
		TabContainer(System& sys, const std::string& name = std::string());
		~TabContainer() override;

		static const char* GetType() { return "TabContainer"; }
		const char* getType() const override { return self_t::GetType(); }

		size_t getTabCount() const { return m_children.size(); }
		/// The page of tab i, or nullptr past the end.
		WindowBase* getPage(size_t i) const;
		/// Index of the selected tab; -1 when there is no page.
		int getSelected() const;
		/// Selects tab i; an index past the end is ignored.
		void setSelected(int i);
		WindowBase* getSelectedPage() const { return m_selected; }
		/// Selects the page with this name. False when there is none.
		bool selectPage(const std::string& name);

		/// The text on tab i: its title, or the page's name.
		std::string getTabTitle(size_t i) const;
		void setTabTitle(size_t i, const std::string& title);
		/// A disabled tab takes no click or key. False past the end.
		bool isTabDisabled(size_t i) const;
		void setTabDisabled(size_t i, bool disabled);

		float getHeaderHeight() const { return m_headerHeight; }
		void setHeaderHeight(float h);
		/// Space on each side of a tab's text.
		float getTabPadding() const { return m_tabPadding; }
		void setTabPadding(float p);
		/// Space between the edges of the page area and a page.
		float getPagePadding() const { return m_pagePadding; }
		void setPagePadding(float p);

		void setFont(const std::string& font);
		const std::string& getFontName() const;

		/// Tab i's rect in the container's own coordinates.
		Rect getTabRect(size_t i) const;
		/// The tab under a point in the container's own coordinates, or -1.
		int tabAt(const point& pt) const;

		void render(const Rect& finalRect, const Rect& finalClip) override;
		void init(xml::node& node) override;

		bool onLoad() override;
		bool onSized(bool update = true) override;
		bool onMouseEnter() override;
		bool onMouseLeave() override;
		bool onMouseMove() override;
		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state) override;
		bool onCtrlTab(bool backward, EventArgs::ButtonState state) override;
		bool onTick(float delta) override;
		bool onNavigate(EventArgs::Keys arrow) override;
		bool onCaptureLost() override;

		/// The container places its pages itself.
		bool canBeLayoutContainer() const override { return false; }

	protected:
		void onChildAdd(window_ptr& node) override;
		void onChildRemove(window_ptr& node) override;

		/// Sets the pages' areas and shows the selected one only.
		void layoutPages();
		/// Selects page; raises On_TabChanged when `user` is set.
		void select(WindowBase* page, bool user);
		/// The tab under the cursor, or -1.
		int tabUnderCursor() const;
		/// Width of tab i: its text and the padding on both sides.
		float tabWidth(size_t i) const;
		/// The first tab that is not disabled, `step` at a time from
		/// `from`; -1 when none is, going round with `wrap`.
		int nextTab(int from, int step, bool wrap) const;
		/// The selected tab, so a change of selection animates. The tab
		/// under the cursor has a transition of its own (m_hoverFade).
		int visualState() override;
		/// The tab under the cursor that lights, and whether it is held
		/// down, as one number: (tab + 1) << 1 | pushed.
		int hoverState() const;
		/// Starts m_hoverFade toward hoverState() and sets State::Hovered.
		/// Called wherever the tab under the cursor, the press or a tab's
		/// disabled flag changes.
		void syncHover();

		FontPtr m_font;
		ImagesetPtr m_tabImgset;
		const Image* m_tabNormal = nullptr;
		const Image* m_tabHovered = nullptr;
		const Image* m_tabPushed = nullptr;
		const Image* m_tabSelected = nullptr;
		/// drawn along the bottom of the selected tab, at its own height
		const Image* m_tabIndicator = nullptr;
		Color m_selectedTextColor;

		float m_headerHeight = 28.f;
		float m_tabPadding = 12.f;
		float m_pagePadding = 0.f;

		WindowBase* m_selected = nullptr;
		/// the tab to select once the pages are loaded (<Selected>)
		int m_wantSelected = 0;
		int m_hoverTab = -1;
		int m_pressedTab = -1;
		/// the hover and press layer, eased apart from the selection so
		/// that moving the cursor does not restart a change of tab
		StateTransition m_hoverFade;
		bool m_hoverKnown = false;
		/// false once the layout has loaded: m_wantSelected applies only before
		bool m_loading = true;
		/// titles from <TabTitle page="">, by page name
		std::map<std::string, std::string> m_titles;
		/// titles set by setTabTitle, by page
		std::map<const WindowBase*, std::string> m_pageTitles;
		/// disabled by <TabDisabled page="">, by page name
		std::set<std::string> m_disabledNames;
		/// set by setTabDisabled, by page; ahead of the names
		std::map<const WindowBase*, bool> m_pageDisabled;
	};
}
