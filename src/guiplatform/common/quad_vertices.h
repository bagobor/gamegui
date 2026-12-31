#pragma once

// The vertex layout every render device draws the GUI with, and the code that
// turns guilib's quads into it. Each quad is four vertices,
//   0 -- 1
//   |    |
//   2 -- 3
// drawn as the triangles 0-2-1 and 1-2-3 from a shared index buffer.

#include <guilib/guilib.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace gui
{
	namespace platform_common
	{
		struct GlassRegion
		{
			unsigned x, y, width, height;
		};

		// All backends copy the same top-left rectangle. Round outwards to
		// cover fractional viewport scales and clamp to the actual target.
		inline GlassRegion glassRegion(const BatchInfo& batch, const RenderDevice& device, Size scale, unsigned width, unsigned height)
		{
			const auto& vp = device.getViewport();
			const Rect& area = batch.glassRegion;
			if (!vp.w || !vp.h || area.empty())
				return {};
			const double sx = (double)width * scale.width / vp.w;
			const double sy = (double)height * scale.height / vp.h;
			const auto x = (unsigned)std::clamp(std::floor(area.m_left * sx), 0.0, (double)width);
			const auto y = (unsigned)std::clamp(std::floor(area.m_top * sy), 0.0, (double)height);
			const auto right = (unsigned)std::clamp(std::ceil(area.m_right * sx), (double)x, (double)width);
			const auto bottom = (unsigned)std::clamp(std::ceil(area.m_bottom * sy), (double)y, (double)height);
			return { x, y, right - x, bottom - y };
		}

		struct QuadVertex
		{
			float x, y;           //!< position in GUI units, origin top left
			float u, v;           //!< texture coordinates
			uint32_t color;       //!< packed ARGB: in memory the bytes read b, g, r, a
			// Distance field quads: the texture's alpha is a glyph's distance
			// field, and the shader covers it where it is above the edge,
			// fading over the softness either side. An edge of 0 marks an
			// ordinary quad, drawn as colour times texture.
			float sdfEdge;
			float sdfSoftness;
		};

		enum
		{
			VERTICES_PER_QUAD = 4,
			INDICES_PER_QUAD = 6,
			// 16-bit indices reach 65536 vertices: 16384 quads.
			MAX_QUADS_PER_DRAW = 16384,
		};

		/// Truncates a GUI coordinate to the device pixel grid, 'ps' device
		/// pixels per unit; keeps one-pixel lines and text crisp.
		inline float pixelAligned(float x, float ps)
		{
			return (float)((int)(x * ps)) / ps;
		}

		/// Writes the four vertices of q to v and advances v past them.
		inline void fillQuadVertices(const QuadInfo& q, QuadVertex*& v, float scaleX, float scaleY, float ps)
		{
			QuadVertex& v0 = *v; ++v;
			QuadVertex& v1 = *v; ++v;
			QuadVertex& v2 = *v; ++v;
			QuadVertex& v3 = *v; ++v;

			v0.x = pixelAligned(q.positions[0].x * scaleX, ps);
			v1.x = pixelAligned(q.positions[1].x * scaleX, ps);
			v2.x = pixelAligned(q.positions[2].x * scaleX, ps);
			v3.x = pixelAligned(q.positions[3].x * scaleX, ps);

			v0.y = pixelAligned(q.positions[0].y * scaleY, ps);
			v1.y = pixelAligned(q.positions[1].y * scaleY, ps);
			v2.y = pixelAligned(q.positions[2].y * scaleY, ps);
			v3.y = pixelAligned(q.positions[3].y * scaleY, ps);

			v0.u = v2.u = q.texPosition.m_left;
			v0.v = v1.v = q.texPosition.m_top;
			v1.u = v3.u = q.texPosition.m_right;
			v2.v = v3.v = q.texPosition.m_bottom;

			v0.color = (uint32_t)q.topLeftCol;
			v1.color = (uint32_t)q.topRightCol;
			v2.color = (uint32_t)q.bottomLeftCol;
			v3.color = (uint32_t)q.bottomRightCol;

			v0.sdfEdge = v1.sdfEdge = v2.sdfEdge = v3.sdfEdge = q.sdfEdge;
			v0.sdfSoftness = v1.sdfSoftness = v2.sdfSoftness = v3.sdfSoftness = q.sdfSoftness;
		}

		/// What a device's kept vertices were made from: the renderer's frame
		/// version (RenderDevice::frameDamage) and the scales. While a frame
		/// matches, its quads and batches are the ones the vertices were
		/// filled from, so the device may draw them again as they are.
		struct KeptVertices
		{
			unsigned version = 0;
			float scaleX = 0.f, scaleY = 0.f, pixelScale = 0.f;

			bool matches(unsigned v, float sx, float sy, float ps) const
			{
				return v != 0 && v == version && sx == scaleX && sy == scaleY && ps == pixelScale;
			}
			void keep(unsigned v, float sx, float sy, float ps)
			{
				version = v; scaleX = sx; scaleY = sy; pixelScale = ps;
			}
			void invalidate() { version = 0; }
		};

		/// Fills indices for quad_count quads (at most MAX_QUADS_PER_DRAW).
		inline void fillQuadIndices(uint16_t* indices, size_t quad_count)
		{
			for (size_t q = 0; q < quad_count; ++q)
			{
				const uint16_t i = (uint16_t)(q * VERTICES_PER_QUAD);
				uint16_t* out = indices + q * INDICES_PER_QUAD;
				out[0] = i + 0; out[1] = i + 2; out[2] = i + 1;
				out[3] = i + 1; out[4] = i + 2; out[5] = i + 3;
			}
		}
	}
}
