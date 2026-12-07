#include "stdafx.h"
#include "keynames.h"

#include "system.h"

#include <cctype>

namespace gui
{

namespace
{
	struct KeyName
	{
		const char* name;
		EventArgs::Keys key;
	};

	const KeyName kKeyNames[] = {
		{ "RETURN", EventArgs::K_RETURN }, { "BACK", EventArgs::K_BACK },
		{ "DELETE", EventArgs::K_DELETE }, { "TAB", EventArgs::K_TAB },
		{ "ESCAPE", EventArgs::K_ESCAPE }, { "SPACE", EventArgs::K_SPACE },
		{ "LEFT", EventArgs::K_LEFT }, { "RIGHT", EventArgs::K_RIGHT },
		{ "UP", EventArgs::K_UP }, { "DOWN", EventArgs::K_DOWN },
		{ "HOME", EventArgs::K_HOME }, { "END", EventArgs::K_END },
		{ "PAGEUP", EventArgs::K_PRIOR }, { "PAGEDOWN", EventArgs::K_NEXT },
		{ "SHIFT", EventArgs::K_SHIFT }, { "CONTROL", EventArgs::K_CONTROL },
		{ "ALT", EventArgs::K_MENU }, { "WIN", EventArgs::K_LWIN },
	};

	// the key that holds one of sys_keys down
	EventArgs::Keys modifierKey(unsigned int modifier)
	{
		if (modifier == WIN)
			return EventArgs::K_LWIN;
		if (modifier == MENU)
			return EventArgs::K_MENU;
		return EventArgs::K_CONTROL;
	}
}

bool keyFromName(const std::string& name, EventArgs::Keys& out, const System* sys)
{
	for (const KeyName& entry : kKeyNames)
	{
		if (name == entry.name)
		{
			out = entry.key;
			return true;
		}
	}

	if (name == "COMMAND" || name == "WORD")
	{
		// System's own defaults, for a name read with no system at hand
#ifdef __APPLE__
		unsigned int command = WIN, word = MENU;
#else
		unsigned int command = CONTROL, word = CONTROL;
#endif
		if (sys)
		{
			command = sys->getCommandKey();
			word = sys->getWordKey();
		}
		out = modifierKey(name == "COMMAND" ? command : word);
		return true;
	}

	// a letter or a digit is its own key code, the letter in upper case
	if (name.size() == 1 && std::isalnum(static_cast<unsigned char>(name[0])))
	{
		out = static_cast<EventArgs::Keys>(std::toupper(static_cast<unsigned char>(name[0])));
		return true;
	}

	if (name.size() < 2 || name.size() > 3)
		return false;
	int code = 0;
	for (char c : name)
	{
		if (!std::isdigit(static_cast<unsigned char>(c)))
			return false;
		code = code * 10 + (c - '0');
	}
	if (code < 10 || code > 255)
		return false;
	out = static_cast<EventArgs::Keys>(code);
	return true;
}

}
