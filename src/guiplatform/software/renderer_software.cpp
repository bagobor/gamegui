// Software render device: a CPU rasteriser for the GUI's textured quads.

#include "../renderer_software.h"
#include "../common/image_decode.h"
#include "../common/quad_vertices.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <vector>

// NEON: the per-pixel loops blend four pixels at a time on little-endian
// AArch64 with GCC or Clang.
#if defined(__aarch64__) && defined(__ARM_NEON) && !defined(__ARM_BIG_ENDIAN) && defined(__GNUC__)
#define GAMEGUI_SOFTWARE_NEON 1
#include <arm_neon.h>
#else
#define GAMEGUI_SOFTWARE_NEON 0
#endif

namespace
{
	using gui::platform_common::GlassRegion;
	using gui::platform_common::QuadVertex;
	using gui::software_platform::RenderDeviceSoftware;

	// Vertex positions snap to this many steps per pixel, as on GPUs.
	const int64_t kSubpixel = 256;

	// Rows per band: the unit of work a thread takes.
	const int kBandRows = 32;

	// With a kept frame, what changed is repainted by tiles this many pixels
	// square, a tile row at a time: a row of a band.
	const int kTile = kBandRows;

	// Pixels around a damaged area also repainted: pixel snapping may move a
	// quad's edge by part of a pixel.
	const int kDamagePad = 2;

	// Distance field triangles are judged in tiles of this many pixels.
	const int64_t kTileRows = 4;
	const int64_t kTileColumns = 16;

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

	// a * b + c. Where the NEON loops run it is fused, as they fuse it (and
	// as Clang fuses it there anyway), so the scalar and vector loops round
	// alike whatever the compiler's contraction setting.
	inline float mulAdd(float a, float b, float c)
	{
#if GAMEGUI_SOFTWARE_NEON
		return __builtin_fmaf(a, b, c);
#else
		return a * b + c;
#endif
	}

	inline uint8_t toUnorm8(float x)
	{
		if (!(x > 0.f)) return 0;
		if (x >= 1.f) return 255;
		return (uint8_t)mulAdd(x, 255.f, 0.5f);
	}

	// One channel of src * srcAlpha + dst * k, where k is 1 - srcAlpha or,
	// for additive blending, 1. The generic loop and the solid fast path both
	// blend through it, so they round the same way.
	inline uint8_t blendChannel(float src, float srcAlpha, float dst, float k)
	{
		return toUnorm8(mulAdd(src, srcAlpha, dst * k));
	}

#if GAMEGUI_SOFTWARE_NEON
	// The same arithmetic on four pixels, operation for operation, so the
	// bytes are the same as the scalar code's.
	namespace simd
	{
		// i / 255, rounded as the kUnorm8 table is.
		inline float32x4_t unorm(uint32x4_t bytes)
		{
			return vdivq_f32(vcvtq_f32_u32(bytes), vdupq_n_f32(255.f));
		}

		inline uint32x4_t toUnorm8(float32x4_t x)
		{
			// maxnm takes NaN to 0, as the scalar one does.
			x = vminq_f32(vmaxnmq_f32(x, vdupq_n_f32(0.f)), vdupq_n_f32(1.f));
			return vcvtq_u32_f32(vfmaq_f32(vdupq_n_f32(0.5f), x, vdupq_n_f32(255.f)));
		}

		inline uint32x4_t blendChannel(float32x4_t src, float32x4_t srcAlpha, uint32x4_t dst, float32x4_t k)
		{
			return toUnorm8(vfmaq_f32(vmulq_f32(unorm(dst), k), src, srcAlpha));
		}

		// Four pixels from their bytes, first byte lowest.
		inline uint32x4_t pack(uint32x4_t c0, uint32x4_t c1, uint32x4_t c2, uint32x4_t c3)
		{
			return vorrq_u32(vorrq_u32(c0, vshlq_n_u32(c1, 8)), vorrq_u32(vshlq_n_u32(c2, 16), vshlq_n_u32(c3, 24)));
		}

		// Four target pixels blended with the colours s0, s1 and s2 of
		// their first three bytes and alpha sa.
		inline uint32x4_t blend(uint32x4_t pixels, float32x4_t s0, float32x4_t s1, float32x4_t s2,
			float32x4_t sa, float32x4_t k)
		{
			const uint32x4_t byte = vdupq_n_u32(0xff);
			return pack(blendChannel(s0, sa, vandq_u32(pixels, byte), k),
				blendChannel(s1, sa, vandq_u32(vshrq_n_u32(pixels, 8), byte), k),
				blendChannel(s2, sa, vandq_u32(vshrq_n_u32(pixels, 16), byte), k),
				blendChannel(sa, sa, vshrq_n_u32(pixels, 24), k));
		}

		// The opaque bytes of colours s0, s1 and s2.
		inline uint32x4_t opaque(float32x4_t s0, float32x4_t s1, float32x4_t s2)
		{
			return pack(toUnorm8(s0), toUnorm8(s1), toUnorm8(s2), vdupq_n_u32(255));
		}

		inline uint32x4_t load(const uint8_t* p) { return vreinterpretq_u32_u8(vld1q_u8(p)); }
		inline void store(uint8_t* p, uint32x4_t v) { vst1q_u8(p, vreinterpretq_u8_u32(v)); }
		inline bool none(uint32x4_t mask) { return vmaxvq_u32(mask) == 0; }
		inline bool all(uint32x4_t mask) { return vminvq_u32(mask) != 0; }
	}
#endif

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
		// Start only after construction so the destructor joins any threads
		// already running if a later one fails to start.
		void start(unsigned int threads)
		{
			m_threads.reserve(threads);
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

			void pixelsChanged()
			{
				static std::atomic<uint64_t> contents{ 0 };
				m_contents = ++contents;
				m_alphaLevels.clear();
			}

			void assign(std::vector<uint8_t> rgba, unsigned int width, unsigned int height, PixelFormat format)
			{
				m_pixels = std::move(rgba);
				m_width = width;
				m_height = height;
				m_size.width = (float)width;
				m_size.height = (float)height;
				m_format = format;
				pixelsChanged();
				m_owner.recordTextureUpdate(false, static_cast<size_t>(width) * height * bytesPerPixel(format));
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

			void updateRegion(const void* data, size_t size, unsigned int width, unsigned int height, PixelFormat format,
				unsigned int x, unsigned int y, unsigned int regionWidth, unsigned int regionHeight) override
			{
				if (!validRegion(data, size, width, height, format, x, y, regionWidth, regionHeight))
					return;
				if (width != m_width || height != m_height || format != m_format || (format != PF_A8 && format != PF_RGBA8888))
				{
					update(data, size, width, height, format);
					return;
				}

				const size_t bpp = bytesPerPixel(format);
				for (unsigned int row = 0; row < regionHeight; ++row)
				{
					const size_t start = static_cast<size_t>(y + row) * width + x;
					const auto* src = static_cast<const uint8_t*>(data) + start * bpp;
					auto* dst = m_pixels.data() + start * 4;
					if (format == PF_RGBA8888)
						std::memcpy(dst, src, regionWidth * bpp);
					else
					{
						// Expand coverage to white RGBA only for the changed texels.
						for (unsigned int col = 0; col < regionWidth; ++col, dst += 4)
						{
							dst[0] = dst[1] = dst[2] = 255;
							dst[3] = src[col];
						}
					}
				}
				pixelsChanged();
				m_owner.recordTextureUpdate(true, static_cast<size_t>(regionWidth) * regionHeight * bpp);
			}

			// The smallest and largest alpha over the texels [x0, x1] x [y0, y1]
			// or, when that would read too many blocks, over a few more
			// texels around them. False before alphaBlocks().
			bool alphaRange(int x0, int x1, int y0, int y1, uint8_t& lo, uint8_t& hi) const
			{
				for (const AlphaLevel& level : m_alphaLevels) {
					const int bx0 = x0 >> level.shift, bx1 = x1 >> level.shift;
					const int by0 = y0 >> level.shift, by1 = y1 >> level.shift;
					if ((bx1 - bx0 + 1) * (by1 - by0 + 1) > 64)
						continue;
					uint8_t l = 255, h = 0;
					for (int by = by0; by <= by1; ++by)
						for (int bx = bx0; bx <= bx1; ++bx) {
							const size_t i = (size_t)by * level.width + bx;
							l = (std::min)(l, level.lo[i]);
							h = (std::max)(h, level.hi[i]);
						}
					lo = l;
					hi = h;
					return true;
				}
				return false;
			}

			// Builds the blocks alphaRange() reads, once per texture contents.
			// Called while queueing, never while the bands are drawn.
			void alphaBlocks() const
			{
				if (!m_alphaLevels.empty() || m_pixels.empty())
					return;
				// Blocks of 4, 16 and 64 texels a side.
				for (int shift = 2; shift <= 6; shift += 2) {
					AlphaLevel level;
					level.shift = shift;
					level.width = (int)((m_width + (1u << shift) - 1) >> shift);
					const int height = (int)((m_height + (1u << shift) - 1) >> shift);
					level.lo.assign((size_t)level.width * height, 255);
					level.hi.assign((size_t)level.width * height, 0);
					for (unsigned int y = 0; y < m_height; ++y)
						for (unsigned int x = 0; x < m_width; ++x) {
							const uint8_t a = m_pixels[((size_t)y * m_width + x) * 4 + 3];
							const size_t i = (size_t)(y >> shift) * level.width + (x >> shift);
							level.lo[i] = (std::min)(level.lo[i], a);
							level.hi[i] = (std::max)(level.hi[i], a);
						}
					m_alphaLevels.push_back(std::move(level));
				}
			}

			std::vector<uint8_t> m_pixels;	// RGBA8, top row first
			unsigned int m_width = 0;
			unsigned int m_height = 0;
			// Unique to these contents, across all textures: it changes
			// whenever the pixels do.
			uint64_t m_contents = 0;

		private:
			struct AlphaLevel
			{
				int shift;		// blocks are 1 << shift texels a side
				int width;		// blocks per row
				std::vector<uint8_t> lo, hi;
			};
			mutable std::vector<AlphaLevel> m_alphaLevels;
		};

		// The coverage of a small flat-coloured distance field triangle (a
		// glyph, mostly), as the per-pixel path works it out: the value it
		// multiplies the colour's alpha by, for each pixel of the triangle's
		// box, 0 where it leaves the pixel as it is. Moving a triangle by
		// whole pixels moves its fixed-point corners by whole multiples of
		// kSubpixel and so leaves its edge functions, weights and coverage
		// as they were; the colour does not enter into it. So a later
		// triangle with the same shape, offset within the pixel, texture
		// coordinates, field and texture contents replays these values and
		// gets the bytes the per-pixel path would give it.
		struct CoverageMask
		{
			enum State : uint8_t
			{
				Seen,		// met once: recorded when met again
				Recording,	// being recorded by a triangle in this flush
				Ready,
			} state = Seen;
			int width = 0, height = 0;
			std::vector<float> coverage;		// width x height, rows first
			std::vector<int32_t> first, last;	// each row's non-zero columns
			uint64_t lastUsed = 0;				// the frame it was last met in
		};

		// What makes coverage the same: see CoverageMask.
		struct CoverageKey
		{
			uint64_t contents;		// TextureSoftware::m_contents
			int32_t corners[6];		// from the box's first pixel, fixed point
			uint32_t uv[6];			// the corners' texture coordinates' bits
			uint32_t edge, softness;
			bool operator==(const CoverageKey& o) const { return std::memcmp(this, &o, sizeof(*this)) == 0; }
		};
		static_assert(sizeof(CoverageKey) == 64, "CoverageKey must have no padding");

		struct CoverageKeyHash
		{
			size_t operator()(const CoverageKey& k) const
			{
				uint64_t words[8];
				std::memcpy(words, &k, sizeof(words));
				uint64_t h = 0x9e3779b97f4a7c15ull;
				for (uint64_t w : words) {
					h ^= w + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
					h *= 0xff51afd7ed558ccdull;
				}
				return (size_t)(h ^ (h >> 33));
			}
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
			// A distance field triangle that is not solid as a whole: draw()
			// skips or fills the tiles of it where the field is past the
			// soft edge, and samples the rest.
			bool fieldTiles;
			// A cached coverage the triangle replays or, when recordMask is
			// set, records as it draws.
			CoverageMask* mask;
			bool recordMask;
			// Whether the per-pixel loop may take four pixels at a time.
			bool vector;
			bool additive;
			// A distance field triangle covers where the texture's alpha is
			// above sdfEdge, fading over sdfSoftness either side; 0 marks an
			// ordinary one. A negative edge encodes a glass radius.
			float sdfEdge;
			float sdfSoftness;
			const TextureSoftware* texture;
		};

		// Pixels, inclusive, x0..x1 by y0..y1.
		struct PixelBox
		{
			int64_t x0, x1, y0, y1;
		};

		// An axis-aligned quad drawn as two opaque solid triangles: every
		// pixel of rect gets its colour whatever was there, so the
		// triangles queued before it (index below first) need not draw
		// them.
		struct Occluder
		{
			PixelBox rect;
			uint32_t first;
		};

		struct RenderDeviceSoftware::Impl
		{
			Target target;
			std::vector<QuadVertex> scratch;
			std::unique_ptr<TextureSoftware> glassSnapshot;
			std::vector<GlassRegion> glassRegions, pendingGlass;
			std::vector<Triangle> queue;
			std::vector<Occluder> occluders;
			// What each band of rows draws: indices into queue and occluders.
			std::vector<std::vector<uint32_t>> bandTriangles, bandOccluders;
			unsigned int threads = 0;
			bool solidFills = true;
			std::unique_ptr<Workers> workers;
			// Coverage cache: masks recorded by the flush under way, the
			// frame count, and the bytes the masks take.
			std::unordered_map<CoverageKey, std::unique_ptr<CoverageMask>, CoverageKeyHash> masks;
			std::vector<CoverageMask*> recording;
			uint64_t frame = 0;
			size_t maskBytes = 0;
			// Triangles with a larger box are not cached, and the cache
			// stops recording at this size; masks not met for kMaskFrames
			// frames are dropped.
			static const int64_t kMaskPixels = 16384;
			static const size_t kMaskBudget = 32u << 20;
			static const uint64_t kMaskFrames = 120;

			// Kept frame (see setKeepFrame): what the buffer holds and how it
			// was drawn, so a frame drawn differently is painted whole.
			bool keep = false;
			uint8_t background[4] = { 0, 0, 0, 255 };
			struct Kept
			{
				bool valid = false;
				uint8_t* pixels = nullptr;
				unsigned int width = 0, height = 0;
				size_t stride = 0;
				PixelOrder order = RGBA;
				RenderDevice::ViewPort viewport{};
				float scaleX = 0.f, scaleY = 0.f, pixelScale = 0.f;
			} kept;
			// tiles to repaint, by rows of tilesX
			std::vector<uint8_t> tiles;
			unsigned int tilesX = 0, tilesY = 0;
			// true while render() draws only the dirty rects
			bool clipping = false;
			// what this frame changed (see dirtyRects), and what
			// renderImmediate drew since the last render(): the next render()
			// paints it over
			std::vector<PixelRect> dirty, immediate;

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
				// Whether the box is all on the target, so that no clamping
				// moved its first pixel.
				const bool onTarget = minX - half >= 0 && minY - half >= 0
					&& t.x1 < (int64_t)target.width && t.y1 < (int64_t)target.height;
				if (minX - half < 0) t.x0 = 0;
				if (minY - half < 0) t.y0 = 0;
				t.x0 = (std::max<int64_t>)(t.x0, 0);
				t.y0 = (std::max<int64_t>)(t.y0, 0);
				t.x1 = (std::min<int64_t>)(t.x1, (int64_t)target.width - 1);
				t.y1 = (std::min<int64_t>)(t.y1, (int64_t)target.height - 1);
				if (t.x0 > t.x1 || t.y0 > t.y1)
					return;
				if (clipping && !touchesTiles(t.x0, t.y0, t.x1, t.y1))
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
					}
					else if (sdfEdge == 0.f && uniformTexels(t))
					{
						t.solid = Triangle::SolidTexels;
					}
				}
				t.fieldTiles = solidFills && sdfEdge > 0.f && t.solid == Triangle::NotSolid;
				if (t.fieldTiles)
					tex.alphaBlocks();
				t.mask = nullptr;
				t.recordMask = false;
				t.vector = solidFills;
				if (t.fieldTiles && t.flatColour && onTarget)
					coverageFor(t);
				queue.push_back(t);
			}

			bool touchesTiles(int64_t x0, int64_t y0, int64_t x1, int64_t y1) const
			{
				for (int64_t ty = y0 / kTile; ty <= y1 / kTile; ++ty)
					for (int64_t tx = x0 / kTile; tx <= x1 / kTile; ++tx)
						if (tiles[(size_t)ty * tilesX + (size_t)tx])
							return true;
				return false;
			}

			// Finds the triangle's cached coverage, or has it recorded the
			// second time its kind is met.
			void coverageFor(Triangle& t)
			{
				const int64_t width = t.x1 - t.x0 + 1, height = t.y1 - t.y0 + 1;
				if (width * height > kMaskPixels)
					return;
				CoverageKey key;
				key.contents = t.texture->m_contents;
				const Point* corners[3] = { &t.a, &t.b, &t.c };
				const Attributes* attr[3] = { &t.A, &t.B, &t.C };
				for (int i = 0; i < 3; ++i) {
					key.corners[i * 2] = (int32_t)(corners[i]->x - t.x0 * kSubpixel);
					key.corners[i * 2 + 1] = (int32_t)(corners[i]->y - t.y0 * kSubpixel);
					std::memcpy(&key.uv[i * 2], &attr[i]->u, 4);
					std::memcpy(&key.uv[i * 2 + 1], &attr[i]->v, 4);
				}
				std::memcpy(&key.edge, &t.sdfEdge, 4);
				std::memcpy(&key.softness, &t.sdfSoftness, 4);

				std::unique_ptr<CoverageMask>& slot = masks[key];
				if (!slot) {
					slot.reset(new CoverageMask);
					slot->lastUsed = frame;
					return;
				}
				CoverageMask& m = *slot;
				m.lastUsed = frame;
				if (m.state == CoverageMask::Ready) {
					t.mask = &m;
				} else if (m.state == CoverageMask::Seen && !clipping) {
					// a repaint of dirty rects draws only part of it: the
					// next whole frame records it
					const size_t bytes = (size_t)(width * height) * sizeof(float) + (size_t)height * 2 * sizeof(int32_t);
					if (maskBytes + bytes > kMaskBudget)
						return;
					maskBytes += bytes;
					m.state = CoverageMask::Recording;
					m.width = (int)width;
					m.height = (int)height;
					m.coverage.assign((size_t)(width * height), 0.f);
					recording.push_back(&m);
					t.mask = &m;
					t.recordMask = true;
				}
				// A mask being recorded is not read until it is done.
			}

			// Marks the masks the flush recorded ready, with each row's
			// non-zero columns.
			void finishRecording()
			{
				for (CoverageMask* m : recording) {
					m->first.assign((size_t)m->height, 0);
					m->last.assign((size_t)m->height, -1);
					for (int y = 0; y < m->height; ++y) {
						const float* row = m->coverage.data() + (size_t)y * m->width;
						int lo = 0, hi = m->width - 1;
						while (lo <= hi && !(row[lo] > 0.f)) ++lo;
						while (hi >= lo && !(row[hi] > 0.f)) --hi;
						m->first[(size_t)y] = lo;
						m->last[(size_t)y] = hi;
					}
					m->state = CoverageMask::Ready;
				}
				recording.clear();
			}

			// Drops the masks not met lately, once every few frames or when
			// the cache is full. Nothing is queued, so no triangle holds one.
			void endFrame()
			{
				++frame;
				if (frame % 32 && maskBytes < kMaskBudget * 3 / 4)
					return;
				for (auto i = masks.begin(); i != masks.end(); ) {
					const CoverageMask& m = *i->second;
					if (m.lastUsed + kMaskFrames < frame || (maskBytes >= kMaskBudget * 3 / 4 && m.lastUsed + 1 < frame)) {
						maskBytes -= m.coverage.size() * sizeof(float) + (m.coverage.empty() ? 0 : (size_t)m.height * 2 * sizeof(int32_t));
						i = masks.erase(i);
					} else {
						++i;
					}
				}
			}

			// The field's ramp: coverage is smoothstep((value - lo) * invRange).
			static void fieldRamp(const Triangle& t, float& lo, float& invRange, float* width = nullptr)
			{
				const float soft = (std::max)(t.sdfSoftness, 1e-5f);
				if (width)
					*width = 2.f * soft;	// lo + width is where coverage reaches 1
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

			// What the per-pixel path needs of a triangle.
			struct PixelSetup
			{
				Attributes A, B, C;
				double invArea;
				const uint8_t* texels;
				int tw, th;
				int ri, bi;		// where red and blue go in the target
				float fieldLo, fieldInvRange;
				bool vector;	// four pixels at a time where it can
			};

#if GAMEGUI_SOFTWARE_NEON
			// pixelRun() for a flat-coloured triangle, four pixels at a time;
			// returns how many of the n pixels it drew (all but n % 4).
			template <bool Field, bool Additive>
			static int64_t pixelRun4(const PixelSetup& s, uint8_t* dst, int64_t w0, int64_t w1,
				int64_t dx0, int64_t dx1, int64_t n)
			{
				using namespace simd;
				const int64_t count = n & ~(int64_t)3;
				const Attributes& A = s.A;
				const Attributes& B = s.B;
				const Attributes& C = s.C;
				const float64x2_t invArea = vdupq_n_f64(s.invArea);
				// The edge functions of the four pixels, two to a vector.
				int64x2_t e0lo = { w0, w0 + dx0 }, e0hi = { w0 + 2 * dx0, w0 + 3 * dx0 };
				int64x2_t e1lo = { w1, w1 + dx1 }, e1hi = { w1 + 2 * dx1, w1 + 3 * dx1 };
				const int64x2_t step0 = vdupq_n_s64(4 * dx0), step1 = vdupq_n_s64(4 * dx1);
				const float32x4_t zero = vdupq_n_f32(0.f), one = vdupq_n_f32(1.f);
				const float32x4_t Au = vdupq_n_f32(A.u), Bu = vdupq_n_f32(B.u), Cu = vdupq_n_f32(C.u);
				const float32x4_t Av = vdupq_n_f32(A.v), Bv = vdupq_n_f32(B.v), Cv = vdupq_n_f32(C.v);
				const float32x4_t ftw = vdupq_n_f32((float)s.tw), fth = vdupq_n_f32((float)s.th);
				const int32x4_t tw = vdupq_n_s32(s.tw);
				const int32x4_t lastX = vdupq_n_s32(s.tw - 1), lastY = vdupq_n_s32(s.th - 1), zeroI = vdupq_n_s32(0);
				const float32x4_t ca = vdupq_n_f32(A.a);
				const bool swap = s.ri != 0;	// red goes in the third byte
				const float* const table = kUnorm8.value;
				const uint8_t* const texels = s.texels;
				// A field's colour, as pixelRun() works it out from white.
				const float fr = A.r * table[255], fg = A.g * table[255], fb = A.b * table[255];
				const float32x4_t field0 = vdupq_n_f32(swap ? fb : fr), field1 = vdupq_n_f32(fg), field2 = vdupq_n_f32(swap ? fr : fb);
				const uint32x4_t fieldOpaque = opaque(field0, field1, field2);
				const float32x4_t fieldLo = vdupq_n_f32(s.fieldLo), fieldInvRange = vdupq_n_f32(s.fieldInvRange);
				const auto clampTo = [&](int32x4_t x, int32x4_t last) { return vmaxq_s32(vminq_s32(x, last), zeroI); };

				for (int64_t i = 0; i < count; i += 4, dst += 16) {
					const float32x4_t l0 = vcombine_f32(vcvt_f32_f64(vmulq_f64(vcvtq_f64_s64(e0lo), invArea)),
						vcvt_f32_f64(vmulq_f64(vcvtq_f64_s64(e0hi), invArea)));
					const float32x4_t l1 = vcombine_f32(vcvt_f32_f64(vmulq_f64(vcvtq_f64_s64(e1lo), invArea)),
						vcvt_f32_f64(vmulq_f64(vcvtq_f64_s64(e1hi), invArea)));
					e0lo = vaddq_s64(e0lo, step0); e0hi = vaddq_s64(e0hi, step0);
					e1lo = vaddq_s64(e1lo, step1); e1hi = vaddq_s64(e1hi, step1);
					const float32x4_t l2 = vsubq_f32(vsubq_f32(one, l0), l1);
					const float32x4_t u = vfmaq_f32(vfmaq_f32(vmulq_f32(l1, Bu), l0, Au), l2, Cu);
					const float32x4_t v = vfmaq_f32(vfmaq_f32(vmulq_f32(l1, Bv), l0, Av), l2, Cv);

					uint32x4_t on;
					float32x4_t ta, s0, s1, s2;
					uint32x4_t full;	// the bytes of an opaque pixel
					if constexpr (Field) {
						const float32x4_t px = vfmaq_f32(vdupq_n_f32(-0.5f), u, ftw);
						const float32x4_t py = vfmaq_f32(vdupq_n_f32(-0.5f), v, fth);
						const float32x4_t fx = vsubq_f32(px, vrndmq_f32(px)), fy = vsubq_f32(py, vrndmq_f32(py));
						const int32x4_t tx0 = vcvtmq_s32_f32(px), ty0 = vcvtmq_s32_f32(py);
						const int32x4_t tx1 = clampTo(vaddq_s32(tx0, vdupq_n_s32(1)), lastX);
						const int32x4_t ty1 = clampTo(vaddq_s32(ty0, vdupq_n_s32(1)), lastY);
						const int32x4_t x0 = clampTo(tx0, lastX), y0 = clampTo(ty0, lastY);
						int32_t i00[4], i10[4], i01[4], i11[4];
						vst1q_s32(i00, vmlaq_s32(x0, y0, tw));
						vst1q_s32(i10, vmlaq_s32(tx1, y0, tw));
						vst1q_s32(i01, vmlaq_s32(x0, ty1, tw));
						vst1q_s32(i11, vmlaq_s32(tx1, ty1, tw));
						float g00[4], g10[4], g01[4], g11[4];
						for (int l = 0; l < 4; ++l) {
							g00[l] = table[texels[(size_t)i00[l] * 4 + 3]];
							g10[l] = table[texels[(size_t)i10[l] * 4 + 3]];
							g01[l] = table[texels[(size_t)i01[l] * 4 + 3]];
							g11[l] = table[texels[(size_t)i11[l] * 4 + 3]];
						}
						const float32x4_t f00 = vld1q_f32(g00), f10 = vld1q_f32(g10);
						const float32x4_t f01 = vld1q_f32(g01), f11 = vld1q_f32(g11);
						const float32x4_t top = vfmaq_f32(f00, vsubq_f32(f10, f00), fx);
						const float32x4_t bottom = vfmaq_f32(f01, vsubq_f32(f11, f01), fx);
						const float32x4_t value = vfmaq_f32(top, vsubq_f32(bottom, top), fy);
						float32x4_t c = vmulq_f32(vsubq_f32(value, fieldLo), fieldInvRange);
						on = vcgtq_f32(c, zero);
						if (none(on))
							continue;
						c = vminq_f32(c, one);
						ta = vmulq_f32(vmulq_f32(c, c), vfmaq_f32(vdupq_n_f32(3.f), c, vdupq_n_f32(-2.f)));
						s0 = field0; s1 = field1; s2 = field2;
						full = fieldOpaque;
					} else {
						const int32x4_t tx = clampTo(vcvtmq_s32_f32(vmulq_f32(u, ftw)), lastX);
						const int32x4_t ty = clampTo(vcvtmq_s32_f32(vmulq_f32(v, fth)), lastY);
						int32_t index[4];
						vst1q_s32(index, vmlaq_s32(tx, ty, tw));
						uint32_t gathered[4];
						for (int l = 0; l < 4; ++l)
							std::memcpy(&gathered[l], texels + (size_t)index[l] * 4, 4);
						const uint32x4_t texel = vld1q_u32(gathered);
						const uint32x4_t alpha = vshrq_n_u32(texel, 24);
						on = vtstq_u32(alpha, alpha);
						if (none(on))
							continue;
						ta = unorm(alpha);
						const uint32x4_t byte = vdupq_n_u32(0xff);
						const float32x4_t sr = vmulq_f32(vdupq_n_f32(A.r), unorm(vandq_u32(texel, byte)));
						const float32x4_t sg = vmulq_f32(vdupq_n_f32(A.g), unorm(vandq_u32(vshrq_n_u32(texel, 8), byte)));
						const float32x4_t sb = vmulq_f32(vdupq_n_f32(A.b), unorm(vandq_u32(vshrq_n_u32(texel, 16), byte)));
						s0 = swap ? sb : sr; s1 = sg; s2 = swap ? sr : sb;
						full = Additive ? vdupq_n_u32(0) : opaque(s0, s1, s2);
					}

					const float32x4_t sa = vmulq_f32(ca, ta);
					on = vandq_u32(on, vcgtq_f32(sa, zero));
					if (none(on))
						continue;
					const uint32x4_t old = load(dst);
					uint32x4_t out;
					if constexpr (Additive) {
						out = blend(old, s0, s1, s2, sa, one);
					} else {
						const uint32x4_t isOpaque = vcgeq_f32(sa, one);
						out = all(isOpaque) ? full
							: vbslq_u32(isOpaque, full, blend(old, s0, s1, s2, sa, vsubq_f32(one, sa)));
					}
					store(dst, vbslq_u32(on, out, old));
				}
				return count;
			}
#endif

			// Samples and blends n pixels of a row, starting where the edge
			// functions of a and b are w0 and w1. Each kind of triangle
			// (distance field or texture, flat or interpolated colour, blend
			// mode) gets its own copy, so the loop tests nothing that is the
			// same for every pixel. The arithmetic is the same in every copy.
			template <bool Field, bool Flat, bool Additive, bool Record = false>
			static void pixelRun(const PixelSetup& s, uint8_t* dst, int64_t w0, int64_t w1,
				int64_t dx0, int64_t dx1, int64_t n, float* record)
			{
				// Locals, so that writing the target's bytes does not make
				// the compiler read them again for every pixel.
				const Attributes A = s.A, B = s.B, C = s.C;
				const double invArea = s.invArea;
				const uint8_t* const texels = s.texels;
				const int tw = s.tw, th = s.th;
				const float ftw = (float)tw, fth = (float)th;
				const int ri = s.ri, bi = s.bi;
				const float fieldLo = s.fieldLo, fieldInvRange = s.fieldInvRange;
				const float* const unorm = kUnorm8.value;
				static const uint8_t kWhite[4] = { 255, 255, 255, 255 };

				int64_t i = 0;
#if GAMEGUI_SOFTWARE_NEON
				if constexpr (Flat && !Record) {
					if (s.vector) {
						i = pixelRun4<Field, Additive>(s, dst, w0, w1, dx0, dx1, n);
						w0 += i * dx0;
						w1 += i * dx1;
						dst += i * 4;
					}
				}
#endif
				for (; i < n; ++i, w0 += dx0, w1 += dx1, dst += 4)
				{
					(void)record;
					const float l0 = (float)((double)w0 * invArea);
					const float l1 = (float)((double)w1 * invArea);
					const float l2 = 1.f - l0 - l1;

					const float u = mulAdd(l2, C.u, mulAdd(l0, A.u, l1 * B.u));
					const float v = mulAdd(l2, C.v, mulAdd(l0, A.v, l1 * B.v));
					const uint8_t* tp;
					float ta;	// the texture's alpha, or the field's coverage
					if constexpr (Field) {
						// The field filtered bilinearly, as the GPU devices'
						// shaders do by hand, then smoothstep around the edge.
						const float px = mulAdd(u, ftw, -0.5f), py = mulAdd(v, fth, -0.5f);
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
						const float top = mulAdd(f10 - f00, fx, f00);
						const float bottom = mulAdd(f11 - f01, fx, f01);
						const float value = mulAdd(bottom - top, fy, top);
						float edge = (value - fieldLo) * fieldInvRange;
						if (!(edge > 0.f))
							continue;	// outside: leaves the pixel as it is
						if (edge > 1.f) edge = 1.f;
						ta = edge * edge * mulAdd(edge, -2.f, 3.f);
						tp = kWhite;
						if constexpr (Record)
							record[i] = ta;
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
					if constexpr (Flat) {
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

					if constexpr (!Additive) {
						if (sa >= 1.f) {
							// Opaque: dst * 0 adds nothing.
							dst[ri] = toUnorm8(sr);
							dst[1] = toUnorm8(sg);
							dst[bi] = toUnorm8(sb);
							dst[3] = 255;
							continue;
						}
					}

					// src * srcAlpha + dst * (1 - srcAlpha), or + dst * 1.
					const float k = Additive ? 1.f : 1.f - sa;
					dst[ri] = blendChannel(sr, sa, unorm[dst[ri]], k);
					dst[1] = blendChannel(sg, sa, unorm[dst[1]], k);
					dst[bi] = blendChannel(sb, sa, unorm[dst[bi]], k);
					dst[3] = blendChannel(sa, sa, unorm[dst[3]], k);
				}
			}

			using PixelRunFn = void (*)(const PixelSetup&, uint8_t*, int64_t, int64_t, int64_t, int64_t, int64_t, float*);

			static PixelRunFn pixelRunFor(bool field, bool flat, bool additive)
			{
				static const PixelRunFn runs[8] = {
					pixelRun<false, false, false>, pixelRun<false, false, true>,
					pixelRun<false, true, false>, pixelRun<false, true, true>,
					pixelRun<true, false, false>, pixelRun<true, false, true>,
					pixelRun<true, true, false>, pixelRun<true, true, true>,
				};
				return runs[(field ? 4 : 0) + (flat ? 2 : 0) + (additive ? 1 : 0)];
			}

			// Glass UVs measure the distance from the flat centre in GUI units.
			// Sample the backdrop in screen space so a moving window refracts
			// the scene at its new position, including on a partial repaint.
			void glassRun(const Triangle& t, const PixelSetup& s, uint8_t* dst, int64_t x, int64_t y,
				int64_t w0, int64_t w1, int64_t dx0, int64_t dx1, int64_t count) const
			{
				const auto& owner = t.texture->getRenderer();
				const auto& vp = owner.getViewport();
				const float blur = owner.getGlassBlur();
				const float reflection = owner.getGlassReflection();
				const point pointer = owner.getGlassPointer();
				const float invRadius = 1.f / RenderDevice::glassLightRadius;
				const int reach = 3 + (int)((std::max)(blur - 0.5f, 0.f));
				const int side = 2 * reach + 1;
				const float du = 1.f / (float)vp.w, dv = 1.f / (float)vp.h;
				const float radius = -t.sdfEdge;
				const float band = (std::min)(radius, 6.f);
				const float shoulder = (std::min)(radius, 18.f + 0.18f * radius);
				const float frost = blur * (std::min)(3.f, 0.25f * radius);
				const float fu = frost * du, fv = frost * dv;
				const float screenY = ((float)y + 0.5f) / (float)target.height;
				const float* unorm = kUnorm8.value;
				const auto smooth = [](float z) {
					z = std::clamp(z, 0.f, 1.f);
					return z * z * (3.f - 2.f * z);
				};
				const auto nearest = [](float uv, int size) {
					const float p = uv * (float)size;
					return !(p > 0.f) ? 0 : (p >= (float)size ? size - 1 : (int)p);
				};
				const auto sample = [&](int col, int row) {
					return s.texels + ((size_t)row * s.tw + col) * 4;
				};
				for (int64_t i = 0; i < count; ++i, w0 += dx0, w1 += dx1, dst += 4)
				{
					const float a = (float)((double)w0 * s.invArea), b = (float)((double)w1 * s.invArea);
					const float c = 1.f - a - b;
					const float qx = a * s.A.u + b * s.B.u + c * s.C.u;
					const float qy = a * s.A.v + b * s.B.v + c * s.C.v;
					const float len = std::sqrt(qx * qx + qy * qy);
					const float d = radius - len;
					const float alpha = (t.flatColour ? s.A.a : a * s.A.a + b * s.B.a + c * s.C.a) * smooth(d + 0.5f);
					if (!(alpha > 0.f))
						continue;

					const float slope = std::clamp(1.f - d / shoulder, 0.f, 1.f);
					const float norm = (std::max)(len, 0.001f);
					const float nx = qx / norm, ny = qy / norm;
					// Snell's law for a rounded surface, air to glass (index 1.5).
					// Normalise tan(incident - transmitted) at grazing incidence.
					const float cosI = 1.f - slope * slope;
					const float sinI = slope * std::sqrt(1.f + cosI);
					const float sinT = (2.f / 3.f) * sinI;
					const float cosT = std::sqrt(1.f - sinT * sinT);
					const float tangent = (sinI * cosT - cosI * sinT) / (cosI * cosT + sinI * sinT);
					const float bend = std::abs(t.sdfSoftness) * (0.5f + 0.5f * slope) * ((2.f / std::sqrt(5.f)) * tangent);
					const float screenX = ((float)(x + i) + 0.5f) / (float)target.width;
					const float u = screenX - nx * bend * du;
					const float v = screenY - ny * bend * dv;
					float rgb[3] = {};
					if (blur == 0.f)
					{
						const auto* pixel = sample(nearest(u, s.tw), nearest(v, s.th));
						for (int ch = 0; ch < 3; ++ch)
							rgb[ch] = unorm[pixel[ch]];
					}
					else if (t.sdfSoftness < 0.f)
					{
						// Match the rotated grid in the glass shaders.
						const float step = blur * (2.25f / (float)reach) * (1.f - 0.55f * slope * slope);
						int sum[3] = {};
						for (int row = -reach; row <= reach; ++row)
							for (int col = -reach; col <= reach; ++col)
							{
								const int px = nearest(u + (2.f * col - 0.87f * row) * step * du, s.tw);
								const int py = nearest(v + (0.87f * col + 2.f * row) * step * dv, s.th);
								const auto* pixel = sample(px, py);
								for (int ch = 0; ch < 3; ++ch)
									sum[ch] += pixel[ch];
							}
						for (int ch = 0; ch < 3; ++ch)
							rgb[ch] = (float)sum[ch] / (side * side * 255.f);
					}
					else
					{
						const int left = nearest(u - fu, s.tw), right = nearest(u + fu, s.tw);
						const int top = nearest(v - fv, s.th), bottom = nearest(v + fv, s.th);
						const uint8_t* centre = sample(nearest(u, s.tw), nearest(v, s.th));
						const uint8_t *tl = sample(left, top), *tr = sample(right, top);
						const uint8_t *bl = sample(left, bottom), *br = sample(right, bottom);
						for (int ch = 0; ch < 3; ++ch)
							rgb[ch] = 0.4f * unorm[centre[ch]] + 0.15f * (unorm[tl[ch]] + unorm[tr[ch]] + unorm[bl[ch]] + unorm[br[ch]]);
					}
					// Use the same screen-space lights as the GPU shaders.
					float gleam = 0.f, bias = 0.f, shift = 0.f;
					if (reflection > 0.f && slope > 0.f)
					{
						const float px = screenX * vp.w, py = screenY * vp.h;
						const float dx = (pointer.x - px) * invRadius, dy = (pointer.y - py) * invRadius;
						const float falloff = (std::max)(0.f, 1.f - (dx * dx + dy * dy));
						const float arc = dy * nx - dx * ny;
						const float spot = falloff * falloff * (0.24f + 0.76f / (1.f + 34.f * arc * arc));
						const float phase = (px + 0.65f * py) / 390.f - 0.055f * slope * (nx + 0.65f * ny);
						const float sweep = 1.f - smooth((std::abs(phase - std::floor(phase) - 0.5f) - 0.035f) / 0.235f);
						gleam = reflection * slope * slope * (1.18f * spot + 0.38f * sweep);
						bias = 0.22f * falloff * falloff * std::clamp(4.f * arc, -1.f, 1.f);
						shift = 0.58f * spot + 0.28f * sweep;
					}
					// Match the mirrored rim and grazing-angle weight in the GPU shaders.
					if (reflection > 0.f && d < band)
					{
						const float inset = (std::max)(d, 0.f);
						const auto* edge = sample(nearest(screenX + nx * inset * du, s.tw), nearest(screenY + ny * inset * dv, s.th));
						const float offset = 1.5f * inset;
						const float mx = screenX + nx * offset * du, my = screenY + ny * offset * dv;
						const auto* centre = sample(nearest(mx, s.tw), nearest(my, s.th));
						const auto* plus = sample(nearest(mx - ny * du, s.tw), nearest(my + nx * dv, s.th));
						const auto* minus = sample(nearest(mx + ny * du, s.tw), nearest(my - nx * dv, s.th));
						const float f = 1.f - cosI;
						const float fresnel = 0.04f + 0.96f * f * f * f * f * f;
						const float weight = reflection * (0.5f + 0.5f * fresnel) * (1.f - smooth(d / band));
						for (int ch = 0; ch < 3; ++ch)
						{
							const float mirrored = 0.5f * unorm[centre[ch]] + (0.25f + bias) * unorm[plus[ch]] + (0.25f - bias) * unorm[minus[ch]];
							const float reflected = mirrored + shift * (unorm[edge[ch]] - mirrored);
							// Mostly screen blend so a dark reflection preserves the view through the glass.
							rgb[ch] += weight * (reflected - rgb[ch] * (0.15f + 0.85f * reflected));
						}
					}
					// Directional glints define the silhouette even on a flat scene.
					const float rim = 1.f - smooth(d / 1.4f);
					const float axis = 0.5f * nx + 0.8660254f * ny;
					const float facing = axis * axis;
					const float lobe = facing * facing;
					const float grazing = slope * slope * slope * slope;
					const float shine = (std::min)(1.f, rim * (0.16f + 0.78f * lobe) + grazing * (0.07f + 0.14f * facing) + gleam);
					const float shade = 1.f - 0.32f * rim * (1.f - facing);
					const float k = t.additive ? 1.f : 1.f - alpha;
					const auto channel = [&](int src, int out, float ca, float cb, float cc) {
						const float colour = t.flatColour ? ca : a * ca + b * cb + c * cc;
						dst[out] = blendChannel((rgb[src] * shade * (1.f - shine) + shine) * colour, alpha, unorm[dst[out]], k);
					};
					channel(0, s.ri, s.A.r, s.B.r, s.C.r);
					channel(1, 1, s.A.g, s.B.g, s.C.g);
					channel(2, s.bi, s.A.b, s.B.b, s.C.b);
					dst[3] = blendChannel(alpha, alpha, unorm[dst[3]], k);
				}
			}

			// Blends n pixels of a flat-coloured distance field triangle
			// with their recorded coverage: the per-pixel path's arithmetic
			// from the coverage on.
			template <bool Additive>
			static void maskRun(const PixelSetup& s, uint8_t* dst, const float* coverage, int64_t n)
			{
				const float* const unorm = kUnorm8.value;
				const int ri = s.ri, bi = s.bi;
				const float ca = s.A.a;
				const float sr = s.A.r * unorm[255], sg = s.A.g * unorm[255], sb = s.A.b * unorm[255];
				const uint8_t opaque[3] = { toUnorm8(sr), toUnorm8(sg), toUnorm8(sb) };
				int64_t i = 0;
#if GAMEGUI_SOFTWARE_NEON
				{
					using namespace simd;
					const float32x4_t zero = vdupq_n_f32(0.f), one = vdupq_n_f32(1.f), vca = vdupq_n_f32(ca);
					const float32x4_t s0 = vdupq_n_f32(ri ? sb : sr), s1 = vdupq_n_f32(sg), s2 = vdupq_n_f32(ri ? sr : sb);
					uint8_t bytes[4];
					bytes[ri] = opaque[0]; bytes[1] = opaque[1]; bytes[bi] = opaque[2]; bytes[3] = 255;
					uint32_t full;
					std::memcpy(&full, bytes, 4);
					const uint32x4_t fullPixels = vdupq_n_u32(full);
					for (; i + 4 <= n; i += 4, dst += 16) {
						const float32x4_t sa = vmulq_f32(vca, vld1q_f32(coverage + i));
						const uint32x4_t on = vcgtq_f32(sa, zero);
						if (none(on))
							continue;
						if constexpr (Additive) {
							const uint32x4_t old = load(dst);
							store(dst, vbslq_u32(on, blend(old, s0, s1, s2, sa, one), old));
						} else {
							const uint32x4_t isOpaque = vcgeq_f32(sa, one);
							if (all(isOpaque)) {
								store(dst, fullPixels);
								continue;
							}
							const uint32x4_t old = load(dst);
							const uint32x4_t out = vbslq_u32(isOpaque, fullPixels, blend(old, s0, s1, s2, sa, vsubq_f32(one, sa)));
							store(dst, vbslq_u32(on, out, old));
						}
					}
				}
#endif
				for (; i < n; ++i, dst += 4) {
					const float sa = ca * coverage[i];
					if (!(sa > 0.f))
						continue;
					if constexpr (!Additive) {
						if (sa >= 1.f) {
							dst[ri] = opaque[0];
							dst[1] = opaque[1];
							dst[bi] = opaque[2];
							dst[3] = 255;
							continue;
						}
					}
					const float k = Additive ? 1.f : 1.f - sa;
					dst[ri] = blendChannel(sr, sa, unorm[dst[ri]], k);
					dst[1] = blendChannel(sg, sa, unorm[dst[1]], k);
					dst[bi] = blendChannel(sb, sa, unorm[dst[bi]], k);
					dst[3] = blendChannel(sa, sa, unorm[dst[3]], k);
				}
			}

			// The most hidden rectangles draw() takes for one triangle; any
			// more are drawn over twice, as without them.
			static const size_t kMaxHidden = 16;

			// Draws the pixels of a triangle in rows [rowBegin, rowEnd) and
			// columns [colBegin, colEnd), leaving out the hidden pixels:
			// rectangles inside its box that a later opaque quad covers.
			// Edges are evaluated at each pixel's own centre, so a pixel
			// comes out the same whatever the range.
			void draw(const Triangle& t, int64_t rowBegin, int64_t rowEnd,
				const PixelBox* hidden = nullptr, size_t hiddenCount = 0,
				int64_t colBegin = 0, int64_t colEnd = INT64_MAX) const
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
				float fieldLo, fieldInvRange, fieldWidth;
				fieldRamp(t, fieldLo, fieldInvRange, &fieldWidth);
				static const uint8_t kWhite[4] = { 255, 255, 255, 255 };

				// A solid triangle's colour, worked out as the per-pixel path
				// below works it out (a saturated field's coverage is 1), so
				// its pixels get the same bytes. Saturated tiles of a field
				// triangle with one colour get it too.
				const bool solid = t.solid != Triangle::NotSolid;
				const bool byTiles = t.fieldTiles;
				const bool fills = solid || (byTiles && flat);
				const uint8_t* solidTexel = t.solid == Triangle::SolidTexels ? t.texel : kWhite;
				const float solidA = A.a * (t.solid == Triangle::SolidTexels ? unorm[solidTexel[3]] : 1.f);
				const float solidR = A.r * unorm[solidTexel[0]];
				const float solidG = A.g * unorm[solidTexel[1]];
				const float solidB = A.b * unorm[solidTexel[2]];
				const bool solidOpaque = solidA >= 1.f && !additive;
				const float solidK = additive ? 1.f : 1.f - solidA;
				uint8_t solidColour[4] = {};
				if (fills && solidOpaque) {
					solidColour[ri] = toUnorm8(solidR);
					solidColour[1] = toUnorm8(solidG);
					solidColour[bi] = toUnorm8(solidB);
					solidColour[3] = 255;
				}
				// A blended result depends only on the destination byte, so a
				// large triangle looks it up; building the table costs about
				// as much as blending a thousand pixels.
				uint8_t table[4][256];
				const bool lookup = fills && solidA > 0.f && !solidOpaque && (y1 - y0 + 1) * (t.x1 - t.x0 + 1) >= 4096;
				if (lookup) {
#if GAMEGUI_SOFTWARE_NEON
					using namespace simd;
					const float32x4_t colours[4] = { vdupq_n_f32(ri ? solidB : solidR), vdupq_n_f32(solidG),
						vdupq_n_f32(ri ? solidR : solidB), vdupq_n_f32(solidA) };
					const float32x4_t sa = vdupq_n_f32(solidA), k = vdupq_n_f32(solidK);
					for (uint32_t d = 0; d < 256; d += 4) {
						const uint32_t bytes[4] = { d, d + 1, d + 2, d + 3 };
						const uint32x4_t dv = vld1q_u32(bytes);
						for (int channel = 0; channel < 4; ++channel) {
							const uint16x4_t narrow = vmovn_u32(blendChannel(colours[channel], sa, dv, k));
							const uint32_t four = vget_lane_u32(vreinterpret_u32_u8(vmovn_u16(vcombine_u16(narrow, narrow))), 0);
							std::memcpy(&table[channel][d], &four, 4);
						}
					}
#else
					for (int d = 0; d < 256; ++d) {
						table[ri][d] = blendChannel(solidR, solidA, unorm[d], solidK);
						table[1][d] = blendChannel(solidG, solidA, unorm[d], solidK);
						table[bi][d] = blendChannel(solidB, solidA, unorm[d], solidK);
						table[3][d] = blendChannel(solidA, solidA, unorm[d], solidK);
					}
#endif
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
						int64_t i = 0;
#if GAMEGUI_SOFTWARE_NEON
						{
							using namespace simd;
							const float32x4_t s0 = vdupq_n_f32(ri ? solidB : solidR), s1 = vdupq_n_f32(solidG);
							const float32x4_t s2 = vdupq_n_f32(ri ? solidR : solidB);
							const float32x4_t sa = vdupq_n_f32(solidA), k = vdupq_n_f32(solidK);
							for (; i + 4 <= n; i += 4, dst += 16)
								store(dst, blend(load(dst), s0, s1, s2, sa, k));
						}
#endif
						for (; i < n; ++i, dst += 4) {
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

				PixelSetup pixels;
				pixels.A = A; pixels.B = B; pixels.C = C;
				pixels.invArea = invArea;
				pixels.texels = texels;
				pixels.tw = tw; pixels.th = th;
				pixels.ri = ri; pixels.bi = bi;
				pixels.fieldLo = fieldLo; pixels.fieldInvRange = fieldInvRange;
				pixels.vector = t.vector;
				const PixelRunFn run = pixelRunFor(field, flat, additive);
				CoverageMask* const mask = t.mask;
				const PixelRunFn record = additive ? pixelRun<true, true, true, true> : pixelRun<true, true, false, true>;
				const auto replay = additive ? maskRun<true> : maskRun<false>;

				// A field triangle's tiles of kTileRows x kTileColumns pixels,
				// counted from its first row and column, are judged when a
				// row first reaches them. The exact texture coordinates are
				// affine, so over a tile they lie between those at its
				// corners. The ones computed for its pixels stray from them
				// by far less than the texel bilinearTexels() spares either
				// side, so the texels any pixel's sample reads are among
				// those it gives. Where all of them are before the soft edge,
				// every pixel leaves the target as it is; where all are past
				// it, coverage is exactly 1 and the pixels get the fill.
				enum : uint8_t { TileUnknown, TileSkip, TileFill, TilePixels };
				thread_local std::vector<uint8_t> tileKinds;
				int64_t tileGroup = -1;
				const int64_t e0 = row0, e1 = row1;	// at (t.x0, y0)
				const float largestU = (std::max)({ std::fabs(A.u), std::fabs(B.u), std::fabs(C.u) });
				const float largestV = (std::max)({ std::fabs(A.v), std::fabs(B.v), std::fabs(C.v) });
				const auto classify = [&](int64_t group, int64_t column) -> uint8_t {
					const int64_t ty0 = t.y0 + group * kTileRows, ty1 = (std::min)(ty0 + kTileRows - 1, t.y1);
					const int64_t tx0 = column * kTileColumns, tx1 = (std::min)(tx0 + kTileColumns - 1, t.x1 - t.x0);
					float uLo = 0.f, uHi = 0.f, vLo = 0.f, vHi = 0.f, largestL = 1.f;
					for (int corner = 0; corner < 4; ++corner) {
						const int64_t x = corner & 1 ? tx1 : tx0, y = corner & 2 ? ty1 : ty0;
						const float l0 = (float)((double)(e0 + (y - y0) * dy0 + x * dx0) * invArea);
						const float l1 = (float)((double)(e1 + (y - y0) * dy1 + x * dx1) * invArea);
						const float l2 = 1.f - l0 - l1;
						const float u = l0 * A.u + l1 * B.u + l2 * C.u;
						const float v = l0 * A.v + l1 * B.v + l2 * C.v;
						uLo = corner ? (std::min)(uLo, u) : u;
						uHi = corner ? (std::max)(uHi, u) : u;
						vLo = corner ? (std::min)(vLo, v) : v;
						vHi = corner ? (std::max)(vHi, v) : v;
						largestL = (std::max)({ largestL, std::fabs(l0), std::fabs(l1), std::fabs(l2) });
					}
					// Rounding moves a coordinate by about 2^-21 of the largest
					// weight times the largest corner coordinate; keep that
					// well under the spare texel. Also false for NaN.
					if (!(texelSlack(largestL * largestU, 0.f, 0.f, tw) < 0.5f)
						|| !(texelSlack(largestL * largestV, 0.f, 0.f, th) < 0.5f))
						return TilePixels;
					int bx0, bx1, by0, by1;
					uint8_t alphaLo, alphaHi;
					if (!bilinearTexels(uLo, uHi, tw, bx0, bx1) || !bilinearTexels(vLo, vHi, th, by0, by1)
						|| !tex.alphaRange(bx0, bx1, by0, by1, alphaLo, alphaHi))
						return TilePixels;
					// A bilinear sample rounds to within about 2^-23 of the
					// range of its texels; the margins are far wider.
					if (unorm[alphaHi] <= fieldLo - 1e-5f)
						return TileSkip;
					if (flat && unorm[alphaLo] >= fieldLo + fieldWidth + 1e-5f
						&& (unorm[alphaLo] - fieldLo) * fieldInvRange >= 1.0001f)
						return TileFill;
					return TilePixels;
				};
				if (byTiles)
					tileKinds.resize((size_t)((t.x1 - t.x0) / kTileColumns + 1));

				// Draws the pixels [lo, hi] (from t.x0) of row y, whose edge
				// functions at t.x0 are row0 and row1.
				const auto span = [&](int64_t y, int64_t lo, int64_t hi) {
					uint8_t* dst = target.pixels + (size_t)y * pitch + (size_t)(t.x0 + lo) * 4;
					if (solid && (t.solid == Triangle::SolidField || uniformRow(lo, hi))) {
						fillSolid(dst, hi - lo + 1);
						return;
					}

					if (mask) {
						const int64_t row = y - t.y0;
						float* coverage = mask->coverage.data() + (size_t)row * mask->width;
						if (t.recordMask) {
							record(pixels, dst, row0 + lo * dx0, row1 + lo * dx1, dx0, dx1, hi - lo + 1, coverage + lo);
							return;
						}
						const int64_t from = (std::max<int64_t>)(lo, mask->first[(size_t)row]);
						const int64_t to = (std::min<int64_t>)(hi, mask->last[(size_t)row]);
						if (from <= to)
							replay(pixels, dst + (from - lo) * 4, coverage + from, to - from + 1);
						return;
					}

					if (!byTiles) {
						if (t.sdfEdge < 0.f)
							glassRun(t, pixels, dst, t.x0 + lo, y, row0 + lo * dx0, row1 + lo * dx1, dx0, dx1, hi - lo + 1);
						else
							run(pixels, dst, row0 + lo * dx0, row1 + lo * dx1, dx0, dx1, hi - lo + 1, nullptr);
						return;
					}

					const int64_t group = (y - t.y0) / kTileRows;
					if (group != tileGroup) {
						tileGroup = group;
						std::fill(tileKinds.begin(), tileKinds.end(), (uint8_t)TileUnknown);
					}
					for (int64_t x = lo; x <= hi; ) {
						const int64_t column = x / kTileColumns;
						uint8_t& kind = tileKinds[(size_t)column];
						if (kind == TileUnknown)
							kind = classify(group, column);
						const int64_t end = (std::min)(hi, (column + 1) * kTileColumns - 1);
						uint8_t* at = dst + (x - lo) * 4;
						if (kind == TileFill)
							fillSolid(at, end - x + 1);
						else if (kind == TilePixels)
							run(pixels, at, row0 + x * dx0, row1 + x * dx1, dx0, dx1, end - x + 1, nullptr);
						x = end + 1;
					}
				};

				for (int64_t y = y0; y <= y1; ++y, row0 += dy0, row1 += dy1, row2 += dy2)
				{
					// The pixels of this row inside all three edges.
					int64_t lo = 0, hi = t.x1 - t.x0;
					clipSpan(row0 + bias0, dx0, lo, hi);
					clipSpan(row1 + bias1, dx1, lo, hi);
					clipSpan(row2 + bias2, dx2, lo, hi);
					lo = (std::max)(lo, colBegin - t.x0);
					hi = (std::min)(hi, colEnd - 1 - t.x0);
					if (lo > hi)
						continue;
					if (!hiddenCount) {
						span(y, lo, hi);
						continue;
					}

					// The row's hidden runs, sorted, and the pixels between them.
					int64_t runs[kMaxHidden][2];
					size_t n = 0;
					for (size_t r = 0; r < hiddenCount; ++r) {
						const PixelBox& h = hidden[r];
						if (y < h.y0 || y > h.y1)
							continue;
						const int64_t runFrom = h.x0 - t.x0, runTo = h.x1 - t.x0;
						size_t at = n++;
						for (; at > 0 && runs[at - 1][0] > runFrom; --at) {
							runs[at][0] = runs[at - 1][0];
							runs[at][1] = runs[at - 1][1];
						}
						runs[at][0] = runFrom;
						runs[at][1] = runTo;
					}
					int64_t from = lo;
					for (size_t r = 0; r < n && from <= hi; ++r) {
						if (runs[r][0] > from)
							span(y, from, (std::min)(hi, runs[r][0] - 1));
						from = (std::max)(from, runs[r][1] + 1);
					}
					if (from <= hi)
						span(y, from, hi);
				}
			}

			void runTasks(int tasks, const std::function<void(int)>& paint)
			{
				const unsigned int count = threadsToUse();
				if (count <= 1)
					workers.reset();
				else if (tasks > 1 && (!workers || workers->size() != count - 1))
				{
					workers.reset();
					try
					{
						auto pool = std::make_unique<Workers>();
						pool->start(count - 1);
						workers = std::move(pool);
					}
					catch (const std::system_error&)
					{
						// Use the calling thread until the host requests a new count.
						threads = 1;
					}
				}
				if (workers && tasks > 1)
					workers->run(tasks, paint);
				else
					for (int i = 0; i < tasks; ++i)
						paint(i);
			}

			// Draws the queued triangles in order, band by band, or only into
			// the dirty rects while clipping.
			void flush()
			{
				if (queue.empty()) {
					occluders.clear();
					return;
				}
				if (clipping) {
					flushDirty();
					return;
				}
				const int64_t height = (int64_t)target.height;
				const int bands = (int)((height + kBandRows - 1) / kBandRows);
				// Each band's triangles and occluders, in queue order.
				if (bandTriangles.size() < (size_t)bands) {
					bandTriangles.resize((size_t)bands);
					bandOccluders.resize((size_t)bands);
				}
				for (int b = 0; b < bands; ++b) {
					bandTriangles[(size_t)b].clear();
					bandOccluders[(size_t)b].clear();
				}
				for (size_t i = 0; i < queue.size(); ++i)
					for (int64_t b = queue[i].y0 / kBandRows; b <= queue[i].y1 / kBandRows; ++b)
						bandTriangles[(size_t)b].push_back((uint32_t)i);
				for (size_t i = 0; i < occluders.size(); ++i)
					for (int64_t b = occluders[i].rect.y0 / kBandRows; b <= occluders[i].rect.y1 / kBandRows; ++b)
						bandOccluders[(size_t)b].push_back((uint32_t)i);

				const std::function<void(int)> band = [this, height](int index) {
					const int64_t begin = (int64_t)index * kBandRows;
					const int64_t end = (std::min)(begin + kBandRows, height);
					const std::vector<uint32_t>& later = bandOccluders[(size_t)index];
					size_t firstLater = 0;
					for (uint32_t i : bandTriangles[(size_t)index]) {
						const Triangle& t = queue[i];
						// A triangle recording its coverage draws all of it.
						if (t.recordMask) {
							draw(t, begin, end);
							continue;
						}
						// The occluders queued after it, clipped to the part of
						// its box in this band.
						while (firstLater < later.size() && occluders[later[firstLater]].first <= i)
							++firstLater;
						const PixelBox box = { t.x0, t.x1, (std::max)(t.y0, begin), (std::min)(t.y1, end - 1) };
						PixelBox hidden[kMaxHidden];
						size_t n = 0;
						bool covered = false;
						for (size_t k = firstLater; k < later.size(); ++k) {
							const PixelBox& r = occluders[later[k]].rect;
							const PixelBox h = { (std::max)(r.x0, box.x0), (std::min)(r.x1, box.x1),
								(std::max)(r.y0, box.y0), (std::min)(r.y1, box.y1) };
							if (h.x0 > h.x1 || h.y0 > h.y1)
								continue;
							if (h.x0 == box.x0 && h.x1 == box.x1 && h.y0 == box.y0 && h.y1 == box.y1) {
								covered = true;
								break;
							}
							if (n < kMaxHidden)
								hidden[n++] = h;
						}
						if (!covered)
							draw(t, begin, end, hidden, n);
					}
				};

				runTasks(bands, band);
				finishRecording();
				queue.clear();
				occluders.clear();
			}

			// Whether a triangle's every pixel gets one opaque colour,
			// whatever was under it.
			static bool opaqueFill(const Triangle& t)
			{
				if (t.additive || !(t.A.a >= 1.f))
					return false;
				if (t.solid == Triangle::SolidField)
					return true;
				// Texel triangles fill all their rows when the uniform texels
				// are the whole texture, as clamping keeps every sample on it.
				const TextureSoftware& tex = *t.texture;
				return t.solid == Triangle::SolidTexels && t.texel[3] == 255
					&& t.texelBox[0] == 0 && t.texelBox[1] == (int)tex.m_width - 1
					&& t.texelBox[2] == 0 && t.texelBox[3] == (int)tex.m_height - 1;
			}

			// Records the quad whose triangles were just queued at first and
			// first + 1 as an occluder, when they are opaque fills that make
			// up an axis-aligned rectangle.
			void addOccluder(const float (&pos)[4][2], size_t first)
			{
				if (!opaqueFill(queue[first]) || !opaqueFill(queue[first + 1]))
					return;
				// The corners as setup() snaps them.
				Point p[4];
				for (int i = 0; i < 4; ++i) {
					p[i].x = (int64_t)std::llround((double)pos[i][0] * kSubpixel);
					p[i].y = (int64_t)std::llround((double)pos[i][1] * kSubpixel);
				}
				const int64_t minX = (std::min)({ p[0].x, p[1].x, p[2].x, p[3].x });
				const int64_t maxX = (std::max)({ p[0].x, p[1].x, p[2].x, p[3].x });
				const int64_t minY = (std::min)({ p[0].y, p[1].y, p[2].y, p[3].y });
				const int64_t maxY = (std::max)({ p[0].y, p[1].y, p[2].y, p[3].y });
				// Every corner on the box's corners, and 1-2 (the triangles'
				// shared edge) and 0-3 its diagonals.
				for (int i = 0; i < 4; ++i)
					if ((p[i].x != minX && p[i].x != maxX) || (p[i].y != minY && p[i].y != maxY))
						return;
				const auto opposite = [&](int i, int j) { return p[i].x != p[j].x && p[i].y != p[j].y; };
				if (!opposite(1, 2) || !opposite(0, 3) || (p[0].x == p[1].x && p[0].y == p[1].y)
					|| (p[0].x == p[2].x && p[0].y == p[2].y))
					return;
				// Pixel centres strictly inside the box: each is strictly
				// inside one triangle or on their shared edge, which the fill
				// rule gives to exactly one of them.
				const int64_t half = kSubpixel / 2;
				const auto floorDiv = [](int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
				PixelBox r;
				r.x0 = floorDiv(minX - half, kSubpixel) + 1;
				r.x1 = -floorDiv(-(maxX - half), kSubpixel) - 1;
				r.y0 = floorDiv(minY - half, kSubpixel) + 1;
				r.y1 = -floorDiv(-(maxY - half), kSubpixel) - 1;
				r.x0 = (std::max<int64_t>)(r.x0, 0);
				r.y0 = (std::max<int64_t>)(r.y0, 0);
				r.x1 = (std::min<int64_t>)(r.x1, (int64_t)target.width - 1);
				r.y1 = (std::min<int64_t>)(r.y1, (int64_t)target.height - 1);
				if (r.x0 > r.x1 || r.y0 > r.y1)
					return;
				occluders.push_back({ r, (uint32_t)first });
			}

			void flushDirty()
			{
				const std::function<void(int)> paint = [this](int index) {
					const PixelRect& r = dirty[(size_t)index];
					const int64_t x0 = r.x, x1 = (int64_t)r.x + r.width;
					const int64_t y0 = r.y, y1 = (int64_t)r.y + r.height;
					for (const Triangle& t : queue)
						if (t.y1 >= y0 && t.y0 < y1 && t.x1 >= x0 && t.x0 < x1)
							draw(t, y0, y1, nullptr, 0, x0, x1);
				};
				runTasks(static_cast<int>(dirty.size()), paint);
				queue.clear();
				occluders.clear();
			}

			PixelRect wholeTarget() const
			{
				PixelRect r;
				r.width = target.width;
				r.height = target.height;
				return r;
			}

			// Marks the tiles a rect of pixels [x0, x1) x [y0, y1) touches,
			// after padding it and clamping it to the target.
			void markPixels(double x0, double y0, double x1, double y1, double pad = kDamagePad)
			{
				if (!(x0 < x1) || !(y0 < y1))
					return;
				const double w = (double)target.width, h = (double)target.height;
				x0 = (std::max)(std::floor(x0) - pad, 0.0);
				y0 = (std::max)(std::floor(y0) - pad, 0.0);
				x1 = (std::min)(std::ceil(x1) + pad, w);
				y1 = (std::min)(std::ceil(y1) + pad, h);
				if (!(x0 < x1) || !(y0 < y1))
					return;
				const unsigned int tx0 = (unsigned int)x0 / kTile, tx1 = ((unsigned int)x1 - 1) / kTile;
				const unsigned int ty0 = (unsigned int)y0 / kTile, ty1 = ((unsigned int)y1 - 1) / kTile;
				for (unsigned int ty = ty0; ty <= ty1; ++ty)
					memset(&tiles[(size_t)ty * tilesX + tx0], 1, tx1 - tx0 + 1);
			}

			// The dirty rects from the marked tiles: in each row of tiles,
			// one rect per run of marked tiles. Returns the share of the
			// target they cover.
			double dirtyFromTiles()
			{
				size_t painted = 0;
				for (unsigned int ty = 0; ty < tilesY; ++ty) {
					const uint8_t* row = &tiles[(size_t)ty * tilesX];
					for (unsigned int tx = 0; tx < tilesX; ) {
						if (!row[tx]) { ++tx; continue; }
						unsigned int end = tx;
						while (end < tilesX && row[end])
							++end;
						PixelRect r;
						r.x = tx * kTile;
						r.y = ty * kTile;
						r.width = (std::min)(end * kTile, target.width) - r.x;
						r.height = (std::min)((ty + 1) * kTile, target.height) - r.y;
						dirty.push_back(r);
						painted += (size_t)r.width * r.height;
						tx = end;
					}
				}
				return (double)painted / ((double)target.width * target.height);
			}

			void fill(const PixelRect& r)
			{
				Target part = target;
				part.pixels = target.pixels + (size_t)r.y * stride() + (size_t)r.x * 4;
				part.width = r.width;
				part.height = r.height;
				part.stride = stride();
				RenderDeviceSoftware::clear(part, background[0], background[1], background[2], background[3]);
			}

			bool touchesGlass(const GlassRegion& r) const
			{
				return r.width && r.height && touchesTiles(r.x, r.y, r.x + r.width - 1, r.y + r.height - 1);
			}

			// Repaint the whole source of any lens touching dirty tiles. A
			// clean tile still has last frame's upper layers, so sampling it
			// would feed the lens its own output. Include the old regions to
			// restore a control that no longer overlaps another.
			void expandGlassDamage()
			{
				auto& pending = pendingGlass;
				pending.insert(pending.end(), glassRegions.begin(), glassRegions.end());
				size_t before;
				do
				{
					before = pending.size();
					for (size_t i = pending.size(); i > 0; --i)
					{
						const GlassRegion& r = pending[i - 1];
						if (!touchesGlass(r))
							continue;
						markPixels(r.x, r.y, r.x + r.width, r.y + r.height, 0);
						pending[i - 1] = pending.back();
						pending.pop_back();
					}
				} while (pending.size() != before && !pending.empty());
			}

			// Complete lower layers before copying the pixels the next lenses
			// can read. Keep full-screen coordinates in the reusable texture.
			void captureGlass(RenderDevice& owner, const GlassRegion& region)
			{
				flush();
				if (!glassSnapshot)
					glassSnapshot = std::make_unique<TextureSoftware>(owner);
				TextureSoftware& snapshot = *glassSnapshot;
				snapshot.m_width = target.width;
				snapshot.m_height = target.height;
				const size_t rowBytes = (size_t)target.width * 4;
				snapshot.m_pixels.resize(rowBytes * target.height);
				for (unsigned y = region.y; y < region.y + region.height; ++y)
				{
					const auto* src = target.pixels + y * stride() + (size_t)region.x * 4;
					auto* dst = snapshot.m_pixels.data() + y * rowBytes + (size_t)region.x * 4;
					if (target.order == RGBA)
						std::memcpy(dst, src, (size_t)region.width * 4);
					else
					{
						for (unsigned x = 0; x < region.width; ++x, src += 4, dst += 4)
						{
							dst[0] = src[2];
							dst[1] = src[1];
							dst[2] = src[0];
							dst[3] = src[3];
						}
					}
				}
				snapshot.pixelsChanged();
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
					const size_t first = queue.size();
					setup(t0, a0, tex, additive, v[0].sdfEdge, v[0].sdfSoftness);
					const float t1[3][2] = { { pos[1][0], pos[1][1] }, { pos[2][0], pos[2][1] }, { pos[3][0], pos[3][1] } };
					const Attributes a1[3] = { attr[1], attr[2], attr[3] };
					setup(t1, a1, tex, additive, v[0].sdfEdge, v[0].sdfSoftness);
					if (solidFills && queue.size() == first + 2)
						addOccluder(pos, first);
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
			m_impl->dirty.clear();
		}

		void RenderDeviceSoftware::setKeepFrame(bool keep, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
		{
			Impl& m = *m_impl;
			m.keep = keep;
			const uint8_t colour[4] = { r, g, b, a };
			if (memcmp(m.background, colour, 4) != 0)
				m.kept.valid = false;
			memcpy(m.background, colour, 4);
			if (!keep) {
				m.kept.valid = false;
				m.immediate.clear();
			}
		}

		bool RenderDeviceSoftware::keepFrame() const
		{
			return m_impl->keep;
		}

		const std::vector<RenderDeviceSoftware::PixelRect>& RenderDeviceSoftware::dirtyRects() const
		{
			return m_impl->dirty;
		}

		void RenderDeviceSoftware::endFrame()
		{
			m_impl->flush();
			m_impl->endFrame();
			m_impl->target = Target();
		}

		void RenderDeviceSoftware::setThreadCount(unsigned int count)
		{
			m_impl->threads = (std::min)(count, (std::max)(8u, std::thread::hardware_concurrency()));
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

			// what it drew over, for the host to show and the next render()
			// to paint over
			if (viewport.w && viewport.h) {
				const double sx = (double)m.target.width / viewport.w, sy = (double)m.target.height / viewport.h;
				double x0 = vertices[0].x, y0 = vertices[0].y, x1 = x0, y1 = y0;
				for (int i = 1; i < 4; ++i) {
					x0 = (std::min)(x0, (double)vertices[i].x); x1 = (std::max)(x1, (double)vertices[i].x);
					y0 = (std::min)(y0, (double)vertices[i].y); y1 = (std::max)(y1, (double)vertices[i].y);
				}
				x0 = (std::max)(std::floor(x0 * sx) - 1, 0.0);
				y0 = (std::max)(std::floor(y0 * sy) - 1, 0.0);
				x1 = (std::min)(std::ceil(x1 * sx) + 1, (double)m.target.width);
				y1 = (std::min)(std::ceil(y1 * sy) + 1, (double)m.target.height);
				if (x0 < x1 && y0 < y1) {
					PixelRect r;
					r.x = (unsigned int)x0;
					r.y = (unsigned int)y0;
					r.width = (unsigned int)(x1 - x0);
					r.height = (unsigned int)(y1 - y0);
					if (m.keep)
						m.immediate.push_back(r);
					// a whole repaint already shows it
					const PixelRect whole = m.wholeTarget();
					const bool covered = !m.dirty.empty() && m.dirty.front().x == 0 && m.dirty.front().y == 0
						&& m.dirty.front().width == whole.width && m.dirty.front().height == whole.height;
					if (!covered)
						m.dirty.push_back(r);
				}
			}
		}

		void RenderDeviceSoftware::render(const Batches& batches, const Quads& quads, size_t num_batches, Size scale)
		{
			Impl& m = *m_impl;
			// used once: a render() that comes another way draws everything
			const FrameDamage damage = m_frameDamage;
			m_frameDamage = FrameDamage();
			if (!m.active()) {
				// the damage is gone with this frame: the next one paints whole
				m.kept.valid = false;
				m.immediate.clear();
				return;
			}

			// Repaint all of it, or only what changed in the kept frame?
			const Target& t = m.target;
			const size_t stride = m.stride();
			const Impl::Kept& k = m.kept;
			bool full = !m.keep || !k.valid || damage.version == 0 || damage.full
				|| k.pixels != t.pixels || k.width != t.width || k.height != t.height
				|| k.stride != stride || k.order != t.order
				|| k.viewport.x != viewport.x || k.viewport.y != viewport.y
				|| k.viewport.w != viewport.w || k.viewport.h != viewport.h
				|| k.scaleX != scale.width || k.scaleY != scale.height || k.pixelScale != m_pixelScale
				|| !viewport.w || !viewport.h;
			for (size_t b = 0; !full && b < num_batches; ++b)
				if (batches[b].callbackInfo.window && batches[b].callbackInfo.afterRenderCallback)
					full = true;

			m.dirty.clear();
			if (!full && damage.rects.empty() && m.immediate.empty())
				return;
			m.pendingGlass.swap(m.glassRegions);
			m.glassRegions.clear();
			for (size_t b = 0; b < num_batches; ++b)
				if (batches[b].captureGlass)
					m.glassRegions.push_back(platform_common::glassRegion(batches[b], *this, scale, t.width, t.height));

			if (!full) {
				m.tilesX = (t.width + kTile - 1) / kTile;
				m.tilesY = (t.height + kTile - 1) / kTile;
				m.tiles.assign((size_t)m.tilesX * m.tilesY, 0);
				// GUI units to pixels, as quads() and fillQuadVertices place them
				const double sx = (double)t.width / viewport.w * scale.width;
				const double sy = (double)t.height / viewport.h * scale.height;
				// Snapping to the pixel grid moves an edge by less than
				// 1 / pixel scale GUI units: as many target pixels as a GUI
				// unit covers, over the pixel scale.
				const double perUnit = (std::max)((double)t.width / viewport.w, (double)t.height / viewport.h);
				const double pad = (std::max)((double)kDamagePad, std::ceil(perUnit / m_pixelScale) + 1.0);
				for (const Rect& r : damage.rects)
					m.markPixels(r.m_left * sx, r.m_top * sy, r.m_right * sx, r.m_bottom * sy, pad);
				for (const PixelRect& r : m.immediate)
					m.markPixels(r.x, r.y, (double)r.x + r.width, (double)r.y + r.height);
				if (!m.pendingGlass.empty() || !m.glassRegions.empty())
					m.expandGlassDamage();
				// most of it: drawing it whole costs about the same
				if (m.dirtyFromTiles() > 0.75) {
					full = true;
					m.dirty.clear();
				}
			}
			m.immediate.clear();

			m.kept.valid = m.keep;
			m.kept.pixels = t.pixels;
			m.kept.width = t.width;
			m.kept.height = t.height;
			m.kept.stride = stride;
			m.kept.order = t.order;
			m.kept.viewport = viewport;
			m.kept.scaleX = scale.width;
			m.kept.scaleY = scale.height;
			m.kept.pixelScale = m_pixelScale;

			if (full) {
				if (m.keep)
					clear(t, m.background[0], m.background[1], m.background[2], m.background[3]);
				m.dirty.push_back(m.wholeTarget());
			} else {
				if (m.dirty.empty())
					return;	// the kept frame is this frame
				for (const PixelRect& r : m.dirty)
					m.fill(r);
				m.clipping = true;
			}

			size_t captureIndex = 0;
			bool capturedGlass = false;
			for (size_t b = 0; b < num_batches; ++b)
			{
				const BatchInfo& batch = batches[b];
				if (batch.captureGlass)
				{
					const auto& region = m.glassRegions[captureIndex++];
					capturedGlass = region.width && region.height && (!m.clipping || m.touchesGlass(region));
					if (capturedGlass)
						m.captureGlass(*this, region);
				}
				if (batch.texture && batch.numQuads)
				{
					m.scratch.resize(batch.numQuads * platform_common::VERTICES_PER_QUAD);
					QuadVertex* v = m.scratch.data();
					const QuadInfo* quad = &quads[batch.startQuad];
					for (size_t i = 0; i < batch.numQuads; ++i, ++quad)
						platform_common::fillQuadVertices(*quad, v, scale.width, scale.height, m_pixelScale);

					const auto* source = batch.sampleGlass && capturedGlass
						? m.glassSnapshot.get()
						: static_cast<TextureSoftware*>(batch.texture);
					m.quads(*this, m.scratch.data(), batch.numQuads, *source, batch.isAdditiveBlend);
				}

				if (batch.callbackInfo.window && batch.callbackInfo.afterRenderCallback) {
					// The callback draws over what came before it.
					m.flush();
					batch.callbackInfo.afterRenderCallback(batch.callbackInfo.window, batch.callbackInfo.dest, batch.callbackInfo.clip);
				}
			}
			m.flush();
			m.clipping = false;
		}
	}
}
