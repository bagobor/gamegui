#pragma once

// Single include point for the scripting backend: the Luau VM and LuaBridge3.

#include <lua.h>
#include <lualib.h>

#include <LuaBridge/LuaBridge.h>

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
