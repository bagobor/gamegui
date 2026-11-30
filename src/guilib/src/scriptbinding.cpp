#include "stdafx.h"
#include "scriptbinding.h"

#include <unordered_map>

namespace gui
{
namespace script
{
	namespace
	{
		typedef std::unordered_map<std::type_index, WindowPusher> WindowPushers;
		typedef std::unordered_map<std::type_index, EventPusher> EventPushers;

		// Keyed by C++ type, so one table serves every lua_State.
		WindowPushers& windowPushers()
		{
			static WindowPushers pushers;
			return pushers;
		}

		EventPushers& eventPushers()
		{
			static EventPushers pushers;
			return pushers;
		}
	}

	namespace
	{
		// registry[key] = { [object userdata] = { fields } }, weak on the object
		// so the fields go away with it.
		void pushFieldStore(lua_State* L)
		{
			static const char key[] = "gamegui.object_fields";

			lua_getfield(L, LUA_REGISTRYINDEX, key);
			if (lua_istable(L, -1))
				return;
			lua_pop(L, 1);

			lua_newtable(L);
			lua_newtable(L);
			lua_pushstring(L, "k");
			lua_setfield(L, -2, "__mode");
			lua_setmetatable(L, -2);
			lua_pushvalue(L, -1);
			lua_setfield(L, LUA_REGISTRYINDEX, key);
		}
	}

	luabridge::LuaRef getObjectField(lua_State* L, const luabridge::LuaRef& key)
	{
		const int top = lua_gettop(L);
		luabridge::LuaRef result(L);

		pushFieldStore(L);
		lua_pushvalue(L, 1);
		lua_rawget(L, -2);
		if (lua_istable(L, -1))
		{
			key.push(L);
			lua_rawget(L, -2);
			result = luabridge::LuaRef::fromStack(L, -1);
		}

		lua_settop(L, top);
		return result;
	}

	void setObjectField(lua_State* L, const luabridge::LuaRef& key, const luabridge::LuaRef& value)
	{
		const int top = lua_gettop(L);

		pushFieldStore(L);
		lua_pushvalue(L, 1);
		lua_rawget(L, -2);
		if (!lua_istable(L, -1))
		{
			lua_pop(L, 1);
			lua_newtable(L);
			lua_pushvalue(L, 1);
			lua_pushvalue(L, -2);
			lua_rawset(L, -4);
		}

		key.push(L);
		value.push(L);
		lua_rawset(L, -3);

		lua_settop(L, top);
	}

	void registerWindowPusher(std::type_index type, WindowPusher pusher)
	{
		windowPushers()[type] = pusher;
	}

	void registerEventPusher(std::type_index type, EventPusher pusher)
	{
		eventPushers()[type] = pusher;
	}

	bool pushWindow(lua_State* L, WindowBase* wnd)
	{
		if (!wnd)
		{
			lua_pushnil(L);
			return true;
		}

		// A window class the scripts do not know (an application subclass)
		// is pushed as a plain BaseWindow.
		WindowPushers::const_iterator it = windowPushers().find(std::type_index(typeid(*wnd)));
		if (it != windowPushers().end())
			return it->second(L, wnd);

		return pushWindowAs<WindowBase>(L, wnd);
	}

	bool pushEvent(lua_State* L, EventArgs* args)
	{
		if (!args)
		{
			lua_pushnil(L);
			return true;
		}

		EventPushers::const_iterator it = eventPushers().find(std::type_index(typeid(*args)));
		if (it != eventPushers().end())
			return it->second(L, args);

		return pushEventAs<EventArgs>(L, args);
	}
}
}

namespace luabridge
{
	Result Stack<gui::WindowBase*>::push(lua_State* L, gui::WindowBase* wnd)
	{
		if (!gui::script::pushWindow(L, wnd))
			return makeErrorCode(ErrorCode::ClassNotRegistered);
		return {};
	}

	TypeResult<gui::WindowBase*> Stack<gui::WindowBase*>::get(lua_State* L, int index)
	{
		return detail::StackOpSelector<gui::WindowBase*, true>::get(L, index);
	}

	bool Stack<gui::WindowBase*>::isInstance(lua_State* L, int index)
	{
		return detail::StackOpSelector<gui::WindowBase*, true>::isInstance(L, index);
	}

	Result Stack<gui::EventArgs*>::push(lua_State* L, gui::EventArgs* args)
	{
		if (!gui::script::pushEvent(L, args))
			return makeErrorCode(ErrorCode::ClassNotRegistered);
		return {};
	}

	TypeResult<gui::EventArgs*> Stack<gui::EventArgs*>::get(lua_State* L, int index)
	{
		return detail::StackOpSelector<gui::EventArgs*, true>::get(L, index);
	}

	bool Stack<gui::EventArgs*>::isInstance(lua_State* L, int index)
	{
		return detail::StackOpSelector<gui::EventArgs*, true>::isInstance(L, index);
	}
}
