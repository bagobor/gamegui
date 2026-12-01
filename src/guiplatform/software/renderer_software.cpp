// Software render device: a CPU rasteriser for the GUI's textured quads.

#include "../renderer_software.h"
#include "../common/image_decode.h"
#include "../common/quad_vertices.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace
{
	using gui::platform_common::QuadVertex;
	using gui::software_platform::RenderDeviceSoftware;

	// Vertex positions snap to this many steps per pixel, as on GPUs.
	const int64_t kSubpixel = 256;

	struct Point
	{
		int64_t x, y;	// pixels * kSubpixel
	};

	// Twice the signed area of a, b, p: positive when p lies to the right of
	// a->b with y pointing down.
	inline int64_t edge(const Point& a, const Point& b, const Point& p)
	{
		return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
	}

	// Top-left fill rule for an edge whose triangle lies to its right: a
	// pixel centre exactly on the edge belongs to the triangle only if the
	// edge is a top edge (horizontal, interior below) or a left edge.
	inline bool isTopLeft(const Point& a, const Point& b)
	{
		const int64_t dx = b.x - a.x, dy = b.y - a.y;
		return dy < 0 || (dy == 0 && dx > 0);
	}

	struct Attributes
	{
		float u, v;
		float r, g, b, a;	// 0..1
	};

	inline Attributes attributesOf(const QuadVertex& v)
	{
		// Packed ARGB.
		Attributes out;
		out.u = v.u;
		out.v = v.v;
		out.a = (float)((v.color >> 24) & 0xff) / 255.f;
		out.r = (float)((v.color >> 16) & 0xff) / 255.f;
		out.g = (float)((v.color >> 8) & 0xff) / 255.f;
		out.b = (float)(v.color & 0xff) / 255.f;
		return out;
	}

	inline uint8_t toUnorm8(float x)
	{
		if (!(x > 0.f)) return 0;
		if (x >= 1.f) return 255;
		return (uint8_t)(x * 255.f + 0.5f);
	}
}

namespace gui
{
	namespace software_platform
	{
		class TextureSoftware : public Texture
		{
		public:
			explicit TextureSoftware(RenderDevice& owner) : Texture(owner) {}

			bool init(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format)
			{
				if (!width || !height)
					return false;
				std::vector<uint8_t> rgba;
				if (!platform_common::convertToRGBA8(data, size, width, height, format, rgba))
					return false;
				assign(std::move(rgba), width, height, format);
				return true;
			}

			void assign(std::vector<uint8_t> rgba, unsigned int width, unsigned int height, PixelFormat format)
			{
				m_pixels = std::move(rgba);
				m_width = width;
				m_height = height;
				m_size.width = (float)width;
				m_size.height = (float)height;
				m_format = format;
			}

			void setSource(const std::string& filename)
			{
				m_filename = filename;
				m_image_format = DF_PNG;
			}

			void update(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format) override
			{
				init(data, size, width, height, format);
			}

			std::vector<uint8_t> m_pixels;	// RGBA8, top row first
			unsigned int m_width = 0;
			unsigned int m_height = 0;
		};

		struct RenderDeviceSoftware::Impl
		{
			Target target;
			std::vector<QuadVertex> scratch;

			bool active() const { return target.pixels && target.width && target.height; }

			size_t stride() const { return target.stride ? target.stride : (size_t)target.width * 4; }

			// Draws one triangle of a quad; positions are in pixels.
			void triangle(const float (&pos)[3][2], const Attributes (&attr)[3],
				const TextureSoftware& tex, bool additive)
			{
				Point p[3];
				for (int i = 0; i < 3; ++i) {
					p[i].x = (int64_t)std::llround((double)pos[i][0] * kSubpixel);
					p[i].y = (int64_t)std::llround((double)pos[i][1] * kSubpixel);
				}

				int i0 = 0, i1 = 1, i2 = 2;
				int64_t area = edge(p[i0], p[i1], p[i2]);
				if (area == 0)
					return;
				if (area < 0) {
					// Culling is off on the GPU devices: draw both windings.
					std::swap(i1, i2);
					area = -area;
				}
				const Point& a = p[i0];
				const Point& b = p[i1];
				const Point& c = p[i2];
				const Attributes& A = attr[i0];
				const Attributes& B = attr[i1];
				const Attributes& C = attr[i2];

				// Pixels whose centre can fall inside, clamped to the target.
				const int64_t minX = (std::min)({ a.x, b.x, c.x }), maxX = (std::max)({ a.x, b.x, c.x });
				const int64_t minY = (std::min)({ a.y, b.y, c.y }), maxY = (std::max)({ a.y, b.y, c.y });
				const int64_t half = kSubpixel / 2;
				int64_t x0 = (minX - half + kSubpixel - 1) / kSubpixel;
				int64_t y0 = (minY - half + kSubpixel - 1) / kSubpixel;
				int64_t x1 = (maxX - half) / kSubpixel;
				int64_t y1 = (maxY - half) / kSubpixel;
				if (minX - half < 0) x0 = 0;
				if (minY - half < 0) y0 = 0;
				x0 = (std::max<int64_t>)(x0, 0);
				y0 = (std::max<int64_t>)(y0, 0);
				x1 = (std::min<int64_t>)(x1, (int64_t)target.width - 1);
				y1 = (std::min<int64_t>)(y1, (int64_t)target.height - 1);
				if (x0 > x1 || y0 > y1)
					return;

				// Edge functions at the first pixel centre, and their steps.
				// w0 weighs a (edge b->c), w1 weighs b (edge c->a), w2 weighs c.
				const Point start = { x0 * kSubpixel + half, y0 * kSubpixel + half };
				const int64_t bias0 = isTopLeft(b, c) ? 0 : -1;
				const int64_t bias1 = isTopLeft(c, a) ? 0 : -1;
				const int64_t bias2 = isTopLeft(a, b) ? 0 : -1;
				int64_t row0 = edge(b, c, start);
				int64_t row1 = edge(c, a, start);
				int64_t row2 = edge(a, b, start);
				const int64_t dx0 = -(c.y - b.y) * kSubpixel, dy0 = (c.x - b.x) * kSubpixel;
				const int64_t dx1 = -(a.y - c.y) * kSubpixel, dy1 = (a.x - c.x) * kSubpixel;
				const int64_t dx2 = -(b.y - a.y) * kSubpixel, dy2 = (b.x - a.x) * kSubpixel;

				const double invArea = 1.0 / (double)area;
				const uint8_t* texels = tex.m_pixels.data();
				const int tw = (int)tex.m_width, th = (int)tex.m_height;
				const bool bgra = target.order == BGRA;
				const size_t pitch = stride();

				for (int64_t y = y0; y <= y1; ++y, row0 += dy0, row1 += dy1, row2 += dy2)
				{
					int64_t w0 = row0, w1 = row1, w2 = row2;
					uint8_t* dst = target.pixels + (size_t)y * pitch + (size_t)x0 * 4;
					for (int64_t x = x0; x <= x1; ++x, w0 += dx0, w1 += dx1, w2 += dx2, dst += 4)
					{
						if (w0 + bias0 < 0 || w1 + bias1 < 0 || w2 + bias2 < 0)
							continue;

						const float l0 = (float)((double)w0 * invArea);
						const float l1 = (float)((double)w1 * invArea);
						const float l2 = 1.f - l0 - l1;

						const float u = l0 * A.u + l1 * B.u + l2 * C.u;
						const float v = l0 * A.v + l1 * B.v + l2 * C.v;
						int tx = (int)std::floor(u * (float)tw);
						int ty = (int)std::floor(v * (float)th);
						tx = tx < 0 ? 0 : (tx >= tw ? tw - 1 : tx);
						ty = ty < 0 ? 0 : (ty >= th ? th - 1 : ty);
						const uint8_t* t = texels + ((size_t)ty * tw + tx) * 4;

						const float sa = (l0 * A.a + l1 * B.a + l2 * C.a) * ((float)t[3] / 255.f);
						if (!(sa > 0.f))
							continue;	// leaves the pixel as it is in both blend modes
						const float sr = (l0 * A.r + l1 * B.r + l2 * C.r) * ((float)t[0] / 255.f);
						const float sg = (l0 * A.g + l1 * B.g + l2 * C.g) * ((float)t[1] / 255.f);
						const float sb = (l0 * A.b + l1 * B.b + l2 * C.b) * ((float)t[2] / 255.f);

						uint8_t* pr = bgra ? dst + 2 : dst;
						uint8_t* pg = dst + 1;
						uint8_t* pb = bgra ? dst : dst + 2;
						uint8_t* pa = dst + 3;
						const float dr = (float)*pr / 255.f, dg = (float)*pg / 255.f;
						const float db = (float)*pb / 255.f, da = (float)*pa / 255.f;

						// src * srcAlpha + dst * (1 - srcAlpha), or + dst * 1.
						const float k = additive ? 1.f : 1.f - sa;
						*pr = toUnorm8(sr * sa + dr * k);
						*pg = toUnorm8(sg * sa + dg * k);
						*pb = toUnorm8(sb * sa + db * k);
						*pa = toUnorm8(sa * sa + da * k);
					}
				}
			}

			void quads(const RenderDevice& owner, const QuadVertex* v, size_t count, const TextureSoftware& tex, bool additive)
			{
				const RenderDevice::ViewPort& vp = owner.getViewport();
				if (!vp.w || !vp.h || tex.m_pixels.empty())
					return;
				const float sx = (float)target.width / (float)vp.w;
				const float sy = (float)target.height / (float)vp.h;

				for (size_t q = 0; q < count; ++q, v += platform_common::VERTICES_PER_QUAD)
				{
					float pos[4][2];
					Attributes attr[4];
					for (int i = 0; i < 4; ++i) {
						pos[i][0] = v[i].x * sx;
						pos[i][1] = v[i].y * sy;
						attr[i] = attributesOf(v[i]);
					}
					// The triangles 0-2-1 and 1-2-3, as the GPU devices index them.
					const float t0[3][2] = { { pos[0][0], pos[0][1] }, { pos[2][0], pos[2][1] }, { pos[1][0], pos[1][1] } };
					const Attributes a0[3] = { attr[0], attr[2], attr[1] };
					triangle(t0, a0, tex, additive);
					const float t1[3][2] = { { pos[1][0], pos[1][1] }, { pos[2][0], pos[2][1] }, { pos[3][0], pos[3][1] } };
					const Attributes a1[3] = { attr[1], attr[2], attr[3] };
					triangle(t1, a1, tex, additive);
				}
			}
		};

		RenderDeviceSoftware::RenderDeviceSoftware(filesystem_ptr fs)
			: m_filesystem(fs)
			, m_impl(new Impl)
		{
			viewport.x = viewport.y = 0;
			viewport.w = 1024;
			viewport.h = 768;
		}

		RenderDeviceSoftware::~RenderDeviceSoftware() = default;

		void RenderDeviceSoftware::beginFrame(const Target& target)
		{
			m_impl->target = target;
		}

		void RenderDeviceSoftware::endFrame()
		{
			m_impl->target = Target();
		}

		const RenderDeviceSoftware::Target& RenderDeviceSoftware::currentTarget() const
		{
			return m_impl->target;
		}

		void RenderDeviceSoftware::clear(const Target& target, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
		{
			if (!target.pixels)
				return;
			const uint8_t px[4] = {
				target.order == BGRA ? b : r, g, target.order == BGRA ? r : b, a };
			const size_t pitch = target.stride ? target.stride : (size_t)target.width * 4;
			for (unsigned int y = 0; y < target.height; ++y) {
				uint8_t* row = target.pixels + (size_t)y * pitch;
				for (unsigned int x = 0; x < target.width; ++x)
					memcpy(row + (size_t)x * 4, px, 4);
			}
		}

		TexturePtr RenderDeviceSoftware::createTexture(const void* data, size_t size, unsigned int width, unsigned int height, Texture::PixelFormat format)
		{
			auto texture = std::make_shared<TextureSoftware>(*this);
			if (!texture->init(data, size, width, height, format))
				return TexturePtr();
			return texture;
		}

		TexturePtr RenderDeviceSoftware::createTexture(const std::string& filename)
		{
			if (!m_filesystem)
				return TexturePtr();

			std::vector<uint8_t> rgba;
			unsigned int width = 0, height = 0;
			if (!platform_common::loadImageFile(*m_filesystem, filename, rgba, width, height))
				return TexturePtr();

			auto texture = std::make_shared<TextureSoftware>(*this);
			texture->assign(std::move(rgba), width, height, Texture::PF_RGBA8888);
			texture->setSource(filename);
			return texture;
		}

		void RenderDeviceSoftware::renderImmediate(const QuadInfo& q, Texture* texture, bool isAdditive)
		{
			Impl& m = *m_impl;
			if (!m.active() || !texture)
				return;

			QuadVertex vertices[platform_common::VERTICES_PER_QUAD];
			QuadVertex* v = vertices;
			platform_common::fillQuadVertices(q, v, 1.f, 1.f, m_pixelScale);
			m.quads(*this, vertices, 1, *static_cast<TextureSoftware*>(texture), isAdditive);
		}

		void RenderDeviceSoftware::render(const Batches& batches, const Quads& quads, size_t num_batches, Size scale)
		{
			Impl& m = *m_impl;
			if (!m.active())
				return;

			for (size_t b = 0; b < num_batches; ++b)
			{
				const BatchInfo& batch = batches[b];
				if (batch.texture && batch.numQuads)
				{
					m.scratch.resize(batch.numQuads * platform_common::VERTICES_PER_QUAD);
					QuadVertex* v = m.scratch.data();
					const QuadInfo* quad = &quads[batch.startQuad];
					for (size_t i = 0; i < batch.numQuads; ++i, ++quad)
						platform_common::fillQuadVertices(*quad, v, scale.width, scale.height, m_pixelScale);

					m.quads(*this, m.scratch.data(), batch.numQuads,
						*static_cast<TextureSoftware*>(batch.texture), batch.isAdditiveBlend);
				}

				if (batch.callbackInfo.window && batch.callbackInfo.afterRenderCallback)
					batch.callbackInfo.afterRenderCallback(batch.callbackInfo.window, batch.callbackInfo.dest, batch.callbackInfo.clip);
			}
		}
	}
}
