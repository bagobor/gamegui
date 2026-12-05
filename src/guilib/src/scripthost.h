#pragma once

#include <memory>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

struct lua_State;

namespace gui
{
	struct  ScriptObjectBase;
	struct filesystem;
	typedef std::shared_ptr<filesystem> filesystem_ptr;

	class ScriptStack
	{
	public:
		ScriptStack();
		void clear();
		void push(ScriptObjectBase* obj);
		void pop(lua_State* state);
	private:
		std::vector<ScriptObjectBase*> m_stack;
	};

	class  ScriptSystem
	{
	public:
		/// @brief - ctor
		/// @param externalState - to provide external luaState, 0 - to use own one.
		/// A state handed in stays the host's. The host may close it before this
		/// object is destroyed or reset, but must not use the object in between.
		ScriptSystem(filesystem_ptr fs, lua_State* externalState = nullptr);
		~ScriptSystem();

		void reset(lua_State* externalState = nullptr);

		lua_State* getLuaState();

		/// Locks the standard libraries and every global defined so far (the
		/// bindings) and gives scripts a shared environment of their own: they
		/// can add globals, but not replace or change a built-in one. Called by
		/// System once its bindings are registered, and only for a state the
		/// script system created itself; a host that passes its own lua_State
		/// keeps it as it is, or calls this after its own setup.
		void sandbox();
		bool isSandboxed() const { return m_sandboxed; }
		bool ownsState() const { return !m_ext; }
		/// The host's state while the host keeps it open; nullptr once it is
		/// closed, and for a state the script system created itself.
		lua_State* hostState() const { return m_ext && hostStateOpen() ? m_state : nullptr; }

		/// Makes obj the script global `this` until popThis, as a handler's
		/// text has it: for a call into a script function kept from earlier,
		/// whose `this` would otherwise be the 0 a finished handler leaves.
		void pushThis(ScriptObjectBase* obj) { m_thisStack.push(obj); }
		void popThis() { m_thisStack.pop(m_state); }

		bool ExecuteString(const std::string& script, ScriptObjectBase* obj, const std::string& filename = "unknown event");
		bool ExecuteString(const std::string& script, const std::string& filename = "mem buffer");
		bool ExecuteFile(const std::string& filename);
		bool ExecuteFile(const std::string& filename, ScriptObjectBase* obj);

		const std::string& GetLastError() { return m_error; }

		filesystem_ptr filesystem() { return m_filesystem; }

	protected:
		const std::string& LoadFile(const std::string& filename);
		std::string GetLuaError();
		bool Load(const std::string& script, const std::string& filename);
		bool Execute(const std::string& script, const std::string& filename);
	
	private:
		lua_State* m_state;
		std::string m_error;

		ScriptStack m_thisStack;
		bool m_ext;
		bool m_sandboxed = false;

		filesystem_ptr m_filesystem;

		typedef std::map<std::string, std::string> script_cache_t;
		script_cache_t m_cache;

		// What has been made of a source text: its Luau bytecode, and the
		// function loaded from that under each chunk name the text has run
		// as. The name is part of the function (an error message cites it),
		// and there are few per text: a handler runs under its event's name.
		struct Compiled
		{
			std::string bytecode;
			std::vector<std::pair<std::string, int> > functions; // chunk name, registry reference (LUA_NOREF until it is kept)
		};
		typedef std::unordered_map<std::string, Compiled> bytecode_cache_t;
		bytecode_cache_t m_bytecode;
		void forgetCompiled();

		// A host may close its state while this object still has it. A
		// userdata kept in that state's registry is destroyed with the state
		// and sets the flag; nothing is given back to a state that is gone.
		std::shared_ptr<bool> m_hostStateClosed;
		int m_hostStateWatch = 0;
		bool hostStateOpen() const { return !m_hostStateClosed || !*m_hostStateClosed; }
		void watchHostState();
		void unwatchHostState();
	};
}