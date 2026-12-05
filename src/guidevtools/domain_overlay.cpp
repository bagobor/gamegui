// The Overlay domain: the automation's highlight and pick mode, as the
// frontend's hover highlight and its "select an element" (inspect mode).
// DOM.highlightNode and DOM.hideHighlight are the same methods.

#include "core.h"
#include "session.h"

#include "guilib/src/system.h"
#include "guilib/src/window.h"

#include <climits>
#include <initializer_list>
#include <string>
#include <vector>

namespace gui::devtools
{

namespace
{
	ProtocolError invalid(const std::string& what)
	{
		return ProtocolError{ kInvalidParams, what };
	}

	// The frontend's default content colour, the one pick mode uses too.
	const Color kContent(111.f / 255.f, 168.f / 255.f, 220.f / 255.f, 0.66f);
	const Color kBorder(111.f / 255.f, 168.f / 255.f, 220.f / 255.f, 1.f);

	// highlightConfig[key], an RGBA {r, g, b: 0..255, a: 0..1 = 1}, or
	// fallback when absent.
	Color colorOf(const json& config, const char* key, const Color& fallback)
	{
		const auto it = config.find(key);
		if (it == config.end() || it->is_null())
			return fallback;
		const std::string where = std::string("highlightConfig.") + key;
		if (!it->is_object())
			throw invalid(where + " must be an object");
		float channels[3] = {};
		const char* const names[3] = { "r", "g", "b" };
		for (int i = 0; i < 3; ++i)
		{
			const auto c = it->find(names[i]);
			if (c == it->end() || !c->is_number_integer() || c->get<long long>() < 0 || c->get<long long>() > 255)
				throw invalid(where + "." + names[i] + " must be an integer from 0 to 255");
			channels[i] = static_cast<float>(c->get<long long>()) / 255.f;
		}
		float alpha = 1.f;
		const auto a = it->find("a");
		if (a != it->end() && !a->is_null())
		{
			if (!a->is_number() || !(a->get<double>() >= 0.0 && a->get<double>() <= 1.0))
				throw invalid(where + ".a must be a number from 0 to 1");
			alpha = static_cast<float>(a->get<double>());
		}
		return Color(channels[0], channels[1], channels[2], alpha);
	}

	// The window nodeId, else backendNodeId, names; the document's (1) is
	// the root window.
	WindowBase& target(Command& cmd)
	{
		for (const char* key : { "nodeId", "backendNodeId" })
		{
			if (!cmd.has(key))
				continue;
			if (cmd.integer(key, INT_MIN, INT_MAX) == Automation::kDocumentId)
				return cmd.core.system().getRootWindow();
			return cmd.window(key);
		}
		return cmd.node();
	}

	void attachedOrThrow(Core& core)
	{
		if (!core.attached())
			throw ProtocolError{ kServerError, "the automation is detached from its system: nothing is drawn" };
	}

	// Overlay.highlightNode and DOM.highlightNode {highlightConfig, nodeId
	// | backendNodeId}: the window's box filled with contentColor and
	// outlined with borderColor.
	json highlightNode(Command& cmd)
	{
		WindowBase& wnd = target(cmd);
		const json& config = cmd.object("highlightConfig");
		const Color fill = colorOf(config, "contentColor", kContent);
		const Color border = colorOf(config, "borderColor", kBorder);
		attachedOrThrow(cmd.core);
		cmd.core.automation().setHighlight(&wnd, fill, border);
		// one highlight: the connection that set it last owns it
		cmd.core.forEachSession([](Session& s) { s.highlighted = 0; });
		cmd.session.highlighted = cmd.core.nodeId(cmd.session, wnd);
		return json::object();
	}

	// Overlay.hideHighlight and DOM.hideHighlight
	json hideHighlight(Command& cmd)
	{
		cmd.core.automation().clearHighlight();
		cmd.core.forEachSession([](Session& s) { s.highlighted = 0; });
		return json::object();
	}

	// Whether a connection other than none is in inspect mode.
	bool anyInspecting(Core& core)
	{
		bool any = false;
		core.forEachSession([&any](Session& s) { any = any || s.inspecting; });
		return any;
	}

	// Overlay.setInspectMode {mode, highlightConfig}: searchForNode (and
	// searchForUAShadowDOM, the same here) turns the automation's pick mode
	// on for this connection; none turns it off, once no other connection
	// wants it. The window under the pointer goes to the connections in
	// inspect mode as nodeHighlightRequested; the one picked as
	// inspectNodeRequested, which ends their inspect mode.
	json setInspectMode(Command& cmd)
	{
		const std::string mode = cmd.string("mode");
		Core* core = &cmd.core;
		Automation& a = cmd.core.automation();
		if (mode == "none")
		{
			cmd.session.inspecting = false;
			if (!anyInspecting(*core) && a.pickMode())
				a.setPickMode(false, nullptr, nullptr);
			return json::object();
		}
		if (mode != "searchForNode" && mode != "searchForUAShadowDOM")
			throw invalid("mode " + mode + " is not one gamegui has: searchForNode or none");
		attachedOrThrow(cmd.core);

		cmd.session.inspecting = true;
		auto hovered = [core](WindowBase* wnd) {
			if (!wnd)
				return;
			core->forEachSession([core, wnd](Session& s) {
				if (s.inspecting)
					core->event(s, "Overlay.nodeHighlightRequested", { { "nodeId", pushNodePath(*core, s, *wnd) } });
			});
		};
		auto picked = [core](WindowBase* wnd) {
			core->forEachSession([core, wnd](Session& s) {
				if (!s.inspecting)
					return;
				s.inspecting = false;
				if (wnd)
					core->event(s, "Overlay.inspectNodeRequested", { { "backendNodeId", core->nodeId(s, *wnd) } });
			});
		};
		a.setPickMode(true, hovered, picked);
		return json::object();
	}
}

void overlayClosed(Core& core, Session& session)
{
	Automation& a = core.automation();
	if (session.inspecting && !anyInspecting(core) && a.pickMode())
		a.setPickMode(false, nullptr, nullptr);
	WindowBase* shown = a.highlighted();
	if (session.highlighted && shown && a.nodeId(*shown) == session.highlighted)
		a.clearHighlight();
}

void addOverlayMethods(Methods& m)
{
	m["Overlay.highlightNode"] = &highlightNode;
	m["DOM.highlightNode"] = &highlightNode;
	m["Overlay.hideHighlight"] = &hideHighlight;
	m["DOM.hideHighlight"] = &hideHighlight;
	m["Overlay.setInspectMode"] = &setInspectMode;
}

}
