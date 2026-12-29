#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace gui::platform_common
{
	// Rectangles refer to the complete, latest CPU page. A texture that
	// missed several edits can catch up without replaying old pixel data.
	struct Patch
	{
		unsigned x, y, width, height;

		uint64_t area() const { return static_cast<uint64_t>(width) * height; }

		Patch bounds(Patch other) const
		{
			const auto left = (std::min)(x, other.x);
			const auto top = (std::min)(y, other.y);
			return { left, top, (std::max)(x + width, other.x + other.width) - left,
				(std::max)(y + height, other.y + other.height) - top };
		}
	};

	class DirtyRegions
	{
	public:
		void clear() { m_count = 0; }
		bool empty() const { return m_count == 0; }
		const Patch* begin() const { return m_patches.data(); }
		const Patch* end() const { return begin() + m_count; }

		void include(Patch patch)
		{
			// Coalesce close glyphs, allowing up to 25% padding. At a
			// shelf wrap, keep edits at opposite ends of the page separate.
			size_t closest = 0;
			uint64_t leastExtra = UINT64_MAX;
			for (size_t i = 0; i < m_count; ++i)
			{
				const Patch combined = patch.bounds(m_patches[i]);
				const auto sum = m_patches[i].area() + patch.area();
				if (combined.area() <= sum + sum / 4)
				{
					m_patches[i] = combined;
					return;
				}
				const auto extra = combined.area() - sum;
				if (extra < leastExtra)
				{
					closest = i;
					leastExtra = extra;
				}
			}
			// Bound both storage and upload calls, even for a long-idle copy.
			if (m_count < m_patches.size())
				m_patches[m_count++] = patch;
			else
				m_patches[closest] = patch.bounds(m_patches[closest]);
		}

	private:
		std::array<Patch, 4> m_patches{};
		size_t m_count = 0;
	};
}
