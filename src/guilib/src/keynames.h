#pragma once

#include "vector.h"	// before input.h, which uses point
#include "input.h"

#include <string>

namespace gui
{
	class System;

	/// The key a name stands for, as the replay scripts and the DevTools
	/// server name keys:
	///
	///   a letter or a digit     either case: "a" is K_A, "7" is K_7
	///   RETURN BACK DELETE TAB ESCAPE SPACE LEFT RIGHT UP DOWN HOME END
	///   PAGEUP PAGEDOWN SHIFT CONTROL ALT WIN
	///   COMMAND, WORD           the modifier that makes shortcuts and the
	///                           one that moves the caret by words: sys's
	///                           (System::setShortcutKeys) when given, else
	///                           this platform's, Command and Option on
	///                           Apple systems and Control elsewhere
	///   a key code in decimal   two or three digits, 10 to 255
	///
	/// False for anything else, with out left as it was.
	bool keyFromName(const std::string& name, EventArgs::Keys& out, const System* sys = nullptr);
}
