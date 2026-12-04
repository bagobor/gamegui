
#pragma once

#include "panel.h"

namespace gui
{
	class BaseList : public Panel
	{
	public:
		typedef BaseList self_t;
		BaseList(System& sys, const std::string& name = std::string());
		virtual ~BaseList();

		static const char* GetType() { return "BaseList"; }
		const char* getType() const override { return self_t::GetType(); }

		virtual void clear();

		void render(const Rect& finalRect, const Rect& finalClip) override;
		void init(xml::node& node) override;
		bool onLoad() override;

		void setColumns(unsigned int col) { m_columns = col > 0 ? col : 1; invalidate(); }
		unsigned int getColumns() const { return m_columns; }
		void setColumnWidth(float w) { m_colWidth = w; invalidate(); }
		float getColumnWidth() const { return m_colWidth; }

	protected:
		virtual void layoutItems();
		void onChildAdd(window_ptr& node) override;
		void onChildRemove(window_ptr& node) override;
		// a list places its own children: in a layout it is a leaf
		bool canBeLayoutContainer() const override { return false; }
		bool onResumeLayout() override;

	protected:
		bool m_drawpanel;
		unsigned int m_columns;
		float m_colWidth;
		Rect m_borders;
	};

	class Label;
	class Font;
	typedef std::shared_ptr<Font> FontPtr;

	class ListBox : public BaseList
	{
	public:
		typedef ListBox self_t;
		ListBox(System& sys, const std::string& name = std::string());
		virtual ~ListBox(void);

		static const char* GetType() { return "ListBox"; }
		const char* getType() const override { return self_t::GetType(); }

		void addItem(const std::string& name);

		bool onMouseMove(void) override;
		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		bool onMouseEnter(void) override;
		bool onMouseLeave(void) override;

		void render(const Rect& finalRect, const Rect& finalClip) override;
		void init(xml::node& node) override;

		Label* getSelectedItem() const;

	protected:
		void onChildRemove(window_ptr& node) override;

	protected:
		FontPtr m_font;
		ImagesetPtr m_listImgset;
		const Image* m_selection;
		window_ptr m_selectedItem;
	};

	class  CategorizedList : public BaseList
	{
	public:
		struct Category
		{
			Category(CategorizedList& p, const std::string& n) 
				: collapsed(true)
				, name(n)
				, parent(p)
			{}

			bool collapsed;
			std::string name;
			Rect area;
			Rect clickable;
			std::vector<window_ptr> children;
			CategorizedList& parent;

			void rename(const std::string& n);
			unsigned int add(WindowBase* wnd);
			void remove(unsigned int idx);
			WindowBase*	getWndByIndex(unsigned int idx);
			unsigned int getChildrenCount() const;
			void collapse() { fold(true); }
			void expand() { fold(false); }
			void fold(bool status);
			bool isCollapsed() const { return collapsed; }

			float calcHeight();
			void layoutChildren();

		private:
			Category& operator=(const Category&) = delete;
		};

		typedef std::shared_ptr<Category> CategoryPtr;

		typedef CategorizedList self_t;
		CategorizedList(System& sys, const std::string& name = std::string());
		virtual ~CategorizedList(void);

		static const char* GetType() { return "CategorizedList"; }
		const char* getType() const override { return self_t::GetType(); }

		unsigned int addCategory(const std::string& name);
		Category* getCategoryByIndex(unsigned int idx);		
		unsigned int getCategoryCount() const;
		void removeCategory(unsigned int idx);
		void clear() override;
		virtual void Clear();	// the same as clear()
		FontPtr getFont() const { return m_font; }

		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;

		void render(const Rect& finalRect, const Rect& finalClip) override;
		void init(xml::node& node) override;

	protected:
		void layoutItems() override;
		void onChildAdd(window_ptr& node) override;
		void onChildRemove(window_ptr& node) override;

	protected:
		FontPtr m_font;
		float m_indent;
		ImagesetPtr m_categoryImgset;
		const Image* m_folded;
		const Image* m_unfolded;

		typedef std::vector<CategoryPtr> Categories;
		typedef Categories::iterator CategoriesIter;
		Categories m_categories;
	};
}
