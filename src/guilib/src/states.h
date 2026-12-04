#pragma once

// The states a style selects on. Every window keeps a mask of them
// (WindowBase::getStateMask); the code that picks a control's look sets the
// bits, so a style and the look never disagree.

#include <string>

namespace gui
{
	namespace State
	{
		/// The stronger state has the higher bit: of two styles that match,
		/// the one for the stronger state wins. User1 to User4 are the
		/// application's.
		enum : unsigned short
		{
			Checked = 1, Focused = 2, Hovered = 4, Pressed = 8, Open = 16, Disabled = 32,
			User1 = 64, User2 = 128, User3 = 256, User4 = 512
		};
	}

	/// The lower-case name of one state bit: "hovered", "user1". An empty
	/// string for a value that is not one state bit.
	const char* stateName(unsigned short bit);
	/// "hovered", "User1": letter case does not matter. False, and bit
	/// untouched, for any other name.
	bool parseStateName(const std::string& name, unsigned short& bit);
}
