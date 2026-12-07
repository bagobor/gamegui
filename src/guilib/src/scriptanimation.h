#pragma once

// What scripts reach the animator, the user states and the styles through:
// wnd:animate{...}, the Animation it returns, gui:animationStats(),
// wnd:setState, wnd:hasState, wnd:setStyle{...} and gui:explainStyle.
// System::makeLuaBinding binds them.

#include <string>
#include <vector>

#include "scriptbridge.h"
#include "animator.h"

namespace gui
{
	class System;
	class WindowBase;

namespace script
{
	/// One wnd:animate call: the tracks it started, one for each property.
	/// Safe to keep after they, their window or the layout have gone.
	struct Animation
	{
		System* system = nullptr;
		std::vector<AnimHandle> handles;

		/// True while one of its tracks runs.
		bool isRunning() const;
		void cancel();
		void finish();
		void restore();
	};

	/// spec: { <Property> = value, ..., duration, easing, delay, repeats,
	/// reverse, repeatDelay, speed, restore, whenHidden, name, onDone }.
	/// A property the window does not have, a value its property cannot
	/// take and an option that cannot be read each log one warning; the
	/// rest of the call runs. See docs/scripting.md.
	Animation animate(WindowBase& wnd, const luabridge::LuaRef& spec);

	/// { tracks, paused, writes, layoutWrites, list = { { window, property, forever }, ... } }
	luabridge::LuaRef animationStats(System& system, lua_State* L);

	/// name: "User1" to "User4", in any letter case. Any other name logs a
	/// warning and changes nothing.
	void setState(WindowBase& wnd, const std::string& name, bool on);
	/// name: any state, as parseStateName reads it. False, with a warning,
	/// for a name that is none.
	bool hasState(WindowBase& wnd, const std::string& name);

	/// spec: { <Property> = value, ..., state = "hovered pressed" }: local
	/// declarations, as a <Style> node's. No state: the window's own values.
	/// A property the window lacks or a value it cannot take logs a warning
	/// and is left out; a state there is no such thing as sets nothing.
	void setStyle(WindowBase& wnd, const luabridge::LuaRef& spec);
	/// { origin = "base" | "own" | "styled" | "animated", value,
	///   entries = { { source, selector, value, won }, ... } }
	luabridge::LuaRef explainStyle(WindowBase& wnd, const std::string& property, lua_State* L);
}
}
