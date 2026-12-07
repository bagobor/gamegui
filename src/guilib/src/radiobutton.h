#pragma once
#include "checkbox.h"

#include <vector>

namespace gui
{
	/// A check box that belongs to a group: checking one unchecks the
	/// others. The group is the radio buttons with the same Group name
	/// under the same parent window; buttons with no Group name form one
	/// group of their own in that parent.
	///
	/// A click, Space or Return checks the button. A checked button stays
	/// checked when it is clicked again. The arrow keys check the next
	/// button of the group (Right and Down) or the one before (Left and
	/// Up), going round from the last to the first, and move the focus to
	/// it. A step of a D-pad does the same but stops at either end, so the
	/// next step leaves the group.
	///
	/// On_StateChanged and StateChangedEvent come from the button the user
	/// checked, not from the one that was unchecked. setChecked(true) from
	/// code unchecks the others too, and raises no event.
	class RadioButton : public Checkbox
	{
	public:
		typedef RadioButton self_t;
		RadioButton(System& sys, const std::string& name = std::string());
		~RadioButton() override;

		static const char* GetType() { return "RadioButton"; }
		const char* getType() const override { return self_t::GetType(); }

		const std::string& getGroup() const { return m_group; }
		void setGroup(const std::string& group);

		/// Checking unchecks the other buttons of the group.
		void setChecked(bool check) override;

		/// The buttons of this button's group in their parent, in the
		/// parent's order, this one included.
		std::vector<RadioButton*> groupButtons() const;
		/// The checked button of the group, or nullptr.
		RadioButton* checkedInGroup() const;

		bool onKeyboardButton(EventArgs::Keys key, EventArgs::ButtonState state) override;
		bool onNavigate(EventArgs::Keys arrow) override;

		bool onLoad() override;
		void init(xml::node& node) override;

	protected:
		void activate() override;

	private:
		/// Checks the button `step` places away in the group (1 next, -1
		/// the one before), raises its event and gives it the focus.
		/// Goes round at the ends when `wrap`; otherwise false there.
		bool checkSibling(int step, bool wrap);
		void uncheckOthers();

		std::string m_group;
	};
}
