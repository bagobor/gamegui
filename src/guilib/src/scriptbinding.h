#pragma once

// Glue between the gui types and LuaBridge3.
//
// Scripts expect a window or an event argument to arrive with its real type:
// 'eventArgs.mbutton' works on a mouse event without a cast, and 'this' in a
// label handler has the label's properties. LuaBridge3 pushes a pointer with
// its static type, so the Stack specialisations for WindowBase* and EventArgs*
// (declared in scriptbridge.h) look up the most derived registered class here.

#include "scriptbridge.h"
#include "window.h"
#include "input.h"
#include "button.h"
#include "align.h"
#include "imageops.h"
#include "textformatting.h"

#include <typeindex>
#include <typeinfo>

namespace gui
{
namespace script
{
	typedef bool (*WindowPusher)(lua_State*, WindowBase*);
	typedef bool (*EventPusher)(lua_State*, EventArgs*);

	void registerWindowPusher(std::type_index type, WindowPusher pusher);
	void registerEventPusher(std::type_index type, EventPusher pusher);

	/// Push with the most derived registered type; nil for a null pointer.
	bool pushWindow(lua_State* L, WindowBase* wnd);
	bool pushEvent(lua_State* L, EventArgs* args);

	/// Script-defined fields on a value object (a Rect, a Color...), as luabind
	/// allowed. To be called from an index fallback: the object is argument 1.
	luabridge::LuaRef getObjectField(lua_State* L, const luabridge::LuaRef& key);
	void setObjectField(lua_State* L, const luabridge::LuaRef& key, const luabridge::LuaRef& value);

	template <class T>
	bool pushWindowAs(lua_State* L, WindowBase* wnd)
	{
		return static_cast<bool>(luabridge::detail::StackOpSelector<T*, true>::push(L, static_cast<T*>(wnd)));
	}

	template <class T>
	bool pushEventAs(lua_State* L, EventArgs* args)
	{
		return static_cast<bool>(luabridge::detail::StackOpSelector<T*, true>::push(L, static_cast<T*>(args)));
	}

	/// Call once for every window class registered with LuaBridge.
	template <class T>
	void registerWindowType()
	{
		registerWindowPusher(std::type_index(typeid(T)), &pushWindowAs<T>);
	}

	template <class T>
	void registerEventType()
	{
		registerEventPusher(std::type_index(typeid(T)), &pushEventAs<T>);
	}
}
}

// Enumerations travel as plain integers, as they did with luabind.
namespace luabridge
{
	template <> struct Stack<gui::TextFormatting> : Enum<gui::TextFormatting> {};
	template <> struct Stack<gui::ImageOps> : Enum<gui::ImageOps> {};
	template <> struct Stack<gui::Align> : Enum<gui::Align> {};
	template <> struct Stack<gui::EventArgs::ButtonState> : Enum<gui::EventArgs::ButtonState> {};
	template <> struct Stack<gui::EventArgs::MouseButtons> : Enum<gui::EventArgs::MouseButtons> {};
	template <> struct Stack<gui::EventArgs::Keys> : Enum<gui::EventArgs::Keys> {};
	template <> struct Stack<gui::Button::States> : Enum<gui::Button::States> {};
}
