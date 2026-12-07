// The CSS domain: a window's registered properties as its inline style, one
// declaration per property, "Name: value;", on one line. The style sheet of
// node <id> is "node-<id>". setStyleTexts sets the properties whose values
// changed, through the props registry, as a PropertyList edit does.

#include "core.h"
#include "domain_common.h"
#include "json_text.h"
#include "session.h"

#include "guilib/src/properties.h"
#include "guilib/src/states.h"
#include "guilib/src/window.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace gui::devtools
{

namespace
{
	// A value as a declaration writes it: in double quotes, with \ escapes,
	// when it is empty, begins or ends with a space, or holds what would
	// end the declaration or start a comment.
	std::string written(const std::string& value)
	{
		bool quote = value.empty() || value.front() == ' ' || value.back() == ' ';
		for (size_t i = 0; !quote && i < value.size(); ++i)
		{
			const unsigned char c = static_cast<unsigned char>(value[i]);
			quote = c < 0x20 || c == 0x7F || c == ';' || c == '"' || c == '\'' || c == '\\' || c == '{' || c == '}' ||
				(c == '/' && i + 1 < value.size() && value[i + 1] == '*');
		}
		if (!quote)
			return value;
		std::string out = "\"";
		for (const char ch : value)
		{
			const unsigned char c = static_cast<unsigned char>(ch);
			switch (c)
			{
			case '"': out += "\\\""; break;
			case '\\': out += "\\\\"; break;
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\t': out += "\\t"; break;
			default:
				if (c < 0x20 || c == 0x7F)
				{
					char hex[8];
					std::snprintf(hex, sizeof(hex), "\\x%02X", static_cast<unsigned>(c));
					out += hex;
				}
				else
					out += ch;
			}
		}
		out += '"';
		return out;
	}

	json range(size_t start, size_t end)
	{
		return { { "startLine", 0 }, { "startColumn", start }, { "endLine", 0 }, { "endColumn", end } };
	}

	std::string sheetOf(int id)
	{
		return "node-" + std::to_string(id);
	}

	// The inline style of wnd: CSSStyle, each declaration's range in
	// UTF-16 units into cssText.
	json inlineStyle(Core& core, WindowBase& wnd)
	{
		const props::object_ref obj = windowProperties(wnd);
		std::string cssText;
		size_t units = 0;
		json properties = json::array();
		for (const props::property* p : propertiesOf(obj))
		{
			const std::string name = jsonSafe(p->name);
			const std::string value = written(jsonSafe(propertyText(*p, obj)));
			const std::string text = name + ": " + value + ";";
			if (!cssText.empty())
			{
				cssText += ' ';
				++units;
			}
			const size_t start = units;
			cssText += text;
			units += utf16Length(text);
			properties.push_back({
				{ "name", name },
				{ "value", value },
				{ "text", text },
				{ "implicit", false },
				{ "disabled", false },
				{ "range", range(start, units) },
			});
		}
		return {
			{ "styleSheetId", sheetOf(core.nodeId(wnd)) },
			{ "cssProperties", std::move(properties) },
			{ "shorthandEntries", json::array() },
			{ "cssText", cssText },
			{ "range", range(0, units) },
		};
	}

	// The window of a style sheet id, "node-<id>": its errors those of
	// Command::window for the node.
	WindowBase& sheetWindow(Command& cmd, const std::string& sheet)
	{
		static const std::string kPrefix = "node-";
		const std::string digits = sheet.compare(0, kPrefix.size(), kPrefix) == 0 ? sheet.substr(kPrefix.size()) : std::string();
		const bool number = !digits.empty() && digits.size() <= 9 &&
			std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; });
		if (!number)
			throw failed("No style sheet with given id found");
		const json params = { { "nodeId", std::stoi(digits) } };
		Command node(cmd.core, cmd.session, cmd.method, json(), params);
		return node.window();
	}

	// "name: value; ..." as pairs. Comments are skipped; a value in
	// quotes has its escapes undone.
	std::vector<std::pair<std::string, std::string>> parseDeclarations(const std::string& text)
	{
		std::vector<std::pair<std::string, std::string>> out;
		const size_t n = text.size();
		size_t i = 0;
		auto space = [&text](size_t at) { return std::isspace(static_cast<unsigned char>(text[at])) != 0; };
		auto comment = [&text, n](size_t at) { return at + 1 < n && text[at] == '/' && text[at + 1] == '*'; };
		auto skipComment = [&text](size_t at) {
			const size_t end = text.find("*/", at + 2);
			if (end == std::string::npos)
				throw failed("the style does not parse: a comment with no end");
			return end + 2;
		};
		auto trim = [](std::string s) {
			while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
				s.pop_back();
			size_t from = 0;
			while (from < s.size() && std::isspace(static_cast<unsigned char>(s[from])))
				++from;
			return s.substr(from);
		};

		while (i < n)
		{
			// between declarations: space, comments and stray semicolons
			if (space(i) || text[i] == ';')
			{
				++i;
				continue;
			}
			if (comment(i))
			{
				i = skipComment(i);
				continue;
			}

			// the name, up to the colon
			std::string name;
			while (i < n && text[i] != ':' && text[i] != ';')
			{
				if (comment(i))
				{
					i = skipComment(i);
					continue;
				}
				name += text[i++];
			}
			name = trim(name);
			if (i == n || text[i] != ':')
				throw failed("the style does not parse: \"" + jsonSafe(name) + "\" has no colon");
			if (name.empty())
				throw failed("the style does not parse: a value with no name");
			++i;

			// the value, up to the semicolon
			std::string value;
			while (i < n && space(i))
				++i;
			if (i < n && (text[i] == '"' || text[i] == '\''))
			{
				const char quote = text[i++];
				bool closed = false;
				while (i < n && !closed)
				{
					const char c = text[i++];
					if (c == quote)
						closed = true;
					else if (c != '\\')
						value += c;
					else if (i < n)
					{
						const char e = text[i++];
						if (e == 'n')
							value += '\n';
						else if (e == 'r')
							value += '\r';
						else if (e == 't')
							value += '\t';
						else if (e == 'x' && i + 1 < n && std::isxdigit(static_cast<unsigned char>(text[i])) &&
							std::isxdigit(static_cast<unsigned char>(text[i + 1])))
						{
							value += static_cast<char>(std::stoi(text.substr(i, 2), nullptr, 16));
							i += 2;
						}
						else
							value += e;
					}
				}
				if (!closed)
					throw failed("the style does not parse: the value of " + jsonSafe(name) + " has no closing quote");
				while (i < n && (space(i) || comment(i)))
					i = space(i) ? i + 1 : skipComment(i);
				if (i < n && text[i] != ';')
					throw failed("the style does not parse: text after the quoted value of " + jsonSafe(name));
			}
			else
			{
				while (i < n && text[i] != ';')
				{
					if (comment(i))
					{
						i = skipComment(i);
						continue;
					}
					value += text[i++];
				}
				value = trim(value);
			}
			out.emplace_back(name, value);
		}
		return out;
	}

	// A property's value as it was before an edit, to put back.
	struct Undo
	{
		window_ptr wnd;
		const props::property* property;
		std::string text;
	};

	// Sets the properties of wnd whose values changed, noting each in
	// undo. Throws, having set nothing, for a name wnd has no property
	// for; throws for a value refused (what it set is in undo).
	void apply(WindowBase& wnd, const std::vector<std::pair<std::string, std::string>>& values, std::vector<Undo>& undo)
	{
		const props::object_ref obj = windowProperties(wnd);
		// the values the edit was made against: a property that another
		// one's change moves (Area with Pos) is not set back by its old
		// value further on
		std::vector<std::pair<const props::property*, std::string>> found;
		for (const auto& value : values)
		{
			const props::property* p = findProperty(obj, value.first);
			if (!p)
				throw failed(jsonSafe(wnd.getType()) + " has no property " + jsonSafe(value.first));
			found.emplace_back(p, jsonSafe(propertyText(*p, obj)));
		}
		for (size_t i = 0; i < values.size(); ++i)
		{
			const props::property& p = *found[i].first;
			const std::string& value = values[i].second;
			if (value == found[i].second)
				continue;
			const std::string before = propertyText(p, obj);
			if (p.is_read_only())
				throw failed(jsonSafe(p.name) + " is read-only: it stays \"" + jsonSafe(before) + "\"");
			if (!setPropertyText(p, obj, value))
				throw failed(jsonSafe(p.name) + " does not take \"" + jsonSafe(value) + "\": it stays \"" + jsonSafe(before) + "\"");
			undo.push_back(Undo{ wnd.ptr(), &p, before });
		}
	}

	// Puts back what undo noted, the last change first.
	void rollBack(std::vector<Undo>& undo)
	{
		for (auto it = undo.rbegin(); it != undo.rend(); ++it)
			setPropertyText(*it->property, windowProperties(*it->wnd), it->text);
		undo.clear();
	}

	// The connections hear of a change to wnd's properties: its tag
	// attributes (DOM), and its style sheet (CSS, to those that enabled it).
	void changed(Core& core, WindowBase& wnd)
	{
		core.dom().compareAttributes(wnd);
		core.forEachSession([&core, &wnd](Session& s) {
			if (s.domains.count("CSS"))
				core.event(s, "CSS.styleSheetChanged", { { "styleSheetId", sheetOf(core.nodeId(wnd)) } });
		});
	}

	// The windows undo names, each once, in the order of their first
	// change.
	std::vector<window_ptr> windowsOf(const std::vector<Undo>& undo)
	{
		std::vector<window_ptr> out;
		for (const Undo& u : undo)
			if (std::find(out.begin(), out.end(), u.wnd) == out.end())
				out.push_back(u.wnd);
		return out;
	}

	// A pseudo-class of the :hov box, as a State bit; 0 for one gamegui
	// has no state for (visited, target, ...).
	unsigned short forcedState(const std::string& pseudo)
	{
		if (pseudo == "hover")
			return State::Hovered;
		if (pseudo == "active")
			return State::Pressed;
		if (pseudo == "focus" || pseudo == "focus-visible" || pseudo == "focus-within")
			return State::Focused;
		if (pseudo == "checked")
			return State::Checked;
		if (pseudo == "disabled")
			return State::Disabled;
		return 0;
	}

	// The states every connection but skip forces on node id.
	unsigned short forcedByAll(Core& core, int id, const Session* skip)
	{
		unsigned short bits = 0;
		core.forEachSession([&](Session& s) {
			if (&s == skip)
				return;
			const auto it = s.forcedStates.find(id);
			if (it != s.forcedStates.end())
				bits = (unsigned short)(bits | it->second);
		});
		return bits;
	}

	// CSS.forcePseudoState {nodeId, forcedPseudoClasses}: the window shows
	// the states as if set, for its styles alone, until the list changes
	// or the connection closes. A list replaces the connection's last one.
	json forcePseudoState(Command& cmd)
	{
		WindowBase& wnd = cmd.window("nodeId");
		const json& classes = cmd.array("forcedPseudoClasses");
		unsigned short bits = 0;
		for (const json& c : classes)
			if (c.is_string())
				bits = (unsigned short)(bits | forcedState(c.get<std::string>()));
		const int id = cmd.core.nodeId(wnd);
		if (bits)
			cmd.session.forcedStates[id] = bits;
		else
			cmd.session.forcedStates.erase(id);
		wnd.setForcedStates(forcedByAll(cmd.core, id, nullptr));
		return json::object();
	}

	// CSS.getMatchedStylesForNode {nodeId}: the inline style alone.
	json getMatchedStylesForNode(Command& cmd)
	{
		return {
			{ "inlineStyle", inlineStyle(cmd.core, cmd.window("nodeId")) },
			{ "matchedCSSRules", json::array() },
			{ "pseudoElements", json::array() },
			{ "inherited", json::array() },
			{ "cssKeyframesRules", json::array() },
		};
	}

	// CSS.getComputedStyleForNode {nodeId}: the same properties, their
	// values as the properties give them.
	json getComputedStyleForNode(Command& cmd)
	{
		WindowBase& wnd = cmd.window("nodeId");
		const props::object_ref obj = windowProperties(wnd);
		json list = json::array();
		for (const props::property* p : propertiesOf(obj))
			list.push_back({ { "name", jsonSafe(p->name) }, { "value", jsonSafe(propertyText(*p, obj)) } });
		return { { "computedStyle", std::move(list) } };
	}

	// CSS.getStyleSheetText {styleSheetId}: the inline style's cssText.
	json getStyleSheetText(Command& cmd)
	{
		WindowBase& wnd = sheetWindow(cmd, cmd.string("styleSheetId"));
		return { { "text", inlineStyle(cmd.core, wnd)["cssText"] } };
	}

	// CSS.setStyleTexts {edits: [{styleSheetId, range, text}]}: each
	// edit's text is the whole style, as the frontend sends it; the
	// properties whose values it changes are set. A refused value fails
	// the call, and every property is put back.
	json setStyleTexts(Command& cmd)
	{
		if (!cmd.has("edits"))
			throw ProtocolError{ kInvalidParams, "edits is missing" };
		// read and checked whole before anything is set
		std::vector<std::pair<window_ptr, std::vector<std::pair<std::string, std::string>>>> edits;
		for (const json& edit : cmd.array("edits"))
		{
			if (!edit.is_object())
				throw ProtocolError{ kInvalidParams, "edits must hold objects" };
			const json params = { { "styleSheetId", edit.value("styleSheetId", json()) }, { "text", edit.value("text", json()) } };
			Command fields(cmd.core, cmd.session, cmd.method, json(), params);
			WindowBase& wnd = sheetWindow(cmd, fields.string("styleSheetId"));
			edits.emplace_back(wnd.ptr(), parseDeclarations(fields.string("text")));
		}

		std::vector<Undo> undo;
		try
		{
			for (const auto& edit : edits)
				apply(*edit.first, edit.second, undo);
		}
		catch (const ProtocolError&)
		{
			rollBack(undo);
			throw;
		}
		for (const window_ptr& wnd : windowsOf(undo))
			changed(cmd.core, *wnd);

		json styles = json::array();
		for (const auto& edit : edits)
			styles.push_back(inlineStyle(cmd.core, *edit.first));
		return { { "styles", std::move(styles) } };
	}

	// CSS.takeComputedStyleUpdates: none are tracked.
	json takeComputedStyleUpdates(Command&)
	{
		return { { "nodeIds", json::array() } };
	}
}

std::vector<const props::property*> propertiesOf(const props::object_ref& obj)
{
	std::vector<const props::property*> list;
	obj.type().for_each([&list](const props::property& p) { list.push_back(&p); });
	std::stable_sort(list.begin(), list.end(), [](const props::property* a, const props::property* b) {
		return std::lexicographical_compare(a->name.begin(), a->name.end(), b->name.begin(), b->name.end(),
			[](unsigned char x, unsigned char y) { return std::tolower(x) < std::tolower(y); });
	});
	return list;
}

void setProperties(Core& core, WindowBase& wnd, const std::vector<std::pair<std::string, std::string>>& values)
{
	const window_ptr held = wnd.ptr();
	std::vector<Undo> undo;
	try
	{
		apply(wnd, values, undo);
	}
	catch (const ProtocolError&)
	{
		rollBack(undo);
		throw;
	}
	if (!undo.empty())
		changed(core, wnd);
}

void forcedStatesClosed(Core& core, Session& session)
{
	for (const auto& entry : session.forcedStates)
		if (WindowBase* wnd = core.automation().window(entry.first))
			wnd->setForcedStates(forcedByAll(core, entry.first, &session));
	session.forcedStates.clear();
}

void addCssMethods(Methods& m)
{
	m["CSS.forcePseudoState"] = &forcePseudoState;
	m["CSS.getMatchedStylesForNode"] = &getMatchedStylesForNode;
	m["CSS.getComputedStyleForNode"] = &getComputedStyleForNode;
	m["CSS.getStyleSheetText"] = &getStyleSheetText;
	m["CSS.setStyleTexts"] = &setStyleTexts;
	m["CSS.takeComputedStyleUpdates"] = &takeComputedStyleUpdates;
}

}
