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

namespace gui
{
	/// Pushes the table scripts use as their globals: the sandboxed script
	/// environment (see ScriptSystem::sandbox), or the state's globals when the
	/// state is not sandboxed.
	void pushScriptEnvironment(lua_State* L);

	/// Pops the value on top of the stack into the script environment as 'name'.
	void setScriptGlobal(lua_State* L, const char* name);

	/// Sets 'name' in the script environment. Use this, not luabridge::setGlobal:
	/// the globals of a sandboxed state are read-only.
	template <class T>
	bool setScriptGlobal(lua_State* L, T&& value, const char* name)
	{
		if (!luabridge::push(L, std::forward<T>(value)))
			return false;
		setScriptGlobal(L, name);
		return true;
	}
}
