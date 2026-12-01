#include "stdafx.h"
#include "memorystats.h"
#include "system.h"
#include "renderer.h"
#include "windowmanager.h"

#include <lua.h>

namespace gui
{

MemoryStats System::getMemoryStats()
{
	MemoryStats stats;

	const auto textures = m_render.getTextureCache().resources().stats();
	stats.textures.count = textures.live;
	stats.textures.bytes = textures.liveSize;
	stats.cachedTextures.count = textures.cached;
	stats.cachedTextures.bytes = textures.cachedSize;

	m_windowMgr->collectMemoryStats(stats);

	if (lua_State* L = m_scriptSys.getLuaState())
		stats.scriptBytes = (std::size_t)lua_gc(L, LUA_GCCOUNT, 0) * 1024 + (std::size_t)lua_gc(L, LUA_GCCOUNTB, 0);

	return stats;
}

}
