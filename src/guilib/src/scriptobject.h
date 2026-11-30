#pragma once
#include "scriptbridge.h"

namespace gui
{
	class ScriptSystem;

	struct ScriptObjectBase {
		ScriptObjectBase(ScriptSystem& script_system);

		virtual ~ScriptObjectBase() {}

		/// Makes this object the script global 'this'.
		void thisset();

		static void thisreset(lua_State* state);

		inline ScriptSystem& getScriptSystem() { return m_script_system; }

		/// The script-side value for this object, as scripts see it in 'this'.
		luabridge::LuaRef getScriptRepl();

		/// Fields that scripts attach to the object ('this.myvalue = 1').
		/// They live in a table owned by the object, so they are visible
		/// through every script reference to it.
		luabridge::LuaRef getScriptField(const luabridge::LuaRef& key, lua_State* L);
		void setScriptField(const luabridge::LuaRef& key, const luabridge::LuaRef& value, lua_State* L);

	protected:
		/// Pushes this object on the stack with its most derived registered type.
		virtual bool pushSelf(lua_State* state) = 0;

		ScriptSystem& m_script_system;
		lua_State* m_state;
		luabridge::LuaRef m_fields;
	};

	template<class T>
	class ScriptObject : public ScriptObjectBase
	{
	protected:
		ScriptObject(ScriptSystem& script_system)
			: ScriptObjectBase(script_system) {
		}

		~ScriptObject() {}

		friend class ScriptStack;
	};
}
