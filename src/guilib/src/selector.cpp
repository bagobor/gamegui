#include "stdafx.h"
#include "selector.h"

#include "properties.h"
#include "system.h"
#include "window.h"

#include <cctype>
#include <limits>

namespace gui
{

namespace
{
	bool isNameChar(char c)
	{
		const unsigned char u = static_cast<unsigned char>(c);
		return std::isalnum(u) || c == '_' || c == '-' || u >= 0x80;
	}

	bool isSpace(char c)
	{
		return c == ' ' || c == '\t' || c == '\n' || c == '\r';
	}

	// Recursive descent over the grammar in selector.h. Each parse step
	// starts at m_pos and leaves it after what it read.
	class Parser
	{
	public:
		Parser(const std::string& text, Selector& out) : m_text(text), m_out(out) {}

		bool parse(std::string& error)
		{
			const bool ok = parseAll();
			error = ok ? std::string() : m_error;
			return ok;
		}

	private:
		bool atEnd() const { return m_pos >= m_text.size(); }
		char peek() const { return atEnd() ? '\0' : m_text[m_pos]; }

		void skipSpaces()
		{
			while (!atEnd() && isSpace(m_text[m_pos]))
				++m_pos;
		}

		bool fail(size_t at, const std::string& what)
		{
			m_error = "column " + std::to_string(at + 1) + ": " + what;
			return false;
		}

		bool unexpected()
		{
			if (atEnd())
				return fail(m_pos, "unexpected end");
			return fail(m_pos, std::string("unexpected '") + peek() + "'");
		}

		std::string readName()
		{
			const size_t start = m_pos;
			while (!atEnd() && isNameChar(m_text[m_pos]))
				++m_pos;
			return m_text.substr(start, m_pos - start);
		}

		bool expect(char c, const char* after)
		{
			if (peek() != c)
				return fail(m_pos, std::string("expected '") + c + "' " + after);
			++m_pos;
			return true;
		}

		// "..." or '...'; a backslash takes the next character as it is
		bool readString(std::string& out, const char* what)
		{
			const char quote = peek();
			if (quote != '"' && quote != '\'')
				return fail(m_pos, std::string("expected ") + what + " in quotes");
			const size_t open = m_pos++;
			out.clear();
			while (!atEnd() && m_text[m_pos] != quote)
			{
				if (m_text[m_pos] == '\\' && m_pos + 1 < m_text.size())
					++m_pos;
				out += m_text[m_pos++];
			}
			if (atEnd())
				return fail(open, "the string has no closing quote");
			++m_pos;
			return true;
		}

		bool parseAll()
		{
			skipSpaces();
			if (atEnd())
				return fail(m_pos, "expected a selector");
			if (m_text.compare(m_pos, 5, "path:") == 0)
				return parsePath();
			if (peek() == '>')
				return fail(m_pos, "expected a selector before '>'");

			Selector::Combinator combinator = Selector::Combinator::Descendant;
			for (;;)
			{
				Selector::Compound compound;
				compound.combinator = combinator;
				if (!parseCompound(compound))
					return false;
				m_out.compounds.push_back(compound);

				const size_t end = m_pos;
				skipSpaces();
				if (atEnd())
					return true;
				if (m_out.hasNth)
					return fail(m_pos, "':nth()' must come last");
				if (peek() == '>')
				{
					++m_pos;
					skipSpaces();
					if (atEnd())
						return fail(m_pos, "expected a selector after '>'");
					combinator = Selector::Combinator::Child;
				}
				else if (m_pos > end)
					combinator = Selector::Combinator::Descendant;
				else
					return unexpected();
			}
		}

		bool parsePath()
		{
			m_pos += 5;
			const size_t start = m_pos;
			while (!atEnd() && (isNameChar(m_text[m_pos]) || m_text[m_pos] == '.'))
				++m_pos;
			if (m_pos == start)
				return fail(m_pos, "expected a path after 'path:'");
			m_out.path = m_text.substr(start, m_pos - start);
			skipSpaces();
			if (!atEnd())
				return fail(m_pos, "a path: selector cannot be combined with other parts");
			return true;
		}

		// a type, then any number of #name, [property] and :pseudo parts;
		// at least one part in all
		bool parseCompound(Selector::Compound& compound)
		{
			const size_t start = m_pos;
			compound.type = readName();
			while (!atEnd())
			{
				const char c = m_text[m_pos];
				if (c == '#')
				{
					++m_pos;
					const std::string name = readName();
					if (name.empty())
						return fail(m_pos, "expected a name after '#'");
					compound.names.push_back(name);
				}
				else if (c == '[')
				{
					if (!parseProperty(compound))
						return false;
				}
				else if (c == ':')
				{
					if (!parsePseudo(compound))
						return false;
					// nothing may follow it; parseAll() says so
					if (m_out.hasNth)
						break;
				}
				else
					break;
			}
			if (m_pos == start)
				return unexpected();
			return true;
		}

		bool parseProperty(Selector::Compound& compound)
		{
			++m_pos;
			skipSpaces();
			Selector::Property property;
			property.name = readName();
			if (property.name.empty())
				return fail(m_pos, "expected a property name after '['");
			skipSpaces();
			if (peek() == '=')
				++m_pos;
			else if (m_text.compare(m_pos, 2, "*=") == 0)
			{
				m_pos += 2;
				property.contains = true;
			}
			else
				return fail(m_pos, "expected '=' or '*=' after the property name");
			skipSpaces();
			if (!readString(property.value, "a value"))
				return false;
			skipSpaces();
			if (!expect(']', "after the value"))
				return false;
			compound.properties.push_back(property);
			return true;
		}

		bool parsePseudo(Selector::Compound& compound)
		{
			++m_pos;
			const size_t at = m_pos;
			const std::string name = readName();
			if (name.empty())
				return fail(at, "expected a name after ':'");

			if (name == "visible")
				compound.states.push_back(Selector::State::Visible);
			else if (name == "enabled")
				compound.states.push_back(Selector::State::Enabled);
			else if (name == "focused")
				compound.states.push_back(Selector::State::Focused);
			else if (name == "has-text")
			{
				Selector::Property property;
				property.name = "Text";
				property.contains = true;
				if (!expect('(', "after ':has-text'"))
					return false;
				skipSpaces();
				if (!readString(property.value, "the text"))
					return false;
				skipSpaces();
				if (!expect(')', "after the text"))
					return false;
				compound.properties.push_back(property);
			}
			else if (name == "nth")
				return parseNth();
			else
				return fail(at, "unknown pseudo-class ':" + name + "'");
			return true;
		}

		bool parseNth()
		{
			if (!expect('(', "after ':nth'"))
				return false;
			skipSpaces();
			const size_t start = m_pos;
			size_t n = 0;
			while (!atEnd() && std::isdigit(static_cast<unsigned char>(m_text[m_pos])))
			{
				// tested before it grows, so n * 10 never wraps a 32-bit size_t
				const size_t digit = static_cast<size_t>(m_text[m_pos] - '0');
				const size_t largest = static_cast<size_t>(std::numeric_limits<int>::max());
				if (n > (largest - digit) / 10)
					return fail(start, "the number in ':nth()' is too large");
				n = n * 10 + digit;
				++m_pos;
			}
			if (m_pos == start)
				return fail(m_pos, "expected a number in ':nth()'");
			skipSpaces();
			if (!expect(')', "after the number"))
				return false;
			m_out.hasNth = true;
			m_out.nth = n;
			return true;
		}

		const std::string& m_text;
		Selector& m_out;
		size_t m_pos = 0;
		std::string m_error;
	};

	// visible, and so is every window it is in
	bool shown(const WindowBase& wnd)
	{
		for (const WindowBase* w = &wnd; w; w = w->getParent())
		{
			if (!w->getVisible())
				return false;
		}
		return true;
	}

	bool hasProperty(WindowBase& wnd, const Selector::Property& want)
	{
		const props::object_ref obj = windowProperties(wnd);
		const props::property& p = obj.type().get(want.name);
		if (!p)
			return false;
		const std::string text = propertyText(p, obj);
		return want.contains ? text.find(want.value) != std::string::npos : text == want.value;
	}

	bool hasState(System& sys, WindowBase& wnd, Selector::State state)
	{
		switch (state)
		{
		case Selector::State::Visible: return shown(wnd);
		case Selector::State::Enabled: return wnd.isEnabled();
		case Selector::State::Focused: return sys.getWindowWithFocus() == &wnd;
		}
		return false;
	}

	bool matchesCompound(System& sys, const Selector::Compound& compound, WindowBase& wnd)
	{
		if (!compound.type.empty() && compound.type != wnd.getType())
			return false;
		for (const std::string& name : compound.names)
		{
			if (wnd.getName() != name)
				return false;
		}
		for (Selector::State state : compound.states)
		{
			if (!hasState(sys, wnd, state))
				return false;
		}
		for (const Selector::Property& property : compound.properties)
		{
			if (!hasProperty(wnd, property))
				return false;
		}
		return true;
	}

	// Whether compounds 0..last match, with wnd matching compounds[last]:
	// right to left, each one on an ancestor of the window the next one
	// matched. The system's root window is one of those ancestors.
	bool matchesUpTo(System& sys, const Selector& sel, size_t last, WindowBase& wnd)
	{
		const Selector::Compound& compound = sel.compounds[last];
		if (!matchesCompound(sys, compound, wnd))
			return false;
		if (last == 0)
			return true;
		for (WindowBase* a = wnd.getParentConst(); a; a = a->getParentConst())
		{
			if (matchesUpTo(sys, sel, last - 1, *a))
				return true;
			if (compound.combinator == Selector::Combinator::Child)
				return false;
		}
		return false;
	}

	// pre-order, children in order, until found holds limit windows
	void collect(System& sys, const Selector& sel, WindowBase& parent, size_t limit, std::vector<WindowBase*>& found)
	{
		for (const window_ptr& child : parent.getChildren())
		{
			if (found.size() >= limit)
				return;
			if (matchesUpTo(sys, sel, sel.compounds.size() - 1, *child))
				found.push_back(child.get());
			collect(sys, sel, *child, limit, found);
		}
	}

	bool isInside(const WindowBase& wnd, const WindowBase& root)
	{
		for (const WindowBase* a = wnd.getParent(); a; a = a->getParent())
		{
			if (a == &root)
				return true;
		}
		return false;
	}
}

bool parseSelector(const std::string& text, Selector& out, std::string& error)
{
	out = Selector();
	Parser parser(text, out);
	return parser.parse(error);
}

std::vector<WindowBase*> matchSelector(System& sys, const Selector& sel, WindowBase& root, bool all)
{
	std::vector<WindowBase*> found;
	if (!sel.path.empty())
	{
		WindowBase* wnd = sys.find(sel.path);
		if (wnd && isInside(*wnd, root))
			found.push_back(wnd);
	}
	else if (!sel.compounds.empty())
	{
		size_t limit = std::numeric_limits<size_t>::max();
		if (sel.hasNth)
			limit = sel.nth + 1;
		else if (!all)
			limit = 1;
		collect(sys, sel, root, limit, found);
	}

	if (sel.hasNth)
	{
		if (found.size() > sel.nth)
		{
			WindowBase* const nth = found[sel.nth];
			found.assign(1, nth);
		}
		else
			found.clear();
	}
	return found;
}

}
