#pragma once

// What scripts reach the animator and the user states through:
// wnd:animate{...}, the Animation it returns, gui:animationStats(),
// wnd:setState and wnd:hasState. System::makeLuaBinding binds them.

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
}
}
