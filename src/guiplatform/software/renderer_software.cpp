// Software render device: a CPU rasteriser for the GUI's textured quads.

#include "../renderer_software.h"
#include "../common/image_decode.h"
#include "../common/quad_vertices.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
	using gui::platform_common::QuadVertex;
	using gui::software_platform::RenderDeviceSoftware;

	// Vertex positions snap to this many steps per pixel, as on GPUs.
	const int64_t kSubpixel = 256;

	// Rows per band: the unit of work a thread takes.
	const int kBandRows = 32;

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

	// Narrows [lo, hi] to the steps i where value + i * step >= 0.
	inline void clipSpan(int64_t value, int64_t step, int64_t& lo, int64_t& hi)
	{
		if (step == 0) {
			if (value < 0) hi = lo - 1;
		}
		else if (step > 0) {
			if (value < 0) lo = (std::max)(lo, (-value + step - 1) / step);
		}
		else {
			if (value < 0) hi = lo - 1;
			else hi = (std::min)(hi, value / -step);
		}
	}

	struct Attributes
	{
		float u, v;
		float r, g, b, a;	// 0..1
	};

	// i / 255 for every byte: the GPU's unorm8 to float conversion.
	struct Unorm8Table
	{
		float value[256];
		Unorm8Table() { for (int i = 0; i < 256; ++i) value[i] = (float)i / 255.f; }
	};
	const Unorm8Table kUnorm8;

	inline Attributes attributesOf(const QuadVertex& v)
	{
		// Packed ARGB.
		Attributes out;
		out.u = v.u;
		out.v = v.v;
		out.a = kUnorm8.value[(v.color >> 24) & 0xff];
		out.r = kUnorm8.value[(v.color >> 16) & 0xff];
		out.g = kUnorm8.value[(v.color >> 8) & 0xff];
		out.b = kUnorm8.value[v.color & 0xff];
		return out;
	}

	inline uint8_t toUnorm8(float x)
	{
		if (!(x > 0.f)) return 0;
		if (x >= 1.f) return 255;
		return (uint8_t)(x * 255.f + 0.5f);
	}

	// One channel of src * srcAlpha + dst * k, where k is 1 - srcAlpha or,
	// for additive blending, 1. The generic loop and the solid fast path both
	// blend through it, so they round the same way.
	inline uint8_t blendChannel(float src, float srcAlpha, float dst, float k)
	{
		return toUnorm8(src * srcAlpha + dst * k);
	}

	// The texels a bilinear sample can read along one axis for coordinates
	// in [lo, hi] (0..1 across the texture), with a texel to spare either
	// side for rounding. False for coordinates that are not finite.
	inline bool bilinearTexels(float lo, float hi, int size, int& first, int& last)
	{
		if (!std::isfinite(lo) || !std::isfinite(hi))
			return false;
		const float top = (float)(size - 1);
		const float a = std::floor(lo * (float)size - 0.5f) - 1.f;
		const float b = std::floor(hi * (float)size - 0.5f) + 2.f;
		first = a <= 0.f ? 0 : (a >= top ? size - 1 : (int)a);
		last = b <= 0.f ? 0 : (b >= top ? size - 1 : (int)b);
		return true;
	}

	// The texels nearest sampling reads for coordinates in [lo, hi] (0..1
	// across the texture), clamped to it. False for coordinates that are
	// not finite.
	inline bool nearestTexels(float lo, float hi, int size, int& first, int& last)
	{
		if (!std::isfinite(lo) || !std::isfinite(hi))
			return false;
		const float top = (float)(size - 1);
		const float a = std::floor(lo * (float)size);
		const float b = std::ceil(hi * (float)size) - 1.f;
		first = a <= 0.f ? 0 : (a >= top ? size - 1 : (int)a);
		last = b <= 0.f ? 0 : (b >= top ? size - 1 : (int)b);
		if (last < first)
			last = first;
		return true;
	}

	// How far, in texels, the texel coordinate the device computes for a
	// pixel (u * size) can be from the exact one. Rounding the barycentric
	// weights to float and interpolating and scaling in float takes about
	// ten roundings of 2^-24 relative, so the error stays under 2^-20 times
	// the largest coordinate and the size. Two pixels' errors add up when
	// one is judged by others, so the slack is 2^-17: four times that.
	inline float texelSlack(float a, float b, float c, int size)
	{
		const float largest = (std::max)({ std::fabs(a), std::fabs(b), std::fabs(c) });
		return largest * (float)size * 7.62939453125e-6f;	// 2^-17
	}

	// True when nearest samples at every coordinate between a and b (in
	// texels, give or take slack) fall in the texels [first, last] of a
	// texture size texels across. Clamping keeps samples past the
	// texture's edges on its first and last texels.
	inline bool betweenTexels(float a, float b, float slack, int first, int last, int size)
	{
		const float lo = (std::min)(a, b) - slack, hi = (std::max)(a, b) + slack;
		return (first == 0 || lo >= (float)first) && (last == size - 1 || hi < (float)(last + 1));
	}

	// Worker threads that share out numbered tasks; the calling thread
	// works too and returns when every task is done.
	class Workers
	{
	public:
		explicit Workers(unsigned int threads)
		{
			for (unsigned int i = 0; i < threads; ++i)
				m_threads.emplace_back([this] { loop(); });
		}

		~Workers()
		{
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				m_stop = true;
			}
			m_wake.notify_all();
			for (std::thread& t : m_threads)
				t.join();
		}

		size_t size() const { return m_threads.size(); }

		void run(int tasks, const std::function<void(int)>& fn)
		{
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				m_fn = &fn;
				m_tasks = tasks;
				m_next = 0;
				m_busy = (int)m_threads.size();
				++m_generation;
			}
			m_wake.notify_all();
			work();
			std::unique_lock<std::mutex> lock(m_mutex);
			m_done.wait(lock, [this] { return m_busy == 0; });
			m_fn = nullptr;
		}

	private:
		void work()
		{
			for (int i = m_next++; i < m_tasks; i = m_next++)
				(*m_fn)(i);
		}

		void loop()
		{
			unsigned long long seen = 0;
			for (;;) {
				{
					std::unique_lock<std::mutex> lock(m_mutex);
					m_wake.wait(lock, [&] { return m_stop || m_generation != seen; });
					if (m_stop)
						return;
					seen = m_generation;
				}
				work();
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					--m_busy;
				}
				m_done.notify_one();
			}
		}

		std::vector<std::thread> m_threads;
		std::mutex m_mutex;
		std::condition_variable m_wake, m_done;
		const std::function<void(int)>* m_fn = nullptr;
		int m_tasks = 0;
		std::atomic<int> m_next{ 0 };
		int m_busy = 0;
		unsigned long long m_generation = 0;
		bool m_stop = false;
	};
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

		// A triangle set up for drawing: fixed-point corners in clockwise
		// order, its pixel rows and columns, and what it draws with.
		struct Triangle
		{
			Point a, b, c;
			Attributes A, B, C;
			int64_t x0, x1, y0, y1;		// pixels whose centre may be inside
			double invArea;
			bool flatColour;			// one colour at every corner
			// Triangles whose pixels all get one colour are drawn without
			// sampling. They are most of the device's fragments: the centre
			// slices of Material shapes (window bodies, shadows, panel fills)
			// and the stretched middles of nine-slice images.
			enum Solid : uint8_t
			{
				NotSolid,
				// A flat-coloured distance field triangle whose field is past
				// the soft edge under all of it.
				SolidField,
				// A flat-coloured textured triangle whose texels are all the
				// same under its UV box. Rounding can carry a sample over the
				// box's edge, so draw() checks it row by row.
				SolidTexels,
			} solid;
			uint8_t texel[4];			// what a SolidTexels triangle samples
			int texelBox[4];			// its uniform texels: x first, x last, y first, y last
			float slackU, slackV;		// texelSlack() of its coordinates
			bool additive;
			// A distance field triangle covers where the texture's alpha is
			// above sdfEdge, fading over sdfSoftness either side; 0 marks an
			// ordinary one. See QuadVertex.
			float sdfEdge;
			float sdfSoftness;
			const TextureSoftware* texture;
		};

		struct RenderDeviceSoftware::Impl
		{
			Target target;
			std::vector<QuadVertex> scratch;
			std::vector<Triangle> queue;
			unsigned int threads = 0;
			bool solidFills = true;
			std::unique_ptr<Workers> workers;

			bool active() const { return target.pixels && target.width && target.height; }

			size_t stride() const { return target.stride ? target.stride : (size_t)target.width * 4; }

			unsigned int threadsToUse() const
			{
				if (threads)
					return threads;
				const unsigned int cores = std::thread::hardware_concurrency();
				return cores ? (std::min)(cores, 8u) : 1u;
			}

			// Sets one triangle of a quad up and queues it; positions are in pixels.
			void setup(const float (&pos)[3][2], const Attributes (&attr)[3],
				const TextureSoftware& tex, bool additive, float sdfEdge, float sdfSoftness)
			{
				// Beyond 2^22 pixels the fixed-point edge products would
				// overflow; NaN or infinite positions draw nothing.
				const float kLimit = 4194304.f;
				for (int i = 0; i < 3; ++i)
					if (!(std::fabs(pos[i][0]) <= kLimit) || !(std::fabs(pos[i][1]) <= kLimit))
						return;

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

				Triangle t;
				t.a = p[i0]; t.b = p[i1]; t.c = p[i2];
				t.A = attr[i0]; t.B = attr[i1]; t.C = attr[i2];

				// Pixels whose centre can fall inside, clamped to the target.
				const int64_t minX = (std::min)({ t.a.x, t.b.x, t.c.x }), maxX = (std::max)({ t.a.x, t.b.x, t.c.x });
				const int64_t minY = (std::min)({ t.a.y, t.b.y, t.c.y }), maxY = (std::max)({ t.a.y, t.b.y, t.c.y });
				const int64_t half = kSubpixel / 2;
				t.x0 = (minX - half + kSubpixel - 1) / kSubpixel;
				t.y0 = (minY - half + kSubpixel - 1) / kSubpixel;
				t.x1 = (maxX - half) / kSubpixel;
				t.y1 = (maxY - half) / kSubpixel;
				if (minX - half < 0) t.x0 = 0;
				if (minY - half < 0) t.y0 = 0;
				t.x0 = (std::max<int64_t>)(t.x0, 0);
				t.y0 = (std::max<int64_t>)(t.y0, 0);
				t.x1 = (std::min<int64_t>)(t.x1, (int64_t)target.width - 1);
				t.y1 = (std::min<int64_t>)(t.y1, (int64_t)target.height - 1);
				if (t.x0 > t.x1 || t.y0 > t.y1)
					return;

				t.invArea = 1.0 / (double)area;
				t.flatColour = t.A.r == t.B.r && t.A.r == t.C.r && t.A.g == t.B.g && t.A.g == t.C.g
					&& t.A.b == t.B.b && t.A.b == t.C.b && t.A.a == t.B.a && t.A.a == t.C.a;
				t.additive = additive;
				t.sdfEdge = sdfEdge;
				t.sdfSoftness = sdfSoftness;
				t.texture = &tex;
				t.solid = Triangle::NotSolid;
				if (solidFills && t.flatColour) {
					if (sdfEdge > 0.f) {
						if (saturated(t))
							t.solid = Triangle::SolidField;
					} else if (uniformTexels(t)) {
						t.solid = Triangle::SolidTexels;
					}
				}
				queue.push_back(t);
			}

			// The field's ramp: coverage is smoothstep((value - lo) * invRange).
			static void fieldRamp(const Triangle& t, float& lo, float& invRange)
			{
				const float soft = (std::max)(t.sdfSoftness, 1e-5f);
				lo = t.sdfEdge - soft;
				invRange = 1.f / (2.f * soft);
			}

			// True when every bilinear sample of the field inside the triangle
			// clamps to full coverage. Samples blend texels the triangle's UV
			// box reaches (with a texel to spare), so it is enough that the
			// smallest of them is past the edge, by a margin that dwarfs float
			// rounding in the interpolation.
			static bool saturated(const Triangle& t)
			{
				const TextureSoftware& tex = *t.texture;
				const int tw = (int)tex.m_width, th = (int)tex.m_height;
				int x0, x1, y0, y1;
				if (!bilinearTexels((std::min)({ t.A.u, t.B.u, t.C.u }), (std::max)({ t.A.u, t.B.u, t.C.u }), tw, x0, x1)
					|| !bilinearTexels((std::min)({ t.A.v, t.B.v, t.C.v }), (std::max)({ t.A.v, t.B.v, t.C.v }), th, y0, y1))
					return false;
				// A minified field would cost more to check than to draw.
				if ((int64_t)(x1 - x0 + 1) * (y1 - y0 + 1) > (t.x1 - t.x0 + 1) * (t.y1 - t.y0 + 1))
					return false;
				float lo, invRange;
				fieldRamp(t, lo, invRange);
				const float* unorm = kUnorm8.value;
				const uint8_t* texels = tex.m_pixels.data();
				for (int y = y0; y <= y1; ++y)
					for (int x = x0; x <= x1; ++x)
						if (!((unorm[texels[((size_t)y * tw + x) * 4 + 3]] - lo) * invRange >= 1.0001f))
							return false;
				return true;
			}

			// True when the texels under a textured triangle's UV box are all
			// the same; fills in the triangle's texel, box and slack.
			static bool uniformTexels(Triangle& t)
			{
				const TextureSoftware& tex = *t.texture;
				const int tw = (int)tex.m_width, th = (int)tex.m_height;
				int x0, x1, y0, y1;
				if (!nearestTexels((std::min)({ t.A.u, t.B.u, t.C.u }), (std::max)({ t.A.u, t.B.u, t.C.u }), tw, x0, x1)
					|| !nearestTexels((std::min)({ t.A.v, t.B.v, t.C.v }), (std::max)({ t.A.v, t.B.v, t.C.v }), th, y0, y1))
					return false;
				// A minified texture would cost more to check than to draw.
				if ((int64_t)(x1 - x0 + 1) * (y1 - y0 + 1) > (t.x1 - t.x0 + 1) * (t.y1 - t.y0 + 1))
					return false;
				const uint8_t* texels = tex.m_pixels.data();
				uint32_t first;
				std::memcpy(&first, texels + ((size_t)y0 * tw + x0) * 4, 4);
				for (int y = y0; y <= y1; ++y)
					for (int x = x0; x <= x1; ++x) {
						uint32_t texel;
						std::memcpy(&texel, texels + ((size_t)y * tw + x) * 4, 4);
						if (texel != first)
							return false;
					}
				std::memcpy(t.texel, &first, 4);
				t.texelBox[0] = x0; t.texelBox[1] = x1;
				t.texelBox[2] = y0; t.texelBox[3] = y1;
				t.slackU = texelSlack(t.A.u, t.B.u, t.C.u, tw);
				t.slackV = texelSlack(t.A.v, t.B.v, t.C.v, th);
				return true;
			}

			// Draws the rows [rowBegin, rowEnd) of a triangle.
			void draw(const Triangle& t, int64_t rowBegin, int64_t rowEnd) const
			{
				const int64_t y0 = (std::max)(t.y0, rowBegin);
				const int64_t y1 = (std::min)(t.y1, rowEnd - 1);
				if (y0 > y1)
					return;

				const Point& a = t.a;
				const Point& b = t.b;
				const Point& c = t.c;
				const Attributes& A = t.A;
				const Attributes& B = t.B;
				const Attributes& C = t.C;

				// Edge functions at the first pixel centre, and their steps.
				// w0 weighs a (edge b->c), w1 weighs b (edge c->a), w2 weighs c.
				// A pixel is inside when every w + bias >= 0.
				const int64_t half = kSubpixel / 2;
				const Point start = { t.x0 * kSubpixel + half, y0 * kSubpixel + half };
				const int64_t bias0 = isTopLeft(b, c) ? 0 : -1;
				const int64_t bias1 = isTopLeft(c, a) ? 0 : -1;
				const int64_t bias2 = isTopLeft(a, b) ? 0 : -1;
				int64_t row0 = edge(b, c, start);
				int64_t row1 = edge(c, a, start);
				int64_t row2 = edge(a, b, start);
				const int64_t dx0 = -(c.y - b.y) * kSubpixel, dy0 = (c.x - b.x) * kSubpixel;
				const int64_t dx1 = -(a.y - c.y) * kSubpixel, dy1 = (a.x - c.x) * kSubpixel;
				const int64_t dx2 = -(b.y - a.y) * kSubpixel, dy2 = (b.x - a.x) * kSubpixel;

				const double invArea = t.invArea;
				const TextureSoftware& tex = *t.texture;
				const uint8_t* texels = tex.m_pixels.data();
				const int tw = (int)tex.m_width, th = (int)tex.m_height;
				const float ftw = (float)tw, fth = (float)th;
				const int ri = target.order == BGRA ? 2 : 0;
				const int bi = target.order == BGRA ? 0 : 2;
				const size_t pitch = stride();
				const bool additive = t.additive;
				const bool flat = t.flatColour;
				const float* unorm = kUnorm8.value;
				const bool field = t.sdfEdge > 0.f;
				float fieldLo, fieldInvRange;
				fieldRamp(t, fieldLo, fieldInvRange);
				static const uint8_t kWhite[4] = { 255, 255, 255, 255 };

				// A solid triangle's colour, worked out as the per-pixel path
				// below works it out (a saturated field's coverage is 1), so
				// its pixels get the same bytes.
				const bool solid = t.solid != Triangle::NotSolid;
				const uint8_t* solidTexel = t.solid == Triangle::SolidTexels ? t.texel : kWhite;
				const float solidA = A.a * (t.solid == Triangle::SolidTexels ? unorm[solidTexel[3]] : 1.f);
				const float solidR = A.r * unorm[solidTexel[0]];
				const float solidG = A.g * unorm[solidTexel[1]];
				const float solidB = A.b * unorm[solidTexel[2]];
				const bool solidOpaque = solidA >= 1.f && !additive;
				const float solidK = additive ? 1.f : 1.f - solidA;
				uint8_t solidColour[4] = {};
				if (solid && solidOpaque) {
					solidColour[ri] = toUnorm8(solidR);
					solidColour[1] = toUnorm8(solidG);
					solidColour[bi] = toUnorm8(solidB);
					solidColour[3] = 255;
				}
				// A blended result depends only on the destination byte, so a
				// large triangle looks it up; building the table costs about
				// as much as blending a thousand pixels.
				uint8_t table[4][256];
				const bool lookup = solid && solidA > 0.f && !solidOpaque && (y1 - y0 + 1) * (t.x1 - t.x0 + 1) >= 4096;
				if (lookup)
					for (int d = 0; d < 256; ++d) {
						table[ri][d] = blendChannel(solidR, solidA, unorm[d], solidK);
						table[1][d] = blendChannel(solidG, solidA, unorm[d], solidK);
						table[bi][d] = blendChannel(solidB, solidA, unorm[d], solidK);
						table[3][d] = blendChannel(solidA, solidA, unorm[d], solidK);
					}
				const auto fillSolid = [&](uint8_t* dst, int64_t n) {
					if (!(solidA > 0.f))
						return;	// leaves the pixels as they are
					if (solidOpaque) {
						for (int64_t i = 0; i < n; ++i, dst += 4)
							std::memcpy(dst, solidColour, 4);
					} else if (lookup) {
						for (int64_t i = 0; i < n; ++i, dst += 4) {
							dst[0] = table[0][dst[0]];
							dst[1] = table[1][dst[1]];
							dst[2] = table[2][dst[2]];
							dst[3] = table[3][dst[3]];
						}
					} else {
						for (int64_t i = 0; i < n; ++i, dst += 4) {
							dst[ri] = blendChannel(solidR, solidA, unorm[dst[ri]], solidK);
							dst[1] = blendChannel(solidG, solidA, unorm[dst[1]], solidK);
							dst[bi] = blendChannel(solidB, solidA, unorm[dst[bi]], solidK);
							dst[3] = blendChannel(solidA, solidA, unorm[dst[3]], solidK);
						}
					}
				};
				// Whether every pixel of the row [lo, hi] samples a SolidTexels
				// triangle's uniform texels. The exact coordinates are affine
				// along the row, so those of the pixels between its ends lie
				// between the ends', and the computed ones stray by less than
				// the slack.
				const auto uniformRow = [&](int64_t lo, int64_t hi) {
					float u[2], v[2];
					const int64_t ends[2] = { lo, hi };
					for (int e = 0; e < 2; ++e) {
						const float l0 = (float)((double)(row0 + ends[e] * dx0) * invArea);
						const float l1 = (float)((double)(row1 + ends[e] * dx1) * invArea);
						const float l2 = 1.f - l0 - l1;
						u[e] = (l0 * A.u + l1 * B.u + l2 * C.u) * ftw;
						v[e] = (l0 * A.v + l1 * B.v + l2 * C.v) * fth;
					}
					return betweenTexels(u[0], u[1], t.slackU, t.texelBox[0], t.texelBox[1], tw)
						&& betweenTexels(v[0], v[1], t.slackV, t.texelBox[2], t.texelBox[3], th);
				};

				for (int64_t y = y0; y <= y1; ++y, row0 += dy0, row1 += dy1, row2 += dy2)
				{
					// The pixels of this row inside all three edges.
					int64_t lo = 0, hi = t.x1 - t.x0;
					clipSpan(row0 + bias0, dx0, lo, hi);
					clipSpan(row1 + bias1, dx1, lo, hi);
					clipSpan(row2 + bias2, dx2, lo, hi);
					if (lo > hi)
						continue;

					uint8_t* dst = target.pixels + (size_t)y * pitch + (size_t)(t.x0 + lo) * 4;
					if (solid && (t.solid == Triangle::SolidField || uniformRow(lo, hi))) {
						fillSolid(dst, hi - lo + 1);
						continue;
					}

					int64_t w0 = row0 + lo * dx0, w1 = row1 + lo * dx1;
					for (int64_t i = lo; i <= hi; ++i, w0 += dx0, w1 += dx1, dst += 4)
					{
						const float l0 = (float)((double)w0 * invArea);
						const float l1 = (float)((double)w1 * invArea);
						const float l2 = 1.f - l0 - l1;

						const float u = l0 * A.u + l1 * B.u + l2 * C.u;
						const float v = l0 * A.v + l1 * B.v + l2 * C.v;
						const uint8_t* tp;
						float ta;	// the texture's alpha, or the field's coverage
						if (field) {
							// The field filtered bilinearly, as the GPU devices'
							// shaders do by hand, then smoothstep around the edge.
							const float px = u * ftw - 0.5f, py = v * fth - 0.5f;
							const float flx = std::floor(px), fly = std::floor(py);
							const float fx = px - flx, fy = py - fly;
							int tx0 = (int)flx, ty0 = (int)fly;
							int tx1 = tx0 + 1, ty1 = ty0 + 1;
							tx0 = tx0 < 0 ? 0 : (tx0 >= tw ? tw - 1 : tx0);
							tx1 = tx1 < 0 ? 0 : (tx1 >= tw ? tw - 1 : tx1);
							ty0 = ty0 < 0 ? 0 : (ty0 >= th ? th - 1 : ty0);
							ty1 = ty1 < 0 ? 0 : (ty1 >= th ? th - 1 : ty1);
							const float f00 = unorm[texels[((size_t)ty0 * tw + tx0) * 4 + 3]];
							const float f10 = unorm[texels[((size_t)ty0 * tw + tx1) * 4 + 3]];
							const float f01 = unorm[texels[((size_t)ty1 * tw + tx0) * 4 + 3]];
							const float f11 = unorm[texels[((size_t)ty1 * tw + tx1) * 4 + 3]];
							const float top = f00 + (f10 - f00) * fx;
							const float bottom = f01 + (f11 - f01) * fx;
							const float value = top + (bottom - top) * fy;
							float s = (value - fieldLo) * fieldInvRange;
							if (!(s > 0.f))
								continue;	// outside: leaves the pixel as it is
							if (s > 1.f) s = 1.f;
							ta = s * s * (3.f - 2.f * s);
							tp = kWhite;
						} else {
							int tx = (int)std::floor(u * ftw);
							int ty = (int)std::floor(v * fth);
							tx = tx < 0 ? 0 : (tx >= tw ? tw - 1 : tx);
							ty = ty < 0 ? 0 : (ty >= th ? th - 1 : ty);
							tp = texels + ((size_t)ty * tw + tx) * 4;
							if (!tp[3])
								continue;	// a clear texel leaves the pixel as it is
							ta = unorm[tp[3]];
						}

						float cr, cg, cb, ca;
						if (flat) {
							cr = A.r; cg = A.g; cb = A.b; ca = A.a;
						} else {
							cr = l0 * A.r + l1 * B.r + l2 * C.r;
							cg = l0 * A.g + l1 * B.g + l2 * C.g;
							cb = l0 * A.b + l1 * B.b + l2 * C.b;
							ca = l0 * A.a + l1 * B.a + l2 * C.a;
						}

						const float sa = ca * ta;
						if (!(sa > 0.f))
							continue;	// leaves the pixel as it is in both blend modes
						const float sr = cr * unorm[tp[0]];
						const float sg = cg * unorm[tp[1]];
						const float sb = cb * unorm[tp[2]];

						if (sa >= 1.f && !additive) {
							// Opaque: dst * 0 adds nothing.
							dst[ri] = toUnorm8(sr);
							dst[1] = toUnorm8(sg);
							dst[bi] = toUnorm8(sb);
							dst[3] = 255;
							continue;
						}

						// src * srcAlpha + dst * (1 - srcAlpha), or + dst * 1.
						const float k = additive ? 1.f : 1.f - sa;
						dst[ri] = blendChannel(sr, sa, unorm[dst[ri]], k);
						dst[1] = blendChannel(sg, sa, unorm[dst[1]], k);
						dst[bi] = blendChannel(sb, sa, unorm[dst[bi]], k);
						dst[3] = blendChannel(sa, sa, unorm[dst[3]], k);
					}
				}
			}

			// Draws the queued triangles in order, band by band.
			void flush()
			{
				if (queue.empty())
					return;
				const int64_t height = (int64_t)target.height;
				const int bands = (int)((height + kBandRows - 1) / kBandRows);
				const unsigned int count = threadsToUse();

				if (count <= 1 || bands <= 1) {
					if (count <= 1)
						workers.reset();	// stop the threads a larger count started
					for (const Triangle& t : queue)
						draw(t, 0, height);
				} else {
					if (!workers || workers->size() != count - 1)
						workers.reset(new Workers(count - 1));
					const std::function<void(int)> band = [this, height](int index) {
						const int64_t begin = (int64_t)index * kBandRows;
						const int64_t end = (std::min)(begin + kBandRows, height);
						for (const Triangle& t : queue)
							if (t.y1 >= begin && t.y0 < end)
								draw(t, begin, end);
					};
					workers->run(bands, band);
				}
				queue.clear();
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
					setup(t0, a0, tex, additive, v[0].sdfEdge, v[0].sdfSoftness);
					const float t1[3][2] = { { pos[1][0], pos[1][1] }, { pos[2][0], pos[2][1] }, { pos[3][0], pos[3][1] } };
					const Attributes a1[3] = { attr[1], attr[2], attr[3] };
					setup(t1, a1, tex, additive, v[0].sdfEdge, v[0].sdfSoftness);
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
			m_impl->flush();
			m_impl->target = Target();
		}

		void RenderDeviceSoftware::setThreadCount(unsigned int count)
		{
			m_impl->threads = count;
		}

		unsigned int RenderDeviceSoftware::threadCount() const
		{
			return m_impl->threadsToUse();
		}

		void RenderDeviceSoftware::setSolidFills(bool on)
		{
			m_impl->solidFills = on;
		}

		bool RenderDeviceSoftware::solidFills() const
		{
			return m_impl->solidFills;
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
			const size_t rowBytes = (size_t)target.width * 4;
			if (!rowBytes || !target.height)
				return;
			// One row by pixels, the rest copied from it.
			uint8_t* first = target.pixels;
			for (unsigned int x = 0; x < target.width; ++x)
				memcpy(first + (size_t)x * 4, px, 4);
			for (unsigned int y = 1; y < target.height; ++y)
				memcpy(target.pixels + (size_t)y * pitch, first, rowBytes);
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
			m.flush();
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

				if (batch.callbackInfo.window && batch.callbackInfo.afterRenderCallback) {
					// The callback draws over what came before it.
					m.flush();
					batch.callbackInfo.afterRenderCallback(batch.callbackInfo.window, batch.callbackInfo.dest, batch.callbackInfo.clip);
				}
			}
			m.flush();
		}
	}
}
