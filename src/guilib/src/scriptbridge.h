#pragma once

// Single include point for the scripting backend: the Luau VM and LuaBridge3.

// windows.h defines min and max as macros, which breaks std::numeric_limits
// calls inside LuaBridge; hide them for the duration of these includes.
#pragma push_macro("min")
#pragma push_macro("max")
#undef min
#undef max

#include <lua.h>
#include <lualib.h>

#include <LuaBridge/LuaBridge.h>

#pragma pop_macro("max")
#pragma pop_macro("min")

namespace gui
{
	class WindowBase;
	class EventArgs;
}

// A WindowBase* or EventArgs* reaches a script as its most derived registered
// class (see scriptbinding.h). These are declared here, next to LuaBridge
// itself, so that every file that passes such a pointer to a script agrees on
// the conversion.
namespace luabridge
{
	template <>
	struct Stack<gui::WindowBase*>
	{
		static Result push(lua_State* L, gui::WindowBase* wnd);
		static TypeResult<gui::WindowBase*> get(lua_State* L, int index);
		static bool isInstance(lua_State* L, int index);
	};

	template <>
	struct Stack<gui::EventArgs*>
	{
		static Result push(lua_State* L, gui::EventArgs* args);
		static TypeResult<gui::EventArgs*> get(lua_State* L, int index);
		static bool isInstance(lua_State* L, int index);
	};
}
