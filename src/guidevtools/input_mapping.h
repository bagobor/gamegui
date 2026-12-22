#pragma once
// Private to guidevtools: CDP's mouse buttons, keys and modifiers as the
// automation takes them. The Input domain and the DOM domain's
// dispatchMouseEvent and dispatchKeyEvent (UI DevTools) share it.

#include "guilib/src/automation.h"

#include <string>

namespace gui::devtools
{
	class Command;

	/// Throws kServerError with the reason when the automation refused the
	/// input.
	void acted(const ActionResult& result);

	/// The button a CDP button name names: button_left, button_middle or
	/// button_right; -1 for "none", and for "back" and "forward", which
	/// gamegui has no events for. Any other name throws kInvalidParams,
	/// naming param.
	int mouseButton(const std::string& name, const std::string& param);

	/// One mouse event, as both domains' dispatchMouseEvent take it.
	struct MouseInput
	{
		enum Kind
		{
			Move,
			Press,
			Release,
			Wheel
		};

		Kind kind = Move;
		/// for a press or a release: button_left, button_middle or
		/// button_right
		int button = -1;
		/// for a press: 2 is the second press of a double click
		/// (Automation::buttonDown)
		int count = 1;
		/// for the wheel: as Automation::wheel takes it, below 0 to scroll
		/// down
		int delta = 0;
	};

	/// Moves the pointer to at, a point in GUI units from the screen's top
	/// left, unchecked (a point target), then presses, releases or turns
	/// the wheel there. Throws kServerError when the automation refuses
	/// either part; a refused move sends nothing more.
	void sendMouse(Command& cmd, const point& at, const MouseInput& input);

	/// code (a Unicode scalar value) in UTF-8.
	std::string utf8(unsigned code);

	/// text without the control characters (below U+0020, and U+007F):
	/// what a key's text types. A host's character callback never carries
	/// them; the key itself does their work (Backspace, Enter, Tab).
	std::string typedText(const std::string& text);

	/// CDP's modifiers: Alt 1, Ctrl 2, Meta (Command on a Mac) 4, Shift 8.
	constexpr int kAllModifiers = 15;
	/// The modifier bit a key is, 0 for a key that is none: K_MENU and its
	/// sides Alt, K_CONTROL and its sides Ctrl, K_LWIN and K_RWIN Meta,
	/// K_SHIFT and its sides Shift.
	int modifierOf(EventArgs::Keys key);

	/// Holds the modifiers in a CDP bitmask down while it lives: each one
	/// not held already goes down when it is made, and those it pressed go
	/// up, last first, when it is destroyed, also when the event between
	/// threw. A modifier the client holds (a key it sent down) is left as
	/// it is. Never throws: a refused press is in result(), and the
	/// presses after it are not made.
	class HeldModifiers
	{
	public:
		HeldModifiers(System& sys, Automation& a, int modifiers);
		~HeldModifiers();
		HeldModifiers(const HeldModifiers&) = delete;
		HeldModifiers& operator=(const HeldModifiers&) = delete;

		const ActionResult& result() const { return m_result; }

	private:
		Automation& m_automation;
		EventArgs::Keys m_pressed[4] = {};
		int m_count = 0;
		ActionResult m_result;
	};
}
