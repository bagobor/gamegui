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
	// And of the names among them that scripts may replace (a set).
	const char* const kReplaceableKey = "gamegui.replaceable";

	// Whether the set under a registry key has the name at stack index key.
	bool inRegistryTable(lua_State* L, const char* table, int key)
	{
		lua_getfield(L, LUA_REGISTRYINDEX, table);
		lua_pushvalue(L, key);
		lua_rawget(L, -2);
		const bool found = !lua_isnil(L, -1);
		lua_pop(L, 2);
		return found;
	}

	// Whether the name at stack index key is a built-in's that scripts may
	// not replace.
	bool isBuiltin(lua_State* L, int key)
	{
		return lua_type(L, key) == LUA_TSTRING && inRegistryTable(L, kBuiltinsKey, key) &&
			!inRegistryTable(L, kReplaceableKey, key);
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

void ScriptSystem::forgetKeptValues()
{
	if (m_state && hostStateOpen())
		for (int ref : m_kept)
			lua_unref(m_state, ref);
	m_kept.clear();
}

void ScriptSystem::reset(lua_State* externalState)
{
	forgetKeptValues();
	++m_generation;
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

	lua_newtable(L);
	for (const std::string& name : m_replaceable)
	{
		lua_pushboolean(L, true);
		lua_rawsetfield(L, -2, name.c_str());
	}
	lua_setfield(L, LUA_REGISTRYINDEX, kReplaceableKey);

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

void ScriptSystem::allowReplacing(const std::string& name)
{
	m_replaceable.insert(name);
	if (!m_sandboxed || !hostStateOpen())
		return; // sandbox() hands the names over
	lua_getfield(m_state, LUA_REGISTRYINDEX, kReplaceableKey);
	lua_pushboolean(m_state, true);
	lua_rawsetfield(m_state, -2, name.c_str());
	lua_pop(m_state, 1);
}

ScriptSystem::~ScriptSystem()
{
	forgetKeptValues();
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

	// EvalResult::text for a non-table value. A script's __tostring may fail.
	int describeValue(lua_State* L)
	{
		std::string text;
		if (lua_isuserdata(L, 1) && luabridge::Stack<WindowBase*>::isInstance(L, 1))
		{
			const luabridge::TypeResult<WindowBase*> wnd = luabridge::Stack<WindowBase*>::get(L, 1);
			if (wnd && *wnd)
				text = std::string((*wnd)->getType()) + " " + (*wnd)->getPath();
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

namespace
{
	using InspectionClock = std::chrono::steady_clock;
	constexpr size_t kTableEntriesPerInspection = 200000;

	bool canReadTableEntry(size_t entriesLeft, InspectionClock::time_point end)
	{
		return entriesLeft > 0 && InspectionClock::now() < end;
	}

	std::string describeTable(lua_State* L, size_t& entriesLeft)
	{
		const int table = lua_gettop(L);
		lua_pushnil(L);
		for (size_t entries = 0;; ++entries)
		{
			if (entriesLeft == 0)
			{
				lua_settop(L, table);
				return entries ? "table (" + std::to_string(entries) + "+ entries)" : "table";
			}
			if (!lua_next(L, table))
				return "table (" + std::to_string(entries) + (entries == 1 ? " entry)" : " entries)");
			--entriesLeft;
			if (entries == ScriptSystem::kMaxProperties)
			{
				lua_settop(L, table);
				return "table (" + std::to_string(entries) + "+ entries)";
			}
			lua_pop(L, 1);
		}
	}

	// An evaluation's deadline on L, for as long as this lives: the
	// interrupt callback and the thread's deadline are put back however
	// the run ends. A run inside another (from a print handler, say)
	// stops by the outer run's deadline when that comes first, with its
	// message, and a host's own interrupt goes on being called.
	class DeadlineScope
	{
	public:
		DeadlineScope(lua_State* L, double timeoutSeconds)
			: m_callbacks(lua_callbacks(L))
			, m_interrupt(m_callbacks->interrupt)
			, m_outer(t_deadline)
		{
			char message[64];
			snprintf(message, sizeof(message), "evaluation took longer than %g s", timeoutSeconds);
			// one not above 0 stops at the first safepoint; a long one is a day
			const double seconds = timeoutSeconds > 0.0 ? std::min(timeoutSeconds, 86400.0) : 0.0;
			m_deadline.at = std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(seconds));
			m_deadline.message = message;
			m_deadline.hostInterrupt = m_interrupt == evaluationInterrupt
				? (m_outer ? m_outer->hostInterrupt : nullptr)
				: m_interrupt;
			if (m_outer && m_outer->at < m_deadline.at)
			{
				m_deadline.at = m_outer->at;
				m_deadline.message = m_outer->message;
			}
			t_deadline = &m_deadline;
			m_callbacks->interrupt = evaluationInterrupt;
		}
		~DeadlineScope()
		{
			m_callbacks->interrupt = m_interrupt;
			t_deadline = m_outer;
		}
		DeadlineScope(const DeadlineScope&) = delete;
		DeadlineScope& operator=(const DeadlineScope&) = delete;

	private:
		lua_Callbacks* m_callbacks;
		void (*m_interrupt)(lua_State*, int);
		const Deadline* m_outer;
		Deadline m_deadline;
	};

	// The value on top of the stack, described into result and popped:
	// type, text (protected: tostring may run a script's __tostring) and
	// the window's path for a window. With keep, a table or userdata is
	// kept in kept, and result.ref names it.
	void describeTop(lua_State* L, EvalResult& result, bool keep, std::set<int>& kept,
		size_t& entriesLeft)
	{
		result.type = luaL_typename(L, -1);
		if (lua_isuserdata(L, -1) && luabridge::Stack<WindowBase*>::isInstance(L, -1))
		{
			const luabridge::TypeResult<WindowBase*> wnd = luabridge::Stack<WindowBase*>::get(L, -1);
			if (wnd && *wnd)
			{
				result.windowPath = (*wnd)->getPath();
				result.window = std::static_pointer_cast<WindowBase>((*wnd)->weak_from_this().lock());
			}
		}
		if (keep && (lua_istable(L, -1) || lua_isuserdata(L, -1)))
		{
			result.ref = lua_ref(L, -1);
			kept.insert(result.ref);
		}
		if (lua_istable(L, -1))
		{
			result.text = describeTable(L, entriesLeft);
			result.ok = true;
			lua_pop(L, 1);
			return;
		}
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
			lua_pop(L, 1);
		}
		if (!result.ok)
		{
			result.type.clear();
			result.windowPath.clear();
			result.window.reset();
			if (result.ref)
			{
				lua_unref(L, result.ref);
				kept.erase(result.ref);
				result.ref = 0;
			}
		}
	}
}

EvalResult ScriptSystem::Evaluate(const std::string& source, const std::string& chunkName, double timeoutSeconds, bool keep)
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

	const DeadlineScope deadline(L, timeoutSeconds);
	const FieldBudget budget(*this, timeoutSeconds);
	try
	{
		if (lua_pcall(L, 0, 1, 0) != 0)
			result.error = popError(L);
		else
			describeTop(L, result, keep, m_kept, m_tableEntriesLeft);
	}
	catch (std::exception& e)
	{
		result.error = std::string("LUA runtime error: ") + e.what();
		result.ok = false;
		// a ref taken before the throw names nothing handed out
		if (result.ref)
		{
			m_kept.erase(result.ref);
			lua_unref(L, result.ref);
			result.ref = 0;
		}
	}

	lua_settop(L, top);
	if (!result.ok)
		result.type.clear();
	return result;
}

namespace
{
	// fields()'s order: number keys from the lowest, then strings sorted,
	// then the others by their text.
	struct FieldKey
	{
		int kind; // 0 number, 1 string, 2 other
		double number;
		std::string name;
		int index; // in the table of keys
		bool operator<(const FieldKey& o) const
		{
			if (kind != o.kind)
				return kind < o.kind;
			if (kind == 0 && number != o.number)
				return number < o.number;
			return name < o.name;
		}
	};

	std::string numberName(double n)
	{
		char text[32];
		snprintf(text, sizeof(text), "%.14g", n);
		return text;
	}
}

ScriptSystem::FieldBudget::FieldBudget(ScriptSystem& scripts, double seconds)
	: m_scripts(scripts)
	, m_outer(scripts.m_budgeted)
{
	// one inside another keeps the outer one's end
	if (!m_outer)
	{
		m_scripts.m_budgeted = true;
		const double duration = seconds > 0.0 ? std::min(seconds, 86400.0) : 0.0;
		m_scripts.m_budgetEnd = InspectionClock::now() + std::chrono::duration_cast<InspectionClock::duration>(std::chrono::duration<double>(duration));
		m_scripts.m_tableEntriesLeft = kTableEntriesPerInspection;
	}
}

ScriptSystem::FieldBudget::~FieldBudget()
{
	if (!m_outer)
		m_scripts.m_budgeted = false;
}

bool ScriptSystem::fields(int ref, std::vector<ValueField>& out, bool keep, size_t limit, bool* overflow)
{
	out.clear();
	if (overflow)
		*overflow = false;
	if (ref == 0 || !m_kept.count(ref) || !m_state || !hostStateOpen())
		return false;
	lua_State* L = m_state;
	const int top = lua_gettop(L);
	lua_rawcheckstack(L, 8);
	lua_getref(L, ref);
	if (!lua_istable(L, -1))
	{
		lua_settop(L, top);
		return true;
	}
	const int tbl = lua_gettop(L);
	const FieldBudget budget(*this, 1.0);

	// the keys, raw, into a table of their own; their order in C++
	lua_newtable(L);
	const int keys = lua_gettop(L);
	std::vector<FieldKey> order;
	int n = 0;
	bool exhausted = false;
	lua_pushnil(L);
	for (;;)
	{
		if (!canReadTableEntry(m_tableEntriesLeft, m_budgetEnd))
		{
			exhausted = true;
			lua_pop(L, 1); // the last key (nil if the scan has not started)
			break;
		}
		if (!lua_next(L, tbl))
			break;
		--m_tableEntriesLeft;
		lua_pop(L, 1); // the value
		FieldKey k{ 2, 0.0, std::string(), ++n };
		if (lua_type(L, -1) == LUA_TNUMBER)
		{
			k.kind = 0;
			k.number = lua_tonumber(L, -1);
			k.name = numberName(k.number);
		}
		else if (lua_type(L, -1) == LUA_TSTRING)
		{
			size_t length = 0;
			const char* text = lua_tolstring(L, -1, &length);
			k.kind = 1;
			k.name.assign(text, length);
		}
		else
		{
			// no metamethod: the raw type and address, as tostring has them
			char address[32];
			snprintf(address, sizeof(address), "%p", lua_topointer(L, -1));
			k.name = std::string(luaL_typename(L, -1)) + ": " + address;
			if (lua_type(L, -1) == LUA_TBOOLEAN)
				k.name = lua_toboolean(L, -1) ? "true" : "false";
		}
		lua_pushvalue(L, -1);
		lua_rawseti(L, keys, n);
		order.push_back(std::move(k));
	}
	const size_t count = std::min(order.size(), std::min(limit, kMaxProperties));
	if (overflow)
		*overflow = exhausted || order.size() > count;
	std::partial_sort(order.begin(), order.begin() + (std::ptrdiff_t)count, order.end());

	// one second for every field together: a metamethod that loops costs
	// what is left of it, and the fields past it are not described
	for (size_t i = 0; i < count; ++i)
	{
		ValueField field;
		field.name = order[i].name;
		lua_rawgeti(L, keys, order[i].index);
		lua_rawget(L, tbl);
		const double left = std::chrono::duration<double>(m_budgetEnd - InspectionClock::now()).count();
		// Plain values still get descriptions after the deadline. Table counts
		// use the remaining entry budget, and only userdata can run __tostring.
		if (left <= 0.0 && lua_isuserdata(L, -1) && lua_getmetatable(L, -1))
		{
			field.value.error = "not described: out of time";
			lua_settop(L, keys);
			out.push_back(std::move(field));
			continue;
		}
		const DeadlineScope deadline(L, std::max(left, 0.0));
		try
		{
			describeTop(L, field.value, keep, m_kept, m_tableEntriesLeft);
		}
		catch (std::exception& e)
		{
			field.value.error = std::string("LUA runtime error: ") + e.what();
			field.value.ok = false;
			// a ref taken before the throw names nothing handed out
			if (field.value.ref)
			{
				m_kept.erase(field.value.ref);
				lua_unref(L, field.value.ref);
				field.value.ref = 0;
			}
		}
		lua_settop(L, keys);
		out.push_back(std::move(field));
	}
	lua_settop(L, top);
	return true;
}

void ScriptSystem::releaseValue(int ref)
{
	if (ref == 0 || !m_kept.erase(ref))
		return;
	if (m_state && hostStateOpen())
		lua_unref(m_state, ref);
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
	if (!self || self->m_printEcho)
	{
		fwrite(line.data(), 1, line.size(), stdout);
		fputc('\n', stdout);
	}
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
