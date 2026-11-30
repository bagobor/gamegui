#include "stdafx.h"

#include "scripthost.h"
#include "scriptobject.h"
#include "system.h"

#include <luacode.h>

#include <cstdlib>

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
		lua_setglobal(m_state, "this");
	}

	void ScriptObjectBase::thisreset(lua_State* state) {
		if (!state) return;
		lua_pushinteger(state, 0);
		lua_setglobal(state, "this");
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

void ScriptSystem::reset(lua_State* externalState) {
	m_cache.clear();
	m_bytecode.clear();

	if (!m_ext && m_state)
		lua_close(m_state);

	m_state = externalState;

	if (!m_state)
	{
		m_state = luaL_newstate();
		m_ext = false;
		if (m_state)
		{
			luaL_openlibs(m_state);
		}
	}
	assert(m_state);

}

ScriptSystem::~ScriptSystem()
{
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
	// On_Draw), so the compiled bytecode is kept per source text.
	bytecode_cache_t::iterator it = m_bytecode.find(script);
	if (it == m_bytecode.end())
	{
		size_t size = 0;
		char* bytecode = luau_compile(script.c_str(), script.length(), NULL, &size);
		if (!bytecode)
		{
			m_error = "Can't compile LUA string: out of memory";
			return false;
		}
		it = m_bytecode.insert(std::make_pair(script, std::string(bytecode, size))).first;
		free(bytecode);
	}

	// A compile error is carried inside the bytecode and reported by luau_load.
	const std::string chunkname = "=" + filename;
	const std::string& bytecode = it->second;
	if (luau_load(m_state, chunkname.c_str(), bytecode.data(), bytecode.size(), 0) != 0)
	{
		m_error = "Can't parse LUA string: ";
		m_error += GetLuaError();
		return false;
	}
	return true;
}

bool ScriptSystem::Execute(const std::string& script, const std::string& filename)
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
	std::string str = m_filesystem->load_text(filename);

	auto it = m_cache.find(filename);
	if (it == m_cache.end())
		it = m_cache.insert(std::make_pair(filename, str)).first;
	
	if (str.empty())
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

}