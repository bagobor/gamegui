#include "stdafx.h"
#include "styleselector.h"

#include <algorithm>
#include <cctype>

#include "states.h"

namespace gui
{
	namespace
	{
		bool isWordChar(char c)
		{
			return std::isalnum((unsigned char)c) || c == '_' || c == '-';
		}

		bool isSpace(char c)
		{
			return std::isspace((unsigned char)c) != 0;
		}

		/// The word at pos, which moves past it.
		std::string word(const std::string& text, std::size_t& pos)
		{
			const std::size_t start = pos;
			while (pos < text.size() && isWordChar(text[pos]))
				++pos;
			return text.substr(start, pos - start);
		}
	}

	bool StyleSelector::parse(const std::string& text, StyleSelector& out, std::string& error)
	{
		std::size_t begin = 0, end = text.size();
		while (begin < end && isSpace(text[begin])) ++begin;
		while (end > begin && isSpace(text[end - 1])) --end;
		if (begin == end)
		{
			error = "an empty selector";
			return false;
		}
		const std::string s = text.substr(begin, end - begin);

		StyleSelector sel;
		std::size_t pos = 0;
		if (isWordChar(s[0]))
			sel.type = word(s, pos);

		while (pos < s.size())
		{
			const char c = s[pos];
			if (isSpace(c) || c == '>' || c == '+' || c == '~')
			{
				error = "combinators are not supported: a selector is one compound, as Button.danger:hovered";
				return false;
			}
			if (!sel.part.empty())
			{
				error = "nothing may follow the part";
				return false;
			}
			if (c == '.')
			{
				++pos;
				const std::string cls = word(s, pos);
				if (cls.empty())
				{
					error = "an empty class name after '.'";
					return false;
				}
				sel.classes.push_back(cls);
			}
			else if (c == '#')
			{
				++pos;
				const std::string name = word(s, pos);
				if (name.empty())
				{
					error = "an empty window name after '#'";
					return false;
				}
				if (!sel.name.empty())
				{
					error = "two window names";
					return false;
				}
				sel.name = name;
			}
			else if (c == ':' && pos + 1 < s.size() && s[pos + 1] == ':')
			{
				pos += 2;
				const std::string part = word(s, pos);
				if (part.empty())
				{
					error = "an empty part name after '::'";
					return false;
				}
				sel.part = part;
			}
			else if (c == ':')
			{
				++pos;
				const std::string state = word(s, pos);
				unsigned short bit = 0;
				if (state.empty())
				{
					error = "an empty state name after ':'";
					return false;
				}
				if (!parseStateName(state, bit))
				{
					error = "no state '" + state + "'; the states are checked, focused, hovered, pressed, open, disabled and user1 to user4";
					return false;
				}
				sel.states = (unsigned short)(sel.states | bit);
			}
			else
			{
				error = std::string("unexpected '") + c + "'";
				return false;
			}
		}

		std::sort(sel.classes.begin(), sel.classes.end());
		sel.classes.erase(std::unique(sel.classes.begin(), sel.classes.end()), sel.classes.end());
		out = sel;
		return true;
	}

	unsigned StyleSelector::weight() const
	{
		return (name.empty() ? 0u : 0x10000u) + 0x100u * (unsigned)classes.size() + (type.empty() ? 0u : 1u);
	}

	bool StyleSelector::matches(const std::vector<std::string>& typeChain, const std::vector<std::string>& windowClasses, const std::string& windowName) const
	{
		if (!name.empty() && name != windowName)
			return false;
		if (!type.empty() && std::find(typeChain.begin(), typeChain.end(), type) == typeChain.end())
			return false;
		return std::includes(windowClasses.begin(), windowClasses.end(), classes.begin(), classes.end());
	}
}
