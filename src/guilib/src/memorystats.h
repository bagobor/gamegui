#pragma once

#include <cstddef>

namespace gui
{
	// Memory the GUI holds, by kind of resource; see System::getMemoryStats().
	// Sizes are estimates: textures count their pixels, tables count their
	// elements plus typical container overhead. Nothing is counted twice.
	struct MemoryStats
	{
		struct Group
		{
			std::size_t count = 0;
			std::size_t bytes = 0;
		};

		// textures loaded from files and in use
		Group textures;
		// released file textures kept for reuse (see the texture cache budget)
		Group cachedTextures;
		// fonts: glyph atlas textures, glyph and kerning tables, font file data
		Group fonts;
		// imagesets: their image tables (their textures are counted above)
		Group imagesets;
		// windows' cached quads (WindowBase::draw): count is the windows
		// holding any
		Group drawCaches;
		// the Luau heap
		std::size_t scriptBytes = 0;

		std::size_t total() const
		{
			return textures.bytes + cachedTextures.bytes + fonts.bytes + imagesets.bytes + drawCaches.bytes + scriptBytes;
		}
	};

	// Typical per-element overhead of node-based standard containers (the node
	// links and the allocator header), used by the estimates.
	constexpr std::size_t kTreeNodeOverhead = 4 * sizeof(void*);
	constexpr std::size_t kHashNodeOverhead = 3 * sizeof(void*);
}
