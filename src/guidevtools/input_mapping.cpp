#include "input_mapping.h"

#include "core.h"
#include "domain_common.h"
#include "guilib/src/system.h"
#include "json_text.h"

namespace gui::devtools
{

void acted(const ActionResult& result)
{
	if (!result.ok)
		throw failed(jsonSafe(result.error));
}

int mouseButton(const std::string& name, const std::string& param)
{
	if (name == "left")
		return button_left;
	if (name == "middle")
		return button_middle;
	if (name == "right")
		return button_right;
	if (name == "none" || name == "back" || name == "forward")
		return -1;
	throw invalid(param + " must be none, left, middle, right, back or forward");
}

void sendMouse(Command& cmd, const point& at, const MouseInput& input)
{
	Automation& a = cmd.core.automation();
	Target target;
	target.at = at;
	acted(a.move(target));
	switch (input.kind)
	{
	case MouseInput::Press:
	{
		const System& system = cmd.core.system();
		const uint64_t before = system.pointerGesture();
		acted(a.buttonDown(input.button, input.count));
		if (before != system.pointerGesture())
		{
			cmd.session.pointerGesture = system.pointerGesture();
			cmd.session.pointerButton = input.button;
		}
		break;
	}
	case MouseInput::Release:
		acted(a.buttonUp(input.button));
		if (cmd.session.pointerButton == input.button)
			cmd.session.pointerGesture = 0;
		break;
	case MouseInput::Wheel:
		acted(a.wheel(input.delta));
		break;
	case MouseInput::Move:
		break;
	}
}

std::string utf8(unsigned code)
{
	std::string out;
	if (code < 0x80)
		out += static_cast<char>(code);
	else if (code < 0x800)
	{
		out += static_cast<char>(0xC0 | (code >> 6));
		out += static_cast<char>(0x80 | (code & 0x3F));
	}
	else if (code < 0x10000)
	{
		out += static_cast<char>(0xE0 | (code >> 12));
		out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
		out += static_cast<char>(0x80 | (code & 0x3F));
	}
	else
	{
		out += static_cast<char>(0xF0 | (code >> 18));
		out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
		out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
		out += static_cast<char>(0x80 | (code & 0x3F));
	}
	return out;
}

std::string typedText(const std::string& text)
{
	std::string out;
	out.reserve(text.size());
	for (char c : text)
	{
		const unsigned char byte = static_cast<unsigned char>(c);
		// bytes of a multibyte character are 0x80 and up: kept
		if (byte >= 0x20 && byte != 0x7F)
			out += c;
	}
	return out;
}

int modifierOf(EventArgs::Keys key)
{
	switch (key)
	{
	case EventArgs::K_MENU:
	case EventArgs::K_LMENU:
	case EventArgs::K_RMENU:
		return 1;
	case EventArgs::K_CONTROL:
	case EventArgs::K_LCONTROL:
	case EventArgs::K_RCONTROL:
		return 2;
	case EventArgs::K_LWIN:
	case EventArgs::K_RWIN:
		return 4;
	case EventArgs::K_SHIFT:
	case EventArgs::K_LSHIFT:
	case EventArgs::K_RSHIFT:
		return 8;
	default:
		return 0;
	}
}

namespace
{
	// CDP's modifier bits, the system's flag for each and the key that
	// sets it, in the order they go down
	struct Modifier
	{
		int bit;
		unsigned flag;
		EventArgs::Keys key;
	};

	const Modifier kModifiers[] = {
		{ 1, MENU, EventArgs::K_MENU },
		{ 2, CONTROL, EventArgs::K_CONTROL },
		{ 4, WIN, EventArgs::K_LWIN },
		{ 8, SHIFT, EventArgs::K_SHIFT },
	};
}

HeldModifiers::HeldModifiers(System& sys, Automation& a, int modifiers)
	: m_automation(a)
{
	for (const Modifier& m : kModifiers)
	{
		if (!(modifiers & m.bit) || sys.isSysKeyPressed(m.flag))
			continue;
		m_result = a.keyDown(m.key);
		if (!m_result.ok)
			return;
		m_pressed[m_count++] = m.key;
	}
}

HeldModifiers::~HeldModifiers()
{
	while (m_count > 0)
		m_automation.keyUp(m_pressed[--m_count]);
}

}
