// The DOM domain: the window tree as Chrome's frontend reads a document. The
// document (node 1) holds the root window; each window is an element named
// by its type, with name, text, visible and enabled as its attributes. Each
// connection that asked for the document keeps a copy of the tree in its
// Session, which the tree and attribute events keep in step (DomEvents).

#include "core.h"
#include "domain_common.h"
#include "input_mapping.h"
#include "json_text.h"
#include "session.h"

#include "guilib/src/properties.h"
#include "guilib/src/renderer.h"
#include "guilib/src/system.h"
#include "guilib/src/window.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace gui::devtools
{

namespace
{
	std::string lower(std::string text)
	{
		for (char& c : text)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return text;
	}

	// The tag attributes of a window: name and value in turn.
	std::vector<std::string> attributesOf(WindowBase& wnd)
	{
		std::vector<std::string> out = { "name", jsonSafe(wnd.getName()) };
		const props::object_ref obj = windowProperties(wnd);
		const props::property& text = obj.type().get("Text");
		if (text)
		{
			out.push_back("text");
			out.push_back(jsonSafe(propertyText(text, obj)));
		}
		if (!wnd.getVisible())
		{
			out.push_back("visible");
			out.push_back("false");
		}
		if (!wnd.getEnabled())
		{
			out.push_back("enabled");
			out.push_back("false");
		}
		return out;
	}

	// The depth of the children of a node sent to depth (-1: all of them).
	int below(int depth)
	{
		return depth < 0 ? depth : depth - 1;
	}

	// wnd as a node, its children to depth (0: none, -1: all), noted in
	// session's copy of the tree when it holds one.
	json nodeJson(Core& core, Session& session, WindowBase& wnd, int depth)
	{
		const int id = core.nodeId(wnd);
		std::vector<std::string> attributes = attributesOf(wnd);
		const std::string type = jsonSafe(wnd.getType());
		json node = {
			{ "nodeId", id },
			{ "backendNodeId", id },
			{ "nodeType", 1 },
			{ "nodeName", type },
			// the case kept, as in an XML document: Elements then shows
			// <FrameWindow>, which a type selector matches, not <framewindow>
			{ "localName", type },
			{ "nodeValue", "" },
			{ "attributes", attributes },
			{ "childNodeCount", wnd.getChildren().size() },
		};
		if (session.document)
			session.domNodes[id] = std::move(attributes);
		if (depth != 0)
		{
			json children = json::array();
			for (const window_ptr& child : wnd.getChildren())
				children.push_back(nodeJson(core, session, *child, below(depth)));
			node["children"] = std::move(children);
			if (session.document)
				session.domChildren.insert(id);
		}
		return node;
	}

	// The document node, its child the root window, to depth. An XML
	// document, as Chromium describes one: names are case-sensitive.
	json documentJson(Core& core, Session& session, int depth)
	{
		json doc = {
			{ "nodeId", Automation::kDocumentId },
			{ "backendNodeId", Automation::kDocumentId },
			{ "nodeType", 9 },
			{ "nodeName", "#document" },
			{ "localName", "" },
			{ "nodeValue", "" },
			{ "xmlVersion", "1.0" },
			{ "childNodeCount", 1 },
		};
		if (depth != 0)
		{
			doc["children"] = json::array({ nodeJson(core, session, core.system().getRootWindow(), below(depth)) });
			if (session.document)
				session.domChildren.insert(Automation::kDocumentId);
		}
		return doc;
	}

	// The copy no longer holds the children of wnd, nor anything below
	// them.
	void forgetBelow(Core& core, Session& session, WindowBase& wnd)
	{
		Automation& a = core.automation();
		if (!session.domChildren.erase(a.nodeId(wnd)))
			return;
		for (const window_ptr& child : wnd.getChildren())
		{
			session.domNodes.erase(a.nodeId(*child));
			forgetBelow(core, session, *child);
		}
	}

	// The copy no longer holds wnd, nor anything below it.
	void forget(Core& core, Session& session, WindowBase& wnd)
	{
		session.domNodes.erase(core.automation().nodeId(wnd));
		forgetBelow(core, session, wnd);
	}

	// DOM.setChildNodes with the children of wnd to depth.
	void sendChildren(Core& core, Session& session, WindowBase& wnd, int depth)
	{
		forgetBelow(core, session, wnd);
		json nodes = json::array();
		for (const window_ptr& child : wnd.getChildren())
			nodes.push_back(nodeJson(core, session, *child, below(depth)));
		const int id = core.nodeId(wnd);
		if (session.document)
			session.domChildren.insert(id);
		core.event(session, "DOM.setChildNodes", { { "parentId", id }, { "nodes", std::move(nodes) } });
	}

	// The same for the document's child, the root window.
	void sendDocumentChild(Core& core, Session& session, int depth)
	{
		WindowBase& root = core.system().getRootWindow();
		if (session.domChildren.erase(Automation::kDocumentId))
			forget(core, session, root);
		const json nodes = json::array({ nodeJson(core, session, root, below(depth)) });
		if (session.document)
			session.domChildren.insert(Automation::kDocumentId);
		core.event(session, "DOM.setChildNodes", { { "parentId", Automation::kDocumentId }, { "nodes", nodes } });
	}

	// Whether any connection holds a copy of the tree.
	bool anyDocument(Core& core)
	{
		bool any = false;
		core.forEachSession([&any](Session& s) { any = any || s.document; });
		return any;
	}

	// A depth param: -1 or from 1 up, 1 by default.
	int depthParam(Command& cmd)
	{
		const long long depth = cmd.integer("depth", 1, -1, INT_MAX);
		if (depth == 0)
			throw invalid("depth must be -1 (the whole subtree) or a positive integer");
		return static_cast<int>(depth);
	}

	// DOM.getDocument {depth = 1}: the document, to depth. The connection's
	// copy of the tree starts again from it, and DOM's events reach it.
	json getDocument(Command& cmd)
	{
		const int depth = depthParam(cmd);
		Session& s = cmd.session;
		cmd.enableDomain();
		s.document = true;
		s.domNodes.clear();
		s.domChildren.clear();
		return { { "root", documentJson(cmd.core, s, depth) } };
	}

	// DOM.disable: no more events, and the copy of the tree is dropped.
	json disable(Command& cmd)
	{
		cmd.disableDomain();
		Session& s = cmd.session;
		s.document = false;
		s.domNodes.clear();
		s.domChildren.clear();
		s.searches.clear();
		return json::object();
	}

	// DOM.requestChildNodes {nodeId, depth = 1}: DOM.setChildNodes, before
	// the reply, after the path to the node when the copy lacks it.
	json requestChildNodes(Command& cmd)
	{
		const bool document = cmd.integer("nodeId", INT_MIN, INT_MAX) == Automation::kDocumentId;
		WindowBase* wnd = document ? nullptr : &cmd.window("nodeId");
		const int depth = depthParam(cmd);
		if (document)
			sendDocumentChild(cmd.core, cmd.session, depth);
		else
		{
			pushNodePath(cmd.core, cmd.session, *wnd);
			sendChildren(cmd.core, cmd.session, *wnd, depth);
		}
		return json::object();
	}

	// The windows selector picks under the window nodeId names (the
	// document's: the root window's). CDP's querySelector takes a nodeId,
	// which it needs, and no backendNodeId.
	std::vector<WindowBase*> query(Command& cmd, bool all)
	{
		WindowBase& root = cmd.integer("nodeId", INT_MIN, INT_MAX) == Automation::kDocumentId
			? cmd.core.system().getRootWindow()
			: cmd.window("nodeId");
		const std::string selector = cmd.string("selector");
		std::string error;
		std::vector<WindowBase*> found = cmd.core.automation().query(selector, &root, all, error);
		if (!error.empty())
			throw invalid(jsonSafe(selector) + ": " + error);
		return found;
	}

	// DOM.querySelector {nodeId, selector}: the first match, 0 for none.
	json querySelector(Command& cmd)
	{
		const std::vector<WindowBase*> found = query(cmd, false);
		return { { "nodeId", found.empty() ? 0 : pushNodePath(cmd.core, cmd.session, *found.front()) } };
	}

	// DOM.querySelectorAll {nodeId, selector}: every match.
	json querySelectorAll(Command& cmd)
	{
		json ids = json::array();
		for (WindowBase* wnd : query(cmd, true))
			ids.push_back(pushNodePath(cmd.core, cmd.session, *wnd));
		return { { "nodeIds", std::move(ids) } };
	}

	// Each window in the tree from wnd down, wnd first.
	template <class F>
	void walk(WindowBase& wnd, F& f)
	{
		f(wnd);
		for (const window_ptr& child : wnd.getChildren())
			walk(*child, f);
	}

	// DOM.performSearch {query}: the windows the query picks as a selector,
	// and those whose name, type or text holds it (letter case aside), in
	// document order.
	json performSearch(Command& cmd)
	{
		const std::string text = cmd.string("query");
		Automation& a = cmd.core.automation();
		WindowBase& root = cmd.core.system().getRootWindow();
		std::string error;
		const std::vector<WindowBase*> selected = a.query(text, &root, true, error);
		const std::unordered_set<WindowBase*> picked(selected.begin(), selected.end());
		const std::string needle = lower(text);
		auto holds = [&needle](const std::string& hay) { return lower(hay).find(needle) != std::string::npos; };

		std::vector<int> ids;
		auto visit = [&](WindowBase& wnd) {
			bool match = picked.count(&wnd) != 0;
			if (!match && !needle.empty())
			{
				match = holds(wnd.getName()) || holds(wnd.getType());
				if (!match)
				{
					const props::object_ref obj = windowProperties(wnd);
					const props::property& p = obj.type().get("Text");
					match = p && holds(propertyText(p, obj));
				}
			}
			if (match)
				ids.push_back(a.nodeId(wnd));
		};
		walk(root, visit);

		Session& s = cmd.session;
		const int searchId = s.nextSearch++;
		const size_t count = ids.size();
		s.searches[searchId] = std::move(ids);
		// the oldest go past the bound: they have the lowest ids
		while (s.searches.size() > Session::kMaxSearches)
			s.searches.erase(s.searches.begin());
		return { { "searchId", std::to_string(searchId) }, { "resultCount", count } };
	}

	// The number a search id (performSearch's searchId) is written as; 0,
	// which no search has, for text that is none.
	int searchNumber(const std::string& id)
	{
		if (id.empty() || id.size() > 9 || id[0] == '0')
			return 0;
		int n = 0;
		for (const char c : id)
		{
			if (c < '0' || c > '9')
				return 0;
			n = n * 10 + (c - '0');
		}
		return n;
	}

	// DOM.getSearchResults {searchId, fromIndex, toIndex}: the results in
	// the range still alive, their paths pushed.
	json getSearchResults(Command& cmd)
	{
		const auto found = cmd.session.searches.find(searchNumber(cmd.string("searchId")));
		if (found == cmd.session.searches.end())
			throw failed("No search session with given id found");
		const long long from = cmd.integer("fromIndex", 0, INT_MAX);
		const long long to = cmd.integer("toIndex", 0, INT_MAX);
		const std::vector<int>& results = found->second;
		if (from >= to || static_cast<size_t>(to) > results.size())
			throw failed("Invalid search result range");
		// copied: pushing the paths does not touch the searches, but the
		// results are read after each push all the same
		const std::vector<int> range(results.begin() + from, results.begin() + to);
		json ids = json::array();
		for (int id : range)
		{
			if (WindowBase* wnd = cmd.core.automation().window(id))
				ids.push_back(pushNodePath(cmd.core, cmd.session, *wnd));
		}
		return { { "nodeIds", std::move(ids) } };
	}

	// DOM.discardSearchResults {searchId}
	json discardSearchResults(Command& cmd)
	{
		cmd.session.searches.erase(searchNumber(cmd.string("searchId")));
		return json::object();
	}

	// A rectangle's corners: top left, top right, bottom right, bottom
	// left.
	json quadOf(const Rect& r)
	{
		return json::array({ r.m_left, r.m_top, r.m_right, r.m_top, r.m_right, r.m_bottom, r.m_left, r.m_bottom });
	}

	// DOM.getBoxModel {nodeId | backendNodeId}: content, padding, border
	// and margin are all the window's screen box.
	json getBoxModel(Command& cmd)
	{
		const Rect box = cmd.core.automation().screenBox(cmd.node());
		const json quad = quadOf(box);
		const json model = {
			{ "content", quad },
			{ "padding", quad },
			{ "border", quad },
			{ "margin", quad },
			{ "width", std::lround(box.getWidth()) },
			{ "height", std::lround(box.getHeight()) },
		};
		return { { "model", model } };
	}

	// DOM.getContentQuads {nodeId | backendNodeId}
	json getContentQuads(Command& cmd)
	{
		return { { "quads", json::array({ quadOf(cmd.core.automation().screenBox(cmd.node())) }) } };
	}

	// DOM.getNodeBoundsInScreen {nodeId} (UI DevTools)
	json getNodeBoundsInScreen(Command& cmd)
	{
		const Rect box = cmd.core.automation().screenBox(cmd.node());
		const json bounds = {
			{ "x", std::lround(box.m_left) },
			{ "y", std::lround(box.m_top) },
			{ "width", std::lround(box.getWidth()) },
			{ "height", std::lround(box.getHeight()) },
		};
		return { { "boundsInScreen", bounds } };
	}

	// DOM.getDeviceScaleFactor (UI DevTools): the renderer's pixel scale.
	json getDeviceScaleFactor(Command& cmd)
	{
		return { { "deviceScaleFactor", cmd.core.system().getRenderer().getPixelScale() } };
	}

	std::string escapeHtml(const std::string& text)
	{
		std::string out;
		out.reserve(text.size());
		for (const char c : text)
		{
			switch (c)
			{
			case '&': out += "&amp;"; break;
			case '"': out += "&quot;"; break;
			case '<': out += "&lt;"; break;
			case '>': out += "&gt;"; break;
			default: out += c;
			}
		}
		return out;
	}

	void appendHtml(WindowBase& wnd, std::string& out)
	{
		const std::string tag = jsonSafe(wnd.getType());
		out += '<';
		out += tag;
		const std::vector<std::string> attributes = attributesOf(wnd);
		for (size_t i = 0; i + 1 < attributes.size(); i += 2)
			out += ' ' + attributes[i] + "=\"" + escapeHtml(attributes[i + 1]) + '"';
		out += '>';
		for (const window_ptr& child : wnd.getChildren())
			appendHtml(*child, out);
		out += "</" + tag + '>';
	}

	// DOM.getOuterHTML {nodeId | backendNodeId}: the subtree as tags.
	json getOuterHTML(Command& cmd)
	{
		std::string html;
		appendHtml(cmd.nodeOrDocument(), html);
		return { { "outerHTML", html } };
	}

	// DOM.setAttributeValue {nodeId, name, value}: the property of that
	// name.
	json setAttributeValue(Command& cmd)
	{
		WindowBase& wnd = cmd.window("nodeId");
		setProperties(cmd.core, wnd, { { cmd.string("name"), cmd.string("value") } });
		return json::object();
	}

	// Attributes as HTML writes them: name="value", name='value',
	// name=value or a bare name (an empty value), the five entities
	// undone in a value.
	std::vector<std::pair<std::string, std::string>> parseAttributes(const std::string& text)
	{
		std::vector<std::pair<std::string, std::string>> out;
		const size_t n = text.size();
		size_t i = 0;
		auto space = [&text](size_t at) { return std::isspace(static_cast<unsigned char>(text[at])) != 0; };
		while (true)
		{
			while (i < n && space(i))
				++i;
			if (i == n)
				break;
			const size_t start = i;
			while (i < n && !space(i) && text[i] != '=' && text[i] != '"' && text[i] != '\'')
				++i;
			if (i == start)
				throw failed("the attributes do not parse: a value with no name at column " + std::to_string(start + 1));
			const std::string name = text.substr(start, i - start);
			std::string raw;
			if (i < n && text[i] == '=')
			{
				++i;
				if (i < n && (text[i] == '"' || text[i] == '\''))
				{
					const char quote = text[i++];
					const size_t end = text.find(quote, i);
					if (end == std::string::npos)
						throw failed("the attributes do not parse: the value of " + jsonSafe(name) + " has no closing quote");
					raw = text.substr(i, end - i);
					i = end + 1;
				}
				else
				{
					const size_t from = i;
					while (i < n && !space(i))
						++i;
					raw = text.substr(from, i - from);
				}
			}
			static const std::pair<const char*, char> kEntities[] = {
				{ "&amp;", '&' }, { "&quot;", '"' }, { "&apos;", '\'' }, { "&lt;", '<' }, { "&gt;", '>' },
			};
			std::string value;
			for (size_t at = 0; at < raw.size();)
			{
				bool replaced = false;
				for (const auto& entity : kEntities)
				{
					const std::string written = entity.first;
					if (raw.compare(at, written.size(), written) == 0)
					{
						value += entity.second;
						at += written.size();
						replaced = true;
						break;
					}
				}
				if (!replaced)
					value += raw[at++];
			}
			out.emplace_back(name, value);
		}
		return out;
	}

	// DOM.setAttributesAsText {nodeId, text, name}: the properties the
	// attributes in text name. name, when the text leaves it out, is
	// removed: visible and enabled become true, any other empty. name
	// itself cannot go: a window without a name drops out of paths and #id
	// selectors.
	json setAttributesAsText(Command& cmd)
	{
		WindowBase& wnd = cmd.window("nodeId");
		std::vector<std::pair<std::string, std::string>> values = parseAttributes(cmd.string("text"));
		const std::string removed = cmd.string("name", "");
		if (!removed.empty())
		{
			const std::string key = lower(removed);
			const bool kept = std::any_of(values.begin(), values.end(),
				[&key](const std::pair<std::string, std::string>& v) { return lower(v.first) == key; });
			if (!kept && key == "name")
				throw failed("name cannot be removed: a window without one drops out of paths and #id selectors");
			if (!kept)
				values.emplace_back(removed, key == "visible" || key == "enabled" ? "true" : "");
		}
		setProperties(cmd.core, wnd, values);
		return json::object();
	}

	// DOM.pushNodesByBackendIdsToFrontend {backendNodeIds}: the same ids,
	// their paths pushed; 0 for one with no window.
	json pushNodesByBackendIdsToFrontend(Command& cmd)
	{
		json ids = json::array();
		for (const json& id : cmd.array("backendNodeIds"))
		{
			if (!id.is_number_integer())
				throw invalid("backendNodeIds must hold integers");
			const long long n = id.get<long long>();
			WindowBase* wnd = n > Automation::kDocumentId && n <= INT_MAX ? cmd.core.automation().window(static_cast<int>(n)) : nullptr;
			if (n == Automation::kDocumentId)
				ids.push_back(Automation::kDocumentId);
			else
				ids.push_back(wnd ? pushNodePath(cmd.core, cmd.session, *wnd) : 0);
		}
		return { { "nodeIds", std::move(ids) } };
	}

	// The field key of event (a param), checked as Command checks params.
	const json* field(const json& event, const char* key)
	{
		const auto it = event.find(key);
		return it == event.end() || it->is_null() ? nullptr : &*it;
	}

	std::string fieldString(const json& event, const char* key, const char* fallback)
	{
		const json* value = field(event, key);
		if (!value)
			return fallback;
		if (!value->is_string())
			throw invalid(std::string("event.") + key + " must be a string");
		return value->get<std::string>();
	}

	long long fieldInteger(const json& event, const char* key, long long min, long long max)
	{
		const json* value = field(event, key);
		if (!value || !value->is_number_integer())
			throw invalid(std::string("event.") + key + " must be an integer");
		const long long n = value->is_number_unsigned() && value->get<uint64_t>() > static_cast<uint64_t>(max)
			? max + 1
			: value->get<long long>();
		if (n < min || n > max)
			throw invalid(std::string("event.") + key + " must be from " + std::to_string(min) + " to " + std::to_string(max));
		return n;
	}

	const json& eventParam(Command& cmd)
	{
		if (!cmd.has("event"))
			throw invalid("event is missing");
		return cmd.object("event");
	}

	// DOM.dispatchMouseEvent {nodeId, event: {type, x, y, button,
	// wheelDirection}} (UI DevTools): x and y from the node's top left, in
	// GUI units. Everything is checked before any input goes.
	json dispatchMouseEvent(Command& cmd)
	{
		WindowBase& wnd = cmd.node();
		const json& event = eventParam(cmd);
		const std::string type = fieldString(event, "type", "");
		const double x = numberField(event, "x", "event.", false);
		const double y = numberField(event, "y", "event.", false);
		const std::string buttonName = fieldString(event, "button", "none");
		const std::string direction = fieldString(event, "wheelDirection", "none");

		const int button = mouseButton(buttonName, "event.button");

		const bool press = type == "mousePressed";
		const bool release = type == "mouseReleased";
		const bool wheel = type == "mouseWheel";
		const bool move = type == "mouseMoved" || type == "mouseDragged" || type == "mouseEntered" || type == "mouseExited";
		if (!press && !release && !wheel && !move)
			throw invalid("event.type must be mousePressed, mouseReleased, mouseMoved, mouseDragged, mouseEntered, mouseExited or mouseWheel");
		if ((press || release) && button < 0)
			throw invalid("event.button must be left, middle or right for " + type);
		MouseInput input;
		input.button = button;
		if (press)
			input.kind = MouseInput::Press;
		else if (release)
			input.kind = MouseInput::Release;
		else if (wheel)
		{
			input.kind = MouseInput::Wheel;
			if (direction == "up")
				input.delta = 1;
			else if (direction == "down")
				input.delta = -1;
			else
				throw invalid("event.wheelDirection must be up or down: gamegui has no wheel to the side");
		}

		Automation& a = cmd.core.automation();
		// the move and the button: one event, one step
		const Automation::StepBatch batch(a);
		sendMouse(cmd, a.screenBox(wnd).getPosition() + point(static_cast<float>(x), static_cast<float>(y)), input);
		return json::object();
	}

	// DOM.dispatchKeyEvent {nodeId, event: {type, keyCode, key, isChar}}
	// (UI DevTools): to the window that has the focus, as a host's keys
	// go. A character (isChar) is typed on keyPressed; other keys go down
	// on keyPressed and up on keyReleased, keyCode a Windows virtual key.
	json dispatchKeyEvent(Command& cmd)
	{
		cmd.node();
		const json& event = eventParam(cmd);
		const std::string type = fieldString(event, "type", "");
		if (type != "keyPressed" && type != "keyReleased")
			throw invalid("event.type must be keyPressed or keyReleased");
		const json* isChar = field(event, "isChar");
		if (isChar && !isChar->is_boolean())
			throw invalid("event.isChar must be a boolean");
		Automation& a = cmd.core.automation();
		const Automation::StepBatch batch(a);
		if (isChar && isChar->get<bool>())
		{
			const long long code = fieldInteger(event, "key", 1, 0x10FFFF);
			if (code >= 0xD800 && code <= 0xDFFF)
				throw invalid("event.key must be a character, not a surrogate");
			if (type == "keyPressed")
				acted(a.text(utf8(static_cast<unsigned>(code))));
			return json::object();
		}
		// a key the connection holds down goes up when it closes, as the
		// Input domain's do (inputClosed)
		const int code = static_cast<int>(fieldInteger(event, "keyCode", 1, 255));
		const EventArgs::Keys key = static_cast<EventArgs::Keys>(code);
		if (type == "keyPressed")
		{
			acted(a.keyDown(key));
			cmd.session.keysDown.insert(code);
		}
		else
		{
			cmd.session.keysDown.erase(code);
			acted(a.keyUp(key));
		}
		return json::object();
	}
}

void DomEvents::childAdded(WindowBase& parent, WindowBase& child, size_t index)
{
	if (!anyDocument(m_core))
		return;
	const int parentId = m_core.automation().nodeId(parent);
	m_core.forEachSession([&](Session& s) {
		if (!s.document)
			return;
		if (s.domChildren.count(parentId))
		{
			const int previous = index > 0 && index <= parent.getChildren().size()
				? m_core.nodeId(*parent.getChildren()[index - 1])
				: 0;
			json node = nodeJson(m_core, s, child, 0);
			m_core.event(s, "DOM.childNodeInserted",
				{ { "parentNodeId", parentId }, { "previousNodeId", previous }, { "node", std::move(node) } });
		}
		else if (s.domNodes.count(parentId))
			m_core.event(s, "DOM.childNodeCountUpdated", { { "nodeId", parentId }, { "childNodeCount", parent.getChildren().size() } });
	});
}

void DomEvents::childRemoved(WindowBase& parent, WindowBase& child)
{
	if (!anyDocument(m_core))
		return;
	Automation& a = m_core.automation();
	const int parentId = a.nodeId(parent);
	const int childId = a.nodeId(child);
	m_core.forEachSession([&](Session& s) {
		if (!s.document)
			return;
		if (s.domChildren.count(parentId))
		{
			forget(m_core, s, child);
			m_core.event(s, "DOM.childNodeRemoved", { { "parentNodeId", parentId }, { "nodeId", childId } });
		}
		else if (s.domNodes.count(parentId))
			m_core.event(s, "DOM.childNodeCountUpdated", { { "nodeId", parentId }, { "childNodeCount", parent.getChildren().size() } });
	});
}

void DomEvents::childMoved(WindowBase& parent, WindowBase& child, size_t index)
{
	if (!anyDocument(m_core))
		return;
	Automation& a = m_core.automation();
	const int parentId = a.nodeId(parent);
	const int childId = a.nodeId(child);
	m_core.forEachSession([&](Session& s) {
		if (!s.document || !s.domChildren.count(parentId))
			return;
		// removed where it was, inserted where it is: the frontend has no
		// move
		forget(m_core, s, child);
		m_core.event(s, "DOM.childNodeRemoved", { { "parentNodeId", parentId }, { "nodeId", childId } });
		const int previous = index > 0 && index <= parent.getChildren().size()
			? m_core.nodeId(*parent.getChildren()[index - 1])
			: 0;
		json node = nodeJson(m_core, s, child, 0);
		m_core.event(s, "DOM.childNodeInserted",
			{ { "parentNodeId", parentId }, { "previousNodeId", previous }, { "node", std::move(node) } });
	});
}

void DomEvents::destroyed(WindowBase& wnd)
{
	Automation& a = m_core.automation();
	// the automation drops a highlight on it; the connection that set it
	// lets go too (Overlay). By the id it has, if any: one is not given out
	// now.
	m_core.forEachSession([&a, &wnd](Session& s) {
		if (s.highlighted && a.window(s.highlighted) == &wnd)
			s.highlighted = 0;
	});
	if (!anyDocument(m_core))
		return;
	const int id = a.nodeId(wnd);

	// The document's child: System::reset dropped the root window, and its
	// tree goes with it unannounced (no childRemoved; the new root joins no
	// parent, so no childAdded either). A window with no parent that a copy
	// holds is that child: one removed from the tree left the copies then.
	// Every copy goes, and the connections that enabled DOM hear
	// documentUpdated: the frontend asks for the document again, and by
	// then it holds the new root.
	bool documentChild = false;
	if (!wnd.getParentConst())
	{
		m_core.forEachSession([id, &documentChild](Session& s) {
			documentChild = documentChild ||
				(s.document && s.domChildren.count(Automation::kDocumentId) && s.domNodes.count(id));
		});
	}
	if (documentChild)
	{
		m_core.forEachSession([](Session& s) {
			s.document = false;
			s.domNodes.clear();
			s.domChildren.clear();
			s.searches.clear();
		});
		m_core.emit("DOM", "DOM.documentUpdated", json::object());
		return;
	}

	// out of the tree already (a window in it is held by its parent);
	// what a copy still holds of it goes
	m_core.forEachSession([id](Session& s) {
		s.domNodes.erase(id);
		s.domChildren.erase(id);
	});
}

namespace
{
	// attributeModified for each attribute of now that told differs in or
	// lacks, attributeRemoved for each it has that now lacks; told becomes
	// now.
	void compareNode(Core& core, Session& session, int id, std::vector<std::string>& told, const std::vector<std::string>& now)
	{
		if (told == now)
			return;
		auto valueIn = [](const std::vector<std::string>& attributes, const std::string& name) -> const std::string* {
			for (size_t i = 0; i + 1 < attributes.size(); i += 2)
				if (attributes[i] == name)
					return &attributes[i + 1];
			return nullptr;
		};
		for (size_t i = 0; i + 1 < now.size(); i += 2)
		{
			const std::string* was = valueIn(told, now[i]);
			if (!was || *was != now[i + 1])
				core.event(session, "DOM.attributeModified", { { "nodeId", id }, { "name", now[i] }, { "value", now[i + 1] } });
		}
		for (size_t i = 0; i + 1 < told.size(); i += 2)
		{
			if (!valueIn(now, told[i]))
				core.event(session, "DOM.attributeRemoved", { { "nodeId", id }, { "name", told[i] } });
		}
		told = now;
	}
}

void DomEvents::compareAttributes()
{
	if (!anyDocument(m_core))
		return;
	Automation& a = m_core.automation();
	// each window's attributes read once, however many copies hold it
	std::unordered_map<int, std::vector<std::string>> read;
	m_core.forEachSession([&](Session& s) {
		if (!s.document)
			return;
		// in the order of the ids, so that the events come in an order
		// that does not change from run to run
		std::vector<int> ids;
		ids.reserve(s.domNodes.size());
		for (const auto& entry : s.domNodes)
			ids.push_back(entry.first);
		std::sort(ids.begin(), ids.end());
		for (int id : ids)
		{
			WindowBase* wnd = a.window(id);
			if (!wnd)
				continue;
			auto found = read.find(id);
			if (found == read.end())
				found = read.emplace(id, attributesOf(*wnd)).first;
			compareNode(m_core, s, id, s.domNodes[id], found->second);
		}
	});
}

void DomEvents::compareAttributes(WindowBase& wnd)
{
	if (!anyDocument(m_core))
		return;
	const int id = m_core.automation().nodeId(wnd);
	const std::vector<std::string> now = attributesOf(wnd);
	m_core.forEachSession([&](Session& s) {
		if (!s.document)
			return;
		const auto found = s.domNodes.find(id);
		if (found != s.domNodes.end())
			compareNode(m_core, s, id, found->second, now);
	});
}

int pushNodePath(Core& core, Session& session, WindowBase& wnd)
{
	const int id = core.nodeId(wnd);
	if (!session.document || id <= 0 || session.domNodes.count(id))
		return id;

	// the windows above wnd, the root window first
	WindowBase& root = core.system().getRootWindow();
	std::vector<WindowBase*> path;
	for (WindowBase* p = wnd.getParentConst(); p; p = p->getParentConst())
		path.push_back(p);
	const WindowBase* top = path.empty() ? &wnd : path.back();
	if (top != &root)
		return id;	// out of the root window's tree: no path to it
	std::reverse(path.begin(), path.end());

	if (!session.domChildren.count(Automation::kDocumentId))
		sendDocumentChild(core, session, 1);
	for (WindowBase* p : path)
	{
		if (!session.domChildren.count(core.automation().nodeId(*p)))
			sendChildren(core, session, *p, 1);
	}
	return id;
}

void addDomMethods(Methods& m)
{
	m["DOM.getDocument"] = &getDocument;
	m["DOM.disable"] = &disable;
	m["DOM.requestChildNodes"] = &requestChildNodes;
	m["DOM.querySelector"] = &querySelector;
	m["DOM.querySelectorAll"] = &querySelectorAll;
	m["DOM.performSearch"] = &performSearch;
	m["DOM.getSearchResults"] = &getSearchResults;
	m["DOM.discardSearchResults"] = &discardSearchResults;
	m["DOM.getBoxModel"] = &getBoxModel;
	m["DOM.getContentQuads"] = &getContentQuads;
	m["DOM.getNodeBoundsInScreen"] = &getNodeBoundsInScreen;
	m["DOM.getDeviceScaleFactor"] = &getDeviceScaleFactor;
	m["DOM.getOuterHTML"] = &getOuterHTML;
	m["DOM.setAttributeValue"] = &setAttributeValue;
	m["DOM.setAttributesAsText"] = &setAttributesAsText;
	m["DOM.pushNodesByBackendIdsToFrontend"] = &pushNodesByBackendIdsToFrontend;
	m["DOM.dispatchMouseEvent"] = &dispatchMouseEvent;
	m["DOM.dispatchKeyEvent"] = &dispatchKeyEvent;
}

}
