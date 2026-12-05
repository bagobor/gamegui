#include "stdafx.h"

#include "scripthost.h"
#include "scriptobject.h"
#include "system.h"
#include "window.h"

#include <luacode.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <new>

namespace gui
{
	ScriptObjectBase::ScriptObjectBase(ScriptSystem& script_system)
		: m_script_system(script_system)
		, m_state(script_system.getLuaState())
		, m_fields(script_system.getLuaState())
	{
	}

	void ScriptObjectBase::thisset() {
		if (!m_state) return;
		if (!pushSelf(m_state))
			lua_pushnil(m_state);
		setScriptGlobal(m_state, "this");
	}

	void ScriptObjectBase::thisreset(lua_State* state) {
		if (!state) return;
		lua_pushinteger(state, 0);
		setScriptGlobal(state, "this");
	}

	luabridge::LuaRef ScriptObjectBase::getScriptRepl() {
		if (!m_state || !pushSelf(m_state))
			return luabridge::LuaRef(m_state);
		return luabridge::LuaRef::fromStack(m_state);
	}

	luabridge::LuaRef ScriptObjectBase::getScriptField(const luabridge::LuaRef& key, lua_State* L) {
		if (!m_fields.isTable())
			return luabridge::LuaRef(L);
		return m_fields.rawget(key);
	}

	void ScriptObjectBase::setScriptField(const luabridge::LuaRef& key, const luabridge::LuaRef& value, lua_State* L) {
		if (!m_fields.isTable())
			m_fields = luabridge::newTable(L);
		m_fields[key].rawset(value);
	}

namespace
{
	// Registry keys of the script environment and of the locked globals.
	const char* const kEnvironmentKey = "gamegui.environment";
	const char* const kBuiltinsKey = "gamegui.builtins";

	bool isBuiltin(lua_State* L, int key)
	{
		if (lua_type(L, key) != LUA_TSTRING)
			return false;
		lua_getfield(L, LUA_REGISTRYINDEX, kBuiltinsKey);
		lua_pushvalue(L, key);
		lua_rawget(L, -2);
		const bool builtin = !lua_isnil(L, -1);
		lua_pop(L, 2);
		return builtin;
	}

	// __newindex of the environment: a new global is stored in the environment,
	// unless it would hide a built-in one.
	int environmentNewIndex(lua_State* L)
	{
		if (isBuiltin(L, 2))
			luaL_error(L, "'%s' is built in and cannot be replaced", lua_tostring(L, 2));
		lua_settop(L, 3);
		lua_rawset(L, 1);
		return 0;
	}

	// rawset as scripts see it: the same, except that it cannot hide a built-in
	// global by writing to the environment directly.
	int guardedRawset(lua_State* L)
	{
		luaL_checktype(L, 1, LUA_TTABLE);
		luaL_checkany(L, 2);
		luaL_checkany(L, 3);
		lua_getfield(L, LUA_REGISTRYINDEX, kEnvironmentKey);
		const bool environment = lua_rawequal(L, 1, -1) != 0;
		lua_pop(L, 1);
		if (environment && isBuiltin(L, 2))
			luaL_error(L, "'%s' is built in and cannot be replaced", lua_tostring(L, 2));
		lua_settop(L, 3);
		lua_rawset(L, 1);
		lua_settop(L, 1);
		return 1;
	}
}

void pushScriptEnvironment(lua_State* L)
{
	lua_getfield(L, LUA_REGISTRYINDEX, kEnvironmentKey);
	if (lua_istable(L, -1))
		return;
	lua_pop(L, 1);
	lua_pushvalue(L, LUA_GLOBALSINDEX);
}

void setScriptGlobal(lua_State* L, const char* name)
{
	pushScriptEnvironment(L);
	lua_insert(L, -2);
	lua_rawsetfield(L, -2, name);
	lua_pop(L, 1);
}

ScriptStack::ScriptStack()
{
	m_stack.reserve(16);
}
void ScriptStack::clear()
{
	m_stack.clear();
}
void ScriptStack::push(ScriptObjectBase* obj)
{
	assert(obj);
	obj->thisset();
	m_stack.push_back(obj);
}
void ScriptStack::pop(lua_State* state)
{
	if(m_stack.size())
	{
		size_t size = m_stack.size();
		if(size == 1)
			ScriptObjectBase::thisreset(state);

		m_stack.pop_back();
		size = m_stack.size();
		if(size)
			m_stack[size - 1]->thisset();
	}
}

ScriptSystem::ScriptSystem(filesystem_ptr fs, lua_State* externalState)
: m_state(externalState)
, m_ext(true)
, m_filesystem(fs)
{
	reset(externalState);
}

namespace
{
	typedef std::shared_ptr<bool> StateClosed;

	// the destructor of the userdata that watchHostState leaves in a state
	void stateClosed(lua_State*, void* data)
	{
		StateClosed* closed = static_cast<StateClosed*>(data);
		**closed = true;
		closed->~StateClosed();
	}
}

void ScriptSystem::watchHostState()
{
	m_hostStateClosed = std::make_shared<bool>(false);
	new (lua_newuserdatadtor(m_state, sizeof(StateClosed), stateClosed)) StateClosed(m_hostStateClosed);
	m_hostStateWatch = lua_ref(m_state, -1);
	lua_pop(m_state, 1);
}

void ScriptSystem::unwatchHostState()
{
	// Let go of, the userdata is collected in time; what it then sets is a
	// flag nobody reads any more.
	if (m_hostStateClosed && !*m_hostStateClosed && m_state)
		lua_unref(m_state, m_hostStateWatch);
	m_hostStateClosed.reset();
}

void ScriptSystem::forgetCompiled()
{
	// The loaded functions are held by registry references. A state of the
	// host's lives on after this, so they are given back, unless the host
	// has closed it already; a state of our own is closed whole by the
	// caller.
	if (m_ext && m_state && hostStateOpen())
	{
		for (bytecode_cache_t::iterator it = m_bytecode.begin(); it != m_bytecode.end(); ++it)
			for (size_t i = 0; i < it->second.functions.size(); ++i)
				lua_unref(m_state, it->second.functions[i].second);
	}
	m_bytecode.clear();
}

void ScriptSystem::reset(lua_State* externalState) {
	m_cache.clear();
	forgetCompiled();
	unwatchHostState();
	m_sandboxed = false;

	if (!m_ext && m_state)
		lua_close(m_state);

	// A state handed in stays the host's, also when the one before was ours.
	m_state = externalState;
	m_ext = externalState != nullptr;
	if (m_ext)
		watchHostState();

	if (!m_state)
	{
		m_state = luaL_newstate();
		if (m_state)
		{
			luaL_openlibs(m_state);
			installPrint();
		}
	}
	assert(m_state);

}

void ScriptSystem::sandbox()
{
	lua_State* L = m_state;
	if (!L || m_sandboxed)
		return;

	// getfenv and setfenv would reach the real globals and swap environments.
	lua_pushnil(L);
	lua_setglobal(L, "getfenv");
	lua_pushnil(L);
	lua_setglobal(L, "setfenv");

	// rawset is replaced in the globals themselves, so a script that removes
	// or shadows it never reaches the unguarded one.
	lua_pushcfunction(L, guardedRawset, "rawset");
	lua_setglobal(L, "rawset");

	lua_pushvalue(L, LUA_GLOBALSINDEX);
	lua_setfield(L, LUA_REGISTRYINDEX, kBuiltinsKey);

	// Makes the globals, every table in them (the libraries and the bindings)
	// and the string metatable read-only.
	luaL_sandbox(L);

	lua_newtable(L);							// environment
	const int env = lua_gettop(L);

	lua_newtable(L);							// its metatable
	lua_pushvalue(L, LUA_GLOBALSINDEX);
	lua_setfield(L, -2, "__index");
	lua_pushcfunction(L, environmentNewIndex, "__newindex");
	lua_setfield(L, -2, "__newindex");
	lua_pushstring(L, "locked");
	lua_setfield(L, -2, "__metatable");
	lua_setreadonly(L, -1, true);
	lua_setmetatable(L, env);

	// _G names the environment, so '_G.name = value' defines a script global.
	// A script that clears it only uncovers the locked globals.
	lua_pushvalue(L, env);
	lua_rawsetfield(L, env, "_G");

	// The environment is deliberately not marked safe (lua_setsafeenv): in a
	// safe environment Luau resolves dotted global paths once at load time,
	// and a path such as gui.cursor.position reads a live property.

	lua_setfield(L, LUA_REGISTRYINDEX, kEnvironmentKey);
	m_sandboxed = true;
}

ScriptSystem::~ScriptSystem()
{
	forgetCompiled();
	unwatchHostState();
	if(!m_ext)
		lua_close(m_state);
}

lua_State* ScriptSystem::getLuaState()
{
	return m_state;
}

bool ScriptSystem::ExecuteString(const std::string& script, ScriptObjectBase* obj, const std::string& filename)
{	
	if (!obj) {
		m_error = "An empty object passed to the script. ";
		return false;
	}
	m_thisStack.push(obj);
	bool retval = ExecuteString(script, filename);
	m_thisStack.pop(m_state);
	return retval;	
}

bool ScriptSystem::ExecuteString(const std::string& script, const std::string& filename)
{
	m_error.clear();
	bool success = false;
	if(m_state)
	{
		if (!Load(script, filename))
			return false;

		try
		{
			success = Execute(script, filename);
		}
		catch(std::exception& e)
		{
			m_error = "LUA runtime error: ";
			m_error += e.what();
		}
	}
	else
	{
		m_error = "LUA state is uninitialized. ScriptSystem isn't available. ";
	}
	return success;
}

bool ScriptSystem::Load(const std::string& script, const std::string& filename)
{
	// Event handlers are short strings executed again and again (On_Tick,
	// On_Draw), so the compiled bytecode is kept per source text, and from
	// the second run on so is the function loaded from it.
	bytecode_cache_t::iterator it = m_bytecode.find(script);
	if (it == m_bytecode.end())
	{
		size_t size = 0;
		char* bytecode = luau_compile(script.c_str(), script.length(), nullptr, &size);
		if (!bytecode)
		{
			m_error = "Can't compile LUA string: out of memory";
			return false;
		}
		it = m_bytecode.insert(std::make_pair(script, Compiled())).first;
		it->second.bytecode.assign(bytecode, size);
		free(bytecode);
	}

	Compiled& compiled = it->second;
	size_t seen = compiled.functions.size();
	for (size_t i = 0; i < compiled.functions.size(); ++i)
	{
		if (compiled.functions[i].first == filename)
		{
			seen = i;
			break;
		}
	}

	int function = seen < compiled.functions.size() ? compiled.functions[seen].second : LUA_NOREF;
	if (function == LUA_NOREF)
	{
		// A script that runs once (a file, a layout's start-up code) is only
		// loaded; the function is kept when the same text comes back under
		// the same name.
		//
		// Nor is it kept where the globals are a safe environment that the
		// scripts run in directly (a host's state after luaL_sandbox): Luau
		// then resolves a dotted global path such as config.volume when the
		// bytecode is loaded, and a kept function would go on reading the
		// value of that moment. Read-only globals are how that shows from
		// here. Under sandbox() the scripts run in an environment that is
		// not safe, where such a path is looked up on every run.
		const bool keep = seen < compiled.functions.size() &&
			(m_sandboxed || !lua_getreadonly(m_state, LUA_GLOBALSINDEX));

		// A compile error is carried inside the bytecode and reported by luau_load.
		const std::string chunkname = "=" + filename;
		if (!keep)
		{
			pushScriptEnvironment(m_state);
			const int env = lua_gettop(m_state);
			const int status = luau_load(m_state, chunkname.c_str(), compiled.bytecode.data(), compiled.bytecode.size(), env);
			lua_remove(m_state, env);
			if (status != 0)
			{
				m_error = "Can't parse LUA string: ";
				m_error += GetLuaError();
				return false;
			}
			if (seen == compiled.functions.size())
				compiled.functions.push_back(std::make_pair(filename, (int)LUA_NOREF));
			return true;
		}

		const int status = luau_load(m_state, chunkname.c_str(), compiled.bytecode.data(), compiled.bytecode.size(), 0);
		if (status != 0)
		{
			m_error = "Can't parse LUA string: ";
			m_error += GetLuaError();
			return false;
		}
		function = lua_ref(m_state, -1);
		lua_pop(m_state, 1);
		compiled.functions[seen].second = function;
	}

	// Every run gets a function of its own, in the script environment as it
	// is now: what loading the bytecode again gave, without reading it again.
	// The kept function itself never runs, so no script can reach it.
	lua_getref(m_state, function);
	lua_clonefunction(m_state, -1);
	lua_remove(m_state, -2);
	pushScriptEnvironment(m_state);
	lua_setfenv(m_state, -2);
	return true;
}

bool ScriptSystem::Execute(const std::string& /*script*/, const std::string& /*filename*/)
{
	m_error.clear();
	int result = lua_pcall(m_state, 0, 0, 0);
	const bool isError = result != 0;
	if (isError)
	{
		m_error = "Can't execute LUA string: " + GetLuaError();
	}

	return !isError;
}

bool ScriptSystem::ExecuteFile(const std::string& filename, ScriptObjectBase* obj) {
	const std::string& script = LoadFile(filename);
	
	if (script.empty()) {
		return true; // a layout need not have a script file (same as the overload below)
	}
		
	return ExecuteString(script, obj, filename);
}

bool ScriptSystem::ExecuteFile(const std::string& filename)
{
	const std::string& script = LoadFile(filename);
	if(!script.empty())
	{
		m_error = "The file '";
		m_error += filename;
		m_error += "' cannot be loaded. ";
		return ExecuteString(script, filename);
	}
	
	return true; // just empty file
}

const std::string& ScriptSystem::LoadFile(const std::string& filename)
{
	// The cache answers first: a hit returned the cached text anyway, and
	// every window loaded from a file asks for that file's script, most of
	// which do not exist. A miss is cached as well, until reset().
	auto it = m_cache.find(filename);
	if (it == m_cache.end())
		it = m_cache.insert(std::make_pair(filename, m_filesystem->load_text(filename))).first;

	if (it->second.empty())
	{
		m_error = " '" + filename + "' not found.";
	}

	return it->second;
}

std::string ScriptSystem::GetLuaError()
{
	std::string ret = "<unknown>";
	if(m_state && lua_isstring(m_state, -1))
	{
		ret = lua_tostring(m_state, -1);
		lua_pop(m_state, 1);
	}
	return ret;
}

namespace
{
	// The evaluation running on this thread: when it must stop, what it
	// says then, and the interrupt callback the state had before it.
	struct Deadline
	{
		std::chrono::steady_clock::time_point at;
		std::string message;
		void (*hostInterrupt)(lua_State*, int) = nullptr;
	};
	thread_local const Deadline* t_deadline = nullptr;

	// Luau calls this at its safepoints (loop back edges, calls and
	// returns), and with gc 0 or above at the collector's steps, which are
	// left alone. Past the deadline it raises an error where the script is.
	void evaluationInterrupt(lua_State* L, int gc)
	{
		const Deadline* deadline = t_deadline;
		if (!deadline)
			return;
		if (deadline->hostInterrupt)
			deadline->hostInterrupt(L, gc);
		if (gc >= 0 || std::chrono::steady_clock::now() < deadline->at)
			return;
		lua_rawcheckstack(L, 1);	// room for the message
		luaL_error(L, "%s", deadline->message.c_str());
	}

	// Compiles source and loads it as a function of the script environment,
	// on top of the stack. False, with nothing pushed and why in error, when
	// it does not compile.
	bool loadChunk(lua_State* L, const std::string& source, const std::string& chunkname, std::string& error)
	{
		size_t size = 0;
		char* bytecode = luau_compile(source.c_str(), source.length(), nullptr, &size);
		if (!bytecode)
		{
			error = "out of memory";
			return false;
		}
		pushScriptEnvironment(L);
		const int env = lua_gettop(L);
		// a compile error is carried inside the bytecode and reported here
		const int status = luau_load(L, chunkname.c_str(), bytecode, size, env);
		free(bytecode);
		lua_remove(L, env);
		if (status == 0)
			return true;
		error = lua_isstring(L, -1) ? lua_tostring(L, -1) : "the chunk cannot be loaded";
		lua_pop(L, 1);
		return false;
	}

	// The error on top of the stack, as text, popped.
	std::string popError(lua_State* L)
	{
		std::string error = lua_isstring(L, -1) ? lua_tostring(L, -1)
			: std::string("an error that is a ") + luaL_typename(L, -1);
		lua_pop(L, 1);
		return error;
	}

	// The window's path as System::find takes it (Automation::pathOf): the
	// names from the window at the top, a child of the root window, down
	// to it.
	std::string windowPath(const WindowBase& wnd)
	{
		std::string path = wnd.getName();
		for (const WindowBase* a = wnd.getParent(); a && a->getParent(); a = a->getParent())
			path = a->getName() + "." + path;
		return path;
	}

	// EvalResult::text for argument 1, pushed. Run protected: a script's
	// __tostring may fail.
	int describeValue(lua_State* L)
	{
		std::string text;
		if (lua_istable(L, 1))
		{
			int entries = 0;
			lua_pushnil(L);
			while (lua_next(L, 1))
			{
				++entries;
				lua_pop(L, 1);
			}
			text = "table (" + std::to_string(entries) + (entries == 1 ? " entry)" : " entries)");
		}
		else if (lua_isuserdata(L, 1) && luabridge::Stack<WindowBase*>::isInstance(L, 1))
		{
			const luabridge::TypeResult<WindowBase*> wnd = luabridge::Stack<WindowBase*>::get(L, 1);
			if (wnd && *wnd)
				text = std::string((*wnd)->getType()) + " " + windowPath(**wnd);
		}
		if (text.empty())
		{
			luaL_tolstring(L, 1, nullptr);
			return 1;
		}
		lua_pushlstring(L, text.data(), text.size());
		return 1;
	}
}

EvalResult ScriptSystem::Evaluate(const std::string& source, const std::string& chunkName, double timeoutSeconds)
{
	EvalResult result;
	if (!m_state || !hostStateOpen())
	{
		result.error = "no Lua state to run in: the script system has none, or its host closed it";
		return result;
	}
	lua_State* L = m_state;
	const int top = lua_gettop(L);

	// As an expression first, so that "1 + 1" gives 2; what does not
	// compile as one ("x = 5", a loop) runs as it is, and its own compile
	// error is the one reported.
	const std::string chunkname = "=" + chunkName;
	std::string unused;
	if (!loadChunk(L, "return " + source, chunkname, unused) && !loadChunk(L, source, chunkname, result.error))
		return result;

	char message[64];
	snprintf(message, sizeof(message), "evaluation took longer than %g s", timeoutSeconds);
	// one not above 0 stops at the first safepoint; a long one is a day
	const double seconds = timeoutSeconds > 0.0 ? std::min(timeoutSeconds, 86400.0) : 0.0;
	Deadline deadline;
	deadline.at = std::chrono::steady_clock::now()
		+ std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(seconds));
	deadline.message = message;
	// What this changes for the run, put back however the run ends.
	struct Restore
	{
		lua_Callbacks* callbacks;
		void (*interrupt)(lua_State*, int);
		const Deadline* outer;
		~Restore()
		{
			callbacks->interrupt = interrupt;
			t_deadline = outer;
		}
	};
	const Restore restore = { lua_callbacks(L), lua_callbacks(L)->interrupt, t_deadline };
	// a host's own interrupt goes on being called; an evaluation's own is
	// the one this replaces for its length
	deadline.hostInterrupt = restore.interrupt == evaluationInterrupt
		? (restore.outer ? restore.outer->hostInterrupt : nullptr)
		: restore.interrupt;
	t_deadline = &deadline;
	restore.callbacks->interrupt = evaluationInterrupt;

	try
	{
		if (lua_pcall(L, 0, 1, 0) != 0)
			result.error = popError(L);
		else
		{
			result.type = luaL_typename(L, -1);
			// tostring may run a script's __tostring: protected, and under
			// the same deadline
			lua_pushcfunction(L, describeValue, "describe");
			lua_insert(L, -2);
			if (lua_pcall(L, 1, 1, 0) != 0)
				result.error = popError(L);
			else
			{
				size_t length = 0;
				const char* text = lua_tolstring(L, -1, &length);
				result.text.assign(text ? text : "", text ? length : 0);
				result.ok = true;
			}
		}
	}
	catch (std::exception& e)
	{
		result.error = std::string("LUA runtime error: ") + e.what();
	}

	lua_settop(L, top);
	if (!result.ok)
		result.type.clear();
	return result;
}

void ScriptSystem::setPrintHandler(std::function<void(const std::string&)> handler)
{
	m_print = std::move(handler);
}

int ScriptSystem::print(lua_State* L)
{
	ScriptSystem* self = static_cast<ScriptSystem*>(lua_touserdata(L, lua_upvalueindex(1)));
	std::string line;
	const int n = lua_gettop(L);
	for (int i = 1; i <= n; ++i)
	{
		size_t length = 0;
		const char* text = luaL_tolstring(L, i, &length);
		if (i > 1)
			line += '\t';
		line.append(text, length);
		lua_pop(L, 1);
	}
	// as Luau's own print writes it
	fwrite(line.data(), 1, line.size(), stdout);
	fputc('\n', stdout);
	if (self && self->m_print)
	{
		// a copy: the handler may set another
		const std::function<void(const std::string&)> handler = self->m_print;
		handler(line);
	}
	return 0;
}

void ScriptSystem::installPrint()
{
	// before sandbox() locks the globals: the state is new
	lua_pushlightuserdata(m_state, this);
	lua_pushcclosure(m_state, &ScriptSystem::print, "print", 1);
	lua_setglobal(m_state, "print");
}

}
