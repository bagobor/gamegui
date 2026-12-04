#pragma once

#include "editbox.h"

namespace gui
{
	class Combobox : public Editbox
	{
	public:
		typedef Combobox self_t;

		Combobox(System& sys, const std::string& name = std::string());
		virtual ~Combobox();

		static const char* GetType() { return "Combobox"; }
		const char* getType() const override { return self_t::GetType(); }

		bool onLoad() override;
		bool onSized(bool update = true) override;
		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		bool onFocusLost(WindowBase* newFocus) override;
		void onBtnClick(const events::ClickEvent& e);
		void onListClick(const events::ClickEvent& e);

		void AddItem(const std::string& name);

	private:
		void hideList();
		void placeButton();

	protected:
		window_ptr m_btn;
		window_ptr m_list;
	};
}
